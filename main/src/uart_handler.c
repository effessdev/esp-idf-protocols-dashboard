#include "uart_handler.h"

#include "driver/uart.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdlib.h>

#include "ws_server.h"

#define UART_PORT_NUM UART_NUM_1
#define UART_TX_PIN 32
#define UART_RX_PIN 33
#define UART_BAUD_RATE 115200
#define UART_BUF_SIZE 256

static const char *UART_TAG = "uart_task";

void uart_init(void) {
  uart_config_t uart_config = {
      .baud_rate = UART_BAUD_RATE,
      .data_bits = UART_DATA_8_BITS,
      .parity = UART_PARITY_DISABLE,
      .stop_bits = UART_STOP_BITS_1,
      .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
      .source_clk = UART_SCLK_DEFAULT,
  };

  ESP_ERROR_CHECK(uart_driver_install(
      UART_PORT_NUM, UART_BUF_SIZE * 2, 0, 0, NULL, 0));
  ESP_ERROR_CHECK(uart_param_config(UART_PORT_NUM, &uart_config));
  ESP_ERROR_CHECK(uart_set_pin(UART_PORT_NUM, UART_TX_PIN,
                               UART_RX_PIN, UART_PIN_NO_CHANGE,
                               UART_PIN_NO_CHANGE));

  ESP_LOGI(UART_TAG,
           "UART%d initialized: TX=GPIO%d RX=GPIO%d baud=%d",
           UART_PORT_NUM, UART_TX_PIN, UART_RX_PIN, UART_BAUD_RATE);
}

void uart_read_task(void *arg) {
  uint8_t *data = (uint8_t *)malloc(UART_BUF_SIZE);
  if (data == NULL) {
    ESP_LOGE(UART_TAG, "Failed to allocate UART read buffer");
    vTaskDelete(NULL);
    return;
  }

  while (1) {
    /* Reads up to UART_BUF_SIZE - 1 bytes per iteration, so messages
     * larger than that are logged and broadcast as separate chunks
     * across iterations. */
    int len = uart_read_bytes(UART_PORT_NUM, data, UART_BUF_SIZE - 1,
                              pdMS_TO_TICKS(100));
    if (len > 0) {
      /* Only printable ASCII (0x20-0x7E), newline (0x0A), and
       * backspace (0x08) are supported; everything else (other
       * control bytes, DEL, non-ASCII) is dropped so the terminal
       * only ever has to render appends and backspace-erases. */
      int ascii_len = 0;
      for (int i = 0; i < len; i++) {
        uint8_t b = data[i];
        if (b == 0x08 || b == 0x0A || (b >= 0x20 && b <= 0x7E)) {
          data[ascii_len++] = b;
        }
      }

      if (ascii_len > 0) {
        data[ascii_len] = '\0';
        ESP_LOGI(UART_TAG, "Received %d bytes: %s", ascii_len,
                 (char *)data);
        ws_broadcast((const char *)data, (size_t)ascii_len);
      }
    }
  }

  free(data);
  vTaskDelete(NULL);
}

void uart_send_bytes(const uint8_t *data, size_t len) {
  if (len == 0) {
    return;
  }
  uart_write_bytes(UART_PORT_NUM, (const char *)data, len);
}
