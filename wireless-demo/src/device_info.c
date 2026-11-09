#include <memfault/components.h>
#include <memfault/ports/zephyr/core.h>

/* Always report the same version that imgtool signs into the MCUboot image. */
void memfault_platform_get_device_info(sMemfaultDeviceInfo *info)
{
    memfault_zephyr_get_device_info(info);
    info->software_version = CONFIG_MCUBOOT_IMGTOOL_SIGN_VERSION;
}
