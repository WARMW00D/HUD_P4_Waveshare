#include "Portal.h"
#include "BleCan.h"
#include "Camera.h"
#include "Settings.h"
#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Update.h>
#include <FFat.h>
#include <atomic>

namespace {
WebServer server(80);
DNSServer dns;
Preferences nvs;
std::atomic<uint32_t> settings;
std::atomic<uint8_t> volume{25};
std::atomic<int> canSpeed{-1};
uint32_t movingSince = 0;
bool moving = false, uploadOk = false;
uint32_t lastUpload = 0;
enum class Upload { None, Camera, Firmware };
Upload currentUpload = Upload::None;
File staging;
size_t bytes = 0;

constexpr uint32_t pack(PreferencesHud p) {
    return uint32_t(p.demo) | uint32_t(p.amber) << 1 | uint32_t(p.street) << 2 | uint32_t(p.cameras) << 3 |
           uint32_t(p.fps) << 4 | uint32_t(p.quality) << 9 | uint32_t(p.cameraTypes) << 16;
}
constexpr auto defaults = pack({hudConfig::demoOnBoot, hudConfig::amberTurnArrows, true, true,
                               hudConfig::framesPerSecond, hudConfig::jpegQuality, 1});

const char page[] PROGMEM = R"HUDHTML(<!doctype html>
<html lang="ru"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>HUD P4</title>
<style>
body{margin:0;background:#0b1016;color:#edf4fb;font:16px system-ui}main{max-width:36rem;margin:auto;padding:1.25rem}
section{border:1px solid #2a3644;background:#121b25;padding:1rem;border-radius:10px;margin-bottom:1rem}
h1,h2{margin:0 0 .7rem}h2{font-size:1.1rem}label{display:block;margin:.6rem 0}
input,select,button{font:inherit}input[type=number]{width:5rem}button{background:#6ce5e5;color:#07171a;border:0;border-radius:6px;padding:.45rem .8rem;margin-top:.5rem}
input[type=file]{max-width:100%}small,output{display:block;margin:.4rem 0;color:#b4c4d4}
</style>
<main><h1>HUD P4</h1><section><h2>Экран</h2>
<form id="settings"><label><input type="checkbox" name="demo"> Деморежим</label>
<label><input type="checkbox" name="amber"> Янтарные стрелки поворота</label>
<label><input type="checkbox" name="street"> Названия улиц</label>
<label><input type="checkbox" name="cameras"> Показывать камеры</label>
<label>Кадров/с <input type="number" name="fps" min="1" max="25" required></label>
<label>Качество JPEG <input type="number" name="quality" min="40" max="95" required></label>
<label>Маска типов камер <input type="number" name="cameraTypes" min="0" max="65535" required></label>
<label>Громкость <span id="level"></span> % <input type="range" name="volume" min="0" max="100" oninput="document.getElementById('level').textContent=this.value"></label>
<button>Сохранить настройки</button></form></section>
<section><h2>База камер</h2><output id="database"></output>
<button type="button" id="recover" hidden>Подготовить раздел камер</button>
<form class="upload" action="/cams"><input type="file" name="file" accept=".bin" required><br><button>Загрузить cams.bin</button></form></section>
<section><h2>Прошивка</h2><small>Выберите файл приложения .ino.bin. HUD перезагрузится после обновления.</small>
<form class="upload" action="/update"><input type="file" name="file" accept=".bin" required><br><button>Обновить прошивку</button></form></section>
<output id="status" role="status" aria-live="polite"></output></main>
<script>
const form=document.getElementById('settings'), statusBox=document.getElementById('status');
async function state(){const r=await fetch('/api/state');if(!r.ok)throw Error(await r.text());const s=await r.json();
for(const k of ['demo','amber','street','cameras','fps','quality','cameraTypes','volume']){const e=form.elements[k];if(e.type==='checkbox')e.checked=!!s[k];else e.value=s[k];}
document.getElementById('level').textContent=s.volume;
document.getElementById('recover').hidden=!!s.storage;
document.querySelector('form[action="/cams"] button').disabled=!s.storage;
const date=String(s.date).padStart(6,'0');
document.getElementById('database').textContent=s.storage?(s.count?s.count+' записей'+(s.date?' · '+date.slice(0,2)+'.'+date.slice(2,4)+'.'+date.slice(4):''):'База пока не загружена'):'Раздел FATFS недоступен';
}
async function save(url,body){const r=await fetch(url,{method:'POST',body});const msg=await r.text();if(!r.ok)throw Error(msg);statusBox.textContent=msg;if(url!='/update')await state();}
document.getElementById('recover').onclick=async e=>{
if(!confirm('Создать файловую систему в разделе камер? Если в разделе есть файлы, они могут быть удалены.'))return;
const b=e.currentTarget;b.disabled=true;
try{await save('/api/storage/prepare',new URLSearchParams({confirm:'ffat'}))}catch(err){statusBox.textContent=err.message}finally{b.disabled=false}
};
form.onsubmit=async e=>{e.preventDefault();const data=new URLSearchParams(new FormData(form));for(const k of ['demo','amber','street','cameras'])data.set(k,form.elements[k].checked?'1':'0');try{await save('/api/set',data)}catch(err){statusBox.textContent=err.message}};
for(const f of document.querySelectorAll('.upload'))f.onsubmit=async e=>{e.preventDefault();const button=f.querySelector('button');button.disabled=true;statusBox.textContent='Загрузка…';try{await save(f.getAttribute('action'),new FormData(f))}catch(err){statusBox.textContent=err.message}finally{button.disabled=false}};
state().catch(err=>statusBox.textContent=err.message);
</script></html>)HUDHTML";

bool carMoving(uint32_t now) {
    if (canSpeed.load(std::memory_order_relaxed) <= 0) { moving = false; return false; }
    if (!moving) { moving = true; movingSince = now; }
    return now - movingSince >= 1000;
}

void respond(int status, const char *message) { server.send(status, "text/plain; charset=utf-8", message); }

void stateResponse() {
    auto p = hudPreferences();
    char s[300];
    snprintf(s, sizeof(s),
        "{\"demo\":%u,\"amber\":%u,\"street\":%u,\"cameras\":%u,\"fps\":%u,\"quality\":%u,\"cameraTypes\":%u,"
        "\"volume\":%u,\"storage\":%u,\"count\":%lu,\"date\":%lu}",
        p.demo, p.amber, p.street, p.cameras, p.fps, p.quality, p.cameraTypes,
        hudVolume(), cameraStorageReady(), (unsigned long)cameraCount(), (unsigned long)cameraDate());
    server.sendHeader("Cache-Control", "no-store");
    server.send(200, "application/json", s);
}

int value(const char *name, int low, int high, bool &valid) {
    String text = server.arg(name);
    char *end = nullptr;
    long n = strtol(text.c_str(), &end, 10);
    if (text.isEmpty() || *end || n < low || n > high) valid = false;
    return n;
}

void saveSettings() {
    if (carMoving(millis())) { respond(403, "Автомобиль движется"); return; }
    bool valid = true;
    PreferencesHud p{};
    p.demo = value("demo", 0, 1, valid);
    p.amber = value("amber", 0, 1, valid);
    p.street = value("street", 0, 1, valid);
    p.cameras = value("cameras", 0, 1, valid);
    p.fps = value("fps", 1, 25, valid);
    p.quality = value("quality", 40, 95, valid);
    p.cameraTypes = value("cameraTypes", 0, 65535, valid);
    uint8_t level = server.hasArg("volume") ? value("volume", 0, 100, valid) : hudVolume();
    if (!valid) { respond(400, "Неверные настройки"); return; }
    auto packed = pack(p);
    uint64_t combined = (uint64_t(level) << 32) | packed;
    if (nvs.putULong64("uiAudio", combined) != sizeof(combined)) { respond(500, "Ошибка записи NVS"); return; }
    volume.store(level);
    settings.store(packed, std::memory_order_relaxed);
    respond(200, "Настройки сохранены");
}

void abandonUpload() {
    if (currentUpload == Upload::Camera) {
        if (staging) staging.close();
        FFat.remove(cameraStage);
    }
    if (currentUpload == Upload::Firmware && Update.isRunning()) Update.abort();
    currentUpload = Upload::None;
    uploadOk = false;
}

void upload(Upload kind) {
    HTTPUpload &u = server.upload();
    if (u.status == UPLOAD_FILE_START) {
        abandonUpload();
        currentUpload = kind;
        bytes = 0;
        lastUpload = millis();
        if (carMoving(lastUpload)) return;
        if (kind == Upload::Camera && cameraStorageReady()) {
            FFat.remove(cameraStage);
            staging = FFat.open(cameraStage, FILE_WRITE);
            uploadOk = bool(staging);
        } else if (kind == Upload::Firmware) uploadOk = Update.begin(UPDATE_SIZE_UNKNOWN, U_FLASH);
        return;
    }
    if (currentUpload != kind) return;
    lastUpload = millis();
    if (u.status == UPLOAD_FILE_ABORTED || carMoving(lastUpload)) { abandonUpload(); return; }
    if (u.status == UPLOAD_FILE_WRITE && uploadOk) {
        if (kind == Upload::Camera) uploadOk = bytes + u.currentSize <= cameraMaxBytes &&
            staging.write(u.buf, u.currentSize) == u.currentSize;
        else uploadOk = Update.write(u.buf, u.currentSize) == u.currentSize;
        bytes += u.currentSize;
    }
    if (u.status == UPLOAD_FILE_END && kind == Upload::Camera && staging) staging.close();
}

void uploadDone(Upload kind) {
    if (!uploadOk || currentUpload != kind || !bytes || carMoving(millis())) {
        abandonUpload();
        respond(400, "Загрузка отклонена или прервана");
        return;
    }
    if (kind == Upload::Camera) {
        const bool ok = cameraCommit();
        abandonUpload();
        respond(ok ? 200 : 422, ok ? "База CAM1 обновлена" : "База CAM1 повреждена или не записалась");
        return;
    }
    bool ok = Update.end(true);
    abandonUpload();
    respond(ok ? 200 : 422, ok ? "Прошивка обновлена. Перезагрузка…" : "Образ прошивки не принят");
    if (ok) { delay(600); ESP.restart(); }
}

void runPortal(void *) {
    cameraStorageBegin();
    WiFi.setPins(18, 19, 14, 15, 16, 17, 54);
    bool wifiReady = WiFi.mode(WIFI_AP);
    bleCanRadioReady();
    if (!wifiReady) { Serial.println("[WiFi] ESP-Hosted unavailable"); vTaskDelete(nullptr); return; }
    WiFi.softAPConfig(IPAddress(192,168,4,1), IPAddress(192,168,4,1), IPAddress(255,255,255,0));
    if (!WiFi.softAP(hudConfig::portalSsid, hudConfig::portalPassword, 1, false, 2)) {
        Serial.println("[WiFi] AP unavailable"); WiFi.mode(WIFI_OFF); vTaskDelete(nullptr); return;
    }
    WiFi.setTxPower(WIFI_POWER_8_5dBm);
    dns.start(53, "*", WiFi.softAPIP());
    server.on("/", HTTP_GET, []{ server.send_P(200, "text/html; charset=utf-8", page); });
    server.on("/api/state", HTTP_GET, stateResponse);
    server.on("/api/set", HTTP_POST, saveSettings);
    server.on("/api/storage/prepare", HTTP_POST, []{
        if (server.arg("confirm") != "ffat") { respond(400, "Требуется подтверждение"); return; }
        if (carMoving(millis()) || currentUpload != Upload::None || cameraStorageReady()) {
            respond(409, "Подготовка раздела сейчас недоступна"); return;
        }
        const bool ready = cameraStorageRecover();
        respond(ready ? 200 : 500, ready ? "Раздел камер готов" : "Не удалось подготовить раздел ffat");
    });
    server.on("/cams", HTTP_POST, []{ uploadDone(Upload::Camera); }, []{ upload(Upload::Camera); });
    server.on("/update", HTTP_POST, []{ uploadDone(Upload::Firmware); }, []{ upload(Upload::Firmware); });
    server.onNotFound([]{ server.sendHeader("Location", "http://192.168.4.1/", true); server.send(302); });
    server.begin();
    Serial.printf("[WiFi] %s at http://192.168.4.1/\n", hudConfig::portalSsid);
    uint32_t started = millis();
    for (;;) {
        const uint32_t now = millis();
        if (carMoving(now) || (now - started >= 300000 &&
            (currentUpload == Upload::None || now - lastUpload >= 15000))) break;
        dns.processNextRequest();
        server.handleClient();
        delay(5);
    }
    abandonUpload();
    server.stop();
    dns.stop();
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_OFF);
    Serial.println("[WiFi] Portal stopped");
    vTaskDelete(nullptr);
}
} // namespace

PreferencesHud hudPreferences() {
    uint32_t p = settings.load(std::memory_order_relaxed);
    return {bool(p & 1), bool(p & 2), bool(p & 4), bool(p & 8),
            uint8_t(p >> 4 & 31), uint8_t(p >> 9 & 127), uint16_t(p >> 16)};
}

uint8_t hudVolume() { return volume.load(); }

void hudPortalSpeed(int speed) { canSpeed.store(speed, std::memory_order_relaxed); }

void hudPortalBegin() {
    uint32_t stored = nvs.begin("hud-p4", false) ? nvs.getUInt("ui", defaults) : defaults;
    uint64_t combined = nvs.getULong64("uiAudio", (uint64_t(25) << 32) | stored);
    stored = uint32_t(combined);
    volume.store((combined >> 32) <= 100 ? combined >> 32 : 25);
    if ((stored >> 4 & 31) < 1 || (stored >> 4 & 31) > 25 ||
        (stored >> 9 & 127) < 40 || (stored >> 9 & 127) > 95) stored = defaults;
    settings.store(stored, std::memory_order_relaxed);
    if (xTaskCreate(runPortal, "hud-portal", 10240, nullptr, 2, nullptr) != pdPASS)
        Serial.println("[WiFi] Portal task could not start");
}
