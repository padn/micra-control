#pragma once

#include "device_settings.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "ha_protocol.h"

enum class HaCommandType {
  Power,
  SteamBoiler,
  CoffeeTarget,
  SteamLevel,
  StartBackflush,
};

esp_err_t ha_client_start(const DeviceSettings *settings,
                          QueueHandle_t snapshot_queue);
void ha_client_set_wifi_connected(bool connected);
bool ha_client_is_connected();
esp_err_t ha_client_send_command(HaCommandType command, float value,
                                 uint32_t command_token);
