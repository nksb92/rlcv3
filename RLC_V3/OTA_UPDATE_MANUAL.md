# RLC_V3 Wireless OTA Firmware Update Manual

This manual describes how to set up and perform wireless Over-The-Air (OTA) firmware updates on `RLC_V3` fixtures (Seeed Studio XIAO ESP32-C3) without opening the enclosure.

---

## 1. One-Time Initial Setup (USB Flash Required)

Before wireless updates can be used, the fixture must be flashed **once** over USB with OTA-enabled firmware and an OTA-capable partition scheme.

1. Open `RLC_V3/RLC_V3.ino` in Arduino IDE.
2. In `RLC_V3/config.h`:
   - Uncomment **exactly one** hardware profile (`RGB_IC_TUBE`, `RGB_TUBE`, `PANEL`, or `SPOT`).
   - Optionally adjust `OTA_AP_PASSWORD` (must be at least 8 characters for WPA2; default is `"12345678"`).
3. Configure Arduino IDE **Tools**:
   - **Board:** `XIAO_ESP32C3`
   - **Partition Scheme:** `Minimal SPIFFS (1.9MB APP with OTA/190KB SPIFFS)`
4. Flash the firmware over USB.

> **Important:** Do not change the Partition Scheme after sealing the enclosure. Changing partitions later requires a USB flash and erases NVS settings.

---

## 2. Exporting a Firmware `.bin` File

For every subsequent wireless update:

1. Open `RLC_V3/RLC_V3.ino` in Arduino IDE.
2. Confirm `RLC_V3/config.h` has the **exact hardware profile** matching the target fixture.
3. Confirm **Tools → Partition Scheme** is still set to `Minimal SPIFFS (1.9MB APP with OTA/190KB SPIFFS)`.
4. Optionally increment `RLCV3_FIRMWARE_VERSION` in `config.h`.
5. Run **Sketch → Export Compiled Binary** (`Ctrl+Alt+S`).
6. Locate the exported file in:
   ```text
   RLC_V3/build/esp32.esp32.XIAO_ESP32C3/RLC_V3.ino.bin
   ```

> **Warning:** Upload **only** `RLC_V3.ino.bin`. Do **not** upload `*.bootloader.bin`, `*.partitions.bin`, or `*.merged.bin`.

---

## 3. Performing a Wireless Update (Normal Mode)

1. On the fixture, navigate to **Settings → OTA**.
2. **Click** the rotary encoder, rotate to select **YES**, and **Click** again.
   - LEDs, DMX, Art-Net, and ESP-NOW shut down automatically.
   - The OLED displays:
     ```text
     OTA UPDATE
     RLCV3-OTA-XXXX
     http://192.168.4.1
     ```
     (`XXXX` is the last 4 hex characters of the fixture's MAC address.)
3. Connect a phone or laptop to the WiFi network `RLCV3-OTA-XXXX` using the configured `OTA_AP_PASSWORD` (default: `12345678`).
4. Open a browser and navigate to **`http://192.168.4.1`** (explicitly `http://`, not `https://`).
5. Verify that the **Profile** shown on the web page matches the `.bin` you compiled.
6. Select `RLC_V3.ino.bin` and click **Upload & Flash**.
7. Wait for the progress bar on both the browser and OLED to reach 100%. **Do not disconnect power during flashing.**
8. The OLED displays `OTA COMPLETE / Rebooting...` and the fixture restarts automatically into the new firmware.
9. Verify the updated version under **Settings → Firmware**. Saved EEPROM and ESP-NOW settings are preserved.

### Canceling OTA Mode
- Before an upload starts (or after a failed upload), **long-press** the rotary encoder button to shut down the WiFi AP and return to the Settings menu.
- Long-press is locked out while a flash write is actively in progress.

---

## 4. Failsafe Recovery Mode

If a newly flashed firmware crashes during peripheral/EEPROM initialization and cannot reach the Settings menu:

1. Disconnect power from the fixture.
2. **Press and hold** the rotary encoder button while reconnecting power.
3. Keep holding the button for **2 seconds** until the OLED shows:
   ```text
   OTA FAILSAFE
   RLCV3-OTA-XXXX
   http://192.168.4.1
   ```
4. Connect to `RLCV3-OTA-XXXX`, open `http://192.168.4.1`, and flash a known-good `RLC_V3.ino.bin`.
5. To exit failsafe mode without flashing, power-cycle the fixture.

---

## 5. Troubleshooting

| Symptom / Error | Cause | Resolution |
| --- | --- | --- |
| `Invalid .bin` | Wrong file selected (does not start with ESP32 image magic `0xE9`). | Select `RLC_V3.ino.bin` (not `.ino`, `.merged.bin`, or `.partitions.bin`). |
| `Not Enough Space` | Binary exceeds the OTA partition size. | Verify Partition Scheme is `Minimal SPIFFS (1.9MB APP with OTA/190KB SPIFFS)`. |
| Cannot open `http://192.168.4.1` | Browser forced HTTPS, or mobile OS routed traffic over cellular data/VPN. | Type `http://192.168.4.1` explicitly; temporarily disable mobile data and VPN. |
| Failsafe mode does not start | Firmware crashed before `setup()` or bootloader/partition table is corrupt. | Open enclosure and reflash via USB. |
