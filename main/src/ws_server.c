#include "ws_server.h"

#include "esp_log.h"
#include <stdio.h>
#include <string.h>

#include "uart_handler.h"

#define WS_SEND_BUF_SIZE 512

static const char *TAG = "wifi_station";

static httpd_handle_t s_server = NULL;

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

/* Keeps only printable ASCII (0x20-0x7E), newline (0x0A), and
 * backspace (0x08) bytes, in place. Mirrors the incoming UART filter
 * so only those bytes are ever written out over UART, regardless of
 * what a WS client sends. Returns the filtered length. */
static size_t filter_terminal_bytes(uint8_t *data, size_t len) {
  size_t out_len = 0;
  for (size_t i = 0; i < len; i++) {
    uint8_t b = data[i];
    if (b == 0x08 || b == 0x0A || (b >= 0x20 && b <= 0x7E)) {
      data[out_len++] = b;
    }
  }
  return out_len;
}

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

    if ((ws_pkt.type == HTTPD_WS_TYPE_TEXT ||
         ws_pkt.type == HTTPD_WS_TYPE_BINARY) &&
        ws_pkt.len > 0) {
      size_t filtered_len =
          filter_terminal_bytes(ws_pkt.payload, ws_pkt.len);
      if (filtered_len > 0) {
        uart_send_bytes(ws_pkt.payload, filtered_len);
      }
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
  char data[WS_SEND_BUF_SIZE];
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

void ws_broadcast(const char *data, size_t len) {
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

httpd_handle_t start_webserver(void) {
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