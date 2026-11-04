/* SPDX-License-Identifier: Apache-2.0
 * Zephyr microphone/camera capture and authenticated Wi-Fi receiver transport.
 */
#include "pdm_esp32s3.h"
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/hwinfo.h>
#include <zephyr/drivers/video.h>
#include <zephyr/data/json.h>
#include <zephyr/logging/log.h>
#include <zephyr/multi_heap/shared_multi_heap.h>
#include <zephyr/net/http/client.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/socket.h>
#include <zephyr/net/sntp.h>
#include <zephyr/net/tls_credentials.h>
#include <zephyr/random/random.h>
#include <zephyr/shell/shell.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/clock.h>
#include <zephyr/video/video.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

#if defined(CONFIG_LABLENS_BUILD_CHECK)
static const char receiver_ca[] = "build-check-only-not-a-certificate";
#elif __has_include("receiver_ca.local.h")
#include "receiver_ca.local.h"
#else
static const char receiver_ca[] = "";
#endif

LOG_MODULE_REGISTER(lablens_sensing, LOG_LEVEL_INF);
#define AUDIO_BYTES 32000
#define FRAME_BYTES (320 * 240 * 2)
#define CA_TAG 42
#define LEASE_MS 4000

struct control { char session[33]; bool audio; bool camera; int64_t refreshed; };
struct packet { void *data; size_t size; bool audio; char session[33]; uint32_t sequence; int64_t capture_us; };
struct reply { char body[513]; size_t used; int status; };
struct control_json { char *session_id; bool audio; bool camera; };
static const struct json_obj_descr control_descr[] = {
 JSON_OBJ_DESCR_PRIM(struct control_json, session_id, JSON_TOK_STRING),
 JSON_OBJ_DESCR_PRIM(struct control_json, audio, JSON_TOK_TRUE),
 JSON_OBJ_DESCR_PRIM(struct control_json, camera, JSON_TOK_TRUE),
};
K_MUTEX_DEFINE(control_lock);
K_MSGQ_DEFINE(audio_queue, sizeof(struct packet), 4, 4);
K_MSGQ_DEFINE(frame_queue, sizeof(struct packet), 1, 4);
static struct control requested;
static char device_id[40], boot_id[17];
static atomic_t paused, audio_drops, frame_drops, upload_errors, clock_ready;
static struct k_thread control_thread, audio_thread, video_thread, upload_thread;
K_THREAD_STACK_DEFINE(control_stack, 8192);
K_THREAD_STACK_DEFINE(audio_stack, 3072);
K_THREAD_STACK_DEFINE(video_stack, 3072);
K_THREAD_STACK_DEFINE(upload_stack, 10240);
static const struct gpio_dt_spec led = GPIO_DT_SPEC_GET(DT_ALIAS(led0), gpios);

static int64_t now_us(void) { return k_ticks_to_us_floor64(k_uptime_ticks()); }

static struct control snapshot(void)
{
 struct control state;
 k_mutex_lock(&control_lock, K_FOREVER);
 state = requested;
 k_mutex_unlock(&control_lock);
 if (atomic_get(&paused) || k_uptime_get() - state.refreshed > LEASE_MS) state.audio = state.camera = false;
 return state;
}

static bool same_session(const struct control *state, const struct packet *packet)
{
 return (packet->audio ? state->audio : state->camera) && !strcmp(state->session, packet->session);
}

static void update_recording_led(struct k_work *work);
K_WORK_DELAYABLE_DEFINE(recording_led, update_recording_led);

static void update_recording_led(struct k_work *work)
{
 ARG_UNUSED(work);
 struct control state = snapshot();
 if (gpio_is_ready_dt(&led)) gpio_pin_set_dt(&led, state.audio || state.camera);
 k_work_reschedule(&recording_led, K_MSEC(100));
}

static void release_packet(struct packet *packet)
{
 if (packet->data) shared_multi_heap_free(packet->data);
 packet->data = NULL;
}

static int response_cb(struct http_response *rsp, enum http_final_call final, void *user)
{
 ARG_UNUSED(final);
 struct reply *reply = user;
 reply->status = rsp->http_status_code;
 if (rsp->body_frag_len > sizeof(reply->body) - 1 - reply->used) return -EMSGSIZE;
 memcpy(reply->body + reply->used, rsp->body_frag_start, rsp->body_frag_len);
 reply->used += rsp->body_frag_len;
 reply->body[reply->used] = 0;
 return 0;
}

static int connect_receiver(void)
{
 char port[8];
 snprintf(port, sizeof(port), "%d", CONFIG_LABLENS_RECEIVER_PORT);
 struct zsock_addrinfo hints = {.ai_family = AF_INET, .ai_socktype = SOCK_STREAM};
 struct zsock_addrinfo *addresses;
 int err = zsock_getaddrinfo(CONFIG_LABLENS_RECEIVER_HOST, port, &hints, &addresses);
 if (err) return -EHOSTUNREACH;
 bool tls = IS_ENABLED(CONFIG_LABLENS_RECEIVER_TLS);
 int sock = zsock_socket(AF_INET, SOCK_STREAM, tls ? IPPROTO_TLS_1_2 : IPPROTO_TCP);
 if (sock < 0) { zsock_freeaddrinfo(addresses); return -errno; }
 struct timeval timeout = {.tv_sec = 3};
 zsock_setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
 zsock_setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
 if (tls) {
  sec_tag_t tags[] = {CA_TAG};
  int verify = TLS_PEER_VERIFY_REQUIRED;
  if (zsock_setsockopt(sock, SOL_TLS, TLS_SEC_TAG_LIST, tags, sizeof(tags)) ||
      zsock_setsockopt(sock, SOL_TLS, TLS_PEER_VERIFY, &verify, sizeof(verify)) ||
      zsock_setsockopt(sock, SOL_TLS, TLS_HOSTNAME, CONFIG_LABLENS_RECEIVER_HOST,
                       strlen(CONFIG_LABLENS_RECEIVER_HOST))) {
   err = -errno;
   goto done;
  }
 }
 /* Zephyr bounds TCP/TLS connect using the configured socket timeouts. */
 err = zsock_connect(sock, addresses->ai_addr, addresses->ai_addrlen);
 if (err) err = -errno;
done:
 zsock_freeaddrinfo(addresses);
 if (err) { zsock_close(sock); return err; }
 return sock;
}

static int request(const char *route, const struct packet *packet, struct reply *reply)
{
 if (IS_ENABLED(CONFIG_LABLENS_RECEIVER_TLS) && !atomic_get(&clock_ready)) return -EAGAIN;
 int sock = connect_receiver();
 if (sock < 0) return sock;
 uint8_t receive[768];
 char authorization[256], device[64], boot[48], session[64], sequence[48], capture[64];
 char health[180];
 char port[8];
 snprintf(port, sizeof(port), "%d", CONFIG_LABLENS_RECEIVER_PORT);
 snprintf(authorization, sizeof(authorization), "Authorization: Bearer %s\r\n", CONFIG_LABLENS_RECEIVER_TOKEN);
 snprintf(device, sizeof(device), "X-Device-ID: %s\r\n", device_id);
 snprintf(boot, sizeof(boot), "X-Boot-ID: %s\r\n", boot_id);
 snprintf(session, sizeof(session), "X-Session-ID: %s\r\n", packet ? packet->session : "");
 snprintf(sequence, sizeof(sequence), "X-Sequence: %u\r\n", packet ? packet->sequence : 0);
 snprintf(capture, sizeof(capture), "X-Capture-Us: %lld\r\n", packet ? packet->capture_us : now_us());
 snprintf(health, sizeof(health), "X-Local-Paused: %ld\r\nX-Audio-Dropped: %ld\r\nX-Frame-Dropped: %ld\r\nX-Upload-Errors: %ld\r\n",
          (long)atomic_get(&paused), (long)atomic_get(&audio_drops),
          (long)atomic_get(&frame_drops), (long)atomic_get(&upload_errors));
 const char *headers[] = {authorization, device, boot, session, sequence, capture,
                         health, "Connection: close\r\n", "X-Sample-Rate: 16000\r\n", NULL};
 struct http_request req = {
  .method = packet ? HTTP_POST : HTTP_GET, .url = route, .host = CONFIG_LABLENS_RECEIVER_HOST,
  .port = port, .protocol = "HTTP/1.1", .header_fields = headers,
  .content_type_value = packet ? (packet->audio ? "application/octet-stream" : "application/x-rgb565be") : NULL,
  .payload = packet ? packet->data : NULL, .payload_len = packet ? packet->size : 0,
  .response = response_cb, .recv_buf = receive, .recv_buf_len = sizeof(receive),
 };
 memset(reply, 0, sizeof(*reply));
 int err = http_client_req(sock, &req, 3500, reply);
 zsock_close(sock);
 return err < 0 ? err : reply->status;
}

static bool valid_session(const char *text)
{
 if (strlen(text) != 32) return false;
 for (const char *p = text; *p; ++p) if (!((*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'f'))) return false;
 return true;
}

static void control_main(void *a, void *b, void *c)
{
 ARG_UNUSED(a); ARG_UNUSED(b); ARG_UNUSED(c);
 char route[100];
 snprintf(route, sizeof(route), "/v1/control?device_id=%s", device_id);
 int64_t last_time_attempt = -30000;
 int64_t last_error_log = -10000;
 while (1) {
  if (IS_ENABLED(CONFIG_LABLENS_RECEIVER_TLS) && !atomic_get(&clock_ready) &&
      k_uptime_get() - last_time_attempt > 30000) {
   last_time_attempt = k_uptime_get();
   struct sntp_time time;
   if (!sntp_simple("time.google.com", 2500, &time) && time.seconds > 1700000000) {
    struct timespec ts = {.tv_sec = time.seconds};
    if (!sys_clock_settime(SYS_CLOCK_REALTIME, &ts)) atomic_set(&clock_ready, 1);
   } else LOG_WRN("SNTP unavailable; HTTPS waits for valid time");
  }
  struct reply reply;
  int status = request(route, NULL, &reply);
  if (status == 200) {
   struct control_json json;
   int64_t found = json_obj_parse(reply.body, reply.used, control_descr, ARRAY_SIZE(control_descr), &json);
   if (found == 7 && (valid_session(json.session_id) || (!*json.session_id && !json.audio && !json.camera))) {
    k_mutex_lock(&control_lock, K_FOREVER);
    snprintf(requested.session, sizeof(requested.session), "%s", json.session_id);
    requested.audio = json.audio;
    requested.camera = json.camera;
    requested.refreshed = k_uptime_get();
    k_mutex_unlock(&control_lock);
   }
  } else if (k_uptime_get() - last_error_log >= 10000) {
   last_error_log = k_uptime_get();
   LOG_WRN("Receiver control unavailable: %d (check Wi-Fi, time, CA and token)", status);
  }
  k_sleep(K_MSEC(500));
 }
}

static void audio_main(void *a, void *b, void *c)
{
 ARG_UNUSED(a); ARG_UNUSED(b); ARG_UNUSED(c);
 bool running = false;
 uint32_t sequence = 0;
 while (1) {
  struct control state = snapshot();
  if (!state.audio) {
   if (running) lablens_pdm_stop();
   running = false;
   k_sleep(K_MSEC(50));
   continue;
  }
  if (!running) {
   int err = lablens_pdm_start();
   if (err) { LOG_ERR("PDM start failed: %d", err); k_sleep(K_SECONDS(2)); continue; }
   running = true;
  }
  struct packet packet = {.size = AUDIO_BYTES, .audio = true, .sequence = ++sequence};
  snprintf(packet.session, sizeof(packet.session), "%s", state.session);
  packet.data = shared_multi_heap_alloc(SMH_REG_ATTR_EXTERNAL, AUDIO_BYTES);
  size_t used = 0;
  int64_t started = now_us();
  if (packet.data) while (used < AUDIO_BYTES) {
   void *block;
   size_t size;
   if (lablens_pdm_read(&block, &size)) break;
   if (!size || size > AUDIO_BYTES - used) { lablens_pdm_free(block); break; }
   memcpy((uint8_t *)packet.data + used, block, size);
   used += size;
   lablens_pdm_free(block);
  }
  int64_t ended = now_us();
  packet.capture_us = ended - 1000000;
  struct control current = snapshot();
  if (!packet.data || used != AUDIO_BYTES || ended - started > 1500000 || !same_session(&current, &packet)) {
   release_packet(&packet);
   atomic_inc(&audio_drops);
   lablens_pdm_stop(); running = false;
   continue;
  }
  if (k_msgq_put(&audio_queue, &packet, K_NO_WAIT)) {
   release_packet(&packet);
   atomic_inc(&audio_drops);
  }
 }
}

static void video_main(void *a, void *b, void *c)
{
 ARG_UNUSED(a); ARG_UNUSED(b); ARG_UNUSED(c);
 const struct device *camera = DEVICE_DT_GET(DT_CHOSEN(zephyr_camera));
 if (!device_is_ready(camera) || !device_is_ready(DEVICE_DT_GET(DT_NODELABEL(ov3660)))) {
  LOG_ERR("OV3660/DVP device not ready; audio and BLE remain available"); return;
 }
 struct video_format fmt = {.type = VIDEO_BUF_TYPE_OUTPUT, .pixelformat = VIDEO_PIX_FMT_RGB565,
                            .width = 320, .height = 240};
 if (video_set_format(camera, &fmt)) { LOG_ERR("Camera format failed"); return; }
 struct video_buffer *buffers[3];
 for (size_t i = 0; i < ARRAY_SIZE(buffers); ++i) {
  buffers[i] = video_buffer_aligned_alloc(fmt.size, 32, K_NO_WAIT);
  if (!buffers[i]) {
   while (i) video_buffer_release(buffers[--i]);
   LOG_ERR("Camera buffer allocation failed"); return;
  }
  buffers[i]->type = VIDEO_BUF_TYPE_OUTPUT;
 }
 bool running = false;
 uint32_t sequence = 0;
 int64_t last_frame = -1000;
 while (1) {
  struct control state = snapshot();
  if (!state.camera) {
   if (running) {
    video_stream_stop(camera, VIDEO_BUF_TYPE_OUTPUT);
    video_driver_flush(camera, true);
    struct video_buffer *unused;
    while (!video_dequeue(camera, &unused, K_NO_WAIT)) { }
   }
   running = false;
   k_sleep(K_MSEC(50));
   continue;
  }
  if (!running) {
   int err = 0;
   for (size_t i = 0; i < ARRAY_SIZE(buffers); ++i) {
    err = video_enqueue(camera, buffers[i]);
    if (err) break;
   }
   if (!err) err = video_stream_start(camera, VIDEO_BUF_TYPE_OUTPUT);
   if (err) {
    video_driver_flush(camera, true);
    struct video_buffer *unused;
    while (!video_dequeue(camera, &unused, K_NO_WAIT)) { }
    LOG_ERR("Camera start failed: %d", err); k_sleep(K_SECONDS(2)); continue;
   }
   running = true;
  }
  struct video_buffer *frame;
  int err = video_dequeue(camera, &frame, K_MSEC(500));
  if (err) {
   LOG_WRN("Camera capture timeout/error: %d", err);
   video_stream_stop(camera, VIDEO_BUF_TYPE_OUTPUT);
   video_driver_flush(camera, true);
   while (!video_dequeue(camera, &frame, K_NO_WAIT)) { }
   running = false;
   continue;
  }
  if (k_uptime_get() - last_frame >= 1000 / CONFIG_LABLENS_CAMERA_FPS && frame->bytesused == FRAME_BYTES) {
   last_frame = k_uptime_get();
   struct packet packet = {.size = FRAME_BYTES, .sequence = ++sequence};
   snprintf(packet.session, sizeof(packet.session), "%s", state.session);
   /* Driver timestamp is DMA completion time in uptime milliseconds (32-bit wrap). */
   packet.capture_us = now_us() - (uint32_t)(k_uptime_get_32() - frame->timestamp) * 1000LL;
   packet.data = shared_multi_heap_alloc(SMH_REG_ATTR_EXTERNAL, FRAME_BYTES);
   if (packet.data) memcpy(packet.data, frame->buffer, FRAME_BYTES);
   struct control current = snapshot();
   if (!packet.data || !same_session(&current, &packet)) {
    release_packet(&packet); atomic_inc(&frame_drops);
   } else {
    struct packet stale;
    if (!k_msgq_get(&frame_queue, &stale, K_NO_WAIT)) { release_packet(&stale); atomic_inc(&frame_drops); }
    if (k_msgq_put(&frame_queue, &packet, K_NO_WAIT)) { release_packet(&packet); atomic_inc(&frame_drops); }
   }
  }
  if (video_enqueue(camera, frame)) {
   LOG_ERR("Camera requeue failed");
   video_stream_stop(camera, VIDEO_BUF_TYPE_OUTPUT);
   video_driver_flush(camera, true);
   struct video_buffer *unused;
   while (!video_dequeue(camera, &unused, K_NO_WAIT)) { }
   running = false;
  }
 }
}

static void upload_main(void *a, void *b, void *c)
{
 ARG_UNUSED(a); ARG_UNUSED(b); ARG_UNUSED(c);
 int64_t last_report = 0;
 while (1) {
  for (int kind = 0; kind < 2; ++kind) {
   struct packet packet;
   struct k_msgq *queue = kind == 0 ? &audio_queue : &frame_queue;
   if (k_msgq_get(queue, &packet, K_NO_WAIT)) continue;
   struct control current = snapshot();
   if (same_session(&current, &packet) && now_us() - packet.capture_us < (packet.audio ? 5000000 : 1500000)) {
    struct reply reply;
    int status = request(packet.audio ? "/v1/audio" : "/v1/frame", &packet, &reply);
    if (status != 200) { atomic_inc(&upload_errors); LOG_WRN("Media upload failed: %d", status); }
   } else atomic_inc(packet.audio ? &audio_drops : &frame_drops);
   release_packet(&packet);
  }
  if (k_uptime_get() - last_report > 10000) {
   last_report = k_uptime_get();
   LOG_INF("Drops audio=%ld frames=%ld; upload errors=%ld", (long)atomic_get(&audio_drops),
           (long)atomic_get(&frame_drops), (long)atomic_get(&upload_errors));
  }
  k_sleep(K_MSEC(10));
 }
}

static int cmd_pause(const struct shell *sh, size_t argc, char **argv)
{
 ARG_UNUSED(argc); ARG_UNUSED(argv);
 atomic_set(&paused, 1);
 if (gpio_is_ready_dt(&led)) gpio_pin_set_dt(&led, 0);
 shell_print(sh, "Capture paused locally"); return 0;
}
static int cmd_resume(const struct shell *sh, size_t argc, char **argv)
{
 ARG_UNUSED(argc); ARG_UNUSED(argv);
 atomic_clear(&paused);
 shell_print(sh, "Dashboard control enabled"); return 0;
}
SHELL_STATIC_SUBCMD_SET_CREATE(capture_commands,
 SHELL_CMD(pause, NULL, "Stop capture locally", cmd_pause),
 SHELL_CMD(resume, NULL, "Allow dashboard recording", cmd_resume), SHELL_SUBCMD_SET_END);
SHELL_CMD_REGISTER(capture, &capture_commands, "LabLens recording control", NULL);

void lablens_sensing_start(void)
{
 size_t token_len = strlen(CONFIG_LABLENS_RECEIVER_TOKEN);
 if (token_len < 32 || token_len > 200) { LOG_ERR("Configure receiver token using tools/configure_sensing.py"); return; }
 for (const char *p = CONFIG_LABLENS_RECEIVER_TOKEN; *p; ++p) if (*p <= 32 || *p >= 127) return;
 if (!IS_ENABLED(CONFIG_LABLENS_RECEIVER_TLS) && !IS_ENABLED(CONFIG_LABLENS_ALLOW_HTTP)) {
  LOG_ERR("HTTP requires explicit CONFIG_LABLENS_ALLOW_HTTP"); return;
 }
 if (IS_ENABLED(CONFIG_LABLENS_RECEIVER_TLS)) {
  if (!*receiver_ca || tls_credential_add(CA_TAG, TLS_CREDENTIAL_CA_CERTIFICATE, receiver_ca, sizeof(receiver_ca))) {
   LOG_ERR("Receiver CA missing or invalid"); return;
  }
 }
 uint8_t id[12];
 ssize_t count = hwinfo_get_device_id(id, sizeof(id));
 if (count <= 0) { LOG_ERR("Stable device ID unavailable"); return; }
 snprintf(device_id, sizeof(device_id), "xiao-");
 for (int i = 0; i < count; ++i) snprintf(device_id + 5 + i * 2, sizeof(device_id) - 5 - i * 2, "%02x", id[i]);
 snprintf(boot_id, sizeof(boot_id), "%08x%08x", sys_rand32_get(), sys_rand32_get());
 if (gpio_is_ready_dt(&led)) gpio_pin_configure_dt(&led, GPIO_OUTPUT_INACTIVE);
 k_work_reschedule(&recording_led, K_NO_WAIT);
 k_thread_create(&control_thread, control_stack, K_THREAD_STACK_SIZEOF(control_stack), control_main, NULL, NULL, NULL, 7, 0, K_NO_WAIT);
 k_thread_create(&audio_thread, audio_stack, K_THREAD_STACK_SIZEOF(audio_stack), audio_main, NULL, NULL, NULL, 6, 0, K_NO_WAIT);
 k_thread_create(&video_thread, video_stack, K_THREAD_STACK_SIZEOF(video_stack), video_main, NULL, NULL, NULL, 7, 0, K_NO_WAIT);
 k_thread_create(&upload_thread, upload_stack, K_THREAD_STACK_SIZEOF(upload_stack), upload_main, NULL, NULL, NULL, 8, 0, K_NO_WAIT);
 LOG_INF("Zephyr sensing device=%s boot=%s; waiting for dashboard Start", device_id, boot_id);
}
