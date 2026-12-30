idf_component_register(SRCS "src/ws_server.c" "src/wifi_manager.c" "src/uart_handler.c" "src/spi_handler.c" "src/main.c"
                    INCLUDE_DIRS "include" "src"
                    REQUIRES esp_wifi esp_event esp_netif nvs_flash esp_http_server esp_timer esp_driver_uart esp_driver_spi
                    EMBED_TXTFILES "web/index.html")
