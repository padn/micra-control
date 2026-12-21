#include <LovyanGFX.hpp>
#include <lvgl.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "driver/gpio.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_sntp.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "controller_state.h"
#include "controller_ui.h"
#include "device_settings.h"
#include "ha_client.h"
#include "panel_input.h"
#include "setup_portal.h"

namespace {

constexpr int kScreenWidth = 240;
constexpr int kScreenHeight = 240;
constexpr int kDrawBufferRows = 24;
constexpr gpio_num_t kPanelPowerPin = GPIO_NUM_1;
constexpr char kTag[] = "pacamara";
constexpr EventBits_t kWifiConnectedBit = BIT0;
constexpr int64_t kControlConfirmationTimeoutMs = 45000;
constexpr int64_t kShotTimerHoldMs = 5000;

struct NetworkCommand {
  HaCommandType type;
  float value;
  uint32_t token;
};

class Panel : public lgfx::LGFX_Device {
 public:
  Panel() {
    auto bus = bus_.config();
    bus.spi_host = SPI2_HOST;
    bus.spi_mode = 0;
    bus.freq_write = 80000000;
    bus.freq_read = 20000000;
    bus.spi_3wire = true;
    bus.use_lock = true;
    bus.dma_channel = SPI_DMA_CH_AUTO;
    bus.pin_sclk = 10;
    bus.pin_mosi = 11;
    bus.pin_miso = -1;
    bus.pin_dc = 3;
    bus_.config(bus);
    panel_.setBus(&bus_);

    auto panel = panel_.config();
    panel.pin_cs = 9;
    panel.pin_rst = 14;
    panel.pin_busy = -1;
    panel.panel_width = kScreenWidth;
    panel.panel_height = kScreenHeight;
    panel.invert = true;
    panel.rgb_order = false;
    panel_.config(panel);

    auto light = light_.config();
    light.pin_bl = 46;
    light.invert = false;
    light.freq = 44100;
    light.pwm_channel = 7;
    light_.config(light);
    panel_.setLight(&light_);

    auto touch = touch_.config();
    touch.x_min = 0;
    touch.x_max = kScreenWidth - 1;
    touch.y_min = 0;
    touch.y_max = kScreenHeight - 1;
    touch.pin_int = 5;
    touch.pin_rst = 13;
    touch.bus_shared = false;
    touch.i2c_port = 1;
    touch.i2c_addr = 0x15;
    touch.pin_sda = 6;
    touch.pin_scl = 7;
    touch.freq = 400000;
    touch_.config(touch);
    panel_.setTouch(&touch_);

    setPanel(&panel_);
  }

 private:
  lgfx::Panel_GC9A01 panel_;
  lgfx::Bus_SPI bus_;
  lgfx::Light_PWM light_;
  lgfx::Touch_CST816S touch_;
};

Panel s_panel;
alignas(4) uint16_t s_draw_buffer[kScreenWidth * kDrawBufferRows];
ControllerState s_controller_state;
DeviceSettings s_device_settings;
QueueHandle_t s_snapshot_queue;
QueueHandle_t s_command_queue;
EventGroupHandle_t s_wifi_event_group;
int64_t s_coffee_commit_at_ms;
int64_t s_steam_commit_at_ms;
int64_t s_coffee_pending_until_ms;
int64_t s_steam_pending_until_ms;
int64_t s_power_pending_until_ms;
int64_t s_steam_toggle_pending_until_ms;
float s_pending_coffee_target_c;
int s_pending_steam_level;
bool s_coffee_command_pending;
bool s_steam_command_pending;
bool s_power_command_pending;
bool s_pending_power_on;
bool s_steam_toggle_command_pending;
bool s_pending_steam_on;
HaMachineSnapshot s_last_confirmed_snapshot;
bool s_has_confirmed_snapshot;
uint32_t s_command_error_sequence;
uint32_t s_next_command_token = 1;
uint32_t s_power_command_token;
uint32_t s_steam_toggle_command_token;
uint32_t s_coffee_command_token;
uint32_t s_steam_command_token;
uint32_t s_backflush_command_token;
int64_t s_backflush_pending_until_ms;
bool s_last_remote_brewing;

uint32_t lv_tick_get() {
  return static_cast<uint32_t>(esp_timer_get_time() / 1000);
}

void display_flush(lv_display_t *display, const lv_area_t *area, uint8_t *pixels) {
  const uint32_t width = static_cast<uint32_t>(lv_area_get_width(area));
  const uint32_t height = static_cast<uint32_t>(lv_area_get_height(area));
  lv_draw_sw_rgb565_swap(pixels, width * height);

  if (s_panel.getStartCount() == 0) {
    s_panel.startWrite();
  }
  s_panel.pushImageDMA(area->x1, area->y1, width, height,
                       reinterpret_cast<uint16_t *>(pixels));
  s_panel.waitDMA();
  lv_display_flush_ready(display);
}

void touch_read(lv_indev_t *, lv_indev_data_t *data) {
  uint16_t x = 0;
  uint16_t y = 0;
  if (s_panel.getTouch(&x, &y)) {
    data->state = LV_INDEV_STATE_PRESSED;
    data->point.x = x;
    data->point.y = y;
  } else {
    data->state = LV_INDEV_STATE_RELEASED;
  }
}

void wifi_event_handler(void *, esp_event_base_t event_base, int32_t event_id,
                        void *) {
  if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
    esp_wifi_connect();
  } else if (event_base == WIFI_EVENT &&
             event_id == WIFI_EVENT_STA_DISCONNECTED) {
    xEventGroupClearBits(s_wifi_event_group, kWifiConnectedBit);
    esp_wifi_connect();
  } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
    xEventGroupSetBits(s_wifi_event_group, kWifiConnectedBit);
  }
}

esp_err_t start_wifi_station() {
  esp_err_t error = esp_netif_init();
  if (error != ESP_OK) return error;
  error = esp_event_loop_create_default();
  if (error != ESP_OK) return error;
  if (esp_netif_create_default_wifi_sta() == nullptr) return ESP_FAIL;

  wifi_init_config_t init_config = WIFI_INIT_CONFIG_DEFAULT();
  error = esp_wifi_init(&init_config);
  if (error != ESP_OK) return error;
  error = esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                     wifi_event_handler, nullptr);
  if (error != ESP_OK) return error;
  error = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                     wifi_event_handler, nullptr);
  if (error != ESP_OK) return error;

  wifi_config_t wifi_config{};
  const size_t ssid_length = std::strlen(s_device_settings.wifi_ssid);
  const size_t password_length =
      std::strlen(s_device_settings.wifi_password);
  std::memcpy(wifi_config.sta.ssid, s_device_settings.wifi_ssid, ssid_length);
  std::memcpy(wifi_config.sta.password, s_device_settings.wifi_password,
              password_length);
  wifi_config.sta.threshold.authmode =
      password_length == 0 ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA2_PSK;

  error = esp_wifi_set_mode(WIFI_MODE_STA);
  if (error != ESP_OK) return error;
  error = esp_wifi_set_config(WIFI_IF_STA, &wifi_config);
  if (error != ESP_OK) return error;
  error = esp_wifi_start();
  if (error != ESP_OK) return error;
  return esp_wifi_set_ps(WIFI_PS_NONE);
}

void publish_network_error(bool wifi_connected, const char *message) {
  HaMachineSnapshot snapshot{};
  snapshot.wifi_connected = wifi_connected;
  snapshot.status = ControllerStatus::Offline;
  std::snprintf(snapshot.error, sizeof(snapshot.error), "%s", message);
  xQueueOverwrite(s_snapshot_queue, &snapshot);
}

void network_task(void *) {
  s_wifi_event_group = xEventGroupCreate();
  if (s_wifi_event_group == nullptr) {
    publish_network_error(false, "Network init failed");
    vTaskDelete(nullptr);
  }

  esp_err_t error = start_wifi_station();
  if (error != ESP_OK) {
    ESP_LOGE(kTag, "Wi-Fi initialization failed: %s", esp_err_to_name(error));
    publish_network_error(false, "Wi-Fi init failed");
    vTaskDelete(nullptr);
  }

  bool sntp_started = false;
  bool previous_wifi_connected = false;
  bool websocket_started = false;
  bool configuration_error_published = false;
  int64_t next_websocket_start_ms = 0;
  while (true) {
    const EventBits_t bits = xEventGroupWaitBits(
        s_wifi_event_group, kWifiConnectedBit, pdFALSE, pdTRUE,
        pdMS_TO_TICKS(100));
    const bool wifi_connected = (bits & kWifiConnectedBit) != 0;
    if (wifi_connected != previous_wifi_connected) {
      ha_client_set_wifi_connected(wifi_connected);
      previous_wifi_connected = wifi_connected;
    }
    if (!wifi_connected) {
      xQueueReset(s_command_queue);
      continue;
    }

    if (s_device_settings.home_assistant_url[0] == '\0' ||
        s_device_settings.home_assistant_token[0] == '\0') {
      if (!configuration_error_published) {
        publish_network_error(true, "HA not configured");
        configuration_error_published = true;
      }
      vTaskDelay(pdMS_TO_TICKS(1000));
      continue;
    }
    if (!device_settings_entities_configured(&s_device_settings)) {
      if (!configuration_error_published) {
        publish_network_error(true, "HA entities not configured");
        configuration_error_published = true;
      }
      vTaskDelay(pdMS_TO_TICKS(1000));
      continue;
    }
    configuration_error_published = false;

    if (!sntp_started) {
      esp_sntp_setoperatingmode(SNTP_OPMODE_POLL);
      esp_sntp_setservername(0, "pool.ntp.org");
      esp_sntp_init();
      sntp_started = true;
    }

    const int64_t now_ms = esp_timer_get_time() / 1000;
    if (!websocket_started && now_ms >= next_websocket_start_ms) {
      error = ha_client_start(&s_device_settings, s_snapshot_queue);
      if (error == ESP_OK) {
        websocket_started = true;
      } else {
        ESP_LOGE(kTag, "Home Assistant WebSocket start failed: %s",
                 esp_err_to_name(error));
        publish_network_error(true, "HA WebSocket init failed");
        next_websocket_start_ms = now_ms + 5000;
      }
    }

    if (ha_client_is_connected()) {
      NetworkCommand command{};
      while (xQueueReceive(s_command_queue, &command, 0) == pdTRUE) {
        error = ha_client_send_command(command.type, command.value,
                                       command.token);
        if (error != ESP_OK) {
          ESP_LOGW(kTag, "Home Assistant command send failed: %s",
                   esp_err_to_name(error));
        }
      }
    } else {
      xQueueReset(s_command_queue);
    }
    vTaskDelay(pdMS_TO_TICKS(50));
  }
}

bool enqueue_command(HaCommandType type, float value, uint32_t *token_out) {
  if (s_command_queue == nullptr) return false;
  uint32_t token = s_next_command_token++;
  if (token == 0) token = s_next_command_token++;
  const NetworkCommand command{type, value, token};
  if (xQueueSend(s_command_queue, &command, 0) != pdTRUE) {
    std::snprintf(s_controller_state.error, sizeof(s_controller_state.error),
                  "Command queue full");
    ESP_LOGW(kTag, "Command queue is full");
    return false;
  }
  if (token_out != nullptr) *token_out = token;
  return true;
}

bool snapshot_has_command_error(const HaMachineSnapshot &snapshot,
                                uint32_t token) {
  if (token == 0) return false;
  for (uint32_t error_token : snapshot.command_error_tokens) {
    if (error_token == token) return true;
  }
  return false;
}

bool snapshot_has_command_success(const HaMachineSnapshot &snapshot,
                                  uint32_t token) {
  if (token == 0) return false;
  for (uint32_t success_token : snapshot.command_success_tokens) {
    if (success_token == token) return true;
  }
  return false;
}

void toggle_power(ControllerState *state, int64_t now_ms) {
  if (state->demo_mode) {
    controller_state_toggle_power(*state, now_ms);
  } else if (state->ha_connected) {
    const bool desired_power = !state->power_on;
    uint32_t token = 0;
    if (enqueue_command(HaCommandType::Power, desired_power ? 1.0f : 0.0f,
                        &token)) {
      s_power_command_pending = true;
      s_pending_power_on = desired_power;
      s_power_command_token = token;
      s_power_pending_until_ms = now_ms + kControlConfirmationTimeoutMs;
      state->power_on = desired_power;
      state->power_pending = true;
      state->status =
          desired_power ? ControllerStatus::Heating : ControllerStatus::Standby;
      state->ready_at_ms = 0;
    }
  }
}

void toggle_steam(ControllerState *state, int64_t now_ms) {
  if (state->demo_mode) {
    controller_state_toggle_steam(*state);
  } else if (state->ha_connected) {
    const bool desired_steam = !state->steam_on;
    uint32_t token = 0;
    if (enqueue_command(HaCommandType::SteamBoiler,
                        desired_steam ? 1.0f : 0.0f, &token)) {
      s_steam_toggle_command_pending = true;
      s_pending_steam_on = desired_steam;
      s_steam_toggle_command_token = token;
      s_steam_toggle_pending_until_ms =
          now_ms + kControlConfirmationTimeoutMs;
      state->steam_on = desired_steam;
      state->steam_pending = true;
    }
  }
}

void start_backflush(ControllerState *state, int64_t now_ms) {
  if (!controller_state_can_start_backflush(*state)) {
    return;
  }
  uint32_t token = 0;
  if (!enqueue_command(HaCommandType::StartBackflush, 0.0f, &token)) {
    controller_state_apply_backflush_event(
        *state, ControllerBackflushEvent::CommandFailed);
    if (state->error[0] == '\0') {
      std::snprintf(state->error, sizeof(state->error),
                    "Backflush command unavailable");
    }
    return;
  }
  controller_state_apply_backflush_event(
      *state, ControllerBackflushEvent::CommandQueued);
  s_backflush_command_token = token;
  s_backflush_pending_until_ms = now_ms + kControlConfirmationTimeoutMs;
}

void clear_pending_controls(ControllerState *state,
                            const HaMachineSnapshot *snapshot) {
  if (snapshot != nullptr) {
    state->power_on = snapshot->power_on;
    state->steam_on = snapshot->steam_on;
    state->coffee_target_c = snapshot->coffee_target_c;
    state->steam_level = snapshot->steam_level;
    state->status = snapshot->status;
    state->ready_at_ms = snapshot->ready_at_ms;
  }
  s_coffee_commit_at_ms = 0;
  s_steam_commit_at_ms = 0;
  s_coffee_command_pending = false;
  s_steam_command_pending = false;
  s_power_command_pending = false;
  s_steam_toggle_command_pending = false;
  s_coffee_command_token = 0;
  s_steam_command_token = 0;
  s_power_command_token = 0;
  s_steam_toggle_command_token = 0;
  state->coffee_target_pending = false;
  state->steam_level_pending = false;
  state->power_pending = false;
  state->steam_pending = false;
  controller_state_apply_backflush_event(
      *state, ControllerBackflushEvent::CommandCancelled);
  s_backflush_command_token = 0;
}

void apply_remote_snapshot(ControllerState *state,
                           const HaMachineSnapshot &snapshot,
                           int64_t now_ms) {
  const bool command_failed =
      snapshot.command_error_sequence != s_command_error_sequence;
  s_command_error_sequence = snapshot.command_error_sequence;
  state->wifi_connected = snapshot.wifi_connected;
  state->ha_connected = snapshot.connected;
  if (!snapshot.connected) {
    state->shot_timer_hold = false;
    s_last_remote_brewing = false;
    if (!state->demo_mode &&
        (s_coffee_command_pending || s_steam_command_pending ||
         s_coffee_commit_at_ms != 0 || s_steam_commit_at_ms != 0 ||
          s_power_command_pending || s_steam_toggle_command_pending ||
          state->backflush_pending)) {
      clear_pending_controls(
          state, s_has_confirmed_snapshot ? &s_last_confirmed_snapshot : nullptr);
    }
    if (!state->demo_mode) {
      state->status = ControllerStatus::Offline;
    }
    std::snprintf(state->error, sizeof(state->error), "%s",
                  snapshot.error[0] == '\0' ? "Home Assistant offline"
                                            : snapshot.error);
    return;
  }

  s_last_confirmed_snapshot = snapshot;
  s_has_confirmed_snapshot = true;

  const bool remote_brewing = snapshot.status == ControllerStatus::Brewing;
  if (s_last_remote_brewing && !remote_brewing) {
    state->shot_timer_hold = true;
    state->shot_timer_hold_until_ms = now_ms + kShotTimerHoldMs;
  } else if (remote_brewing) {
    state->shot_timer_hold = false;
  }
  s_last_remote_brewing = remote_brewing;

  if (command_failed) {
    if (s_power_command_pending &&
        snapshot_has_command_error(snapshot, s_power_command_token)) {
      s_power_command_pending = false;
      s_power_command_token = 0;
    }
    if (s_steam_toggle_command_pending &&
        snapshot_has_command_error(snapshot, s_steam_toggle_command_token)) {
      s_steam_toggle_command_pending = false;
      s_steam_toggle_command_token = 0;
    }
    if (s_coffee_command_pending &&
        snapshot_has_command_error(snapshot, s_coffee_command_token)) {
      s_coffee_command_pending = false;
      s_coffee_command_token = 0;
    }
    if (s_steam_command_pending &&
        snapshot_has_command_error(snapshot, s_steam_command_token)) {
      s_steam_command_pending = false;
      s_steam_command_token = 0;
    }
    if (state->backflush_pending &&
        snapshot_has_command_error(snapshot, s_backflush_command_token)) {
      controller_state_apply_backflush_event(
          *state, ControllerBackflushEvent::CommandFailed);
      s_backflush_command_token = 0;
    }
  }

  const bool power_pending =
      s_power_command_pending && snapshot.power_on != s_pending_power_on;
  if (!power_pending) {
    s_power_command_pending = false;
    s_power_command_token = 0;
    state->power_on = snapshot.power_on;
    state->power_pending = false;
    state->status = snapshot.status;
    state->ready_at_ms = snapshot.ready_at_ms;
  } else {
    state->power_on = s_pending_power_on;
    state->power_pending = true;
    state->status =
        s_pending_power_on ? ControllerStatus::Heating : ControllerStatus::Standby;
    state->ready_at_ms = 0;
  }

  const bool steam_toggle_pending =
      s_steam_toggle_command_pending &&
      snapshot.steam_on != s_pending_steam_on;
  if (!steam_toggle_pending) {
    s_steam_toggle_command_pending = false;
    s_steam_toggle_command_token = 0;
    state->steam_on = snapshot.steam_on;
    state->steam_pending = false;
  } else {
    state->steam_on = s_pending_steam_on;
    state->steam_pending = true;
  }

  state->water_tank_empty = snapshot.water_tank_empty;
  controller_state_apply_backflush_event(
      *state, snapshot.backflush_active
                  ? ControllerBackflushEvent::CycleActive
                  : ControllerBackflushEvent::CycleInactive);
  if (state->backflush_active) {
    s_backflush_command_token = 0;
  } else if (state->backflush_pending &&
             snapshot_has_command_success(snapshot,
                                          s_backflush_command_token)) {
    controller_state_apply_backflush_event(
        *state, ControllerBackflushEvent::CommandAccepted);
  }

  if (s_coffee_command_pending &&
      std::fabs(snapshot.coffee_target_c - s_pending_coffee_target_c) <= 0.05f) {
    s_coffee_command_pending = false;
    s_coffee_command_token = 0;
  }
  if (s_coffee_commit_at_ms == 0 && !s_coffee_command_pending) {
    state->coffee_target_c = snapshot.coffee_target_c;
  } else if (s_coffee_commit_at_ms == 0) {
    state->coffee_target_c = s_pending_coffee_target_c;
  }

  if (s_steam_command_pending &&
      snapshot.steam_level == s_pending_steam_level) {
    s_steam_command_pending = false;
    s_steam_command_token = 0;
  }
  if (s_steam_commit_at_ms == 0 && !s_steam_command_pending) {
    state->steam_level = snapshot.steam_level;
  } else if (s_steam_commit_at_ms == 0) {
    state->steam_level = s_pending_steam_level;
  }
  state->coffee_target_pending =
      s_coffee_commit_at_ms != 0 || s_coffee_command_pending;
  state->steam_level_pending =
      s_steam_commit_at_ms != 0 || s_steam_command_pending;
  if (remote_brewing) {
    state->brew_seconds =
        snapshot.brew_started_at_ms > 0
            ? static_cast<float>(std::max<int64_t>(
                  0, now_ms - snapshot.brew_started_at_ms)) /
                  1000.0f
            : 0.0f;
  } else if (!state->shot_timer_hold ||
             now_ms >= state->shot_timer_hold_until_ms) {
    state->shot_timer_hold = false;
    state->brew_seconds = snapshot.brew_seconds;
  }
  state->brew_updated_at_ms = now_ms;
  std::snprintf(state->error, sizeof(state->error), "%s", snapshot.error);
}

void resolve_pending_timeouts(ControllerState *state, int64_t now_ms) {
  if (!s_has_confirmed_snapshot) return;
  bool timed_out = false;
  bool backflush_timed_out = false;

  if (s_power_command_pending && now_ms >= s_power_pending_until_ms) {
    s_power_command_pending = false;
    s_power_command_token = 0;
    state->power_on = s_last_confirmed_snapshot.power_on;
    state->power_pending = false;
    state->status = s_last_confirmed_snapshot.status;
    state->ready_at_ms = s_last_confirmed_snapshot.ready_at_ms;
    timed_out = true;
  }
  if (s_steam_toggle_command_pending &&
      now_ms >= s_steam_toggle_pending_until_ms) {
    s_steam_toggle_command_pending = false;
    s_steam_toggle_command_token = 0;
    state->steam_on = s_last_confirmed_snapshot.steam_on;
    state->steam_pending = false;
    timed_out = true;
  }
  if (s_coffee_command_pending && s_coffee_commit_at_ms == 0 &&
      now_ms >= s_coffee_pending_until_ms) {
    s_coffee_command_pending = false;
    s_coffee_command_token = 0;
    state->coffee_target_c = s_last_confirmed_snapshot.coffee_target_c;
    state->coffee_target_pending = false;
    timed_out = true;
  }
  if (s_steam_command_pending && s_steam_commit_at_ms == 0 &&
      now_ms >= s_steam_pending_until_ms) {
    s_steam_command_pending = false;
    s_steam_command_token = 0;
    state->steam_level = s_last_confirmed_snapshot.steam_level;
    state->steam_level_pending = false;
    timed_out = true;
  }
  if (controller_state_backflush_timed_out(
          *state, now_ms, s_backflush_pending_until_ms)) {
    s_backflush_command_token = 0;
    timed_out = true;
    backflush_timed_out = true;
  }

  if (timed_out) {
    std::snprintf(state->error, sizeof(state->error), "%s",
                  backflush_timed_out ? "Backflush not confirmed"
                                      : "HA command timed out");
  }
}

void handle_input() {
  panel_input_sample_t sample = {};
  ESP_ERROR_CHECK(panel_input_read(&sample));

  if (sample.encoder_steps != 0 &&
      (s_controller_state.demo_mode || s_controller_state.ha_connected)) {
    controller_state_rotate(s_controller_state, sample.encoder_steps);
    const int64_t now_ms = esp_timer_get_time() / 1000;
    if (!s_controller_state.demo_mode &&
        s_controller_state.page == ControllerPage::Home) {
      s_coffee_commit_at_ms = now_ms + 600;
      s_controller_state.coffee_target_pending = true;
    } else if (!s_controller_state.demo_mode &&
               s_controller_state.page == ControllerPage::Steam) {
      s_steam_commit_at_ms = now_ms + 600;
      s_controller_state.steam_level_pending = true;
    }
  }

  if (sample.button_event == PANEL_BUTTON_CLICK) {
    controller_state_next_page(s_controller_state);
  } else if (sample.button_event == PANEL_BUTTON_LONG_PRESS) {
    const int64_t now_ms = esp_timer_get_time() / 1000;
    if (s_controller_state.page == ControllerPage::Home) {
      toggle_power(&s_controller_state, now_ms);
    } else if (s_controller_state.page == ControllerPage::Steam) {
      toggle_steam(&s_controller_state, now_ms);
    } else if (s_controller_state.page == ControllerPage::Backflush) {
      start_backflush(&s_controller_state, now_ms);
    }
  }
}

void handle_ui_action(ControllerUiAction action, void *context) {
  auto *state = static_cast<ControllerState *>(context);
  const int64_t now_ms = esp_timer_get_time() / 1000;
  switch (action) {
    case ControllerUiAction::NextPage:
      controller_state_next_page(*state);
      break;
    case ControllerUiAction::PreviousPage:
      controller_state_previous_page(*state);
      break;
    case ControllerUiAction::TogglePower:
      toggle_power(state, now_ms);
      break;
    case ControllerUiAction::ToggleSteam:
      toggle_steam(state, now_ms);
      break;
    case ControllerUiAction::StartBackflush:
      start_backflush(state, now_ms);
      break;
  }
}

void process_network_updates(int64_t now_ms) {
  if (s_snapshot_queue == nullptr) return;
  HaMachineSnapshot snapshot{};
  while (xQueueReceive(s_snapshot_queue, &snapshot, 0) == pdTRUE) {
    apply_remote_snapshot(&s_controller_state, snapshot, now_ms);
  }

  resolve_pending_timeouts(&s_controller_state, now_ms);
  if (s_controller_state.demo_mode || !s_controller_state.ha_connected) {
    return;
  }
  if (s_coffee_commit_at_ms != 0 && now_ms >= s_coffee_commit_at_ms) {
    s_coffee_commit_at_ms = 0;
    uint32_t token = 0;
    if (enqueue_command(HaCommandType::CoffeeTarget,
                        s_controller_state.coffee_target_c, &token)) {
      s_pending_coffee_target_c = s_controller_state.coffee_target_c;
      s_coffee_pending_until_ms = now_ms + kControlConfirmationTimeoutMs;
      s_coffee_command_pending = true;
      s_coffee_command_token = token;
    } else {
      s_controller_state.coffee_target_c =
          s_has_confirmed_snapshot
              ? s_last_confirmed_snapshot.coffee_target_c
              : s_controller_state.coffee_target_c;
      s_controller_state.coffee_target_pending = false;
    }
  }
  if (s_steam_commit_at_ms != 0 && now_ms >= s_steam_commit_at_ms) {
    s_steam_commit_at_ms = 0;
    uint32_t token = 0;
    if (enqueue_command(HaCommandType::SteamLevel,
                        static_cast<float>(s_controller_state.steam_level),
                        &token)) {
      s_pending_steam_level = s_controller_state.steam_level;
      s_steam_pending_until_ms = now_ms + kControlConfirmationTimeoutMs;
      s_steam_command_pending = true;
      s_steam_command_token = token;
    } else {
      s_controller_state.steam_level =
          s_has_confirmed_snapshot ? s_last_confirmed_snapshot.steam_level
                                   : s_controller_state.steam_level;
      s_controller_state.steam_level_pending = false;
    }
  }
}

void initialize_display() {
  ESP_ERROR_CHECK(gpio_set_direction(kPanelPowerPin, GPIO_MODE_OUTPUT));
  ESP_ERROR_CHECK(gpio_set_level(kPanelPowerPin, 1));
  vTaskDelay(pdMS_TO_TICKS(50));

  ESP_ERROR_CHECK(panel_input_init());
  s_panel.init();
  s_panel.setBrightness(220);

  lv_init();
  lv_tick_set_cb(lv_tick_get);

  lv_display_t *display = lv_display_create(kScreenWidth, kScreenHeight);
  lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
  lv_display_set_flush_cb(display, display_flush);
  lv_display_set_buffers(display, s_draw_buffer, nullptr, sizeof(s_draw_buffer),
                         LV_DISPLAY_RENDER_MODE_PARTIAL);

  lv_indev_t *input = lv_indev_create();
  lv_indev_set_type(input, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(input, touch_read);

  ESP_ERROR_CHECK(controller_ui_init(handle_ui_action, &s_controller_state));
}

}  // namespace

extern "C" void app_main() {
  ESP_ERROR_CHECK(device_settings_init());
  const esp_err_t load_error = device_settings_load(&s_device_settings);
  if (load_error != ESP_OK) {
    ESP_LOGE(kTag, "Stored settings unusable: %s", esp_err_to_name(load_error));
    std::memset(&s_device_settings, 0, sizeof(s_device_settings));
  }

  controller_state_init(s_controller_state);
  initialize_display();

  const bool setup_mode = s_device_settings.wifi_ssid[0] == '\0' ||
                          panel_input_button_is_pressed();
  if (setup_mode) {
    char setup_ssid[sizeof(s_controller_state.setup_ssid)] = {};
    char setup_password[sizeof(s_controller_state.setup_password)] = {};
    ESP_ERROR_CHECK(
        setup_portal_start(&s_device_settings, setup_ssid, sizeof(setup_ssid),
                           setup_password, sizeof(setup_password)));
    s_controller_state.setup_mode = true;
    s_controller_state.page = ControllerPage::Info;
    std::snprintf(s_controller_state.setup_ssid,
                  sizeof(s_controller_state.setup_ssid), "%s", setup_ssid);
    std::snprintf(s_controller_state.setup_password,
                  sizeof(s_controller_state.setup_password), "%s",
                  setup_password);
  } else {
    const bool ha_configured =
        s_device_settings.home_assistant_url[0] != '\0' &&
        s_device_settings.home_assistant_token[0] != '\0';
    if (ha_configured) {
      setenv("TZ", "UTC0", 1);
      tzset();
      s_controller_state.demo_mode = false;
      s_controller_state.status = ControllerStatus::Offline;
    }
    s_snapshot_queue = xQueueCreate(1, sizeof(HaMachineSnapshot));
    s_command_queue = xQueueCreate(8, sizeof(NetworkCommand));
    if (s_snapshot_queue == nullptr || s_command_queue == nullptr) {
      ESP_ERROR_CHECK(ESP_ERR_NO_MEM);
    }
    const BaseType_t task_result = xTaskCreatePinnedToCore(
        network_task, "ha_network", 12288, nullptr, 5, nullptr, 1);
    if (task_result != pdPASS) {
      ESP_ERROR_CHECK(ESP_ERR_NO_MEM);
    }
  }

  int64_t next_render_ms = 0;

  while (true) {
    handle_input();
    const int64_t now_ms = esp_timer_get_time() / 1000;
    controller_state_update(s_controller_state, now_ms);
    process_network_updates(now_ms);
    if (now_ms >= next_render_ms) {
      controller_ui_render(s_controller_state, now_ms);
      next_render_ms = now_ms + 150;
    }
    lv_timer_handler();
    vTaskDelay(pdMS_TO_TICKS(10));
  }
}
