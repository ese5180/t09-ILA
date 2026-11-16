#ifndef LABLENS_ACTIVITY_H
#define LABLENS_ACTIVITY_H
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

struct activity {
    bool active;
    uint64_t event_id;
    uint64_t last_above_ms;
};

uint32_t audio_rms(const int16_t *pcm, size_t count);
/* now_ms is the end of a captured frame, in sample-derived audio time. */
bool activity_update(struct activity *state, uint32_t rms, uint64_t now_ms,
                     uint32_t activate, uint32_t release, uint32_t hold_ms);
#endif
