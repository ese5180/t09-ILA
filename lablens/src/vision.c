/*
 * On-device motion detection.
 *
 * Pipeline, top to bottom through this file:
 *   1. Camera setup: ask the OV2640 (via Zephyr's video API) for QVGA RGB565 frames.
 *   2. extract_grid(): shrink each big pixel frame down to a tiny 20x15 grid of
 *      "how bright is this patch of the image" values. This is the only part of
 *      the pipeline that touches raw pixels.
 *   3. segment_feed(): compare each new grid to a slowly-adapting "background"
 *      grid to find which cells are currently moving (background subtraction),
 *      then feed that frame-by-frame motion signal into a hysteresis state
 *      machine that decides when a "motion event" starts and ends. This is the
 *      vision equivalent of tasr_seg.c's speech/silence segmenter for audio.
 *   4. classify(): once a motion event ends, guess what kind of motion it was
 *      (hand movement / pipetting-like / tube handling / unclassified) from
 *      simple shape features of that event (how big an area moved, how much it
 *      oscillated back and forth, how long it lasted).
 *   5. emit_event(): format the result as a timestamped text line and hand it to
 *      vision_store.c to save to the SD card.
 *   6. vision_loop(): the thread that ties 1-5 together, run once per recording
 *      session (started/stopped by the same button press that starts/stops the
 *      microphone).
 *
 * There is no trained machine-learning model anywhere in this file. Everything
 * is hand-written heuristics with constants that are meant to be tuned against
 * real recorded footage. That is a deliberate, acceptable scope for a first pass:
 * the project's own spec (SRS-01) explicitly allows reporting an "unknown" result
 * when the evidence is not clear, and treats "pipetting-like motion" as an
 * inference rather than a certainty.
 *
 * Why RGB565 and not JPEG, even though the system's recorded clips are MJPEG:
 * Zephyr's ESP32 camera driver (the "DVP" driver that reads frames off the
 * camera into memory) sizes its one DMA transfer per frame as pitch * height.
 * JPEG frames don't have a fixed size (that's the whole point of compression),
 * so Zephyr reports pitch=0 for JPEG, which would make that DMA transfer zero
 * bytes long. Espressif's own example configuration for this same camera chip
 * (on the closely related ESP32-S3-EYE board) captures RGB565 for exactly this
 * reason. So: this file asks the camera for RGB565, uncompressed, fixed-size
 * frames, which is the format that actually works for live frame-by-frame
 * analysis on this hardware.
 */
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/sys/util.h>
#include <zephyr/video/video.h>
#include "vision_store.h"
#include "session_signal.h"

/* QVGA: 320x240 pixels, the resolution the project's spec calls for. */
#define QVGA_WIDTH 320
#define QVGA_HEIGHT 240

/* We don't look at individual pixels for motion detection -- that would be a lot
 * of computation for not much benefit. Instead we carve the 320x240 frame into
 * a grid of 16x16-pixel square "cells" (blocks), and from here on only ever look
 * at one brightness number per cell. 320/16 = 20 cells across, 240/16 = 15 cells
 * down, so GRID_CELLS = 20 * 15 = 300 numbers to look at per frame, instead of
 * 320*240 = 76,800 pixels. Much cheaper, and plenty detailed enough to tell "a
 * hand is waving over there" from "nothing is moving".
 */
#define CELL_PX 16
#define GRID_W (QVGA_WIDTH / CELL_PX)   /* 20 cells across */
#define GRID_H (QVGA_HEIGHT / CELL_PX)  /* 15 cells down */
#define GRID_CELLS (GRID_W * GRID_H)    /* 300 cells total */

/* How many camera buffers we hand to the driver at once, so it can be filling
 * one while we're still processing another. video_get_caps() on this driver
 * reports a minimum of 2; we use 3 for a little extra slack. */
#define NUM_BUFFERS 3

/* The OV2640 driver doesn't expose any frame-rate control (no set_frmival), so
 * we can't just ask the camera for "10 fps" -- it streams frames as fast as it
 * naturally does, and we throttle ourselves by simply ignoring (and immediately
 * re-queueing) any frame that arrives sooner than this many milliseconds after
 * the one we last actually processed. 100 ms = 10 frames per second. */
#define TARGET_FRAME_MS 100

/* ---- Motion-detection tuning constants ----
 * All of these are first-pass guesses, not measured/calibrated values. Expect
 * to adjust them once there's real recorded footage to test against. Each
 * comment explains what the number means and why that rough value was picked.
 */

/* How much a cell's brightness has to differ from its "background" (resting,
 * unchanging) brightness before we call that cell "moving". The green channel
 * we use for brightness only has 6 bits (0-63), so this is a chunk of that range
 * -- big enough to ignore camera sensor noise, small enough to catch real motion. */
#define CELL_DIFF_ON 10

/* Out of 300 cells total, how many have to be "moving" at once before we call
 * the whole frame "active" (something is happening) versus "inactive" (nothing
 * is happening). We use two different thresholds (ON to start, OFF to stop)
 * instead of one single threshold -- this is called hysteresis, and it stops
 * the detector from rapidly flickering between active/inactive when the amount
 * of motion is hovering right at a single borderline value. */
#define ACTIVE_CELLS_ON 6   /* need at least this many moving cells to START an event */
#define ACTIVE_CELLS_OFF 2  /* need to drop below this many moving cells to END an event */

/* We don't trust a single active/inactive-looking frame -- a flicker of motion
 * for one frame (100 ms) might just be noise. We require several frames in a
 * row to agree before actually flipping state. This is "debouncing", the same
 * idea used for the physical start/stop button elsewhere in this codebase. */
#define ACTIVE_DEBOUNCE_FRAMES 3    /* 3 frames * 100 ms = ~300 ms of sustained activity to START */
#define INACTIVE_DEBOUNCE_FRAMES 6  /* 6 frames * 100 ms = ~600 ms grace period before ENDING */

/* If someone keeps moving continuously for a very long time, we don't want to
 * wait for them to stop before reporting anything -- that would mean one giant
 * event with a single start/end timestamp covering the whole thing, which isn't
 * a useful "summary with timestamps". Instead, after this many milliseconds of
 * one continuous motion event, we force it to end (and classify/report it) and
 * immediately start a fresh event covering what comes next. */
#define MAX_EVENT_MS 8000

/* A motion event's "spread" is how many distinct grid cells it ever touched
 * while it was happening (see active_cells_seen below). If that number stays
 * small, the motion was confined to one spot of the frame -- a plausible sign
 * of a hand-held object (pipette, tube) staying in roughly one place, as
 * opposed to a whole hand sweeping across much of the frame. 45 cells is 15% of
 * the 300-cell grid -- an arbitrary but reasonable "small area" cutoff. */
#define LOCALIZED_CELLS 45

/* A short, localized, non-repetitive motion is our heuristic stand-in for
 * "something was picked up / set down / handled briefly" (tube handling), while
 * a longer, localized, back-and-forth motion is our stand-in for "someone is
 * pipetting" (repeatedly drawing up and dispensing liquid). 1.5 seconds is the
 * rough dividing line between "brief handling" and "sustained repetitive
 * motion" used below in classify(). */
#define BRIEF_EVENT_MS 1500

/* "Oscillation" is how many times, during one motion event, the amount of
 * motion energy went from increasing to decreasing or back again (see
 * last_energy_sign below) -- i.e. how many times the motion visibly reversed
 * direction/intensity. Pipetting is a repeated up-and-down motion, so it should
 * rack up a lot of these reversals; a single smooth hand sweep should not. */
#define OSCILLATION_ON 4

/* Gaps of "nothing happening" shorter than this aren't worth reporting their
 * own dedicated timestamped line -- they'd just clutter the log with lots of
 * tiny "inactivity" entries between every brief motion. */
#define MIN_INACTIVITY_MS 1000

/* The vision thread itself, plus the stack memory it runs on. Started once from
 * lablens_vision_start() at boot and never destroyed; it just loops forever,
 * waiting for sessions to start and stop. */
K_THREAD_STACK_DEFINE(vision_stack, 4096);
static struct k_thread vision_thread;

/* The "background" model: one brightness value per grid cell, representing what
 * that patch of the camera's view normally looks like when nothing is moving
 * through it. Compared against the newest frame's grid, cell by cell, to figure
 * out which cells are currently different from "normal" (i.e. moving). This is
 * reset at the start of every recording session (background_ready = false) and
 * then continuously, slowly updated while the session runs -- see segment_feed(). */
static uint8_t background[GRID_CELLS];
static bool background_ready;

/* The two states a motion "segment" (our word for one continuous span of time
 * that is either all-active or all-inactive) can be in. */
enum segment_state { SEG_INACTIVE, SEG_ACTIVE };

/* All of the bookkeeping needed to track one in-progress segment (whether it's
 * currently an active motion event or an inactive quiet period) and to compute
 * the classification features once that segment finally ends. There is exactly
 * one of these live at a time per recording session. */
struct segment {
    enum segment_state state;    /* are we currently inside a motion event, or a quiet period? */
    int run;                     /* how many frames in a row have agreed with the current state */
    uint64_t start_ms;            /* timestamp (ms since session start) when the current segment began */
    uint64_t inactive_since_ms;   /* timestamp when the *current inactive stretch* began (for the gap report) */

    /* --- Features accumulated over the lifetime of the current ACTIVE segment,
     * used by classify() once the segment ends. All of these reset to zero/empty
     * every time a new segment starts (see segment_reset). --- */
    int active_cells_seen;       /* count of distinct grid cells that were EVER "moving" during this event */
    bool cell_seen[GRID_CELLS];  /* per-cell flag backing active_cells_seen, so each cell only counts once */
    int oscillations;            /* how many times the motion energy reversed direction during this event */
    int last_energy_sign;        /* -1 (energy was decreasing), 0 (flat), or 1 (increasing), from the last frame */
};

/*
 * Turns one raw RGB565 pixel into a single "brightness" number (0-63) that we
 * use as a cheap stand-in for true luminance (how bright the pixel looks to a
 * human eye).
 *
 * RGB565 packs a color pixel into 16 bits as 5 bits of red, 6 bits of green,
 * then 5 bits of blue (RRRRR GGGGGG BBBBB, most-significant bit first). Human
 * vision is most sensitive to green, so "just use the green bits" is a
 * well-known cheap approximation of brightness used all over embedded/low-power
 * image processing -- it avoids the floating-point or multiply-heavy math that
 * a "proper" R*0.3 + G*0.6 + B*0.1 luminance formula would need, and we don't
 * need photometric accuracy here anyway: segment_feed() only ever compares this
 * number to its own past values (via the background model) to detect *change*,
 * never to any absolute real-world brightness.
 *
 * pixel[0] and pixel[1] are the two bytes of one pixel as they sit in memory.
 * This assumes the camera driver delivers them in little-endian order (the low
 * byte of the 16-bit pixel value first). If the very first real captures come
 * out looking like nonsense (e.g. background subtraction seems to react to
 * color changes that make no visual sense), that's the first thing to check --
 * look at the `invert-byte-order` property on the &lcd_cam_dvp devicetree node.
 */
static inline uint8_t green6(const uint8_t *pixel)
{
    /* Reassemble the two bytes into the real 16-bit RGB565 pixel value. */
    uint16_t v = pixel[0] | (pixel[1] << 8);
    /* The green bits sit in the middle of the 16-bit value: shift the blue bits
     * (the bottom 5) out, then mask down to just the 6 green bits. */
    return (v >> 5) & 0x3F;
}

/*
 * Converts one full QVGA RGB565 camera frame into our 20x15 grid of brightness
 * values (one number per 16x16-pixel cell).
 *
 * For speed, we don't average all 256 pixels in each 16x16 cell -- we only
 * sample a thin 4x4 grid of pixels spread evenly across the cell (16 samples),
 * spaced 4 pixels apart, and average just those. That keeps the total work per
 * frame down to GRID_CELLS * 16 = 300 * 16 = 4,800 pixel reads, which is cheap
 * enough to do ten times a second without slowing anything else down, while
 * still being a reasonable estimate of "how bright is this patch overall".
 */
static void extract_grid(const uint8_t *frame, uint8_t grid[GRID_CELLS])
{
    /* Walk the grid cell by cell, top-left to bottom-right. */
    for (int row = 0; row < GRID_H; row++) {
        for (int col = 0; col < GRID_W; col++) {
            uint32_t sum = 0;
            /* Sample a 4x4 pattern of pixels inside this cell, 4 pixels apart. */
            for (int sy = 0; sy < 4; sy++) {
                for (int sx = 0; sx < 4; sx++) {
                    /* Pixel coordinates, in the full 320x240 frame, of this sample. */
                    int x = col * CELL_PX + sx * 4;
                    int y = row * CELL_PX + sy * 4;
                    /* RGB565 is 2 bytes per pixel, and each row of the frame is
                     * QVGA_WIDTH pixels wide, so the byte offset of pixel (x,y)
                     * is (y * width + x) * 2. */
                    sum += green6(frame + (y * QVGA_WIDTH + x) * 2);
                }
            }
            /* Average of the 16 samples becomes this cell's brightness value. */
            grid[row * GRID_W + col] = sum / 16;
        }
    }
}

/*
 * Looks at everything we recorded about one just-finished ACTIVE motion segment
 * and makes a best guess at what kind of motion it was. This is plain
 * rule-based heuristics, not a trained model -- see the big comment at the top
 * of the file for why that's the deliberate, acceptable choice here.
 *
 * Inputs used:
 *   - spread (seg->active_cells_seen): how much of the frame the motion covered.
 *     Small = localized to one spot (a held object); large = spread across much
 *     of the view (a whole hand/arm moving through the frame).
 *   - oscillating (seg->oscillations): whether the motion repeatedly reversed
 *     direction/intensity (back-and-forth) versus moving smoothly one way.
 *   - duration_ms: how long the whole event lasted.
 *
 * Returns a human-readable label, and writes a 0-100 confidence percentage
 * (used later to print "confidence 0.NN" in the emitted event line) into
 * *confidence_pct. These confidence numbers are just rough indicators of how
 * strongly the heuristic's own conditions were met -- not a calibrated
 * probability of correctness.
 */
static const char *classify(const struct segment *seg, uint64_t duration_ms, int *confidence_pct)
{
    int spread = seg->active_cells_seen;
    /* "Localized" = touched some cells, but not very many of the 300 total. */
    bool localized = spread > 0 && spread <= LOCALIZED_CELLS;
    bool oscillating = seg->oscillations >= OSCILLATION_ON;

    /* Small area + repeatedly reversing + lasted a while: our best guess for
     * "someone is pipetting" (repeated draw-up/dispense motion in one spot). */
    if (localized && oscillating && duration_ms >= BRIEF_EVENT_MS) {
        /* More reversals seen = a bit more confident, capped at 85%. */
        *confidence_pct = MIN(85, 40 + seg->oscillations * 5);
        return "pipetting-like motion";
    }
    /* Small area + no real back-and-forth + over quickly: our best guess for
     * "something was briefly picked up, moved, or set down" (tube handling). */
    if (localized && !oscillating && duration_ms < BRIEF_EVENT_MS) {
        *confidence_pct = 50;
        return "tube handling";
    }
    /* Covered a large chunk of the frame: our best guess for a whole hand/arm
     * sweeping through view, rather than a small held object. */
    if (!localized) {
        /* Bigger spread = a bit more confident, capped at 90%. */
        *confidence_pct = MIN(90, 40 + spread / 3);
        return "hand movement";
    }
    /* Didn't clearly match any of the above patterns (e.g. localized, not
     * oscillating, but lasted a long time) -- report it as unknown rather than
     * guess. The project's own spec explicitly expects this "unknown" bucket. */
    *confidence_pct = 20;
    return "motion (unclassified)";
}

/*
 * Formats one finished event (or inactivity gap) as a single timestamped text
 * line and sends it to vision_store.c to be written to the SD card (and later
 * uploaded over Wi-Fi), e.g.:
 *   "[12.500 - 15.200 s] pipetting-like motion (confidence 0.62)"
 *   "[8.100 - 10.400 s] inactivity"                                <- no confidence shown
 *
 * confidence_pct is in the range 0-100 for an actual classified motion event,
 * or -1 for the special case of an "inactivity" line, which has no
 * classification confidence to report at all -- hence the if/else below that
 * picks between two different printf-style formats.
 */
static void emit_event(const char *label, uint64_t start_ms, uint64_t end_ms, int confidence_pct)
{
    char line[160];
    if (confidence_pct >= 0) {
        /* "0.%02d" turns e.g. confidence_pct=62 into the text "0.62". */
        snprintf(line, sizeof(line), "[%llu.%03llu - %llu.%03llu s] %s (confidence 0.%02d)",
                 (unsigned long long)(start_ms / 1000), (unsigned long long)(start_ms % 1000),
                 (unsigned long long)(end_ms / 1000), (unsigned long long)(end_ms % 1000),
                 label, confidence_pct);
    } else {
        snprintf(line, sizeof(line), "[%llu.%03llu - %llu.%03llu s] %s",
                 (unsigned long long)(start_ms / 1000), (unsigned long long)(start_ms % 1000),
                 (unsigned long long)(end_ms / 1000), (unsigned long long)(end_ms % 1000), label);
    }
    /* Also print it to the serial console/log, same as the audio transcript does. */
    printk("Vision: %s\n", line);
    vision_line(line);
}

/*
 * Resets a segment struct back to a fresh "just started being inactive" state,
 * clearing out all of the classification-feature bookkeeping (cell_seen,
 * active_cells_seen, oscillations, etc.) that only makes sense for the segment
 * that just ended. Called once when a recording session starts, and again every
 * time one segment finishes and the next one begins.
 *
 * now_ms is the current session-relative timestamp, used as both the new
 * segment's start time and (since we always reset into the INACTIVE state) the
 * moment the current "quiet period" begins.
 */
static void segment_reset(struct segment *seg, uint64_t now_ms)
{
    seg->state = SEG_INACTIVE;
    seg->run = 0;
    seg->start_ms = now_ms;
    seg->inactive_since_ms = now_ms;
    seg->active_cells_seen = 0;
    memset(seg->cell_seen, 0, sizeof(seg->cell_seen));
    seg->oscillations = 0;
    seg->last_energy_sign = 0;
}

/*
 * The heart of the motion detector: called once per processed camera frame.
 * Does three jobs in sequence:
 *   (a) Background subtraction -- figure out which grid cells differ enough
 *       from their "normal" background brightness to count as "moving" right
 *       now, and slowly adapt the background for cells that are NOT moving.
 *   (b) Oscillation tracking -- notice whether the total amount of motion is
 *       currently increasing or decreasing, and count how many times that
 *       direction flips over the life of the current event.
 *   (c) The actual state machine -- decide, frame by frame, whether we should
 *       transition from "quiet" to "something's happening" or vice versa, with
 *       debouncing (don't flip on a single noisy frame) and a maximum event
 *       length (don't let one event run forever uninterrupted).
 *
 * This plays the same role for motion that tasr_seg.c's VAD (voice activity
 * detection) segmenter plays for speech: turning a noisy continuous signal into
 * clean "this span of time was one thing" segments.
 *
 * grid is this frame's 20x15 brightness grid (from extract_grid). now_ms is the
 * session-relative timestamp of this frame. prev_energy is the "energy" value
 * (see below) that this same function returned for the *previous* frame, used
 * to detect whether energy is rising or falling. The function returns this
 * frame's own energy value, which the caller is expected to feed back in as
 * prev_energy on the very next call.
 */
static int segment_feed(struct segment *seg, const uint8_t grid[GRID_CELLS], uint64_t now_ms,
                        int prev_energy)
{
    /* "Energy" = how many of the 300 grid cells are currently moving. Higher
     * energy means more of the frame is in motion right now. */
    int energy = 0;

    /* --- (a) Background subtraction --- */
    for (int cell = 0; cell < GRID_CELLS; cell++) {
        int diff = abs((int)grid[cell] - (int)background[cell]);
        if (diff > CELL_DIFF_ON) {
            /* This cell looks different enough from its background to count as
             * "moving" in this frame. */
            energy++;
            /* Track, for the whole lifetime of the current segment, how many
             * *distinct* cells have ever been seen moving (used by classify()
             * as the "how big an area did this cover" feature). The cell_seen
             * flag makes sure each cell only adds 1 to active_cells_seen the
             * first time it's seen moving, not every single frame it's moving. */
            if (!seg->cell_seen[cell]) {
                seg->cell_seen[cell] = true;
                seg->active_cells_seen++;
            }
        } else {
            /* This cell looks the same as usual: nudge its "background" value a
             * little bit towards this frame's value (a slow exponential moving
             * average, dividing the difference by 8 instead of applying it all
             * at once). This lets the background adapt to things like slowly
             * changing lighting, WITHOUT letting an object that's actively
             * moving through a cell get mistakenly absorbed into that cell's
             * own background (which is why this update only happens in the
             * "not moving" branch -- a moving cell's background is left alone
             * until it stops moving). This is the same slow-adapting-average
             * trick used for the microphone's DC-offset removal in
             * transcribe.c's capture() function, just applied to one grid cell
             * at a time instead of one audio sample at a time. */
            background[cell] += (grid[cell] - background[cell]) / 8;
        }
    }

    /* --- (b) Oscillation tracking ---
     * Figure out whether total energy went up, down, or stayed the same since
     * the last frame, and if the direction just reversed (e.g. was increasing,
     * now decreasing), count that as one "oscillation". Over the life of a
     * motion event, a lot of oscillations suggests a repeated back-and-forth
     * motion (like pipetting); very few suggests one smooth motion in one
     * direction (like a hand sweeping past). */
    int sign = energy > prev_energy ? 1 : (energy < prev_energy ? -1 : 0);
    if (sign && seg->last_energy_sign && sign != seg->last_energy_sign) {
        seg->oscillations++;
    }
    if (sign) { seg->last_energy_sign = sign; }

    /* --- (c) The active/inactive state machine --- */

    /* Hysteresis: use a lower bar to STAY active (ACTIVE_CELLS_OFF) than to
     * BECOME active in the first place (ACTIVE_CELLS_ON). Without this, energy
     * hovering right around one single threshold value would cause the
     * detector to rapidly flicker active/inactive/active/inactive every frame. */
    bool active_now = energy >= (seg->state == SEG_ACTIVE ? ACTIVE_CELLS_OFF : ACTIVE_CELLS_ON);
    /* Does this frame's active/inactive verdict agree with the segment's
     * current committed state? */
    bool matches_state = active_now == (seg->state == SEG_ACTIVE);
    /* Count how many frames in a row have agreed with (or disagreed with) the
     * current state -- this is the debounce counter. Resets to 1 every time the
     * per-frame verdict flips, so "run" always means "how long has the CURRENT
     * verdict held", whether that verdict agrees with our committed state or not. */
    seg->run = matches_state ? seg->run + 1 : 1;

    if (seg->state == SEG_INACTIVE && !matches_state && seg->run >= ACTIVE_DEBOUNCE_FRAMES) {
        /* We've been "inactive" but the last few frames have consistently
         * looked "active" for long enough (ACTIVE_DEBOUNCE_FRAMES) that we
         * trust it's real, not noise: officially start a new motion event. */

        /* Before switching to active, if the quiet period we're leaving lasted
         * long enough to be worth mentioning, report it as its own line. */
        if (now_ms - seg->inactive_since_ms >= MIN_INACTIVITY_MS) {
            emit_event("inactivity", seg->inactive_since_ms, now_ms, -1);
        }
        seg->state = SEG_ACTIVE;
        seg->start_ms = now_ms;
        seg->run = 0;
    } else if (seg->state == SEG_ACTIVE &&
               (seg->run >= MAX_EVENT_MS / TARGET_FRAME_MS ||
                (!matches_state && seg->run >= INACTIVE_DEBOUNCE_FRAMES))) {
        /* Either: (i) this one motion event has been running uninterrupted for
         * so long (MAX_EVENT_MS) that we force a checkpoint rather than let it
         * grow forever, or (ii) the last few frames have consistently looked
         * "inactive" for long enough (INACTIVE_DEBOUNCE_FRAMES) that the motion
         * event is really over. Either way: classify and report the event that
         * just ended. */
        int confidence_pct;
        const char *label = classify(seg, now_ms - seg->start_ms, &confidence_pct);
        emit_event(label, seg->start_ms, now_ms, confidence_pct);

        /* Figure out which of the two cases above actually triggered this,
         * since they lead to different next states: a MAX_EVENT_MS checkpoint
         * means motion is still ongoing (stay active, start tracking a fresh
         * event right away), while a real debounced "it went quiet" means we
         * should actually drop into the inactive state. */
        bool still_active = !(!matches_state && seg->run >= INACTIVE_DEBOUNCE_FRAMES);
        segment_reset(seg, now_ms);
        seg->state = still_active ? SEG_ACTIVE : SEG_INACTIVE;
    }
    /* Hand this frame's energy back to the caller, so it can pass it in as
     * prev_energy on the very next call (needed for the oscillation check above). */
    return energy;
}

/*
 * One-time camera setup, done once when the vision thread starts (not redone
 * every recording session -- the same camera format and buffers are reused
 * across every session for as long as the firmware runs).
 *
 * Asks the camera (really: the ESP32 LCD_CAM "DVP" peripheral that reads frames
 * off the OV2640 sensor) for QVGA RGB565 frames, then allocates NUM_BUFFERS
 * fixed-size buffers for the camera driver to fill with frame data. The buffers
 * are allocated from external PSRAM (see CONFIG_VIDEO_BUFFER_USE_SHARED_MULTI_HEAP
 * in prj.conf) because a QVGA RGB565 frame is 320*240*2 = 153,600 bytes, and
 * three of those plus the ASR model already loaded into PSRAM would be too much
 * for the chip's much smaller internal SRAM.
 *
 * Returns 0 on success, or a negative error code (and *vbufs left only
 * partially filled in) on failure -- the caller checks for this and disables
 * vision entirely rather than running with a half-set-up camera.
 */
static int setup_camera(const struct device *camera, struct video_format *fmt,
                        struct video_buffer *vbufs[NUM_BUFFERS])
{
    if (!device_is_ready(camera)) { return -ENODEV; }

    /* Ask for QVGA, RGB565, for OUTPUT (i.e. the camera producing data for us
     * to consume, as opposed to us sending data to e.g. a display). */
    fmt->type = VIDEO_BUF_TYPE_OUTPUT;
    fmt->pixelformat = VIDEO_PIX_FMT_RGB565;
    fmt->width = QVGA_WIDTH;
    fmt->height = QVGA_HEIGHT;
    int err = video_set_format(camera, fmt);
    if (err) { return err; }
    /* video_set_format() also fills in fmt->size (the exact byte size of one
     * frame in this format) as a side effect, which is what we use below to
     * size each buffer correctly. */

    for (int i = 0; i < NUM_BUFFERS; i++) {
        vbufs[i] = video_buffer_aligned_alloc(fmt->size, CONFIG_VIDEO_BUFFER_POOL_ALIGN, K_NO_WAIT);
        if (!vbufs[i]) { return -ENOMEM; }
        vbufs[i]->type = VIDEO_BUF_TYPE_OUTPUT;
    }
    return 0;
}

/*
 * The vision thread's entire lifetime, run once as the body of the thread
 * started by lablens_vision_start() below. Structure:
 *
 *   - Set up the camera and allocate its frame buffers ONCE (outside the loop),
 *     since those can be reused session after session.
 *   - Loop forever: wait for a recording session to start (the same button
 *     press that starts the microphone), run the camera and motion detector
 *     for the duration of that session, then clean up and wait for the next one.
 *
 * This mirrors the overall shape of transcribe.c's audio thread, but is simpler:
 * audio needs a separate capture thread + inference thread because the speech
 * model is comparatively expensive to run, whereas here the per-frame work
 * (extract_grid + segment_feed) is cheap enough that one thread can both read
 * frames from the camera and immediately process them without falling behind.
 */
static void vision_loop(void *a, void *b, void *c)
{
    /* The devicetree "chosen" camera node, set up for us already by the XIAO
     * ESP32-S3 Sense board's own board files -- see app.overlay's comment for
     * how the microphone pins were wired up by hand; the camera needed no such
     * extra wiring because the "sense" board variant's own devicetree already
     * declares the OV2640 + DVP peripheral pair for us. */
    const struct device *camera = DEVICE_DT_GET(DT_CHOSEN(zephyr_camera));
    struct video_format fmt = {0};
    struct video_buffer *vbufs[NUM_BUFFERS];

    int err = setup_camera(camera, &fmt, vbufs);
    if (err) {
        /* No camera, or the driver rejected our requested format/buffers: give
         * up on vision entirely for this boot, but let the rest of the device
         * (audio, BLE, etc.) keep working normally. */
        printk("Vision: camera unavailable (%d); motion detection disabled\n", err);
        return;
    }

    /* One iteration of this loop = one complete recording session, from button
     * press to button press. */
    for (;;) {
        /* Block here until the button (or the oido_start shell command) begins
         * a session -- shared with the microphone via session_signal.h so both
         * start together on the same button press. */
        lablens_session_wait_start();

        /* Open this session's SD card log file for vision events. If that
         * fails (e.g. no SD card), skip this whole session's camera work --
         * there would be nowhere to write the results anyway -- and go straight
         * back to waiting for the next session. */
        if (vision_begin()) { continue; }

        /* Hand all of our buffers to the camera driver so it has somewhere to
         * put incoming frame data, then tell it to actually start streaming. */
        for (int i = 0; i < NUM_BUFFERS; i++) { video_enqueue(camera, vbufs[i]); }
        if (video_stream_start(camera, VIDEO_BUF_TYPE_OUTPUT)) {
            vision_end("capture_error");
            continue;
        }
        printk("VISION_SESSION_BEGIN\n");

        /* Fresh state for this session: a brand new segment tracker, a
         * from-scratch background model (background_ready starts false so the
         * very first frame just becomes the initial background rather than
         * being compared against stale data from a previous session), and the
         * frame-throttling bookkeeping. */
        struct segment seg;
        uint64_t started = k_uptime_get();
        segment_reset(&seg, 0);
        background_ready = false;
        int prev_energy = 0;
        uint64_t last_processed_ms = 0;

        /* The main per-frame loop, running for as long as this recording
         * session is active (i.e. until the button is pressed again). */
        while (lablens_session_recording()) {
            struct video_buffer *vbuf;
            /* Wait up to 200 ms for a frame; if none shows up in that time,
             * just loop back around and check lablens_session_recording()
             * again (so a stop request is never kept waiting on the camera). */
            if (video_dequeue(camera, &vbuf, K_MSEC(200))) { continue; }

            uint64_t now_ms = k_uptime_get() - started;

            /* Frame-rate throttling: if this frame arrived sooner than
             * TARGET_FRAME_MS after the one we last actually analyzed, just
             * give the buffer straight back to the camera driver unprocessed
             * and move on -- this is how we get "about 10 fps" out of a camera
             * whose own frame rate we can't directly control. */
            if (now_ms - last_processed_ms < TARGET_FRAME_MS) {
                video_enqueue(camera, vbuf);
                continue;
            }
            last_processed_ms = now_ms;

            /* Shrink this frame down to our 20x15 brightness grid, then
             * immediately give the (now fully-read) buffer back to the camera
             * driver so it can start filling it with the next frame while we
             * go on to analyze the grid we just extracted. */
            uint8_t grid[GRID_CELLS];
            extract_grid(vbuf->buffer, grid);
            video_enqueue(camera, vbuf);

            if (!background_ready) {
                /* First frame of the session: nothing to compare against yet,
                 * so just adopt it as the starting background and wait for the
                 * next frame before doing any real motion detection. */
                memcpy(background, grid, sizeof(background));
                background_ready = true;
                continue;
            }

            /* The real work: feed this frame into the segmenter, and remember
             * its "energy" value so the next frame's segment_feed() call can
             * tell whether energy is rising or falling. */
            prev_energy = segment_feed(&seg, grid, now_ms, prev_energy);
        }

        /* The session ended (button pressed again) while a motion event was
         * still in progress -- flush it out as a final event covering up to
         * the moment we stopped, rather than silently throwing that partial
         * event away. This mirrors how transcribe.c finishes any speech that
         * was still in progress when a session's stop was requested. */
        if (seg.state == SEG_ACTIVE) {
            int confidence_pct;
            uint64_t now_ms = k_uptime_get() - started;
            const char *label = classify(&seg, now_ms - seg.start_ms, &confidence_pct);
            emit_event(label, seg.start_ms, now_ms, confidence_pct);
        }

        /* Stop the camera stream, then drain any buffers it hands back as part
         * of stopping (video_stream_stop() internally flushes outstanding
         * buffers back to us) so our buffer pool starts the next session in a
         * known, empty-queue state instead of carrying over leftover queue
         * entries from this session. We already hold onto the actual buffer
         * objects via our own `vbufs` array from setup_camera(), so the
         * dequeued pointer here is discarded -- this loop exists purely to
         * drain the driver's internal queue, not to recover memory we'd
         * otherwise lose. */
        video_stream_stop(camera, VIDEO_BUF_TYPE_OUTPUT);
        struct video_buffer *drained;
        while (!video_dequeue(camera, &drained, K_NO_WAIT)) { /* drop; same buffers reused next session */ }

        printk("VISION_SESSION_END ok\n");
        vision_end("ok");
        /* Try to upload this session's finished log file over Wi-Fi right
         * away; if Wi-Fi isn't set up or reachable, the file stays safely on
         * the SD card and a later sd_upload_pending-style retry can pick it up
         * (see vision_store.c's vision_upload_pending for the retry logic). */
        vision_upload_pending();
    }
}

/*
 * Starts the vision thread. Called once from main(), alongside the equivalent
 * lablens_transcribe_start() call for audio. Priority 8 is deliberately between
 * the audio capture thread's priority 4 (very time-sensitive: it must never
 * miss a microphone DMA buffer) and the shell's priority 9 -- camera frames
 * arriving a little late is harmless (we just throttle/skip extra frames
 * anyway), but we still don't want typing in the shell to starve this thread
 * indefinitely.
 */
void lablens_vision_start(void)
{
    k_thread_create(&vision_thread, vision_stack, K_THREAD_STACK_SIZEOF(vision_stack),
                    vision_loop, NULL, NULL, NULL, 8, 0, K_NO_WAIT);
}
