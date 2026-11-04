/* Optional Zephyr Wi-Fi connectivity alongside the existing BLE/FOTA service. */
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/net_event.h>
#include <zephyr/net/net_mgmt.h>
#include <zephyr/net/wifi_mgmt.h>
#include <zephyr/sys/atomic.h>

LOG_MODULE_REGISTER(lablens_wifi, LOG_LEVEL_INF);
static struct net_mgmt_event_callback wifi_callback;
static struct k_work_delayable reconnect;
static atomic_t associated;

static void connect_stored(struct k_work *work)
{
 ARG_UNUSED(work);
 struct net_if *iface = net_if_get_wifi_sta();
 if (iface && !atomic_get(&associated)) {
  int err = net_mgmt(NET_REQUEST_WIFI_CONNECT_STORED, iface, NULL, 0);
  if (err) {
   LOG_INF("Wi-Fi waiting for saved credentials/AP (%d); use wifi cred add -h", err);
  }
 }
 k_work_reschedule(&reconnect, K_SECONDS(30));
}

static void wifi_event(struct net_mgmt_event_callback *cb, uint64_t event,
                       struct net_if *iface)
{
 if (iface != net_if_get_wifi_sta()) {
  return;
 }
 if (event == NET_EVENT_WIFI_CONNECT_RESULT && cb->info &&
     cb->info_length >= sizeof(struct wifi_status)) {
  const struct wifi_status *status = cb->info;
  atomic_set(&associated, status->status == 0);
  if (status->status == 0) {
   net_dhcpv4_start(iface);
   LOG_INF("Wi-Fi associated; requesting DHCP address (net iface)");
  }
 } else if (event == NET_EVENT_WIFI_DISCONNECT_RESULT) {
  atomic_clear(&associated);
  net_dhcpv4_stop(iface);
  k_work_reschedule(&reconnect, K_SECONDS(5));
 }
}

void lablens_wifi_start(void)
{
 k_work_init_delayable(&reconnect, connect_stored);
 net_mgmt_init_event_callback(&wifi_callback, wifi_event,
                             NET_EVENT_WIFI_CONNECT_RESULT | NET_EVENT_WIFI_DISCONNECT_RESULT);
 net_mgmt_add_event_callback(&wifi_callback);
 k_work_reschedule(&reconnect, K_SECONDS(2));
 LOG_INF("Wi-Fi enabled; provision WPA2 2.4 GHz network with wifi cred shell");
}
