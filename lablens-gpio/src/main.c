#include <inttypes.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>

#define EVENT_PERIOD_MS 1000
#define PULSE_MS 50

static const struct gpio_dt_spec event_pin =
    GPIO_DT_SPEC_GET(DT_PATH(zephyr_user), event_gpios);

int main(void)
{
    int ret;
    uint64_t event_id = 0;

    if (!gpio_is_ready_dt(&event_pin)) {
        printk("ERROR: D0 GPIO device not ready\n");
        return 0;
    }
    ret = gpio_pin_configure_dt(&event_pin, GPIO_OUTPUT_INACTIVE);
    if (ret < 0) {
        printk("ERROR: D0 configure: %d\n", ret);
        return 0;
    }

    printk("LabLens GPIO: D0=GPIO1, period=1000 ms, HIGH=50 ms\n");
    int64_t next_event = k_uptime_get() + EVENT_PERIOD_MS;

    while (true) {
        k_sleep(K_TIMEOUT_ABS_MS(next_event));
        ret = gpio_pin_set_dt(&event_pin, 1);
        if (ret < 0) {
            printk("ERROR: D0 HIGH: %d\n", ret);
            break;
        }
        int64_t timestamp = k_uptime_get();

        /* Print only after lowering D0 so USB output cannot stretch HIGH. */
        k_sleep(K_TIMEOUT_ABS_MS(timestamp + PULSE_MS));
        ret = gpio_pin_set_dt(&event_pin, 0);
        if (ret < 0) {
            printk("ERROR: D0 LOW: %d\n", ret);
            break;
        }
        printk("event_id=%" PRIu64 " timestamp_ms=%" PRId64 "\n",
               ++event_id, timestamp);

        next_event += EVENT_PERIOD_MS;
        if (k_uptime_get() >= next_event) {
            /* Fail visibly rather than emit catch-up pulses. */
            printk("ERROR: event deadline missed; stopping\n");
            break;
        }
    }
    (void)gpio_pin_set_dt(&event_pin, 0);
    return 0;
}
