#pragma once
#include <stdint.h>

struct PreferencesHud {
    bool demo, amber, street, cameras;
    uint8_t fps, quality;
    uint16_t cameraTypes;
    bool english = false;
};

PreferencesHud hudPreferences();
uint8_t hudVolume();
void hudPortalBegin();
void hudPortalSpeed(int speed);
