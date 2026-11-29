/* Persistent session text on the SD card; no PC connection required. */
#include <errno.h>
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/fs/fs.h>
#include <zephyr/shell/shell.h>
#include "transcript_store.h"

#define DIRECTORY "/SD:/SESSIONS"
static struct fs_file_t session;
static char filename[40];
static bool active;
static int write_error;
static unsigned next_id = 1;
static int64_t started_ms;

uint64_t transcript_elapsed_ms(void)
{
    return k_uptime_get() - started_ms;
}
K_MUTEX_DEFINE(storage_lock);

static int write_text(const char *text)
{
    if (write_error) { return write_error; }
    size_t size = strlen(text);
    ssize_t n = fs_write(&session, text, size);
    if (n != size) { write_error = n < 0 ? n : -ENOSPC; }
    return write_error;
}

int transcript_begin(void)
{
    k_mutex_lock(&storage_lock, K_FOREVER);
    int err = active ? -EBUSY : fs_mkdir(DIRECTORY);
    if (err == -EEXIST) { err = 0; }
    struct fs_dirent entry;
    /* Find an unused 8.3 filename, including after a reboot. Never truncate an old session. */
    while (!err) {
        if (next_id > 9999999) { err = -ENOSPC; break; }
        snprintf(filename, sizeof(filename), DIRECTORY "/S%07u.TXT", next_id++);
        int found = fs_stat(filename, &entry);
        if (found == -ENOENT) { break; }
        if (found) { err = found; }
    }
    if (!err) {
        fs_file_t_init(&session);
        err = fs_open(&session, filename, FS_O_CREATE | FS_O_WRITE);
        if (!err) {
            active = true;
            started_ms = k_uptime_get();
            write_error = 0;
            char header[160];
            snprintf(header, sizeof(header),
                     "Firmware: %s\nStart uptime: %lld ms\n"
                     "Session is incomplete unless an END marker is present.\n\n",
                     CONFIG_MCUBOOT_IMGTOOL_SIGN_VERSION, (long long)k_uptime_get());
            err = write_text(header);
            if (!err) { err = fs_sync(&session); }
            if (err) { fs_close(&session); active = false; }
        }
    }
    k_mutex_unlock(&storage_lock);
    if (err) { printk("SD: cannot start saved session (%d); microphone stays off\n", err); }
    else { printk("SD session: %s\n", filename); }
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

/* Read-only browsing is deferred until the session ends to avoid delaying capture. */
static int cmd_sd_ls(const struct shell *sh, size_t argc, char **argv)
{
    const char *path = argc == 2 ? argv[1] : "/SD:";
    if (strcmp(path, "/SD:") && strncmp(path, "/SD:/", 5)) { return -EINVAL; }
    k_mutex_lock(&storage_lock, K_FOREVER);
    int err = active ? -EBUSY : 0;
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
    int err = active ? -EBUSY : 0;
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
    int err = active ? -EBUSY : 0;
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
            bool match = entry.type == FS_DIR_ENTRY_FILE && strlen(entry.name) == 12 &&
                         entry.name[0] == 'S' && !strcmp(entry.name + 8, ".TXT");
            for (int i = 1; match && i <= 7; i++) {
                match = isdigit((unsigned char)entry.name[i]);
            }
            if (match) { found = true; break; }
        }
        fs_closedir(&dir);
        if (err || !found) { break; }
        char path[40];
        snprintf(path, sizeof(path), DIRECTORY "/%s", entry.name);
        err = fs_unlink(path);
        if (!err) { removed++; }
    }
    if (!err) { next_id = 1; }
    k_mutex_unlock(&storage_lock);
    shell_print(sh, "Deleted %u session files; result=%d", removed, err);
    return err;
}
SHELL_CMD_ARG_REGISTER(sd_clear_sessions, NULL, "Permanently delete sessions: sd_clear_sessions CONFIRM",
                       cmd_sd_clear_sessions, 2, 0);
