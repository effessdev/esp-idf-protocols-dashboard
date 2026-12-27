#include "driver/uart.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include <stdbool.h>
#include <string.h>

#define WIFI_SSID CONFIG_DASHBOARD_WIFI_SSID
#define WIFI_PASS CONFIG_DASHBOARD_WIFI_PASSWORD
#define WIFI_MAX_RETRY CONFIG_DASHBOARD_WIFI_MAXIMUM_RETRY

#define UART_PORT_NUM UART_NUM_1
#define UART_TX_PIN 32
#define UART_RX_PIN 33
#define UART_BAUD_RATE 115200
#define UART_BUF_SIZE 256

#define MAX_WS_CLIENTS 4

static const char *TAG = "wifi_station";
static const char *UART_TAG = "uart_task";

static httpd_handle_t s_server = NULL;

static httpd_handle_t start_webserver(void);

static EventGroupHandle_t s_wifi_event_group;
#define WIFI_CONNECTED_BIT BIT0
#define WIFI_FAIL_BIT BIT1

static int s_retry_num = 0;
static bool s_connected_once = false;

static esp_timer_handle_t s_reconnect_timer;
static const uint32_t s_backoff_ms[] = {1000, 2000,  4000,
                                        8000, 16000, 32000};
#define BACKOFF_LEVELS                                               \
  (sizeof(s_backoff_ms) / sizeof(s_backoff_ms[0]))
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
  ESP_LOGI(TAG, "Scheduling reconnect in %lu ms",
           (unsigned long)delay_ms);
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
  } else if (event_base == IP_EVENT &&
             event_id == IP_EVENT_STA_GOT_IP) {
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
  ESP_ERROR_CHECK(
      esp_timer_create(&reconnect_timer_args, &s_reconnect_timer));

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

  ESP_LOGI(TAG, "wifi_init_sta finished, connecting to SSID:%s",
           WIFI_SSID);

  EventBits_t bits = xEventGroupWaitBits(
      s_wifi_event_group, WIFI_CONNECTED_BIT | WIFI_FAIL_BIT, pdFALSE,
      pdFALSE, portMAX_DELAY);

  if (bits & WIFI_CONNECTED_BIT) {
    ESP_LOGI(TAG, "Connected to AP SSID:%s", WIFI_SSID);
    start_webserver();
  } else if (bits & WIFI_FAIL_BIT) {
    ESP_LOGI(TAG, "Failed to connect to SSID:%s", WIFI_SSID);
  } else {
    ESP_LOGE(TAG, "UNEXPECTED EVENT");
  }
}

extern const uint8_t
    index_html_start[] asm("_binary_index_html_start");
extern const uint8_t index_html_end[] asm("_binary_index_html_end");

static esp_err_t hello_get_handler(httpd_req_t *req) {
  size_t index_html_len = index_html_end - index_html_start;

  httpd_resp_set_type(req, "text/html");
  return httpd_resp_send(req, (const char *)index_html_start,
                         index_html_len);
}

static const httpd_uri_t hello_uri = {
    .uri = "/",
    .method = HTTP_GET,
    .handler = hello_get_handler,
    .user_ctx = NULL,
};

static esp_err_t ws_handler(httpd_req_t *req) {
  if (req->method == HTTP_GET) {
    ESP_LOGI(TAG, "WS client connected, fd=%d",
             httpd_req_to_sockfd(req));
    return ESP_OK;
  }

  httpd_ws_frame_t ws_pkt;
  uint8_t buf[128] = {0};
  memset(&ws_pkt, 0, sizeof(httpd_ws_frame_t));
  ws_pkt.type = HTTPD_WS_TYPE_TEXT;

  esp_err_t ret = httpd_ws_recv_frame(req, &ws_pkt, 0);
  if (ret != ESP_OK) {
    ESP_LOGE(TAG, "httpd_ws_recv_frame failed to get length: %d",
             ret);
    return ret;
  }

  if (ws_pkt.len && ws_pkt.len < sizeof(buf)) {
    ws_pkt.payload = buf;
    ret = httpd_ws_recv_frame(req, &ws_pkt, ws_pkt.len);
    if (ret != ESP_OK) {
      ESP_LOGE(TAG, "httpd_ws_recv_frame failed: %d", ret);
      return ret;
    }
  }

  if (ws_pkt.type == HTTPD_WS_TYPE_CLOSE) {
    ESP_LOGI(TAG, "WS client disconnected, fd=%d",
             httpd_req_to_sockfd(req));
  }

  return ESP_OK;
}

static const httpd_uri_t ws_uri = {
    .uri = "/ws",
    .method = HTTP_GET,
    .handler = ws_handler,
    .is_websocket = true,
};

typedef struct {
  httpd_handle_t hd;
  char data[UART_BUF_SIZE];
  size_t len;
} ws_async_arg_t;

static void ws_async_send(void *arg) {
  ws_async_arg_t *a = (ws_async_arg_t *)arg;
  httpd_ws_frame_t ws_pkt;
  memset(&ws_pkt, 0, sizeof(httpd_ws_frame_t));
  ws_pkt.final = true;
  ws_pkt.type = HTTPD_WS_TYPE_TEXT;
  ws_pkt.payload = (uint8_t *)a->data;
  ws_pkt.len = a->len;

  size_t client_count = 10;
  int client_fds[10];
  esp_err_t ret =
      httpd_get_client_list(a->hd, &client_count, client_fds);
  if (ret != ESP_OK) {
    ESP_LOGW(TAG, "httpd_get_client_list failed: %d", ret);
    free(a);
    return;
  }

  ESP_LOGI(TAG, "Broadcasting to %d connected client(s)",
           (int)client_count);

  for (size_t i = 0; i < client_count; i++) {
    if (httpd_ws_get_fd_info(a->hd, client_fds[i]) !=
        HTTPD_WS_CLIENT_WEBSOCKET) {
      continue;
    }
    esp_err_t send_ret =
        httpd_ws_send_frame_async(a->hd, client_fds[i], &ws_pkt);
    if (send_ret != ESP_OK) {
      ESP_LOGW(TAG, "WS send failed for fd=%d: %d", client_fds[i],
               send_ret);
    }
  }

  free(a);
}

static void ws_broadcast(const char *data, size_t len) {
  if (s_server == NULL) {
    return;
  }

  ws_async_arg_t *arg =
      (ws_async_arg_t *)malloc(sizeof(ws_async_arg_t));
  if (arg == NULL) {
    ESP_LOGE(TAG, "Failed to allocate WS broadcast buffer");
    return;
  }

  arg->hd = s_server;
  size_t copy_len =
      len < sizeof(arg->data) - 1 ? len : sizeof(arg->data) - 1;
  memcpy(arg->data, data, copy_len);
  arg->data[copy_len] = '\0';
  arg->len = copy_len;

  if (httpd_queue_work(s_server, ws_async_send, arg) != ESP_OK) {
    ESP_LOGW(TAG, "Failed to queue WS broadcast work");
    free(arg);
  }
}

static httpd_handle_t start_webserver(void) {
  httpd_handle_t server = NULL;
  httpd_config_t config = HTTPD_DEFAULT_CONFIG();

  ESP_LOGI(TAG, "Starting HTTP server on port %d",
           config.server_port);
  if (httpd_start(&server, &config) == ESP_OK) {
    httpd_register_uri_handler(server, &hello_uri);
    httpd_register_uri_handler(server, &ws_uri);
    s_server = server;
    return server;
  }

  ESP_LOGE(TAG, "Failed to start HTTP server");
  return NULL;
}

static void uart_init(void) {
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

static void uart_read_task(void *arg) {
  uint8_t *data = (uint8_t *)malloc(UART_BUF_SIZE);
  if (data == NULL) {
    ESP_LOGE(UART_TAG, "Failed to allocate UART read buffer");
    vTaskDelete(NULL);
    return;
  }

  while (1) {
    int len = uart_read_bytes(UART_PORT_NUM, data, UART_BUF_SIZE - 1,
                              pdMS_TO_TICKS(100));
    if (len > 0) {
      data[len] = '\0';
      ESP_LOGI(UART_TAG, "Received %d bytes: %s", len, (char *)data);
      ws_broadcast((const char *)data, (size_t)len);
    }
  }

  free(data);
  vTaskDelete(NULL);
}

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

  ESP_LOGI(TAG, "Starting Wi-Fi station");
  wifi_init_sta();
}