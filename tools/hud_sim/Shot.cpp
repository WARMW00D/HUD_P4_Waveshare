#include "Replay.h"
#include <charconv>
#include <iostream>

#ifdef _WIN32
int wmain(int argc, wchar_t **argv) {
#else
int main(int argc, char **argv) {
#endif
    if (argc < 4 || argc > 5) {
        std::cerr << "Usage: hud_shot <log.txt|trip-folder|--demo> <time-ms> <frame.bmp> [cams.bin]\n";
        return 2;
    }
    uint32_t ms = 0;
    const auto value = std::filesystem::path(argv[2]).u8string();
    auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), ms);
    if (error != std::errc{} || end != value.data() + value.size()) {
        std::cerr << "Expected time in milliseconds.\n";
        return 2;
    }
    static Replay replay;
    if (!replay.begin()) return 1;
    if (std::filesystem::path(argv[1]) != "--demo" && !replay.open(argv[1])) {
        std::cerr << "No valid CAN frames in input.\n";
        return 1;
    }
    if (argc == 5 && !replay.openCameras(argv[4])) {
        std::cerr << "Cannot read a valid CAM1 database.\n";
        return 1;
    }
    replay.seek(ms);
    if (!replay.saveBmp(argv[3])) {
        std::cerr << "Cannot write BMP.\n";
        return 1;
    }
    const auto &hud = replay.state();
    std::cout << "time_ms=" << replay.position() << " speed=" << hud.speed
              << " lanes=" << unsigned(hud.nav.laneCount) << " camera_m=" << hud.cameraDistance << '\n';
}
