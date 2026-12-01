/* Local-hotspot HTTP upload. Configuration is saved privately in device settings. */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/fs/fs.h>
#include <zephyr/net/socket.h>
#include <zephyr/net/net_compat.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/dhcpv4.h>
#include <zephyr/net/net_mgmt.h>
#include <zephyr/net/wifi_mgmt.h>
#include <zephyr/settings/settings.h>
#include <zephyr/shell/shell.h>
#include <zephyr/drivers/hwinfo.h>
#include <zephyr/multi_heap/shared_multi_heap.h>
#include <zephyr/sys/byteorder.h>
#include "wifi_upload.h"

#define LIVE_PORT 8081
#define LIVE_CHUNK 1100
#define LIVE_HEADER_SIZE 25
#define LIVE_PACKET_SIZE (LIVE_HEADER_SIZE + 32 + LIVE_CHUNK)
#define LIVE_ANNOUNCE 1
#define LIVE_FRAME 2
#define LIVE_STOP 3

static int live_socket = -1;
static char live_session[9];
static char live_token[65];
/* PSRAM keeps packet scratch off the nearly-full internal DRAM heap. */
static uint8_t live_packet_buffer[LIVE_PACKET_SIZE] __attribute__((section(".ext_ram.bss")));
K_MUTEX_DEFINE(live_lock);
static int64_t live_retry_after;
#define LIVE_FRAME_MAX 115200
static uint8_t *live_jpeg;
static size_t live_jpeg_len;
static uint32_t live_sequence, live_timestamp;
static bool live_pending;
static atomic_t live_worker_running;
K_SEM_DEFINE(live_ready, 0, 1);
K_THREAD_STACK_DEFINE(live_stack, 3072);
static struct k_thread live_thread;
static void live_worker(void *a, void *b, void *c);
K_MUTEX_DEFINE(upload_lock);
static atomic_t upload_paused;
static atomic_t device_state;

void wifi_status_start(void)
{
    /* Reuse the existing preview worker/stack even between recordings. */
    k_thread_create(&live_thread, live_stack, K_THREAD_STACK_SIZEOF(live_stack),
                    live_worker, NULL, NULL, NULL, 9, 0, K_NO_WAIT);
}

void wifi_status_set_state(int state)
{
    atomic_set(&device_state, state);
    k_sem_give(&live_ready);
}

void wifi_upload_set_paused(bool paused)
{
    atomic_set(&upload_paused, paused);
    k_sem_give(&live_ready);
}

bool wifi_upload_is_paused(void)
{
    return atomic_get(&upload_paused) != 0;
}

static struct upload_config {
    char ssid[33], password[64], host[16], token[65];
} config;
K_MUTEX_DEFINE(config_lock);
static bool valid(const struct upload_config *c)
{
    struct net_in_addr ip;
    size_t s = strnlen(c->ssid, sizeof(c->ssid));
    size_t p = strnlen(c->password, sizeof(c->password));
    size_t t = strnlen(c->token, sizeof(c->token));
    if (!s || s > 32 || p < 8 || p > 63 || t < 16 || t > 64 ||
        strnlen(c->host, sizeof(c->host)) >= sizeof(c->host)) { return false; }
    for (size_t i = 0; i < t; i++) {
        if (!((c->token[i] >= '0' && c->token[i] <= '9') ||
              (c->token[i] >= 'a' && c->token[i] <= 'f'))) { return false; }
    }
    return zsock_inet_pton(AF_INET, c->host, &ip) == 1;
}
static int load_config(const char *name, size_t len, settings_read_cb read_cb, void *arg)
{
    if (strcmp(name, "config") || len != sizeof(config)) { return -ENOENT; }
    struct upload_config c;
    if (read_cb(arg, &c, sizeof(c)) != sizeof(c) || !valid(&c)) { return -EINVAL; }
    k_mutex_lock(&config_lock, K_FOREVER); config = c; k_mutex_unlock(&config_lock);
    return 0;
}
SETTINGS_STATIC_HANDLER_DEFINE(upload, "upload", NULL, load_config, NULL, NULL);

static int cmd_wifi_setup(const struct shell *sh, size_t argc, char **argv)
{
    struct upload_config c = {0};
    if (strlen(argv[1]) > 32 || strlen(argv[2]) > 63 || strlen(argv[3]) > 15 ||
        strlen(argv[4]) > 64) { return -EINVAL; }
    strcpy(c.ssid, argv[1]); strcpy(c.password, argv[2]);
    strcpy(c.host, argv[3]); strcpy(c.token, argv[4]);
    if (!valid(&c)) { shell_error(sh, "Need SSID, WPA2 password, PC IPv4 and hex token (16-64 chars)"); return -EINVAL; }
    int err = settings_save_one("upload/config", &c, sizeof(c));
    if (!err) {
        k_mutex_lock(&config_lock, K_FOREVER); config = c; k_mutex_unlock(&config_lock);
        size_t t = strlen(c.token);
        shell_print(sh, "Upload settings saved: SSID \"%s\", receiver %s:8080, token %u chars ending %s.",
                    c.ssid, c.host, (unsigned)t, c.token + t - 4);
        shell_print(sh, "Check these against the receiver, then run wifi_test. Restart before changing hotspots.");
    }
    return err;
}
SHELL_CMD_ARG_REGISTER(wifi_setup, NULL, "wifi_setup \"SSID\" \"password\" PC_IP hex_token", cmd_wifi_setup, 5, 0);

static struct net_mgmt_event_callback wifi_debug_callback;
static bool wifi_debug_registered;

static void wifi_debug_event(struct net_mgmt_event_callback *cb, uint64_t event,
                             struct net_if *iface)
{
    ARG_UNUSED(iface);
    if (!cb->info || cb->info_length < sizeof(struct wifi_status)) {
        printk("Wi-Fi debug: %s event without status\n",
               event == NET_EVENT_WIFI_CONNECT_RESULT ? "connect" : "disconnect");
        return;
    }
    const struct wifi_status *result = cb->info;
    if (event == NET_EVENT_WIFI_CONNECT_RESULT) {
        printk("Wi-Fi debug: connect result=%d (%s)\n", result->status,
               wifi_conn_status_txt(result->conn_status));
    } else if (event == NET_EVENT_WIFI_DISCONNECT_RESULT) {
        printk("Wi-Fi debug: disconnect reason=%d (%s)\n", result->status,
               wifi_disconn_reason_txt(result->disconn_reason));
    }
}

static int connect_hotspot(const struct upload_config *c, bool cancellable)
{
    if (cancellable && wifi_upload_is_paused()) { return -ECANCELED; }
    struct net_if *iface = net_if_get_wifi_sta();
    if (!iface) { printk("Wi-Fi debug: station interface unavailable\n"); return -ENODEV; }
    if (!wifi_debug_registered) {
        net_mgmt_init_event_callback(&wifi_debug_callback, wifi_debug_event,
                                     NET_EVENT_WIFI_CONNECT_RESULT | NET_EVENT_WIFI_DISCONNECT_RESULT);
        net_mgmt_add_event_callback(&wifi_debug_callback);
        wifi_debug_registered = true;
    }
    struct wifi_iface_status status = {0};
    net_mgmt(NET_REQUEST_WIFI_IFACE_STATUS, iface, &status, sizeof(status));
    if (status.state >= WIFI_STATE_ASSOCIATED && status.state <= WIFI_STATE_COMPLETED &&
        net_if_ipv4_get_global_addr(iface, NET_ADDR_PREFERRED)) { return 0; }
    struct wifi_connect_req_params params = {
        .ssid = (const uint8_t *)c->ssid, .ssid_length = strlen(c->ssid),
        .psk = (const uint8_t *)c->password, .psk_length = strlen(c->password),
        .security = WIFI_SECURITY_TYPE_PSK, .mfp = WIFI_MFP_OPTIONAL,
        .channel = WIFI_CHANNEL_ANY, .band = WIFI_FREQ_BAND_2_4_GHZ, .timeout = 20,
    };
    int err = net_mgmt(NET_REQUEST_WIFI_CONNECT, iface, &params, sizeof(params));
    printk("Wi-Fi debug: connect request=%d (2.4 GHz, PSK); starting DHCP\n", err);
    if (err && err != -EALREADY) { return err; }
    net_dhcpv4_start(iface);
    int previous_state = -1;
    for (int i = 0; i < 100; i++) {
        if (cancellable && wifi_upload_is_paused()) {
            net_mgmt(NET_REQUEST_WIFI_DISCONNECT, iface, NULL, 0);
            return -ECANCELED;
        }
        status.state = WIFI_STATE_UNKNOWN;
        int status_err = net_mgmt(NET_REQUEST_WIFI_IFACE_STATUS, iface, &status, sizeof(status));
        struct net_in_addr *ip = net_if_ipv4_get_global_addr(iface, NET_ADDR_PREFERRED);
        if (status.state != previous_state || i % 20 == 0) {
            char address[16] = "not assigned";
            if (ip) { zsock_inet_ntop(AF_INET, ip, address, sizeof(address)); }
            printk("Wi-Fi debug: %d.%02d s status=%d state=%d (%s) IP=%s channel=%u RSSI=%d dBm\n",
                   i / 4, (i % 4) * 25, status_err, status.state,
                   wifi_state_txt(status.state), address, status.channel, status.rssi);
            previous_state = status.state;
        }
        if (status.state >= WIFI_STATE_ASSOCIATED && status.state <= WIFI_STATE_COMPLETED &&
            ip) { return 0; }
        k_sleep(K_MSEC(250));
    }
    printk("Wi-Fi debug: timed out; disconnecting after final status above\n");
    net_mgmt(NET_REQUEST_WIFI_DISCONNECT, iface, NULL, 0);
    return -ETIMEDOUT;
}
static int cmd_wifi_status(const struct shell *sh, size_t argc, char **argv)
{
    struct net_if *iface = net_if_get_wifi_sta();
    if (!iface) { shell_error(sh, "Wi-Fi interface unavailable"); return -ENODEV; }
    struct wifi_iface_status status = {0};
    int err = net_mgmt(NET_REQUEST_WIFI_IFACE_STATUS, iface, &status, sizeof(status));
    struct net_in_addr *ip = net_if_ipv4_get_global_addr(iface, NET_ADDR_PREFERRED);
    char address[16] = "not assigned";
    if (ip) { zsock_inet_ntop(AF_INET, ip, address, sizeof(address)); }
    k_mutex_lock(&config_lock, K_FOREVER);
    shell_print(sh, "Wi-Fi state=%d, IP=%s, receiver=%s:8080, configured=%s",
                status.state, address, config.host, valid(&config) ? "yes" : "no");
    k_mutex_unlock(&config_lock);
    return err;
}
SHELL_CMD_ARG_REGISTER(wifi_status, NULL, "Show Wi-Fi IP and receiver without secrets", cmd_wifi_status, 1, 0);

/* Large uploads outrun the small TX buffer pool (NET_BUF_TX_COUNT). Zephyr then
 * fails the send with ENOBUFS/ENOMEM/EAGAIN instead of blocking, so wait for the
 * pool to drain and retry; give up only after 15 s without any progress. */
static int send_all(int sock, const char *buf, size_t len, bool cancellable)
{
    int64_t stalled_since = 0;
    while (len) {
        if (cancellable && wifi_upload_is_paused()) { return -ECANCELED; }
        int n = zsock_send(sock, buf, len, cancellable ? ZSOCK_MSG_DONTWAIT : 0);
        if (n > 0) {
            buf += n; len -= n;
            stalled_since = 0;
            continue;
        }
        int err = n ? errno : EIO;
        if (err != ENOBUFS && err != ENOMEM && err != EAGAIN) { return -err; }
        if (!stalled_since) { stalled_since = k_uptime_get(); }
        if (k_uptime_get() - stalled_since > 15000) { return -err; }
        k_sleep(K_MSEC(20));
    }
    return 0;
}

/* TCP connection to the receiver; nonblocking connect bounds an unreachable computer. */
static int open_receiver(const struct upload_config *c, int *out, bool cancellable)
{
    if (cancellable && wifi_upload_is_paused()) { return -ECANCELED; }
    int sock = zsock_socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (sock < 0) { return -errno; }
    struct zsock_timeval timeout = {.tv_sec = 8};
    zsock_setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
    zsock_setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    struct sockaddr_in addr = {.sin_family = AF_INET, .sin_port = htons(8080)};
    zsock_inet_pton(AF_INET, c->host, &addr.sin_addr);
    int err = 0;
    zsock_fcntl(sock, ZVFS_F_SETFL, ZVFS_O_NONBLOCK);
    if (zsock_connect(sock, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        if (errno != EINPROGRESS) { err = -errno; }
        else {
            struct zsock_pollfd pollfd = {.fd = sock, .events = ZSOCK_POLLOUT};
            int64_t deadline = k_uptime_get() + 8000;
            int ready = 0;
            do {
                if (cancellable && wifi_upload_is_paused()) { err = -ECANCELED; break; }
                ready = zsock_poll(&pollfd, 1, 100);
                if (ready < 0) { err = -errno; break; }
            } while (!ready && k_uptime_get() < deadline);
            if (!err && !ready) { err = -ETIMEDOUT; }
            if (!err) {
                int error = 0; socklen_t len = sizeof(error);
                if (zsock_getsockopt(sock, SOL_SOCKET, SO_ERROR, &error, &len)) { err = -errno; }
                else { err = -error; }
            }
        }
    }
    zsock_fcntl(sock, ZVFS_F_SETFL, 0);
    if (err) { zsock_close(sock); return err; }
    *out = sock;
    return 0;
}

/* Reads the HTTP status line; returns the status code or a negative error. */
static int read_status(int sock, bool cancellable, int timeout_ms)
{
    char line[64];
    size_t used = 0;
    int64_t deadline = k_uptime_get() + timeout_ms;
    while (used < sizeof(line) - 1) {
        if (cancellable && wifi_upload_is_paused()) { return -ECANCELED; }
        int n = zsock_recv(sock, line + used, 1, ZSOCK_MSG_DONTWAIT);
        if (n < 0 && errno == EAGAIN) {
            if (k_uptime_get() >= deadline) { return -ETIMEDOUT; }
            k_sleep(K_MSEC(20));
            continue;
        }
        if (n <= 0) { return n ? -errno : -EIO; }
        if (line[used++] == '\n') { break; }
    }
    line[used] = 0;
    int status = 0;
    return sscanf(line, "HTTP/%*s %d", &status) == 1 ? status : -EPROTO;
}

static int device_id(char device[33])
{
    uint8_t id[16];
    ssize_t idlen = hwinfo_get_device_id(id, sizeof(id));
    if (idlen <= 0) { return -ENODEV; }
    for (int i = 0; i < idlen; i++) { snprintf(device + i * 2, 3, "%02x", id[i]); }
    return 0;
}

/* Each AVI request has a bounded body and waits for the laptop's ACK. */
static int upload_video(const struct upload_config *c, const char *device, const char *name,
                        struct fs_file_t *file, unsigned total)
{
    char buffer[512];
    int64_t next_report = 0;
    for (unsigned offset = 0; offset < total;) {
        unsigned length = MIN(4096U, total - offset);
        int sock;
        int err = open_receiver(c, &sock, true);
        if (err) {
            printk("Wi-Fi: %s connect at %u/%u failed (%d)\n", name, offset, total, err);
            return err;
        }
        /* Bound queued TCP payload separately from the fragment pool, leaving
         * room for packet copies, protocol headers and other network traffic. */
        int send_window = sizeof(buffer);
        if (zsock_setsockopt(sock, SOL_SOCKET, SO_SNDBUF, &send_window, sizeof(send_window))) {
            err = -errno;
            zsock_close(sock);
            printk("Wi-Fi: %s send buffer setup failed (%d)\n", name, err);
            return err;
        }
        int n = snprintf(buffer, sizeof(buffer),
            "PUT /upload/%s/%s HTTP/1.1\r\nHost: %s:8080\r\nAuthorization: Bearer %s\r\n"
            "Content-Range: bytes %u-%u/%u\r\nContent-Length: %u\r\nConnection: close\r\n\r\n",
            device, name, c->host, c->token, offset, offset + length - 1, total, length);
        err = n < 0 || n >= sizeof(buffer) ? -EOVERFLOW : send_all(sock, buffer, n, true);
        if (err) { printk("Wi-Fi: %s header at %u/%u failed (%d)\n", name, offset, total, err); }
        for (unsigned left = length; left && !err;) {
            ssize_t got = fs_read(file, buffer, MIN(left, sizeof(buffer)));
            if (got <= 0) { err = got ? got : -EIO; break; }
            err = send_all(sock, buffer, got, true);
            if (err) { printk("Wi-Fi: %s body at %u/%u failed (%d)\n", name, offset + length - left, total, err); }
            left -= got;
            k_sleep(K_MSEC(2));
        }
        if (!err) {
            struct zsock_timeval timeout = {.tv_sec = 60};
            zsock_setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
            int status = read_status(sock, true, 60000);
            int expected = offset + length == total ? 201 : 200;
            err = status == expected ? 0 : status < 0 ? status : -EPROTO;
            if (err) { printk("Wi-Fi: %s ACK at %u/%u returned %d (expected %d)\n", name, offset, total, status, expected); }
        }
        zsock_close(sock);
        if (err) { return err; }
        offset += length;
        if (offset == total || k_uptime_get() >= next_report) {
            printk("Upload: %s acknowledged %u/%u bytes (%u%%)\n",
                   name, offset, total, (unsigned)((uint64_t)offset * 100 / total));
            next_report = k_uptime_get() + 2000;
        }
    }
    return 0;
}

static int upload_file(const char *path)
{
    if (wifi_upload_is_paused()) { return -ECANCELED; }
    struct upload_config c;
    k_mutex_lock(&config_lock, K_FOREVER); c = config; k_mutex_unlock(&config_lock);
    if (!valid(&c)) { printk("Wi-Fi: configure wifi_setup before uploading\n"); return -ENOENT; }
    int err = connect_hotspot(&c, true);
    if (err) { return err; }
    struct fs_dirent info;
    err = fs_stat(path, &info);
    if (err) { return err; }
    printk("Upload: file size %u bytes\n", (unsigned)info.size);
    const char *name = strrchr(path, '/') + 1;
    const char *dot = strrchr(name, '.');
    bool audio = dot && !strcmp(dot, ".WAV");
    bool video = dot && !strcmp(dot, ".AVI");
    char device[33];
    err = device_id(device);
    if (err) { return err; }
    struct fs_file_t file;
    fs_file_t_init(&file);
    err = fs_open(&file, path, FS_O_READ);
    if (err) { return err; }
    if (video) {
        err = upload_video(&c, device, name, &file, info.size);
        fs_close(&file);
        return err;
    }
    int sock;
    err = open_receiver(&c, &sock, true);
    if (err) { fs_close(&file); return err; }
    char buffer[1024];
    int n = snprintf(buffer, sizeof(buffer),
        "PUT /upload/%s/%s HTTP/1.1\r\nHost: %s:8080\r\n"
        "Authorization: Bearer %s\r\nContent-Type: %s\r\n"
        "Content-Length: %u\r\nConnection: close\r\n\r\n",
        device, name, c.host, c.token,
        video ? "video/x-msvideo" : audio ? "audio/wav" : "text/plain", (unsigned)info.size);
    err = n >= sizeof(buffer) ? -EOVERFLOW : send_all(sock, buffer, n, true);
    ssize_t r = 0;
    size_t sent = 0;
    int64_t next_report = 0;
    while (!err && (r = fs_read(&file, buffer, sizeof(buffer))) > 0) {
        err = send_all(sock, buffer, r, true);
        if (err) { break; }
        sent += r;
        if (sent == info.size || k_uptime_get() >= next_report) {
            printk("Upload: %s sent %u/%u bytes\n", name, (unsigned)sent, (unsigned)info.size);
            next_report = k_uptime_get() + 2000;
        }
    }
    if (!err && r < 0) { err = r; }
    if (!err) {
        /* Large audio/video files are hashed and synced on the PC before it replies. */
        struct zsock_timeval timeout = {.tv_sec = audio || video ? 60 : 8};
        zsock_setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
        int status = read_status(sock, true, audio || video ? 60000 : 8000);
        if (status < 0) { err = status; }
        else if (status != 200 && status != 201) {
            printk("Wi-Fi: receiver rejected %s with HTTP %d\n", name, status);
            err = -EPROTO;
        }
    }
    zsock_close(sock); fs_close(&file);
    return err;
}

int wifi_upload_file(const char *path)
{
    k_mutex_lock(&upload_lock, K_FOREVER);
    printk("Upload: START %s\n", path);
    int err = upload_file(path);
    if (err == -ECANCELED) { printk("Upload: PAUSED %s; transfer closed, original on SD\n", path); }
    printk("Upload: END %s (%d)\n", path, err);
    k_mutex_unlock(&upload_lock);
    return err;
}

/* Step-by-step connection check without recording or uploading anything. */
static int http_get(const struct upload_config *c, const char *target, bool auth)
{
    int sock;
    int err = open_receiver(c, &sock, false);
    if (err) { return err; }
    char request[192];
    int n = snprintf(request, sizeof(request),
        "GET %s HTTP/1.1\r\nHost: %s:8080\r\n%s%s%sConnection: close\r\n\r\n",
        target, c->host, auth ? "Authorization: Bearer " : "", auth ? c->token : "", auth ? "\r\n" : "");
    err = n >= sizeof(request) ? -EOVERFLOW : send_all(sock, request, n, false);
    if (!err) { err = read_status(sock, false, 8000); }
    zsock_close(sock);
    return err;
}

static int cmd_wifi_test(const struct shell *sh, size_t argc, char **argv)
{
    struct upload_config c;
    k_mutex_lock(&config_lock, K_FOREVER); c = config; k_mutex_unlock(&config_lock);
    if (!valid(&c)) { shell_error(sh, "1/4 FAIL: no saved settings; run wifi_setup"); return -ENOENT; }
    shell_print(sh, "1/4 OK: settings for \"%s\", receiver %s:8080", c.ssid, c.host);
    shell_print(sh, "2/4 Joining hotspot (up to 25 s)...");
    int err = connect_hotspot(&c, false);
    if (err) {
        shell_error(sh, "2/4 FAIL (%d): no association or IP. Check the exact SSID (iPhone names use a curly '), "
                    "password, Maximize Compatibility, and keep the Personal Hotspot screen open.", err);
        return err;
    }
    char address[16] = "?";
    struct net_in_addr *ip = net_if_ipv4_get_global_addr(net_if_get_wifi_sta(), NET_ADDR_PREFERRED);
    if (ip) { zsock_inet_ntop(AF_INET, ip, address, sizeof(address)); }
    shell_print(sh, "2/4 OK: joined, board IP %s", address);
    int status = http_get(&c, "/health", false);
    if (status != 200) {
        shell_error(sh, "3/4 FAIL (%d): receiver unreachable. Is transcript_receiver.py running, is %s the "
                    "PC's current ipconfig address, and does Windows Firewall allow Python?", status, c.host);
        return status < 0 ? status : -EPROTO;
    }
    shell_print(sh, "3/4 OK: receiver answered /health");
    status = http_get(&c, "/auth", true);
    if (status == 401) {
        shell_error(sh, "4/4 FAIL: token rejected; rerun wifi_setup with the token the receiver prints");
        return -EACCES;
    }
    if (status != 200) {
        shell_error(sh, "4/4 FAIL (%d): unexpected reply; update tools/transcript_receiver.py", status);
        return status < 0 ? status : -EPROTO;
    }
    shell_print(sh, "4/4 OK: token accepted. Wi-Fi upload path works.");
    return 0;
}
SHELL_CMD_ARG_REGISTER(wifi_test, NULL, "Check hotspot, receiver and token step by step", cmd_wifi_test, 1, 0);

/* The packet format is shared with tools/lablens_live_demo.py:
 * magic, type, 8-byte session ID, frame sequence, session time (ms), fragment
 * index/count, 32-byte upload token, then JPEG bytes. No stream traffic is sent
 * unless the receiver's configured token is exactly 32 characters. */
static size_t live_packet(uint8_t *packet, uint8_t type, const char *session_id,
			  uint32_t sequence, uint32_t timestamp_ms,
			  uint16_t index, uint16_t count, const uint8_t *payload, size_t len)
{
	memcpy(packet, "LLCV", 4);
	packet[4] = type;
	memcpy(packet + 5, session_id, 8);
	sys_put_be32(sequence, packet + 13);
	sys_put_be32(timestamp_ms, packet + 17);
	sys_put_be16(index, packet + 21);
	sys_put_be16(count, packet + 23);
	memcpy(packet + LIVE_HEADER_SIZE, live_token, 32);
	if (len) { memcpy(packet + LIVE_HEADER_SIZE + 32, payload, len); }
	return LIVE_HEADER_SIZE + 32 + len;
}

/* Best-effort authenticated status heartbeat on the existing UDP port.
 * LLST | token[32] | state:u8 | paused:u8 | uptime:u32 BE | device_id[32].
 * No reconnects, retries, new thread or additional persistent socket. */
static void send_device_status(int state, bool paused)
{
    struct upload_config c;
    if (k_mutex_lock(&config_lock, K_NO_WAIT)) { return; }
    c = config;
    k_mutex_unlock(&config_lock);
    if (!valid(&c) || strlen(c.token) != 32) { return; }
    struct net_if *iface = net_if_get_wifi_sta();
    if (!iface || !net_if_ipv4_get_global_addr(iface, NET_ADDR_PREFERRED)) { return; }
    struct wifi_iface_status status = {0};
    if (net_mgmt(NET_REQUEST_WIFI_IFACE_STATUS, iface, &status, sizeof(status)) ||
        status.state < WIFI_STATE_ASSOCIATED || status.state > WIFI_STATE_COMPLETED) { return; }

    uint8_t packet[74] = {0};
    memcpy(packet, "LLST", 4);
    memcpy(packet + 4, c.token, 32);
    packet[36] = state;
    packet[37] = paused;
    sys_put_be32(k_uptime_get_32(), packet + 38);
    char id[33] = {0};
    if (device_id(id)) { return; }
    memcpy(packet + 42, id, strlen(id));

    if (live_socket >= 0) {
        (void)zsock_send(live_socket, packet, sizeof(packet), ZSOCK_MSG_DONTWAIT);
        return;
    }
    int sock = zsock_socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock < 0) { return; }
    struct sockaddr_in addr = {.sin_family = AF_INET, .sin_port = htons(LIVE_PORT)};
    zsock_inet_pton(AF_INET, c.host, &addr.sin_addr);
    (void)zsock_sendto(sock, packet, sizeof(packet), ZSOCK_MSG_DONTWAIT,
                     (struct sockaddr *)&addr, sizeof(addr));
    zsock_close(sock);
}

int wifi_live_start(const char *session_id)
{
	if (atomic_get(&live_worker_running)) { return -EBUSY; }
	struct upload_config c;
	k_mutex_lock(&config_lock, K_FOREVER); c = config; k_mutex_unlock(&config_lock);
	if (!valid(&c) || strlen(c.token) != 32 || strlen(session_id) != 8) { return -EINVAL; }
	struct net_if *iface = net_if_get_wifi_sta();
	struct wifi_iface_status status = {0};
	if (!iface || net_mgmt(NET_REQUEST_WIFI_IFACE_STATUS, iface, &status, sizeof(status)) ||
	    status.state < WIFI_STATE_ASSOCIATED || status.state > WIFI_STATE_COMPLETED ||
	    !net_if_ipv4_get_global_addr(iface, NET_ADDR_PREFERRED)) { return -ENETDOWN; }
	k_mutex_lock(&live_lock, K_FOREVER);
	if (live_socket >= 0) { zsock_close(live_socket); live_socket = -1; }
	memcpy(live_session, session_id, 9);
	memcpy(live_token, c.token, 33);
	live_socket = zsock_socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	if (live_socket < 0) { int err = -errno; k_mutex_unlock(&live_lock); return err; }
	struct sockaddr_in addr = {.sin_family = AF_INET, .sin_port = htons(LIVE_PORT)};
	zsock_inet_pton(AF_INET, c.host, &addr.sin_addr);
	if (zsock_connect(live_socket, (struct sockaddr *)&addr, sizeof(addr))) {
		int err = -errno; zsock_close(live_socket); live_socket = -1;
		k_mutex_unlock(&live_lock); return err;
	}
	zsock_fcntl(live_socket, ZVFS_F_SETFL, ZVFS_O_NONBLOCK);
	live_jpeg = shared_multi_heap_aligned_alloc(SMH_REG_ATTR_EXTERNAL, 16, LIVE_FRAME_MAX);
	if (!live_jpeg) {
		zsock_close(live_socket); live_socket = -1;
		k_mutex_unlock(&live_lock); return -ENOMEM;
	}
	live_pending = false;
	live_retry_after = 0;
	atomic_set(&live_worker_running, 1);
	uint8_t packet[LIVE_HEADER_SIZE + 32];
	size_t len = live_packet(packet, LIVE_ANNOUNCE, live_session, 0, 0, 0, 0, NULL, 0);
	(void)zsock_send(live_socket, packet, len, 0);
	k_mutex_unlock(&live_lock);
	return 0;
}

void wifi_live_frame(const char *session_id, uint32_t sequence, uint32_t timestamp_ms,
		     const uint8_t *jpeg, size_t jpeg_len)
{
	if (!jpeg || !jpeg_len || jpeg_len > LIVE_FRAME_MAX) { return; }
	if (k_mutex_lock(&live_lock, K_NO_WAIT)) { return; }
	/* Copy one frame, then return the DMA buffer immediately. Never queue a backlog. */
	if (live_socket >= 0 && !live_pending && !strcmp(session_id, live_session) &&
	    k_uptime_get() >= live_retry_after) {
		memcpy(live_jpeg, jpeg, jpeg_len);
		live_jpeg_len = jpeg_len;
		live_sequence = sequence; live_timestamp = timestamp_ms;
		live_pending = true;
		k_sem_give(&live_ready);
	}
	k_mutex_unlock(&live_lock);
}

static void live_send_frame(void)
{
	const uint8_t *jpeg = live_jpeg;
	size_t jpeg_len = live_jpeg_len;
	uint32_t sequence = live_sequence, timestamp_ms = live_timestamp;
	uint16_t count = (uint16_t)((jpeg_len + LIVE_CHUNK - 1) / LIVE_CHUNK);
	if (!count) { return; }
	uint8_t *packet = live_packet_buffer;
	/* Repeat the authenticated announce before each frame, so a receiver that
	 * starts late or misses a UDP datagram can still acquire this session. */
	size_t n = live_packet(packet, LIVE_ANNOUNCE, live_session, sequence, timestamp_ms, 0, 0, NULL, 0);
	(void)zsock_send(live_socket, packet, n, 0);
	for (uint16_t i = 0; i < count; i++) {
		if (!atomic_get(&live_worker_running)) { break; }
		size_t offset = (size_t)i * LIVE_CHUNK;
		size_t part = MIN(LIVE_CHUNK, jpeg_len - offset);
		n = live_packet(packet, LIVE_FRAME, live_session, sequence, timestamp_ms, i, count,
				jpeg + offset, part);
		if (zsock_send(live_socket, packet, n, 0) < 0) {
			int err = errno;
			/* Drop preview frames briefly so SD capture can keep draining buffers. */
			live_retry_after = k_uptime_get() + 2000;
			printk("Preview: send failed (%d); retrying in 2 s, SD capture continues\n", err);
			break;
		}
		/* Let the Wi-Fi TX pool drain between UDP fragments. */
		k_sleep(K_MSEC(5));
	}
}

static void live_worker(void *a, void *b, void *c)
{
	int previous_state = -1;
	bool previous_paused = false;
	int64_t next_status = 0;
	for (;;) {
		k_sem_take(&live_ready, K_MSEC(2000));
		k_mutex_lock(&live_lock, K_FOREVER);
		int state = atomic_get(&device_state);
		bool paused = wifi_upload_is_paused();
		if (state != previous_state || paused != previous_paused || k_uptime_get() >= next_status) {
			send_device_status(state, paused);
			previous_state = state;
			previous_paused = paused;
			next_status = k_uptime_get() + 2000;
		}
		if (atomic_get(&live_worker_running) && live_pending) { live_send_frame(); }
		live_pending = false;
		k_mutex_unlock(&live_lock);
	}
}

void wifi_live_stop(const char *session_id)
{
	if (strcmp(session_id, live_session)) { return; }
	if (atomic_cas(&live_worker_running, 1, 0)) {
		k_sem_give(&live_ready);
	}
	/* The shared worker checks the recording flag between fragments. Taking
	 * its lock waits for any in-flight preview before releasing its buffer. */
	k_mutex_lock(&live_lock, K_FOREVER);
	live_pending = false;
	if (live_jpeg) { shared_multi_heap_free(live_jpeg); live_jpeg = NULL; }
	if (live_socket >= 0 && !strcmp(session_id, live_session)) {
		uint8_t packet[LIVE_HEADER_SIZE + 32];
		size_t len = live_packet(packet, LIVE_STOP, live_session, 0, 0, 0, 0, NULL, 0);
		for (int i = 0; i < 3; i++) {
			(void)zsock_send(live_socket, packet, len, 0);
			k_sleep(K_MSEC(10));
		}
		zsock_close(live_socket); live_socket = -1;
	}
	k_mutex_unlock(&live_lock);
}
