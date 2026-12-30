#include "spi_handler.h"

#include "driver/spi_slave.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>

#include "ws_server.h"

#define SPI_SLAVE_HOST SPI2_HOST
#define SPI_MOSI_PIN 13
#define SPI_MISO_PIN 12
#define SPI_SCLK_PIN 14
#define SPI_CS_PIN 15
#define SPI_BUF_SIZE 128

static const char *SPI_TAG = "spi_task";

/* The master clocks out SPI_BUF_SIZE bytes whether or not the slave
 * has that much to say, so every reply is padded with zeros after
 * the "OK" so the master always receives a fixed-size frame. */
static const char SPI_REPLY[] = "OK";

void spi_slave_init(void) {
  spi_bus_config_t buscfg = {
      .mosi_io_num = SPI_MOSI_PIN,
      .miso_io_num = SPI_MISO_PIN,
      .sclk_io_num = SPI_SCLK_PIN,
      .quadwp_io_num = -1,
      .quadhd_io_num = -1,
  };

  spi_slave_interface_config_t slvcfg = {
      .spics_io_num = SPI_CS_PIN,
      .flags = 0,
      .queue_size = 3,
      .mode = 0,
      .post_setup_cb = NULL,
      .post_trans_cb = NULL,
  };

  ESP_ERROR_CHECK(spi_slave_initialize(SPI_SLAVE_HOST, &buscfg,
                                       &slvcfg, SPI_DMA_CH_AUTO));

  ESP_LOGI(SPI_TAG,
           "SPI slave initialized: MOSI=GPIO%d MISO=GPIO%d "
           "SCLK=GPIO%d CS=GPIO%d",
           SPI_MOSI_PIN, SPI_MISO_PIN, SPI_SCLK_PIN, SPI_CS_PIN);
}

void spi_slave_task(void *arg) {
  /* DMA-capable buffers are required for spi_slave_transmit's
   * rx_buffer/tx_buffer. */
  uint8_t *rx_buf =
      (uint8_t *)heap_caps_malloc(SPI_BUF_SIZE, MALLOC_CAP_DMA);
  uint8_t *tx_buf =
      (uint8_t *)heap_caps_malloc(SPI_BUF_SIZE, MALLOC_CAP_DMA);
  if (rx_buf == NULL || tx_buf == NULL) {
    ESP_LOGE(SPI_TAG, "Failed to allocate SPI DMA buffers");
    free(rx_buf);
    free(tx_buf);
    vTaskDelete(NULL);
    return;
  }

  memset(tx_buf, 0, SPI_BUF_SIZE);
  memcpy(tx_buf, SPI_REPLY, sizeof(SPI_REPLY) - 1);

  while (1) {
    memset(rx_buf, 0, SPI_BUF_SIZE);

    spi_slave_transaction_t t = {
        .length = SPI_BUF_SIZE * 8,
        .tx_buffer = tx_buf,
        .rx_buffer = rx_buf,
    };

    esp_err_t ret =
        spi_slave_transmit(SPI_SLAVE_HOST, &t, portMAX_DELAY);
    if (ret != ESP_OK) {
      ESP_LOGE(SPI_TAG, "spi_slave_transmit failed: %d", ret);
      continue;
    }

    /* trans_len is in bits; a transaction with no bytes clocked in
     * yet still completes once the master releases CS, so skip it. */
    size_t len = t.trans_len / 8;
    if (len > 0) {
      ESP_LOGI(SPI_TAG, "Received %d bytes, replied OK", (int)len);
      ws_broadcast_protocol_data("spi", (const char *)rx_buf, len);
    }
  }

  free(rx_buf);
  free(tx_buf);
  vTaskDelete(NULL);
}