#pragma once

#include "controller_state.h"
#include "device_settings_data.h"

struct HaMachineSnapshot {
  bool wifi_connected;
  bool connected;
  bool power_on;
  bool steam_on;
  bool water_tank_empty;
  bool backflush_active;
  float coffee_target_c;
  float brew_seconds;
  int64_t brew_started_at_ms;
  int steam_level;
  ControllerStatus status;
  int64_t ready_at_ms;
  char error[48];
  uint32_t command_error_sequence;
  uint32_t command_error_tokens[16];
  uint32_t command_success_sequence;
  uint32_t command_success_tokens[16];
};

struct HaEntityTracker {
  bool power_seen;
  bool coffee_target_seen;
  bool steam_boiler_seen;
  bool steam_level_seen;
  bool brewing_seen;
  bool brewing;
  bool brew_start_seen;
  double brew_start_epoch;
  bool ready_time_seen;
  double ready_epoch;
};

bool ha_protocol_parse_timestamp(const char *value, double *epoch);
bool ha_protocol_apply_entity_state(const DeviceSettings &settings,
                                    HaEntityTracker &tracker,
                                    HaMachineSnapshot &snapshot,
                                    const char *entity_id,
                                    const char *state);
