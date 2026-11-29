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
    HudState s;
    unsigned phase = (now/3500)%6;
    s.speed = 84 + lroundf(sinf(now/900.f)*6);
    s.primarySign = 90;
    s.secondarySign = 110;
    s.accStatus = (phase < 2) ? 3 : 0;
    s.accSpeed = 100;
    // Match the reference ACC scene, where the target is tracked by index only.
    s.accIndex = phase < 2 ? 392 : 0;
    s.accWarning = phase == 1;
    s.laneLeft = s.laneRight = phase < 2 ? 2 : 0;
    s.sideWarning = s.sideLeft = phase == 1;
    s.steer = phase == 2 ? 68 : phase == 3 ? -68 : 0;
    s.left = phase == 2;
    s.right = phase == 3;
    s.brake = phase == 3;
    s.reverse = phase == 4;
    s.doors = phase == 5 ? 35 : 0;
    s.cameraDistance = phase == 1 ? 230 : -1;
    s.cameraIndex = 0x40000000 + int(now / 21000);
    s.cameraLimit = 80;
    s.rpm = 1670; s.oil = 95; s.coolant = 91; s.torque = 155; s.boostCbar = 125; s.load = 36;
    s.nav.visible = s.nav.hasDistance = s.nav.hasManeuver = true;
    s.nav.maneuver = phase < 2 ? 0x15 : phase == 3 ? 0x19 : 4;
    s.nav.bearing = phase == 3 ? 0xc0 : 0x40;
    s.nav.distance = 2700 - (now%3500)/2;
    s.nav.progress = (now%3500)/35;
    s.nav.laneCount = 3;
    s.nav.lanes[0] = {4,true,2};
    s.nav.lanes[1] = {1,false};
    s.nav.lanes[2] = {17,false};
    s.nav.sideCount = 2;
    s.nav.sides[0] = 0;
    s.nav.sides[1] = 192;
    strcpy(s.nav.nextStreet,english ? "Lenin St." : "ул. Ленина");
    strcpy(s.nav.currentStreet,english ? "Central St." : "ул. Центральная");
    return s;
}
