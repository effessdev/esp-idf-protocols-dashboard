#pragma once

#include "esp_http_server.h"
#include <stddef.h>

httpd_handle_t start_webserver(void);
void ws_broadcast(const char *data, size_t len);