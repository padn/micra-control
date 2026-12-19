#pragma once

#include "controller_state.h"
#include "esp_err.h"

enum class ControllerUiAction {
  NextPage,
  PreviousPage,
  TogglePower,
  ToggleSteam,
  StartBackflush,
};

using ControllerUiActionHandler = void (*)(ControllerUiAction action, void *context);

esp_err_t controller_ui_init(ControllerUiActionHandler action_handler, void *context);
void controller_ui_render(const ControllerState &state, int64_t now_ms);
