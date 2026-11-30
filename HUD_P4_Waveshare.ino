#include <Arduino.h>
#include <driver/jpeg_encode.h>
#include <driver/twai.h>
#include "src/HudAudio.h"
#include "src/BleCan.h"
#include "src/Camera.h"
#include "src/HudCan.h"
#include "src/HudView.h"
#include "src/Portal.h"
#include "src/Settings.h"
#include "src/SdReplay.h"
#include "src/Trofeo.h"

#if !CONFIG_IDF_TARGET_ESP32P4
#error Select ESP32P4 Dev Module.
#endif

namespace {
constexpr size_t rawSize = hudConfig::width * hudConfig::height * sizeof(lv_color_t);
constexpr size_t jpegCapacity = 320 * 1024;
uint8_t *pixels, *jpeg;
size_t jpegAllocated;
jpeg_encoder_handle_t encoder;
QueueHandle_t snapshots;
twai_handle_t icBus, engineBus;
bool drawReady;
bool replayMode;
uint32_t nextFrame;

twai_handle_t startCan(int index, int rx, int tx, int kbps) {
    twai_general_config_t general = TWAI_GENERAL_CONFIG_DEFAULT_V2(index, gpio_num_t(tx), gpio_num_t(rx), TWAI_MODE_LISTEN_ONLY);
    general.rx_queue_len = 384;
    general.tx_queue_len = 0;
    general.intr_flags = ESP_INTR_FLAG_LEVEL1;
    twai_timing_config_t timing = TWAI_TIMING_CONFIG_500KBITS();
    switch (kbps) {
        case 125: { twai_timing_config_t t = TWAI_TIMING_CONFIG_125KBITS(); timing = t; break; }
        case 250: { twai_timing_config_t t = TWAI_TIMING_CONFIG_250KBITS(); timing = t; break; }
        case 500: break;
        case 1000: { twai_timing_config_t t = TWAI_TIMING_CONFIG_1MBITS(); timing = t; break; }
        default: Serial.printf("[CAN%d] Unsupported rate %d\n", index, kbps); return nullptr;
    }
    twai_filter_config_t filter = TWAI_FILTER_CONFIG_ACCEPT_ALL();
    twai_handle_t bus = nullptr;
    esp_err_t error = twai_driver_install_v2(&general, &timing, &filter, &bus);
    if (error == ESP_OK) error = twai_start_v2(bus);
    if (error != ESP_OK) {
        if (bus) twai_driver_uninstall_v2(bus);
        Serial.printf("[CAN%d] %s\n", index, esp_err_to_name(error));
        return nullptr;
    }
    Serial.printf("[CAN%d] RX GPIO%d, TX GPIO%d, %d kbit/s, listen-only\n", index, rx, tx, kbps);
    return bus;
}

void canTask(void *) {
    if (!replayMode) {
        icBus = startCan(0, hudConfig::canRx, hudConfig::canTx, hudConfig::canKbps);
        if (hudConfig::engineCanEnabled)
            engineBus = startCan(1, hudConfig::engineRx, hudConfig::engineTx, hudConfig::engineKbps);
    }
    uint32_t updated = millis() - 30, stats = millis(), accepted[2]{}, prev[2]{};
    for (;;) {
        if (replayMode) sdReplayPoll();
        unsigned read = 0;
        for (unsigned i = 0; i < 2; ++i) {
            auto bus = i ? engineBus : icBus;
            if (!bus) continue;
            twai_message_t msg{};
            for (int n = 0; n < 96 && twai_receive_v2(bus, &msg, 0) == ESP_OK; ++n) {
                if (i == 0 && !msg.rtr && !msg.dlc_non_comp) bleCanWiredFrame();
                ++accepted[i]; ++read;
                if (!msg.rtr && !msg.dlc_non_comp)
                    hudCanFrame(msg.identifier, msg.extd, msg.data, msg.data_length_code, millis(), i != 0);
            }
        }
        if (!replayMode) bleCanPoll();
        const uint32_t now = millis();
        if (now - updated >= 30) {
            const auto state = hudCanSnapshot(now);
            xQueueOverwrite(snapshots, &state);
            if (!replayMode) hudPortalSpeed(state.speed);
            updated = now;
        }
        if (now - stats >= 10000) {
            for (unsigned i = 0; i < 2; ++i) {
                const auto bus = i ? engineBus : icBus;
                if (!bus) continue;
                twai_status_info_t status{};
                twai_get_status_info_v2(bus, &status);
                Serial.printf("[CAN%u] %lu frames/10 s, missed=%lu, errors=%lu\n", i,
                    (unsigned long)(accepted[i] - prev[i]), (unsigned long)status.rx_missed_count,
                    (unsigned long)status.bus_error_count);
                prev[i] = accepted[i];
            }
            stats = now;
        }
        if (read < 192) vTaskDelay(1);
    }
}

bool startVideo() {
    if (!psramFound()) { Serial.println("[HUD] Enable PSRAM in Arduino IDE"); return false; }
    jpeg_encode_engine_cfg_t cfg{};
    cfg.timeout_ms = 250;
    auto err = jpeg_new_encoder_engine(&cfg, &encoder);
    if (err != ESP_OK) { Serial.printf("[JPEG] %s\n", esp_err_to_name(err)); return false; }
    jpeg_encode_memory_alloc_cfg_t mem{};
    mem.buffer_direction = JPEG_ENC_ALLOC_INPUT_BUFFER;
    size_t capacity = 0;
    pixels = static_cast<uint8_t *>(jpeg_alloc_encoder_mem(rawSize, &mem, &capacity));
    mem.buffer_direction = JPEG_ENC_ALLOC_OUTPUT_BUFFER;
    jpeg = static_cast<uint8_t *>(jpeg_alloc_encoder_mem(jpegCapacity, &mem, &jpegAllocated));
    if (!pixels || capacity < rawSize || !jpeg || jpegAllocated < jpegCapacity) {
        Serial.println("[JPEG] Could not allocate DMA buffers");
        return false;
    }
    return hudViewBegin(reinterpret_cast<lv_color_t *>(pixels)) && trofeoBegin();
}
} // namespace

void setup() {
    Serial.begin(115200);
    Serial.printf("\nHUD P4 Waveshare 2.9.3 (%s)\n", hudConfig::platform);
    snapshots = xQueueCreate(1, sizeof(HudState));
    replayMode = sdReplayBegin();
    if (!replayMode) bleCanStart();
    hudPortalBegin();
    hudAudioBegin();
    if (!snapshots || xTaskCreatePinnedToCore(canTask, "hud-can", 6144, nullptr, 4, nullptr, 0) != pdPASS)
        Serial.println("[CAN] Receiver task could not start");
    drawReady = startVideo();
    if (!drawReady) Serial.println("[HUD] USB video initialization failed");
}

void loop() {
    const bool connected = drawReady && trofeoPoll();
    static uint32_t nextUpdate;
    const uint32_t now = millis();
    if (int32_t(now - nextUpdate) < 0 && (!connected || int32_t(now - nextFrame) < 0)) { delay(2); return; }
    const auto prefs = hudPreferences();
    nextUpdate = now + 25;
    HudState state;
    const bool demoMode = prefs.demo && !replayMode;
    if (demoMode) state = hudDemo(now);
    else if (snapshots) xQueuePeek(snapshots, &state, 0);
    if (!prefs.cameras) state.cameraDistance = -1;
    else if (!demoMode) cameraUpdate(state, now, prefs.cameraTypes);
    hudAudioUpdate(state, now);
    if (!connected || int32_t(now - nextFrame) < 0) return;
    nextFrame = now + 1000 / prefs.fps;
    hudDraw(state, prefs, now);

    jpeg_encode_cfg_t cfg{};
    cfg.width = hudConfig::width;
    cfg.height = hudConfig::height;
    cfg.src_type = JPEG_ENCODE_IN_FORMAT_RGB565;
    cfg.sub_sample = JPEG_DOWN_SAMPLING_YUV420;
    cfg.image_quality = prefs.quality;
    uint32_t size = 0;
    esp_err_t err = jpeg_encoder_process(encoder, &cfg, pixels, rawSize, jpeg, jpegAllocated, &size);
    if (err == ESP_OK) trofeoSendJpeg(jpeg, size);
    else {
        static uint32_t lastError = 0;
        if (!lastError || now - lastError > 2000) {
            Serial.printf("[JPEG] %s\n", esp_err_to_name(err));
            lastError = now;
        }
    }
    delay(1);
}
