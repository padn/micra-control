#include "controller_state.h"

void controller_state_init(ControllerState &state) {
  state.page = ControllerPage::Home;
  state.status = ControllerStatus::Ready;
  state.coffee_target_c = 93.0f;
  state.coffee_min_c = 85.0f;
  state.coffee_max_c = 100.0f;
  state.brew_seconds = 0.0f;
  state.steam_level = 2;
  state.power_on = true;
  state.steam_on = false;
  state.demo_mode = true;
  state.ready_at_ms = 0;
  state.brew_updated_at_ms = 0;
  state.wifi_connected = false;
  state.ha_connected = false;
  state.water_tank_empty = false;
  state.backflush_active = false;
  state.backflush_pending = false;
  state.backflush_command_accepted = false;
  state.backflush_command_failed = false;
  state.power_pending = false;
  state.steam_pending = false;
  state.coffee_target_pending = false;
  state.steam_level_pending = false;
  state.shot_timer_hold = false;
  state.shot_timer_hold_until_ms = 0;
  state.error[0] = '\0';
  state.setup_mode = false;
  state.setup_ssid[0] = '\0';
  state.setup_password[0] = '\0';
}

void controller_state_rotate(ControllerState &state, int32_t steps) {
  switch (state.page) {
    case ControllerPage::Home: {
      const float target = state.coffee_target_c + static_cast<float>(steps) * 0.5f;
      if (target < state.coffee_min_c) {
        state.coffee_target_c = state.coffee_min_c;
      } else if (target > state.coffee_max_c) {
        state.coffee_target_c = state.coffee_max_c;
      } else {
        state.coffee_target_c = target;
      }
      break;
    }
    case ControllerPage::Steam: {
      const int level = state.steam_level + steps;
      if (level < 1) {
        state.steam_level = 1;
      } else if (level > 3) {
        state.steam_level = 3;
      } else {
        state.steam_level = level;
      }
      break;
    }
    case ControllerPage::Info:
    case ControllerPage::Backflush:
    case ControllerPage::Count:
      break;
  }
}

void controller_state_next_page(ControllerState &state) {
  const auto page = static_cast<uint8_t>(state.page);
  const auto count = static_cast<uint8_t>(ControllerPage::Count);
  state.page = static_cast<ControllerPage>((page + 1U) % count);
}

void controller_state_previous_page(ControllerState &state) {
  const auto page = static_cast<uint8_t>(state.page);
  const auto count = static_cast<uint8_t>(ControllerPage::Count);
  state.page = static_cast<ControllerPage>((page + count - 1U) % count);
}

void controller_state_toggle_power(ControllerState &state, int64_t now_ms) {
  state.power_on = !state.power_on;
  if (state.power_on) {
    state.status = ControllerStatus::Heating;
    state.ready_at_ms = now_ms + 45000;
  } else {
    state.status = ControllerStatus::Standby;
    state.ready_at_ms = 0;
  }
}

void controller_state_toggle_steam(ControllerState &state) {
  state.steam_on = !state.steam_on;
}

void controller_state_update(ControllerState &state, int64_t now_ms) {
  if (state.shot_timer_hold && now_ms >= state.shot_timer_hold_until_ms) {
    state.shot_timer_hold = false;
  }
  if (!state.demo_mode && state.ha_connected &&
      state.status == ControllerStatus::Brewing &&
      state.brew_updated_at_ms > 0 && now_ms > state.brew_updated_at_ms) {
    state.brew_seconds +=
        static_cast<float>(now_ms - state.brew_updated_at_ms) / 1000.0f;
  }
  state.brew_updated_at_ms = now_ms;

  if (state.status == ControllerStatus::Heating && state.ready_at_ms > 0 &&
      now_ms >= state.ready_at_ms) {
    state.status = ControllerStatus::Ready;
    state.ready_at_ms = 0;
  }
}

bool controller_state_can_start_backflush(const ControllerState &state) {
  return !state.demo_mode && state.ha_connected && !state.backflush_active &&
         !state.backflush_pending;
}

void controller_state_apply_backflush_event(
    ControllerState &state, ControllerBackflushEvent event) {
  switch (event) {
    case ControllerBackflushEvent::CommandQueued:
      if (controller_state_can_start_backflush(state)) {
        state.backflush_pending = true;
        state.backflush_command_accepted = false;
        state.backflush_command_failed = false;
      }
      break;
    case ControllerBackflushEvent::CommandAccepted:
      if (state.backflush_pending) {
        state.backflush_command_accepted = true;
      }
      break;
    case ControllerBackflushEvent::CommandFailed:
      state.backflush_pending = false;
      state.backflush_command_accepted = false;
      state.backflush_command_failed = true;
      break;
    case ControllerBackflushEvent::CommandCancelled:
      state.backflush_pending = false;
      state.backflush_command_accepted = false;
      break;
    case ControllerBackflushEvent::CycleActive:
      state.backflush_active = true;
      state.backflush_pending = false;
      state.backflush_command_accepted = false;
      state.backflush_command_failed = false;
      break;
    case ControllerBackflushEvent::CycleInactive:
      state.backflush_active = false;
      break;
  }
}

bool controller_state_backflush_timed_out(ControllerState &state,
                                          int64_t now_ms,
                                          int64_t pending_until_ms) {
  if (!state.backflush_pending || now_ms < pending_until_ms) return false;
  controller_state_apply_backflush_event(
      state, ControllerBackflushEvent::CommandFailed);
  return true;
}

const char *controller_status_text(ControllerStatus status) {
  switch (status) {
    case ControllerStatus::Ready:
      return "READY";
    case ControllerStatus::Heating:
      return "HEATING";
    case ControllerStatus::Brewing:
      return "BREWING";
    case ControllerStatus::Standby:
      return "STANDBY";
    case ControllerStatus::Offline:
    case ControllerStatus::Count:
      return "OFFLINE";
  }
  return "OFFLINE";
}
