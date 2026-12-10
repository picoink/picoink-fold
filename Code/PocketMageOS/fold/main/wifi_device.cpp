#include <algorithm>
#include <cstring>

#include "esp_event.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "wifi.h"
namespace fold {
namespace {
struct Event {
  RadioEvent type;
  char name[33];
  esp_ip4_addr_t ip;
};
QueueHandle_t events;
bool started;
esp_netif_t* station;
void receive(void*, esp_event_base_t base, int32_t id, void* data) {
  Event event{};
  if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
    wifi_ap_record_t ap{};
    if (esp_wifi_sta_get_ap_info(&ap) != ESP_OK)
      return;
    memcpy(event.name, ap.ssid, 32);
    event.ip = static_cast<ip_event_got_ip_t*>(data)->ip_info.ip;
    event.type = RadioEvent::Connected;
  } else if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) {
    event.type = static_cast<wifi_event_sta_scan_done_t*>(data)->status == 0
                     ? RadioEvent::Scan
                     : RadioEvent::ScanError;
  } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
    auto* drop = static_cast<wifi_event_sta_disconnected_t*>(data);
    if (drop->reason == WIFI_REASON_ASSOC_LEAVE)
      return;
    memcpy(event.name, drop->ssid, std::min<unsigned>(drop->ssid_len, 32));
    event.type =
        (drop->reason == WIFI_REASON_AUTH_FAIL || drop->reason == WIFI_REASON_HANDSHAKE_TIMEOUT ||
         drop->reason == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT)
            ? RadioEvent::BadPassword
            : RadioEvent::Lost;
  } else
    return;
  xQueueSend(events, &event, 0);
}
bool initialize() {
  static bool initialized = []() {
    if (esp_netif_init() != ESP_OK)
      return false;
    auto err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE)
      return false;
    station = esp_netif_create_default_wifi_sta();
    events = xQueueCreate(16, sizeof(Event));
    if (!station || !events)
      return false;
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    return esp_wifi_init(&cfg) == ESP_OK && esp_wifi_set_storage(WIFI_STORAGE_RAM) == ESP_OK &&
           esp_wifi_set_mode(WIFI_MODE_STA) == ESP_OK &&
           esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, receive, nullptr) == ESP_OK &&
           esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, receive, nullptr) == ESP_OK;
  }();
  if (initialized && !started)
    started = esp_wifi_start() == ESP_OK;
  return started;
}
}
uint64_t radioMillis() {
  return esp_timer_get_time() / 1000;
}
bool radioScan() {
  return initialize() && esp_wifi_scan_start(nullptr, false) == ESP_OK;
}
void radioDisconnect() {
  if (started) {
    esp_wifi_scan_stop();
    esp_wifi_disconnect();
    xQueueReset(events);
  }
}
bool radioConnect(const std::string& name, const std::string& password) {
  if (name.empty() || name.size() > 32 || password.size() > 64 || !initialize())
    return false;
  wifi_config_t cfg{};
  memcpy(cfg.sta.ssid, name.data(), name.size());
  memcpy(cfg.sta.password, password.data(), password.size());
  cfg.sta.threshold.authmode = password.empty() ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA_PSK;
  return esp_wifi_set_config(WIFI_IF_STA, &cfg) == ESP_OK && esp_wifi_connect() == ESP_OK;
}
RadioUpdate radioPoll() {
  Event e{};
  if (!events || xQueueReceive(events, &e, 0) != pdTRUE)
    return {};
  RadioUpdate result;
  result.type = e.type;
  result.name = e.name;
  if (e.type == RadioEvent::Connected) {
    char ip[16]{};
    esp_ip4addr_ntoa(&e.ip, ip, sizeof(ip));
    result.ip = ip;
  }
  if (e.type == RadioEvent::Scan) {
    uint16_t count = 0;
    if (esp_wifi_scan_get_ap_num(&count) != ESP_OK) {
      result.type = RadioEvent::ScanError;
      esp_wifi_clear_ap_list();
      return result;
    }
    count = std::min<uint16_t>(count, 48);
    std::vector<wifi_ap_record_t> records(count);
    if (!count)
      esp_wifi_clear_ap_list();
    else if (esp_wifi_scan_get_ap_records(&count, records.data()) != ESP_OK) {
      result.type = RadioEvent::ScanError;
      esp_wifi_clear_ap_list();
      return result;
    }
    for (const auto& ap : records) {
      std::string name(reinterpret_cast<const char*>(ap.ssid),
                       strnlen(reinterpret_cast<const char*>(ap.ssid), 32));
      if (!name.empty() && std::none_of(result.networks.begin(), result.networks.end(),
                                        [&](const auto& p) { return p.name == name; }))
        result.networks.push_back({name, ap.authmode != WIFI_AUTH_OPEN});
    }
  }
  return result;
}
}
