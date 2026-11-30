#pragma once
#include <stddef.h>
#include <stdint.h>
int wifi_upload_file(const char *path);
/* Best-effort live camera preview over UDP; requires wifi_test to have joined. */
int wifi_live_start(const char *session_id);
void wifi_live_frame(const char *session_id, uint32_t frame_seq, uint32_t timestamp_ms,
		     const uint8_t *jpeg, size_t jpeg_len);
void wifi_live_stop(const char *session_id);
