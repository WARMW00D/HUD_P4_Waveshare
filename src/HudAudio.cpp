#include "HudAudio.h"
#include "Portal.h"
#include <Arduino.h>
#include <driver/i2c_master.h>
#include <driver/i2s_std.h>
#include "esp_codec_dev/include/esp_codec_dev.h"
#include "esp_codec_dev/include/esp_codec_dev_defaults.h"

extern "C" {
extern const int16_t hud_snd_swa_beep[], hud_start_chime[];
extern const uint32_t hud_snd_swa_beep_len, hud_start_chime_len;
}

namespace {
TaskHandle_t worker;
esp_codec_dev_handle_t output;
constexpr int rate = 22050;

bool openSpeaker() {
    i2c_master_bus_config_t busConfig{};
    busConfig.i2c_port = I2C_NUM_0;
    busConfig.sda_io_num = GPIO_NUM_7;
    busConfig.scl_io_num = GPIO_NUM_8;
    busConfig.clk_source = I2C_CLK_SRC_DEFAULT;
    busConfig.glitch_ignore_cnt = 7;
    i2c_master_bus_handle_t bus;
    if (i2c_new_master_bus(&busConfig, &bus) != ESP_OK) return false;

    i2s_chan_handle_t tx;
    i2s_chan_config_t channel = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    channel.auto_clear = true;
    if (i2s_new_channel(&channel, &tx, nullptr) != ESP_OK) return false;
    i2s_std_config_t cfg{};
    cfg.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(rate);
    cfg.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
    cfg.gpio_cfg.mclk = GPIO_NUM_13;
    cfg.gpio_cfg.bclk = GPIO_NUM_12;
    cfg.gpio_cfg.ws = GPIO_NUM_10;
    cfg.gpio_cfg.dout = GPIO_NUM_9;
    cfg.gpio_cfg.din = I2S_GPIO_UNUSED;
    if (i2s_channel_init_std_mode(tx, &cfg) != ESP_OK || i2s_channel_enable(tx) != ESP_OK) return false;
    audio_codec_i2s_cfg_t stream{};
    stream.port = I2S_NUM_0;
    stream.tx_handle = tx;
    audio_codec_i2c_cfg_t ctrl{};
    ctrl.bus_handle = bus;
    ctrl.addr = ES8311_CODEC_DEFAULT_ADDR;
    es8311_codec_cfg_t chip{};
    chip.ctrl_if = audio_codec_new_i2c_ctrl(&ctrl);
    chip.gpio_if = audio_codec_new_gpio();
    chip.codec_mode = ESP_CODEC_DEV_WORK_MODE_DAC;
    chip.pa_pin = 53;
    chip.use_mclk = true;
    chip.hw_gain.pa_gain = 6;
    if (!chip.ctrl_if || !chip.gpio_if) return false;
    esp_codec_dev_cfg_t device{};
    device.dev_type = ESP_CODEC_DEV_TYPE_OUT;
    device.data_if = audio_codec_new_i2s_data(&stream);
    device.codec_if = es8311_codec_new(&chip);
    if (!device.data_if || !device.codec_if) return false;
    output = esp_codec_dev_new(&device);
    esp_codec_dev_sample_info_t format{};
    format.bits_per_sample = 16;
    format.channel = 2;
    format.sample_rate = rate;
    return output && esp_codec_dev_open(output, &format) == ESP_CODEC_DEV_OK;
}

void play(const int16_t *pcm, uint32_t count) {
    const uint8_t volume = hudVolume();
    if (!volume || esp_codec_dev_set_out_vol(output, volume) != ESP_CODEC_DEV_OK) return;
    int16_t stereo[256 * 2];
    while (count && hudVolume()) {
        const unsigned frames = std::min<uint32_t>(256, count);
        for (unsigned i = 0; i < frames; ++i) stereo[2*i] = stereo[2*i+1] = *pcm++;
        if (esp_codec_dev_write(output, stereo, frames * 4) != ESP_CODEC_DEV_OK) return;
        count -= frames;
    }
}

void soundTask(void *) {
    if (!openSpeaker()) {
        Serial.println("[Audio] ES8311 initialization failed");
        // Keep the task handle valid for asynchronous notifications.
        vTaskSuspend(nullptr);
    }
    Serial.printf("[Audio] ES8311 ready, volume %u%%\n", hudVolume());
    play(hud_start_chime, hud_start_chime_len);
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        play(hud_snd_swa_beep, hud_snd_swa_beep_len);
    }
}
}

void hudAudioBegin() {
    if (xTaskCreate(soundTask, "hud-audio", 6144, nullptr, 2, &worker) != pdPASS)
        Serial.println("[Audio] Task creation failed");
}

void hudAudioUpdate(const HudState &s, uint32_t now) {
    static bool previousWarning;
    static uint32_t lastSide;
    static int lastCamera = -1;
    bool beep = s.sideWarning && (!previousWarning || now - lastSide >= 1200);
    if (beep) lastSide = now;
    previousWarning = s.sideWarning;
    if (s.cameraDistance >= 0 && s.cameraIndex >= 0 && s.cameraIndex != lastCamera) {
        lastCamera = s.cameraIndex;
        beep |= s.cameraLimit > 0 && s.speed > s.cameraLimit;
    }
    if (worker && beep && hudVolume()) xTaskNotifyGive(worker);
}
