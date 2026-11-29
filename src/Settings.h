#pragma once

#define HUD_PLATFORM_MLB_EVO 1
#define HUD_PLATFORM_MQB 2
#ifndef HUD_PLATFORM
#define HUD_PLATFORM HUD_PLATFORM_MLB_EVO
#endif
#if HUD_PLATFORM != HUD_PLATFORM_MLB_EVO && HUD_PLATFORM != HUD_PLATFORM_MQB
#error Select HUD_PLATFORM_MLB_EVO or HUD_PLATFORM_MQB.
#endif

namespace hudConfig {
constexpr bool isMqb = HUD_PLATFORM == HUD_PLATFORM_MQB;
constexpr const char *platform = isMqb ? "MQB" : "MLB Evo";
constexpr const char *snifferName = "S3-CAN-Sniffer";
constexpr int width = 1280;
constexpr int height = 480;
constexpr const char *portalSsid = "HUD-P4";
constexpr const char *portalPassword = "HUDp4-setup";
constexpr unsigned framesPerSecond = 10;
constexpr unsigned jpegQuality = 85;
constexpr bool demoOnBoot = false;
constexpr bool amberTurnArrows = false;
constexpr bool engineCanEnabled = false;
constexpr int canRx = 20;
constexpr int canTx = 21;
constexpr int engineRx = 22;
constexpr int engineTx = 23;
constexpr int canKbps = 500;
constexpr int engineKbps = 500;
}
