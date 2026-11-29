#pragma once
#include "HudCan.h"
#include <stddef.h>

constexpr size_t cameraMaxBytes = 8 * 1024 * 1024;
struct CameraRecord { float latitude, longitude; uint16_t heading; uint8_t limit, type; };
static_assert(sizeof(CameraRecord) == 12, "CAM1 layout");
struct CameraHeader { char magic[4]; uint32_t count, date, reserved; };
static_assert(sizeof(CameraHeader) == 16, "CAM1 header");

bool cameraHeaderValid(const CameraHeader &header, size_t bytes);
bool cameraRecordsValid(const CameraRecord *records, uint32_t count);

class CameraTracker {
public:
    void reset();
    void update(const CameraRecord *records, uint32_t count, HudState &state, uint32_t now, uint16_t mask);

private:
    const CameraRecord *indexedRecords=nullptr;
    uint32_t indexedCount=0;
    bool legacySort=false;
    int active = -1, candidate = -1, lastLimit = 0;
    bool lastRear = false;
    float lastDistance = 0;
    uint32_t candidateAt = 0, lastAt = 0;
    struct Course { float angle; uint32_t time; };
    Course course[12]{};
    unsigned cursor = 0, courseCount = 0;
    double lastLat = 91, lastLon = 181;
    uint32_t lastFixChange = 0;
};
