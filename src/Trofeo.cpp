#include "Trofeo.h"
#include "TrofeoProtocol.h"
#include <Arduino.h>
#include <USBHost.h>
#include <esp_attr.h>
#include <esp32-hal-tinyusb.h>

namespace {
using namespace trofeoProtocol;

struct HidInterface {
    uint8_t number = 0, in = 0, out = 0;
    uint16_t inPacket = 0, outPacket = 0;
};

DMA_ATTR alignas(64) uint8_t buffer[1024];
HidInterface interfaces[CFG_TUH_DEVICE_MAX + 1];
HidInterface screen;
uint8_t device = 0;
uint32_t nextAttempt = 0, lastWaiting = 0;
bool pending = false, ready = false, firstFrame = true;
xfer_result_t result = XFER_RESULT_INVALID;
uint32_t actual = 0;

HidInterface findInterface(const tusb_desc_configuration_t *config) {
    const auto *descriptor = reinterpret_cast<const uint8_t *>(config);
    const size_t size = tu_le16toh(config->wTotalLength);
    if (size > CFG_TUH_ENUMERATION_BUFSIZE) return {};
    HidInterface best, current;
    bool hid = false;
    for (size_t pos = 0; pos + 2 <= size;) {
        const auto *entry = descriptor + pos;
        const size_t len = entry[0];
        if (len < 2 || len > size - pos) break;
        pos += len;
        if (entry[1] == TUSB_DESC_INTERFACE && len >= 9) {
            hid = entry[3] == 0 && entry[5] == TUSB_CLASS_HID;
            current = {};
            current.number = entry[2];
        }
        if (!hid || entry[1] != TUSB_DESC_ENDPOINT || len < 7 || (entry[3] & 3) != TUSB_XFER_INTERRUPT) continue;
        const uint16_t packet = (entry[4] | (entry[5] << 8)) & 0x7ff;
        if (!packet || packet > sizeof(buffer)) continue;
        if (entry[2] & 0x80) {
            if (packet > current.inPacket) {
                current.in = entry[2];
                current.inPacket = packet;
            }
        } else if (packet > current.outPacket) {
            current.out = entry[2];
            current.outPacket = packet;
        }
        const auto score = [](const HidInterface &itf) {
            return itf.in ? (itf.out ? 4096 : 0) + itf.inPacket + itf.outPacket : 0;
        };
        if (score(current) > score(best)) best = current;
    }
    return best;
}

void complete(tuh_xfer_t *transfer) {
    actual = transfer->actual_len;
    result = transfer->result;
    pending = false;
}

bool exchange(uint8_t endpoint, uint16_t count, uint32_t timeout) {
    if (pending || !device) return false;
    tusb_control_request_t outputReport{};
    tuh_xfer_t transfer{};
    transfer.daddr = device;
    transfer.ep_addr = endpoint;
    transfer.buffer = buffer;
    transfer.complete_cb = complete;
    if (endpoint) {
        transfer.buflen = count;
    } else {
        outputReport.bmRequestType = 0x21;
        outputReport.bRequest = HID_REQ_CONTROL_SET_REPORT;
        outputReport.wValue = tu_htole16(0x0200);
        outputReport.wIndex = tu_htole16(screen.number);
        outputReport.wLength = tu_htole16(count);
        transfer.setup = &outputReport;
    }
    actual = 0;
    result = XFER_RESULT_INVALID;
    pending = endpoint ? tuh_edpt_xfer(&transfer) : tuh_control_xfer(&transfer);
    if (!pending) {
        Serial.printf("[USB] Could not queue EP 0x%02x\n", endpoint);
        return false;
    }
    const uint32_t start = millis();
    while (pending && device && millis() - start < timeout) {
        tuh_task_ext(1, false);
    }
    if (!device) return false;
    if (pending) {
        // A submitted transfer may still own buffer. Keep servicing it until completion or unplug.
        Serial.printf("[USB] EP 0x%02x timed out; reconnect screen if it stays pending\n", endpoint);
        return false;
    }
    if (result != XFER_RESULT_SUCCESS) {
        Serial.printf("[USB] EP 0x%02x result=%d bytes=%lu\n", endpoint, int(result), (unsigned long)actual);
        return false;
    }
    return true;
}
} // namespace

extern "C" bool tuh_enum_descriptor_configuration_cb(
    uint8_t address, uint8_t, const tusb_desc_configuration_t *config) {
    if (address <= CFG_TUH_DEVICE_MAX) interfaces[address] = findInterface(config);
    return true;
}

extern "C" void tuh_umount_cb(uint8_t address) {
    if (address <= CFG_TUH_DEVICE_MAX) interfaces[address] = {};
    if (address == device) {
        device = 0;
        ready = pending = false;
    }
}

bool trofeoBegin() {
    USBHostBoardInit();
    const esp_err_t err = tinyusb_host_init();
    if (err != ESP_OK) {
        Serial.printf("[USB] TinyUSB init: %s\n", esp_err_to_name(err));
        return false;
    }
    Serial.println("[USB] TinyUSB HS host ready, waiting for Thermalright 0416:5302");
    return true;
}

bool trofeoPoll() {
    // Keep TinyUSB and its callbacks on the Arduino loop task.
    tuh_task_ext(0, false);
    const uint32_t now = millis();
    if (ready || pending || int32_t(now - nextAttempt) < 0) return ready;
    nextAttempt = now + 1500;
    if (!device) {
        for (uint8_t address = 1; address <= CFG_TUH_DEVICE_MAX; ++address) {
            uint16_t vendor = 0, product = 0;
            if (!tuh_mounted(address) || !tuh_vid_pid_get(address, &vendor, &product)) continue;
            if (vendor != vid || product != pid) continue;
            device = address;
            screen = interfaces[address];
            Serial.printf("[USB] Thermalright 0416:5302 addr=%u speed=%d IN=0x%02x/%u OUT=0x%02x/%u\n",
                          device, int(tuh_speed_get(device)), screen.in, screen.inPacket, screen.out, screen.outPacket);
            break;
        }
        if (!device && (!lastWaiting || now - lastWaiting >= 10000)) {
            Serial.println("[USB] Waiting for Thermalright");
            lastWaiting = now;
        }
    }
    if (!device || !screen.in) return false;

    handshake(buffer);
    if (!exchange(screen.out, blockSize, 500) || actual != blockSize) {
        Serial.printf("[USB] Handshake write failed (%lu bytes)\n", (unsigned long)actual);
        return false;
    }
    delay(200);
    const uint16_t readSize = ((blockSize + screen.inPacket - 1) / screen.inPacket) * screen.inPacket;
    if (!exchange(screen.in, readSize, 4500) || !handshakeOk(buffer, actual)) {
        Serial.printf("[USB] Handshake reply failed (%lu bytes)\n", (unsigned long)actual);
        return false;
    }
    ready = firstFrame = true;
    Serial.println("[USB] Thermalright handshake OK");
    return true;
}

bool trofeoSendJpeg(const uint8_t *jpeg, uint32_t size) {
    if (!ready || !jpeg || size < 4) return false;
    Frame frame(jpeg, size);
    while (frame.next(buffer)) {
        if (!exchange(screen.out, blockSize, 700) || actual != blockSize) {
            Serial.println("[USB] JPEG transfer interrupted");
            ready = false;
            nextAttempt = millis() + 750;
            return false;
        }
    }
    if (firstFrame) {
        Serial.printf("[USB] First JPEG sent (%lu bytes)\n", (unsigned long)size);
        firstFrame = false;
    }
    return true;
}
