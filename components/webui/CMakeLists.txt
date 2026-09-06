idf_component_register(SRCS "webui.c"
                    INCLUDE_DIRS "include"
                    PRIV_REQUIRES esp_http_server app_update readings)
