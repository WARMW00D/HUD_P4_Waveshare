# HUD P4 Simulator 2.9.6

The Windows preview shows the 1280 × 480 frame at native size when it fits in the window. To compare with the P4, use the same CAN log and vehicle platform (MLB Evo or MQB).

The 42-second demo follows a highway exit and a city right turn with matching lane guidance, speeds, and signals.

Invalid maneuver distance or explicit route calculation clears the previous lanes until a new valid lane array arrives. Ordinary maneuver changes retain the lanes. Navigation ellipses display as three dots. **Save PNG** and **Record MP4** share the folder selected on first use. Click **Stop MP4** to finish the video.

[Русский](README.md) · [Board documentation](../../README_EN.md)

The simulator plays CAN recordings on a 1280 × 480 HUD using the same LVGL 8.4.0 renderer, RGB565 assets, CAN decoder and CAM1 tracker as the P4 sketch. The default vehicle profile is MLB Evo for the Audi A4 B9/B9.5. An MQB executable is also included.

## Run on Windows x64

**Open log** and **Trip folder** use the last folder from which CAN logs were successfully opened. **Load CAM1** remembers the camera database folder separately. Both paths persist across restarts.

At startup the simulator automatically loads the last successfully opened CAM1 database and plays the last CAN log or trip folder from the beginning. Unavailable saved paths are skipped. Command-line inputs take priority for their respective types.

1. Extract the archive. From this folder, launch `bin\hud_sim.exe` for MLB Evo or `bin\hud_sim_mqb.exe` for MQB. Both start in demo mode.
2. Click **English** in the top toolbar. The window and HUD labels switch immediately. Click **Русский** to switch back. The simulator remembers the selection. Street names from recordings keep their original language.
3. Select **Open log** for one file or **Trip folder** to play a sequence. You can also drag files or a folder onto the window, or pass paths at launch.

```bat
bin\hud_sim.exe "D:\Logs\Trip" "D:\Cameras\cams.bin"
```

Version 2.9.6 draws each finished frame directly into the Windows preview to avoid a black flash during repainting.

### Playback and cameras

- Press **Space** to pause or resume. Use the timeline to seek, the **−10 s** and **+10 s** buttons to skip, and the speed list to change playback rate.
- **Streets**, **Cameras** and **Amber turn arrows** control the display. **Save PNG** or **Ctrl+S** saves a 1280 × 480 frame.
- Place a CAM1-format `cams.bin` beside the executable or select **Load CAM1**. Camera matching during replay requires GNSS data in the recording. Demo mode includes a sample warning.
- Try [the MLB Evo sample](samples/demo_can_log.txt) for turns, a roundabout and lanes, or [the MQB sample](samples/demo_can_log_mqb.txt) for ACC, RPM and boost.

A log line such as `1000 S 30B 8 00 00 00 5A 00 00 00 00` contains the timestamp in milliseconds, the ID format (`S` for standard or `X` for extended), the CAN ID, the payload length and the data bytes. Trip playback reads .txt files in filename order. If the next file restarts its clock, its first frame follows the previous file by 1 ms. Seeking reconstructs navigation and camera state from the recording.

### Thermalright USB display

Connect a Thermalright TROFEO 1280 × 480 to the PC. Close the vendor utility if it is using the display, then select **USB display**. The status bar shows the connection state. USB output starts disabled.

The simulator sends the current HUD frame during playback, demo and pause. Windows encodes JPEG and a separate thread handles USB at up to 10 frames per second with the default settings. Reconnecting the display resumes output. The HID protocol for `0416:5302` matches the P4 firmware.

## Build from source

Run these commands from this folder. Install CMake 3.20 or later, Git and a C++17 toolchain. On Windows, use a Visual Studio developer terminal with the Desktop development with C++ workload, or MinGW-w64.

```bat
build_win.bat
```

The result is `build\bin\hud_sim.exe`. CMake fetches LVGL 8.4.0 on the first build. To use a local checkout and a different sketch folder, run:

```bat
cmake -S . -B build "-DLVGL_DIR=D:\libs\lvgl" "-DHUD_DIR=D:\Projects\HUD_P4_Waveshare"
cmake --build build --config Release --parallel
```

For MinGW, add `-G "MinGW Makefiles"` to the configuration command. Use a fresh build directory when changing generators. The default LVGL configuration is `arduino_libraries/lv_conf.h` under `HUD_DIR`. Override it with `LV_CONF_PATH` if needed.

### Vehicle profile

The default comes from [Settings.h](../../src/Settings.h). To keep both builds, configure a separate directory for each profile.

```bat
cmake -S . -B build-mlb -DHUD_PLATFORM=MLB_EVO
cmake --build build-mlb --config Release --parallel
cmake -S . -B build-mqb -DHUD_PLATFORM=MQB
cmake --build build-mqb --config Release --parallel
```

Each build produces `bin\hud_sim.exe` in its own build directory.

### Headless rendering on Linux, macOS or WSL

```sh
sh build_headless.sh
./build/bin/hud_shot --demo 4100 demo.bmp
./build/bin/hud_shot samples/demo_can_log.txt 4200 log.bmp
./build/bin/hud_shot /path/to/trip 15000 frame.bmp /path/to/cams.bin
```

The second argument selects elapsed milliseconds. The tool reports time, speed, lane count and camera distance. The Linux renderer and language switching have been checked on rendered frames. The Windows x64 applications were cross-compiled. The repaint change still needs visual confirmation on Windows. TWAI reception, the Wi-Fi portal and OTA run on the board.

## Compare against Python 0.2.58

The `parity/reference` directory contains fifteen reference frames from the Python simulator converted to RGB565. Install Python, Pillow and NumPy to compare the four HUD regions.

```bat
cmake -S . -B build-parity -DHUD_PLATFORM=MLB_EVO
cmake --build build-parity --config Release --target hud_parity --parallel
python parity/compare.py build-parity/bin/hud_parity.exe
```

`exact` is the fraction of pixels matching in all three channels. `>16` is the fraction where at least one channel differs by more than 16 out of 255. `region MAE` is the largest mean absolute error across the four regions. The side-by-side image in `parity/Python_vs_ESP32-P4.png` shows the exit scene at 1:1 scale.
