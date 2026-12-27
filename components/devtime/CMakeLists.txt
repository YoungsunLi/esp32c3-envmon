idf_component_register(SRCS "devtime.c" "zones.c"
                    INCLUDE_DIRS "include"
                    PRIV_REQUIRES esp_netif lwip nvs_flash)
