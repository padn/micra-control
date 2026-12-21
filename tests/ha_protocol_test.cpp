#include "ha_protocol.h"

#include <cstring>

#include <gtest/gtest.h>

namespace {

DeviceSettings configured_settings() {
  DeviceSettings settings{};
  std::strcpy(settings.ha_power_entity, "switch.machine");
  std::strcpy(settings.ha_coffee_target_entity, "number.coffee_target");
  std::strcpy(settings.ha_steam_boiler_entity, "switch.steam_boiler");
  std::strcpy(settings.ha_steam_level_entity, "select.steam_level");
  std::strcpy(settings.ha_brewing_entity, "binary_sensor.brewing");
  std::strcpy(settings.ha_brew_start_entity, "sensor.brew_start");
  std::strcpy(settings.ha_ready_time_entity, "sensor.ready_time");
  std::strcpy(settings.ha_tank_entity, "binary_sensor.tank_empty");
  std::strcpy(settings.ha_backflush_entity, "binary_sensor.backflush");
  return settings;
}

}  // namespace

TEST(HaProtocol, AppliesRecognizedEntityStates) {
  const DeviceSettings settings = configured_settings();
  HaEntityTracker tracker{};
  HaMachineSnapshot snapshot{};

  EXPECT_TRUE(ha_protocol_apply_entity_state(
      settings, tracker, snapshot, "switch.machine", "on"));
  EXPECT_TRUE(snapshot.power_on);
  EXPECT_TRUE(tracker.power_seen);

  EXPECT_TRUE(ha_protocol_apply_entity_state(
      settings, tracker, snapshot, "number.coffee_target", "100"));
  EXPECT_FLOAT_EQ(snapshot.coffee_target_c, 100.0f);
  EXPECT_TRUE(tracker.coffee_target_seen);

  EXPECT_TRUE(ha_protocol_apply_entity_state(
      settings, tracker, snapshot, "switch.steam_boiler", "off"));
  EXPECT_FALSE(snapshot.steam_on);
  EXPECT_TRUE(tracker.steam_boiler_seen);

  EXPECT_TRUE(ha_protocol_apply_entity_state(
      settings, tracker, snapshot, "select.steam_level", "3"));
  EXPECT_EQ(snapshot.steam_level, 3);
  EXPECT_TRUE(tracker.steam_level_seen);

  EXPECT_TRUE(ha_protocol_apply_entity_state(
      settings, tracker, snapshot, "binary_sensor.brewing", "on"));
  EXPECT_TRUE(tracker.brewing_seen);
  EXPECT_TRUE(tracker.brewing);

  EXPECT_TRUE(ha_protocol_apply_entity_state(
      settings, tracker, snapshot, "sensor.brew_start",
      "2026-03-01T10:20:30Z"));
  EXPECT_TRUE(tracker.brew_start_seen);
  EXPECT_TRUE(ha_protocol_apply_entity_state(
      settings, tracker, snapshot, "sensor.ready_time",
      "2026-03-01T11:20:30+01:00"));
  EXPECT_TRUE(tracker.ready_time_seen);

  EXPECT_TRUE(ha_protocol_apply_entity_state(
      settings, tracker, snapshot, "binary_sensor.tank_empty", "on"));
  EXPECT_TRUE(snapshot.water_tank_empty);
  EXPECT_TRUE(ha_protocol_apply_entity_state(
      settings, tracker, snapshot, "binary_sensor.backflush", "on"));
  EXPECT_TRUE(snapshot.backflush_active);
  EXPECT_FALSE(ha_protocol_apply_entity_state(
      settings, tracker, snapshot, "sensor.unconfigured", "on"));
}

TEST(HaProtocol, InvalidKnownStatesClearReadinessAndReportErrors) {
  const DeviceSettings settings = configured_settings();
  HaEntityTracker tracker{};
  HaMachineSnapshot snapshot{};

  tracker.power_seen = true;
  EXPECT_TRUE(ha_protocol_apply_entity_state(
      settings, tracker, snapshot, "switch.machine", "unknown"));
  EXPECT_FALSE(tracker.power_seen);
  EXPECT_STREQ(snapshot.error, "HA power state unavailable");

  tracker.coffee_target_seen = true;
  EXPECT_TRUE(ha_protocol_apply_entity_state(
      settings, tracker, snapshot, "number.coffee_target", "nan"));
  EXPECT_FALSE(tracker.coffee_target_seen);
  EXPECT_STREQ(snapshot.error, "HA coffee target invalid");

  tracker.steam_level_seen = true;
  EXPECT_TRUE(ha_protocol_apply_entity_state(
      settings, tracker, snapshot, "select.steam_level", "4"));
  EXPECT_FALSE(tracker.steam_level_seen);
  EXPECT_STREQ(snapshot.error, "HA steam level invalid");

  EXPECT_TRUE(ha_protocol_apply_entity_state(
      settings, tracker, snapshot, "binary_sensor.brewing", "unknown"));
  EXPECT_FALSE(tracker.brewing_seen);
  EXPECT_FALSE(tracker.brewing);
}

TEST(HaProtocol, ParsesTimestampsAndRejectsMalformedValues) {
  double utc_epoch = 0;
  double offset_epoch = 0;
  ASSERT_TRUE(ha_protocol_parse_timestamp(
      "2026-03-01T10:20:30Z", &utc_epoch));
  EXPECT_NEAR(utc_epoch, 1772360430.0, 0.001);
  ASSERT_TRUE(ha_protocol_parse_timestamp(
      "2026-03-01T11:20:30+01:00", &offset_epoch));
  EXPECT_NEAR(utc_epoch, offset_epoch, 0.001);

  double fractional_epoch = 0;
  ASSERT_TRUE(ha_protocol_parse_timestamp(
      "2026-03-01T10:20:30.5z", &fractional_epoch));
  EXPECT_NEAR(fractional_epoch - utc_epoch, 0.5, 0.001);
  EXPECT_FALSE(ha_protocol_parse_timestamp("not a timestamp", &utc_epoch));
  EXPECT_FALSE(ha_protocol_parse_timestamp("1-1-1T1:1:1", &utc_epoch));
  EXPECT_FALSE(ha_protocol_parse_timestamp("2026-13-01T10:20:30Z", &utc_epoch));
  EXPECT_FALSE(ha_protocol_parse_timestamp(nullptr, &utc_epoch));
  EXPECT_FALSE(ha_protocol_parse_timestamp(
      "2026-03-01T10:20:30Z", nullptr));
}
