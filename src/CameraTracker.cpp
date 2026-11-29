#include "CameraTracker.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
constexpr float metre = 111320, radians = 0.01745329252f;
uint32_t cell(int lat, int lon) { return uint32_t(lat * 4096 + lon); }
uint32_t key(const CameraRecord &record) {
    return cell(int(double(record.latitude)*20),int(double(record.longitude)*20));
}
// Accept databases sorted by the earlier P4 importer as well as Python CAM1.
uint32_t legacyCell(int lat,int lon) {
    return uint32_t(lat*8192+lon)^0x80000000u;
}
uint32_t legacyKey(const CameraRecord &record) {
    return legacyCell(int(double(record.latitude)*20),int(double(record.longitude)*20));
}

float angleDiff(float a, float b) { return fabsf(fmodf(a - b + 540, 360) - 180); }
} // namespace

bool cameraHeaderValid(const CameraHeader &h, size_t bytes) {
    return !memcmp(h.magic, "CAM1", 4) && h.count && h.count <= (cameraMaxBytes - 16) / 12 &&
           bytes == 16 + h.count * 12;
}

bool cameraRecordsValid(const CameraRecord *records, uint32_t count) {
    bool standard=true, legacy=true;
    uint32_t previous=0,previousLegacy=0;
    for (uint32_t i = 0; i < count; ++i) {
        const auto &r = records[i];
        if (!std::isfinite(r.latitude) || !std::isfinite(r.longitude) || fabsf(r.latitude) > 90 ||
            fabsf(r.longitude) > 180 || (r.heading >= 360 && r.heading != 65535) ) {
            return false;
        }
        auto current=key(r),old=legacyKey(r);
        standard &= current>=previous;
        legacy &= old>=previousLegacy;
        previous=current; previousLegacy=old;
        if(!standard && !legacy)return false;
    }
    return true;
}

void CameraTracker::reset() { *this = CameraTracker{}; }

void CameraTracker::update(const CameraRecord *records, uint32_t count, HudState &s,
                           uint32_t now, uint16_t mask) {
    if (!count || !s.gpsFix || s.speed < 1 || !mask ||
        fabs(s.latitude) > 90 || fabs(s.longitude) > 180) return;
    if(indexedRecords!=records || indexedCount!=count) {
        indexedRecords=records; indexedCount=count;
        legacySort=!std::is_sorted(records,records+count,[](const CameraRecord &a,const CameraRecord &b){return key(a)<key(b);});
    }
    const auto recordKey=legacySort?legacyKey:key;
    const float heading = s.heading10 * .1f;
    if (!courseCount || now - course[(cursor + 11) % 12].time >= 250) {
        course[cursor] = {heading, now};
        cursor = (cursor + 1) % 12;
        courseCount = std::min(12u, courseCount + 1);
    }
    float deviation = 0;
    for (unsigned i = 0; i < courseCount; ++i)
        if (now - course[i].time >= 1200 && now - course[i].time <= 3000)
            deviation = std::max(deviation, angleDiff(heading, course[i].angle));
    double latitude = s.latitude, longitude = s.longitude;
    if (latitude != lastLat || longitude != lastLon) {
        lastLat = latitude; lastLon = longitude; lastFixChange = now;
    }
    float mps = s.speed / 3.6f, sinHead = sinf(heading * radians), cosHead = cosf(heading * radians);
    float travel = mps * (1.4f + std::min(1.5f, (now - lastFixChange) * .001f));
    latitude += cosHead * travel / metre;
    const double lonMetre = metre * std::cos(latitude * radians);
    longitude += sinHead * travel / std::max(double(metre)*1e-6,lonMetre);
    float reach = std::max(200.f, std::min(600.f, mps * 12));
    int cy = latitude * 20, cx = longitude * 20, best = -1;
    bool rear = false;
    float distance = 0, priority = 1e8f;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            uint32_t wanted = legacySort?legacyCell(cy+y,cx+x):cell(cy+y,cx+x);
            auto *r = std::lower_bound(records, records + count, wanted,
                [recordKey](const CameraRecord &item, uint32_t k) { return recordKey(item) < k; });
            while (r != records + count && recordKey(*r) == wanted) {
                const auto &item = *r++;
                if (!(mask & (1 << (item.type & 15))) ||
                    (item.heading != 65535 && angleDiff(heading, item.heading) > 50)) continue;
                float ey = (item.latitude - latitude) * metre, ex = (item.longitude - longitude) * lonMetre;
                float along = ex * sinHead + ey * cosHead, cross = fabsf(ex * cosHead - ey * sinHead);
                int index = &item - records;
                bool isRear = item.type >> 4 == 1;
                float maxRange = isRear ? std::min(reach, std::max(100.f, 6 * mps)) : reach;
                if (along < (isRear ? -40 : 0) || along > maxRange || cross > (index == active ? 52.5f : 35)) continue;
                float rank = along < 0 ? 100000 - along : along;
                if (rank < priority) { priority = rank; best = index; rear = isRear; distance = along; }
            }
        }
    }
    if (best >= 0) {
        if (best != candidate) { candidate = best; candidateAt = now; }
        if ((best == active && deviation <= 30) || (best != active && deviation <= 12 && now - candidateAt >= 400)) {
            active = best;
            lastAt = now;
            lastDistance = std::max(0.f,distance);
            lastRear = rear;
            lastLimit = records[best].limit;
            s.cameraDistance = lroundf(std::max(0.f, distance));
            s.cameraIndex = active;
            s.cameraLimit = lastLimit;
        } else if ((best == active && deviation > 30) || deviation > 12) {
            candidate = -1;
            if(best==active)active = -1;
        }
    } else {
        candidate = -1;
        distance = lastDistance - mps * (now - lastAt) * .001f;
        if (active >= 0 && now - lastAt <= 1500 && distance > (lastRear ? -40 : 15)) {
            s.cameraDistance = lroundf(std::max(0.f, distance));
            s.cameraIndex = active;
            s.cameraLimit = lastLimit;
        } else active = -1;
    }
}
