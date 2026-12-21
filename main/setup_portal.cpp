#include "setup_portal.h"

#include <cstdio>
#include <cstring>

#include "esp_check.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_random.h"
#include "esp_wifi.h"
#include "bootloader_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "setup_form.h"

namespace {

constexpr char kTag[] = "setup_portal";
constexpr char kApPasswordAlphabet[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
constexpr size_t kApPasswordLength = 12;
constexpr size_t kFormBodyCapacity = 4096;
constexpr size_t kEscapedValueCapacity = 6 * 129 + 1;
constexpr char kFormStartHtml[] =
    "<!doctype html><html lang=\"en\"><meta name=\"viewport\" "
    "content=\"width=device-width,initial-scale=1\"><title>Pacamara setup</title>"
    "<style>body{font:16px system-ui;max-width:34rem;margin:2rem auto;padding:0 1rem}"
    "label{display:block;margin:1rem 0 .25rem}input{box-sizing:border-box;width:100%;"
    "padding:.7rem}button{margin-top:1.5rem;padding:.8rem 1.2rem}</style>"
    "<h1>Pacamara setup</h1><p>Enter your Wi-Fi and Home Assistant settings. "
    "Password and token fields are not prefilled; leave them blank to keep saved values. "
    "Clearing any other field removes its value. Changing the Home Assistant URL "
    "requires entering the token again.</p>"
    "<p>Use an http:// Home Assistant URL. Settings are stored in device "
    "flash without encryption.</p>"
    "<form method=\"post\" action=\"/save\">";
constexpr char kSecretFieldsHtml[] =
    "<label>Wi-Fi password</label><input name=\"wifi_password\" type=\"password\" "
    "maxlength=\"64\" autocomplete=\"new-password\" "
    "placeholder=\"Leave blank to keep saved password\">"
    "<label><input name=\"clear_wifi_password\" type=\"checkbox\" value=\"1\" style=\"width:auto\"> Remove saved Wi-Fi password (open network)</label>"
    "<label>Long-lived access token</label><input name=\"ha_token\" type=\"password\" "
    "maxlength=\"512\" autocomplete=\"new-password\" "
    "placeholder=\"Leave blank to keep saved token\">"
    "<label><input name=\"clear_ha_token\" type=\"checkbox\" value=\"1\" style=\"width:auto\"> Remove saved token</label>";
constexpr char kEntityFieldsHeading[] = "<h2>Home Assistant entity IDs</h2>";
constexpr char kFormEndHtml[] =
    "<button type=\"submit\">Save and restart</button></form></html>";
constexpr char kSavedHtml[] =
    "<!doctype html><meta name=\"viewport\" content=\"width=device-width\">"
    "<title>Settings saved</title><h1>Settings saved</h1>"
    "<p>The panel is restarting. Reconnect to your home Wi-Fi after it starts.</p>";

DeviceSettings s_current_settings{};
httpd_handle_t s_server;

esp_err_t send_html_chunk(httpd_req_t *request, const char *content) {
  return httpd_resp_send_chunk(request, content, HTTPD_RESP_USE_STRLEN);
}

esp_err_t send_escaped_attribute_value(httpd_req_t *request,
                                      const char *value) {
  char escaped[kEscapedValueCapacity];
  size_t length = 0;
  for (const char *character = value; *character != '\0'; ++character) {
    const char *replacement = nullptr;
    switch (*character) {
      case '&':
        replacement = "&amp;";
        break;
      case '<':
        replacement = "&lt;";
        break;
      case '>':
        replacement = "&gt;";
        break;
      case '"':
        replacement = "&quot;";
        break;
      case '\'':
        replacement = "&#39;";
        break;
      default:
        break;
    }

    if (replacement != nullptr) {
      const size_t replacement_length = std::strlen(replacement);
      if (length + replacement_length >= sizeof(escaped)) {
        return ESP_ERR_INVALID_SIZE;
      }
      std::memcpy(escaped + length, replacement, replacement_length);
      length += replacement_length;
    } else {
      if (length + 1 >= sizeof(escaped)) {
        return ESP_ERR_INVALID_SIZE;
      }
      escaped[length++] = *character;
    }
  }
  escaped[length] = '\0';
  if (length == 0) return ESP_OK;
  return send_html_chunk(request, escaped);
}

esp_err_t send_prefilled_input(httpd_req_t *request, const char *label,
                               const char *name, const char *attributes,
                               const char *value) {
  char markup[256];
  const int length = std::snprintf(
      markup, sizeof(markup), "<label>%s</label><input name=\"%s\" %s value=\"",
      label, name, attributes);
  if (length < 0 || static_cast<size_t>(length) >= sizeof(markup)) {
    return ESP_ERR_INVALID_SIZE;
  }

  esp_err_t error = send_html_chunk(request, markup);
  if (error != ESP_OK) return error;
  error = send_escaped_attribute_value(request, value);
  if (error != ESP_OK) return error;
  return send_html_chunk(request, "\">");
}

esp_err_t root_handler(httpd_req_t *request) {
  httpd_resp_set_type(request, "text/html; charset=utf-8");
  httpd_resp_set_hdr(request, "Cache-Control", "no-store");
  esp_err_t error = send_html_chunk(request, kFormStartHtml);
  if (error != ESP_OK) return error;
  error = send_prefilled_input(request, "Wi-Fi network", "wifi_ssid",
                               "maxlength=\"32\" required autocomplete=\"off\"",
                               s_current_settings.wifi_ssid);
  if (error != ESP_OK) return error;
  error = send_html_chunk(request, kSecretFieldsHtml);
  if (error != ESP_OK) return error;
  error = send_prefilled_input(
      request, "Home Assistant URL (http://)", "ha_url",
      "type=\"url\" placeholder=\"http://homeassistant.local:8123\" "
      "maxlength=\"128\"",
      s_current_settings.home_assistant_url);
  if (error != ESP_OK) return error;
  error = send_html_chunk(request, kEntityFieldsHeading);
  if (error != ESP_OK) return error;

  struct EntityField {
    const char *label;
    const char *name;
    const char *value;
  };
  const EntityField fields[] = {
      {"Machine power switch", "ha_power_entity",
       s_current_settings.ha_power_entity},
      {"Coffee target number", "ha_coffee_target_entity",
       s_current_settings.ha_coffee_target_entity},
      {"Steam boiler switch", "ha_steam_boiler_entity",
       s_current_settings.ha_steam_boiler_entity},
      {"Steam level selector", "ha_steam_level_entity",
       s_current_settings.ha_steam_level_entity},
      {"Brewing sensor", "ha_brewing_entity",
       s_current_settings.ha_brewing_entity},
      {"Brew start time", "ha_brew_start_entity",
       s_current_settings.ha_brew_start_entity},
      {"Boiler ready time", "ha_ready_time_entity",
       s_current_settings.ha_ready_time_entity},
      {"Water tank sensor", "ha_tank_entity", s_current_settings.ha_tank_entity},
      {"Backflush status sensor", "ha_backflush_entity",
       s_current_settings.ha_backflush_entity},
      {"Start backflush button", "ha_backflush_button_entity",
       s_current_settings.ha_backflush_button_entity},
  };
  for (const EntityField &field : fields) {
    error = send_prefilled_input(request, field.label, field.name,
                                 "maxlength=\"95\"", field.value);
    if (error != ESP_OK) return error;
  }

  error = send_html_chunk(request, kFormEndHtml);
  if (error != ESP_OK) return error;
  return httpd_resp_send_chunk(request, nullptr, 0);
}

esp_err_t save_handler(httpd_req_t *request) {
  if (request->content_len == 0 ||
      request->content_len >= static_cast<int>(kFormBodyCapacity)) {
    return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
                               "Invalid form size");
  }

  char body[kFormBodyCapacity];
  size_t received = 0;
  while (received < static_cast<size_t>(request->content_len)) {
    const int count = httpd_req_recv(request, body + received,
                                     request->content_len - received);
    if (count <= 0) {
      return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
                                 "Incomplete form");
    }
    received += static_cast<size_t>(count);
  }
  body[received] = '\0';

  DeviceSettings candidate = s_current_settings;
  if (!setup_form_parse(body, &candidate) ||
      device_settings_validate(&candidate) != ESP_OK) {
    return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
                               "Check the SSID, HA settings, and entity IDs. "
                               "Re-enter the token when changing the URL.");
  }

  esp_err_t error = device_settings_save(&candidate);
  if (error != ESP_OK) {
    return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                               "Could not save settings");
  }
  s_current_settings = candidate;
  httpd_resp_set_type(request, "text/html; charset=utf-8");
  httpd_resp_set_hdr(request, "Cache-Control", "no-store");
  error = httpd_resp_send(request, kSavedHtml, HTTPD_RESP_USE_STRLEN);
  if (error == ESP_OK) {
    vTaskDelay(pdMS_TO_TICKS(1200));
    esp_restart();
  }
  return error;
}

}  // namespace

esp_err_t setup_portal_start(const DeviceSettings *settings,
                             char *ssid, size_t ssid_capacity,
                             char *password, size_t password_capacity) {
  if (settings == nullptr || ssid == nullptr || password == nullptr ||
      ssid_capacity < 24 || password_capacity <= kApPasswordLength) {
    return ESP_ERR_INVALID_ARG;
  }

  s_current_settings = *settings;
  uint8_t mac[6] = {};
  ESP_RETURN_ON_ERROR(esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP), kTag, "read AP MAC");
  int ssid_length = std::snprintf(ssid, ssid_capacity,
                                  "Pacamara-Setup-%02X%02X", mac[4], mac[5]);
  if (ssid_length < 0 || static_cast<size_t>(ssid_length) >= ssid_capacity) {
    return ESP_ERR_INVALID_SIZE;
  }

  bootloader_random_enable();
  for (size_t i = 0; i < kApPasswordLength; ++i) {
    password[i] = kApPasswordAlphabet[
        esp_random() % (sizeof(kApPasswordAlphabet) - 1)];
  }
  bootloader_random_disable();
  password[kApPasswordLength] = '\0';

  ESP_RETURN_ON_ERROR(esp_netif_init(), kTag, "initialize network interface");
  ESP_RETURN_ON_ERROR(esp_event_loop_create_default(), kTag, "create event loop");
  if (esp_netif_create_default_wifi_ap() == nullptr) {
    return ESP_FAIL;
  }
  wifi_init_config_t wifi_config = WIFI_INIT_CONFIG_DEFAULT();
  ESP_RETURN_ON_ERROR(esp_wifi_init(&wifi_config), kTag, "initialize Wi-Fi");

  wifi_config_t ap_config{};
  std::memcpy(ap_config.ap.ssid, ssid, static_cast<size_t>(ssid_length));
  std::memcpy(ap_config.ap.password, password, kApPasswordLength);
  ap_config.ap.ssid_len = static_cast<uint8_t>(ssid_length);
  ap_config.ap.channel = 1;
  ap_config.ap.max_connection = 2;
  ap_config.ap.authmode = WIFI_AUTH_WPA2_PSK;
  ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_AP), kTag, "set AP mode");
  ESP_RETURN_ON_ERROR(esp_wifi_set_config(WIFI_IF_AP, &ap_config), kTag,
                      "configure setup AP");
  ESP_RETURN_ON_ERROR(esp_wifi_start(), kTag, "start setup AP");

  httpd_config_t server_config = HTTPD_DEFAULT_CONFIG();
  server_config.stack_size = 12288;
  server_config.max_uri_handlers = 4;
  ESP_RETURN_ON_ERROR(httpd_start(&s_server, &server_config), kTag,
                      "start setup web server");
  httpd_uri_t root_uri{};
  root_uri.uri = "/";
  root_uri.method = HTTP_GET;
  root_uri.handler = root_handler;
  root_uri.user_ctx = nullptr;
  httpd_uri_t save_uri{};
  save_uri.uri = "/save";
  save_uri.method = HTTP_POST;
  save_uri.handler = save_handler;
  save_uri.user_ctx = nullptr;
  ESP_RETURN_ON_ERROR(httpd_register_uri_handler(s_server, &root_uri), kTag,
                      "register setup page");
  ESP_RETURN_ON_ERROR(httpd_register_uri_handler(s_server, &save_uri), kTag,
                      "register settings endpoint");
  return ESP_OK;
}
