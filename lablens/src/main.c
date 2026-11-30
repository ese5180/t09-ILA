/* Signed BLE firmware management. */
#include <errno.h>
#include <zephyr/kernel.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/printk.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/bluetooth/hci.h>
#include <zephyr/bluetooth/uuid.h>

#include <zephyr/dfu/mcuboot.h>
#include <zephyr/mgmt/mcumgr/transport/smp_bt.h>
#define LABLENS_FW_VERSION CONFIG_MCUBOOT_IMGTOOL_SIGN_VERSION


#define LABLENS_SERVICE_VAL \
 BT_UUID_128_ENCODE(0x83177c5a, 0x4806, 0x4f5a, 0xaabc, 0x9089812d0001)
static const struct bt_uuid_128 service_uuid = BT_UUID_INIT_128(LABLENS_SERVICE_VAL);

static const struct bt_uuid_128 version_uuid = BT_UUID_INIT_128(
 BT_UUID_128_ENCODE(0x83177c5a, 0x4806, 0x4f5a, 0xaabc, 0x9089812d0003));
static ssize_t read_version(struct bt_conn *conn, const struct bt_gatt_attr *attr,
                           void *buf, uint16_t len, uint16_t offset)
{
 return bt_gatt_attr_read(conn, attr, buf, len, offset,
                          LABLENS_FW_VERSION, sizeof(LABLENS_FW_VERSION) - 1);
}

BT_GATT_SERVICE_DEFINE(lablens_svc,
 BT_GATT_PRIMARY_SERVICE(&service_uuid),
 BT_GATT_CHARACTERISTIC(&version_uuid.uuid, BT_GATT_CHRC_READ,
                        BT_GATT_PERM_READ, read_version, NULL, NULL),
 BT_GATT_CUD("LabLens firmware version", BT_GATT_PERM_READ)
);

static const struct bt_data ad[] = {
 BT_DATA_BYTES(BT_DATA_FLAGS, BT_LE_AD_GENERAL | BT_LE_AD_NO_BREDR),
 /* Advertise management service for update clients; discover LabLens after
  * connection. Both UUIDs would exceed the legacy advertising size limit.
  */
 BT_DATA_BYTES(BT_DATA_UUID128_ALL, SMP_BT_SVC_UUID_VAL),
};
static const struct bt_data sd[] = {
 BT_DATA(BT_DATA_NAME_COMPLETE, CONFIG_BT_DEVICE_NAME,
         sizeof(CONFIG_BT_DEVICE_NAME) - 1),
};

static void connected(struct bt_conn *conn, uint8_t err)
{
 if (err) {
  printk("Connection failed: 0x%02x\n", err);
 } else {
  printk("Connected; pair to manage firmware\n");
 }
}
static void disconnected(struct bt_conn *conn, uint8_t reason)
{
 printk("Disconnected: 0x%02x\n", reason);
}
BT_CONN_CB_DEFINE(conn_callbacks) = {
 .connected = connected,
 .disconnected = disconnected,
};
static void passkey_display(struct bt_conn *conn, unsigned int passkey)
{
 printk("Pairing passkey: %06u\n", passkey);
}
static void pairing_cancel(struct bt_conn *conn)
{
 printk("Pairing cancelled\n");
}
static struct bt_conn_auth_cb auth_cb = {
 .passkey_display = passkey_display,
 .cancel = pairing_cancel,
};

void lablens_transcribe_start(void);
void lablens_vision_start(void);

int main(void)
{
 int err;

 /* Local recording controls run even if Bluetooth initialization fails. */
 lablens_transcribe_start();
 lablens_vision_start();
 err = bt_conn_auth_cb_register(&auth_cb);
 if (err) {
  printk("Authentication callback failed: %d\n", err);
  return 0;
 }
 err = bt_enable(NULL);
 if (err) {
  printk("Bluetooth initialization failed: %d\n", err);
  return 0;
 }
 err = settings_load();
 if (err) {
  printk("Settings load failed: %d\n", err);
  return 0;
 }
 err = bt_le_adv_start(BT_LE_ADV_CONN_FAST_1, ad, ARRAY_SIZE(ad),
                       sd, ARRAY_SIZE(sd));
 if (err) {
  printk("Advertising failed: %d\n", err);
  return 0;
 }
 printk("LabLens firmware %s advertising: %s\n", LABLENS_FW_VERSION, CONFIG_BT_DEVICE_NAME);
 printk("Image confirmed: %s\n", boot_is_img_confirmed() ? "yes" : "no");
 /* Operator confirms a test update via MCUmgr after checking firmware health.
  * No automatic confirmation: an unconfirmed image reverts on next reset.
  */
 k_sleep(K_FOREVER);
 return 0;
}
