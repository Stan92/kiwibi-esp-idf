idf_component_register(
    SRCS "src/Client.cpp" "src/Protocol.cpp" "src/Cipher.cpp"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES mqtt cjson mbedtls esp_timer esp_wifi
)
