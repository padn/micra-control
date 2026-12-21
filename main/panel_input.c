#include "panel_input.h"

#include <stdbool.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/pulse_cnt.h"
#include "esp_check.h"
#include "esp_timer.h"

static const char *TAG = "panel_input";

enum {
  ENCODER_A_GPIO = 42,
  ENCODER_B_GPIO = 45,
  BUTTON_GPIO = 41,
  ENCODER_COUNT_LIMIT = 1000,
};

static pcnt_unit_handle_t s_encoder_unit;
static int32_t s_encoder_remainder;
static int s_encoder_last_count;
static bool s_button_candidate_down;
static bool s_button_stable_down;
static bool s_long_press_reported;
static int64_t s_button_candidate_since_us;
static int64_t s_button_pressed_since_us;

esp_err_t panel_input_init(void) {
  const gpio_config_t encoder_gpio_config = {
    .pin_bit_mask = (1ULL << ENCODER_A_GPIO) | (1ULL << ENCODER_B_GPIO),
    .mode = GPIO_MODE_INPUT,
    .pull_up_en = GPIO_PULLUP_ENABLE,
    .pull_down_en = GPIO_PULLDOWN_DISABLE,
    .intr_type = GPIO_INTR_DISABLE,
  };
  ESP_RETURN_ON_ERROR(gpio_config(&encoder_gpio_config), TAG, "configure encoder GPIOs");

  const gpio_config_t button_gpio_config = {
    .pin_bit_mask = 1ULL << BUTTON_GPIO,
    .mode = GPIO_MODE_INPUT,
    .pull_up_en = GPIO_PULLUP_ENABLE,
    .pull_down_en = GPIO_PULLDOWN_DISABLE,
    .intr_type = GPIO_INTR_DISABLE,
  };
  ESP_RETURN_ON_ERROR(gpio_config(&button_gpio_config), TAG, "configure button GPIO");

  const pcnt_unit_config_t unit_config = {
    .high_limit = ENCODER_COUNT_LIMIT,
    .low_limit = -ENCODER_COUNT_LIMIT,
    .flags = {
      .accum_count = 1,
    },
  };
  ESP_RETURN_ON_ERROR(pcnt_new_unit(&unit_config, &s_encoder_unit), TAG, "create encoder counter");
  ESP_RETURN_ON_ERROR(pcnt_unit_add_watch_point(s_encoder_unit, ENCODER_COUNT_LIMIT), TAG, "add encoder high watch point");
  ESP_RETURN_ON_ERROR(pcnt_unit_add_watch_point(s_encoder_unit, -ENCODER_COUNT_LIMIT), TAG, "add encoder low watch point");

  const pcnt_glitch_filter_config_t filter_config = {
    .max_glitch_ns = 1000,
  };
  ESP_RETURN_ON_ERROR(pcnt_unit_set_glitch_filter(s_encoder_unit, &filter_config), TAG, "set encoder filter");

  const pcnt_chan_config_t channel_config = {
    .edge_gpio_num = ENCODER_A_GPIO,
    .level_gpio_num = ENCODER_B_GPIO,
  };
  pcnt_channel_handle_t channel = NULL;
  ESP_RETURN_ON_ERROR(pcnt_new_channel(s_encoder_unit, &channel_config, &channel), TAG, "create encoder channel");
  ESP_RETURN_ON_ERROR(
    pcnt_channel_set_edge_action(channel, PCNT_CHANNEL_EDGE_ACTION_INCREASE, PCNT_CHANNEL_EDGE_ACTION_DECREASE),
    TAG,
    "configure encoder edge actions"
  );
  ESP_RETURN_ON_ERROR(
    pcnt_channel_set_level_action(channel, PCNT_CHANNEL_LEVEL_ACTION_KEEP, PCNT_CHANNEL_LEVEL_ACTION_INVERSE),
    TAG,
    "configure encoder level actions"
  );

  ESP_RETURN_ON_ERROR(pcnt_unit_enable(s_encoder_unit), TAG, "enable encoder counter");
  ESP_RETURN_ON_ERROR(pcnt_unit_clear_count(s_encoder_unit), TAG, "clear encoder counter");
  ESP_RETURN_ON_ERROR(pcnt_unit_start(s_encoder_unit), TAG, "start encoder counter");

  s_button_candidate_since_us = esp_timer_get_time();
  return ESP_OK;
}

esp_err_t panel_input_read(panel_input_sample_t *sample) {
  if (sample == NULL) {
    return ESP_ERR_INVALID_ARG;
  }
  memset(sample, 0, sizeof(*sample));

  int count = 0;
  ESP_RETURN_ON_ERROR(pcnt_unit_get_count(s_encoder_unit, &count), TAG, "read encoder counter");

  const int delta = count - s_encoder_last_count;
  s_encoder_last_count = count;
  const int32_t accumulated = s_encoder_remainder + delta;
  sample->encoder_steps = accumulated / 2;
  s_encoder_remainder = accumulated % 2;

  const int64_t now_us = esp_timer_get_time();
  const bool raw_button_down = gpio_get_level(BUTTON_GPIO) == 0;
  if (raw_button_down != s_button_candidate_down) {
    s_button_candidate_down = raw_button_down;
    s_button_candidate_since_us = now_us;
  }

  if (s_button_candidate_down != s_button_stable_down &&
      now_us - s_button_candidate_since_us >= 30000) {
    s_button_stable_down = s_button_candidate_down;
    if (s_button_stable_down) {
      s_button_pressed_since_us = now_us;
      s_long_press_reported = false;
    } else if (!s_long_press_reported) {
      sample->button_event = PANEL_BUTTON_CLICK;
    }
  }

  if (s_button_stable_down && !s_long_press_reported &&
      now_us - s_button_pressed_since_us >= 700000) {
    s_long_press_reported = true;
    sample->button_event = PANEL_BUTTON_LONG_PRESS;
  }

  return ESP_OK;
}

bool panel_input_button_is_pressed(void) {
  return gpio_get_level(BUTTON_GPIO) == 0;
}
