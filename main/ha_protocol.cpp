#include "ha_protocol.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

int64_t days_from_civil(int64_t year, int64_t month, int64_t day) {
  year -= month <= 2 ? 1 : 0;
  const int64_t era = (year >= 0 ? year : year - 399) / 400;
  const int64_t yoe = year - era * 400;
  const int64_t doy =
      (153 * (month > 2 ? month - 3 : month + 9) + 2) / 5 + day - 1;
  const int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + doe - 719468;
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
  if (month < 1 || month > 12 || day < 1 || day > 31 ||
      hour < 0 || hour > 23 || minute < 0 || minute > 59 ||
      second < 0 || second > 60) {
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

  const double base = static_cast<double>(
      days_from_civil(year, month, day) * 86400 + hour * 3600 +
      minute * 60 + second);
  *epoch = base - offset_seconds + fractional;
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
