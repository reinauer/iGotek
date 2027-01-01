idf_component_register(
    SRCS "log_buffer.cpp" "setup_dns.cpp" "web_server.cpp" "wifi.cpp"
    INCLUDE_DIRS "include"
    EMBED_TXTFILES "web/index.html" "web/setup.html"
    REQUIRES core gotek_update online_update
    PRIV_REQUIRES esp_event esp_http_server esp_netif esp_timer esp_wifi json lwip mdns nvs_flash)
