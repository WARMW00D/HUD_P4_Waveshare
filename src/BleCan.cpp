// On-air protocol from Warmwood's Waveshare 3.49 HUD (MIT).
#include "BleCan.h"
#include "BleCanPacket.h"
#include "HudCan.h"
#include "Settings.h"
#include <Arduino.h>
#include <BLEDevice.h>
#include <atomic>

#if __has_include("../secrets.h")
#include "../secrets.h"
#endif
#ifndef BLE_PASSKEY
#define BLE_PASSKEY 0
#endif
static_assert(BLE_PASSKEY >= 0 && BLE_PASSKEY <= 999999, "BLE_PASSKEY must be a six-digit decimal number or zero");

namespace {
const BLEUUID serviceId("A1B2C3D4-0001-41A2-9E3B-000000000001");
const BLEUUID aclId("A1B2C3D4-0001-41A2-9E3B-000000000007");
const BLEUUID framesId("A1B2C3D4-0001-41A2-9E3B-000000000008");
struct Rule { uint32_t id; uint16_t interval; uint32_t mask = 0x7ff; };
constexpr Rule rules[] = {
    {0x30b,100},{0x086,50},{0x366,0},{0x106,100},{0x394,200},{0x583,500},{0x65a,0},
    {0x397,0},{0x30f,100},{0x486,150},{0x484,150},{0x181,500},{0x29c,500},
    {0x462,0,0x7fe},{0x464,0},{0x17333210,0,0x1ffffffe},{0x640,250},{0x391,200},
#if HUD_PLATFORM == HUD_PLATFORM_MQB
    {0x2a7,200},{0x30c,100},{0x107,100}
#else
    {0x2a6,100},{0x2a8,100},{0x0a8,100},{0x0a7,100}
#endif
};
constexpr size_t ruleCount = sizeof(rules)/sizeof(rules[0]);
static_assert(ruleCount <= 32);
std::atomic<bool> radioReady{false}, wired{false};
std::atomic<uint32_t> activeSession{0}, drops{0};
uint32_t lastWire, decodedSession;
struct Queued { bleCan::Frame frame; uint32_t session, received; };
QueueHandle_t queue;

void notify(BLERemoteCharacteristic *, uint8_t *p, size_t n, bool) {
    uint32_t session = activeSession.load();
    if (!session || wired.load()) return;
    uint32_t now = millis();
    if (!bleCan::decode(p,n,[&](const bleCan::Frame &frame) {
        Queued item{frame,session,now};
        if (xQueueSend(queue,&item,0) != pdTRUE) ++drops;
    }) || (p[1] & 1)) ++drops;
}

class Connection : public BLEClientCallbacks {
    void onDisconnect(BLEClient *) override { activeSession.store(0); }
} callbacks;

bool subscribe(BLEClient *client) {
    // Re-discover handles on each connection, even if the peer kept its name.
    client->getServices();
    auto svc = client->getService(serviceId);
    if (!svc) return false;
    auto frames = svc->getCharacteristic(framesId);
    auto acl = svc->getCharacteristic(aclId);
    if (!frames || !acl || !frames->subscribe(true,notify,true)) return false;
    uint8_t data[1 + 12 * ruleCount]{1};
    unsigned o = 1;
    for (const auto &r : rules) {
        data[o++] = r.id > 0x7ff ? 3 : 1;
        data[o++] = 0;
        data[o++] = uint8_t(r.interval);
        data[o++] = uint8_t(r.interval >> 8);
        for (unsigned i=0;i<4;i++) data[o++] = uint8_t(r.id >> (8*i));
        for (unsigned i=0;i<4;i++) data[o++] = uint8_t(r.mask >> (8*i));
    }
    if (!acl->writeValue(data,sizeof(data),true)) return false;
    String back = acl->readValue();
    return back.length() == sizeof(data) && !memcmp(back.c_str(),data,sizeof(data));
}

void run(void *) {
    while (!radioReady.load()) delay(100);
    while (wired.load()) delay(500);
    if (!BLEDevice::init("HUD-P4")) {
        Serial.println("[BLE] C6 HCI unavailable. Check ESP-Hosted slave BLE support");
        vTaskDelete(nullptr);
        return;
    }
    BLEDevice::setMTU(247);
#if BLE_PASSKEY
    BLESecurity::setForceAuthentication(false);
    BLESecurity::setAuthenticationMode(true,true,true);
    BLESecurity::setCapability(BLE_HS_IO_KEYBOARD_ONLY);
    BLESecurity::setPassKey(true,BLE_PASSKEY);
#endif
    auto client = BLEDevice::createClient();
    auto scan = BLEDevice::getScan();
    client->setClientCallbacks(&callbacks);
    scan->setActiveScan(true);
    uint32_t session = 0;
    Serial.printf("[BLE] Looking for %s\n", hudConfig::snifferName);
    for (;;) {
        if (wired.load() || client->isConnected()) {
            if (wired.load() && client->isConnected()) client->disconnect();
            delay(250);
            continue;
        }
        auto result = scan->start(3,false);
        bool connected = false;
        for (int i=0; result && i<result->getCount() && !wired.load(); ++i) {
            auto dev = result->getDevice(i);
            if (dev.getName() == hudConfig::snifferName) {
                connected = client->connectTimeout(&dev,5000);
                break;
            }
        }
        scan->clearResults();
        if (!connected) { delay(500); continue; }
#if BLE_PASSKEY
        ble_gap_conn_desc desc{};
        if (!client->secureConnection() || ble_gap_conn_find(client->getConnId(),&desc) ||
            !desc.sec_state.encrypted || !desc.sec_state.authenticated) {
            Serial.println("[BLE] Pairing failed, check BLE_PASSKEY");
            client->disconnect();
            delay(30000);
            continue;
        }
#endif
        if (!wired.load() && subscribe(client)) {
            activeSession.store(++session);
            if (!client->isConnected()) activeSession.store(0);
            Serial.printf("[BLE] ACL verified, %u rules, MTU %u\n", unsigned(ruleCount),client->getMTU());
        } else {
            Serial.println("[BLE] Session stopped before ACL verification");
            client->disconnect();
            delay(2000);
        }
    }
}
}

void bleCanRadioReady() { radioReady.store(true); }
void bleCanStart() {
    queue = xQueueCreate(192,sizeof(Queued));
    if (!queue || xTaskCreate(run,"can-ble",8192,nullptr,2,nullptr) != pdPASS)
        Serial.println("[BLE] Could not start receiver");
}

// Both methods below run only in the CAN decoder task.
void bleCanWiredFrame() {
    lastWire = millis();
    wired.store(true);
    if (decodedSession) { hudCanReset(); decodedSession = 0; }
}
void bleCanPoll() {
    if (!queue) return;
    uint32_t now = millis();
    if (wired.load() && now - lastWire >= 1000) wired.store(false);
    Queued item;
    for (unsigned i=0; i<192 && xQueueReceive(queue,&item,0)==pdTRUE; ++i) {
        if (wired.load() || item.session != activeSession.load() || millis()-item.received > 1000) continue;
        if (decodedSession != item.session) { hudCanReset(); decodedSession = item.session; }
        hudCanFrame(item.frame.id,item.frame.extended,item.frame.data,item.frame.size,item.received);
    }
    static uint32_t logged;
    if (now-logged >= 10000) {
        logged = now;
        auto lost = drops.exchange(0);
        if (lost) Serial.printf("[BLE] Loss indications / queue drops: %lu\n",(unsigned long)lost);
    }
}
