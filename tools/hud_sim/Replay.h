#pragma once
#include "CameraTracker.h"
#include "CanLog.h"
#include "HudView.h"
#include "Settings.h"
#include <array>
#include <filesystem>
#include <vector>

class Replay {
public:
    static constexpr int width = hudConfig::width, height = hudConfig::height;

    bool begin();
    bool open(const std::filesystem::path &path);
    bool openCameras(const std::filesystem::path &path);
    void demo();
    void seek(uint32_t ms);
    void advance(uint32_t ms);
    bool saveBmp(const std::filesystem::path &path) const;

    bool isDemo() const { return files.empty(); }
    uint32_t position() const { return now; }
    uint32_t duration() const { return isDemo() ? hudDemoDurationMs : frames.back().time; }
    const std::filesystem::path &file() const;
    const lv_color_t *pixels() const { return framebuffer.data(); }
    const HudState &state() const { return shown; }
    void redraw();
    void setAnimationTime(uint32_t ms) { useAnimationTime=true; animationTime=ms; }

    PreferencesHud preferences{false, hudConfig::amberTurnArrows, true, true,
                               hudConfig::framesPerSecond, hudConfig::jpegQuality, 1};

private:
    using Frame = canLog::Frame;
    struct File {
        std::filesystem::path name;
        uint32_t start;
    };

    static bool load(const std::filesystem::path &path, std::vector<Frame> &frames);
    void feed(uint32_t until);
    void tick(uint32_t at);
    void reset();

    std::array<lv_color_t, width * height> framebuffer{};
    HudState shown, signal;
    std::vector<Frame> frames;
    std::vector<File> files;
    std::vector<CameraRecord> cameras;
    CameraTracker tracker;
    size_t nextFrame = 0;
    uint32_t now = 0, animationTime = 0;
    bool useAnimationTime = false;
    uint64_t nextSignal = 0, nextPicture = 0;
};
