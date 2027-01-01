idf_component_register(
    SRCS "log_buffer.cpp" "setup_dns.cpp" "web_server.cpp" "wifi.cpp"
    INCLUDE_DIRS "include"
    EMBED_TXTFILES "web/index.html" "web/setup.html"
    REQUIRES core gotek_update online_update
    PRIV_REQUIRES esp_event esp_http_server esp_netif esp_rom esp_timer esp_wifi espressif__cjson lwip mdns nvs_flash)
# See log_buffer.cpp
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=esp_panic_handler")
