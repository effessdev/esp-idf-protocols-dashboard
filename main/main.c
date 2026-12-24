#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "nvs_flash.h"
#include <stdbool.h>
#include <string.h>

#define WIFI_SSID CONFIG_DASHBOARD_WIFI_SSID
#define WIFI_PASS CONFIG_DASHBOARD_WIFI_PASSWORD
#define WIFI_MAX_RETRY CONFIG_DASHBOARD_WIFI_MAXIMUM_RETRY

static const char *TAG = "wifi_station";

static httpd_handle_t start_webserver(void);

static EventGroupHandle_t s_wifi_event_group;
#define WIFI_CONNECTED_BIT BIT0
#define WIFI_FAIL_BIT BIT1

static int s_retry_num = 0;
static bool s_connected_once = false;

static esp_timer_handle_t s_reconnect_timer;
static const uint32_t s_backoff_ms[] = {1000, 2000, 4000, 8000, 16000, 32000};
#define BACKOFF_LEVELS (sizeof(s_backoff_ms) / sizeof(s_backoff_ms[0]))
static int s_backoff_level = 0;

static void reconnect_timer_callback(void *arg) {
  ESP_LOGI(TAG, "Reconnect timer fired, attempting to connect");
  esp_wifi_connect();
}

static void schedule_reconnect(void) {
  uint32_t delay_ms = s_backoff_ms[s_backoff_level];
  if (s_backoff_level < (int)BACKOFF_LEVELS - 1) {
    s_backoff_level++;
  }
  ESP_LOGI(TAG, "Scheduling reconnect in %lu ms", (unsigned long)delay_ms);
  esp_timer_start_once(s_reconnect_timer, (uint64_t)delay_ms * 1000);
}

static void wifi_event_handler(void *arg, esp_event_base_t event_base,
                               int32_t event_id, void *event_data) {
  if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
    esp_wifi_connect();
  } else if (event_base == WIFI_EVENT &&
             event_id == WIFI_EVENT_STA_DISCONNECTED) {
    xEventGroupClearBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
    if (s_connected_once) {
      ESP_LOGI(TAG, "Disconnected from AP, scheduling reconnect...");
      schedule_reconnect();
    } else if (s_retry_num < WIFI_MAX_RETRY) {
      s_retry_num++;
      ESP_LOGI(TAG, "Retrying connection to AP (%d/%d)", s_retry_num,
               WIFI_MAX_RETRY);
      schedule_reconnect();
    } else {
      xEventGroupSetBits(s_wifi_event_group, WIFI_FAIL_BIT);
      ESP_LOGI(TAG, "Connection to AP failed");
    }
  } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
    ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
    ESP_LOGI(TAG, "Got IP: " IPSTR, IP2STR(&event->ip_info.ip));
    s_retry_num = 0;
    s_backoff_level = 0;
    s_connected_once = true;
    xEventGroupSetBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
  }
}

static void wifi_init_sta(void) {
  s_wifi_event_group = xEventGroupCreate();

  const esp_timer_create_args_t reconnect_timer_args = {
      .callback = &reconnect_timer_callback,
      .name = "wifi_reconnect",
  };
  ESP_ERROR_CHECK(esp_timer_create(&reconnect_timer_args, &s_reconnect_timer));

  ESP_ERROR_CHECK(esp_netif_init());
  ESP_ERROR_CHECK(esp_event_loop_create_default());
  esp_netif_create_default_wifi_sta();

  wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
  ESP_ERROR_CHECK(esp_wifi_init(&cfg));

  esp_event_handler_instance_t instance_any_id;
  esp_event_handler_instance_t instance_got_ip;
  ESP_ERROR_CHECK(esp_event_handler_instance_register(
      WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL,
      &instance_any_id));
  ESP_ERROR_CHECK(esp_event_handler_instance_register(
      IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL,
      &instance_got_ip));

  wifi_config_t wifi_config = {
      .sta =
          {
              .ssid = WIFI_SSID,
              .password = WIFI_PASS,
              .threshold.authmode = WIFI_AUTH_WPA2_PSK,
          },
  };

  ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
  ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
  ESP_ERROR_CHECK(esp_wifi_start());

  ESP_LOGI(TAG, "wifi_init_sta finished, connecting to SSID:%s", WIFI_SSID);

  EventBits_t bits = xEventGroupWaitBits(s_wifi_event_group,
                                         WIFI_CONNECTED_BIT | WIFI_FAIL_BIT,
                                         pdFALSE, pdFALSE, portMAX_DELAY);

  if (bits & WIFI_CONNECTED_BIT) {
    ESP_LOGI(TAG, "Connected to AP SSID:%s", WIFI_SSID);
    start_webserver();
  } else if (bits & WIFI_FAIL_BIT) {
    ESP_LOGI(TAG, "Failed to connect to SSID:%s", WIFI_SSID);
  } else {
    ESP_LOGE(TAG, "UNEXPECTED EVENT");
  }
}

static esp_err_t hello_get_handler(httpd_req_t *req) {
  static const char hello_html[] =
      "<!DOCTYPE html>"
      "<html><head><title>ESP32 Dashboard</title></head>"
      "<body><h1>Hello World</h1>"
      "<p>Served from an ESP32 over Wi-Fi.</p>"
      "</body></html>";

  httpd_resp_set_type(req, "text/html");
  return httpd_resp_send(req, hello_html, HTTPD_RESP_USE_STRLEN);
}

static const httpd_uri_t hello_uri = {
    .uri = "/",
    .method = HTTP_GET,
    .handler = hello_get_handler,
    .user_ctx = NULL,
};

static httpd_handle_t start_webserver(void) {
  httpd_handle_t server = NULL;
  httpd_config_t config = HTTPD_DEFAULT_CONFIG();

  ESP_LOGI(TAG, "Starting HTTP server on port %d", config.server_port);
  if (httpd_start(&server, &config) == ESP_OK) {
    httpd_register_uri_handler(server, &hello_uri);
    return server;
  }

  ESP_LOGE(TAG, "Failed to start HTTP server");
  return NULL;
}

void app_main(void) {
  esp_err_t ret = nvs_flash_init();
  if (ret == ESP_ERR_NVS_NO_FREE_PAGES ||
      ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
    ESP_ERROR_CHECK(nvs_flash_erase());
    ret = nvs_flash_init();
  }
  ESP_ERROR_CHECK(ret);

  ESP_LOGI(TAG, "Starting Wi-Fi station");
  wifi_init_sta();
}