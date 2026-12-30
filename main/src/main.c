#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"

#include "spi_handler.h"
#include "uart_handler.h"
#include "wifi_manager.h"

static const char *TAG = "wifi_station";

void app_main(void) {
  esp_err_t ret = nvs_flash_init();
  if (ret == ESP_ERR_NVS_NO_FREE_PAGES ||
      ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
    ESP_ERROR_CHECK(nvs_flash_erase());
    ret = nvs_flash_init();
  }
  ESP_ERROR_CHECK(ret);

  uart_init();
  xTaskCreate(uart_read_task, "uart_read_task", 4096, NULL, 5, NULL);

  spi_slave_init();
  xTaskCreate(spi_slave_task, "spi_slave_task", 4096, NULL, 5, NULL);

  ESP_LOGI(TAG, "Starting Wi-Fi station");
  wifi_init_sta();
}