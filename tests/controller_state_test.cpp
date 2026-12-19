#include "controller_state.h"
#include "setup_form.h"

#include <cstring>

#include <gtest/gtest.h>

TEST(ControllerState, PageNavigationWraps) {
  ControllerState state{};
  controller_state_init(state);

  controller_state_previous_page(state);
  EXPECT_EQ(state.page, ControllerPage::Info);
  controller_state_next_page(state);
  EXPECT_EQ(state.page, ControllerPage::Home);

  controller_state_next_page(state);
  controller_state_next_page(state);
  EXPECT_EQ(state.page, ControllerPage::Backflush);
}

TEST(ControllerState, AdjustmentsClampAndIgnoreOtherPages) {
  ControllerState state{};
  controller_state_init(state);

  controller_state_rotate(state, 100);
  EXPECT_NEAR(state.coffee_target_c, state.coffee_max_c, 0.001f);
  controller_state_rotate(state, -100);
  EXPECT_NEAR(state.coffee_target_c, state.coffee_min_c, 0.001f);

  state.page = ControllerPage::Steam;
  controller_state_rotate(state, 100);
  EXPECT_EQ(state.steam_level, 3);
  controller_state_rotate(state, -100);
  EXPECT_EQ(state.steam_level, 1);

  state.page = ControllerPage::Backflush;
  controller_state_rotate(state, 1);
  EXPECT_EQ(state.steam_level, 1);
  EXPECT_NEAR(state.coffee_target_c, state.coffee_min_c, 0.001f);
}

TEST(ControllerState, HeatingBecomesReadyAtDeadline) {
  ControllerState state{};
  controller_state_init(state);
  state.power_on = false;
  state.status = ControllerStatus::Standby;

  controller_state_toggle_power(state, 1000);
  EXPECT_EQ(state.status, ControllerStatus::Heating);
  EXPECT_EQ(state.ready_at_ms, 46000);

  controller_state_update(state, 45999);
  EXPECT_EQ(state.status, ControllerStatus::Heating);
  controller_state_update(state, 46000);
  EXPECT_EQ(state.status, ControllerStatus::Ready);
  EXPECT_EQ(state.ready_at_ms, 0);
}

TEST(ControllerState, PowerOffCancelsHeatingDeadline) {
  ControllerState state{};
  controller_state_init(state);
  state.power_on = false;
  state.status = ControllerStatus::Standby;

  controller_state_toggle_power(state, 1000);
  controller_state_toggle_power(state, 2000);
  controller_state_update(state, 46000);

  EXPECT_EQ(state.status, ControllerStatus::Standby);
  EXPECT_EQ(state.ready_at_ms, 0);
}

TEST(ControllerState, BrewTimerAndShotHold) {
  ControllerState state{};
  controller_state_init(state);
  state.demo_mode = false;
  state.ha_connected = true;
  state.status = ControllerStatus::Brewing;
  state.brew_seconds = 2.5f;
  state.brew_updated_at_ms = 1000;

  controller_state_update(state, 2500);
  EXPECT_NEAR(state.brew_seconds, 4.0f, 0.001f);
  state.ha_connected = false;
  controller_state_update(state, 4500);
  EXPECT_NEAR(state.brew_seconds, 4.0f, 0.001f);

  state.shot_timer_hold = true;
  state.shot_timer_hold_until_ms = 6000;
  controller_state_update(state, 5999);
  EXPECT_TRUE(state.shot_timer_hold);
  controller_state_update(state, 6000);
  EXPECT_FALSE(state.shot_timer_hold);
}

TEST(ControllerState, BackflushFeedbackTransitions) {
  ControllerState state{};
  controller_state_init(state);
  EXPECT_FALSE(controller_state_can_start_backflush(state));

  state.demo_mode = false;
  state.ha_connected = true;
  EXPECT_TRUE(controller_state_can_start_backflush(state));

  controller_state_apply_backflush_event(
      state, ControllerBackflushEvent::CommandQueued);
  EXPECT_TRUE(state.backflush_pending);
  EXPECT_FALSE(state.backflush_command_accepted);
  EXPECT_FALSE(state.backflush_command_failed);
  EXPECT_FALSE(controller_state_can_start_backflush(state));

  controller_state_apply_backflush_event(
      state, ControllerBackflushEvent::CommandAccepted);
  EXPECT_TRUE(state.backflush_pending);
  EXPECT_TRUE(state.backflush_command_accepted);

  controller_state_apply_backflush_event(
      state, ControllerBackflushEvent::CycleActive);
  EXPECT_TRUE(state.backflush_active);
  EXPECT_FALSE(state.backflush_pending);
  EXPECT_FALSE(state.backflush_command_accepted);
  EXPECT_FALSE(state.backflush_command_failed);
  EXPECT_FALSE(controller_state_can_start_backflush(state));

  controller_state_apply_backflush_event(
      state, ControllerBackflushEvent::CycleInactive);
  controller_state_apply_backflush_event(
      state, ControllerBackflushEvent::CommandQueued);
  controller_state_apply_backflush_event(
      state, ControllerBackflushEvent::CommandFailed);
  EXPECT_TRUE(state.backflush_command_failed);
  EXPECT_FALSE(state.backflush_pending);
  EXPECT_FALSE(state.backflush_command_accepted);
  EXPECT_TRUE(controller_state_can_start_backflush(state));
}

TEST(ControllerState, BackflushTimeoutBoundary) {
  ControllerState state{};
  controller_state_init(state);
  state.demo_mode = false;
  state.ha_connected = true;
  controller_state_apply_backflush_event(
      state, ControllerBackflushEvent::CommandQueued);

  EXPECT_FALSE(controller_state_backflush_timed_out(state, 44999, 45000));
  EXPECT_TRUE(state.backflush_pending);
  EXPECT_TRUE(controller_state_backflush_timed_out(state, 45000, 45000));
  EXPECT_TRUE(state.backflush_command_failed);
  EXPECT_FALSE(state.backflush_pending);
}

TEST(ControllerState, CancellingCommandClearsPendingFeedback) {
  ControllerState state{};
  controller_state_init(state);
  state.demo_mode = false;
  state.ha_connected = true;
  controller_state_apply_backflush_event(
      state, ControllerBackflushEvent::CommandQueued);
  controller_state_apply_backflush_event(
      state, ControllerBackflushEvent::CommandAccepted);

  controller_state_apply_backflush_event(
      state, ControllerBackflushEvent::CommandCancelled);

  EXPECT_FALSE(state.backflush_pending);
  EXPECT_FALSE(state.backflush_command_accepted);
  EXPECT_FALSE(state.backflush_command_failed);
  EXPECT_TRUE(controller_state_can_start_backflush(state));
}

TEST(SetupForm, PreservesBlankSecrets) {
  DeviceSettings settings{};
  std::strcpy(settings.wifi_ssid, "Old network");
  std::strcpy(settings.wifi_password, "saved-wifi-secret");
  std::strcpy(settings.home_assistant_url, "http://homeassistant.local");
  std::strcpy(settings.home_assistant_token, "saved-ha-secret");

  ASSERT_TRUE(setup_form_parse(
      "wifi_ssid=New+network&wifi_password=&ha_url=&ha_token=", &settings));
  EXPECT_STREQ(settings.wifi_ssid, "New network");
  EXPECT_STREQ(settings.wifi_password, "saved-wifi-secret");
  EXPECT_STREQ(settings.home_assistant_token, "saved-ha-secret");
}

TEST(SetupForm, DecodesNewSecretsAndRejectsBadEncoding) {
  DeviceSettings settings{};
  ASSERT_TRUE(setup_form_parse(
      "wifi_password=new%20password&ha_token=token%2Bvalue", &settings));
  EXPECT_STREQ(settings.wifi_password, "new password");
  EXPECT_STREQ(settings.home_assistant_token, "token+value");

  EXPECT_FALSE(setup_form_parse("ha_token=%XZ", &settings));
}
