#include "wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "nvs_flash.h"

#define NET_UP BIT0

static const char *TAG = "wifi";

//An event group is a set of flag bits tasks can sleep on. One bit here
static EventGroupHandle_t s_net_events;

//Runs in the system event task whenever WiFi or IP state changes 
static void on_net(void *arg, esp_event_base_t base, int32_t id, void *data) { 
  if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) { 
    esp_wifi_connect();
  } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) { 
    xEventGroupClearBits(s_net_events, NET_UP);
    ESP_LOGW(TAG, "disconnected, retrying");
    esp_wifi_connect();
  } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP){ 
    const ip_event_got_ip_t *ev = (const ip_event_got_ip_t *)data;
    ESP_LOGI(TAG, "got IP " IPSTR, IP2STR(&ev->ip_info.ip));
    xEventGroupSetBits(s_net_events, NET_UP);
  }
}

void wifi_start(void) {
  //The wifi driver keeps calibration data in NVS ( a small flash key value store)
  esp_err_t err = nvs_flash_init();
  //NVS partition is full or was made by an older IDF version, wipe it and try again
  if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
    ESP_ERROR_CHECK(nvs_flash_erase());
    err = nvs_flash_init();
  }
  ESP_ERROR_CHECK(err);

  //the NET_UP bit lives here, has to exist before on_net can set or clear it
  s_net_events = xEventGroupCreate();
  configASSERT(s_net_events);

  //bring up the TCP/IP stack (lwIP), the default event loop, and the
  //station interface that glues the wifi driver to lwIP
  ESP_ERROR_CHECK(esp_netif_init());
  ESP_ERROR_CHECK(esp_event_loop_create_default());
  esp_netif_create_default_wifi_sta();

  //start the wifi driver with default settings, then hook on_net up to
  //every wifi event and to the got IP event
  wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
  ESP_ERROR_CHECK(esp_wifi_init(&init));
  ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                                      on_net, NULL, NULL));
  ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                                      on_net, NULL, NULL));

  //ssid and password come from menuconfig (Kconfig.projbuild) so they stay out of git
  wifi_config_t cfg = {
    .sta = {
      .ssid     = CONFIG_POUR_WIFI_SSID,
      .password = CONFIG_POUR_WIFI_PASSWORD,
    },
  };
  //station mode = join the router as a client. esp_wifi_start() only turns
  //the driver on, the actual connect happens in on_net on STA_START
  ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
  ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &cfg));
  ESP_ERROR_CHECK(esp_wifi_start());
}

//non blocking check. s_net_events is NULL if wifi_start() hasnt run yet
bool wifi_is_up(void) {
  return s_net_events && (xEventGroupGetBits(s_net_events) & NET_UP);
}

//sleep until NET_UP is set. pdFALSE = dont clear the bit when we wake up
//so every task waiting sees it, pdTRUE = wait for all the bits (only one here)
void wifi_wait_up(void) {
  xEventGroupWaitBits(s_net_events, NET_UP, pdFALSE, pdTRUE, portMAX_DELAY);
}