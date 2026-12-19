#include "setup_form.h"

#include <cstring>

#include <gtest/gtest.h>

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
