#include "device_settings_validation.h"

#include <cstring>

namespace {

bool valid_string(const char *value, size_t capacity) {
  return value != nullptr && std::memchr(value, '\0', capacity) != nullptr;
}

bool valid_entity_id(const char *value, size_t capacity) {
  if (!valid_string(value, capacity)) return false;
  if (value[0] == '\0') return true;

  bool found_domain_separator = false;
  for (const char *character = value; *character != '\0'; ++character) {
    if (*character == '.') {
      if (found_domain_separator || character == value || character[1] == '\0') {
        return false;
      }
      found_domain_separator = true;
    } else if (!((*character >= 'a' && *character <= 'z') ||
                 (*character >= '0' && *character <= '9') ||
                 *character == '_')) {
      return false;
    }
  }
  return found_domain_separator;
}

bool valid_url(const char *url) {
  if (url[0] == '\0') {
    return true;
  }
  if (std::strncmp(url, "http://", 7) != 0 || url[7] == '\0' || url[7] == '/') {
    return false;
  }
  for (const char *character = url; *character != '\0'; ++character) {
    if (*character <= 0x20 || *character == '<' || *character == '>') {
      return false;
    }
  }
  return true;
}

}  // namespace

bool device_settings_values_valid(const DeviceSettings *settings) {
  if (settings == nullptr ||
      !valid_string(settings->wifi_ssid, sizeof(settings->wifi_ssid)) ||
      !valid_string(settings->wifi_password, sizeof(settings->wifi_password)) ||
      !valid_string(settings->home_assistant_url,
                    sizeof(settings->home_assistant_url)) ||
      !valid_string(settings->home_assistant_token,
                    sizeof(settings->home_assistant_token)) ||
      !valid_entity_id(settings->ha_power_entity,
                       sizeof(settings->ha_power_entity)) ||
      !valid_entity_id(settings->ha_coffee_target_entity,
                       sizeof(settings->ha_coffee_target_entity)) ||
      !valid_entity_id(settings->ha_steam_boiler_entity,
                       sizeof(settings->ha_steam_boiler_entity)) ||
      !valid_entity_id(settings->ha_steam_level_entity,
                       sizeof(settings->ha_steam_level_entity)) ||
      !valid_entity_id(settings->ha_brewing_entity,
                       sizeof(settings->ha_brewing_entity)) ||
      !valid_entity_id(settings->ha_brew_start_entity,
                       sizeof(settings->ha_brew_start_entity)) ||
      !valid_entity_id(settings->ha_ready_time_entity,
                       sizeof(settings->ha_ready_time_entity)) ||
      !valid_entity_id(settings->ha_tank_entity,
                       sizeof(settings->ha_tank_entity)) ||
      !valid_entity_id(settings->ha_backflush_entity,
                       sizeof(settings->ha_backflush_entity)) ||
      !valid_entity_id(settings->ha_backflush_button_entity,
                       sizeof(settings->ha_backflush_button_entity))) {
    return false;
  }

  if (settings->wifi_ssid[0] == '\0' ||
      std::strlen(settings->wifi_ssid) > 32 ||
      std::strlen(settings->wifi_password) > 64 ||
      std::strlen(settings->home_assistant_url) > 128 ||
      std::strlen(settings->home_assistant_token) > 512 ||
      !valid_url(settings->home_assistant_url)) {
    return false;
  }
  return (settings->home_assistant_url[0] == '\0') ==
         (settings->home_assistant_token[0] == '\0');
}

bool device_settings_values_have_entities(const DeviceSettings *settings) {
  if (settings == nullptr) return false;
  const char *entities[] = {
      settings->ha_power_entity,
      settings->ha_coffee_target_entity,
      settings->ha_steam_boiler_entity,
      settings->ha_steam_level_entity,
      settings->ha_brewing_entity,
      settings->ha_brew_start_entity,
      settings->ha_ready_time_entity,
      settings->ha_tank_entity,
      settings->ha_backflush_entity,
      settings->ha_backflush_button_entity,
  };
  const size_t capacities[] = {
      sizeof(settings->ha_power_entity),
      sizeof(settings->ha_coffee_target_entity),
      sizeof(settings->ha_steam_boiler_entity),
      sizeof(settings->ha_steam_level_entity),
      sizeof(settings->ha_brewing_entity),
      sizeof(settings->ha_brew_start_entity),
      sizeof(settings->ha_ready_time_entity),
      sizeof(settings->ha_tank_entity),
      sizeof(settings->ha_backflush_entity),
      sizeof(settings->ha_backflush_button_entity),
  };
  for (size_t i = 0; i < sizeof(entities) / sizeof(entities[0]); ++i) {
    if (!valid_entity_id(entities[i], capacities[i]) || entities[i][0] == '\0') {
      return false;
    }
  }
  return true;
}
