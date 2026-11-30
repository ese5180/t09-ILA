/* Session video: OV3660 JPEG frames written as an MJPEG AVI on the SD card. */
#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/fs/fs.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/printk.h>
#include "camera.h"
#include "transcript_store.h"
#include "wifi_upload.h"

#if IS_ENABLED(CONFIG_LABLENS_CAMERA)
#include <zephyr/cache.h>
#include <zephyr/video/video.h>

#define WIDTH 320
#define HEIGHT 240
#define NUM_BUFS 3
#define AVI_HEADER 224 /* RIFF + hdrl list + movi list header */
#define FRAME_MS (1000 / CONFIG_LABLENS_CAMERA_FPS)

static const struct device *const cam = DEVICE_DT_GET(DT_CHOSEN(zephyr_camera));
static const struct device *const sensor = DEVICE_DT_GET(DT_NODELABEL(ov3660));
static struct video_buffer *bufs[NUM_BUFS];
static bool tried, ready, running;
K_THREAD_STACK_DEFINE(camera_stack, 4096);
static struct k_thread camera_thread;
static const atomic_t *session_recording;
static struct fs_file_t video;
static char path[40];
static int write_err;
static uint32_t frames, dropped, movi_bytes, max_frame, first_ts, last_ts;
static uint64_t first_frame_session_ms;
static bool first_frame_offset_valid;
static char live_session[9];
static uint64_t last_live_frame_ms;

/* The DVP interface sizes DMA buffers from its own format, and its JPEG size is
 * zero. Give it a 240x240 RGB565 size (115200 B per buffer), then switch only the
 * sensor to 320x240 JPEG. The LCD_CAM ends each transfer at VSYNC, so a frame
 * occupies the start of a buffer and its end is the JPEG EOI marker. */
static int setup(void)
{
    if (!device_is_ready(cam) || !device_is_ready(sensor)) {
        printk("Camera: DVP ready=%d, OV3660 ready=%d; check startup errors\n",
               device_is_ready(cam), device_is_ready(sensor));
        return -ENODEV;
    }
    struct video_format fmt = {.type = VIDEO_BUF_TYPE_OUTPUT,
        .pixelformat = VIDEO_PIX_FMT_RGB565, .width = 240, .height = 240};
    int err = video_set_format(cam, &fmt);
    if (err) { return err; }
    struct video_format jpeg = {.type = VIDEO_BUF_TYPE_OUTPUT,
        .pixelformat = VIDEO_PIX_FMT_JPEG, .width = WIDTH, .height = HEIGHT};
    err = video_set_format(sensor, &jpeg);
    if (err) { return err; }
    struct video_control quality = {.id = VIDEO_CID_JPEG_COMPRESSION_QUALITY,
                                    .val = CONFIG_LABLENS_CAMERA_JPEG_QS};
    err = video_set_ctrl(sensor, &quality);
    if (err) { return err; }
    for (int i = 0; i < NUM_BUFS; i++) {
        bufs[i] = video_buffer_aligned_alloc(fmt.size, CONFIG_VIDEO_BUFFER_POOL_ALIGN, K_NO_WAIT);
        if (!bufs[i]) {
            printk("Camera: insufficient PSRAM for %u-byte frame buffer %d\n", fmt.size, i + 1);
            for (int j = 0; j < i; j++) { video_buffer_release(bufs[j]); bufs[j] = NULL; }
            return -ENOMEM;
        }
        bufs[i]->type = VIDEO_BUF_TYPE_OUTPUT;
    }
    printk("Camera ready: %ux%u MJPEG, %d fps, %d x %u-byte PSRAM buffers\n",
           WIDTH, HEIGHT, CONFIG_LABLENS_CAMERA_FPS, NUM_BUFS, fmt.size);
    return 0;
}

static uint8_t *put32(uint8_t *p, uint32_t v) { sys_put_le32(v, p); return p + 4; }
static uint8_t *put16(uint8_t *p, uint16_t v) { sys_put_le16(v, p); return p + 2; }
static uint8_t *tag(uint8_t *p, const char *s) { memcpy(p, s, 4); return p + 4; }

/* RIFF size stays 0 until the recording closes, so a partial file is never uploaded.
 * No idx1 is written here; the PC receiver appends one. */
static void avi_header(uint8_t h[AVI_HEADER], bool final)
{
    uint32_t usec = FRAME_MS * 1000;
    if (final && frames > 1) {
        usec = (uint32_t)((uint64_t)(last_ts - first_ts) * 1000 / (frames - 1));
    }
    if (!usec) { usec = 1; }
    uint8_t *p = h;
    memset(h, 0, AVI_HEADER);
    p = tag(p, "RIFF"); p = put32(p, final ? AVI_HEADER - 8 + movi_bytes : 0); p = tag(p, "AVI ");
    p = tag(p, "LIST"); p = put32(p, 192); p = tag(p, "hdrl");
    p = tag(p, "avih"); p = put32(p, 56);
    p = put32(p, usec); p = put32(p, (uint32_t)((uint64_t)max_frame * 1000000 / usec));
    p = put32(p, 0); p = put32(p, 0); p = put32(p, frames); p = put32(p, 0); p = put32(p, 1);
    p = put32(p, max_frame); p = put32(p, WIDTH); p = put32(p, HEIGHT); p += 16;
    p = tag(p, "LIST"); p = put32(p, 116); p = tag(p, "strl");
    p = tag(p, "strh"); p = put32(p, 56);
    p = tag(p, "vids"); p = tag(p, "MJPG"); p = put32(p, 0); p = put16(p, 0); p = put16(p, 0);
    p = put32(p, 0); p = put32(p, usec); p = put32(p, 1000000); p = put32(p, 0);
    p = put32(p, frames); p = put32(p, max_frame); p = put32(p, UINT32_MAX); p = put32(p, 0);
    p = put16(p, 0); p = put16(p, 0); p = put16(p, WIDTH); p = put16(p, HEIGHT);
    p = tag(p, "strf"); p = put32(p, 40);
    p = put32(p, 40); p = put32(p, WIDTH); p = put32(p, HEIGHT); p = put16(p, 1); p = put16(p, 24);
    p = tag(p, "MJPG"); p = put32(p, WIDTH * HEIGHT * 3); p += 16;
    p = tag(p, "LIST"); p = put32(p, 4 + movi_bytes); p = tag(p, "movi");
    __ASSERT_NO_MSG(p == h + AVI_HEADER);
}

/* Returns the JPEG length (SOI..EOI) at the start of the buffer, or 0 if incomplete. */
static size_t jpeg_length(const uint8_t *data, size_t size)
{
    if (size < 4 || data[0] != 0xFF || data[1] != 0xD8) { return 0; }
    for (const uint8_t *p = data + 2; (p = memchr(p, 0xFF, data + size - 1 - p)); p++) {
        if (p[1] == 0xD9) { return p + 2 - data; }
    }
    return 0;
}

static int write_frame(const uint8_t *jpeg, size_t len)
{
    static const uint8_t pad;
    uint8_t chunk[8];
    memcpy(chunk, "00dc", 4);
    sys_put_le32(len, chunk + 4);
    storage_take();
    ssize_t n = fs_write(&video, chunk, 8);
    if (n == 8) { n = fs_write(&video, jpeg, len) == len ? 8 : -EIO; }
    if (n == 8 && (len & 1)) { n = fs_write(&video, &pad, 1) == 1 ? 8 : -EIO; }
    /* Sync about every three seconds so a crash loses little video. */
    if (n == 8 && frames % (3 * CONFIG_LABLENS_CAMERA_FPS) == 0) { n = fs_sync(&video) ? -EIO : 8; }
    storage_give();
    if (n != 8) { return n < 0 ? n : -ENOSPC; }
    movi_bytes += 8 + len + (len & 1);
    return 0;
}

static void camera_main(void *a, void *b, void *c)
{
    bool warned = false;
    int64_t started = k_uptime_get();
    int64_t last_report = started, last_frame = started;
    while (atomic_get(session_recording) && !write_err) {
        struct video_buffer *vbuf;
        if (video_dequeue(cam, &vbuf, K_MSEC(500))) {
            if (k_uptime_get() - last_report >= 5000) {
                printk("Camera: waiting for frame, last received %lld ms ago\n",
                       (long long)(k_uptime_get() - last_frame));
                last_report = k_uptime_get();
            }
            if (!frames && !warned && k_uptime_get() - started > 3000) {
                printk("Camera: no frames yet; check the camera ribbon\n");
                warned = true;
            }
            continue;
        }
        last_frame = k_uptime_get();
        if (!frames || vbuf->timestamp - last_ts >= FRAME_MS) {
            sys_cache_data_invd_range(vbuf->buffer, vbuf->bytesused);
            size_t len = jpeg_length(vbuf->buffer, vbuf->bytesused);
            if (!len) {
                dropped++;
            } else {
                bool first_frame = frames == 0;
                uint64_t frame_session_ms = first_frame ? transcript_elapsed_ms() : 0;
                write_err = write_frame(vbuf->buffer, len);
                if (write_err) {
                    /* Keep the existing storage-error handling below. */
                } else {
                    if (first_frame) {
                        first_ts = vbuf->timestamp;
                        first_frame_session_ms = frame_session_ms;
                        first_frame_offset_valid = true;
                    }
                    last_ts = vbuf->timestamp;
                    frames++;
                    max_frame = MAX(max_frame, len);
                    uint64_t now_ms = transcript_elapsed_ms();
                    /* Preserve the full-rate SD recording; preview is capped at
                     * about 3 fps to keep hotspot traffic bounded. */
                    if (last_live_frame_ms == UINT64_MAX || now_ms - last_live_frame_ms >= 333) {
                        wifi_live_frame(live_session, frames - 1, (uint32_t)now_ms,
                                        vbuf->buffer, len);
                        last_live_frame_ms = now_ms;
                    }
                }
            }
        }
        video_enqueue(cam, vbuf);
        if (k_uptime_get() - last_report >= 10000) {
            printk("Camera: capturing, %u frames, %u bytes saved\n",
                   (unsigned)frames, (unsigned)movi_bytes);
            last_report = k_uptime_get();
        }
    }
    if (write_err) { printk("Camera: SD write failed (%d); video stopped\n", write_err); }
}

int camera_start(const atomic_t *recording)
{
    if (running) { return -EBUSY; }
    if (!tried) {
        tried = true;
        int err = setup();
        ready = !err;
        if (err) { printk("Camera unavailable (%d); sessions continue without video\n", err); }
    }
    if (!ready) { return -ENODEV; }
    int err = session_media_path(path, sizeof(path), ".AVI");
    if (err) { return err; }
    char receipt[40];
    strcpy(receipt, path);
    strcpy(strrchr(receipt, '.'), ".VOK");
    frames = dropped = movi_bytes = max_frame = 0;
    first_frame_session_ms = 0;
    first_frame_offset_valid = false;
    write_err = 0;
    uint8_t header[AVI_HEADER];
    avi_header(header, false);
    storage_take();
    struct fs_dirent receipt_info;
    if (!fs_stat(receipt, &receipt_info)) { fs_unlink(receipt); }
    fs_file_t_init(&video);
    err = fs_open(&video, path, FS_O_CREATE | FS_O_WRITE | FS_O_TRUNC);
    if (!err) {
        ssize_t n = fs_write(&video, header, sizeof(header));
        err = n == sizeof(header) ? fs_sync(&video) : (n < 0 ? n : -ENOSPC);
        if (err) { fs_close(&video); }
    }
    storage_give();
    if (err) { printk("Camera: cannot create %s (%d)\n", path, err); return err; }
    const char *name = strrchr(path, '/') ? strrchr(path, '/') + 1 : path;
    if (strlen(name) >= 8) {
        memcpy(live_session, name, 8);
        live_session[8] = '\0';
    } else {
        memcpy(live_session, "S0000000", 9);
    }
    last_live_frame_ms = UINT64_MAX;
    for (int i = 0; i < NUM_BUFS && !err; i++) { err = video_enqueue(cam, bufs[i]); }
    if (!err) { err = video_stream_start(cam, VIDEO_BUF_TYPE_OUTPUT); }
    if (err) {
        printk("Camera: start failed (%d)\n", err);
        video_stream_stop(cam, VIDEO_BUF_TYPE_OUTPUT);
        struct video_buffer *vbuf;
        while (!video_dequeue(cam, &vbuf, K_NO_WAIT)) { }
        storage_take(); fs_close(&video); fs_unlink(path); storage_give();
        return err;
    }
    int live_err = wifi_live_start(live_session);
    if (live_err) {
        printk("Camera: live preview unavailable (%d); recording to SD continues\n", live_err);
    } else {
        printk("Camera: live preview active for %s on UDP 8081\n", live_session);
    }
    session_recording = recording;
    running = true;
    /* Above Oido inference (10) so frames are written while text is decoded. */
    k_thread_create(&camera_thread, camera_stack, K_THREAD_STACK_SIZEOF(camera_stack),
                    camera_main, NULL, NULL, NULL, 8, 0, K_NO_WAIT);
    printk("Camera: recording %s\n", path);
    return 0;
}

void camera_release(void)
{
    if (running) { return; }
    for (int i = 0; i < NUM_BUFS; i++) {
        if (bufs[i]) { video_buffer_release(bufs[i]); bufs[i] = NULL; }
    }
    tried = ready = false;
}

bool camera_video_start_offset_ms(uint64_t *offset_ms)
{
    if (!offset_ms || !first_frame_offset_valid) { return false; }
    *offset_ms = first_frame_session_ms;
    return true;
}

int camera_finish(void)
{
    if (!running) { return 0; }
    k_thread_join(&camera_thread, K_FOREVER);
    wifi_live_stop(live_session);
    running = false;
    /* Stream stop returns every queued and active buffer to the output queue. */
    video_stream_stop(cam, VIDEO_BUF_TYPE_OUTPUT);
    struct video_buffer *vbuf;
    while (!video_dequeue(cam, &vbuf, K_NO_WAIT)) { }
    int err = write_err;
    if (!err && !frames) { err = -ENODATA; }
    storage_take();
    if (!err) {
        uint8_t header[AVI_HEADER];
        avi_header(header, true);
        err = fs_seek(&video, 0, FS_SEEK_SET);
        if (!err) { err = fs_write(&video, header, sizeof(header)) == sizeof(header) ? 0 : -EIO; }
        if (!err) { err = fs_sync(&video); }
    }
    int closed = fs_close(&video);
    storage_give();
    if (!err) { err = closed; }
    printk("Camera %s: %s, %u frames, %u bad frames (%d)\n", err ? "save failed" : "saved",
           path, (unsigned)frames, (unsigned)dropped, err);
    return err;
}

#else
int camera_start(const atomic_t *recording) { return -ENOTSUP; }
int camera_finish(void) { return 0; }
void camera_release(void) { }
bool camera_video_start_offset_ms(uint64_t *offset_ms)
{
    (void)offset_ms;
    return false;
}
#endif
