idf_component_register(SRCS "display.c" "ui.c"
                            "fonts/barlow_60.c" "fonts/barlow_40.c" "fonts/barlow_34.c" "fonts/barlow_28.c" "fonts/barlow_16.c"
                            "fonts/noto_16.c" "fonts/noto_16_medium.c"
                    INCLUDE_DIRS "include"
                    PRIV_REQUIRES esp_lcd esp_driver_spi esp_driver_ledc esp_driver_gpio esp_lvgl_port lvgl nvs_flash esp_app_format esp_timer readings history wifi comfort devtime board)
