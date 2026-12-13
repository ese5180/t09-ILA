#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
int transcript_begin(void);
int transcript_from_audio(const char *wav_path, uint64_t video_start_offset_ms);
void session_stop_clock(void);
void session_set_processing(bool busy);
int transcript_line(const char *text);
int transcript_end(const char *result);
uint64_t transcript_elapsed_ms(void);
int transcript_upload_pending(void);
int audio_begin(void);
int audio_write(const void *data, size_t size);
int audio_end(void);
void storage_take(void);
void storage_give(void);
int session_media_path(char *out, size_t size, const char *extension);
