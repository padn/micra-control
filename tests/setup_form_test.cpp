#include "setup_form.h"

#include <cstring>
#include <string>

#include <gtest/gtest.h>

TEST(SetupForm, PreservesBlankSecrets) {
  DeviceSettings settings{};
  std::strcpy(settings.wifi_ssid, "Old network");
  std::strcpy(settings.wifi_password, "saved-wifi-secret");
  std::strcpy(settings.home_assistant_url, "http://homeassistant.local");
  std::strcpy(settings.home_assistant_token, "saved-ha-secret");

  ASSERT_TRUE(setup_form_parse(
      "wifi_ssid=New+network&wifi_password=&ha_url=http%3A%2F%2Fhomeassistant.local&ha_token=", &settings));
  EXPECT_STREQ(settings.wifi_ssid, "New network");
  EXPECT_STREQ(settings.wifi_password, "saved-wifi-secret");
  EXPECT_STREQ(settings.home_assistant_url, "http://homeassistant.local");
  EXPECT_STREQ(settings.home_assistant_token, "saved-ha-secret");
}

TEST(SetupForm, BlankPrefilledFieldClearsIt) {
  DeviceSettings settings{};
  std::strcpy(settings.ha_power_entity, "switch.machine");

  ASSERT_TRUE(setup_form_parse("ha_power_entity=", &settings));
  EXPECT_STREQ(settings.ha_power_entity, "");
}

TEST(SetupForm, ClearCheckboxesRemoveSecrets) {
  DeviceSettings settings{};
  std::strcpy(settings.wifi_password, "saved-wifi-secret");
  std::strcpy(settings.home_assistant_token, "saved-ha-secret");

  ASSERT_TRUE(setup_form_parse(
      "clear_wifi_password=1&clear_ha_token=1&wifi_password=typed", &settings));
  EXPECT_STREQ(settings.wifi_password, "");
  EXPECT_STREQ(settings.home_assistant_token, "");
}

TEST(SetupForm, UrlChangeRequiresToken) {
  DeviceSettings settings{};
  std::strcpy(settings.home_assistant_url, "http://a.local");
  std::strcpy(settings.home_assistant_token, "saved");
  EXPECT_FALSE(setup_form_parse(
      "ha_url=http%3A%2F%2Fevil.local&ha_token=", &settings));

  DeviceSettings new_url_settings{};
  std::strcpy(new_url_settings.home_assistant_url, "http://a.local");
  std::strcpy(new_url_settings.home_assistant_token, "saved");
  ASSERT_TRUE(setup_form_parse(
      "ha_url=http%3A%2F%2Fnew.local&ha_token=new", &new_url_settings));
  EXPECT_STREQ(new_url_settings.home_assistant_token, "new");

  DeviceSettings clear_url_settings{};
  std::strcpy(clear_url_settings.home_assistant_url, "http://a.local");
  std::strcpy(clear_url_settings.home_assistant_token, "saved");
  ASSERT_TRUE(setup_form_parse("ha_url=&clear_ha_token=1",
                               &clear_url_settings));
  EXPECT_STREQ(clear_url_settings.home_assistant_url, "");
  EXPECT_STREQ(clear_url_settings.home_assistant_token, "");
}

TEST(SetupForm, DecodesNewSecretsAndRejectsBadEncoding) {
  DeviceSettings settings{};
  ASSERT_TRUE(setup_form_parse(
      "wifi_password=new%20password&ha_token=token%2Bvalue", &settings));
  EXPECT_STREQ(settings.wifi_password, "new password");
  EXPECT_STREQ(settings.home_assistant_token, "token+value");

  EXPECT_FALSE(setup_form_parse("ha_token=%XZ", &settings));
}

TEST(SetupForm, RejectsMalformedAndUnsafeEncoding) {
  DeviceSettings settings{};

  EXPECT_FALSE(setup_form_parse("wifi_ssid", &settings));
  EXPECT_FALSE(setup_form_parse("wifi_ssid=%", &settings));
  EXPECT_FALSE(setup_form_parse("wifi_ssid=%0", &settings));
  EXPECT_FALSE(setup_form_parse("wifi_ssid=%00", &settings));
  EXPECT_FALSE(setup_form_parse("wifi_ssid=%1F", &settings));
}

TEST(SetupForm, EnforcesFieldCapacityAndIgnoresUnknownFields) {
  DeviceSettings settings{};
  const std::string valid_ssid = "wifi_ssid=" + std::string(32, 'x');
  const std::string oversized_ssid = "wifi_ssid=" + std::string(33, 'x');

  ASSERT_TRUE(setup_form_parse("other_field=ignored", &settings));
  ASSERT_TRUE(setup_form_parse(valid_ssid.c_str(), &settings));
  EXPECT_EQ(std::strlen(settings.wifi_ssid), 32U);
  EXPECT_FALSE(setup_form_parse(oversized_ssid.c_str(), &settings));
}

TEST(SetupForm, RejectsNullArguments) {
  DeviceSettings settings{};

  EXPECT_FALSE(setup_form_parse(nullptr, &settings));
  EXPECT_FALSE(setup_form_parse("", nullptr));
}
