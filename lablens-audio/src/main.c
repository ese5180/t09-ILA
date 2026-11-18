#include <inttypes.h>
#include <limits.h>
#include <zephyr/kernel.h>
#include <zephyr/drivers/i2s.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/sys/printk.h>
#include "activity.h"

#define SAMPLES_PER_FRAME 320
#define BLOCK_BYTES (SAMPLES_PER_FRAME * sizeof(int16_t))
K_MEM_SLAB_DEFINE(audio_slab, BLOCK_BYTES, 12, 4);
static const struct gpio_dt_spec event_pin =
    GPIO_DT_SPEC_GET(DT_PATH(zephyr_user), event_gpios);
BUILD_ASSERT(CONFIG_LABLENS_RELEASE_RMS < CONFIG_LABLENS_ACTIVATE_RMS);
BUILD_ASSERT(CONFIG_LABLENS_HOLD_MS % 20 == 0);
BUILD_ASSERT(CONFIG_LABLENS_SETTLE_MS % 20 == 0);
#define SETTLE_FRAMES (CONFIG_LABLENS_SETTLE_MS / 20)

int main(void)
{
    const struct device *mic = DEVICE_DT_GET(DT_NODELABEL(i2s0));
    struct i2s_config config = {
        .word_size = 16, .channels = 1,
        /* Local PDM-only backend; this field is not a PDM selector. */
        .format = I2S_FMT_DATA_FORMAT_I2S,
        .options = I2S_OPT_BIT_CLK_CONTROLLER | I2S_OPT_FRAME_CLK_CONTROLLER,
        .frame_clk_freq = 16000, .mem_slab = &audio_slab,
        .block_size = BLOCK_BYTES, .timeout = 1000,
    };
    int ret;

    if (!gpio_is_ready_dt(&event_pin)) {
        printk("ERROR D0 GPIO not ready; no capture started\n");
        return 0;
    }
    ret = gpio_pin_configure_dt(&event_pin, GPIO_OUTPUT_INACTIVE);
    if (ret < 0) {
        printk("ERROR D0 configure=%d; no capture started\n", ret);
        return 0;
    }

    if (!device_is_ready(mic)) {
        printk("ERROR microphone device initialization failed\n");
        return 0;
    }
    ret = i2s_configure(mic, I2S_DIR_RX, &config);
    if (ret < 0) {
        printk("ERROR microphone configure=%d\n", ret);
        return 0;
    }
    ret = i2s_trigger(mic, I2S_DIR_RX, I2S_TRIGGER_START);
    if (ret < 0) {
        printk("ERROR microphone start=%d\n", ret);
        return 0;
    }
    printk("LabLens activity v1: real PDM I2S0 CLK=42 DATA=41 16000Hz s16 mono D0=GPIO1\n");
    printk("config activate_rms=%d release_rms=%d hold_ms=%d settle_ms=%d\n",
           CONFIG_LABLENS_ACTIVATE_RMS, CONFIG_LABLENS_RELEASE_RMS,
           CONFIG_LABLENS_HOLD_MS, CONFIG_LABLENS_SETTLE_MS);

    uint64_t frame = 0, total_samples = 0;
    int64_t start_ms = 0;
    int64_t sum = 0;
    uint64_t squares = 0;
    uint32_t nonzero = 0, clipped = 0;
    int16_t minimum = INT16_MAX, maximum = INT16_MIN;
    struct activity detector = {0};

    while (true) {
        void *block;
        size_t bytes;
        ret = i2s_read(mic, &block, &bytes);
        if (ret < 0) {
            printk("ERROR capture timeout/overrun/DMA/queue failure=%d frame=%" PRIu64
                   "; stopping, forcing D0 LOW\n", ret, frame);
            break;
        }
        if (bytes != BLOCK_BYTES) {
            printk("ERROR malformed block bytes=%u\n", (unsigned int)bytes);
            k_mem_slab_free(&audio_slab, block);
            break;
        }
        if (frame++ < SETTLE_FRAMES) {
            k_mem_slab_free(&audio_slab, block);
            start_ms = k_uptime_get();
            continue;
        }
        const int16_t *samples = block;
        uint32_t rms = audio_rms(samples, SAMPLES_PER_FRAME);
        for (size_t i = 0; i < SAMPLES_PER_FRAME; ++i) {
            int32_t value = samples[i];
            sum += value;
            squares += (int64_t)value * value;
            nonzero += value != 0;
            clipped += value == INT16_MIN || value == INT16_MAX;
            if (value < minimum) { minimum = value; }
            if (value > maximum) { maximum = value; }
        }
        k_mem_slab_free(&audio_slab, block);
        total_samples += SAMPLES_PER_FRAME;
        uint64_t audio_ms = total_samples / 16;
        int64_t decision_ms = k_uptime_get();
        bool changed = activity_update(&detector, rms, audio_ms,
                                      CONFIG_LABLENS_ACTIVATE_RMS,
                                      CONFIG_LABLENS_RELEASE_RMS,
                                      CONFIG_LABLENS_HOLD_MS);
        if (changed) {
            ret = gpio_pin_set_dt(&event_pin, detector.active);
            if (ret < 0) {
                printk("ERROR D0 write=%d; stopping\n", ret);
                break;
            }
        }
        if (changed || (frame - SETTLE_FRAMES) % 5 == 0) {
            printk("activity t_ms=%" PRId64 " decision_ms=%" PRId64
                   " audio_ms=%" PRIu64 " frame=%" PRIu64 " rms=%u state=%u"
                   " event_id=%" PRIu64 " edge=%u last_above_ms=%" PRIu64 "\n",
                   k_uptime_get(), decision_ms, audio_ms, frame - SETTLE_FRAMES,
                   rms, detector.active, detector.event_id, changed,
                   detector.last_above_ms);
        }
        if ((frame - SETTLE_FRAMES) % 50 == 0) {
            printk("t_ms=%" PRId64 " frame=%" PRIu64 " samples=%" PRIu64
                   " elapsed_ms=%" PRId64 " min=%d max=%d mean=%" PRId64
                   " mean_square=%" PRIu64 " nonzero=%u clipped=%u\n",
                   k_uptime_get(), frame - SETTLE_FRAMES, total_samples,
                   k_uptime_get() - start_ms, minimum, maximum,
                   sum / 16000, squares / 16000, nonzero, clipped);
            sum = 0; squares = 0; nonzero = 0; clipped = 0;
            minimum = INT16_MAX; maximum = INT16_MIN;
#ifdef LABLENS_DUTY_CYCLE
            ret = i2s_trigger(mic, I2S_DIR_RX, I2S_TRIGGER_DROP);
            if (ret < 0) {
                printk("ERROR microphone pause=%d\n", ret);
                break;
            }
            k_sleep(K_SECONDS(1));
            ret = i2s_trigger(mic, I2S_DIR_RX, I2S_TRIGGER_START);
            if (ret < 0) {
                printk("ERROR microphone resume=%d\n", ret);
                break;
            }
#endif
        }
    }
    ret = gpio_pin_set_dt(&event_pin, 0);
    if (ret < 0) { printk("ERROR D0 fail-safe LOW failed=%d\n", ret); }
    ret = i2s_trigger(mic, I2S_DIR_RX, I2S_TRIGGER_DROP);
    if (ret < 0) { printk("ERROR capture cleanup=%d\n", ret); }
    return 0;
}
