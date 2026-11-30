#include "HudView.h"
#include "HudArt.h"
#include "NavRoad.h"
#include <string>
#include <vector>
#include "Settings.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#if LVGL_VERSION_MAJOR != 8 || LVGL_VERSION_MINOR != 4 || LV_COLOR_DEPTH != 16 || LV_COLOR_16_SWAP
#error Use LVGL 8.4 with 16-bit RGB565 and LV_COLOR_16_SWAP=0.
#endif

namespace {
constexpr int W = hudConfig::width, H = hudConfig::height;
constexpr uint32_t white = 0xf7f9fa, gray = 0x9a9fa5, cyan = 0x08dbef, green = 0x27f33e;
constexpr uint32_t red = 0xff2537, amber = 0xffc342;
constexpr float pi = 3.141592654f;
lv_disp_t *display;
lv_obj_t *screen;
lv_disp_draw_buf_t drawBuffer;
lv_disp_drv_t driver;
HudState frameState;
PreferencesHud framePrefs;
uint32_t frameTime;
int yaw = 99;
uint32_t yawAt = 0, leadAt = 0, titleAt = 0, streetAt = 0;
float smoothLead = 0;
int oldSource = 0;
std::string oldTitle,oldStreet;

struct Painter {
    lv_draw_ctx_t *ctx;
    void rect(int x, int y, int w, int h, uint32_t color, int radius = 0, int opacity = 255) const {
        if (w <= 0 || h <= 0) return;
        lv_draw_rect_dsc_t d;
        lv_draw_rect_dsc_init(&d);
        d.bg_color = lv_color_hex(color);
        d.bg_opa = opacity;
        d.radius = radius;
        lv_area_t a{lv_coord_t(x), lv_coord_t(y), lv_coord_t(x+w-1), lv_coord_t(y+h-1)};
        lv_draw_rect(ctx, &d, &a);
    }
    void asset(const Art &art, int x, int y, int zoom = 256) const {
        lv_draw_img_dsc_t d;
        lv_draw_img_dsc_init(&d);
        x += art.x; y += art.y;
        d.zoom = zoom;
        d.pivot = {0,0};
        lv_area_t a{lv_coord_t(x),lv_coord_t(y),lv_coord_t(x+art.image->header.w-1),
                    lv_coord_t(y+art.image->header.h-1)};
        lv_draw_img(ctx, &d, &a, art.image);
    }
};
#include "ReferenceView.h"
void drawEvent(lv_event_t *event) {
    Painter p{lv_event_get_draw_ctx(event)};
    navigation(p,frameState,framePrefs.street);
    center(p,frameState);
    assistant(p,frameState,framePrefs);
    telemetry(p,frameState);
}

void flush(lv_disp_drv_t *d, const lv_area_t *, lv_color_t *) { lv_disp_flush_ready(d); }
} // namespace

bool hudViewBegin(lv_color_t *pixels) {
    lv_init();
    lv_disp_draw_buf_init(&drawBuffer,pixels,nullptr,W*H);
    lv_disp_drv_init(&driver);
    driver.hor_res = W;
    driver.ver_res = H;
    driver.full_refresh = 1;
    driver.draw_buf = &drawBuffer;
    driver.flush_cb = flush;
    display = lv_disp_drv_register(&driver);
    if (!display) return false;
    screen = lv_disp_get_scr_act(display);
    lv_obj_set_style_bg_color(screen,lv_color_black(),0);
    lv_obj_set_style_bg_opa(screen,LV_OPA_COVER,0);
    lv_obj_add_event_cb(screen,drawEvent,LV_EVENT_DRAW_MAIN_END,nullptr);
    return true;
}

void hudViewResetAnimation(uint32_t now) {
    frameTime = now;
    yaw = 99;
    yawAt = leadAt = titleAt = streetAt = now;
    smoothLead = 0;
    oldSource = 0;
    oldTitle.clear();oldStreet.clear();
}

void hudDraw(const HudState &state, const PreferencesHud &prefs, uint32_t now) {
    frameState = state;
    framePrefs = prefs;
    lv_tick_inc(now-frameTime);
    frameTime = now;
    lv_obj_invalidate(screen);
    lv_refr_now(display);
}

HudState hudDemo(uint32_t now, bool english) {
    constexpr float exitAt = 16.f, turnAt = 34.f, cameraAt = 7.f;
    const float time = (now % hudDemoDurationMs) / 1000.f;
    const bool highway = time < exitAt;
    const bool approachingTurn = !highway && time < turnAt;
    const float end = highway ? exitAt : turnAt;
    const float start = highway ? 0.f : exitAt;
    const float initialSpeed = highway ? 88.f : 48.f;
    const float approachSpeed = highway ? 48.f : 20.f;
    const float speed = time < turnAt
        ? initialSpeed + (approachSpeed - initialSpeed) * (time - start) / (end - start)
        : 20.f + 23.f * (time - turnAt) / (hudDemoDurationMs / 1000.f - turnAt);

    HudState s;
    s.speed = std::lround(speed);
    s.primarySign = highway ? 90 : 50;
    s.rpm = 1050 + s.speed * 9;
    s.oil = 95;
    s.coolant = 91;
    s.brake = (time >= 11.f && time < exitAt) || (time >= 30.f && time < turnAt);
    s.torque = s.brake ? -25 : time >= turnAt ? 110 : 70;
    s.boostCbar = s.brake ? 102 : time >= turnAt ? 132 : 115;
    s.load = s.brake ? 12 : time >= turnAt ? 41 : 27;

    if (time < 4.f) {
        s.accStatus = 3;
        s.accSpeed = 90;
        s.accDistance = 42;
        s.accIndex = 650;
        s.laneLeft = s.laneRight = 2;
    }
    if (time < cameraAt) {
        const float cameraSpeed = 88.f + (48.f - 88.f) * cameraAt / exitAt;
        s.cameraDistance = std::lround((cameraAt - time) * (speed + cameraSpeed) / 7.2f);
        s.cameraLimit = 90;
        s.cameraIndex = 0x40000000 + int(now / hudDemoDurationMs);
    }

    auto &nav = s.nav;
    nav.visible = nav.hasManeuver = true;
    nav.maneuver = 0x0b; // FollowStreet
    nav.bearing = 0;
    const char *highwayName = english ? "North Highway" : "Северное шоссе";
    const char *rampName = english ? "Central Ave." : "Центральный проспект";
    const char *streetName = english ? "Park St." : "Парковая улица";
    strcpy(nav.currentStreet, highway ? highwayName : approachingTurn ? rampName : streetName);

    if (time >= 4.f && time < turnAt) {
        nav.maneuver = highway ? 0x0f : 0x0d; // ExitRight / Turn
        nav.bearing = highway ? 0xe0 : 0xc0;
        nav.hasDistance = true;
        // Integrate the linear speed profile to the maneuver. BAP distance is in decimeters.
        nav.distance = std::lround((end - time) * (speed + approachSpeed) * (10.f / 7.2f));
        const float guidanceStart = highway ? 4.f : exitAt;
        nav.progress = std::lround(100.f * (end - time) / (end - guidanceStart));
        strcpy(nav.nextStreet, highway ? rampName : streetName);
        nav.laneCount = highway ? 3 : 2;
        for (unsigned i = 0; i + 1 < nav.laneCount; ++i) nav.lanes[i] = {1, false, 0};
        const uint8_t right = directionIndex(nav.bearing);
        nav.lanes[nav.laneCount - 1] = {uint8_t(1u << right), true, right};
    }

    s.right = (time >= 12.f && time < 17.f) || (time >= 30.f && time < 35.f);
    if (time >= 14.f && time < 18.f)
        s.steer = -30.f * std::sin((time - 14.f) * pi / 4.f);
    else if (time >= 32.f && time < 36.f)
        s.steer = -70.f * std::sin((time - 32.f) * pi / 4.f);
    return s;
}
