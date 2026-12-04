#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "board.h"
#include "boot_stats.h"
#include "buttons.h"
#include "controller.h"
#include "events.h"
#include "hcsr04.h"
#include "pn532.h"
#include "pump.h"
#include "relay.h"
#include "ui.h"
#include "uplink.h"
#include "wifi.h"

static void blink_task(void *arg) {
  gpio_reset_pin(PIN_LED_STATUS);
  gpio_set_direction(PIN_LED_STATUS, GPIO_MODE_OUTPUT);
  for (;;) {
    gpio_set_level(PIN_LED_STATUS, 1);
    vTaskDelay(pdMS_TO_TICKS(100));
    gpio_set_level(PIN_LED_STATUS, 0);
    vTaskDelay(pdMS_TO_TICKS(900));
  }
}

void app_main(void) {
  //pump off before anything else gets to run
  ESP_ERROR_CHECK(relay_init());
  boot_stats_log();

  events_init();
  pump_init();
  buttons_init();         //this one sets up the GPIO ISR service too
  sensor_task_start();
  nfc_task_start();       //retries on its own until the PN532 answers

  //Pour path above works without the network. wifi and uplink come after on core 0
  //and only receive records
  wifi_start();
  uplink_start();

  ui_start();             //leds and buzzer, has to exist before the controller sends a cue

  static const controller_hooks_t hooks = {
    .cue = ui_cue,
    .log = uplink_log,
  };

  controller_start(&hooks); 

  xTaskCreatePinnedToCore(blink_task, "blink", 2048, NULL, 1, NULL, 1);
}
