#include <inttypes.h>
#include <limits.h>
#include <zephyr/kernel.h>
#include <zephyr/drivers/i2s.h>
#include <zephyr/sys/printk.h>

#define SAMPLES_PER_FRAME 320
#define BLOCK_BYTES (SAMPLES_PER_FRAME * sizeof(int16_t))
K_MEM_SLAB_DEFINE(audio_slab, BLOCK_BYTES, 12, 4);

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
    printk("LabLens real PDM RX: I2S0 CLK=42 DATA=41 16000Hz s16 mono; discard=10 frames\n");

    uint64_t frame = 0, total_samples = 0;
    int64_t start_ms = 0;
    int64_t sum = 0;
    uint64_t squares = 0;
    uint32_t nonzero = 0, clipped = 0;
    int16_t minimum = INT16_MAX, maximum = INT16_MIN;

    while (true) {
        void *block;
        size_t bytes;
        ret = i2s_read(mic, &block, &bytes);
        if (ret < 0) {
            printk("ERROR capture=%d frame=%" PRIu64 "; stopping\n", ret, frame);
            break;
        }
        if (bytes != BLOCK_BYTES) {
            printk("ERROR malformed block bytes=%u\n", (unsigned int)bytes);
            k_mem_slab_free(&audio_slab, block);
            break;
        }
        if (frame++ < 10) {
            k_mem_slab_free(&audio_slab, block);
            start_ms = k_uptime_get();
            continue;
        }
        const int16_t *samples = block;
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
        if ((frame - 10) % 50 == 0) {
            printk("t_ms=%" PRId64 " frame=%" PRIu64 " samples=%" PRIu64
                   " elapsed_ms=%" PRId64 " min=%d max=%d mean=%" PRId64
                   " mean_square=%" PRIu64 " nonzero=%u clipped=%u\n",
                   k_uptime_get(), frame - 10, total_samples,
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
    ret = i2s_trigger(mic, I2S_DIR_RX, I2S_TRIGGER_DROP);
    if (ret < 0) { printk("ERROR capture cleanup=%d\n", ret); }
    return 0;
}
