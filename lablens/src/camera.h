#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <zephyr/sys/atomic.h>
/* Starts session video into the current session's .AVI; runs while *recording is set. */
int camera_start(const atomic_t *recording);
/* Waits for the video to stop, then finalizes and closes the .AVI. */
int camera_finish(void);
/* Call only after finish; give all frame-buffer memory back to PSRAM. */
void camera_release(void);
/* Returns the first saved video's offset from the LabLens session clock. */
bool camera_video_start_offset_ms(uint64_t *offset_ms);
