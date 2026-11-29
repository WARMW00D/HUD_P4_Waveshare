#pragma once
#include "CameraTracker.h"

constexpr const char *cameraStage = "/cams.new";
bool cameraStorageBegin();
bool cameraStorageReady();
bool cameraStorageRecover();
bool cameraCommit();
uint32_t cameraCount();
uint32_t cameraDate();
void cameraUpdate(HudState &state, uint32_t now, uint16_t typeMask);
