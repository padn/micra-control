#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
  PANEL_BUTTON_NONE,
  PANEL_BUTTON_CLICK,
  PANEL_BUTTON_LONG_PRESS,
} panel_button_event_t;

typedef struct {
  int32_t encoder_steps;
  panel_button_event_t button_event;
} panel_input_sample_t;

esp_err_t panel_input_init(void);
esp_err_t panel_input_read(panel_input_sample_t *sample);
bool panel_input_button_is_pressed(void);

#ifdef __cplusplus
}
#endif
