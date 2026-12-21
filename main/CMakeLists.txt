idf_component_register(SRCS "esp32c3-envmon.c"
                    INCLUDE_DIRS ".")

# sdkconfig.cmake 会展开名称中的 ${...}，而固件使用原值。
idf_build_get_property(config_file SDKCONFIG_JSON)
file(READ "${config_file}" config_json)
string(JSON device_name GET "${config_json}" ENVMON_DEVICE_NAME)

# BLE 广播的 31 字节扣除 Flags（3）、满载服务数据（14）和名称字段头（2）。
string(LENGTH "${device_name}" name_len)
if(name_len GREATER 12 OR NOT device_name MATCHES "^[A-Za-z0-9-]+$" OR device_name MATCHES "^-|-$")
    # 配置阶段不能报错，否则无法再打开 menuconfig 修正名称。
    fail_target(invalid_device_name
        "CONFIG_ENVMON_DEVICE_NAME must be 1-12 ASCII letters, digits or hyphens, without leading or trailing hyphens.")
    add_dependencies(${COMPONENT_LIB} invalid_device_name)
endif()
