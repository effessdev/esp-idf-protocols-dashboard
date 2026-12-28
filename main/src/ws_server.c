#include "ws_server.h"

#include "esp_log.h"
#include <stdio.h>
#include <string.h>

#define WS_SEND_BUF_SIZE 512
#define WS_JSON_ESCAPE_BUF_SIZE 384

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

static size_t json_escape(const char *src, size_t src_len, char *dst,
                          size_t dst_cap) {
  size_t out = 0;

  for (size_t i = 0; i < src_len && out + 1 < dst_cap; i++) {
    unsigned char c = (unsigned char)src[i];
    const char *esc = NULL;
    char esc_buf[8];

    switch (c) {
    case '"':
      esc = "\\\"";
      break;
    case '\\':
      esc = "\\\\";
      break;
    case '\n':
      esc = "\\n";
      break;
    case '\r':
      esc = "\\r";
      break;
    case '\t':
      esc = "\\t";
      break;
    default:
      // 0x20 is ASCII space; anything below it is a control character
      // (e.g. \x01, \x07) with no short JSON escape, so fall back to
      // the generic \u00XX form required by the JSON spec.
      if (c < 0x20) {
        // %04x zero-pads to exactly 4 hex digits, since JSON's \uXXXX
        // escape requires exactly four (e.g. \x01 must become \u0001,
        // not \u1).
        snprintf(esc_buf, sizeof(esc_buf), "\\u%04x", c);
        esc = esc_buf;
      }
      break;
    }

    if (esc != NULL) {
      size_t esc_len = strlen(esc);
      if (out + esc_len + 1 > dst_cap) {
        break;
      }
      memcpy(dst + out, esc, esc_len);
      out += esc_len;
    } else {
      dst[out++] = (char)c;
    }
  }

  dst[out] = '\0';
  return out;
}

void ws_broadcast_protocol_data(const char *protocol,
                                const char *data, size_t len) {
  char escaped[WS_JSON_ESCAPE_BUF_SIZE];
  json_escape(data, len, escaped, sizeof(escaped));

  char json_buf[WS_SEND_BUF_SIZE];
  int written = snprintf(json_buf, sizeof(json_buf),
                         "{\"protocol\":\"%s\",\"message\":\"%s\"}",
                         protocol, escaped);
  if (written < 0) {
    ESP_LOGE(TAG, "Failed to format protocol data JSON");
    return;
  }

  size_t json_len = (size_t)written;
  if (json_len >= sizeof(json_buf)) {
    json_len = sizeof(json_buf) - 1;
  }

  ws_broadcast(json_buf, json_len);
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