/* Continuous onboard PDM capture and Oido v2B streaming transcription. */
#include <string.h>
#include <ff.h>
#include <esp_psram.h>
#include <zephyr/kernel.h>
#include <zephyr/drivers/i2s.h>
#include <zephyr/fs/fs.h>
#include <zephyr/multi_heap/shared_multi_heap.h>
#include <zephyr/sys/crc.h>
#include <zephyr/sys/atomic.h>
#include "tinyasr.h"
#include "tasr_nemo.h"
#include "tasr_seg.h"

#define FRAME_BYTES 640
#define MODEL_BYTES 5931424
#define MODEL_CRC 0x02e97df9u
K_HEAP_DEFINE(fast_heap, 65536);
K_MEM_SLAB_DEFINE(mic_slab, FRAME_BYTES, 16, 4);
K_THREAD_STACK_DEFINE(capture_stack, 4096);
K_THREAD_STACK_DEFINE(inference_stack, 16384);
static struct k_thread capture_thread, inference_thread;
static struct k_msgq audio;
static atomic_t capture_failed;
static FATFS fat;
static struct fs_mount_t mount = {
    .type = FS_FATFS, .mnt_point = "/SD:", .fs_data = &fat,
    .flags = FS_MOUNT_FLAG_READ_ONLY,
};

/* The model and large work buffers live in the board's external PSRAM. */
static void *model_alloc(size_t bytes, int kind)
{
    size_t size = MAX(bytes, 16) + 16;
    uint32_t *p = kind ? k_heap_aligned_alloc(&fast_heap, 16, size, K_NO_WAIT) : NULL;
    bool internal = p != NULL;
    if (!p) {
        p = shared_multi_heap_aligned_alloc(SMH_REG_ATTR_EXTERNAL, 16, size);
    }
    if (!p) {
        printk("Oido stopped: insufficient PSRAM for %u bytes\n", (unsigned)bytes);
        atomic_set(&capture_failed, 1);
        k_thread_abort(k_current_get());
        CODE_UNREACHABLE;
    }
    p[0] = internal;
    memset(p + 4, 0, bytes);
    return p + 4;
}

static void model_free(void *pointer)
{
    if (!pointer) {
        return;
    }
    uint32_t *base = (uint32_t *)pointer - 4;
    if (base[0]) {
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
    int err = fs_mount(&mount);
    if (err || fs_stat("/SD:/oido_v2b.tnm", &info) || info.size != MODEL_BYTES) {
        printk("Oido: insert FAT32 microSD with oido_v2b.tnm (%u bytes); mount=%d\n",
               MODEL_BYTES, err);
        return NULL;
    }
    err = fs_open(&file, "/SD:/oido_v2b.tnm", FS_O_READ);
    if (err) {
        printk("Oido: cannot open model (%d)\n", err);
        return NULL;
    }
    uint8_t *blob = model_alloc(MODEL_BYTES, 0);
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
        .frame_clk_freq = 16000, .mem_slab = &mic_slab,
        .block_size = FRAME_BYTES, .timeout = 1000,
    };
    int err = device_is_ready(mic) ? i2s_configure(mic, I2S_DIR_RX, &cfg) : -ENODEV;
    if (!err) {
        err = i2s_trigger(mic, I2S_DIR_RX, I2S_TRIGGER_START);
    }
    unsigned frames = 0;
    int32_t dc = 0;
    while (!err && !atomic_get(&capture_failed)) {
        void *block;
        size_t bytes;
        err = i2s_read(mic, &block, &bytes);
        if (err) {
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
            if (frames++ >= 50) {
                /* Never conceal an audio gap if inference falls behind. */
                err = k_msgq_put(&audio, block, K_NO_WAIT);
            }
        }
        k_mem_slab_free(&mic_slab, block);
    }
    i2s_trigger(mic, I2S_DIR_RX, I2S_TRIGGER_DROP);
    atomic_set(&capture_failed, 1);
    printk("Oido capture stopped (%d); reset after resolving the error\n", err);
}

static void transcribe(void *a, void *b, void *c)
{
    extern char _ext_ram_heap_start[], _ext_ram_heap_end[];
    intptr_t mapped;
    size_t mapped_size;
    if (esp_psram_get_mapped_region(&mapped, &mapped_size) ||
        (uintptr_t)_ext_ram_heap_start < (uintptr_t)mapped ||
        (uintptr_t)_ext_ram_heap_end > (uintptr_t)mapped + mapped_size) {
        printk("Oido: configured heap exceeds mapped PSRAM; transcription disabled\n");
        return;
    }
    printk("Oido: loading v2B from microSD\n");
    uint8_t *blob = load_model();
    if (!blob) {
        return;
    }
    tasr_nemo_t *model = tasr_nemo_load(blob, MODEL_BYTES);
    tasr_nemo_stream_t *stream = model ? tasr_nemo_stream_new(model, 8, 64, NULL) : NULL;
    if (!stream) {
        printk("Oido: model initialization failed\n");
        return;
    }
    /* Eight seconds of capture headroom, twenty seconds per transcript segment. */
    char *queue = model_alloc(FRAME_BYTES * 400, 0);
    k_msgq_init(&audio, queue, FRAME_BYTES, 400);
    int16_t *utterance = model_alloc(16000 * 20 * sizeof(int16_t), 0);
    tasr_seg_t seg;
    tasr_seg_init(&seg, utterance, 16000 * 20);
    k_thread_create(&capture_thread, capture_stack, K_THREAD_STACK_SIZEOF(capture_stack),
                    capture, NULL, NULL, NULL, 4, 0, K_NO_WAIT);
    printk("Oido ready: listening continuously, 16 kHz mono; speak after one second\n");
    int fed = 0, hearing = 0;
    int16_t pcm[320];
    char text[2048], previous[2048] = "";
    while (!atomic_get(&capture_failed)) {
        if (k_msgq_get(&audio, pcm, K_SECONDS(2))) {
            continue;
        }
        int complete = tasr_seg_feed(&seg, pcm, 320);
        if (hearing && !seg.speech && !complete) {
            tasr_nemo_stream_reset(stream);
            fed = 0;
            previous[0] = 0;
        }
        hearing = seg.speech;
        if (!seg.speech && !complete) {
            continue;
        }
        int have = complete ? complete : seg.n;
        if (have > fed) {
            tasr_nemo_stream_feed(stream, utterance + fed, have - fed);
            fed = have;
            tasr_nemo_stream_text(stream, text, sizeof(text));
            if (strcmp(previous, text)) {
                printk("Partial: %s\n", text);
                strcpy(previous, text);
            }
        }
        if (complete) {
            tasr_nemo_stream_finish(stream, text, sizeof(text));
            printk("Transcript: %s\n", text);
            tasr_nemo_stream_reset(stream);
            tasr_seg_next(&seg);
            fed = hearing = 0;
            previous[0] = 0;
        }
    }
    printk("Oido stopped: capture failed or inference exceeded queue capacity\n");
}

void lablens_transcribe_start(void)
{
    k_thread_create(&inference_thread, inference_stack, K_THREAD_STACK_SIZEOF(inference_stack),
                    transcribe, NULL, NULL, NULL, 10, K_FP_REGS, K_NO_WAIT);
}
