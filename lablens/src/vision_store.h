/*
 * Public interface to vision_store.c: saving vision (motion-detection) events
 * to the SD card and uploading finished sessions over Wi-Fi. See vision_store.c
 * itself for the full explanation of why this is a separate module from
 * transcript_store.c rather than reusing it directly.
 *
 * Expected call sequence, once per recording session (see vision.c's
 * vision_loop for the actual caller):
 *   vision_begin()             -- open a new session file, right before the
 *                                 camera starts streaming.
 *   vision_line(text) ...      -- called once per detected motion event or
 *                                 reported inactivity gap, as many times as
 *                                 the session produces them.
 *   vision_end(result)         -- close the session file, right after the
 *                                 camera stream is stopped.
 *   vision_upload_pending()    -- try to upload this (and any other finished)
 *                                 session over Wi-Fi.
 */
#ifndef LABLENS_VISION_STORE_H
#define LABLENS_VISION_STORE_H

#include <stdint.h>

/* Opens a new V<number>.VSN file on the SD card for this session's events.
 * Returns 0 on success, or a negative error code (e.g. no SD card present) if
 * the file could not be opened -- the caller should skip the whole session's
 * camera work in that case, since there'd be nowhere to write results. */
int vision_begin(void);

/* Appends one already-formatted line of text (plus a trailing newline) to the
 * currently-open session file and flushes it to the SD card immediately.
 * Returns 0 on success, or a negative error code on failure. */
int vision_line(const char *text);

/* Writes the session's final timing info and an "END: <result>" marker, then
 * closes the file. `result` is normally "ok", or "capture_error" if something
 * went wrong with the camera during the session. Returns 0, or the first
 * error encountered anywhere during the session (including earlier failed
 * vision_line() calls). */
int vision_end(const char *result);

/* Milliseconds elapsed since the currently-open session's vision_begin() call.
 * Used internally by vision_end() to log how long the session ran; exposed
 * here mainly for symmetry with transcript_store.c's transcript_elapsed_ms(). */
uint64_t vision_elapsed_ms(void);

/* Scans the SD card for any vision session files that are fully written (have
 * a valid END marker) but don't yet have a matching ".OK" upload receipt, and
 * uploads each one found over Wi-Fi. Safe to call any time; does nothing (and
 * returns -EBUSY) while a session is currently active. Returns 0 if every
 * pending file was successfully uploaded (or there were none to upload), or a
 * negative error code if an upload attempt failed partway through (in which
 * case the un-uploaded files are simply left on the SD card to retry later). */
int vision_upload_pending(void);

#endif
