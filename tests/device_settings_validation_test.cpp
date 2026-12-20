#include "device_settings_validation.h"

#include <cstring>

#include <gtest/gtest.h>

namespace {

DeviceSettings valid_wifi_settings() {
  DeviceSettings settings{};
  std::strcpy(settings.wifi_ssid, "Coffee network");
  return settings;
}

void configure_entities(DeviceSettings *settings) {
  std::strcpy(settings->ha_power_entity, "switch.machine");
  std::strcpy(settings->ha_coffee_target_entity, "number.coffee_target");
  std::strcpy(settings->ha_steam_boiler_entity, "switch.steam_boiler");
  std::strcpy(settings->ha_steam_level_entity, "select.steam_level");
  std::strcpy(settings->ha_brewing_entity, "binary_sensor.brewing");
  std::strcpy(settings->ha_brew_start_entity, "sensor.brew_start");
  std::strcpy(settings->ha_ready_time_entity, "sensor.ready_time");
  std::strcpy(settings->ha_tank_entity, "binary_sensor.tank_empty");
  std::strcpy(settings->ha_backflush_entity, "binary_sensor.backflush");
  std::strcpy(settings->ha_backflush_button_entity, "button.backflush");
}

}  // namespace

TEST(DeviceSettingsValidation, AcceptsWifiOnlyAndCompleteHomeAssistantSettings) {
  DeviceSettings settings = valid_wifi_settings();
  EXPECT_TRUE(device_settings_values_valid(&settings));
  EXPECT_FALSE(device_settings_values_have_entities(&settings));

  std::strcpy(settings.home_assistant_url, "http://homeassistant.local:8123");
  std::strcpy(settings.home_assistant_token, "token");
  configure_entities(&settings);
  EXPECT_TRUE(device_settings_values_valid(&settings));
  EXPECT_TRUE(device_settings_values_have_entities(&settings));
}

TEST(DeviceSettingsValidation, RejectsInvalidCredentialsUrlsAndEntityIds) {
  DeviceSettings settings = valid_wifi_settings();
  EXPECT_FALSE(device_settings_values_valid(nullptr));

  settings.wifi_ssid[0] = '\0';
  EXPECT_FALSE(device_settings_values_valid(&settings));

  settings = valid_wifi_settings();
  std::strcpy(settings.home_assistant_url, "http://homeassistant.local");
  EXPECT_FALSE(device_settings_values_valid(&settings));

  settings = valid_wifi_settings();
  std::strcpy(settings.home_assistant_url, "https://homeassistant.local");
  std::strcpy(settings.home_assistant_token, "token");
  EXPECT_FALSE(device_settings_values_valid(&settings));

  settings = valid_wifi_settings();
  std::strcpy(settings.ha_power_entity, "Switch.machine");
  EXPECT_FALSE(device_settings_values_valid(&settings));
  EXPECT_FALSE(device_settings_values_have_entities(&settings));
}

TEST(DeviceSettingsValidation, RequiresEveryEntityForConfiguredHomeAssistant) {
  DeviceSettings settings = valid_wifi_settings();
  std::strcpy(settings.home_assistant_url, "http://homeassistant.local");
  std::strcpy(settings.home_assistant_token, "token");
  configure_entities(&settings);
  settings.ha_backflush_button_entity[0] = '\0';

  EXPECT_TRUE(device_settings_values_valid(&settings));
  EXPECT_FALSE(device_settings_values_have_entities(&settings));
}
