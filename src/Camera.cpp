#include "Camera.h"
#include <Arduino.h>
#include <FFat.h>
#include <esp_heap_caps.h>
#include <esp_partition.h>
#include <algorithm>
#include <atomic>

namespace {
constexpr const char *dbPath = "/cams.bin", *backup = "/cams.bak";
struct Database { CameraRecord *records = nullptr; uint32_t count = 0, date = 0; };
Database db;
std::atomic<SemaphoreHandle_t> dbLock{nullptr};
bool mounted;
CameraTracker tracker;

bool readDb(const char *path, Database &result) {
    File f = FFat.open(path, FILE_READ);
    CameraHeader h{};
    if (!f || f.read(reinterpret_cast<uint8_t *>(&h), sizeof(h)) != sizeof(h) ||
        !cameraHeaderValid(h, f.size())) return false;
    auto *records = static_cast<CameraRecord *>(heap_caps_malloc(
        h.count * sizeof(CameraRecord), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!records) return false;
    for (uint32_t i = 0; i < h.count;) {
        size_t rows = std::min<uint32_t>(h.count - i, 512);
        if (f.read(reinterpret_cast<uint8_t *>(records + i), rows * sizeof(CameraRecord)) != rows * sizeof(CameraRecord)) {
            free(records);
            return false;
        }
        i += rows;
        delay(1);
    }
    if (!cameraRecordsValid(records, h.count)) { free(records); return false; }
    result = {records, h.count, h.date};
    return true;
}

void activate(Database next) {
    auto lock = dbLock.load();
    xSemaphoreTake(lock, portMAX_DELAY);
    auto old = db.records;
    db = next;
    tracker.reset();
    xSemaphoreGive(lock);
    free(old);
}

bool blankPartition() {
    // Format only erased flash. A partition with existing data is left alone.
    const esp_partition_t *part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_FAT, "ffat");
    if (!part) return false;
    uint8_t data[512];
    for (size_t pos = 0; pos < part->size; pos += sizeof(data)) {
        if (esp_partition_read(part, pos, data, sizeof(data)) != ESP_OK) return false;
        for (auto byte : data) if (byte != 0xff) return false;
        if (pos % 65536 == 0) delay(1);
    }
    return true;
}

bool mountDatabase(bool allowFormat) {
    mounted = FFat.begin(allowFormat);
    Serial.printf("[FATFS] ffat %s\n", mounted ? "ready" : "unavailable");
    if (!mounted) return false;
    FFat.remove(cameraStage);
    Database next;
    if (readDb(dbPath, next)) {
        FFat.remove(backup);
    } else if (readDb(backup, next)) {
        FFat.remove(dbPath);
        FFat.rename(backup, dbPath);
    }
    if (next.records) activate(next);
    return true;
}

} // namespace

bool cameraStorageBegin() {
    auto lock = xSemaphoreCreateMutex();
    if (!lock) return false;
    dbLock.store(lock);
    // Mounting wear levelling may initialize metadata even when mounting FAT fails.
    return mountDatabase(blankPartition());
}

bool cameraStorageRecover() {
    return dbLock.load() && !mounted && mountDatabase(true);
}

bool cameraStorageReady() { return mounted; }
uint32_t cameraCount() { return db.count; }
uint32_t cameraDate() { return db.date; }

bool cameraCommit() {
    if (!mounted) return false;
    Database next;
    if (!readDb(cameraStage, next)) return false;
    const bool hadOld = FFat.exists(dbPath);
    if (hadOld && FFat.exists(backup) && !FFat.remove(backup)) { free(next.records); return false; }
    if (hadOld && !FFat.rename(dbPath, backup)) { free(next.records); return false; }
    if (!FFat.rename(cameraStage, dbPath)) {
        if (hadOld) FFat.rename(backup, dbPath);
        free(next.records);
        return false;
    }
    activate(next);
    FFat.remove(backup);
    return true;
}

void cameraUpdate(HudState &s, uint32_t now, uint16_t mask) {
    auto lock = dbLock.load();
    if (!lock || xSemaphoreTake(lock, 0) != pdTRUE) return;
    tracker.update(db.records, db.count, s, now, mask);
    xSemaphoreGive(lock);
}
