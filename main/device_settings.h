#pragma once

#include <stddef.h>

#include "esp_err.h"

struct DeviceSettings {
  char wifi_ssid[33];
  char wifi_password[65];
  char home_assistant_url[129];
  char home_assistant_token[513];
  char ha_power_entity[96];
  char ha_coffee_target_entity[96];
  char ha_steam_boiler_entity[96];
  char ha_steam_level_entity[96];
  char ha_brewing_entity[96];
  char ha_brew_start_entity[96];
  char ha_ready_time_entity[96];
  char ha_tank_entity[96];
  char ha_backflush_entity[96];
  char ha_backflush_button_entity[96];
};

esp_err_t device_settings_init();
esp_err_t device_settings_load(DeviceSettings *settings);
esp_err_t device_settings_save(const DeviceSettings *settings);
esp_err_t device_settings_validate(const DeviceSettings *settings);
bool device_settings_entities_configured(const DeviceSettings *settings);
