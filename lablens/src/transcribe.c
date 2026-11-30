/* Record PDM audio/video to SD, then replay the WAV through Oido v2B. */
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <setjmp.h>
#include <zephyr/shell/shell.h>
#include <zephyr/sys/util.h>
#include <ff.h>
#include <esp_psram.h>
#include <zephyr/kernel.h>
#include <zephyr/drivers/i2s.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/fs/fs.h>
#include <zephyr/multi_heap/shared_multi_heap.h>
#include <zephyr/sys/crc.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/byteorder.h>
#include "tinyasr.h"
#include "tasr_nemo.h"
#include "tasr_seg.h"
#include "transcript_store.h"
#include "camera.h"

#define MIC_RATE CONFIG_LABLENS_MIC_SAMPLE_RATE
#define FRAME_BYTES (MIC_RATE / 50 * sizeof(int16_t)) /* 20 ms at either rate */
#define OIDO_RATE 16000
#define MODEL_BYTES 5931424
#define MODEL_CRC 0x02e97df9u
/* Internal-RAM heap for Oido's small hot buffers; larger requests fall back to PSRAM.
 * 48 KB leaves room in DRAM for the camera thread and 64-entry DMA arrays. */
K_HEAP_DEFINE(fast_heap, 45056);
K_MEM_SLAB_DEFINE(mic_slab, FRAME_BYTES, 16, 4);
K_THREAD_STACK_DEFINE(capture_stack, 4096);
K_THREAD_STACK_DEFINE(inference_stack, 16384);
static struct k_thread capture_thread, inference_thread;
static struct k_msgq audio;
static atomic_t capture_failed, recording, capture_done;
K_SEM_DEFINE(session_start, 0, 1);
K_MUTEX_DEFINE(session_control);
static atomic_t oido_state, audio_frames;
static size_t allocated_bytes, failed_bytes;
static uint64_t capture_offset_ms;
static const char *const states[] = {
    "not started", "checking PSRAM", "PSRAM mapping invalid", "loading SD model",
    "SD model load failed", "initializing model", "model initialization failed",
    "listening", "capture stopped", "insufficient memory", "idle", "starting", "stopping", "uploading",
    "SD card unavailable", "transcribing saved audio"
};
static int cmd_oido_status(const struct shell *sh, size_t argc, char **argv)
{
    shell_print(sh, "Oido: %s; audio frames=%ld; mode=%s", states[atomic_get(&oido_state)],
                (long)atomic_get(&audio_frames),
                IS_ENABLED(CONFIG_LABLENS_EDGE_PROCESSING) ? "record then transcribe" : "raw audio");
    shell_print(sh, "Allocated=%u; failed request=%u", (unsigned)allocated_bytes, (unsigned)failed_bytes);
    shell_print(sh, "Microphone: %d Hz PCM, %d Hz PDM clock (%s)", MIC_RATE, MIC_RATE * 64,
                IS_ENABLED(CONFIG_LABLENS_MIC_LOW_POWER) ? "low power" : "normal");
    return 0;
}
SHELL_CMD_ARG_REGISTER(oido_status, NULL, "Show transcription state and captured frames",
                       cmd_oido_status, 1, 0);
/* Session commands only signal workers; the capture worker owns the microphone. */
static int cmd_oido_start(const struct shell *sh, size_t argc, char **argv)
{
    k_mutex_lock(&session_control, K_FOREVER);
    if (!atomic_cas(&oido_state, 10, 11)) {
        k_mutex_unlock(&session_control);
        shell_error(sh, "Oido is not idle; use oido_status");
        return -EBUSY;
    }
    atomic_set(&recording, 1);
    k_sem_give(&session_start);
    k_mutex_unlock(&session_control);
    return 0;
}
static int cmd_oido_stop(const struct shell *sh, size_t argc, char **argv)
{
    k_mutex_lock(&session_control, K_FOREVER);
    if (!atomic_get(&recording)) {
        k_mutex_unlock(&session_control);
        shell_print(sh, "Oido is already stopped or stopping");
        return 0;
    }
    atomic_set(&recording, 0);
    atomic_set(&oido_state, 12);
    k_mutex_unlock(&session_control);
    shell_print(sh, "Stopping microphone; finishing queued audio");
    return 0;
}
SHELL_CMD_ARG_REGISTER(oido_start, NULL, "Start a microphone session", cmd_oido_start, 1, 0);
SHELL_CMD_ARG_REGISTER(oido_stop, NULL, "Stop capture and finish the transcript", cmd_oido_stop, 1, 0);
/* D0 button is active-low; D1 drives an external recording LED. */
static const struct gpio_dt_spec button = GPIO_DT_SPEC_GET(DT_NODELABEL(session_button), gpios);
static const struct gpio_dt_spec record_led = GPIO_DT_SPEC_GET(DT_NODELABEL(recording_led), gpios);
static struct gpio_callback button_callback;
static bool button_down, led_ready;

static void button_debounced(struct k_work *work)
{
    int pressed = gpio_pin_get_dt(&button);
    if (pressed < 0) { return; }
    k_mutex_lock(&session_control, K_FOREVER);
    if (pressed && !button_down) {
        if (atomic_get(&recording)) {
            atomic_clear(&recording);
            atomic_set(&oido_state, 12);
            printk("Button: STOP requested; finishing queued audio\n");
        } else if (atomic_cas(&oido_state, 10, 11)) {
            atomic_set(&recording, 1);
            printk("Button: START requested\n");
            k_sem_give(&session_start);
        } else {
            printk("Button: not ready (%s)\n", states[atomic_get(&oido_state)]);
        }
    }
    button_down = pressed;
    k_mutex_unlock(&session_control);
}
K_WORK_DELAYABLE_DEFINE(button_work, button_debounced);

static void button_changed(const struct device *dev, struct gpio_callback *cb, uint32_t pins)
{
    /* Act once after the contacts settle; holding the button does not repeat. */
    k_work_reschedule(&button_work, K_MSEC(40));
}

static void session_gpio_init(void)
{
    int err = gpio_is_ready_dt(&record_led) ?
        gpio_pin_configure_dt(&record_led, GPIO_OUTPUT_INACTIVE) : -ENODEV;
    led_ready = !err;
    if (err) { printk("Recording LED unavailable (%d)\n", err); }
    err = gpio_is_ready_dt(&button) ? gpio_pin_configure_dt(&button, GPIO_INPUT) : -ENODEV;
    if (!err) {
        button_down = gpio_pin_get_dt(&button) > 0;
        gpio_init_callback(&button_callback, button_changed, BIT(button.pin));
        err = gpio_add_callback(button.port, &button_callback);
    }
    if (!err) { err = gpio_pin_interrupt_configure_dt(&button, GPIO_INT_EDGE_BOTH); }
    if (err) { printk("Session button unavailable (%d)\n", err); }
}
static FATFS fat;
static struct fs_mount_t mount = {
    .type = FS_FATFS, .mnt_point = "/SD:", .fs_data = &fat,
    .flags = FS_MOUNT_FLAG_NO_FORMAT,
};

/* Upload to a temporary file; publish only after reading back its checksum. */
static struct fs_file_t upload;
static bool uploading;
static size_t uploaded;
static int cmd_model(const struct shell *sh, size_t argc, char **argv)
{
    int err = 0;
    if (!strcmp(argv[1], "begin") && argc == 2) {
        if (uploading) { fs_close(&upload); uploading = false; }
        fs_file_t_init(&upload);
        err = fs_open(&upload, "/SD:/oido.tmp", FS_O_CREATE | FS_O_WRITE | FS_O_TRUNC);
        uploaded = 0;
        uploading = !err;
    } else if (!strcmp(argv[1], "chunk") && argc == 4 && uploading) {
        uint8_t data[64];
        char *end;
        unsigned long offset = strtoul(argv[2], &end, 10);
        size_t chars = strlen(argv[3]);
        size_t n = hex2bin(argv[3], chars, data, sizeof(data));
        if (*end || offset != uploaded || !n || chars != 2 * n || uploaded + n > MODEL_BYTES) {
            err = -EINVAL;
        } else {
            ssize_t written = fs_write(&upload, data, n);
            if (written != n) { err = written < 0 ? written : -EIO; }
            else { uploaded += n; }
        }
    } else if (!strcmp(argv[1], "finish") && argc == 2 && uploading) {
        err = fs_close(&upload);
        uploading = false;
        if (!err && uploaded != MODEL_BYTES) { err = -EINVAL; }
        if (!err) { err = fs_open(&upload, "/SD:/oido.tmp", FS_O_READ); }
        if (!err) {
            uint8_t data[512];
            uint32_t crc = 0;
            size_t total = 0;
            ssize_t n;
            while ((n = fs_read(&upload, data, sizeof(data))) > 0) {
                crc = crc32_ieee_update(crc, data, n);
                total += n;
            }
            fs_close(&upload);
            if (n < 0 || total != MODEL_BYTES || crc != MODEL_CRC) { err = -EIO; }
        }
        if (!err) { err = fs_rename("/SD:/oido.tmp", "/SD:/oido_v2b.tnm"); }
    } else { err = -EINVAL; }
    shell_print(sh, "MODEL %s %u %d", err ? "ERROR" : "OK", (unsigned)uploaded, err);
    return err;
}
SHELL_CMD_ARG_REGISTER(model, NULL, "SD upload: begin | chunk offset hex | finish",
                       cmd_model, 2, 2);

/* The model and large work buffers live in the board's external PSRAM. */
struct allocation {
    struct allocation *next, *prev;
    uint32_t bytes, internal;
};
BUILD_ASSERT(sizeof(struct allocation) == 16);
static struct allocation *allocations;
static jmp_buf inference_failed;
static bool inference_guarded;

static void *model_alloc(size_t bytes, int kind)
{
    size_t size = MAX(bytes, 16) + 16;
    struct allocation *p = kind ? k_heap_aligned_alloc(&fast_heap, 16, size, K_NO_WAIT) : NULL;
    bool internal = p != NULL;
    if (!p) {
        p = shared_multi_heap_aligned_alloc(SMH_REG_ATTR_EXTERNAL, 16, size);
    }
    if (!p) {
        failed_bytes = bytes;
        atomic_set(&oido_state, 9);
        printk("Oido stopped: insufficient PSRAM for %u bytes\n", (unsigned)bytes);
        /* Vendor routines require a non-NULL allocation; unwind only this phase. */
        if (inference_guarded) { longjmp(inference_failed, 1); }
        return NULL;
    }
    allocated_bytes += bytes;
    *p = (struct allocation){.next = allocations, .bytes = bytes, .internal = internal};
    if (allocations) { allocations->prev = p; }
    allocations = p;
    memset(p + 1, 0, bytes);
    return p + 1;
}

static void model_free(void *pointer)
{
    if (!pointer) {
        return;
    }
    struct allocation *base = (struct allocation *)pointer - 1;
    if (base->prev) { base->prev->next = base->next; }
    else { allocations = base->next; }
    if (base->next) { base->next->prev = base->prev; }
    allocated_bytes -= base->bytes;
    if (base->internal) {
        k_heap_free(&fast_heap, base);
    } else {
        shared_multi_heap_free(base);
    }
}

static void serial_job(tasr_job_fn fn, void *context, int count)
{
    fn(context, 0, count, 0);
}

void *(*tasr_alloc)(size_t, int) = model_alloc;
void (*tasr_free)(void *) = model_free;
void (*tasr_parallel)(tasr_job_fn, void *, int) = serial_job;
uint32_t tasr_par_mask = 0;

static uint8_t *load_model(void)
{
    struct fs_file_t file;
    struct fs_dirent info;
    fs_file_t_init(&file);
    int err = fs_stat("/SD:/oido_v2b.tnm", &info);
    if (err || info.size != MODEL_BYTES) {
        printk("Oido: SD model missing or wrong size (%u bytes expected); error=%d\n",
               MODEL_BYTES, err);
        return NULL;
    }
    /* Allocate before opening so allocation failure cannot leak a file handle. */
    uint8_t *blob = model_alloc(MODEL_BYTES, 0);
    if (!blob) { return NULL; }
    err = fs_open(&file, "/SD:/oido_v2b.tnm", FS_O_READ);
    if (err) {
        printk("Oido: cannot open model (%d)\n", err);
        model_free(blob);
        return NULL;
    }
    size_t offset = 0;
    while (offset < MODEL_BYTES) {
        ssize_t n = fs_read(&file, blob + offset, MIN(4096, MODEL_BYTES - offset));
        if (n <= 0) {
            break;
        }
        offset += n;
    }
    fs_close(&file);
    if (offset != MODEL_BYTES || crc32_ieee(blob, MODEL_BYTES) != MODEL_CRC) {
        printk("Oido: model is incomplete or differs from the bundled v2B file\n");
        tasr_free(blob);
        return NULL;
    }
    return blob;
}

static void capture(void *a, void *b, void *c)
{
    const struct device *mic = DEVICE_DT_GET(DT_NODELABEL(i2s0));
    struct i2s_config cfg = {
        .word_size = 16, .channels = 1, .format = I2S_FMT_DATA_FORMAT_I2S,
        .options = I2S_OPT_BIT_CLK_CONTROLLER | I2S_OPT_FRAME_CLK_CONTROLLER,
        .frame_clk_freq = MIC_RATE, .mem_slab = &mic_slab,
        .block_size = FRAME_BYTES, .timeout = 1000,
    };
    int err = device_is_ready(mic) ? i2s_configure(mic, I2S_DIR_RX, &cfg) : -ENODEV;
    if (!err) {
        err = i2s_trigger(mic, I2S_DIR_RX, I2S_TRIGGER_START);
    }
    if (led_ready) { gpio_pin_set_dt(&record_led, !err); }
    if (!err) { printk("Microphone: recording started (%d Hz PCM, %d Hz PDM clock)\n", MIC_RATE, MIC_RATE * 64); }
    capture_offset_ms = transcript_elapsed_ms();
    int32_t dc = 0;
    while (!err && atomic_get(&recording) && !atomic_get(&capture_failed)) {
        void *block;
        size_t bytes;
        err = i2s_read(mic, &block, &bytes);
        if (err) {
            printk("Microphone: I2S read failed (%d)\n", err);
            break;
        }
        if (bytes != FRAME_BYTES) {
            err = -EIO;
        } else {
            /* Remove microphone DC offset before the model's gain/VAD stage. */
            int16_t *samples = block;
            for (unsigned i = 0; i < FRAME_BYTES / sizeof(int16_t); i++) {
                dc += (samples[i] * 256 - dc) / 1024;
                samples[i] = CLAMP(samples[i] - dc / 256, -32768, 32767);
            }
            atomic_inc(&audio_frames);
            /* Save every frame; microphone warmup is skipped during replay only. */
            err = k_msgq_put(&audio, block, K_NO_WAIT);
            if (err) { printk("Microphone: SD writer fell behind; audio queue full\n"); }
        }
        k_mem_slab_free(&mic_slab, block);
    }
    i2s_trigger(mic, I2S_DIR_RX, I2S_TRIGGER_DROP);
    if (led_ready) { gpio_pin_set_dt(&record_led, 0); }
    session_stop_clock();
    printk("Microphone: recording stopped\n");
    if (err) {
        atomic_set(&capture_failed, 1);
        atomic_set(&recording, 0);
        printk("Oido capture stopped (%d)\n", err);
    }
    atomic_set(&capture_done, 1);
}

/* Audio sample position gives segment times even when inference is delayed. */
static int emit_transcript(const char *text, uint64_t samples, int segment_samples)
{
    uint64_t start = capture_offset_ms + (samples - segment_samples) / 16;
    uint64_t end = capture_offset_ms + samples / 16;
    char line[2144];
    snprintf(line, sizeof(line), "[%llu.%03llu - %llu.%03llu s] %s",
             (unsigned long long)(start / 1000), (unsigned long long)(start % 1000),
             (unsigned long long)(end / 1000), (unsigned long long)(end % 1000), text);
    printk("Transcript: %s\n", line);
    return transcript_line(line);
}

/* Replay the saved WAV in 20 ms blocks; only five seconds of speech stay in RAM. */
static int infer_wav(struct fs_file_t *input)
{
    int err = fs_seek(input, 0, FS_SEEK_END);
    if (err) { return err; }
    off_t length = fs_tell(input);
    if (length < 44) { return -EINVAL; }
    uint8_t header[44];
    err = fs_seek(input, 0, FS_SEEK_SET);
    if (err) { return err; }
    ssize_t hdr_bytes = fs_read(input, header, sizeof(header));
    if (hdr_bytes != sizeof(header)) { return hdr_bytes < 0 ? hdr_bytes : -EINVAL; }
    uint32_t rate = sys_get_le32(header + 24);
    if (rate != 8000 && rate != OIDO_RATE) { return -EINVAL; }
    const unsigned bytes_per_second = rate * sizeof(int16_t);
    /* A warmup-only recording produces an empty, completed transcript. */
    if (length <= 44 + bytes_per_second) { return 0; }
    atomic_set(&oido_state, 3);
    printk("Oido: loading v2B from microSD\n");
    uint8_t *blob = load_model();
    if (!blob) {
        atomic_set(&oido_state, 4);
        return -EIO;
    }
    atomic_set(&oido_state, 5);
    tasr_nemo_t *model = tasr_nemo_load(blob, MODEL_BYTES);
    tasr_nemo_stream_t *stream = model ? tasr_nemo_stream_new(model, 8, 64, NULL) : NULL;
    if (!stream) {
        atomic_set(&oido_state, 6);
        printk("Oido: model initialization failed\n");
        return -EIO;
    }
    atomic_set(&oido_state, 15);
    printk("Oido: transcribing saved audio\n");
    int16_t *utterance = model_alloc(16000 * 5 * sizeof(int16_t), 0);
    tasr_seg_t seg;
    tasr_seg_init(&seg, utterance, 16000 * 5);
    /* WAV retains warmup audio; skip its first second for recognition. */
    err = fs_seek(input, 44 + bytes_per_second, FS_SEEK_SET);
    if (err) { return err; }
    uint64_t processed_samples = OIDO_RATE;
    int16_t pcm[320];
    char text[2048];
    while (true) {
        ssize_t bytes = fs_read(input, pcm, rate / 50 * sizeof(int16_t));
        if (bytes < 0) { return bytes; }
        if (!bytes) { break; }
        if (bytes % sizeof(int16_t)) { return -EINVAL; }
        int count = bytes / sizeof(int16_t);
        /* Oido expects 16 kHz. Expand 8 kHz PCM in place, after capture, so
         * recording retains the lower clock and half the SD data rate. */
        if (rate == 8000) {
            for (int i = count - 1; i >= 0; i--) {
                pcm[i * 2] = pcm[i * 2 + 1] = pcm[i];
            }
            count *= 2;
        }
        processed_samples += count;
        int complete = tasr_seg_feed(&seg, pcm, count);
        if (!complete) { continue; }
        tasr_nemo_stream_reset(stream);
        tasr_nemo_stream_feed(stream, utterance, complete);
        tasr_nemo_stream_finish(stream, text, sizeof(text));
        if (emit_transcript(text, processed_samples, complete)) { return -EIO; }
        tasr_seg_next(&seg);
    }
    /* Finish speech that was still in progress when stop was requested. */
    if (seg.speech && seg.n) {
        tasr_nemo_stream_reset(stream);
        tasr_nemo_stream_feed(stream, utterance, seg.n);
        tasr_nemo_stream_finish(stream, text, sizeof(text));
        if (emit_transcript(text, processed_samples, seg.n)) { return -EIO; }
    }
    return 0;
}

static int transcribe_saved(const char *path)
{
    uint64_t video_offset_ms;
    if (!camera_video_start_offset_ms(&video_offset_ms)) { video_offset_ms = UINT64_MAX; }
    int err = transcript_from_audio(path, video_offset_ms);
    if (err) { return err; }
    static struct fs_file_t input; /* Keep the handle defined across an OOM unwind. */
    fs_file_t_init(&input);
    err = fs_open(&input, path, FS_O_READ);
    if (!err) {
        failed_bytes = 0;
        /* Inference is single-threaded. On OOM, release every tracked allocation. */
        inference_guarded = true;
        if (setjmp(inference_failed)) { err = -ENOMEM; }
        else { err = infer_wav(&input); }
        inference_guarded = false;
        fs_close(&input);
    }
    while (allocations) { model_free(allocations + 1); }
    int saved = transcript_end(err ? "transcription_error" :
                               atomic_get(&capture_failed) ? "capture_error" : "ok");
    if (!err) { err = saved; }
    printk("Oido: transcription %s (%d); WAV retained on SD; allocated=%u\n",
           err ? "failed" : "complete", err, (unsigned)allocated_bytes);
    return err;
}

/* Capture first without Oido in memory. Batch PCM writes to reduce SD overhead. */
#define RAW_CHUNK_FRAMES 16
static void raw_audio_loop(void)
{
    int err = fs_mount(&mount);
    if (err) {
        atomic_set(&oido_state, 14);
        printk("Raw audio: insert a FAT32 microSD card and reset (mount=%d)\n", err);
        return;
    }
    printk("Sessions: record WAV/video, then %s\n",
           IS_ENABLED(CONFIG_LABLENS_EDGE_PROCESSING) ? "transcribe and upload" : "upload raw media");
    for (;;) {
        atomic_set(&oido_state, 10);
        k_sem_take(&session_start, K_FOREVER);
        /* Four seconds of capture headroom absorbs slow SD writes. */
        char *queue = model_alloc(FRAME_BYTES * 200, 0);
        uint8_t *chunk = model_alloc(FRAME_BYTES * RAW_CHUNK_FRAMES, 0);
        if (!queue || !chunk) {
            model_free(queue); model_free(chunk);
            atomic_clear(&recording);
            continue;
        }
        k_msgq_init(&audio, queue, FRAME_BYTES, 200);
        if (audio_begin()) {
            model_free(queue); model_free(chunk);
            atomic_clear(&recording);
            continue;
        }
        char wav_path[40];
        session_media_path(wav_path, sizeof(wav_path), ".WAV");
        bool storage_failed = false;
        k_msgq_purge(&audio);
        atomic_clear(&capture_failed);
        atomic_clear(&capture_done);
        atomic_clear(&audio_frames);
        printk("OIDO_SESSION_BEGIN raw_audio\n");
        atomic_set(&oido_state, 7);
        camera_start(&recording); /* Session continues without video if this fails. */
        k_thread_create(&capture_thread, capture_stack, K_THREAD_STACK_SIZEOF(capture_stack),
                        capture, NULL, NULL, NULL, 4, 0, K_NO_WAIT);
        size_t used = 0;
        while (!atomic_get(&capture_done) || k_msgq_num_used_get(&audio)) {
            if (k_msgq_get(&audio, chunk + used, K_MSEC(100))) {
                continue;
            }
            used += FRAME_BYTES;
            if (used == FRAME_BYTES * RAW_CHUNK_FRAMES) {
                if (!storage_failed && audio_write(chunk, used)) {
                    storage_failed = true;
                    atomic_clear(&recording);
                }
                used = 0;
            }
        }
        k_thread_join(&capture_thread, K_FOREVER);
        if (used && !storage_failed && audio_write(chunk, used)) { storage_failed = true; }
        atomic_clear(&recording);
        camera_finish();
        camera_release();
        session_set_processing(true);
        if (audio_end()) { storage_failed = true; }
        k_msgq_purge(&audio);
        model_free(queue); model_free(chunk);
        const char *result = atomic_get(&capture_failed) ? "capture_error" : "ok";
        printk("OIDO_SESSION_END %s elapsed_ms=%llu\n", storage_failed ? "storage_error" : result,
               (unsigned long long)transcript_elapsed_ms());
        if (IS_ENABLED(CONFIG_LABLENS_EDGE_PROCESSING) && !storage_failed) {
            if (transcribe_saved(wav_path)) { printk("Session: transcription failed; raw media kept\n"); }
        }
        atomic_set(&oido_state, 13);
        session_set_processing(false);
        transcript_upload_pending();
        printk("Session: processing finished; ready for next recording\n");
    }
}

static void transcribe(void *a, void *b, void *c)
{
    atomic_set(&oido_state, 1);
    extern char _ext_ram_heap_start[], _ext_ram_heap_end[];
    intptr_t mapped;
    size_t mapped_size;
    if (esp_psram_get_mapped_region(&mapped, &mapped_size) ||
        (uintptr_t)_ext_ram_heap_start < (uintptr_t)mapped ||
        (uintptr_t)_ext_ram_heap_end > (uintptr_t)mapped + mapped_size) {
        atomic_set(&oido_state, 2);
        printk("Oido: configured heap exceeds mapped PSRAM; transcription disabled\n");
        return;
    }
    raw_audio_loop();
}

void lablens_transcribe_start(void)
{
    session_gpio_init();
    k_thread_create(&inference_thread, inference_stack, K_THREAD_STACK_SIZEOF(inference_stack),
                    transcribe, NULL, NULL, NULL, 10, K_FP_REGS, K_NO_WAIT);
}
