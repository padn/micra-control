#include "ha_client.h"

#include <algorithm>
#include <atomic>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

#include "cJSON.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_websocket_client.h"
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"

namespace {

constexpr char kTag[] = "ha_client";
constexpr size_t kMaxMessageLength = 8192;
constexpr int64_t kClockReadyEpoch = 1700000000;
constexpr size_t kMaxPendingCommands = 16;

struct PendingCommand {
  uint32_t id;
  uint32_t token;
  bool active;
};

struct ClientContext {
  const DeviceSettings *settings;
  QueueHandle_t snapshot_queue;
  esp_websocket_client_handle_t client;
  char uri[256];
  char rx_buffer[kMaxMessageLength + 1];
  size_t rx_expected;
  size_t rx_frame_received;
  size_t rx_message_length;
  bool rx_is_text;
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
  bool subscription_ready;
  uint32_t subscription_id;
  HaMachineSnapshot latest_snapshot;
};

ClientContext s_context{};
std::atomic<bool> s_wifi_connected{false};
std::atomic<bool> s_authenticated{false};
std::atomic<bool> s_ha_ready{false};
std::atomic<uint32_t> s_next_message_id{1};
portMUX_TYPE s_snapshot_mux = portMUX_INITIALIZER_UNLOCKED;
portMUX_TYPE s_pending_command_mux = portMUX_INITIALIZER_UNLOCKED;
PendingCommand s_pending_commands[kMaxPendingCommands];

HaMachineSnapshot latest_snapshot() {
  HaMachineSnapshot snapshot;
  portENTER_CRITICAL(&s_snapshot_mux);
  snapshot = s_context.latest_snapshot;
  portEXIT_CRITICAL(&s_snapshot_mux);
  return snapshot;
}

void publish_snapshot(const HaMachineSnapshot &snapshot) {
  HaMachineSnapshot published = snapshot;
  published.wifi_connected = s_wifi_connected.load();
  published.connected = published.connected && published.wifi_connected;
  portENTER_CRITICAL(&s_snapshot_mux);
  s_context.latest_snapshot = published;
  portEXIT_CRITICAL(&s_snapshot_mux);
  if (s_context.snapshot_queue != nullptr) {
    xQueueOverwrite(s_context.snapshot_queue, &published);
  }
}

void set_snapshot_error(const char *message) {
  HaMachineSnapshot snapshot = latest_snapshot();
  std::snprintf(snapshot.error, sizeof(snapshot.error), "%s",
                message == nullptr ? "" : message);
  publish_snapshot(snapshot);
}

void set_command_error(const char *message, uint32_t command_token) {
  HaMachineSnapshot snapshot = latest_snapshot();
  ++snapshot.command_error_sequence;
  snapshot.command_error_tokens[snapshot.command_error_sequence % 16] =
      command_token;
  std::snprintf(snapshot.error, sizeof(snapshot.error), "%s",
                message == nullptr ? "" : message);
  publish_snapshot(snapshot);
}

void set_command_success(uint32_t command_token) {
  HaMachineSnapshot snapshot = latest_snapshot();
  ++snapshot.command_success_sequence;
  snapshot.command_success_tokens[snapshot.command_success_sequence % 16] =
      command_token;
  snapshot.error[0] = '\0';
  publish_snapshot(snapshot);
}

bool remember_pending_command(uint32_t id, uint32_t token) {
  bool stored = false;
  portENTER_CRITICAL(&s_pending_command_mux);
  for (PendingCommand &pending : s_pending_commands) {
    if (!pending.active) {
      pending = {id, token, true};
      stored = true;
      break;
    }
  }
  portEXIT_CRITICAL(&s_pending_command_mux);
  return stored;
}

bool take_pending_command(uint32_t id, uint32_t *token) {
  bool found = false;
  portENTER_CRITICAL(&s_pending_command_mux);
  for (PendingCommand &pending : s_pending_commands) {
    if (pending.active && pending.id == id) {
      *token = pending.token;
      pending.active = false;
      found = true;
      break;
    }
  }
  portEXIT_CRITICAL(&s_pending_command_mux);
  return found;
}

void forget_pending_command(uint32_t id) {
  uint32_t ignored_token;
  take_pending_command(id, &ignored_token);
}

void clear_pending_commands() {
  portENTER_CRITICAL(&s_pending_command_mux);
  for (PendingCommand &pending : s_pending_commands) {
    pending.active = false;
  }
  portEXIT_CRITICAL(&s_pending_command_mux);
}

bool parse_switch_state(const char *state, bool *value) {
  if (std::strcmp(state, "on") == 0) {
    *value = true;
    return true;
  }
  if (std::strcmp(state, "off") == 0) {
    *value = false;
    return true;
  }
  return false;
}

bool parse_timestamp(const char *value, double *epoch) {
  int year, month, day, hour, minute, second;
  if (std::sscanf(value, "%d-%d-%dT%d:%d:%d",
                  &year, &month, &day, &hour, &minute, &second) != 6) {
    return false;
  }

  struct tm parsed {};
  parsed.tm_year = year - 1900;
  parsed.tm_mon = month - 1;
  parsed.tm_mday = day;
  parsed.tm_hour = hour;
  parsed.tm_min = minute;
  parsed.tm_sec = second;
  const time_t base = std::mktime(&parsed);
  if (base == static_cast<time_t>(-1)) {
    return false;
  }

  const char *zone = value + 19;
  double fractional = 0;
  if (*zone == '.') {
    char *end = nullptr;
    fractional = std::strtod(zone, &end);
    if (end == zone) return false;
    zone = end;
  }

  int offset_seconds = 0;
  if (*zone == '+' || *zone == '-') {
    const char sign = *zone++;
    int offset_hours, offset_minutes;
    if (std::sscanf(zone, "%d:%d", &offset_hours, &offset_minutes) != 2) {
      return false;
    }
    offset_seconds = (offset_hours * 60 + offset_minutes) * 60;
    if (sign == '-') offset_seconds = -offset_seconds;
  } else if (*zone != 'Z' && *zone != 'z' && *zone != '\0') {
    return false;
  }

  *epoch = static_cast<double>(base) - offset_seconds + fractional;
  return true;
}

bool send_text(const char *payload, size_t length) {
  if (s_context.client == nullptr ||
      !esp_websocket_client_is_connected(s_context.client) ||
      length > static_cast<size_t>(INT_MAX)) {
    return false;
  }
  const int sent = esp_websocket_client_send_text(
      s_context.client, payload, static_cast<int>(length), pdMS_TO_TICKS(5000));
  return sent >= 0 && static_cast<size_t>(sent) == length;
}

bool send_auth() {
  cJSON *message = cJSON_CreateObject();
  if (message == nullptr) return false;
  const bool created =
      cJSON_AddStringToObject(message, "type", "auth") != nullptr &&
      cJSON_AddStringToObject(message, "access_token",
                              s_context.settings->home_assistant_token) !=
          nullptr;
  char *payload = created ? cJSON_PrintUnformatted(message) : nullptr;
  cJSON_Delete(message);
  if (payload == nullptr) return false;

  const bool sent = send_text(payload, std::strlen(payload));
  cJSON_free(payload);
  return sent;
}

bool send_subscription() {
  const uint32_t id = s_next_message_id.fetch_add(1);
  char payload[512];
  const int length = std::snprintf(
      payload, sizeof(payload),
      "{\"id\":%u,\"type\":\"subscribe_entities\",\"entity_ids\":["
      "\"%s\",\"%s\",\"%s\",\"%s\",\"%s\",\"%s\",\"%s\",\"%s\","
      "\"%s\"]}",
      static_cast<unsigned int>(id), s_context.settings->ha_power_entity,
      s_context.settings->ha_coffee_target_entity,
      s_context.settings->ha_steam_boiler_entity,
      s_context.settings->ha_steam_level_entity,
      s_context.settings->ha_brewing_entity,
      s_context.settings->ha_brew_start_entity,
      s_context.settings->ha_ready_time_entity, s_context.settings->ha_tank_entity,
      s_context.settings->ha_backflush_entity);
  if (length < 0 || static_cast<size_t>(length) >= sizeof(payload)) {
    return false;
  }
  if (!send_text(payload, static_cast<size_t>(length))) {
    return false;
  }
  s_context.subscription_id = id;
  s_context.subscription_ready = false;
  return true;
}

void refresh_connection_and_status(HaMachineSnapshot *snapshot) {
  const bool states_ready =
      s_context.power_seen && s_context.coffee_target_seen &&
      s_context.steam_boiler_seen && s_context.steam_level_seen;
  const bool was_connected = snapshot->connected;
  snapshot->wifi_connected = s_wifi_connected.load();
  const bool session_ready = s_authenticated.load() &&
                             s_context.subscription_ready && states_ready;
  snapshot->connected = snapshot->wifi_connected && session_ready;
  s_ha_ready.store(session_ready);

  if (!session_ready) {
    snapshot->status = ControllerStatus::Offline;
    snapshot->ready_at_ms = 0;
    return;
  }
  if (snapshot->connected && !was_connected) {
    snapshot->error[0] = '\0';
    ESP_LOGI(kTag, "Home Assistant state synchronized");
  }

  if (s_context.brewing_seen && s_context.brewing) {
    snapshot->status = ControllerStatus::Brewing;
    snapshot->ready_at_ms = 0;
    if (s_context.brew_start_seen &&
        std::time(nullptr) > kClockReadyEpoch) {
      const double now_epoch = static_cast<double>(std::time(nullptr));
      snapshot->brew_seconds = static_cast<float>(
          std::max(0.0, now_epoch - s_context.brew_start_epoch));
    }
    return;
  }

  snapshot->brew_seconds = 0.0f;
  if (!snapshot->power_on) {
    snapshot->status = ControllerStatus::Standby;
    snapshot->ready_at_ms = 0;
    return;
  }

  const time_t current_time = std::time(nullptr);
  if (s_context.ready_time_seen && current_time > kClockReadyEpoch &&
      s_context.ready_epoch > static_cast<double>(current_time)) {
    const int64_t remaining_ms = static_cast<int64_t>(
        (s_context.ready_epoch - static_cast<double>(current_time)) * 1000.0);
    snapshot->status = ControllerStatus::Heating;
    snapshot->ready_at_ms = esp_timer_get_time() / 1000 + remaining_ms;
  } else {
    snapshot->status = ControllerStatus::Ready;
    snapshot->ready_at_ms = 0;
  }
}

bool apply_entity_state(const char *entity_id, const char *state,
                        HaMachineSnapshot *snapshot) {
  if (std::strcmp(entity_id, s_context.settings->ha_power_entity) == 0) {
    if (!parse_switch_state(state, &snapshot->power_on)) {
      s_context.power_seen = false;
      std::snprintf(snapshot->error, sizeof(snapshot->error),
                    "HA power state unavailable");
      return true;
    }
    s_context.power_seen = true;
  } else if (std::strcmp(entity_id,
                         s_context.settings->ha_coffee_target_entity) == 0) {
    char *end = nullptr;
    const float value = std::strtof(state, &end);
    if (end == state || *end != '\0' || !std::isfinite(value) ||
        value < 85.0f || value > 100.0f) {
      s_context.coffee_target_seen = false;
      std::snprintf(snapshot->error, sizeof(snapshot->error),
                    "HA coffee target invalid");
      return true;
    }
    snapshot->coffee_target_c = value;
    s_context.coffee_target_seen = true;
  } else if (std::strcmp(entity_id,
                         s_context.settings->ha_steam_boiler_entity) == 0) {
    if (!parse_switch_state(state, &snapshot->steam_on)) {
      s_context.steam_boiler_seen = false;
      std::snprintf(snapshot->error, sizeof(snapshot->error),
                    "HA steam state unavailable");
      return true;
    }
    s_context.steam_boiler_seen = true;
  } else if (std::strcmp(entity_id,
                         s_context.settings->ha_steam_level_entity) == 0) {
    char *end = nullptr;
    const long level = std::strtol(state, &end, 10);
    if (end == state || *end != '\0' || level < 1 || level > 3) {
      s_context.steam_level_seen = false;
      std::snprintf(snapshot->error, sizeof(snapshot->error),
                    "HA steam level invalid");
      return true;
    }
    snapshot->steam_level = static_cast<int>(level);
    s_context.steam_level_seen = true;
  } else if (std::strcmp(entity_id, s_context.settings->ha_brewing_entity) == 0) {
    s_context.brewing_seen = parse_switch_state(state, &s_context.brewing);
    if (!s_context.brewing_seen) s_context.brewing = false;
  } else if (std::strcmp(entity_id,
                         s_context.settings->ha_brew_start_entity) == 0) {
    s_context.brew_start_seen =
        parse_timestamp(state, &s_context.brew_start_epoch);
  } else if (std::strcmp(entity_id,
                         s_context.settings->ha_ready_time_entity) == 0) {
    s_context.ready_time_seen = parse_timestamp(state, &s_context.ready_epoch);
  } else if (std::strcmp(entity_id, s_context.settings->ha_tank_entity) == 0) {
    parse_switch_state(state, &snapshot->water_tank_empty);
  } else if (std::strcmp(entity_id,
                         s_context.settings->ha_backflush_entity) == 0) {
    parse_switch_state(state, &snapshot->backflush_active);
  } else {
    return false;
  }
  return true;
}

bool apply_entity_map(const cJSON *map, bool changed,
                      HaMachineSnapshot *snapshot) {
  if (!cJSON_IsObject(map)) return false;
  bool updated = false;
  for (const cJSON *entry = map->child; entry != nullptr; entry = entry->next) {
    if (entry->string == nullptr || !cJSON_IsObject(entry)) continue;
    const cJSON *state = cJSON_GetObjectItemCaseSensitive(entry, "s");
    if (changed && state == nullptr) {
      const cJSON *added = cJSON_GetObjectItemCaseSensitive(entry, "+");
      state = cJSON_GetObjectItemCaseSensitive(added, "s");
    }
    if (!cJSON_IsString(state) || state->valuestring == nullptr) continue;
    updated |= apply_entity_state(entry->string, state->valuestring, snapshot);
  }
  return updated;
}

void handle_server_message(const char *payload, size_t length) {
  cJSON *message = cJSON_ParseWithLength(payload, length);
  if (message == nullptr) {
    set_snapshot_error("HA invalid WebSocket response");
    return;
  }

  const cJSON *type_item = cJSON_GetObjectItemCaseSensitive(message, "type");
  const char *type =
      cJSON_IsString(type_item) ? type_item->valuestring : nullptr;
  if (type == nullptr) {
    cJSON_Delete(message);
    set_snapshot_error("HA response missing type");
    return;
  }

  if (std::strcmp(type, "auth_required") == 0) {
    if (!send_auth()) {
      ESP_LOGW(kTag, "Failed to send WebSocket authentication");
      set_snapshot_error("HA authentication send failed");
    }
  } else if (std::strcmp(type, "auth_ok") == 0) {
    s_authenticated.store(true);
    ESP_LOGI(kTag, "Home Assistant authenticated");
    set_snapshot_error("HA loading entities");
    if (!send_subscription()) {
      ESP_LOGW(kTag, "Failed to subscribe to Home Assistant entities");
      set_snapshot_error("HA subscription send failed");
    }
  } else if (std::strcmp(type, "auth_invalid") == 0) {
    s_authenticated.store(false);
    s_ha_ready.store(false);
    set_snapshot_error("HA authentication failed");
  } else if (std::strcmp(type, "result") == 0) {
    const cJSON *id_item = cJSON_GetObjectItemCaseSensitive(message, "id");
    const cJSON *success_item =
        cJSON_GetObjectItemCaseSensitive(message, "success");
    const uint32_t id = cJSON_IsNumber(id_item)
                            ? static_cast<uint32_t>(id_item->valuedouble)
                            : 0;
    const bool success = cJSON_IsTrue(success_item);
    if (id == s_context.subscription_id) {
      if (success) {
        s_context.subscription_ready = true;
        ESP_LOGI(kTag, "Home Assistant entity subscription active");
        HaMachineSnapshot snapshot = latest_snapshot();
        refresh_connection_and_status(&snapshot);
        publish_snapshot(snapshot);
      } else {
        s_context.subscription_ready = false;
        const cJSON *error = cJSON_GetObjectItemCaseSensitive(message, "error");
        const cJSON *description =
            cJSON_GetObjectItemCaseSensitive(error, "message");
        const char *text =
            cJSON_IsString(description) ? description->valuestring : nullptr;
        char formatted[sizeof(s_context.latest_snapshot.error)];
        std::snprintf(formatted, sizeof(formatted), "HA subscribe: %.30s",
                      text == nullptr ? "failed" : text);
        s_ha_ready.store(false);
        set_snapshot_error(formatted);
      }
    } else {
      uint32_t command_token = 0;
      if (take_pending_command(id, &command_token)) {
        if (success) {
          set_command_success(command_token);
        } else {
          const cJSON *error =
              cJSON_GetObjectItemCaseSensitive(message, "error");
          const cJSON *description =
              cJSON_GetObjectItemCaseSensitive(error, "message");
          const char *text =
              cJSON_IsString(description) ? description->valuestring : nullptr;
          char formatted[sizeof(s_context.latest_snapshot.error)];
          std::snprintf(formatted, sizeof(formatted), "HA command: %.32s",
                        text == nullptr ? "failed" : text);
          set_command_error(formatted, command_token);
        }
      }
    }
  } else if (std::strcmp(type, "event") == 0) {
    const cJSON *id_item = cJSON_GetObjectItemCaseSensitive(message, "id");
    const uint32_t id = cJSON_IsNumber(id_item)
                            ? static_cast<uint32_t>(id_item->valuedouble)
                            : 0;
    if (id == s_context.subscription_id) {
      const cJSON *event = cJSON_GetObjectItemCaseSensitive(message, "event");
      HaMachineSnapshot snapshot = latest_snapshot();
      const bool updated =
          apply_entity_map(cJSON_GetObjectItemCaseSensitive(event, "a"), false,
                           &snapshot) |
          apply_entity_map(cJSON_GetObjectItemCaseSensitive(event, "c"), true,
                           &snapshot);
      if (updated) {
        refresh_connection_and_status(&snapshot);
        publish_snapshot(snapshot);
      }
    }
  }

  cJSON_Delete(message);
}

void reset_session_state(const char *message) {
  s_authenticated.store(false);
  s_ha_ready.store(false);
  clear_pending_commands();
  s_context.power_seen = false;
  s_context.coffee_target_seen = false;
  s_context.steam_boiler_seen = false;
  s_context.steam_level_seen = false;
  s_context.brewing_seen = false;
  s_context.brew_start_seen = false;
  s_context.ready_time_seen = false;
  s_context.subscription_ready = false;
  s_context.subscription_id = 0;

  HaMachineSnapshot snapshot = latest_snapshot();
  snapshot.connected = false;
  snapshot.status = ControllerStatus::Offline;
  snapshot.ready_at_ms = 0;
  snapshot.wifi_connected = s_wifi_connected.load();
  std::snprintf(snapshot.error, sizeof(snapshot.error), "%s", message);
  publish_snapshot(snapshot);
}

void websocket_event_handler(void *handler_args, esp_event_base_t,
                             int32_t event_id, void *event_data) {
  auto *context = static_cast<ClientContext *>(handler_args);
  auto *event = static_cast<esp_websocket_event_data_t *>(event_data);
  if (context == nullptr || event == nullptr) return;

  if (event_id == WEBSOCKET_EVENT_CONNECTED) {
    context->rx_expected = 0;
    context->rx_frame_received = 0;
    context->rx_message_length = 0;
    context->rx_is_text = false;
    reset_session_state("HA authenticating");
    ESP_LOGI(kTag, "Home Assistant WebSocket connected");
  } else if (event_id == WEBSOCKET_EVENT_DISCONNECTED ||
             event_id == WEBSOCKET_EVENT_CLOSED) {
    context->rx_expected = 0;
    context->rx_frame_received = 0;
    context->rx_message_length = 0;
    context->rx_is_text = false;
    reset_session_state("HA WebSocket disconnected");
    ESP_LOGW(kTag, "Home Assistant WebSocket disconnected");
  } else if (event_id == WEBSOCKET_EVENT_ERROR) {
    ESP_LOGW(kTag, "Home Assistant WebSocket transport error (%d, %s)",
             event->error_handle.error_type,
             esp_err_to_name(event->error_handle.esp_tls_last_esp_err));
  } else if (event_id == WEBSOCKET_EVENT_DATA) {
    if (event->payload_len <= 0 || event->data_ptr == nullptr) {
      return;
    }
    const size_t offset = static_cast<size_t>(event->payload_offset);
    const size_t part_length = static_cast<size_t>(event->data_len);
    const size_t frame_length = static_cast<size_t>(event->payload_len);
    if (offset > frame_length || part_length > frame_length - offset) {
      context->rx_expected = 0;
      context->rx_frame_received = 0;
      context->rx_message_length = 0;
      context->rx_is_text = false;
      set_snapshot_error("HA fragmented response invalid");
      return;
    }
    if (offset == 0) {
      if (event->op_code == 0x1) {
        context->rx_message_length = 0;
        context->rx_is_text = true;
      } else if (event->op_code != 0x0 || !context->rx_is_text) {
        context->rx_expected = 0;
        context->rx_frame_received = 0;
        context->rx_message_length = 0;
        context->rx_is_text = false;
        return;
      }
      context->rx_expected = frame_length;
      context->rx_frame_received = 0;
    } else if (!context->rx_is_text ||
               context->rx_expected != frame_length) {
      context->rx_expected = 0;
      context->rx_frame_received = 0;
      context->rx_message_length = 0;
      context->rx_is_text = false;
      set_snapshot_error("HA fragmented response invalid");
      return;
    }
    if (context->rx_message_length > kMaxMessageLength ||
        part_length > kMaxMessageLength - context->rx_message_length) {
      context->rx_expected = 0;
      context->rx_frame_received = 0;
      context->rx_message_length = 0;
      context->rx_is_text = false;
      set_snapshot_error("HA WebSocket message too large");
      return;
    }
    std::memcpy(context->rx_buffer + context->rx_message_length,
                event->data_ptr, part_length);
    context->rx_message_length += part_length;
    context->rx_frame_received += part_length;
    if (context->rx_frame_received > context->rx_expected) {
      context->rx_expected = 0;
      context->rx_frame_received = 0;
      context->rx_message_length = 0;
      context->rx_is_text = false;
      set_snapshot_error("HA fragmented response invalid");
      return;
    }
    if (context->rx_frame_received == context->rx_expected) {
      context->rx_expected = 0;
      context->rx_frame_received = 0;
      if (event->fin) {
        context->rx_buffer[context->rx_message_length] = '\0';
        handle_server_message(context->rx_buffer, context->rx_message_length);
        context->rx_message_length = 0;
        context->rx_is_text = false;
      }
    }
  }
}

void report_send_error(const char *message, uint32_t command_token) {
  set_command_error(message, command_token);
}

}  // namespace

esp_err_t ha_client_start(const DeviceSettings *settings,
                          QueueHandle_t snapshot_queue) {
  if (settings == nullptr || snapshot_queue == nullptr ||
      settings->home_assistant_url[0] == '\0' ||
      settings->home_assistant_token[0] == '\0' ||
      !device_settings_entities_configured(settings) ||
      std::strncmp(settings->home_assistant_url, "http://", 7) != 0) {
    return ESP_ERR_INVALID_ARG;
  }
  if (s_context.client != nullptr) return ESP_ERR_INVALID_STATE;

  s_context = {};
  clear_pending_commands();
  s_context.settings = settings;
  s_context.snapshot_queue = snapshot_queue;
  s_context.latest_snapshot.status = ControllerStatus::Offline;
  s_context.latest_snapshot.coffee_target_c = 93.0f;
  s_context.latest_snapshot.steam_level = 2;
  s_context.latest_snapshot.wifi_connected = s_wifi_connected.load();
  publish_snapshot(s_context.latest_snapshot);

  char base_url[sizeof(settings->home_assistant_url)];
  std::snprintf(base_url, sizeof(base_url), "%s",
                settings->home_assistant_url + 7);
  size_t base_length = std::strlen(base_url);
  while (base_length > 0 && base_url[base_length - 1] == '/') {
    base_url[--base_length] = '\0';
  }
  const int uri_length =
      std::snprintf(s_context.uri, sizeof(s_context.uri),
                    "ws://%s/api/websocket", base_url);
  if (uri_length < 0 ||
      static_cast<size_t>(uri_length) >= sizeof(s_context.uri)) {
    return ESP_ERR_INVALID_SIZE;
  }

  s_authenticated.store(false);
  s_ha_ready.store(false);
  s_next_message_id.store(1);

  esp_websocket_client_config_t config{};
  config.uri = s_context.uri;
  config.task_stack = 8192;
  config.buffer_size = 4096;
  config.network_timeout_ms = 10000;
  config.reconnect_timeout_ms = 5000;
  config.ping_interval_sec = 25;
  config.pingpong_timeout_sec = 10;
  config.enable_close_reconnect = true;
  config.task_core_id_set = true;
  config.task_core_id = 1;

  s_context.client = esp_websocket_client_init(&config);
  if (s_context.client == nullptr) {
    return ESP_ERR_NO_MEM;
  }
  esp_err_t error = esp_websocket_register_events(
      s_context.client, WEBSOCKET_EVENT_ANY, websocket_event_handler,
      &s_context);
  if (error == ESP_OK) {
    error = esp_websocket_client_start(s_context.client);
  }
  if (error != ESP_OK) {
    ESP_LOGE(kTag, "Unable to start WebSocket client: %s",
             esp_err_to_name(error));
    esp_websocket_client_destroy(s_context.client);
    s_context.client = nullptr;
    return error;
  }

  return ESP_OK;
}

void ha_client_set_wifi_connected(bool connected) {
  s_wifi_connected.store(connected);
  HaMachineSnapshot snapshot = latest_snapshot();
  snapshot.wifi_connected = connected;
  if (!connected) {
    snapshot.connected = false;
    std::snprintf(snapshot.error, sizeof(snapshot.error), "Wi-Fi disconnected");
  } else {
    snapshot.connected = s_ha_ready.load();
    if (snapshot.connected &&
        std::strcmp(snapshot.error, "Wi-Fi disconnected") == 0) {
      snapshot.error[0] = '\0';
    }
  }
  publish_snapshot(snapshot);
}

bool ha_client_is_connected() {
  return s_wifi_connected.load() && s_ha_ready.load();
}

esp_err_t ha_client_send_command(HaCommandType command, float value,
                                 uint32_t command_token) {
  if (!ha_client_is_connected()) return ESP_ERR_INVALID_STATE;

  char payload[384];
  int length = -1;
  const uint32_t id = s_next_message_id.fetch_add(1);
  switch (command) {
    case HaCommandType::Power:
      length = std::snprintf(
          payload, sizeof(payload),
          "{\"id\":%u,\"type\":\"call_service\",\"domain\":\"switch\","
          "\"service\":\"%s\",\"target\":{\"entity_id\":\"%s\"}}",
          static_cast<unsigned int>(id),
          value > 0.5f ? "turn_on" : "turn_off",
          s_context.settings->ha_power_entity);
      break;
    case HaCommandType::SteamBoiler:
      length = std::snprintf(
          payload, sizeof(payload),
          "{\"id\":%u,\"type\":\"call_service\",\"domain\":\"switch\","
          "\"service\":\"%s\",\"target\":{\"entity_id\":\"%s\"}}",
          static_cast<unsigned int>(id),
          value > 0.5f ? "turn_on" : "turn_off",
          s_context.settings->ha_steam_boiler_entity);
      break;
    case HaCommandType::CoffeeTarget:
      if (!std::isfinite(value) || value < 85.0f || value > 100.0f) {
        return ESP_ERR_INVALID_ARG;
      }
      length = std::snprintf(
          payload, sizeof(payload),
          "{\"id\":%u,\"type\":\"call_service\",\"domain\":\"number\","
          "\"service\":\"set_value\",\"service_data\":{\"value\":%.1f},"
          "\"target\":{\"entity_id\":\"%s\"}}",
          static_cast<unsigned int>(id), static_cast<double>(value),
          s_context.settings->ha_coffee_target_entity);
      break;
    case HaCommandType::SteamLevel:
      if (value < 1.0f || value > 3.0f ||
          std::floor(value) != value) {
        return ESP_ERR_INVALID_ARG;
      }
      length = std::snprintf(
          payload, sizeof(payload),
          "{\"id\":%u,\"type\":\"call_service\",\"domain\":\"select\","
          "\"service\":\"select_option\",\"service_data\":{\"option\":"
          "\"%d\"},\"target\":{\"entity_id\":\"%s\"}}",
          static_cast<unsigned int>(id), static_cast<int>(value),
          s_context.settings->ha_steam_level_entity);
      break;
    case HaCommandType::StartBackflush:
      length = std::snprintf(
          payload, sizeof(payload),
          "{\"id\":%u,\"type\":\"call_service\",\"domain\":\"button\","
          "\"service\":\"press\",\"target\":{\"entity_id\":"
          "\"%s\"}}",
          static_cast<unsigned int>(id),
          s_context.settings->ha_backflush_button_entity);
      break;
  }

  if (length < 0 || static_cast<size_t>(length) >= sizeof(payload)) {
    return ESP_ERR_INVALID_ARG;
  }
  if (!remember_pending_command(id, command_token)) {
    report_send_error("HA command tracking full", command_token);
    return ESP_ERR_NO_MEM;
  }
  if (!send_text(payload, static_cast<size_t>(length))) {
    forget_pending_command(id);
    report_send_error("HA command send failed", command_token);
    return ESP_FAIL;
  }
  return ESP_OK;
}
