#include "activity.h"

static uint32_t integer_sqrt(uint64_t value)
{
    uint64_t root = 0;
    uint64_t bit = UINT64_C(1) << 62;
    while (bit > value) { bit >>= 2; }
    while (bit != 0) {
        if (value >= root + bit) {
            value -= root + bit;
            root = (root >> 1) + bit;
        } else {
            root >>= 1;
        }
        bit >>= 2;
    }
    return (uint32_t)root;
}

uint32_t audio_rms(const int16_t *pcm, size_t count)
{
    int64_t sum = 0;
    uint64_t squares = 0;
    /* Fixed application frames <=320 samples; intermediate values fit 64 bits. */
    if (count == 0 || count > 320) { return 0; }
    for (size_t i = 0; i < count; ++i) {
        int64_t x = pcm[i];
        sum += x;
        squares += x * x;
    }
    uint64_t variance = (count * squares - (uint64_t)(sum * sum)) / (count * count);
    return integer_sqrt(variance);
}

bool activity_update(struct activity *s, uint32_t rms, uint64_t now_ms,
                     uint32_t activate, uint32_t release, uint32_t hold_ms)
{
    bool previous = s->active;
    if (!s->active) {
        if (rms >= activate) {
            s->active = true;
            ++s->event_id;
            s->last_above_ms = now_ms;
        }
    } else if (rms >= release) {
        s->last_above_ms = now_ms;
    } else if (now_ms - s->last_above_ms >= hold_ms) {
        s->active = false;
    }
    return previous != s->active;
}
