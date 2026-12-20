include("${CMAKE_CURRENT_LIST_DIR}/audio.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/media.cmake")
idf_component_register(
    SRCS "main.c" "qg_native.c" "qg_services.c" "qg_deploy.c" "qg_transfer.c" "qg_wireless.c" "qg_ble.c" "qg_net.c" ${QG_AUDIO_SRCS} ${QG_MEDIA_SRCS} "board.c" "qg_packages.c" "shell_model.c" "shell_ui.c"
         "assets/qg_90.c" "assets/qg_124.c" "assets/qg_14.c" "assets/qg_18.c" "assets/qg_24.c" "assets/qg_han.c"
    INCLUDE_DIRS "." "../sdk"
    EMBED_FILES "../web/manager.html" "../sdk/qg_dev_pub.der" "assets/lake_land.bin" "assets/lake_port.bin" "assets/icons.bin" "assets/scenes.bin" "assets/voice_orb.bin" "assets/weather.bin" "assets/sundial.bin"
    PRIV_REQUIRES elf_loader lvgl log esp_timer esp_driver_gpio esp_driver_spi esp_driver_i2c
                  esp_driver_sdspi esp_lcd fatfs sdmmc nvs_flash esp_psram spi_flash
                  esp_wifi esp_netif esp_event esp_http_client esp_http_server esp-tls mbedtls json lwip
                  bt esp_driver_usb_serial_jtag ${QG_AUDIO_REQUIRES} ${QG_MEDIA_REQUIRES}
)
if(QG_ACCEPTANCE)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE QG_ACCEPTANCE=1)
endif()

if(QG_DIAGNOSTICS)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE QG_DIAGNOSTICS=1)
endif()

if(QG_PORTAL_TEST)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE QG_PORTAL_TEST=1)
endif()

if(QG_LIBRARY_TEST)
    set_source_files_properties(main.c PROPERTIES COMPILE_DEFINITIONS QG_LIBRARY_TEST=1)
endif()

if(QG_NATIVE_TEST)
    target_sources(${COMPONENT_LIB} PRIVATE "../apps/calculator/calculator.c")
    target_add_binary_data(${COMPONENT_LIB} "${CMAKE_CURRENT_LIST_DIR}/../apps/calculator/11.qapp" BINARY)
    set_source_files_properties(main.c shell_ui.c PROPERTIES COMPILE_DEFINITIONS QG_NATIVE_TEST=1)
endif()

if(QG_RENDER_TEST)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE QG_RENDER_TEST=1)
endif()

target_compile_definitions(${COMPONENT_LIB} PRIVATE QG_HOST_SERVICES=1)
target_compile_definitions(${COMPONENT_LIB} PRIVATE QG_HOST_PULSE=1)
target_sources(${COMPONENT_LIB} PRIVATE "qg_link.c")
if(QG_PULSE_TEST)
    if(NOT QG_RENDER_TEST)
        message(FATAL_ERROR "Pulse bench requires render timing")
    endif()
    target_compile_definitions(${COMPONENT_LIB} PRIVATE QG_PULSE_TEST=1)
    target_add_binary_data(${COMPONENT_LIB} "${CMAKE_CURRENT_LIST_DIR}/../apps/mac_control/15.qapp" BINARY)
    foreach(id IN ITEMS 13 14)
        target_add_binary_data(${COMPONENT_LIB} "${CMAKE_CURRENT_LIST_DIR}/../apps/dashboards/${id}.qapp" BINARY)
    endforeach()
endif()
if(QG_SERVICE_TEST)
    if(NOT QG_RENDER_TEST)
        message(FATAL_ERROR "Service tests require the render test harness")
    endif()
    target_compile_definitions(${COMPONENT_LIB} PRIVATE QG_SERVICE_TEST=1)
    target_add_binary_data(${COMPONENT_LIB} "${CMAKE_CURRENT_LIST_DIR}/../apps/service_demo/12.qapp" BINARY)
endif()

if(QG_WIRE_TEST)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE QG_WIRE_TEST=1)
    configure_file("../apps/service_demo/12.qapp" "${CMAKE_CURRENT_BINARY_DIR}/demo_v1.qapp" COPYONLY)
    configure_file("../apps/service_demo/v2/12.qapp" "${CMAKE_CURRENT_BINARY_DIR}/demo_v2.qapp" COPYONLY)
    target_add_binary_data(${COMPONENT_LIB} "${CMAKE_CURRENT_BINARY_DIR}/demo_v1.qapp" BINARY)
    target_add_binary_data(${COMPONENT_LIB} "${CMAKE_CURRENT_BINARY_DIR}/demo_v2.qapp" BINARY)
endif()
