# TaktLight USB-Ethernet to ESP-NOW v2.0 Bridge (ESP32-S3)

Arduino sketch for an ESP32-S3 board that emulates a native USB Ethernet adapter (TinyUSB CDC-NCM) with an integrated DHCP server and bridges Art-Net v4 (`UDP 6454`) and sACN E1.31 (`UDP 5568`) frames from TaktLight to RLC_V3 tubelights over ESP-NOW v2.0 broadcast (`FF:FF:FF:FF:FF:FF`).

## Arduino IDE Board Settings (ESP32 Core 3.3.3+)

- **Board:** `ESP32S3 Dev Module` (or your specific ESP32-S3 board)
- **USB Mode:** `USB-OTG (TinyUSB)`
- **USB CDC On Boot:** `Enabled` (optional, enables USB Serial Monitor at 115200 baud alongside USB Ethernet)

## Usage

1. Flash `espnow_usb_sender.ino` to the ESP32-S3 via its native USB-OTG port.
2. Windows 10/11 automatically enumerates a `UsbNcm Host Device` network adapter (no driver install needed) and receives an IP via DHCP (`192.168.7.2`, bridge at `192.168.7.1/24`).
3. In **TaktLight**, select the `192.168.7.2` USB Ethernet NIC for Art-Net v4 (auto-discovered via `ArtPollReply`) or sACN output.
4. On each **RLC_V3** tubelight, enter the **ESP-NOW** page and match the RF channel (default `Ch 6`), Universe (`0..99`), and Start Channel (`1..512`).

## Serial Monitor Commands (115200 baud)

- `c1` .. `c13` — Switch 2.4 GHz ESP-NOW RF channel (default `6`)
- `d` — Toggle double-send redundancy (default `ON`, `400 µs` gap)
- `r0` / `r1` / `r2` / `r3` / `r4` — Set PHY rate (`6`, `12`, `24`, `36`, `54` Mbps; default `12 Mbps`)
- `s` — Print bridge status
