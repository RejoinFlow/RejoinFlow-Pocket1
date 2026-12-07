idf_build_get_property(board_v3_non_touch CB_BOARD_V3_NON_TOUCH)
idf_build_get_property(board_v3_sd_nand CB_BOARD_V3_SD_NAND)
idf_build_get_property(keyboard_writing CB_KEYBOARD_WRITING)
if(board_v3_non_touch)
    set(board_requires esp_driver_rmt)
endif()

idf_component_register(SRCS "main.c" "action_dictation.c" "phone_setup.c" "device_panel.c" "device_settings.c" "device_tools.c" "key_wakeup.c" "clock.c" "network_clock.c" "haptic_sequence.c" "books.c" "reading_context.c" "book_decoder.c" "capture_routing.c" "nearby.c" "nearby_protocol.c" "nearby_media.c" "nearby_radio.c" "shared_spi.c" "media.c" "card_audio.c" "imu.c" "navigation.c" "item_menu.c" "policy.c" "protocol.c" "board.c" "power_control.c" "power_idle.c" "audio.c" "recorder.c" "indicator.c" "storage.c" "display.c" "record_ui.c" "status_bar.c" "network.c" "network_config.c" "receiver_handover.c" "network_status.c" "wifi_diagnostics.c" "wifi_scan.c" "connection_feedback.c" "delivery_policy.c"
    "cloud_events.c" "cloud_config.c" "cloud_transport.c" "tls_session.c" "cloud_dial.c" "tls_upgrade.c" "cloud_ui.c" "live_queue.c" "live_pcm.c" "mindshell_choice.c" "text_card.c" "cache_writer.c" "../../bringup/main/uc8279_driver.c" "../../bringup/main/key_state.c"
    INCLUDE_DIRS "." "../../hardware-test/main" "../../bringup/main"
    REQUIRES qrcodegen protocomm esp_http_server esp_driver_gpio esp_driver_i2c esp_driver_i2s esp_driver_spi esp_driver_usb_serial_jtag
    tcp_transport esp_pm esp_timer esp_system esp_wifi esp_event esp_netif esp_http_client app_update nvs_flash json lwip
    fatfs wear_levelling spi_flash esp_psram mbedtls littlefs sdmmc
    PRIV_REQUIRES ${board_requires})
if(board_v3_non_touch)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE CB_BOARD_V3_NON_TOUCH=1)
    target_sources(${COMPONENT_LIB} PRIVATE hardware_diagnostics.c ambient_led.c local_spark_view.c local_sparks_storage.c usb_tf_books.c ota_trial.c reader_system_font.c reader_system_font_download.c)
    target_compile_options(${COMPONENT_LIB} PRIVATE -Oz)
    idf_build_get_property(build_dir BUILD_DIR)
    configure_file("${CMAKE_CURRENT_LIST_DIR}/../../../web/public/reader-system-28.bin"
                   "${build_dir}/reader-system-28.bin" COPYONLY)
    configure_file("../assets/reader-font-LICENSE.txt" "${build_dir}/reader-system-font-LICENSE.txt" COPYONLY)
else()
    target_sources(${COMPONENT_LIB} PRIVATE hardware_diagnostics.c)
endif()
if(board_v3_sd_nand)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE CB_BOARD_V3_SD_NAND=1)
endif()
# sdkconfig.defaults does not override an existing sdkconfig: fail closed on stale builds.
target_sources(${COMPONENT_LIB} PRIVATE phone_qr.c radio_quiesce.c board_ota.c raw_books.c raw_epub.c)
if(keyboard_writing)
    if(NOT CONFIG_BT_NIMBLE_ROLE_CENTRAL OR NOT CONFIG_BT_NIMBLE_ROLE_OBSERVER OR
       NOT CONFIG_BT_NIMBLE_GATT_CLIENT OR NOT CONFIG_BT_NIMBLE_SECURITY_ENABLE OR NOT CONFIG_BT_NIMBLE_NVS_PERSIST)
        message(FATAL_ERROR "Enable the writing NimBLE central, observer, GATT client and persistent security options")
    endif()
    target_compile_definitions(${COMPONENT_LIB} PRIVATE CB_KEYBOARD_WRITING=1)
    target_sources(${COMPONENT_LIB} PRIVATE device_writing.c keyboard_ble.c writing_edit.c)
    idf_component_get_property(bluetooth_lib bt COMPONENT_LIB)
    target_link_libraries(${COMPONENT_LIB} PRIVATE ${bluetooth_lib})
endif()
target_add_binary_data(${COMPONENT_LIB} ota-public.pem TEXT)
if(CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE)
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-u cb_ota_image_tag")
endif()
target_sources(${COMPONENT_LIB} PRIVATE network_profiles.c wifi_profile_policy.c)
option(CB_LEGACY_PHONE_SOFTAP "Build the legacy Android-only encrypted SoftAP flow" OFF)
if(NOT CONFIG_BT_NIMBLE_ENABLED AND NOT CB_LEGACY_PHONE_SOFTAP)
    message(FATAL_ERROR "PWA phone setup requires CONFIG_BT_ENABLED=y and CONFIG_BT_NIMBLE_ENABLED=y; update sdkconfig or explicitly select CB_LEGACY_PHONE_SOFTAP")
endif()
if(CONFIG_BT_NIMBLE_ENABLED AND NOT CONFIG_COMPILER_OPTIMIZATION_SIZE)
    message(FATAL_ERROR "BLE must fit the existing 2 MiB app partition: set CONFIG_COMPILER_OPTIMIZATION_SIZE=y and run the memory check")
endif()
if(CONFIG_PM_ENABLE AND NOT CONFIG_USJ_NO_AUTO_LS_ON_CONNECTION)
    message(FATAL_ERROR "Continue USB provisioning requires CONFIG_USJ_NO_AUTO_LS_ON_CONNECTION=y; enable it in sdkconfig before building")
endif()

if(NOT CONFIG_GPIO_CTRL_FUNC_IN_IRAM)
    message(FATAL_ERROR "Key wake ISR requires CONFIG_GPIO_CTRL_FUNC_IN_IRAM=y")
endif()

if(CB_LAN_TLS_ORIGIN OR CB_LAN_DIAL_ADDRESS)
    if(NOT CB_LAN_TLS_ORIGIN MATCHES "^https://[A-Za-z0-9.-]+(:[0-9]+)?$" OR
       NOT CB_LAN_DIAL_ADDRESS MATCHES "^[0-9]+[.][0-9]+[.][0-9]+[.][0-9]+$")
        message(FATAL_ERROR "Expected an HTTPS authority and private IPv4 address")
    endif()
    set_property(SOURCE cloud_dial.c APPEND PROPERTY COMPILE_DEFINITIONS
        CB_LAN_TLS_ORIGIN="${CB_LAN_TLS_ORIGIN}" CB_LAN_DIAL_ADDRESS="${CB_LAN_DIAL_ADDRESS}")
endif()

if(CB_STARTUP_TRACE)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE CB_STARTUP_TRACE=1)
endif()

if(CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL LESS 256)
    message(FATAL_ERROR "USB tick-hook PM locks must be internal: set CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=256; application JSON uses explicit PSRAM allocation")
endif()

if(CONFIG_LWIP_DNS_MAX_HOST_IP LESS 2)
    message(FATAL_ERROR "Cloud retries require CONFIG_LWIP_DNS_MAX_HOST_IP >= 2 in sdkconfig")
endif()

if(NOT CONFIG_ESP_TLS_CLIENT_SESSION_TICKETS OR NOT CONFIG_ESP_HTTP_CLIENT_ENABLE_CUSTOM_TRANSPORT OR CONFIG_LWIP_TCP_SND_BUF_DEFAULT LESS 16384 OR CONFIG_WS_BUFFER_SIZE LESS 4096)
    message(FATAL_ERROR "Cloud realtime requires session tickets, custom transport, 16 KiB TCP send buffer and 4 KiB Upgrade headers; update sdkconfig")
endif()

if(NOT CONFIG_SPI_FLASH_BYPASS_BLOCK_ERASE OR NOT CONFIG_I2S_ISR_IRAM_SAFE)
    message(FATAL_ERROR "Recording requires 4KiB flash erase and cache-safe I2S ISR; update sdkconfig")
endif()

# Flash cache-off suspends both cores regardless of the recorder priority.
if(NOT CONFIG_SPIRAM_FETCH_INSTRUCTIONS OR NOT CONFIG_SPIRAM_RODATA)
    message(FATAL_ERROR "Realtime recording and bounded haptics require PSRAM XiP for code AND rodata; update sdkconfig")
endif()

# One layout generator, one locale per firmware. Do not include both bitmap sets.
set(CB_UI_LOCALE "zh-CN" CACHE STRING "Device interface language: zh-CN or en")
if(NOT CB_UI_LOCALE STREQUAL "zh-CN" AND NOT CB_UI_LOCALE STREQUAL "en")
    message(FATAL_ERROR "CB_UI_LOCALE must be zh-CN or en")
endif()
if(CB_UI_LOCALE STREQUAL "en")
    set(CB_UI_ASSETS "${CMAKE_CURRENT_LIST_DIR}/../build/ui/en")
    if(NOT EXISTS "${CB_UI_ASSETS}/home.generated.h")
        message(FATAL_ERROR "Generate English UI assets before building; use build-local.ps1 -UiLocale en")
    endif()
    target_include_directories(${COMPONENT_LIB} BEFORE PRIVATE "${CB_UI_ASSETS}")
    target_compile_definitions(${COMPONENT_LIB} PRIVATE CB_UI_LOCALE_EN=1)
endif()
