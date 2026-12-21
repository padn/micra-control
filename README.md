# Micra Control

ESP-IDF firmware for controlling a La Marzocco Linea Micra from an
ESP32-S3 CrowPanel with a 1.28-inch round display. Home Assistant provides
machine state and control over a persistent WebSocket connection.

## Setup

On first boot, the panel starts a WPA2-protected setup access point and shows a
Wi-Fi QR code on the Info page. Scan it to connect, then visit
`http://192.168.4.1`.

Configure Wi-Fi and, optionally, the Home Assistant URL and long-lived access
token. The setup page also accepts entity IDs for the machine power switch,
coffee target, steam-boiler switch, steam-level selector, brewing sensor,
brew-start time, boiler-ready time, water-tank sensor, backflush sensor, and
backflush button. These are stored in the device's NVS settings, not compiled
into the firmware or kept in this repository. Saved SSID, Home Assistant URL,
and entity IDs appear in the form. Password and token values are never
prefilled; leaving those fields blank preserves the saved values, and
checkboxes remove them. Clearing any other field removes its value. Changing
the Home Assistant URL requires entering the token again.

To reopen setup on a configured panel, hold the panel button while powering
it on. Existing settings from older firmware versions are preserved; enter
entity IDs once after upgrading from firmware that predates entity settings.
Without Home Assistant settings the panel runs in demo mode. If credentials
are present but entity IDs are missing, the Info page reports incomplete
configuration.

The interface has Home, Steam, Backflush, and Info pages, with
coffee-temperature and steam-level controls, power and steam-boiler toggles,
shot timing, and machine status. Start a backflush from its screen by tapping
the button or long-pressing the panel button. The screen shows when Home
Assistant accepts the command and waits for the backflush sensor to confirm
activity; failures and missing confirmation can be retried. Targets display
immediately while Home Assistant applies changes; failed, disconnected, or
unconfirmed requests revert to the last reported state.

## Build and flash

Use ESP-IDF 6.1.1 with the ESP32-S3 target installed. From the repository root
in an ESP-IDF PowerShell environment:

```powershell
idf.py set-target esp32s3
idf.py build
idf.py -p COM3 flash monitor
```

Replace `COM3` with the panel's current serial port. The first build needs
network access to download the pinned component dependencies.

### VS Code

Open the repository root in VS Code and install the recommended ESP-IDF and
C/C++ extensions when prompted. Configure the Espressif extension to use the
existing ESP-IDF 6.1.1 installation and its matching tools. Use the ESP-IDF
commands from the Command Palette to set the target to `esp32s3`, build, select
the panel's serial port, flash, and start the monitor. The workspace points C/C++
IntelliSense at the generated `build/compile_commands.json`.

GitHub Actions runs GoogleTest-based native controller, setup-form, settings
validation, and Home Assistant protocol tests, plus an ESP32-S3 firmware build
with ESP-IDF 6.1.1 on pushes and pull requests.
GoogleTest is fetched only by the host test project; it is not an ESP-IDF
firmware dependency. Run the tests with `cmake -S tests -B build/native-tests`,
`cmake --build build/native-tests`, and
`ctest --test-dir build/native-tests --output-on-failure`. See the
[CI workflow](.github/workflows/ci.yml) and
[controller-state tests](tests/controller_state_test.cpp) and
[setup-form tests](tests/setup_form_test.cpp),
[settings-validation tests](tests/device_settings_validation_test.cpp), and
[Home Assistant protocol tests](tests/ha_protocol_test.cpp).

The partition table reserves two OTA application slots, but OTA updates are
not implemented.

## Security

Device credentials and Home Assistant entity IDs belong in the panel's NVS
settings, not in source files or commits. The setup access point uses a
temporary WPA2 password encoded in the on-screen QR code. Anyone who can see
the code or has physical access can connect to the portal and view or change
settings. The portal uses plain HTTP, and the current firmware stores settings
without flash encryption. Use setup only in a trusted, physically controlled
location.
Build output, downloaded ESP-IDF components, local SDK configuration, and any
remaining private legacy configuration are excluded by `.gitignore`.
