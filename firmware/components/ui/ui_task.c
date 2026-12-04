#include "ui.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "board.h"

#define TICK_MS 100 //how often the led patterns move along
#define ERROR_TICKS 10 //red led flashes for 1 s

#define BUZZ_MODE LEDC_LOW_SPEED_MODE
#define BUZZ_TIMER LEDC_TIMER_0
#define BUZZ_CHANNEL LEDC_CHANNEL_0
#define BUZZ_DUTY_ON 512 //50% of 10 bits

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

typedef struct {
  uint32_t hz; //pitch, 0 = silence
  uint32_t ms; //how long to hold it
} note_t;

//the jingles, each one is just a list of notes. change the numbers to change the tune
static const note_t JINGLE_TAP[] = { {1760, 60}, {2637, 90} }; //two quick notes going up
static const note_t JINGLE_SIZE[] = { {2637, 40} }; //one tiny blip
static const note_t JINGLE_CANCEL[] = { {440, 120}, {0, 60}, {440, 120} }; //two low notes
static const note_t JINGLE_DONE[] = { {1319, 90}, {1568, 90}, {2093, 90}, {2637, 180} }; //going up = good
static const note_t JINGLE_ERROR[] = { {880, 150}, {622, 150}, {440, 300} }; //going down = bad

//what the yellow led is doing right now
typedef enum {
  Y_OFF,
  Y_SOLID, //tag scanned, waiting on the cup
  Y_BLINK, //pump is running
} yellow_t;

static QueueHandle_t s_cue_q;

//passive buzzer: it needs a square wave, and the frequency of the wave is the pitch
static void play(const note_t *notes, int count) {
  for (int i = 0; i < count; i++) {
    if (notes[i].hz > 0) {
      ledc_set_freq(BUZZ_MODE, BUZZ_TIMER, notes[i].hz);
      ledc_set_duty(BUZZ_MODE, BUZZ_CHANNEL, BUZZ_DUTY_ON);
      ledc_update_duty(BUZZ_MODE, BUZZ_CHANNEL);
    }
    vTaskDelay(pdMS_TO_TICKS(notes[i].ms));
    ledc_set_duty(BUZZ_MODE, BUZZ_CHANNEL, 0); //quiet again between notes
    ledc_update_duty(BUZZ_MODE, BUZZ_CHANNEL);
  }
}

static void hw_init(void) {
  const gpio_config_t leds = {
    .pin_bit_mask = (1ULL << PIN_LED_YELLOW) | (1ULL << PIN_LED_RED),
    .mode = GPIO_MODE_OUTPUT,
  };
  ESP_ERROR_CHECK(gpio_config(&leds));

  const ledc_timer_config_t timer = {
    .speed_mode = BUZZ_MODE,
    .duty_resolution = LEDC_TIMER_10_BIT,
    .timer_num = BUZZ_TIMER,
    .freq_hz = 2000,
    .clk_cfg = LEDC_AUTO_CLK,
  };
  ESP_ERROR_CHECK(ledc_timer_config(&timer));

  const ledc_channel_config_t channel = {
    .gpio_num = PIN_BUZZER,
    .speed_mode = BUZZ_MODE,
    .channel = BUZZ_CHANNEL,
    .timer_sel = BUZZ_TIMER,
    .duty = 0, //starts silent
    .hpoint = 0,
  };
  ESP_ERROR_CHECK(ledc_channel_config(&channel));
}

static void ui_task(void *arg) {
  yellow_t yellow = Y_OFF;
  int error_ticks = 0;
  int phase = 0;

  hw_init();

  for (;;) {
    cue_t c;
    //wake up for a cue, or every 100 ms to move the blink patterns along
    if (xQueueReceive(s_cue_q, &c, pdMS_TO_TICKS(TICK_MS)) == pdTRUE) {
      //im stuck in play() while a jingle is going, so every case sets its
      //leds first and plays after
      switch (c) {
        case CUE_SCANNED:
          yellow = Y_SOLID;
          gpio_set_level(PIN_LED_YELLOW, 1);
          play(JINGLE_TAP, COUNT(JINGLE_TAP));
          break;
        case CUE_SIZE_CHANGED:
          play(JINGLE_SIZE, COUNT(JINGLE_SIZE));
          break;
        case CUE_CANCELLED:
          yellow = Y_OFF;
          gpio_set_level(PIN_LED_YELLOW, 0);
          gpio_set_level(PIN_LED_RED, 1); //red stays on for as long as the jingle
          play(JINGLE_CANCEL, COUNT(JINGLE_CANCEL));
          break;
        case CUE_POURING:
          yellow = Y_BLINK;
          break;
        case CUE_DONE:
          yellow = Y_OFF;
          gpio_set_level(PIN_LED_YELLOW, 0);
          play(JINGLE_DONE, COUNT(JINGLE_DONE));
          break;
        case CUE_ERROR:
          yellow = Y_OFF;
          gpio_set_level(PIN_LED_YELLOW, 0);
          gpio_set_level(PIN_LED_RED, 1);
          play(JINGLE_ERROR, COUNT(JINGLE_ERROR));
          error_ticks = ERROR_TICKS; //then flash it for another second
          break;
      }
    }

    //phase flips every time around, thats what makes the blinking
    phase ^= 1;
    gpio_set_level(PIN_LED_YELLOW, yellow == Y_SOLID || (yellow == Y_BLINK && phase));
    gpio_set_level(PIN_LED_RED, error_ticks > 0 && phase);
    if (error_ticks > 0) {
      error_ticks--;
    }
  }
}

void ui_start(void) {
  s_cue_q = xQueueCreate(8, sizeof(cue_t));
  configASSERT(s_cue_q);
  //core 1, priority 2, the lowest of my tasks so a jingle can never delay the pump
  xTaskCreatePinnedToCore(ui_task, "ui", 3072, NULL, 2, NULL, 1);
}

void ui_cue(cue_t c) {
  xQueueSend(s_cue_q, &c, 0); //0 = dont wait, the controller never gets held up by me
}
