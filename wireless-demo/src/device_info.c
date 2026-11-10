#include <memfault/components.h>
#include <memfault/ports/zephyr/core.h>

/* Always report the same version that imgtool signs into the MCUboot image. */
void memfault_platform_get_device_info(sMemfaultDeviceInfo *info)
{
    // fills in the device identity, including its serial number
    memfault_zephyr_get_device_info(info);
    // software version from the same build setting used to sign the MCUboot image
    info->software_version = CONFIG_MCUBOOT_IMGTOOL_SIGN_VERSION;
}
