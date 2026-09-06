idf_component_register(SRCS "webui.c"
                    INCLUDE_DIRS "include"
                    PRIV_REQUIRES esp_http_server app_update esp_app_format esp_wifi esp_netif esp_timer cjson nvs_flash
                                  readings history devtime sensors wifi
                    EMBED_FILES "www/index.html" "www/num.woff2")
