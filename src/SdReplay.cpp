#include "SdReplay.h"
#include "CanLog.h"
#include "HudCan.h"

#include <Arduino.h>
#include <driver/sdmmc_host.h>
#include <esp_timer.h>
#include <esp_vfs_fat.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <string>
#include <strings.h>
#include <sys/stat.h>
#include <vector>

namespace {

constexpr char mountPath[] = "/hudsd";
constexpr char replayPath[] = "/hudsd/replay";
constexpr int sdPower = 45;
constexpr uint64_t restartPauseMs = 1000;

std::vector<std::string> paths;
size_t nextFile;
FILE *input;
uint32_t lineNumber;
uint32_t previousRaw;
uint64_t scheduledAt;
canLog::Frame frame;
bool queued, ended;
char readBuffer[4096];

uint64_t wallMs() {
    return static_cast<uint64_t>(esp_timer_get_time()) / 1000;
}

bool readFrame() {
    char line[160];
    while (fgets(line, sizeof(line), input)) {
        ++lineNumber;
        char *newline = strchr(line, '\n');
        if (newline) *newline = '\0';
        if (!newline && !feof(input)) {
            int ch;
            while ((ch = fgetc(input)) != '\n' && ch != EOF) {}
        } else if (canLog::parse(line, frame)) {
            return true;
        }
        if (lineNumber % 128 == 0) delay(1);
    }
    return false;
}

bool queueFile(bool continuing) {
    while (nextFile < paths.size()) {
        const auto &path = paths[nextFile++];
        input = fopen(path.c_str(), "r");
        if (!input) {
            Serial.printf("[Replay] Cannot open %s\n", path.c_str());
            continue;
        }
        setvbuf(input, readBuffer, _IOFBF, sizeof(readBuffer));
        lineNumber = 0;
        if (!readFrame()) {
            Serial.printf("[Replay] No readable CAN frames in %s\n", path.c_str());
            fclose(input);
            input = nullptr;
            continue;
        }
        if (continuing) scheduledAt += frame.time > previousRaw ? frame.time - previousRaw : 1;
        else scheduledAt = wallMs();
        previousRaw = frame.time;
        Serial.printf("[Replay] %s\n", path.c_str() + sizeof(mountPath) - 1);
        return true;
    }
    return false;
}

void listFiles() {
    DIR *dir = opendir(replayPath);
    if (!dir) return;
    while (auto *entry = readdir(dir)) {
        const char *name = entry->d_name;
        const size_t len = strlen(name);
        if (name[0] == '.' || len <= 4 || strcasecmp(name + len - 4, ".txt") != 0) continue;
        std::string path = std::string(replayPath) + "/" + name;
        struct stat info{};
        if (stat(path.c_str(), &info) == 0 && S_ISREG(info.st_mode)) paths.push_back(std::move(path));
    }
    closedir(dir);
    std::sort(paths.begin(), paths.end());
}

} // namespace

bool sdReplayBegin() {
    // Waveshare microSD uses the fixed IO_MUX pins of slot 0. C6 uses slot 1.
    pinMode(sdPower, OUTPUT);
    digitalWrite(sdPower, LOW);
    delay(20);
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.slot = SDMMC_HOST_SLOT_0;
    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = 4;
    esp_vfs_fat_sdmmc_mount_config_t options{};
    options.max_files = 3;
    sdmmc_card_t *card = nullptr;
    const esp_err_t error = esp_vfs_fat_sdmmc_mount(mountPath, &host, &slot, &options, &card);
    if (error != ESP_OK) {
        Serial.printf("[Replay] SD unavailable (%s); normal mode\n", esp_err_to_name(error));
        return false;
    }
    listFiles();
    queued = queueFile(false);
    if (!queued) {
        Serial.println("[Replay] No valid /replay/*.txt; normal mode");
        esp_vfs_fat_sdcard_unmount(mountPath, card);
    }
    return queued;
}

void sdReplayPoll() {
    if (ended) return;
    if (!queued) {
        if (wallMs() < scheduledAt + restartPauseMs) return;
        nextFile = 0;
        queued = queueFile(false);
        if (!queued) {
            ended = true;
            Serial.println("[Replay] SD playback stopped; reboot to retry");
            return;
        }
        hudCanReset();
    }

    unsigned batch = 0;
    while (queued && batch < 128 && scheduledAt <= wallMs()) {
        ++batch;
        hudCanFrame(frame.id, frame.extended, frame.bytes.data(), frame.length, static_cast<uint32_t>(scheduledAt));
        if (readFrame()) {
            // A few late lines can appear in captures from two channels.
            // Deliver them at the current log time and keep the timeline monotonic.
            if (frame.time > previousRaw) {
                scheduledAt += frame.time - previousRaw;
                previousRaw = frame.time;
            }
        } else {
            if (ferror(input)) Serial.println("[Replay] SD read error");
            fclose(input);
            input = nullptr;
            queued = queueFile(true);
            if (!queued) Serial.println("[Replay] End of folder");
        }
    }
}
