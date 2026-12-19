#include "controller_state.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace {

void expect(bool condition, const char *message) {
  if (!condition) {
    std::fprintf(stderr, "FAIL: %s\n", message);
    std::exit(EXIT_FAILURE);
  }
}

void expect_near(float actual, float expected, const char *message) {
  expect(std::fabs(actual - expected) < 0.001f, message);
}

void test_page_navigation_wraps() {
  ControllerState state{};
  controller_state_init(state);

  controller_state_previous_page(state);
  expect(state.page == ControllerPage::Info,
         "previous from Home should wrap to Info");
  controller_state_next_page(state);
  expect(state.page == ControllerPage::Home,
         "next from Info should wrap to Home");

  controller_state_next_page(state);
  controller_state_next_page(state);
  expect(state.page == ControllerPage::Backflush,
         "Backflush should follow Steam");
}

void test_adjustments_clamp_and_ignore_other_pages() {
  ControllerState state{};
  controller_state_init(state);

  controller_state_rotate(state, 100);
  expect_near(state.coffee_target_c, state.coffee_max_c,
              "coffee target should clamp at its maximum");
  controller_state_rotate(state, -100);
  expect_near(state.coffee_target_c, state.coffee_min_c,
              "coffee target should clamp at its minimum");

  state.page = ControllerPage::Steam;
  controller_state_rotate(state, 100);
  expect(state.steam_level == 3, "steam level should clamp at its maximum");
  controller_state_rotate(state, -100);
  expect(state.steam_level == 1, "steam level should clamp at its minimum");

  state.page = ControllerPage::Backflush;
  controller_state_rotate(state, 1);
  expect(state.steam_level == 1 && state.coffee_target_c == state.coffee_min_c,
         "rotation should not change targets on Backflush");
}

void test_heating_becomes_ready_at_deadline() {
  ControllerState state{};
  controller_state_init(state);
  state.power_on = false;
  state.status = ControllerStatus::Standby;

  controller_state_toggle_power(state, 1000);
  expect(state.status == ControllerStatus::Heating,
         "powering on should enter Heating");
  expect(state.ready_at_ms == 46000, "heating deadline should be set");

  controller_state_update(state, 45999);
  expect(state.status == ControllerStatus::Heating,
         "machine should remain Heating before the deadline");
  controller_state_update(state, 46000);
  expect(state.status == ControllerStatus::Ready && state.ready_at_ms == 0,
         "machine should become Ready at the deadline");
}

void test_brew_timer_and_shot_hold() {
  ControllerState state{};
  controller_state_init(state);
  state.demo_mode = false;
  state.ha_connected = true;
  state.status = ControllerStatus::Brewing;
  state.brew_seconds = 2.5f;
  state.brew_updated_at_ms = 1000;

  controller_state_update(state, 2500);
  expect_near(state.brew_seconds, 4.0f,
              "connected brew timer should advance by elapsed time");
  state.ha_connected = false;
  controller_state_update(state, 4500);
  expect_near(state.brew_seconds, 4.0f,
              "brew timer should stop when Home Assistant disconnects");

  state.shot_timer_hold = true;
  state.shot_timer_hold_until_ms = 6000;
  controller_state_update(state, 5999);
  expect(state.shot_timer_hold, "shot timer should hold before its deadline");
  controller_state_update(state, 6000);
  expect(!state.shot_timer_hold, "shot timer hold should expire at its deadline");
}

}  // namespace

int main() {
  test_page_navigation_wraps();
  test_adjustments_clamp_and_ignore_other_pages();
  test_heating_becomes_ready_at_deadline();
  test_brew_timer_and_shot_hold();
  std::puts("controller_state tests passed");
  return EXIT_SUCCESS;
}
