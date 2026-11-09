#include <memfault/components.h>
#include <soc/usb_serial_jtag_reg.h>
#include <zephyr/drivers/hwinfo.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/sys_io.h>

void memfault_metrics_heartbeat_collect_data(void)
{
    /* USB frame numbers advance every millisecond while the host is active. */
    uint32_t before = sys_read32(USB_SERIAL_JTAG_FRAM_NUM_REG);
    k_sleep(K_MSEC(3));
    uint32_t after = sys_read32(USB_SERIAL_JTAG_FRAM_NUM_REG);
    unsigned int usb_active = ((before ^ after) & USB_SERIAL_JTAG_SOF_FRAME_INDEX) != 0;
    MEMFAULT_METRIC_SET_UNSIGNED(UsbHostActive, usb_active);

    uint32_t cause;
    if (hwinfo_get_reset_cause(&cause) == 0) {
        MEMFAULT_METRIC_SET_UNSIGNED(BrownoutAtBoot, (cause & RESET_BROWNOUT) != 0);
    }
    printk("LabLens power: USB host active=%u\n", usb_active);
}
