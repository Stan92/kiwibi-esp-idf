idf_component_register(
    SRCS "src/Client.cpp" "src/Protocol.cpp" "src/Cipher.cpp" "src/Watcher.cpp"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES mqtt cjson mbedtls esp_timer esp_wifi esp_event esp_netif esp-tls nvs_flash spi_flash esp_app_format esp_hw_support
)
