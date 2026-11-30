/*
 * A tiny bridge that lets vision.c react to the SAME button press (and the
 * same oido_start/oido_stop shell commands) that already start and stop the
 * microphone in transcribe.c, without vision.c needing its own GPIO interrupt
 * handler on that same button pin, and without exposing any of transcribe.c's
 * other internal state (the Oido model, audio buffers, etc.) to vision.c.
 *
 * The two functions declared here are implemented in transcribe.c, right next
 * to the existing button-handling code they piggyback on. See transcribe.c's
 * `vision_session_start` semaphore (signaled alongside its own pre-existing
 * `session_start` semaphore in both cmd_oido_start() and button_debounced())
 * for how the "start" signal actually gets here.
 */
#ifndef LABLENS_SESSION_SIGNAL_H
#define LABLENS_SESSION_SIGNAL_H

#include <stdbool.h>

/* Blocks the calling thread until the button (or the oido_start shell command)
 * begins a new recording session. vision.c calls this once at the top of
 * every loop iteration in its own session loop, exactly the same way
 * transcribe.c's own inference thread blocks on its `session_start` semaphore. */
void lablens_session_wait_start(void);

/* Returns true for as long as the current session's capture (both microphone
 * and camera) should keep running, and false once a stop has been requested
 * (button pressed again, or the oido_stop shell command). vision.c checks this
 * every time around its per-frame processing loop, the same way transcribe.c's
 * own capture loop checks its `recording` flag. */
bool lablens_session_recording(void);

#endif
