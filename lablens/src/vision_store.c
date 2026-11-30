/*
 * Persistent storage for vision (motion-detection) events on the SD card, plus
 * uploading finished sessions over Wi-Fi once they're complete.
 *
 * This is a close copy of transcript_store.c's design (same begin/line/end/
 * upload-pending shape, same "write everything, then a trailing END marker,
 * then an .OK receipt once uploaded" scheme), applied to a second, independent
 * series of files: vision events get their own V0000001.VSN, V0000002.VSN, ...
 * files, completely separate from the audio module's S0000001.TXT/.WAV files.
 *
 * Why a SEPARATE file series instead of reusing transcript_store.c directly:
 * transcript_store.c's internal state (the single `session`/`active`/`filename`
 * globals) only supports one open file at a time. Audio and vision now run as
 * two independent threads that both want a file open for the full length of
 * the SAME recording session, so they need two independent sets of that state
 * -- hence this whole separate (but structurally identical) module, rather than
 * trying to extend transcript_store.c to juggle two files at once.
 *
 * Why this still needs to coordinate with transcript_store.c at all: Zephyr's
 * virtual filesystem layer (subsys/fs/fs.c) only puts a mutex around its own
 * internal mount-table bookkeeping -- the actual fs_open/fs_write/fs_mkdir/etc.
 * calls that touch the SD card are NOT automatically made safe to call from two
 * threads at once. Since the audio thread and this vision code now both do SD
 * card I/O concurrently (same button press starts both), every fs_* call in
 * this file is wrapped in lablens_sd_lock()/lablens_sd_unlock() -- the SAME
 * lock transcript_store.c uses internally for its own SD access (see that
 * file's `storage_lock` and the two wrapper functions it exports) -- so the two
 * modules never actually touch the SD card at the exact same moment.
 */
#include <errno.h>
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/fs/fs.h>
#include "vision_store.h"
#include "transcript_store.h"  /* for the shared lablens_sd_lock()/lablens_sd_unlock() */
#include "wifi_upload.h"

/* Same directory the audio session files live in (/SD:/SESSIONS) -- there's no
 * harm in both file series sharing one directory, since their filenames never
 * collide (audio's always start with 'S', vision's always start with 'V'). */
#define DIRECTORY "/SD:/SESSIONS"

/* All of this module's state for "the one vision-event file currently open, if
 * any". There is only ever at most one, because there is only ever at most one
 * recording session active at a time. */
static struct fs_file_t session;   /* the open file handle itself */
static char filename[40];          /* its full path, e.g. "/SD:/SESSIONS/V0000001.VSN" */
static bool active;                /* true from vision_begin() until vision_end() */
static int write_error;            /* first error hit while writing, "sticky" so later calls short-circuit */
static unsigned next_id = 1;       /* next V<number> to try when opening a new session file */
static int64_t started_ms;         /* k_uptime_get() value at the moment this session's file was opened */

/* How many milliseconds have elapsed since this session's file was opened.
 * vision.c keeps its own separate, independently-started clock for frame
 * timestamps (see its `started` variable) -- this one is only used for the
 * "Session elapsed: N ms" line written into the file by vision_end(). The two
 * clocks are expected to be within a few milliseconds of each other since both
 * threads start up in response to the same button-press event; see vision.c's
 * own comment on this for why that small skew isn't worth engineering away. */
uint64_t vision_elapsed_ms(void)
{
    return k_uptime_get() - started_ms;
}

/*
 * Appends raw text to the currently-open session file. Every public function
 * below funnels its actual writing through this one helper.
 *
 * write_error is "sticky": once any write fails, write_error remembers that,
 * and every subsequent call to write_text() immediately returns that same
 * error without even trying fs_write() again. This means that if, say, the SD
 * card fills up partway through a session, we don't keep hammering a failing
 * card with more write attempts for the rest of that session -- we just stop
 * trying, while still letting the rest of the session's logic (classification,
 * etc.) run normally until vision_end() eventually reports the stored error.
 */
static int write_text(const char *text)
{
    if (write_error) { return write_error; }
    size_t size = strlen(text);
    ssize_t n = fs_write(&session, text, size);
    if (n != size) { write_error = n < 0 ? n : -ENOSPC; }
    return write_error;
}

/*
 * Picks the next not-yet-used "V<7 digits>.VSN" filename and opens it for
 * writing, creating the /SD:/SESSIONS directory first if it doesn't exist yet.
 *
 * Why search for an unused number instead of just always starting from 1: the
 * device can be power-cycled/reset mid-use, and next_id (being an in-memory
 * variable) would reset to 1 on every reboot. Without checking the SD card
 * itself, a second recording session after a reboot could try to reuse
 * V0000001.VSN and silently overwrite the first session's data. Checking
 * fs_stat() for each candidate filename (and moving on to the next number
 * whenever one's already taken) means old session files are never clobbered,
 * even across reboots.
 */
static int open_session(void)
{
    /* -EBUSY if we think a file is already open (shouldn't normally happen,
     * since there's only ever one recording session at a time); otherwise try
     * to create the shared SESSIONS directory (ignoring the "already exists"
     * case, which is the normal case after the very first session ever). */
    int err = active ? -EBUSY : fs_mkdir(DIRECTORY);
    if (err == -EEXIST) { err = 0; }

    struct fs_dirent entry;
    while (!err) {
        if (next_id > 9999999) { err = -ENOSPC; break; }  /* ran out of 7-digit numbers */
        snprintf(filename, sizeof(filename), DIRECTORY "/V%07u.VSN", next_id++);
        int found = fs_stat(filename, &entry);
        if (found == -ENOENT) { break; }   /* this number is free: use it */
        if (found) { err = found; }        /* some other, unexpected filesystem error */
        /* (if fs_stat succeeded, meaning the file already exists, the loop
         * just goes around again with the next candidate number) */
    }
    if (!err) {
        fs_file_t_init(&session);
        err = fs_open(&session, filename, FS_O_CREATE | FS_O_WRITE);
    }
    if (!err) {
        /* If this exact filename was used before, got uploaded, and then the
         * SD card's session files were cleared and next_id wrapped back around
         * to reuse the same number, there might be a leftover ".OK" receipt
         * file from that earlier use lying around. Remove it so the NEW
         * session under this filename doesn't get mistaken for "already
         * uploaded" before it's even been uploaded once. */
        char receipt[40];
        snprintf(receipt, sizeof(receipt), "%s", filename);
        strcpy(strrchr(receipt, '.'), ".OK");
        fs_unlink(receipt);

        active = true;
        started_ms = k_uptime_get();
        write_error = 0;
    }
    return err;
}

/*
 * Starts a new vision-event session: opens a fresh V<number>.VSN file and
 * writes a small header into it. Called once per recording session, right
 * before the camera is told to start streaming.
 *
 * The header's "Session is incomplete unless an END marker is present" line is
 * what makes upload_pending() (further down) able to tell a cleanly-finished
 * session apart from one that's still in progress or that crashed/was reset
 * mid-recording: only files that got all the way to vision_end() will have the
 * matching "\nEND: ok\n" (or "\nEND: capture_error\n") text at the end, and only
 * fully-written files like that are considered safe to upload.
 */
int vision_begin(void)
{
    lablens_sd_lock();
    int err = open_session();
    if (!err) {
        char header[96];
        snprintf(header, sizeof(header),
                 "Start uptime: %lld ms\n"
                 "Session is incomplete unless an END marker is present.\n\n",
                 (long long)k_uptime_get());
        err = write_text(header);
        if (!err) { err = fs_sync(&session); }  /* flush to the physical SD card now, not just buffered */
        if (err) { fs_close(&session); active = false; }  /* header failed: don't leave a half-open file */
    }
    lablens_sd_unlock();
    if (err) { printk("SD: cannot start vision session (%d); camera stays off\n", err); }
    else { printk("SD session: %s\n", filename); }
    return err;
}

/*
 * Appends one already-formatted event line (see vision.c's emit_event, which
 * is the only caller) to the currently-open session file, followed by a
 * newline, and flushes it to the SD card immediately. Flushing after every
 * single line (rather than batching) keeps the amount of data at risk of being
 * lost to a crash or sudden power loss small -- at most one event's worth.
 */
int vision_line(const char *text)
{
    lablens_sd_lock();
    int err = active ? write_text(text) : -EBADF;
    if (!err) { err = write_text("\n"); }
    if (!err) { err = fs_sync(&session); }
    if (err) { write_error = err; }
    lablens_sd_unlock();
    if (err) { printk("SD: vision write failed (%d)\n", err); }
    return err;
}

/*
 * Finishes the current session's file: writes how long the session lasted,
 * writes the all-important "\nEND: <result>\n" marker (result is normally "ok",
 * or "capture_error" if something went wrong with the camera), and closes the
 * file. Called exactly once per session, right after the camera stream has
 * been stopped.
 *
 * Returns the FIRST error that occurred anywhere during the session (from
 * write_error, which vision_line()/write_text() may have already set earlier)
 * if nothing else goes wrong here, or a new error if, say, the final fs_sync()
 * or fs_close() itself fails.
 */
int vision_end(const char *result)
{
    lablens_sd_lock();
    int err = active ? write_error : -EBADF;
    if (active) {
        char timing[96];
        snprintf(timing, sizeof(timing), "\nSession elapsed: %llu ms\n",
                 (unsigned long long)vision_elapsed_ms());
        if (!err) { err = write_text(timing); }
        if (!err) { err = write_text("\nEND: "); }
        if (!err) { err = write_text(result); }
        if (!err) { err = write_text("\n"); }
        if (!err) { err = fs_sync(&session); }
        int closed = fs_close(&session);
        if (!err) { err = closed; }  /* don't let a successful write hide a failed close */
        active = false;
    }
    lablens_sd_unlock();
    printk("SD %s: %s (%d)\n", err ? "save failed" : "saved", filename, err);
    return err;
}

/*
 * Checks whether one directory entry is one of OUR files: exactly
 * "V" + 7 digits + ".VSN", e.g. "V0000042.VSN". This is deliberately strict --
 * it's used by upload_pending() below to decide which files it's allowed to
 * read, upload, and create ".OK" receipt files next to, and we never want it
 * to accidentally touch the audio module's S*.TXT/S*.WAV files, the Oido model
 * file, or anything else a user might have put on the same SD card.
 */
static bool session_name(const struct fs_dirent *entry)
{
    if (entry->type != FS_DIR_ENTRY_FILE || strlen(entry->name) != 12 || entry->name[0] != 'V' ||
        strcmp(entry->name + 8, ".VSN")) { return false; }
    for (int i = 1; i <= 7; i++) {
        if (!isdigit((unsigned char)entry->name[i])) { return false; }
    }
    return true;
}

/*
 * Scans the SESSIONS directory for finished-but-not-yet-uploaded vision
 * sessions, and uploads each one found. "Finished" means the file ends with a
 * proper "\nEND: ok\n" or "\nEND: capture_error\n" marker (see vision_begin()'s
 * comment on why that marker matters); "not yet uploaded" means there's no
 * matching V<number>.OK receipt file sitting next to it yet.
 *
 * This mirrors transcript_store.c's own upload_pending() function almost
 * exactly, just reading the END marker from a plain text tail instead of also
 * having to handle the WAV-audio case. The ".OK" receipt scheme lets uploads
 * survive being interrupted (e.g. by a reboot) and safely retried later
 * without ever double-counting or re-uploading a file that already made it to
 * the server: vision_upload_pending() (the public wrapper below) can be called
 * as often as we like, and files that already have their receipt are simply
 * skipped over every time.
 */
static int upload_pending(void)
{
    struct fs_dir_t dir;
    struct fs_dirent entry, receipt_info;
    fs_dir_t_init(&dir);
    int err = fs_opendir(&dir, DIRECTORY);
    if (err) { return err; }
    while (!(err = fs_readdir(&dir, &entry)) && entry.name[0]) {
        if (!session_name(&entry)) { continue; }  /* not one of our V*.VSN files: ignore it */

        char path[40], receipt[40], tail[96];
        snprintf(path, sizeof(path), DIRECTORY "/%s", entry.name);
        snprintf(receipt, sizeof(receipt), "%s", path);
        strcpy(strrchr(receipt, '.'), ".OK");

        /* If the receipt file already exists, we've already uploaded this one
         * successfully before -- skip it and move on to the next directory entry. */
        if (!fs_stat(receipt, &receipt_info)) { continue; }

        /* Read just the last ~95 bytes of the file (plenty to contain the END
         * marker, without having to read a whole potentially-long session file
         * just to check one thing at the end of it). */
        struct fs_file_t file;
        fs_file_t_init(&file);
        err = fs_open(&file, path, FS_O_READ);
        if (err) { break; }
        err = fs_seek(&file, entry.size > 95 ? entry.size - 95 : 0, FS_SEEK_SET);
        ssize_t n = err ? err : fs_read(&file, tail, sizeof(tail) - 1);
        fs_close(&file);
        if (n < 0) { err = n; break; }
        tail[n] = 0;

        /* No END marker at all means this file is either still being written
         * by an in-progress session, or was left half-finished by a crash/power
         * loss mid-session -- either way, not safe to upload yet. Leave it
         * alone and move on; it'll be picked up again next time this function runs. */
        if (!strstr(tail, "\nEND: ok\n") && !strstr(tail, "\nEND: capture_error\n")) { continue; }

        /* The file is complete: hand it to the existing Wi-Fi uploader (shared
         * with the audio module -- it figures out the right content type from
         * the file's extension on its own, so nothing vision-specific was
         * needed there). */
        err = wifi_upload_file(path);
        if (err) {
            /* Upload failed (e.g. no Wi-Fi connection right now): leave the SD
             * copy exactly as it is and stop trying more files this round --
             * we'll naturally retry everything the next time this function is
             * called (e.g. at the start of the next session). */
            printk("Wi-Fi upload pending: %s (%d); SD copy retained\n", path, err);
            break;
        }

        /* Upload succeeded: create the empty ".OK" receipt file so we never
         * try to upload this same session again. */
        fs_file_t_init(&file);
        err = fs_open(&file, receipt, FS_O_CREATE | FS_O_WRITE);
        if (!err) { err = fs_close(&file); }
        if (err) { break; }
        printk("Wi-Fi uploaded: %s\n", path);
    }
    fs_closedir(&dir);
    return err;
}

/*
 * Public entry point for "go upload anything that's finished but hasn't made
 * it to the server yet". Called by vision.c right after each session ends, and
 * safe to call at any other time too (e.g. a future shell command, mirroring
 * transcript_store.c's sd_upload_pending shell command, could call this too) --
 * it simply does nothing and returns -EBUSY if a session is currently active,
 * since we never want to be reading/uploading a file that's still being
 * actively written to.
 */
int vision_upload_pending(void)
{
    lablens_sd_lock();
    int err = active ? -EBUSY : upload_pending();
    lablens_sd_unlock();
    return err;
}
