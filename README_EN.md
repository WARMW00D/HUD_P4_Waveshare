# HUD P4 Waveshare

The 42-second demo follows a highway exit and a city right turn with matching lane guidance, speeds, and signals.

Invalid maneuver distance or explicit route calculation clears the previous lanes until a new valid lane array arrives. Ordinary maneuver changes retain the lanes. Navigation ellipses display as three dots. **Save PNG** and **Record MP4** share the folder selected on first use. Click **Stop MP4** to finish the video.

[Русский README](README.md) · P4 firmware **2.9.6** · Windows simulator **2.9.6**

A VAG head-up display built around the **Waveshare ESP32‑P4‑WIFI6** and the **Thermalright TROFEO 1280×480 USB display**. The default target is the Audi A4 B9/B9.5 on MLB Evo Infotainment CAN. A separate build supports the VAG MQB Comfort CAN signal map. Both builds listen passively to Classic CAN.

- [Screenshots](#screenshots)
- [Display and architecture](#display-and-architecture)
- [Alternative displays](#alternative-displays)
- [Wiring](#wiring)
- [Build and platform selection](#build-and-platform-selection)
- [Settings portal, cameras and OTA](#settings-portal-cameras-and-ota)
- [Desktop simulator](#desktop-simulator)
- [CAN reference](#can-reference)
- [Verification and credits](#verification-and-credits)
- [CAN replay from microSD](#can-replay-from-microsd)

The board plays a short two-note startup chime. Save the 0–100% volume setting in the web portal. The initial volume is 25%, and zero mutes all sounds. Side Assist beeps on a warning and repeats every 1.2 seconds while it remains active. A newly detected camera beeps once if the current speed exceeds its limit. Displayed RPM rounds to the nearest 50 below 1000 and the nearest 100 from 1000 upward.

[Power, CAN, display and speaker wiring (Russian)](docs/HUD_P4_Wiring_RU.pdf)

The included [OTA application](../OTA_MLB_Evo_P4_v3/HUD_P4_Waveshare.ino.bin) is firmware 2.9.6 for MLB Evo on ESP32-P4 v3+ with the supplied partition layout.

In version 2.9.6, the cyan arrow on a single road tapers smoothly along its full length to a narrow neck so the head stays distinct.

In version 2.9.6, the firmware and simulator share the same junction geometry code, including perspective, lane widths, and tapering at entrances and exits. To compare frames, replay the same CAN log on the P4 and in the simulator for the same vehicle platform, then compare the same playback position. The P4 sends JPEG frames to the USB display, so thin lines and glows may look slightly different in the Windows preview.

## Screenshots

The images below are rendered by the firmware's display code, based on actual CAN logs from a trip (see [simulator](tools/hud_sim/README_EN.md)).

| |
|---|
| ![Example 1](docs/screens/hud01.png) |
| ![Example 2](docs/screens/hud02.png) |
| ![Example 3](docs/screens/hud03.png) |
| ![Example 4](docs/screens/hud04.png) |

## BLE CAN input

The HUD scans for `S3-CAN-Sniffer` when TWAI0 is idle. The sniffer needs the ACL protocol from firmware 2.6.0 or later. The onboard C6 needs an ESP-Hosted firmware with Bluetooth HCI support. The client subscribes to frames on `…0008`, writes its ACL to `…0007`, reads it back, and repeats this after reconnect. Look for `[BLE] ACL verified` at 115200 baud.

Wired CAN0 takes precedence and releases the BLE fallback after one second without data. Optional CAN1 continues receiving engine data. SD replay takes precedence at boot. Turn demo mode off to display live data.

Set the peer name in `src/Settings.h` (snifferName). For a secured sniffer, add `#define BLE_PASSKEY 123456` with your own six-digit code to `secrets.h` next to the .ino file. Write it as a decimal integer without leading zeros and rebuild. The supplied binary targets sniffers without mandatory PIN pairing.

**Upgrading from 0.2.6.** Keep a copy of your camera database. Select **Flash Size → 32 MB**, **Partition Scheme → Custom** and upload the sketch over USB–UART once, using the included partitions.csv next to the .ino. FFat moves to a new address. Prepare it in the portal if necessary and upload cams.bin again. Replay files reside on a separate microSD. Later compatible firmware images can be installed via OTA.

## Display and architecture

| Area | What it shows |
| --- | --- |
| Left | A schematic BAP maneuver, distance, progress, current and next streets, and lane guidance. The body view takes over while a door, tailgate, or hood is open. |
| Center | Vehicle speed and primary and secondary traffic signs. A matching camera record adds an alert above the speed. |
| Right | Your car, green Lane Assist lines when the lane is recognized, Side Assist, ACC target and set speed. The car uses intermediate steering poses and shows brake lights, turn signals and reverse lights. |
| Bottom | RPM, oil and coolant temperatures, and engine load. MLB Evo adds torque in N·m. MQB shows boost in bar. |

On the board, TWAI feeds the shared CAN decoder. LVGL draws RGB565 into PSRAM, the P4 hardware JPEG encoder compresses the frame, and USB Host sends it to the display. The simulator feeds the same decoder from a log and draws with the same LVGL code. Windows displays the frame in its window and can also send JPEG over HID. The handshake and packet format are shared in [TrofeoProtocol.h](src/TrofeoProtocol.h).

The Thermalright driver uses TinyUSB Host from Arduino‑ESP32 3.3.12. The bundled TinyUSB [usbh.c](src/tinyusb_host/usbh.c) (commit `88c7f0b81`) enables raw endpoint completion callbacks for 512-byte reports. Check for `[USB] Thermalright handshake OK` and `[USB] First JPEG sent` in the serial console at 115200 baud.

| Path inside `HUD_P4_Waveshare/` | Purpose |
| --- | --- |
| [HUD_P4_Waveshare.ino](HUD_P4_Waveshare.ino) | TWAI, JPEG, USB Host and startup |
| [src/Settings.h](src/Settings.h) | Platform, GPIO pins, CAN bit rates and defaults |
| [src/HudCan.cpp](src/HudCan.cpp) | CAN, BAP and PSD decoding shared by both builds |
| [src/HudView.cpp](src/HudView.cpp) | LVGL rendering and demo mode |
| [src/CameraTracker.cpp](src/CameraTracker.cpp) | CAM1 validation and camera lookup |
| [src/Portal.cpp](src/Portal.cpp) | Settings portal, NVS, camera upload and OTA |
| [arduino_libraries/lv_conf.h](arduino_libraries/lv_conf.h) | Shared LVGL configuration |
| [tools/hud_sim/](tools/hud_sim/) | Windows simulator, headless build and synthetic logs |

## Alternative displays

**MIPI DSI.** A compatible MIPI DSI panel can replace the Thermalright display, including a panel with touch. Check the selected panel's pinout and power requirements, add its controller initialization, and connect LVGL output to DSI. Touch uses a separate controller interface, typically I²C. The included display driver targets the Thermalright TROFEO.

**Another USB display.** For a display with its own protocol, start by capturing traffic between the vendor application and the display in Wireshark using USBPcap. For the TROFEO, we examined the USB descriptors and HID endpoints, separated the startup handshake from the frame stream, and identified the transport format: JPEG with a frame header, split into 512-byte reports. We tested frame delivery from the Windows simulator, ported the exchange to TinyUSB HS Host, and confirmed the handshake and first frame on the ESP32-P4. Repeat these steps to identify the new model's commands, image format, and packet sizes. See [TrofeoProtocol.h](src/TrofeoProtocol.h) for the TROFEO format and [Trofeo.cpp](src/Trofeo.cpp) for the board driver.

**USB library changes.** We enabled `CFG_TUH_API_EDPT_XFER` in the project’s bundled TinyUSB Host for direct HID endpoint transfers. The driver sends 512-byte reports with `tuh_edpt_xfer()` and receives the result code and actual transfer length in the completion callback. The sketch includes this change, so the installed Arduino‑ESP32 package requires no manual patch. When adapting another USB display, use the capture to decide whether the stock driver is sufficient or needs a similar change. For DSI, add a driver for the selected panel and, if present, its touch controller. [Bundled TinyUSB Host](src/tinyusb_host/usbh.c)

## Wiring

| Channel | ESP32‑P4 RX ← transceiver RXD | ESP32‑P4 TX → transceiver TXD | Default |
| --- | --- | --- | --- |
| TWAI0, MLB Evo Infotainment CAN or MQB Comfort CAN | GPIO20 | GPIO21 | 500 kbit/s, enabled |
| TWAI1, optional engine bus | GPIO22 | GPIO23 | 500 kbit/s, disabled |

Both channels use `TWAI_MODE_LISTEN_ONLY`. TWAI1 needs its own transceiver and `engineCanEnabled = true` in [Settings.h](src/Settings.h). Its decoder accepts only the engine IDs identified below. Depending on the vehicle and gateway, these messages can also appear on TWAI0.

For a TJA1051T/3, connect VCC to 5 V, VIO and S to 3.3 V for hardware Silent mode and use a common ground. Connect CANH and CANL to the corresponding lines of the selected bus. A tap into an already terminated vehicle bus needs no additional 120 Ω termination. [TJA1051 datasheet](https://www.nxp.com/docs/en/data-sheet/TJA1051.pdf)

The top USB‑C port goes through a USB-to-UART bridge for flashing and Serial at 115200 baud. Connect the display to the separate **4-pin USB OTG HS** header (`V D− D+ G`, MX1.25) using a USB-A female adapter. Use a 5 V supply with sufficient current or a self-powered USB hub. [Waveshare schematic](https://files.waveshare.com/wiki/ESP32-P4-WIFI6/ESP32-P4-WIFI6-datasheet.pdf)

## Build and platform selection

1. Install **Arduino‑ESP32 3.3.12** and **LVGL 8.4.0** in Arduino IDE.
2. Copy [lv_conf.h](arduino_libraries/lv_conf.h) next to the `lvgl` library folder under `<sketchbook>/libraries/`. The build requires `LV_COLOR_DEPTH=16`, `LV_COLOR_16_SWAP=0` and `LV_DRAW_COMPLEX=1`.
3. Open [HUD_P4_Waveshare.ino](HUD_P4_Waveshare.ino) and select the following options.

| Arduino IDE option | Value |
| --- | --- |
| Board | ESP32P4 Dev Module |
| Chip Variant | `v3.00 or newer` for silicon ≥ v3.00, `Before v3.00` for earlier silicon |
| Flash Size | 32 MB |
| Partition Scheme | **Custom** · `partitions.csv` |
| PSRAM | Enabled |
| USB Mode | Hardware CDC and JTAG |
| USB CDC On Boot | Disabled |
| Upload Mode | UART0 / Hardware CDC |

To build for **MQB**, change the default in [src/Settings.h](src/Settings.h) and rebuild.

```cpp
#define HUD_PLATFORM HUD_PLATFORM_MQB
```

**MLB Evo** uses `HUD_PLATFORM_MLB_EVO`. With Arduino CLI you can override the source default using `--build-property compiler.cpp.extra_flags=-DHUD_PLATFORM=HUD_PLATFORM_MQB`. The boot banner shows the selected platform. Use the vehicle bus that supplies the messages in the selected map.

## Settings portal, cameras and OTA

If the portal reports that FATFS is unavailable, use the camera partition preparation button. After confirmation the sketch attempts to mount `ffat` with formatting enabled. Files in this partition may be erased. Then upload `cams.bin`.

Join **HUD-P4** with the default password **HUDp4-setup** and open [192.168.4.1](http://192.168.4.1/). The SSID and password are in [Settings.h](src/Settings.h). Settings are saved to NVS. Wi‑Fi shuts down after five minutes or about one second of continuously nonzero vehicle speed. An upload in progress can extend the portal session while stationary.

| Setting | Behavior |
| --- | --- |
| Demo and arrows | Demo is off and the arrows are green by default. Amber is available. Hazards are red. |
| Streets and cameras | Enabled by default. A camera type mask of `1` selects type 0 (fixed cameras). |
| Frame rate and JPEG | Defaults are 10 FPS and quality 85. Ranges are 1–25 FPS and 40–95. |

Upload `cams.bin` in CAM1 format (up to 8 MiB). The portal validates the header, file length and record order, stores it as `/cams.bin` in flash FATFS, and loads it into PSRAM. Detection uses a fresh GNSS fix, heading and speed, with a base look-ahead of 200–600 m and a heading tolerance of 50°. [CAM1 format and converter](https://github.com/WARMW00D/HUD-Audi-A4-B9-MLB-Evo-Waveshare-ESP32-S3-Touch-LCD-3.49/blob/main/docs/cams_format.md)

For OTA, export the compiled binary from Arduino IDE and upload **`HUD_P4_Waveshare.ino.bin`** for your chosen platform and silicon revision. The app slots, NVS and FATFS use separate partitions. Wi‑Fi runs through the onboard ESP32‑C6 over SDIO and requires compatible ESP‑Hosted Slave firmware. [Waveshare resources](https://docs.waveshare.com/ESP32-P4-WIFI6/Resources-And-Documents)

## CAN replay from microSD

1. Create a `replay` directory in the root of a FAT32 microSD card and copy in `.txt` logs in the desktop simulator format. Use [demo_can_log.txt](tools/hud_sim/samples/demo_can_log.txt) for a smoke test.
2. Insert the card into the Waveshare ESP32‑P4‑WIFI6 slot and restart the HUD. Serial at 115200 shows the current file, for example `[Replay] /replay/can_log_0001.txt`.
3. To return to live CAN, remove the card with the board powered off and start the HUD again.

Replay takes priority over live CAN and demo mode. The HUD streams files in filename order and passes frames directly to its decoder. Millisecond timestamps set the pace. The folder repeats after the last file. If no readable logs are present, the HUD starts in its usual mode.

A valid line looks like `1158817 S 0BF 8 25 01 FE 03 D8 7E 7D 00`. Types `S` and `X` mark standard and extended CAN IDs. The reader skips malformed lines. Decoding uses the MLB Evo or MQB profile selected at build time.

## Desktop simulator

In simulator 2.9.6 the Windows preview paints each complete HUD frame directly, avoiding the black flash between frames. The **English / Русский** toolbar button switches the window and HUD labels during playback and saves the choice. [Simulator guide](tools/hud_sim/README_EN.md)

The archive contains `tools\hud_sim\bin\hud_sim.exe` for MLB Evo and `tools\hud_sim\bin\hud_sim_mqb.exe` for MQB. Open a CAN log or a trip folder, select playback speed and seek on the timeline. You can load CAM1, use the demo, or save a 1280×480 PNG or record an MP4. Enable **USB display** in the Windows window to mirror the image onto a Thermalright connected to the PC.

Building requires CMake 3.20+, Git and a C/C++17 toolchain. `tools\hud_sim\build_win.bat` uses the platform in `Settings.h`. The following commands create a separate MQB build from the project root.

```bat
cmake -S tools/hud_sim -B tools/hud_sim/build-mqb -DHUD_PLATFORM=MQB
cmake --build tools/hud_sim/build-mqb --config Release --parallel
```

Use `-DHUD_PLATFORM=MLB_EVO` for a dedicated MLB Evo build. On Linux, macOS or WSL, `tools/hud_sim/build_headless.sh` builds `hud_shot` for exporting a frame from a log or the demo. The first build downloads LVGL 8.4.0 unless you set `-DLVGL_DIR=...`. [Simulator guide in English](tools/hud_sim/README_EN.md)

## CAN reference

The tables list the fields the decoder reads. `start:length` is the zero-based starting bit and width. Bit 0 is the least significant bit of the first byte, in little-endian order. Standard messages use 11-bit IDs and must have an eight-byte payload. BAP uses extended IDs and a variable payload length. When a signal expires, its display falls back to `--`, an inactive indicator, or no target, as appropriate.

### Frames shared by MLB Evo and MQB

| ID | Name / role | Fields, conversion and use | Fresh for |
| --- | --- | --- | ---: |
| `0x030B` | Kombi_01 | `24:9` — vehicle speed, 1 km/h per count. Feeds the display, camera lookup and portal. | 2 s |
| `0x0086` | LWI_01 | `16:13` magnitude ×0.1°, `29:1` negative sign, `15:1` invalid flag. An invalid flag or magnitude >8000 resets the angle. Controls the car pose when lane lines are absent. | 0.5 s |
| `0x0366` | Blinkmodi_02 | `23:1` left, `24:1` right, `20:1` hazards. Both turn flags also activate hazards. The HUD generates the blink timing. | 1.2 s |
| `0x0106` | ESP_05 | `26:1` pedal flag, `59:1` brake-light flag, `16:10` pressure as `raw × 0.3 − 30` bar. Either flag or pressure >5 bar turns on the brake lights in the view. | 0.8 s |
| `0x0583` | ZV_02 | Bits 24–28 are front left, front right, rear left, rear right, and tailgate open. | 1.5 s |
| `0x065A` | BCM_01 | `31:1` indicates an open hood. | 3 s |
| `0x0397` | LDW_02 | `38:2` left line, `36:2` right line, `62:1` overall active flag. Code 2 draws a green line. Code 3 uses the same color if the line remains active. Both are cleared if bit 62 is zero and neither line has code 2. | 1.5 s |
| `0x030F` | SWA_01 | Bits 26/27 are left information/warning, bits 42/43 are right. Either bit lights the corresponding red chevron. | 1 s |
| `0x0181` | VZE_01 | Primary and two secondary signs at `11:8`, `19:8`, `27:8`. Suppression bits 50, 51 and 9 respectively follow the Python prototype. | 1.5 s |
| `0x029C` | VZE_02 | Two additional signs at `11:8` and `19:8`, suppressed by bits 63 and 8. | 1.5 s |
| `0x0486` | NavPos_01 | `0:27` latitude and `27:28` longitude, both scaled by 10⁻⁶ degree. Bits 55 (south) and 56 (west) give the signs. `62:2` >0 indicates a fix. | 1.5 s |
| `0x0484` | NavData_01 | `50:12` GNSS heading ×0.1°. Counts ≥3600 are invalid. A speed-camera alert needs fresh position and heading. | 1.5 s |
| `0x0640` | Engine temperatures | Oil `16:8` as `raw − 60` °C. Skip code 194 and codes >200. Coolant `24:8` as `raw × 0.75 − 48` °C rounded, valid from −45 to 150 °C. Also accepted on TWAI1. | 5 s |
| `0x0391` | OBD_Calc_Load_Val | `0:8` engine load as `raw × 100 / 255` %, rounded to an integer. Also accepted on TWAI1. | 1.5 s |

### MLB Evo frames

| ID | Name / role | Fields, conversion and use | Fresh for |
| --- | --- | --- | ---: |
| `0x0394` | WBA_03 | `12:4` selector position. Value 2 turns on the white reversing lights. | 1 s |
| `0x02A6` | ACC_12 | `12:10` set speed ×0.32 km/h. `0x3FF` means unavailable. `0:5` alternate speed-limit code for VZE. `22:10` unitless target index, values 1–1021. `45:2` = 2 raises a target warning. | 1 s |
| `0x02A8` | ACC_14 | `16:3` ACC status (2 standby, 3 active, 4 pedal override). `54:9` target distance in meters, valid 1–510. If distance is absent, the ACC_12 index controls the target position without a conversion to meters. | 1 s |
| `0x00A8` | Engine RPM | `48:16` ×0.25 rpm, rounded to an integer. Also accepted on TWAI1. | 1.5 s |
| `0x00A7` | Engine torque | `22:10` − 509 N·m, valid from −509 to 509 N·m. Also accepted on TWAI1. | 1.5 s |

### MQB frames

The map comes from the original Python simulator’s `can_replay.py`. The analysis of Octavia and Passat logs in the Waveshare 3.49 project documents the `0x030C` set-speed and status fields. The target index, warning field and boost are prototype mappings whose availability and interpretation can vary by vehicle and Comfort CAN configuration.

| ID | Name / role | Fields, conversion and use | Fresh for |
| --- | --- | --- | ---: |
| `0x030C` | ACC_02 | `12:10` set speed ×0.32 km/h. `0x3FF` means unavailable. `61:3` status (2 standby, 3 active, 4 pedal override). `24:10` relative index, valid 1–1021 with no units. `46:2` = 2 raises a target warning in the Python prototype. | 1 s |
| `0x02A7` | Fallback ACC status | Bit 58 gives status 3 when set and 2 when clear. This Octavia-log heuristic applies only when there is no fresh `0x030C`. | 1 s |
| `0x0107` | RPM / BOOST | `24:12` ×3 rpm. `39:9` ×0.01 bar. Counts ≥500 are hidden. Also accepted on TWAI1. | 1.5 s |

The Waveshare 3.49 project uses an experimental MQB target field at `45:2`. P4 follows the original Python simulator’s `46:2` mapping. The MQB display uses a relative target index. A verified MQB reverse signal is still pending. MQB uses the shared VZE and PSD frames for traffic signs, without the MLB Evo alternate code from ACC_12.

### PSD on both platforms

| ID | Name / role | Fields used |
| --- | --- | --- |
| `0x0462` | PSD_04 — road segment | `0:6` segment ID (≥2), `6:6` previous segment, `12:7` length in steps of 2, `19:3` road category, `43:1` urban flag. |
| `0x0463` | PSD_05 — position | `0:6` current segment and `6:7` remaining length in steps of 2. Position expires after 3 s. |
| `0x0464` | PSD_06 — limit record | `0:3` mux = 2, `21:2` record type. Type 1 uses `3:6` segment, `9:7` offset in steps of 2, `16:5` speed code. Type 2 uses `56:3` category and `16:5` local baseline limit. Conditional records are filtered using `29:10`, `39:5`, and `44:5`. |

PSD codes 1–22 map to 5, 5, 10, 15, 20, 25, 30, 35, 40, 45, 50, 60, 70, 80, 90, 100, 110, 120, 130, 140, 150 and 160 km/h. Code 23 ends the explicit limit record. If no baseline is broadcast, the three road categories fall back to 60/90/110 km/h. Segment records are kept for up to 30 s and the last explicit limit can be held for 3 s. A primary VZE sign takes precedence over PSD. VZE codes 1–30 are multiplied by 5. Unique secondary VZE signs rotate every 2.5 s.

On MLB Evo, a nonzero primary VZE code above 30 can use a fresh alternate ACC_12 limit code. Codes 0–28 map to 0, 5, 7, 10, 15, 20, 25, 30, 35, 40, 45, 50, 55, 60, 65, 70, 75, 80, 85, 90, 95, 100, 110, 120, 130, 140, 150, 160 and 200 km/h. Code 29 is unavailable, 30 is 250 km/h, and 31 draws end of restriction. PSD is used if no VZE sign is selected.

### BAP Navigation_SD on both platforms

The decoder accepts extended IDs `0x17333210` and `0x17333211`, LSG `0x32`, and opcodes 3 and 4. A message can be sent in one frame or fragmented. Each ID provides four independent reassembly channels with payloads up to 512 bytes. A wrong fragment sequence or a gap longer than 1 s resets that assembly. A valid maneuver or distance can start the display while route status is unknown. An explicit stop message clears the route state. In a single frame, the first two bytes are the BAP header in big-endian order. A fragmented message starts with two bytes containing a 12-bit length and channel, followed by the two header bytes. A continuation carries the sequence number modulo 16 in the low nibble of the first byte, followed by payload.

| Function | Payload fields used |
| --- | --- |
| `0x11` RouteGuidance | Byte 0 = 1 starts guidance. Any other value clears it. |
| `0x12` DistanceToManeuver | Bytes 0–3 contain distance in tenths. Byte 4 selects m, km, yd, ft, mi, or quarter miles (codes 0–5). Byte 5 enables progress from byte 6 (0–100). The lowest bit of byte 7 qualifies distance. The old distance is held for up to 6 s after an invalid report, with a maximum age of 60 s. |
| `0x13` CurrentStreet | First byte is the UTF‑8 string length. The current street is shown to the right of the distance and arrow. |
| `0x14` TurnToInfo | The first string uses the same length prefix, and its street name is shown at the top. |
| `0x17` ManeuverDescriptor | Bytes 0/1 are the current maneuver’s `MainElement` and `Direction`. Byte 2 is Z-level. Byte 3 counts up to 16 `Sidestreets` bearings for the same maneuver. P4 uses the type, direction, and available side streets. |
| `0x18` LaneGuidance | Up to eight lanes. Each lane uses the primary direction, additional directions and a guidance recommendation. Type `0x19` is hidden. |
| `0x3D` LaneGuidance2 | Up to 16 lanes, including the indexed format. Uses two directions, additional branches and the two recommendation nibbles. Type `0x17` is hidden. |

For lane functions, status 0 clears the lanes and status 1 refreshes an existing list. Lane information expires after 60 s. Direction code `0xFF` is skipped in lane fields. Recommendation codes 1 and 2 highlight the lane.

In the original simulator’s reference, each `Direction` increment is 360°/256. Straight is `0x00`, 45° left `0x20`, 90° left `0x40`, backward `0x80`, 90° right `0xC0`, and 45° right `0xE0`. P4 maps ordinary arrows into seven groups using the magnitude of the signed count (≤12, ≤46, ≤90 and >90). Roundabouts use the exit angle directly.

| `MainElement` | Meaning and behavior on P4 |
| --- | --- |
| `0x00`, `0x01` | No symbol or information. They cannot start guidance by themselves. |
| `0x09`, `0x0A` | Route calculation or recalculation. Keeps a previously received maneuver. |
| `0x0B–0x14`, `0x1C` | Follow, change lane, turn, exit, service road, fork and prepare turn. Direction and available lanes select the geometric layout and arrow. |
| `0x15`, `0x16` | Roundabout for right- or left-hand traffic. `Direction` specifies the exit bearing. |
| `0x1A`, `0x1B` | Roundabout exit for right- or left-hand traffic. P4 retains the ring and draws an exit branch. |
| `0x1D` | Roundabout ahead. The HUD shows the approach. |
| `0x19`, `0x1F` | U-turn and prepare U-turn. Left when `Direction ≤ 0x80`, otherwise right. |
| Other types | Generic layout based on `Direction` when available, including squares, special turns and destination bearings. |

## Verification and credits

- **WARMW00D** — HUD project author, hardware choices, display requirements and feedback from vehicle tests.
- **ChatGPT (OpenAI)** — contributed to the joint Python simulator, ported graphics and decoding to C++/LVGL, developed the Windows simulator with USB output, and helped document the project.
- The project grew out of the jointly developed **HUD P4 Simulator for Python 3.10**, version **0.2.58**. It supplied the layout, Avant artwork, maneuver geometry, demo behavior, CAN fields and Thermalright protocol. The signal map was checked against `can_replay.py`, `nav_bap.py` and the original `NAV_MANEUVER_CODES.md` (BAP Function Catalogue Navigation_SD LAH V2.80). [Waveshare 3.49](https://github.com/WARMW00D/HUD-Audi-A4-B9-MLB-Evo-Waveshare-ESP32-S3-Touch-LCD-3.49) · [SuperMini2](https://github.com/WARMW00D/HUD-MLB-Evo-MQB-ESP32-S3-SuperMini2-LCD-2.79-NV3007)
- Both firmware profiles compile for both ESP32‑P4 revisions. The Windows x64 applications are cross-compiled. Decoding and rendering were checked on Linux with synthetic logs. Live MQB reception on the P4, the physical USB display, and the portal on the onboard C6 still need bench testing. The Noto Sans license is in [NotoSans-LICENSE.txt](NotoSans-LICENSE.txt).

Version **0.2.1** ports the lane, exit, roundabout and U-turn geometry, ACC layout, typography and single-row telemetry from Python v0.2.58. The optional `hud_parity` target draws fifteen scenarios for comparison with Python reference frames. Polygon rasterization uses Pillow 11.1.0 code. [Pillow license](Pillow-LICENSE.txt)
