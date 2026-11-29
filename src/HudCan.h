#pragma once
#include <stdint.h>

struct Lane {
    uint8_t directions = 0;  // bit 0 straight, bits 1..3 left, bits 4..6 right
    bool recommended = false;
    uint8_t primary = 255;
    bool hidden = false;
    uint8_t courseCount=0,order[7]{};
};

struct Navigation {
    int8_t status = -1;
    uint8_t maneuver = 0, bearing = 255, unit = 0, progress = 255, laneCount = 0, sideCount = 0;
    bool hasDistance = false, hasManeuver = false, visible = false;
    uint32_t distance = 0;
    Lane lanes[16]{};
    uint8_t sides[16]{};
    uint8_t laneSource=0;
    char signpost[128]{};
    char currentStreet[128]{}, nextStreet[128]{};
};

struct HudState {
    int speed = -1, primarySign = 0, secondarySign = 0;
    int accSpeed = -1, accStatus = 0, accDistance = 0, accIndex = 0;
    bool accWarning = false, left = false, right = false, hazard = false;
    bool brake = false, reverse = false, sideLeft = false, sideRight = false;
    bool sideWarning = false;
    int cameraIndex = -1;
    uint8_t laneLeft = 0, laneRight = 0, doors = 0;
    float steer = 0;
    int loadTenths=-9999;
    int rpm = -9999, oil = -9999, coolant = -9999, torque = -9999, load = -9999, boostCbar = -9999;
    double latitude = 0, longitude = 0;
    int heading10 = -1;
    bool gpsFix = false;
    int cameraDistance = -1, cameraLimit = 0;
    Navigation nav;
};

void hudCanReset();
uint8_t directionIndex(uint8_t raw);
void hudCanFrame(uint32_t id, bool extended, const uint8_t *data, uint8_t size, uint32_t now, bool engineBus = false);
HudState hudCanSnapshot(uint32_t now);
