/* Host-only algorithm fixtures. These are not microphone measurements. */
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include "activity.h"

int main(void)
{
    int16_t pcm[320];
    for (int i = 0; i < 320; ++i) { pcm[i] = 1360; }
    assert(audio_rms(pcm, 320) == 0); /* DC offset must not trigger. */
    for (int i = 0; i < 320; ++i) { pcm[i] = 1360 + (i % 2 ? 200 : -200); }
    assert(audio_rms(pcm, 320) == 200);
    for (int i = 0; i < 320; ++i) { pcm[i] = i % 2 ? INT16_MAX : INT16_MIN; }
    assert(audio_rms(pcm, 320) == 32767); /* No accumulator overflow. */

    struct activity s = {0};
    assert(!activity_update(&s, 159, 20, 160, 110, 400));
    assert(!s.active && s.event_id == 0);
    assert(activity_update(&s, 160, 40, 160, 110, 400));
    assert(s.active && s.event_id == 1);
    assert(!activity_update(&s, 110, 60, 160, 110, 400));
    assert(s.last_above_ms == 60);
    for (int t = 80; t < 460; t += 20) {
        assert(!activity_update(&s, 109, t, 160, 110, 400));
        assert(s.active && s.event_id == 1);
    }
    assert(activity_update(&s, 109, 460, 160, 110, 400));
    assert(!s.active);
    assert(!activity_update(&s, 130, 480, 160, 110, 400));
    assert(!s.active && s.event_id == 1);
    assert(activity_update(&s, 200, 500, 160, 110, 400));
    assert(s.event_id == 2);
    assert(!activity_update(&s, 0, 880, 160, 110, 400));
    assert(!activity_update(&s, 111, 900, 160, 110, 400));
    assert(!activity_update(&s, 0, 1280, 160, 110, 400));
    assert(s.active && s.event_id == 2); /* Refresh prevents chatter. */
    assert(activity_update(&s, 0, 1300, 160, 110, 400));
    puts("PASS: DC removal, RMS range, threshold equality, hysteresis, hold, IDs");
    return 0;
}
