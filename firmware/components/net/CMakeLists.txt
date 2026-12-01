idf_component_register(SRCS "wifi.c" "uplink.cpp"
                       INCLUDE_DIRS "include"
                       REQUIRES events
                       PRIV_REQUIRES proto esp_wifi esp_netif esp_event nvs_flash
                                     lwip esp_timer esp_hw_support)