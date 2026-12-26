idf_component_register(SRCS "sensirion.c" "temp_rh.c" "scd30.c" "scd4x.c" "sensors.c"
                    INCLUDE_DIRS "include"
                    REQUIRES esp_driver_i2c
                    PRIV_REQUIRES readings board esp_timer)
