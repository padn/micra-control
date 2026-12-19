#pragma once

#include <stddef.h>

#include "esp_err.h"
#include "device_settings_data.h"

esp_err_t device_settings_init();
esp_err_t device_settings_load(DeviceSettings *settings);
esp_err_t device_settings_save(const DeviceSettings *settings);
esp_err_t device_settings_validate(const DeviceSettings *settings);
bool device_settings_entities_configured(const DeviceSettings *settings);
