idf_component_register(SRCS "ws_server.c" "wifi_manager.c" "uart_handler.c" "main.c"
                    INCLUDE_DIRS "include"
                    REQUIRES esp_wifi esp_event esp_netif nvs_flash esp_http_server esp_timer esp_driver_uart
                    EMBED_TXTFILES "index.html")
