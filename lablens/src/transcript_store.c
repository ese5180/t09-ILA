/* Persistent session text on the SD card; no PC connection required. */
#include <errno.h>
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/fs/fs.h>
#include <zephyr/shell/shell.h>
#include <zephyr/sys/byteorder.h>
#include "transcript_store.h"
#include "wifi_upload.h"

#define DIRECTORY "/SD:/SESSIONS"
static struct fs_file_t session;
static char filename[40];
static bool active, processing;
static int write_error;
static unsigned next_id = 1;
static int64_t started_ms;
static uint64_t stopped_elapsed;
static bool clock_stopped;

uint64_t transcript_elapsed_ms(void)
{
    return clock_stopped ? stopped_elapsed : k_uptime_get() - started_ms;
}
void session_stop_clock(void)
{
    stopped_elapsed = k_uptime_get() - started_ms;
    clock_stopped = true;
}
K_MUTEX_DEFINE(storage_lock);
static int upload_pending(void);

/* Other session writers (camera video) share the SD card through this lock. */
void storage_take(void) { k_mutex_lock(&storage_lock, K_FOREVER); }
void storage_give(void) { k_mutex_unlock(&storage_lock); }
void session_set_processing(bool busy)
{
    storage_take(); processing = busy; storage_give();
}

int session_media_path(char *out, size_t size, const char *extension)
{
    k_mutex_lock(&storage_lock, K_FOREVER);
    int err = active ? 0 : -EBADF;
    if (!err && strlen(filename) >= size) { err = -ENAMETOOLONG; }
    if (!err) {
        strcpy(out, filename);
        strcpy(strrchr(out, '.'), extension);
    }
    k_mutex_unlock(&storage_lock);
    return err;
}

/* Upload receipt: text and audio use .OK; session video uses .VOK. */
static void receipt_path(char *receipt, size_t size, const char *path)
{
    snprintf(receipt, size, "%s", path);
    bool video = !strcmp(strrchr(receipt, '.'), ".AVI");
    strcpy(strrchr(receipt, '.'), video ? ".VOK" : ".OK");
}

static int write_text(const char *text)
{
    if (write_error) { return write_error; }
    size_t size = strlen(text);
    ssize_t n = fs_write(&session, text, size);
    if (n != size) { write_error = n < 0 ? n : -ENOSPC; }
    return write_error;
}

/* Opens the next unused S<number> session; text and audio share one numbering. */
static int open_session(const char *extension)
{
    int err = active || processing ? -EBUSY : fs_mkdir(DIRECTORY);
    if (err == -EEXIST) { err = 0; }
    struct fs_dirent entry;
    /* Find an unused 8.3 filename, including after a reboot. Never truncate an old session. */
    while (!err) {
        if (next_id > 9999999) { err = -ENOSPC; break; }
        static const char *const extensions[] = {".WAV", ".AVI"};
        snprintf(filename, sizeof(filename), DIRECTORY "/S%07u.TXT", next_id++);
        int found = fs_stat(filename, &entry);
        for (int i = 0; found == -ENOENT && i < ARRAY_SIZE(extensions); i++) {
            char other[40];
            snprintf(other, sizeof(other), "%s", filename);
            strcpy(strrchr(other, '.'), extensions[i]);
            found = fs_stat(other, &entry);
        }
        if (found == -ENOENT) { break; }
        if (found) { err = found; }
    }
    if (!err) {
        strcpy(strrchr(filename, '.'), extension);
        fs_file_t_init(&session);
        err = fs_open(&session, filename, FS_O_CREATE | FS_O_WRITE);
    }
    if (!err) {
        /* Clear a stale receipt if numbering was reused after manual deletion. */
        char receipt[40];
        snprintf(receipt, sizeof(receipt), "%s", filename);
        strcpy(strrchr(receipt, '.'), ".OK");
        fs_unlink(receipt);
        active = true;
        started_ms = k_uptime_get();
        clock_stopped = false;
        write_error = 0;
    }
    return err;
}

int transcript_begin(void)
{
    k_mutex_lock(&storage_lock, K_FOREVER);
    int err = open_session(".TXT");
    if (!err) {
        char header[160];
        snprintf(header, sizeof(header),
                 "Firmware: %s\nStart uptime: %lld ms\n"
                 "Session is incomplete unless an END marker is present.\n\n",
                 CONFIG_MCUBOOT_IMGTOOL_SIGN_VERSION, (long long)k_uptime_get());
        err = write_text(header);
        if (!err) { err = fs_sync(&session); }
        if (err) { fs_close(&session); active = false; }
    }
    k_mutex_unlock(&storage_lock);
    if (err) { printk("SD: cannot start saved session (%d); microphone stays off\n", err); }
    else { printk("SD session: %s\n", filename); }
    return err;
}

/* Reuse the WAV's session number and recording clock, not the processing time. */
int transcript_from_audio(const char *wav_path, uint64_t video_start_offset_ms)
{
    k_mutex_lock(&storage_lock, K_FOREVER);
    int err = active ? -EBUSY : 0;
    if (!err && (strlen(wav_path) >= sizeof(filename) ||
                 strncmp(wav_path, DIRECTORY "/S", strlen(DIRECTORY) + 2) ||
                 !strrchr(wav_path, '.') || strcmp(strrchr(wav_path, '.'), ".WAV"))) {
        err = -EINVAL;
    }
    if (!err) {
        strcpy(filename, wav_path);
        strcpy(strrchr(filename, '.'), ".TXT");
        struct fs_dirent entry;
        int found = fs_stat(filename, &entry);
        err = found == -ENOENT ? 0 : found ? found : -EEXIST;
    }
    if (!err) {
        fs_file_t_init(&session);
        err = fs_open(&session, filename, FS_O_CREATE | FS_O_WRITE);
    }
    if (!err) {
        active = true;
        write_error = 0;
        char header[256];
        if (video_start_offset_ms != UINT64_MAX) {
            snprintf(header, sizeof(header), "Firmware: %s\nSource: %s\n"
                     "Transcribed after capture; timestamps refer to recording.\n"
                     "Video start offset: %llu ms\n\n",
                     CONFIG_MCUBOOT_IMGTOOL_SIGN_VERSION, wav_path,
                     (unsigned long long)video_start_offset_ms);
        } else {
            snprintf(header, sizeof(header), "Firmware: %s\nSource: %s\n"
                     "Transcribed after capture; timestamps refer to recording.\n\n",
                     CONFIG_MCUBOOT_IMGTOOL_SIGN_VERSION, wav_path);
        }
        err = write_text(header);
        if (!err) { err = fs_sync(&session); }
        if (err) { fs_close(&session); active = false; }
    }
    k_mutex_unlock(&storage_lock);
    return err;
}

int transcript_line(const char *text)
{
    k_mutex_lock(&storage_lock, K_FOREVER);
    int err = active ? write_text(text) : -EBADF;
    if (!err) { err = write_text("\n"); }
    if (!err) { err = fs_sync(&session); }
    if (err) { write_error = err; }
    k_mutex_unlock(&storage_lock);
    if (err) { printk("SD: transcript write failed (%d)\n", err); }
    return err;
}

int transcript_end(const char *result)
{
    k_mutex_lock(&storage_lock, K_FOREVER);
    int err = active ? write_error : -EBADF;
    if (active) {
        char timing[96];
        snprintf(timing, sizeof(timing), "\nSession elapsed: %llu ms\n",
                 (unsigned long long)transcript_elapsed_ms());
        if (!err) { err = write_text(timing); }
        if (!err) { err = write_text("\nEND: "); }
        if (!err) { err = write_text(result); }
        if (!err) { err = write_text("\n"); }
        if (!err) { err = fs_sync(&session); }
        int closed = fs_close(&session);
        if (!err) { err = closed; }
        active = false;
    }
    k_mutex_unlock(&storage_lock);
    printk("SD %s: %s (%d)\n", err ? "save failed" : "saved", filename, err);
    return err;
}

/* Raw-audio sessions: a 16-bit mono WAV at the configured microphone rate. The header sizes are zero until
 * audio_end() patches them, so an interrupted recording is never uploaded. */
static void wav_header(uint8_t h[44], uint32_t data_bytes)
{
    static const uint8_t base[44] = {
        'R','I','F','F', 0,0,0,0, 'W','A','V','E', 'f','m','t',' ', 16,0,0,0, 1,0, 1,0,
        0,0,0,0, 0,0,0,0, 2,0, 16,0, 'd','a','t','a', 0,0,0,0,
    };
    memcpy(h, base, 44);
    sys_put_le32(CONFIG_LABLENS_MIC_SAMPLE_RATE, h + 24);
    sys_put_le32(CONFIG_LABLENS_MIC_SAMPLE_RATE * 2, h + 28);
    if (data_bytes) { sys_put_le32(data_bytes + 36, h + 4); sys_put_le32(data_bytes, h + 40); }
}
static uint32_t audio_bytes, unsynced_bytes;

int audio_begin(void)
{
    k_mutex_lock(&storage_lock, K_FOREVER);
    int err = open_session(".WAV");
    if (!err) {
        uint8_t header[44];
        wav_header(header, 0);
        audio_bytes = unsynced_bytes = 0;
        ssize_t n = fs_write(&session, header, sizeof(header));
        err = n == sizeof(header) ? fs_sync(&session) : (n < 0 ? n : -ENOSPC);
        if (err) { fs_close(&session); active = false; }
    }
    k_mutex_unlock(&storage_lock);
    if (err) { printk("SD: cannot start audio session (%d); microphone stays off\n", err); }
    else { printk("SD session: %s (raw audio)\n", filename); }
    return err;
}

int audio_write(const void *data, size_t size)
{
    k_mutex_lock(&storage_lock, K_FOREVER);
    int err = active ? write_error : -EBADF;
    if (!err && audio_bytes + size > UINT32_MAX - 44) { err = -EFBIG; }
    if (!err) {
        ssize_t n = fs_write(&session, data, size);
        if (n != size) { err = n < 0 ? n : -ENOSPC; }
    }
    if (!err) {
        audio_bytes += size;
        unsynced_bytes += size;
        /* Flush about every five seconds so a crash loses little audio. */
        if (unsynced_bytes >= CONFIG_LABLENS_MIC_SAMPLE_RATE * 2 * 5) { err = fs_sync(&session); unsynced_bytes = 0; }
    }
    if (err) { write_error = err; }
    k_mutex_unlock(&storage_lock);
    if (err) { printk("SD: audio write failed (%d)\n", err); }
    return err;
}

int audio_end(void)
{
    k_mutex_lock(&storage_lock, K_FOREVER);
    int err = active ? write_error : -EBADF;
    if (active) {
        if (!err && !audio_bytes) { err = -ENODATA; }
        if (!err) {
            uint8_t header[44];
            wav_header(header, audio_bytes);
            err = fs_seek(&session, 0, FS_SEEK_SET);
            ssize_t n = err ? err : fs_write(&session, header, sizeof(header));
            if (!err && n != sizeof(header)) { err = n < 0 ? n : -EIO; }
        }
        if (!err) { err = fs_sync(&session); }
        int closed = fs_close(&session);
        if (!err) { err = closed; }
        active = false;
    }
    k_mutex_unlock(&storage_lock);
    printk("SD %s: %s, %u audio bytes (%d)\n", err ? "save failed" : "saved", filename,
           (unsigned)audio_bytes, err);
    return err;
}

/* True for S<7 digits>.TXT, .WAV or .AVI, the only files this firmware creates and deletes. */
static bool session_name(const struct fs_dirent *entry)
{
    if (entry->type != FS_DIR_ENTRY_FILE || strlen(entry->name) != 12 || entry->name[0] != 'S' ||
        (strcmp(entry->name + 8, ".TXT") && strcmp(entry->name + 8, ".WAV") &&
         strcmp(entry->name + 8, ".AVI"))) { return false; }
    for (int i = 1; i <= 7; i++) {
        if (!isdigit((unsigned char)entry->name[i])) { return false; }
    }
    return true;
}

/* Read-only browsing is deferred until the session ends to avoid delaying capture. */
static int cmd_sd_ls(const struct shell *sh, size_t argc, char **argv)
{
    const char *path = argc == 2 ? argv[1] : "/SD:";
    if (strcmp(path, "/SD:") && strncmp(path, "/SD:/", 5)) { return -EINVAL; }
    k_mutex_lock(&storage_lock, K_FOREVER);
    int err = active || processing ? -EBUSY : 0;
    struct fs_dir_t dir;
    struct fs_dirent entry;
    fs_dir_t_init(&dir);
    if (!err) { err = fs_opendir(&dir, path); }
    if (!err) {
        while (!(err = fs_readdir(&dir, &entry)) && entry.name[0]) {
            shell_print(sh, "%s %u %s", entry.type == FS_DIR_ENTRY_DIR ? "DIR" : "FILE",
                        (unsigned)entry.size, entry.name);
        }
        fs_closedir(&dir);
    }
    k_mutex_unlock(&storage_lock);
    if (err) { shell_error(sh, "SD list failed (%d); stop the session first", err); }
    return err;
}

static int cmd_sd_cat(const struct shell *sh, size_t argc, char **argv)
{
    if (strncmp(argv[1], DIRECTORY "/", strlen(DIRECTORY) + 1) || strstr(argv[1], "..")) {
        shell_error(sh, "Use a text file under " DIRECTORY);
        return -EINVAL;
    }
    k_mutex_lock(&storage_lock, K_FOREVER);
    int err = active || processing ? -EBUSY : 0;
    struct fs_file_t file;
    fs_file_t_init(&file);
    if (!err) { err = fs_open(&file, argv[1], FS_O_READ); }
    if (!err) {
        char buf[128];
        ssize_t n;
        while ((n = fs_read(&file, buf, sizeof(buf))) > 0) {
            shell_fprintf(sh, SHELL_NORMAL, "%.*s", (int)n, buf);
        }
        if (n < 0) { err = n; }
        fs_close(&file);
        shell_print(sh, "");
    }
    k_mutex_unlock(&storage_lock);
    if (err) { shell_error(sh, "SD read failed (%d); stop the session first", err); }
    return err;
}
SHELL_CMD_ARG_REGISTER(sd_ls, NULL, "List SD directory: sd_ls [/SD:/SESSIONS]", cmd_sd_ls, 1, 1);
SHELL_CMD_ARG_REGISTER(sd_cat, NULL, "Read saved transcript: sd_cat /SD:/SESSIONS/S0000001.TXT", cmd_sd_cat, 2, 0);

/* Delete only our session filenames, never the model or unrelated card files. */
static int cmd_sd_clear_sessions(const struct shell *sh, size_t argc, char **argv)
{
    if (strcmp(argv[1], "CONFIRM")) {
        shell_error(sh, "Permanently delete saved sessions: sd_clear_sessions CONFIRM");
        return -EINVAL;
    }
    k_mutex_lock(&storage_lock, K_FOREVER);
    int err = active || processing ? -EBUSY : 0;
    unsigned removed = 0;
    while (!err) {
        struct fs_dir_t dir;
        struct fs_dirent entry;
        fs_dir_t_init(&dir);
        err = fs_opendir(&dir, DIRECTORY);
        if (err == -ENOENT) { err = 0; break; }
        if (err) { break; }
        bool found = false;
        while (!(err = fs_readdir(&dir, &entry)) && entry.name[0]) {
            if (session_name(&entry)) { found = true; break; }
        }
        fs_closedir(&dir);
        if (err || !found) { break; }
        char path[40];
        snprintf(path, sizeof(path), DIRECTORY "/%s", entry.name);
        err = fs_unlink(path);
        if (!err) {
            char receipt[40];
            removed++;
            receipt_path(receipt, sizeof(receipt), path);
            fs_unlink(receipt);
        }
    }
    if (!err) { next_id = 1; }
    k_mutex_unlock(&storage_lock);
    shell_print(sh, "Deleted %u session files; result=%d", removed, err);
    return err;
}
SHELL_CMD_ARG_REGISTER(sd_clear_sessions, NULL, "Permanently delete sessions: sd_clear_sessions CONFIRM",
                       cmd_sd_clear_sessions, 2, 0);

/* A small .OK receipt records acknowledged uploads across resets. SD text stays intact. */
static int upload_pending_pass(bool text_only)
{
    int first_error = 0;
    unsigned acknowledged = 0, uploaded = 0;
    struct fs_dir_t dir;
    struct fs_dirent entry, receipt_info;
    fs_dir_t_init(&dir);
    int err = fs_opendir(&dir, DIRECTORY);
    if (err) { return err; }
    while (!(err = fs_readdir(&dir, &entry)) && entry.name[0]) {
        if (wifi_upload_is_paused()) { err = -ECANCELED; break; }
        if (!session_name(&entry)) { continue; }
        if (text_only != (strcmp(entry.name + 8, ".TXT") == 0)) { continue; }
        bool audio = !strcmp(entry.name + 8, ".WAV");
        /* Deferred edge mode keeps WAV on SD; upload only text and video. */
        if (audio && IS_ENABLED(CONFIG_LABLENS_EDGE_PROCESSING)) { continue; }
        bool video = !strcmp(entry.name + 8, ".AVI");
        char path[40], receipt[40], tail[96];
        snprintf(path, sizeof(path), DIRECTORY "/%s", entry.name);
        receipt_path(receipt, sizeof(receipt), path);
        if (!fs_stat(receipt, &receipt_info)) { acknowledged++; continue; }
        struct fs_file_t file;
        fs_file_t_init(&file);
        err = fs_open(&file, path, FS_O_READ);
        if (err) { break; }
        /* Text needs its END marker; audio and video need the final RIFF sizes. */
        err = audio || video ? 0 : fs_seek(&file, entry.size > 95 ? entry.size - 95 : 0, FS_SEEK_SET);
        ssize_t n = err ? err : fs_read(&file, tail, audio ? 44 : video ? 12 : sizeof(tail) - 1);
        fs_close(&file);
        if (n < 0) { err = n; break; }
        if (video) {
            uint8_t *h = (uint8_t *)tail;
            if (n != 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "AVI ", 4) ||
                sys_get_le32(h + 4) != entry.size - 8) { continue; }
        } else if (audio) {
            uint8_t *h = (uint8_t *)tail;
            if (n != 44 || entry.size <= 44 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4) ||
                sys_get_le32(h + 4) != entry.size - 8 || sys_get_le32(h + 40) != entry.size - 44) { continue; }
        } else {
            tail[n] = 0;
            if (!strstr(tail, "\nEND: ok\n") && !strstr(tail, "\nEND: capture_error\n")) { continue; }
        }
        err = wifi_upload_file(path);
        if (err) {
            if (!first_error) { first_error = err; }
            printk("Wi-Fi upload pending: %s (%d); SD copy retained\n", path, err);
            if (err == -ENOTCONN && video) { continue; }
            break;
        }
        fs_file_t_init(&file);
        err = fs_open(&file, receipt, FS_O_CREATE | FS_O_WRITE);
        if (!err) { err = fs_close(&file); }
        if (err) { break; }
        uploaded++;
        printk("Wi-Fi uploaded: %s\n", path);
    }
    fs_closedir(&dir);
    printk("Uploads: %s scan ended; %u already acknowledged, %u newly uploaded, result=%d\n",
           text_only ? "transcript" : "media", acknowledged, uploaded, err ? err : first_error);
    return err ? err : first_error;
}
static int upload_pending(void)
{
    /* Deliver transcript evidence before any potentially slow media transfer. */
    int err = upload_pending_pass(true);
    return err ? err : upload_pending_pass(false);
}

int transcript_upload_pending(void)
{
    k_mutex_lock(&storage_lock, K_FOREVER);
    printk("Uploads: checking SD for completed pending files\n");
    int err = wifi_upload_is_paused() ? -ECANCELED : active || processing ? -EBUSY : upload_pending();
    k_mutex_unlock(&storage_lock);
    printk("Uploads: cleanup complete; result=%d%s\n", err, err == -ECANCELED ? " (paused)" : "");
    return err;
}
