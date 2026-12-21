#include "controller_ui.h"

#include <cstring>
#include <stdio.h>

#include "lvgl.h"

namespace {

constexpr int kScreenWidth = 240;
constexpr int kScreenHeight = 240;
constexpr int kPageCount = static_cast<int>(ControllerPage::Count);

constexpr uint32_t kBackground = 0x11110F;
constexpr uint32_t kTrack = 0x302E28;
constexpr uint32_t kAmber = 0xE8A857;
constexpr uint32_t kSteamColor = 0x65D3E5;
constexpr uint32_t kReadyColor = 0x83C995;
constexpr uint32_t kBrewColor = 0xFF795B;
constexpr uint32_t kMuted = 0xAAA294;
constexpr uint32_t kOfflineColor = 0xF17669;
constexpr uint32_t kText = 0xF5F0E7;
constexpr uint32_t kSoft = 0xD3CCBE;

lv_obj_t *s_pages[kPageCount];
lv_obj_t *s_dots[kPageCount];
lv_obj_t *s_temperature_arc;
lv_obj_t *s_status_pill;
lv_obj_t *s_temperature_label;
lv_obj_t *s_temperature_subtitle;
lv_obj_t *s_steam_arc;
lv_obj_t *s_steam_level;
lv_obj_t *s_steam_caption;
lv_obj_t *s_steam_chip;
lv_obj_t *s_steam_chip_label;
lv_obj_t *s_backflush_status;
lv_obj_t *s_backflush_button;
lv_obj_t *s_backflush_button_label;
lv_obj_t *s_backflush_hint;
lv_obj_t *s_info_label;
lv_obj_t *s_setup_qr;
lv_obj_t *s_setup_qr_title;
lv_obj_t *s_setup_qr_address;
bool s_setup_qr_attempted;
bool s_setup_qr_ready;
ControllerPage s_current_page = ControllerPage::Count;
ControllerUiActionHandler s_action_handler;
void *s_action_context;

lv_color_t status_color(ControllerStatus status) {
  switch (status) {
    case ControllerStatus::Ready:
      return lv_color_hex(kReadyColor);
    case ControllerStatus::Heating:
      return lv_color_hex(kAmber);
    case ControllerStatus::Brewing:
      return lv_color_hex(kBrewColor);
    case ControllerStatus::Standby:
      return lv_color_hex(kMuted);
    case ControllerStatus::Offline:
    case ControllerStatus::Count:
      return lv_color_hex(kOfflineColor);
  }
  return lv_color_hex(kOfflineColor);
}

lv_obj_t *make_page() {
  lv_obj_t *page = lv_obj_create(lv_screen_active());
  if (page == nullptr) {
    return nullptr;
  }
  lv_obj_set_size(page, kScreenWidth, kScreenHeight);
  lv_obj_center(page);
  lv_obj_set_style_bg_opa(page, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(page, 0, 0);
  lv_obj_set_style_pad_all(page, 0, 0);
  lv_obj_set_scrollable(page, false);
  return page;
}

lv_obj_t *make_ring(lv_obj_t *parent, uint32_t indicator_color) {
  lv_obj_t *arc = lv_arc_create(parent);
  if (arc == nullptr) {
    return nullptr;
  }
  lv_obj_set_size(arc, 218, 218);
  lv_obj_center(arc);
  lv_arc_set_rotation(arc, 135);
  lv_arc_set_bg_angles(arc, 0, 270);
  lv_obj_set_clickable(arc, false);
  lv_obj_set_style_arc_width(arc, 12, LV_PART_MAIN);
  lv_obj_set_style_arc_width(arc, 12, LV_PART_INDICATOR);
  lv_obj_set_style_arc_color(arc, lv_color_hex(kTrack), LV_PART_MAIN);
  lv_obj_set_style_arc_color(arc, lv_color_hex(indicator_color), LV_PART_INDICATOR);
  lv_obj_set_style_bg_color(arc, lv_color_hex(0xFFFFFF), LV_PART_KNOB);
  lv_obj_set_style_pad_all(arc, 3, LV_PART_KNOB);
  return arc;
}

lv_obj_t *make_label(lv_obj_t *parent, const lv_font_t *font, uint32_t color,
                     lv_align_t align, int x, int y) {
  lv_obj_t *label = lv_label_create(parent);
  if (label == nullptr) {
    return nullptr;
  }
  lv_obj_set_style_text_font(label, font, 0);
  lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
  lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(label, align, x, y);
  return label;
}

void emit_action(ControllerUiAction action) {
  if (s_action_handler != nullptr) {
    s_action_handler(action, s_action_context);
  }
}

void on_power_pill(lv_event_t *) {
  emit_action(ControllerUiAction::TogglePower);
}

void on_steam_chip(lv_event_t *) {
  emit_action(ControllerUiAction::ToggleSteam);
}

void on_backflush_button(lv_event_t *) {
  emit_action(ControllerUiAction::StartBackflush);
}

void on_gesture(lv_event_t *) {
  const lv_dir_t direction = lv_indev_get_gesture_dir(lv_indev_active());
  if (direction == LV_DIR_LEFT) {
    emit_action(ControllerUiAction::NextPage);
  } else if (direction == LV_DIR_RIGHT) {
    emit_action(ControllerUiAction::PreviousPage);
  }
}

void show_page(ControllerPage page) {
  s_current_page = page;
  for (int i = 0; i < kPageCount; ++i) {
    const bool active = i == static_cast<int>(page);
    lv_obj_set_hidden(s_pages[i], !active);
    lv_obj_set_style_bg_color(s_dots[i], lv_color_hex(active ? 0xFFFFFF : 0x444B55), 0);
    const int size = active ? 8 : 6;
    lv_obj_set_size(s_dots[i], size, size);
  }
}

esp_err_t build_ui() {
  lv_obj_t *screen = lv_screen_active();
  lv_obj_set_style_bg_color(screen, lv_color_hex(kBackground), 0);
  lv_obj_set_scrollable(screen, false);
  lv_obj_add_event_cb(screen, on_gesture, LV_EVENT_GESTURE, nullptr);

  for (int i = 0; i < kPageCount; ++i) {
    s_pages[i] = make_page();
    if (s_pages[i] == nullptr) {
      return ESP_ERR_NO_MEM;
    }
  }

  s_temperature_arc = make_ring(s_pages[static_cast<int>(ControllerPage::Home)], kAmber);
  s_status_pill = make_label(s_pages[static_cast<int>(ControllerPage::Home)],
                             &lv_font_montserrat_14, kBackground,
                             LV_ALIGN_CENTER, 0, -55);
  s_temperature_label = make_label(s_pages[static_cast<int>(ControllerPage::Home)],
                                   &lv_font_montserrat_28, kText,
                                   LV_ALIGN_CENTER, 0, -3);
  s_temperature_subtitle = make_label(s_pages[static_cast<int>(ControllerPage::Home)],
                                      &lv_font_montserrat_14, kSoft,
                                      LV_ALIGN_CENTER, 0, 34);
  if (s_temperature_arc == nullptr || s_status_pill == nullptr ||
      s_temperature_label == nullptr || s_temperature_subtitle == nullptr) {
    return ESP_ERR_NO_MEM;
  }

  lv_obj_set_style_bg_opa(s_status_pill, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(s_status_pill, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_pad_hor(s_status_pill, 12, 0);
  lv_obj_set_style_pad_ver(s_status_pill, 7, 0);
  lv_obj_set_style_text_letter_space(s_status_pill, 1, 0);
  lv_obj_set_clickable(s_status_pill, true);
  lv_obj_add_event_cb(s_status_pill, on_power_pill, LV_EVENT_CLICKED, nullptr);

  const int steam_page = static_cast<int>(ControllerPage::Steam);
  s_steam_arc = make_ring(s_pages[steam_page], kSteamColor);
  s_steam_level = make_label(s_pages[steam_page], &lv_font_montserrat_28, kText,
                             LV_ALIGN_CENTER, 0, -14);
  s_steam_caption = make_label(s_pages[steam_page], &lv_font_montserrat_14,
                               kMuted, LV_ALIGN_CENTER, 0, 23);
  if (s_steam_arc == nullptr || s_steam_level == nullptr ||
      s_steam_caption == nullptr) {
    return ESP_ERR_NO_MEM;
  }
  lv_label_set_text(s_steam_caption, "POWER LEVEL");

  s_steam_chip = lv_obj_create(s_pages[steam_page]);
  if (s_steam_chip == nullptr) {
    return ESP_ERR_NO_MEM;
  }
  lv_obj_set_size(s_steam_chip, 104, 38);
  lv_obj_align(s_steam_chip, LV_ALIGN_CENTER, 0, 55);
  lv_obj_set_style_radius(s_steam_chip, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_border_width(s_steam_chip, 1, 0);
  lv_obj_set_style_border_color(s_steam_chip, lv_color_hex(kSteamColor), 0);
  lv_obj_set_style_pad_all(s_steam_chip, 0, 0);
  lv_obj_set_scrollable(s_steam_chip, false);
  lv_obj_set_clickable(s_steam_chip, true);
  lv_obj_add_event_cb(s_steam_chip, on_steam_chip, LV_EVENT_CLICKED, nullptr);

  s_steam_chip_label = lv_label_create(s_steam_chip);
  if (s_steam_chip_label == nullptr) {
    return ESP_ERR_NO_MEM;
  }
  lv_obj_set_style_text_font(s_steam_chip_label, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_letter_space(s_steam_chip_label, 1, 0);
  lv_obj_center(s_steam_chip_label);

  const int backflush_page = static_cast<int>(ControllerPage::Backflush);
  lv_obj_t *backflush_title = make_label(
      s_pages[backflush_page], &lv_font_montserrat_14, kText,
      LV_ALIGN_CENTER, 0, -66);
  s_backflush_status = make_label(s_pages[backflush_page],
                                  &lv_font_montserrat_14, kMuted,
                                  LV_ALIGN_CENTER, 0, -34);
  s_backflush_button = lv_obj_create(s_pages[backflush_page]);
  s_backflush_hint = make_label(s_pages[backflush_page],
                                &lv_font_montserrat_14, kMuted,
                                LV_ALIGN_CENTER, 0, 67);
  if (backflush_title == nullptr || s_backflush_status == nullptr ||
      s_backflush_button == nullptr || s_backflush_hint == nullptr) {
    return ESP_ERR_NO_MEM;
  }
  lv_label_set_text(backflush_title, "BACKFLUSH");
  lv_obj_set_size(s_backflush_button, 148, 48);
  lv_obj_align(s_backflush_button, LV_ALIGN_CENTER, 0, 17);
  lv_obj_set_style_bg_opa(s_backflush_button, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(s_backflush_button, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_border_width(s_backflush_button, 1, 0);
  lv_obj_set_style_pad_all(s_backflush_button, 0, 0);
  lv_obj_set_scrollable(s_backflush_button, false);
  lv_obj_set_clickable(s_backflush_button, true);
  lv_obj_add_event_cb(s_backflush_button, on_backflush_button,
                      LV_EVENT_CLICKED, nullptr);
  s_backflush_button_label = lv_label_create(s_backflush_button);
  if (s_backflush_button_label == nullptr) {
    return ESP_ERR_NO_MEM;
  }
  lv_obj_set_style_text_font(s_backflush_button_label,
                             &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_letter_space(s_backflush_button_label, 1, 0);
  lv_obj_center(s_backflush_button_label);
  lv_obj_set_width(s_backflush_hint, 220);
  lv_label_set_long_mode(s_backflush_hint, LV_LABEL_LONG_WRAP);
  lv_label_set_text(s_backflush_hint, "TAP TO START");

  s_info_label = make_label(s_pages[static_cast<int>(ControllerPage::Info)],
                            &lv_font_montserrat_14, 0xFFFFFF,
                            LV_ALIGN_CENTER, 0, 0);
  if (s_info_label == nullptr) {
    return ESP_ERR_NO_MEM;
  }
  lv_obj_set_width(s_info_label, 210);
  lv_obj_set_style_text_line_space(s_info_label, 8, 0);

  const int info_page = static_cast<int>(ControllerPage::Info);
  s_setup_qr = lv_qrcode_create(s_pages[info_page]);
  s_setup_qr_title = make_label(s_pages[info_page], &lv_font_montserrat_12,
                                kText, LV_ALIGN_CENTER, 0, -104);
  s_setup_qr_address = make_label(s_pages[info_page], &lv_font_montserrat_14,
                                  kSoft, LV_ALIGN_CENTER, 0, 92);
  if (s_setup_qr == nullptr || s_setup_qr_title == nullptr ||
      s_setup_qr_address == nullptr) {
    return ESP_ERR_NO_MEM;
  }
  lv_qrcode_set_size(s_setup_qr, 168);
  lv_qrcode_set_dark_color(s_setup_qr, lv_color_hex(0x000000));
  lv_qrcode_set_light_color(s_setup_qr, lv_color_hex(0xFFFFFF));
  lv_qrcode_set_quiet_zone(s_setup_qr, true);
  lv_obj_align(s_setup_qr, LV_ALIGN_CENTER, 0, -6);
  lv_label_set_text(s_setup_qr_title, "SCAN TO JOIN WI-FI");
  lv_label_set_text(s_setup_qr_address, "192.168.4.1");
  lv_obj_set_hidden(s_setup_qr, true);
  lv_obj_set_hidden(s_setup_qr_title, true);
  lv_obj_set_hidden(s_setup_qr_address, true);

  for (int i = 0; i < kPageCount; ++i) {
    s_dots[i] = lv_obj_create(lv_layer_top());
    if (s_dots[i] == nullptr) {
      return ESP_ERR_NO_MEM;
    }
    lv_obj_set_style_radius(s_dots[i], LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(s_dots[i], 0, 0);
    lv_obj_set_clickable(s_dots[i], false);
    lv_obj_align(s_dots[i], LV_ALIGN_BOTTOM_MID,
                 (2 * i - (kPageCount - 1)) * 7, -12);
  }

  show_page(ControllerPage::Home);
  return ESP_OK;
}

}  // namespace

esp_err_t controller_ui_init(ControllerUiActionHandler action_handler, void *context) {
  s_action_handler = action_handler;
  s_action_context = context;
  return build_ui();
}

void controller_ui_render(const ControllerState &state, int64_t now_ms) {
  if (state.page != s_current_page) {
    show_page(state.page);
  }

  lv_arc_set_range(s_temperature_arc,
                   static_cast<int>(state.coffee_min_c * 10.0f),
                   static_cast<int>(state.coffee_max_c * 10.0f));
  lv_arc_set_value(s_temperature_arc,
                   static_cast<int>(state.coffee_target_c * 10.0f + 0.5f));
  lv_obj_set_style_arc_color(s_temperature_arc, status_color(state.status),
                             LV_PART_INDICATOR);

  char text[128];
  if (state.power_pending) {
    snprintf(text, sizeof(text), "POWER %s",
             state.power_on ? "ON" : "OFF");
  } else {
    snprintf(text, sizeof(text), "%s", controller_status_text(state.status));
  }
  lv_label_set_text(s_status_pill, text);
  lv_obj_set_style_bg_color(s_status_pill,
                            state.power_pending ? lv_color_hex(kAmber)
                                                : status_color(state.status),
                            0);

  if (state.status == ControllerStatus::Brewing || state.shot_timer_hold) {
    const int tenths = static_cast<int>(state.brew_seconds * 10.0f);
    snprintf(text, sizeof(text), "%d.%d s", tenths / 10, tenths % 10);
    lv_label_set_text(s_temperature_label, text);
    if (state.shot_timer_hold) {
      lv_label_set_text(s_temperature_subtitle, "LAST SHOT");
    } else if (state.coffee_target_pending) {
      snprintf(text, sizeof(text), "TARGET %.1f C", state.coffee_target_c);
      lv_label_set_text(s_temperature_subtitle, text);
    } else {
      lv_label_set_text(s_temperature_subtitle, "SHOT TIMER");
    }
  } else if (state.status == ControllerStatus::Offline) {
    lv_label_set_text(s_temperature_label, "--");
    lv_label_set_text(s_temperature_subtitle, "no connection");
  } else {
    const int tenths = static_cast<int>(state.coffee_target_c * 10.0f + 0.5f);
    snprintf(text, sizeof(text), "%d.%d\xC2\xB0" "C", tenths / 10, tenths % 10);
    lv_label_set_text(s_temperature_label, text);
    if (state.status == ControllerStatus::Heating && state.ready_at_ms > now_ms) {
      const int remaining = static_cast<int>((state.ready_at_ms - now_ms + 999) / 1000);
      snprintf(text, sizeof(text), "ready in %d:%02d",
               remaining / 60, remaining % 60);
      lv_label_set_text(s_temperature_subtitle, text);
    } else {
      lv_label_set_text(s_temperature_subtitle,
                        state.coffee_target_pending ? "TARGET PENDING"
                                                    : "TARGET");
    }
  }

  lv_arc_set_range(s_steam_arc, 0, 3);
  lv_arc_set_value(s_steam_arc, state.steam_level);
  snprintf(text, sizeof(text), "%d", state.steam_level);
  lv_label_set_text(s_steam_level, text);
  lv_label_set_text(s_steam_caption,
                    state.steam_level_pending ? "SETTING LEVEL" : "POWER LEVEL");
  lv_obj_set_style_arc_color(s_steam_arc,
                             lv_color_hex(state.steam_on ? kSteamColor : kMuted),
                             LV_PART_INDICATOR);
  lv_obj_set_style_bg_color(s_steam_chip,
                            lv_color_hex(state.steam_pending
                                             ? kAmber
                                             : (state.steam_on ? kSteamColor
                                                               : kTrack)),
                            0);
  lv_obj_set_style_text_color(s_steam_chip_label,
                              lv_color_hex(state.steam_on ? kBackground : kText), 0);
  lv_label_set_text(s_steam_chip_label, state.steam_on ? "STEAM ON" : "STEAM OFF");

  const bool backflush_active = state.ha_connected && state.backflush_active;
  const bool backflush_pending = state.backflush_pending;
  const bool backflush_failed = state.backflush_command_failed;
  const bool backflush_available =
      !state.demo_mode && state.ha_connected && !backflush_active &&
      !backflush_pending;
  const char *backflush_status = "MACHINE READY";
  const char *backflush_button_text = "START FLUSH";
  const char *backflush_hint = "TAP TO START";
  if (state.demo_mode) {
    backflush_status = "CONFIGURE HOME ASSISTANT";
    backflush_button_text = "START FLUSH";
    backflush_hint = "CONFIGURE HOME ASSISTANT";
  } else if (!state.ha_connected) {
    backflush_status = "HOME ASSISTANT OFFLINE";
    backflush_button_text = "START FLUSH";
    backflush_hint = "CONNECT TO START";
  } else if (backflush_active) {
    backflush_status = "CYCLE ACTIVE";
    backflush_button_text = "RUNNING";
    backflush_hint = "WAIT FOR CYCLE TO FINISH";
  } else if (backflush_pending) {
    backflush_status = state.backflush_command_accepted
                           ? "COMMAND ACCEPTED"
                           : "SENDING COMMAND";
    backflush_button_text =
        state.backflush_command_accepted ? "WAITING" : "SENDING";
    backflush_hint = state.backflush_command_accepted
                         ? "WAITING FOR SENSOR"
                         : "CONTACTING HOME ASSISTANT";
  } else if (backflush_failed) {
    backflush_status = "START FAILED";
    backflush_button_text = "TRY AGAIN";
    backflush_hint = state.error[0] != '\0' ? state.error : "TAP TO TRY AGAIN";
  } else if (state.error[0] != '\0') {
    backflush_hint = state.error;
  }
  lv_label_set_text(s_backflush_status, backflush_status);
  lv_label_set_text(s_backflush_button_label, backflush_button_text);
  lv_obj_set_style_bg_color(s_backflush_button,
                            lv_color_hex(backflush_available ? kAmber : kTrack),
                            0);
  lv_obj_set_style_border_color(
      s_backflush_button,
      lv_color_hex(backflush_available || backflush_pending ? kAmber : kMuted),
      0);
  lv_obj_set_style_text_color(
      s_backflush_button_label,
      lv_color_hex(backflush_available || backflush_pending ? kBackground
                                                            : kMuted),
      0);
  lv_obj_set_style_text_color(
      s_backflush_status,
      lv_color_hex(backflush_active ? kReadyColor
                     : backflush_pending ? kAmber
                     : backflush_failed || !state.ha_connected
                           ? kOfflineColor
                           : kSoft),
      0);
  lv_label_set_text(s_backflush_hint, backflush_hint);

  if (state.setup_mode) {
    if (!s_setup_qr_attempted) {
      s_setup_qr_attempted = true;
      char wifi_payload[96];
      const int payload_length =
          snprintf(wifi_payload, sizeof(wifi_payload),
                   "WIFI:T:WPA;S:%s;P:%s;;",
                   state.setup_ssid, state.setup_password);
      if (payload_length > 0 &&
          static_cast<size_t>(payload_length) < sizeof(wifi_payload) &&
          lv_qrcode_update(s_setup_qr, wifi_payload,
                           static_cast<uint32_t>(payload_length)) ==
              LV_RESULT_OK) {
        s_setup_qr_ready = true;
      }
    }

    lv_obj_set_hidden(s_info_label, s_setup_qr_ready);
    lv_obj_set_hidden(s_setup_qr, !s_setup_qr_ready);
    lv_obj_set_hidden(s_setup_qr_title, !s_setup_qr_ready);
    lv_obj_set_hidden(s_setup_qr_address, !s_setup_qr_ready);
    if (!s_setup_qr_ready) {
      snprintf(text, sizeof(text),
               "Wi-Fi setup\n%s\nPass: %s\n192.168.4.1",
               state.setup_ssid, state.setup_password);
      lv_label_set_text(s_info_label, text);
    }
  } else if (!state.demo_mode) {
    lv_obj_set_hidden(s_info_label, false);
    lv_obj_set_hidden(s_setup_qr, true);
    lv_obj_set_hidden(s_setup_qr_title, true);
    lv_obj_set_hidden(s_setup_qr_address, true);
    snprintf(text, sizeof(text),
             "Linea Micra\nWi-Fi %s  HA %s\nTank %s  Flush %s\n%s",
             state.wifi_connected ? "online" : "offline",
             state.ha_connected ? "online" : "offline",
             state.ha_connected ? (state.water_tank_empty ? "EMPTY" : "OK")
                                 : "--",
             state.ha_connected ? (state.backflush_active ? "active" : "idle")
                                 : "--",
             state.error[0] == '\0' ? controller_status_text(state.status)
                                    : state.error);
    lv_label_set_text(s_info_label, text);
  } else {
    lv_obj_set_hidden(s_info_label, false);
    lv_obj_set_hidden(s_setup_qr, true);
    lv_obj_set_hidden(s_setup_qr_title, true);
    lv_obj_set_hidden(s_setup_qr_address, true);
    snprintf(text, sizeof(text),
             "Linea Micra\nSample state only\nWi-Fi %s\n"
             "HA API  not configured\nMachine  %s",
             state.wifi_connected ? "online" : "offline",
             controller_status_text(state.status));
    lv_label_set_text(s_info_label, text);
  }
}
