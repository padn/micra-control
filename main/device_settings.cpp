#include "device_settings.h"

#include <cstring>

#include "device_settings_validation.h"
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

}  // namespace

esp_err_t device_settings_init() {
  esp_err_t error = nvs_flash_init();
  if (error == ESP_ERR_NVS_NO_FREE_PAGES ||
      error == ESP_ERR_NVS_NEW_VERSION_FOUND) {
    error = nvs_flash_erase();
    if (error == ESP_OK) error = nvs_flash_init();
  }
  return error;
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
  return device_settings_values_valid(settings) ? ESP_OK : ESP_ERR_INVALID_ARG;
}

bool device_settings_entities_configured(const DeviceSettings *settings) {
  return device_settings_values_have_entities(settings);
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
