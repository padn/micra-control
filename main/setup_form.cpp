#include "setup_form.h"

#include <cstring>

namespace {

bool append_decoded(char value, char *output, size_t capacity, size_t *length) {
  if (value == '\0' || static_cast<unsigned char>(value) < 0x20 ||
      *length + 1 >= capacity) {
    return false;
  }
  output[(*length)++] = value;
  output[*length] = '\0';
  return true;
}

int hex_value(char value) {
  if (value >= '0' && value <= '9') return value - '0';
  if (value >= 'a' && value <= 'f') return value - 'a' + 10;
  if (value >= 'A' && value <= 'F') return value - 'A' + 10;
  return -1;
}

bool decode_component(const char *input, size_t input_length, char *output,
                      size_t capacity) {
  size_t output_length = 0;
  output[0] = '\0';
  for (size_t i = 0; i < input_length; ++i) {
    char value = input[i];
    if (value == '+') {
      value = ' ';
    } else if (value == '%') {
      if (i + 2 >= input_length) return false;
      const int high = hex_value(input[i + 1]);
      const int low = hex_value(input[i + 2]);
      if (high < 0 || low < 0) return false;
      value = static_cast<char>((high << 4) | low);
      i += 2;
    }
    if (!append_decoded(value, output, capacity, &output_length)) {
      return false;
    }
  }
  return true;
}

bool copy_field(char *destination, size_t capacity, const char *value) {
  const size_t length = std::strlen(value);
  if (length >= capacity) return false;
  std::memcpy(destination, value, length + 1);
  return true;
}

bool apply_form_field(DeviceSettings *settings, const char *key,
                      const char *value) {
  if (std::strcmp(key, "wifi_ssid") == 0) {
    return value[0] == '\0' || copy_field(settings->wifi_ssid,
                                           sizeof(settings->wifi_ssid), value);
  }
  if (std::strcmp(key, "wifi_password") == 0) {
    return value[0] == '\0' || copy_field(settings->wifi_password,
                                           sizeof(settings->wifi_password), value);
  }
  if (std::strcmp(key, "ha_url") == 0) {
    return value[0] == '\0' || copy_field(settings->home_assistant_url,
                                           sizeof(settings->home_assistant_url), value);
  }
  if (std::strcmp(key, "ha_token") == 0) {
    return value[0] == '\0' || copy_field(settings->home_assistant_token,
                                           sizeof(settings->home_assistant_token), value);
  }
  if (std::strcmp(key, "ha_power_entity") == 0) {
    return value[0] == '\0' || copy_field(settings->ha_power_entity,
                                           sizeof(settings->ha_power_entity), value);
  }
  if (std::strcmp(key, "ha_coffee_target_entity") == 0) {
    return value[0] == '\0' || copy_field(settings->ha_coffee_target_entity,
                                           sizeof(settings->ha_coffee_target_entity), value);
  }
  if (std::strcmp(key, "ha_steam_boiler_entity") == 0) {
    return value[0] == '\0' || copy_field(settings->ha_steam_boiler_entity,
                                           sizeof(settings->ha_steam_boiler_entity), value);
  }
  if (std::strcmp(key, "ha_steam_level_entity") == 0) {
    return value[0] == '\0' || copy_field(settings->ha_steam_level_entity,
                                           sizeof(settings->ha_steam_level_entity), value);
  }
  if (std::strcmp(key, "ha_brewing_entity") == 0) {
    return value[0] == '\0' || copy_field(settings->ha_brewing_entity,
                                           sizeof(settings->ha_brewing_entity), value);
  }
  if (std::strcmp(key, "ha_brew_start_entity") == 0) {
    return value[0] == '\0' || copy_field(settings->ha_brew_start_entity,
                                           sizeof(settings->ha_brew_start_entity), value);
  }
  if (std::strcmp(key, "ha_ready_time_entity") == 0) {
    return value[0] == '\0' || copy_field(settings->ha_ready_time_entity,
                                           sizeof(settings->ha_ready_time_entity), value);
  }
  if (std::strcmp(key, "ha_tank_entity") == 0) {
    return value[0] == '\0' || copy_field(settings->ha_tank_entity,
                                           sizeof(settings->ha_tank_entity), value);
  }
  if (std::strcmp(key, "ha_backflush_entity") == 0) {
    return value[0] == '\0' || copy_field(settings->ha_backflush_entity,
                                           sizeof(settings->ha_backflush_entity), value);
  }
  if (std::strcmp(key, "ha_backflush_button_entity") == 0) {
    return value[0] == '\0' || copy_field(settings->ha_backflush_button_entity,
                                           sizeof(settings->ha_backflush_button_entity), value);
  }
  return true;
}

}  // namespace

bool setup_form_parse(const char *body, DeviceSettings *settings) {
  if (body == nullptr || settings == nullptr) return false;
  size_t position = 0;
  while (body[position] != '\0') {
    const char *pair_end = std::strchr(body + position, '&');
    const size_t pair_length = pair_end == nullptr
                                   ? std::strlen(body + position)
                                   : static_cast<size_t>(pair_end - (body + position));
    const char *separator = static_cast<const char *>(
        std::memchr(body + position, '=', pair_length));
    if (separator == nullptr) return false;

    char key[32];
    char value[513];
    if (!decode_component(body + position,
                          static_cast<size_t>(separator - (body + position)),
                          key, sizeof(key)) ||
        !decode_component(separator + 1,
                          pair_length - static_cast<size_t>(
                              separator + 1 - (body + position)),
                          value, sizeof(value)) ||
        !apply_form_field(settings, key, value)) {
      return false;
    }
    if (pair_end == nullptr) break;
    position = static_cast<size_t>(pair_end - body) + 1;
  }
  return true;
}
