#include "Replay.h"
#include <algorithm>
#include <fstream>
#include <limits>
#include <string>

namespace {
void put(std::ostream &out, uint32_t value, int bytes) {
    for (int i = 0; i < bytes; ++i) {
        out.put(static_cast<char>(value & 255));
        value >>= 8;
    }
}
} // namespace

bool Replay::load(const std::filesystem::path &path, std::vector<Frame> &out) {
    std::ifstream input(path);
    if (!input) return false;
    std::string line;
    while (std::getline(input, line)) {
        Frame frame{};
        if (canLog::parse(line, frame)) out.push_back(frame);
    }
    if (input.bad() || out.empty()) return false;
    auto earlier = [](const Frame &a, const Frame &b) { return a.time < b.time; };
    if (!std::is_sorted(out.begin(), out.end(), earlier))
        std::stable_sort(out.begin(), out.end(), earlier);
    return true;
}

bool Replay::begin() {
    if (!hudViewBegin(framebuffer.data())) return false;
    demo();
    return true;
}

bool Replay::open(const std::filesystem::path &path) {
    namespace fs = std::filesystem;
    std::vector<fs::path> paths;
    std::error_code error;
    if (fs::is_directory(path, error)) {
        for (fs::directory_iterator it(path, error), end; it != end && !error; it.increment(error)) {
            if (it->is_regular_file(error) && it->path().extension() == ".txt")
                paths.push_back(it->path());
        }
        if (error) return false;
        std::sort(paths.begin(), paths.end());
    } else paths.push_back(path);

    std::vector<Frame> next;
    std::vector<File> sources;
    uint32_t lastRaw = 0;
    for (const auto &file : paths) {
        std::vector<Frame> chunk;
        if (!load(file, chunk)) continue;
        const auto firstRaw = chunk.front().time;
        uint64_t first = 0;
        if (!next.empty()) first = uint64_t(next.back().time) + (firstRaw > lastRaw ? firstRaw - lastRaw : 1);
        lastRaw = chunk.back().time;
        if (first + (lastRaw - firstRaw) > std::numeric_limits<uint32_t>::max()) return false;
        sources.push_back({file.filename(), static_cast<uint32_t>(first)});
        for (auto &frame : chunk) {
            frame.time = static_cast<uint32_t>(first + (frame.time - firstRaw));
            next.push_back(frame);
        }
    }
    if (next.empty()) return false;
    frames.swap(next);
    files.swap(sources);
    seek(0);
    return true;
}

bool Replay::openCameras(const std::filesystem::path &path) {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input) return false;
    const auto length = input.tellg();
    if (length < 0) return false;
    input.seekg(0);
    CameraHeader header{};
    if (!input.read(reinterpret_cast<char *>(&header), sizeof(header)) ||
        !cameraHeaderValid(header, static_cast<size_t>(length))) return false;
    std::vector<CameraRecord> records(header.count);
    if (!input.read(reinterpret_cast<char *>(records.data()), header.count * sizeof(CameraRecord)) ||
        !cameraRecordsValid(records.data(), header.count)) return false;
    cameras.swap(records);
    if (!isDemo()) seek(now);
    return true;
}

void Replay::reset() {
    hudCanReset();
    tracker.reset();
    signal = shown = HudState{};
    nextFrame = 0;
    now = 0;
    nextSignal = nextPicture = 0;
}

void Replay::demo() {
    frames.clear();
    files.clear();
    seek(0);
}

void Replay::feed(uint32_t until) {
    while (nextFrame < frames.size() && frames[nextFrame].time <= until) {
        const auto &f = frames[nextFrame++];
        hudCanFrame(f.id, f.extended, f.bytes.data(), f.length, f.time);
    }
}

void Replay::tick(uint32_t at) {
    if (nextSignal == at) {
        feed(at);
        signal = hudCanSnapshot(at);
        nextSignal += 30;
    }
    if (nextPicture == at) {
        shown = signal;
        if (preferences.cameras)
            tracker.update(cameras.data(), static_cast<uint32_t>(cameras.size()), shown, at, preferences.cameraTypes);
        nextPicture += 1000 / preferences.fps;
    }
}

void Replay::seek(uint32_t target) {
    target = std::min(target, duration());
    reset();
    if (isDemo()) {
        const uint32_t warm = target - std::min(target, 700u);
        hudViewResetAnimation(useAnimationTime ? animationTime : warm);
        for (uint64_t t = warm; !useAnimationTime && t < target; t += 110) {
            auto state = hudDemo(static_cast<uint32_t>(t), preferences.english);
            if (!preferences.cameras) state.cameraDistance = -1;
            hudDraw(state, preferences, static_cast<uint32_t>(t));
        }
        now = target;
        redraw();
        return;
    }
    const uint32_t warm = target - std::min(target, 700u);
    hudViewResetAnimation(useAnimationTime ? animationTime : warm);
    while (std::min(nextSignal, nextPicture) <= target) {
        const auto at = static_cast<uint32_t>(std::min(nextSignal, nextPicture));
        const bool picture = nextPicture == at;
        tick(at);
        if (!useAnimationTime && picture && at >= warm) hudDraw(shown, preferences, at);
    }
    now = target;
    redraw();
}

void Replay::advance(uint32_t elapsed) {
    const auto target = static_cast<uint32_t>(std::min<uint64_t>(uint64_t(now) + elapsed, duration()));
    if (!isDemo()) {
        while (std::min(nextSignal, nextPicture) <= target)
            tick(static_cast<uint32_t>(std::min(nextSignal, nextPicture)));
    }
    now = target;
    redraw();
}

void Replay::redraw() {
    if (isDemo()) shown = hudDemo(now, preferences.english);
    else {
        feed(now);
        auto current = hudCanSnapshot(now);
        if (current.gpsFix && current.speed > 0) {
            current.cameraDistance = shown.cameraDistance;
            current.cameraLimit = shown.cameraLimit;
        }
        shown = current;
    }
    if (!preferences.cameras) shown.cameraDistance = -1;
    hudDraw(shown, preferences, useAnimationTime ? animationTime : now);
}

const std::filesystem::path &Replay::file() const {
    static const std::filesystem::path blank;
    if (files.empty()) return blank;
    auto next = std::upper_bound(files.begin(), files.end(), now,
        [](uint32_t time, const File &file) { return time < file.start; });
    return std::prev(next)->name;
}

bool Replay::saveBmp(const std::filesystem::path &path) const {
    // 32-bit, top-down BGRX. Width * 4 already meets the BMP stride rule.
    std::ofstream out(path, std::ios::binary);
    if (!out) return false;
    out.put('B').put('M');
    put(out, 54 + width * height * 4, 4);
    put(out, 0, 4);
    put(out, 54, 4);
    put(out, 40, 4);
    put(out, width, 4);
    put(out, static_cast<uint32_t>(-height), 4);
    put(out, 1, 2);
    put(out, 32, 2);
    put(out, 0, 4);
    put(out, width * height * 4, 4);
    for (int i = 0; i < 4; ++i) put(out, 0, 4);
    for (auto color : framebuffer) {
        put(out, color.ch.blue * 255 / 31, 1);
        put(out, color.ch.green * 255 / 63, 1);
        put(out, color.ch.red * 255 / 31, 1);
        put(out, 0, 1);
    }
    out.close();
    return bool(out);
}
