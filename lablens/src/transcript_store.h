#pragma once
#include <stddef.h>
#include <stdint.h>
int transcript_begin(void);
int transcript_line(const char *text);
int transcript_end(const char *result);
uint64_t transcript_elapsed_ms(void);
int transcript_upload_pending(void);
int audio_begin(void);
int audio_write(const void *data, size_t size);
int audio_end(void);

/* Zephyr's VFS layer (subsys/fs/fs.c) only mutex-protects its mount-table bookkeeping;
 * fs_open/fs_write/fs_mkdir etc. are not serialized across threads on their own. Any
 * other module doing SD I/O concurrently with this one (e.g. vision_store.c) must
 * hold this same lock around its own fs_* calls. */
void lablens_sd_lock(void);
void lablens_sd_unlock(void);
