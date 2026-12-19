#pragma once

#include <stddef.h>

#include "device_settings.h"
#include "esp_err.h"

esp_err_t setup_portal_start(const DeviceSettings *settings,
                             char *ssid, size_t ssid_capacity,
                             char *password, size_t password_capacity);
