#include "uplink.h"

#include <arpa/inet.h>
#include <sys/socket.h>

#include <algorithm>
#include <cstring>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"

#include "frame.h"
#include "pour_record.h"
#include "reliable.h"
#include "wifi.h"

namespace { 
  constexpr int LOG_QUEUE_LEN = 32; //pours we can hold when offline 
  constexpr int RETRY_PAUSE_MIN_MS = 1000; //pause after send_reliable gives up 
  constexpr int RETRY_PAUSE_MAX_MS = 30000;

  const char* TAG = "uplink";
  
  QueueHandle_t s_log_q; //queue of finished pours
  uint32_t s_dropped;  //counts pours thrown away because mailbox full

  void uplink_task(void*) { 
    const int sock = socket(AF_INET, SOCK_DGRAM, 0);
    configASSERT(sock >=0);

    sockaddr_in server{};
    server.sin_family = AF_INET;
    server.sin_port = htons(CONFIG_POUR_SERVER_PORT);
    if (inet_pton(AF_INET, CONFIG_POUR_SERVER_IP, &server.sin_addr) != 1) { 
      ESP_LOGE(TAG, "bad server IP '%s', uplink disabled", CONFIG_POUR_SERVER_IP);
      vTaskDelete(nullptr);
    }

    //SEQ num starts at 1 on every boot. the random boot_id lets the server
    //tell "seq 1 again" from "seq 1 of a new run"
    const uint32_t boot_id = esp_random(); 
    uint32_t seq = 0;
    ESP_LOGI(TAG, "boot_id %08X, server %s:%d", (unsigned) boot_id, 
              CONFIG_POUR_SERVER_IP, CONFIG_POUR_SERVER_PORT);
    pour_record_t rec;

    for (;;) { 
      //Asleep here until the controller logs a pour 
      xQueueReceive(s_log_q, &rec, portMAX_DELAY);
      seq++;

      int pause_ms = RETRY_PAUSE_MIN_MS;
      for (;;) { 
        wifi_wait_up(); //No point sending into a dead link

        juggernog::PourRecord pr{};
        pr.boot_id = boot_id;
        pr.uid_len = rec.uid_len;
        std::memcpy(pr.uid, rec.uid, sizeof(pr.uid));
        pr.pour_ms = rec.pour_ms;
        pr.half = rec.half;
        pr.aborted = rec.aborted;
        //No wall clock on this chip so we send how old the record is 
        pr.age_ms = static_cast<uint32_t>((esp_timer_get_time() - rec.t_us) / 1000);

        juggernog::Frame frame{};
        frame.version = juggernog::VERSION;
        frame.type = juggernog::MsgType::POUR_EVENT;
        frame.sequence = seq; //same seq on every retry of this record
        frame.payload = juggernog::encode_pour_record(pr);

        //Phase 3 code, unchanged, send and wait for the ack with this seq
        //retransmit with exponential backoff and jitter
        juggernog::Frame reply{};
        juggernog::SendStats stats{};
        const juggernog::RetryConfig config{};
        if (juggernog::send_reliable(sock, frame, server, config, reply, stats)) {
          ESP_LOGI(TAG, "seq %u acked after %d transmission(s)", (unsigned)seq,
                   stats.transmissions);
          break;
        }

        // Retry budget spent (server down?). Keep the record and try again later.
        ESP_LOGW(TAG, "seq %u not acked, retrying in %d ms", (unsigned)seq, pause_ms);
        vTaskDelay(pdMS_TO_TICKS(pause_ms));
        pause_ms = std::min(pause_ms * 2, RETRY_PAUSE_MAX_MS);
      }
    }
  } //uplink_task
} //namespace

void uplink_start(void) {
  s_log_q = xQueueCreate(LOG_QUEUE_LEN, sizeof(pour_record_t));
  configASSERT(s_log_q);
  //Core 0 with the Wifi stack, priority 3, below every control task
  //the big stack is for send_reliable 2KB receive buffer
  xTaskCreatePinnedToCore(uplink_task, "uplink", 8192, nullptr, 3, nullptr, 0);
}

bool uplink_log(const pour_record_t* rec) {
  if (xQueueSend(s_log_q, rec, 0) == pdTRUE) {
    return true;
  }
  s_dropped++;
  ESP_LOGW(TAG, "log queue full, %u record(s) dropped so far", (unsigned)s_dropped);
  return false;
}