#pragma once
#include <lvgl.h>
struct Art { const lv_img_dsc_t *image; int16_t x, y; };
namespace hudArt {
extern const Art arc0;
extern const Art side00;
extern const Art side01;
extern const Art arc1;
extern const Art side10;
extern const Art side11;
extern const Art turn00;
extern const Art turn01;
extern const Art turn10;
extern const Art turn11;
extern const Art turn20;
extern const Art turn21;
extern const Art turn[3][2];
extern const Art reflection;
extern const Art cameraIcon;
extern const Art cameraAccent;
extern const Art telemetry0;
extern const Art telemetry1;
extern const Art telemetry2;
extern const Art telemetry3;
extern const Art telemetry4;
extern const Art telemetry[5];
extern const Art cue0;
extern const Art cue1;
extern const Art cue2;
extern const Art cue3;
extern const Art cue4;
extern const Art cue5;
extern const Art cue6;
extern const Art cue7;
extern const Art cue8;
extern const Art cue[9];
}
