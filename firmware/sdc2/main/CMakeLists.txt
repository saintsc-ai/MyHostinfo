idf_component_register(
    SRCS "main.c" "safety_core.c" "app.cpp" "web.cpp" "tft.cpp" "gfx/Adafruit_GFX.cpp"
    INCLUDE_DIRS "." "compat" "gfx"
    PRIV_REQUIRES esp_lcd esp_driver_spi esp_driver_gpio esp_wifi esp_netif esp_event esp_http_server esp_timer
                  app_update esp_partition esp_system nvs_flash lwip esp_app_format esp_hw_support heap)
# Adafruit_GFX 는 고치지 않고 그대로 컴파일(경고는 그쪽 일)
set_source_files_properties(gfx/Adafruit_GFX.cpp PROPERTIES COMPILE_OPTIONS "-w")
target_compile_definitions(${COMPONENT_LIB} PRIVATE ARDUINO=10607)
target_compile_options(${COMPONENT_LIB} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-std=gnu++17>)
# 알림 보낼 서버 기본 목록: idf.py -DHOSTINFO_SERVERS="192.168.0.10,..." (비움 = 브로드캐스트·배운 주소만)
if(DEFINED HOSTINFO_SERVERS)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE "HOSTINFO_SERVERS=\"${HOSTINFO_SERVERS}\"")
endif()
