#pragma once
#include "HudCan.h"
#include "Portal.h"
#include <lvgl.h>

bool hudViewBegin(lv_color_t *pixels);
void hudViewResetAnimation(uint32_t now);
void hudDraw(const HudState &state, const PreferencesHud &prefs, uint32_t now);
inline constexpr uint32_t hudDemoDurationMs = 42000;
HudState hudDemo(uint32_t now, bool english = false);
