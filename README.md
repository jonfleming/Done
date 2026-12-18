# M5StickC PLUS2 Daily Status Tracker

An Arduino sketch for the M5StickC PLUS2 that records a simple daily ON/OFF status and keeps seven days of history.

The sketch uses the M5StickC PLUS2 real-time clock, shows the selected date on the display, and synchronizes the clock with an NTP server over Wi-Fi when the device starts. If Wi-Fi or NTP synchronization fails, it starts a captive setup portal so you can update the saved network credentials.

## Features

- Toggle a daily ON/OFF state
- View today and the previous six days
- Store status history in ESP32 non-volatile preferences
- Automatically roll history forward when the RTC date changes
- Synchronize the RTC from NTP over Wi-Fi at boot
- Configure Wi-Fi through a password-protected SoftAP captive portal
- Open the setup portal on demand for Wi-Fi recovery
- Print RTC and history state information over serial

## Controls

| Button | Action |
|---|---|
| **A** | Toggle ON/OFF for the selected day |
| **B** | Move one day into the past |
| **PWR** | Move one day toward today |

The status is green when ON and red when OFF.

## Hardware

- M5Stack M5StickC PLUS2
- Wi-Fi network for the initial RTC synchronization

## Arduino IDE Setup

1. Install [Arduino IDE](https://www.arduino.cc/en/software).
2. Add ESP32 board support:
   - Open **File > Preferences**.
   - Add the Espressif ESP32 boards package URL to **Additional boards manager URLs**:
     `https://raw.githubusercontent.com/espressif/arduino-esp32/gh-pages/package_esp32_index.json`
   - Open **Tools > Board > Boards Manager**, search for `esp32`, and install Espressif's package.
3. Install the **M5Unified** library through **Tools > Manage Libraries**.
4. Select the M5StickC PLUS2-compatible ESP32 board in **Tools > Board**.
5. Select the serial port connected to the device.
6. Open `Done.ino` and upload it. Configure Wi-Fi through the setup portal on first boot.

## Wi-Fi Configuration and Recovery

Wi-Fi credentials are saved in ESP32 Preferences and are not compiled into the sketch. On startup, the device attempts to connect to the saved network and synchronize time with NTP. If no network is saved, the connection fails, or NTP does not respond, the device starts its setup portal.

To configure or replace credentials:

1. Connect your phone or computer to the **M5StickC-Setup** Wi-Fi network.
2. Enter the one-time password shown on the M5StickC PLUS2 display.
3. If the captive portal does not open automatically, browse to `http://192.168.4.1`.
4. Enter the network name (SSID) and password, then choose **Save and test connection**. Leave the password blank for an open Wi-Fi network.
5. Once connected and synchronized, the portal closes and the tracker starts.

You can force the portal to open at startup even when the saved network works by holding **B** while powering on or resetting the device. Wi-Fi credentials are stored in the device's non-volatile preferences; erase the ESP32 flash to remove them.

The sketch uses the `America/Los_Angeles` timezone, including daylight-saving transitions, when synchronizing NTP time:

```cpp
const char* TIME_ZONE = "PST8PDT,M3.2.0,M11.1.0";
```

Change this timezone if the device will be used in a different region.

## Upload and Run

1. Connect the M5StickC PLUS2 by USB.
2. Set the upload speed and serial port in Arduino IDE.
3. Click **Upload**.
4. Open **Tools > Serial Monitor** and set the baud rate to `115200`.

At boot, the serial output reports RTC synchronization, preference loading, date changes, and the seven-day history state.

## Persistent History

The sketch uses the ESP32 `Preferences` library under the namespace `ui-state`.

- One preference stores the current date key.
- Seven preferences store the ON/OFF state for today and the preceding six days.
- The in-memory array uses index `0` for today and index `6` for six days ago.

Uninstalling or re-flashing the sketch may not erase preferences. Use the Arduino IDE erase-flash option if the stored history must be reset.
