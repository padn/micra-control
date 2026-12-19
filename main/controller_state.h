#pragma once

#include <stdint.h>

enum class ControllerPage : uint8_t {
  Home,
  Steam,
  Backflush,
  Info,
  Count,
};

enum class ControllerStatus : uint8_t {
  Offline,
  Standby,
  Heating,
  Ready,
  Brewing,
  Count,
};

enum class ControllerBackflushEvent : uint8_t {
  CommandQueued,
  CommandAccepted,
  CommandFailed,
  CommandCancelled,
  CycleActive,
  CycleInactive,
};

struct ControllerState {
  ControllerPage page;
  ControllerStatus status;
  float coffee_target_c;
  float coffee_min_c;
  float coffee_max_c;
  float brew_seconds;
  int steam_level;
  bool power_on;
  bool steam_on;
  bool demo_mode;
  int64_t ready_at_ms;
  int64_t brew_updated_at_ms;
  bool wifi_connected;
  bool ha_connected;
  bool water_tank_empty;
  bool backflush_active;
  bool backflush_pending;
  bool backflush_command_accepted;
  bool backflush_command_failed;
  bool power_pending;
  bool steam_pending;
  bool coffee_target_pending;
  bool steam_level_pending;
  bool shot_timer_hold;
  int64_t shot_timer_hold_until_ms;
  char error[48];
  bool setup_mode;
  char setup_ssid[24];
  char setup_password[16];
};

void controller_state_init(ControllerState &state);
void controller_state_rotate(ControllerState &state, int32_t steps);
void controller_state_next_page(ControllerState &state);
void controller_state_previous_page(ControllerState &state);
void controller_state_toggle_power(ControllerState &state, int64_t now_ms);
void controller_state_toggle_steam(ControllerState &state);
void controller_state_update(ControllerState &state, int64_t now_ms);
bool controller_state_can_start_backflush(const ControllerState &state);
void controller_state_apply_backflush_event(
    ControllerState &state, ControllerBackflushEvent event);
bool controller_state_backflush_timed_out(ControllerState &state,
                                          int64_t now_ms,
                                          int64_t pending_until_ms);
const char *controller_status_text(ControllerStatus status);
