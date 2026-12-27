idf_component_register(SRCS "webui.c"
                    INCLUDE_DIRS "include"
                    PRIV_REQUIRES esp_http_server app_update esp_app_format esp_timer cjson
                                  readings history devtime sensors wifi comfort display
                    EMBED_FILES "${CMAKE_CURRENT_BINARY_DIR}/index.html" "www/num.woff2")

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/www/lang.js")
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/www/lang.js" LANG_JS)
configure_file(www/index.html index.html @ONLY)
