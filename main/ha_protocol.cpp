#include "ha_protocol.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

namespace {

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

}  // namespace

bool ha_protocol_parse_timestamp(const char *value, double *epoch) {
  if (value == nullptr || epoch == nullptr || std::strlen(value) < 19) {
    return false;
  }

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

bool ha_protocol_apply_entity_state(const DeviceSettings &settings,
                                    HaEntityTracker &tracker,
                                    HaMachineSnapshot &snapshot,
                                    const char *entity_id,
                                    const char *state) {
  if (entity_id == nullptr || state == nullptr) return false;

  if (std::strcmp(entity_id, settings.ha_power_entity) == 0) {
    if (!parse_switch_state(state, &snapshot.power_on)) {
      tracker.power_seen = false;
      std::snprintf(snapshot.error, sizeof(snapshot.error),
                    "HA power state unavailable");
      return true;
    }
    tracker.power_seen = true;
  } else if (std::strcmp(entity_id, settings.ha_coffee_target_entity) == 0) {
    char *end = nullptr;
    const float value = std::strtof(state, &end);
    if (end == state || *end != '\0' || !std::isfinite(value) ||
        value < 85.0f || value > 100.0f) {
      tracker.coffee_target_seen = false;
      std::snprintf(snapshot.error, sizeof(snapshot.error),
                    "HA coffee target invalid");
      return true;
    }
    snapshot.coffee_target_c = value;
    tracker.coffee_target_seen = true;
  } else if (std::strcmp(entity_id, settings.ha_steam_boiler_entity) == 0) {
    if (!parse_switch_state(state, &snapshot.steam_on)) {
      tracker.steam_boiler_seen = false;
      std::snprintf(snapshot.error, sizeof(snapshot.error),
                    "HA steam state unavailable");
      return true;
    }
    tracker.steam_boiler_seen = true;
  } else if (std::strcmp(entity_id, settings.ha_steam_level_entity) == 0) {
    char *end = nullptr;
    const long level = std::strtol(state, &end, 10);
    if (end == state || *end != '\0' || level < 1 || level > 3) {
      tracker.steam_level_seen = false;
      std::snprintf(snapshot.error, sizeof(snapshot.error),
                    "HA steam level invalid");
      return true;
    }
    snapshot.steam_level = static_cast<int>(level);
    tracker.steam_level_seen = true;
  } else if (std::strcmp(entity_id, settings.ha_brewing_entity) == 0) {
    tracker.brewing_seen = parse_switch_state(state, &tracker.brewing);
    if (!tracker.brewing_seen) tracker.brewing = false;
  } else if (std::strcmp(entity_id, settings.ha_brew_start_entity) == 0) {
    tracker.brew_start_seen =
        ha_protocol_parse_timestamp(state, &tracker.brew_start_epoch);
  } else if (std::strcmp(entity_id, settings.ha_ready_time_entity) == 0) {
    tracker.ready_time_seen =
        ha_protocol_parse_timestamp(state, &tracker.ready_epoch);
  } else if (std::strcmp(entity_id, settings.ha_tank_entity) == 0) {
    parse_switch_state(state, &snapshot.water_tank_empty);
  } else if (std::strcmp(entity_id, settings.ha_backflush_entity) == 0) {
    parse_switch_state(state, &snapshot.backflush_active);
  } else {
    return false;
  }
  return true;
}
