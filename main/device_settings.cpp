#include "device_settings.h"

#include <cstring>

#include "nvs.h"
#include "nvs_flash.h"

namespace {

constexpr char kNamespace[] = "pacamara";
constexpr char kSettingsKey[] = "settings";
constexpr uint32_t kSettingsVersion = 2;

struct PersistedSettings {
  uint32_t version;
  DeviceSettings values;
};

struct LegacyDeviceSettings {
  char wifi_ssid[33];
  char wifi_password[65];
  char home_assistant_url[129];
  char home_assistant_token[513];
};

struct PersistedSettingsV1 {
  uint32_t version;
  LegacyDeviceSettings values;
};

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

esp_err_t device_settings_init() {
  return nvs_flash_init();
}

esp_err_t device_settings_load(DeviceSettings *settings) {
  if (settings == nullptr) {
    return ESP_ERR_INVALID_ARG;
  }
  std::memset(settings, 0, sizeof(*settings));

  nvs_handle_t handle;
  esp_err_t error = nvs_open(kNamespace, NVS_READONLY, &handle);
  if (error == ESP_ERR_NVS_NOT_FOUND) {
    return ESP_OK;
  }
  if (error != ESP_OK) {
    return error;
  }

  size_t size = 0;
  error = nvs_get_blob(handle, kSettingsKey, nullptr, &size);
  nvs_close(handle);
  if (error == ESP_ERR_NVS_NOT_FOUND) {
    return ESP_OK;
  }
  if (error != ESP_OK) {
    return error;
  }

  if (size == sizeof(PersistedSettings)) {
    PersistedSettings persisted{};
    size = sizeof(persisted);
    error = nvs_open(kNamespace, NVS_READONLY, &handle);
    if (error != ESP_OK) return error;
    error = nvs_get_blob(handle, kSettingsKey, &persisted, &size);
    nvs_close(handle);
    if (error != ESP_OK) return error;
    if (persisted.version != kSettingsVersion) return ESP_ERR_INVALID_VERSION;
    *settings = persisted.values;
  } else if (size == sizeof(PersistedSettingsV1)) {
    PersistedSettingsV1 persisted{};
    size = sizeof(persisted);
    error = nvs_open(kNamespace, NVS_READONLY, &handle);
    if (error != ESP_OK) return error;
    error = nvs_get_blob(handle, kSettingsKey, &persisted, &size);
    nvs_close(handle);
    if (error != ESP_OK) return error;
    if (persisted.version != 1) return ESP_ERR_INVALID_VERSION;
    std::memcpy(settings->wifi_ssid, persisted.values.wifi_ssid,
                sizeof(settings->wifi_ssid));
    std::memcpy(settings->wifi_password, persisted.values.wifi_password,
                sizeof(settings->wifi_password));
    std::memcpy(settings->home_assistant_url,
                persisted.values.home_assistant_url,
                sizeof(settings->home_assistant_url));
    std::memcpy(settings->home_assistant_token,
                persisted.values.home_assistant_token,
                sizeof(settings->home_assistant_token));
  } else {
    return ESP_ERR_INVALID_VERSION;
  }

  return device_settings_validate(settings);
}

esp_err_t device_settings_validate(const DeviceSettings *settings) {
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
    return ESP_ERR_INVALID_ARG;
  }

  if (settings->wifi_ssid[0] == '\0' ||
      std::strlen(settings->wifi_ssid) > 32 ||
      std::strlen(settings->wifi_password) > 64 ||
      std::strlen(settings->home_assistant_url) > 128 ||
      std::strlen(settings->home_assistant_token) > 512 ||
      !valid_url(settings->home_assistant_url)) {
    return ESP_ERR_INVALID_ARG;
  }
  if ((settings->home_assistant_url[0] == '\0') !=
      (settings->home_assistant_token[0] == '\0')) {
    return ESP_ERR_INVALID_ARG;
  }
  return ESP_OK;
}

bool device_settings_entities_configured(const DeviceSettings *settings) {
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

esp_err_t device_settings_save(const DeviceSettings *settings) {
  esp_err_t error = device_settings_validate(settings);
  if (error != ESP_OK) {
    return error;
  }
  if (settings->home_assistant_url[0] != '\0' &&
      !device_settings_entities_configured(settings)) {
    return ESP_ERR_INVALID_ARG;
  }

  PersistedSettings persisted{};
  persisted.version = kSettingsVersion;
  persisted.values = *settings;

  nvs_handle_t handle;
  error = nvs_open(kNamespace, NVS_READWRITE, &handle);
  if (error != ESP_OK) {
    return error;
  }
  error = nvs_set_blob(handle, kSettingsKey, &persisted, sizeof(persisted));
  if (error == ESP_OK) {
    error = nvs_commit(handle);
  }
  nvs_close(handle);
  return error;
}
