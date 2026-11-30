#include "HudCan.h"
#include "Settings.h"
#include <string.h>
#include <cmath>

namespace {
template<typename T> struct Signal {
    T value{};
    uint32_t time = 0;
    bool seen = false;
    void set(T next, uint32_t now) { value = next; time = now; seen = true; }
    T get(uint32_t now, uint32_t age, T fallback = T{}) const {
        return seen && now - time <= age ? value : fallback;
    }
};

HudState live;
enum Group { Speed, Steering, Turn, Brake, Reverse, Doors, Hood, LaneLines, Side,
             AccSetup, AccStatus, Vze1, Vze2, Rpm, OilCoolant, Torque, Load, Boost, GpsPosition, GpsHeading, Groups };
Signal<bool> seen[Groups];
int signCodes[5]{};
uint8_t signSuppress = 0;
uint8_t tempoCode = 0;
Signal<bool> navDistance, navInvalid, navManeuver, navLanes;
struct Part {
    uint16_t need = 0, used = 0, header = 0;
    uint8_t seq = 0;
    uint32_t time = 0;
    uint8_t bytes[512];
};
Part parts[2][4];

struct Segment { uint8_t prev = 0, length = 0, category = 0; bool urban = false; };
struct Limit { uint8_t segment, offset, code; uint32_t time; };
Segment segments[64];
Limit limits[48]{};
uint8_t legal[4]{}, position = 0, remaining = 0, limitCount = 0;
uint32_t posTime = 0;
Signal<int> heldLimit, heldExplicit;
#if HUD_PLATFORM == HUD_PLATFORM_MQB
Signal<int> legacyAcc;
#endif

int bits(uint64_t value, int first, int width) {
    return (value >> first) & ((UINT64_C(1) << width) - 1);
}

void psdFrame(uint32_t id, uint64_t b, uint32_t now) {
    if (id == 0x462) {
        const int sid = bits(b, 0, 6);
        if (sid < 2) return;
        Segment next{uint8_t(bits(b, 6, 6)), uint8_t(2 * bits(b, 12, 7)),
                     uint8_t(bits(b, 19, 3)), bool(bits(b, 43, 1))};
        const auto &old = segments[sid];
        if (old.prev != next.prev || old.length != next.length) {
            uint8_t kept = 0;
            for (int i = 0; i < limitCount; ++i)
                if (limits[i].segment != sid) limits[kept++] = limits[i];
            limitCount = kept;
        }
        segments[sid] = next;
    } else if (id == 0x463) {
        position = bits(b, 0, 6);
        remaining = 2 * bits(b, 6, 7);
        posTime = now;
    } else if (bits(b, 0, 3) == 2) {
        int time1 = bits(b, 39, 5), time2 = bits(b, 44, 5);
        if (bits(b, 29, 10) || (time1 && time1 != 25) || (time2 && time2 != 25)) return;
        static constexpr uint8_t map[]{0,5,5,10,15,20,25,30,35,40,45,50,60,70,80,90,100,110,120,130,140,150,160};
        uint8_t code = bits(b, 16, 5);
        int kind = bits(b, 21, 2), category = bits(b, 56, 3);
        if (kind == 2 && category >= 1 && category <= 3 && code < sizeof(map) && map[code]) {
            legal[category] = map[code];
        } else if (kind == 1) {
            Limit next{uint8_t(bits(b, 3, 6)), uint8_t(2 * bits(b, 9, 7)), code, now};
            uint8_t kept = 0;
            for (int i = 0; i < limitCount; ++i)
                if (limits[i].segment != next.segment || limits[i].offset != next.offset) limits[kept++] = limits[i];
            if (kept == 48) {
                memmove(limits, limits + 1, 47 * sizeof(Limit));
                kept = 47;
            }
            limits[kept++] = next;
            limitCount = kept;
        }
    }
}

int psdLimit(uint32_t now) {
    if (position < 2 || now - posTime > 3000) return heldExplicit.get(now, 2999);
    const Segment &s = segments[position];
    int offset = s.length > remaining ? s.length - remaining : 0;
    const Limit *best = nullptr;
    for (int id = position, depth = 0; depth <= 16 && id >= 2; ++depth) {
        for (int i = 0; i < limitCount; ++i) {
            const auto &r = limits[i];
            if (r.segment == id && r.offset <= offset && now - r.time <= 30000 &&
                (!best || best->offset < r.offset)) best = &r;
        }
        if (best || segments[id].prev == id) break;
        id = segments[id].prev;
        offset = 255;
    }
    static constexpr uint8_t map[]{0,5,5,10,15,20,25,30,35,40,45,50,60,70,80,90,100,110,120,130,140,150,160};
    if (best && best->code < sizeof(map) && map[best->code]) heldLimit.set(map[best->code], now);
    int explicitLimit = !best || best->code != 23 ? heldLimit.get(now, 2999) : 0;
    if (explicitLimit) heldExplicit.set(explicitLimit, now);
    if (int hold = heldExplicit.get(now, 2999)) return hold;
    const int category = s.category == 5 || !s.length ? 3 : s.urban ? 1 : 2;
    static constexpr int defaults[]{0,60,90,110};
    return legal[category] ? legal[category] : defaults[category];
}

int street(char (&dst)[128], const uint8_t *p, int size) {
    if (size < 1 || p[0] >= size) return 0;
    int n = p[0], used = 0;
    while (used < n && used < 127 && p[used + 1]) ++used;
    if (used == 127 && n > used)
        while (used && (p[used + 1] & 0xc0) == 0x80) --used;
    memcpy(dst, p + 1, used);
    dst[used] = 0;
    return n + 1;
}

void parseLanes(uint8_t fct, const uint8_t *p, int n, uint32_t now) {
    const bool v2 = fct == 0x3d;
    const int start = v2 ? 7 : 5;
    if (n < start) return;
    const int count = p[start - 1];
    const bool indexed = v2 && (p[4] == 0x40);
    if (count < 1 || count > (v2 ? 16 : 8)) return;
    if (v2 ? ((p[4] != 0 && !indexed) || p[5]) : (p[2] || p[3])) return;
    Lane lanes[16]{};
    int used = 0, i = start;
    for (int k = 0; k < count; ++k) {
        if (indexed && (i >= n || p[i++] != k)) return;
        if (i + (v2 ? 5 : 2) > n) return;
        if (v2 && p[i++] > 2) return;  // focus
        uint8_t primary = p[i++], extra = v2 ? p[i++] : 255;
        uint8_t g = v2 ? p[i++] : 0, extras = p[i++];
        if (extras > 16 || i + extras + (v2 ? 4 : 3) > n) return;
        uint8_t directions = 0;
        Lane &lane=lanes[used];
        auto add=[&](uint8_t raw){
            if(raw==255)return;
            uint8_t k=directionIndex(raw);
            if(!(directions&(1<<k)))lane.order[lane.courseCount++]=k;
            directions|=1<<k;
        };
        add(primary);add(extra);for(int j=0;j<extras;++j)add(p[i+j]);
        i += extras;
        const bool hidden = p[i] == (v2 ? 0x17 : 0x19);
        if (!v2) g = p[i + 2] & 15;
        i += v2 ? 4 : 3;
        lane.hidden=hidden;lane.directions=directions;
        lane.primary=primary==255?255:directionIndex(primary);
        lane.recommended=(g&15)==1||(g&15)==2||(g>>4)==1||(g>>4)==2;
        ++used;
    }
    if (i != n) return;
    memcpy(live.nav.lanes, lanes, sizeof(lanes));
    live.nav.laneCount = used; live.nav.laneSource=fct;
    navLanes.set(true, now);
}

void clearRouteLanes(Navigation &nav) {
    nav.laneCount = 0;
    nav.laneSource = 0;
    for (auto &lane : nav.lanes) lane = Lane{};
    navLanes = {};
    // A lane array that started before the reset belongs to the old route.
    for (auto &channel : parts) {
        for (auto &part : channel) {
            const unsigned function = part.header & 63;
            if (function == 0x18 || function == 0x3d) part.need = 0;
        }
    }
}

void navMessage(uint16_t header, const uint8_t *p, int n, uint32_t now) {
    int op = (header >> 12) & 7;
    if (((header >> 6) & 63) != 0x32 || (op != 3 && op != 4) || !n) return;
    auto &nav = live.nav;
    switch (header & 63) {
        case 0x11:
            if (p[0] != 1) {
                nav.laneCount=0;
                nav.currentStreet[0]=nav.nextStreet[0]=nav.signpost[0]=0;
                navLanes={};
            }
            nav.status = p[0] == 1 ? 1 : 0;
            break;
        case 0x12:
            if (n < 8) break;
            if (!(p[7] & 1)) {
                navInvalid.set(true, now);
                clearRouteLanes(nav);
                break;
            }
            navDistance.set(true, now);
            navInvalid = {};
            nav.distance = uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
            nav.unit = p[4];
            nav.progress = !p[5] ? 255 : p[6] > 100 ? 100 : p[6];
            break;
        case 0x13: street(nav.currentStreet, p, n); break;
        case 0x14:
            if(p[0]){int off=street(nav.nextStreet,p,n);
                if(off){nav.signpost[0]=0;if(off<n)street(nav.signpost,p+off,n-off);}}
            break;
        case 0x17:
            if (n < 2) break;
            if (p[0] == 0x09 || p[0] == 0x0a) { // CalcRoute / RecalcRoute
                clearRouteLanes(nav);
                if (navManeuver.seen) break;
            }
            navManeuver.set(true, now);
            nav.maneuver = p[0];
            nav.bearing = p[1];
            nav.sideCount = (n >= 4 && p[3] <= 16 && n >= 4 + p[3]) ? p[3] : 0;
            if (nav.sideCount) memcpy(nav.sides, p + 4, nav.sideCount);
            break;
        case 0x18:
        case 0x3d:
            if ((op == 3 && p[0] == 0) || (op == 4 && n >= 2 && p[1] == 0)) {
                nav.laneCount = 0;
                navLanes = {};
            } else if (op == 3 && p[0] == 1 && nav.laneCount) navLanes.set(true, now);
            else if (op == 4 && n >= 2 && p[1] == 1) parseLanes(header & 63, p, n, now);
            break;
    }
}

void navFrame(uint32_t id, const uint8_t *p, uint8_t n, uint32_t now) {
    if ((id != 0x17333210 && id != 0x17333211) || n < 2) return;
    if (!(p[0] & 128)) { navMessage(p[0] << 8 | p[1], p + 2, n - 2, now); return; }
    auto &part = parts[id & 1][(p[0] >> 4) & 3];
    if (!(p[0] & 64)) {
        part.need = 0;
        if (n < 4) return;
        const unsigned need = ((p[0] & 15) << 8) | p[1];
        if (!need || need > sizeof(part.bytes)) return;
        part.need = need;
        part.header = p[2] << 8 | p[3];
        part.used = part.seq = 0;
        p += 4;
        n -= 4;
    } else {
        if (!part.need || now - part.time > 1000 || (p[0] & 15) != (part.seq & 15)) {
            part.need = 0;
            return;
        }
        ++part.seq;
        ++p;
        --n;
    }
    part.time = now;
    if (n > part.need - part.used) n = part.need - part.used;
    memcpy(part.bytes + part.used, p, n);
    part.used += n;
    if (part.used == part.need) {
        navMessage(part.header, part.bytes, part.need, now);
        part.need = 0;
    }
}
} // namespace

void hudCanReset() {
    live = HudState{};
    for (auto &signal : seen) signal = {};
    for (auto &code : signCodes) code = 0;
    signSuppress = tempoCode = 0;
    navDistance = navInvalid = navManeuver = navLanes = {};
    for (auto &channel : parts)
        for (auto &part : channel) part.need = 0;
    for (auto &segment : segments) segment = {};
    for (auto &value : legal) value = 0;
    position = remaining = limitCount = 0;
    posTime = 0;
    heldLimit = heldExplicit = {};
#if HUD_PLATFORM == HUD_PLATFORM_MQB
    legacyAcc = {};
#endif
}

uint8_t directionIndex(uint8_t raw) {
    int signedRaw = raw <= 127 ? raw : int(raw) - 256;
    int magnitude = signedRaw < 0 ? -signedRaw : signedRaw;
    if (magnitude <= 12) return 0;
    return (magnitude <= 46 ? 1 : magnitude <= 90 ? 2 : 3) + (signedRaw < 0 ? 3 : 0);
}

void hudCanFrame(uint32_t id, bool extended, const uint8_t *p, uint8_t n, uint32_t now, bool engineBus) {
    if (!p || n > 8) return;
    if (extended) { if (!engineBus) navFrame(id, p, n, now); return; }
    if (n != 8) return;
#if HUD_PLATFORM == HUD_PLATFORM_MQB
    if (engineBus && id != 0x640 && id != 0x107 && id != 0x391) return;
#else
    if (engineBus && id != 0x640 && id != 0xa8 && id != 0xa7 && id != 0x391) return;
#endif
    uint64_t data = 0;
    for (int i = 0; i < n; ++i) data |= uint64_t(p[i]) << (8 * i);
    auto sg = [data](int start, int size) { return bits(data, start, size); };
    auto stamp = [now](Group group) { seen[group].set(true, now); };
    switch (id) {
        case 0x486:
            live.latitude = sg(0, 27) * (sg(55, 1) ? -0.000001 : 0.000001);
            live.longitude = sg(27, 28) * (sg(56, 1) ? -0.000001 : 0.000001);
            live.gpsFix = sg(62, 2) > 0; stamp(GpsPosition); break;
        case 0x484: live.heading10 = sg(50, 12); stamp(GpsHeading); break;
        case 0x30b: live.speed = sg(24, 9); stamp(Speed); break;
        case 0x086: {
            int raw = sg(16, 13);
            live.steer = (sg(15, 1) || raw > 8000) ? 0 : (sg(29, 1) ? -raw : raw) * 0.1f;
            stamp(Steering);
            break;
        }
        case 0x366:
            live.left = sg(23, 1); live.right = sg(24, 1);
            live.hazard = sg(20, 1) || (live.left && live.right); stamp(Turn); break;
        case 0x106: live.brake = sg(26, 1) || sg(59, 1) || sg(16, 10) * .3f - 30 > 5; stamp(Brake); break;
        case 0x394:
            if (!hudConfig::isMqb) { live.reverse = sg(12, 4) == 2; stamp(Reverse); }
            break;
        case 0x583: live.doors = (live.doors & 32) | sg(24, 5); stamp(Doors); break;
        case 0x65a: live.doors = (live.doors & 31) | (sg(31, 1) << 5); stamp(Hood); break;
        case 0x397:
            live.laneLeft = sg(38, 2); live.laneRight = sg(36, 2);
            if (!sg(62, 1) && live.laneLeft != 2 && live.laneRight != 2) live.laneLeft = live.laneRight = 0;
            stamp(LaneLines); break;
        case 0x30f: live.sideWarning = sg(27, 1) || sg(43, 1); live.sideLeft = sg(26, 2); live.sideRight = sg(42, 2); stamp(Side); break;
#if HUD_PLATFORM == HUD_PLATFORM_MQB
        case 0x30c: {
            const int speed = sg(12, 10), index = sg(24, 10);
            live.accSpeed = speed != 1023 ? (speed * 32 + 50) / 100 : -1;
            live.accWarning = sg(46, 2) == 2;  // Python P4 prototype mapping
            live.accIndex = index < 1022 ? index : 0;
            live.accStatus = sg(61, 3);
            stamp(AccSetup);
            stamp(AccStatus);
            break;
        }
        case 0x2a7:
            if (!seen[AccStatus].seen && !legacyAcc.seen) legacyAcc.set(sg(58, 1) ? 3 : 2, now);
            break;
#else
        case 0x2a6: {
            int speed = sg(12, 10), index = sg(22, 10);
            live.accSpeed = speed != 1023 ? (speed * 32 + 50) / 100 : -1;
            live.accWarning = sg(45, 2) == 2;
            live.accIndex = index < 1022 ? index : 0;
            tempoCode = sg(0, 5);
            stamp(AccSetup);
            break;
        }
        case 0x2a8:
            live.accStatus = sg(16, 3);
            live.accDistance = sg(54, 9);
            if (live.accDistance == 511) live.accDistance = 0;
            stamp(AccStatus); break;
#endif
        case 0x181:
            for (int i = 0; i < 3; ++i) signCodes[i] = sg(11 + 8 * i, 8);
            signSuppress = (signSuppress & 24) | sg(50, 2) | (sg(9, 1) << 2);
            stamp(Vze1); break;
        case 0x29c:
            for (int i = 0; i < 2; ++i) signCodes[i + 3] = sg(11 + 8 * i, 8);
            signSuppress = (signSuppress & 7) | (sg(63, 1) << 3) | (sg(8, 1) << 4);
            stamp(Vze2); break;
        case 0x462: case 0x463: case 0x464: psdFrame(id, data, now); break;
        case 0x640:
            live.oil = sg(16, 8) == 194 || sg(16, 8) > 200 ? -9999 : sg(16, 8) - 60;
            live.coolant = sg(24,8)<4 ? -9999 : int(std::nearbyint(sg(24,8)*.75-48));
            stamp(OilCoolant); break;
#if HUD_PLATFORM == HUD_PLATFORM_MQB
        case 0x107: {
            live.rpm = sg(24, 12) * 3;
            const int boost = sg(39, 9);
            live.boostCbar = boost < 500 ? boost : -9999;
            stamp(Rpm);
            stamp(Boost);
            break;
        }
#else
        case 0x0a8: live.rpm = int(std::nearbyint(sg(48,16)*.25)); stamp(Rpm); break;
        case 0x0a7: live.torque = sg(22, 10) - 509; if (live.torque > 509) live.torque = -9999; stamp(Torque); break;
#endif
        case 0x391: live.loadTenths=(sg(0,8)*1000+127)/255; live.load = (sg(0, 8) * 100 + 127) / 255; stamp(Load); break;
    }
}

HudState hudCanSnapshot(uint32_t now) {
    HudState out = live;
    auto fresh = [now](Group s, uint32_t age) { return seen[s].get(now, age); };
    if (!fresh(Speed, 2000)) out.speed = -1;
    if (!fresh(Turn, 1200)) out.left = out.right = out.hazard = false;
    if (!fresh(Steering, 500)) out.steer = 0;
    if (!fresh(Brake, 800)) out.brake = false;
    if (!fresh(Reverse, 1000)) out.reverse = false;
    if (!fresh(Doors, 1500)) out.doors &= 32;
    if (!fresh(Hood, 3000)) out.doors &= 31;
    if (!fresh(LaneLines, 1500)) out.laneLeft = out.laneRight = 0;
    if (!fresh(Side, 1000)) out.sideWarning = out.sideLeft = out.sideRight = false;
    if (!fresh(AccSetup, 1000)) { out.accSpeed = -1; out.accWarning = false; out.accIndex = 0; }
    if (!fresh(AccStatus, 1000)) {
#if HUD_PLATFORM == HUD_PLATFORM_MQB
        out.accStatus = seen[AccStatus].seen ? 0 : legacyAcc.get(now, 1000);
#else
        out.accStatus = 0;
#endif
        out.accDistance = 0;
    }
    if (!fresh(Rpm, 1500)) out.rpm = -9999;
    if (!fresh(OilCoolant, 5000)) out.oil = out.coolant = -9999;
    if (!fresh(Torque, 1500)) out.torque = -9999;
    if (!fresh(Boost, 1500)) out.boostCbar = -9999;
    if (!fresh(Load, 1500)) out.load = out.loadTenths = -9999;
    if (!fresh(GpsPosition, 1500) || !fresh(GpsHeading, 1500) || out.heading10 >= 3600) out.gpsFix = false;
    const int psd = psdLimit(now);
    int primary = 0;
    if (fresh(Vze1, 1500) && !(signSuppress & 1) && signCodes[0]) {
        if (signCodes[0] <= 30) primary = signCodes[0] * 5;
        else if (!hudConfig::isMqb && fresh(AccSetup, 1000)) {
            static constexpr int limits[]{0,5,7,10,15,20,25,30,35,40,45,50,55,60,65,70,75,80,85,90,95,100,110,120,130,140,150,160,200,0,250,-1};
            primary = limits[tempoCode];
        }
    }
    if(!primary && fresh(Vze1,1500) && !(signSuppress&1) && signCodes[0]>30)primary=-2-signCodes[0];
    out.primarySign = primary ? primary : psd;
    int secondary[4]{}, count = 0;
    for (int i = 1; i < 5; ++i) {
        int value = signCodes[i] * 5;
        if (!fresh(i < 3 ? Vze1 : Vze2, 1500) || (signSuppress & (1 << i)) ||
            value <= 0 || value > 150 || value == out.primarySign) continue;
        bool duplicate = false;
        for (int j = 0; j < count; ++j) if (secondary[j] == value) duplicate = true;
        if (!duplicate) secondary[count++] = value;
    }
    out.secondarySign = count ? secondary[(now / 2500) % count] : 0;
    auto &nav = out.nav;
    nav.hasDistance = navDistance.get(now, 60000) &&
        (!navInvalid.seen || navInvalid.get(now, 6000));
    nav.hasManeuver = navManeuver.seen;

    const bool knownTurn = navManeuver.get(now, 60000) && nav.maneuver > 1 && nav.maneuver != 9 && nav.maneuver != 10;
    nav.visible = (nav.status == 1 || (nav.status < 0 && (knownTurn || nav.hasDistance))) &&
                  (nav.hasManeuver || nav.hasDistance || nav.laneCount);
    return out;
}
