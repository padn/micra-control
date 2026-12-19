#pragma once

#include "controller_state.h"
#include "device_settings.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

enum class HaCommandType {
  Power,
  SteamBoiler,
  CoffeeTarget,
  SteamLevel,
  StartBackflush,
};

struct HaMachineSnapshot {
  bool wifi_connected;
  bool connected;
  bool power_on;
  bool steam_on;
  bool water_tank_empty;
  bool backflush_active;
  float coffee_target_c;
  float brew_seconds;
  int steam_level;
  ControllerStatus status;
  int64_t ready_at_ms;
  char error[48];
  uint32_t command_error_sequence;
  uint32_t command_error_tokens[16];
  uint32_t command_success_sequence;
  uint32_t command_success_tokens[16];
};

esp_err_t ha_client_start(const DeviceSettings *settings,
                          QueueHandle_t snapshot_queue);
void ha_client_set_wifi_connected(bool connected);
bool ha_client_is_connected();
esp_err_t ha_client_send_command(HaCommandType command, float value,
                                 uint32_t command_token);
