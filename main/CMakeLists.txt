idf_component_register(
  SRCS "app_main.cpp" "panel_input.c" "controller_state.cpp" "controller_ui.cpp"
       "device_settings.cpp" "device_settings_validation.cpp" "setup_form.cpp"
       "setup_portal.cpp" "ha_client.cpp" "ha_protocol.cpp"
  INCLUDE_DIRS "."
  REQUIRES LovyanGFX lvgl esp_driver_gpio esp_driver_pcnt esp_timer
           esp_event esp_http_server esp_hw_support esp_netif esp_wifi lwip
           nvs_flash esp_websocket_client cjson bootloader_support
)
