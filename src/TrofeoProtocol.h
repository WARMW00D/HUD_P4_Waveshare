#pragma once
#include "Settings.h"
#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace trofeoProtocol {
constexpr uint16_t vid = 0x0416, pid = 0x5302;
constexpr unsigned blockSize = 512;
constexpr uint8_t magic[]{0xda, 0xdb, 0xdc, 0xdd};

inline void handshake(uint8_t *block) {
    memset(block, 0, blockSize);
    memcpy(block, magic, sizeof(magic));
    block[12] = 1;
}

inline bool handshakeOk(const uint8_t *reply, size_t size) {
    return size >= 20 && !memcmp(reply, magic, sizeof(magic)) && reply[5] == 128 && reply[12] == 1;
}

inline void le16(uint8_t *p, uint16_t value) { p[0] = value; p[1] = value >> 8; }
inline void le32(uint8_t *p, uint32_t value) { le16(p, value); le16(p + 2, value >> 16); }

class Frame {
public:
    Frame(const uint8_t *jpeg, uint32_t length) : jpeg(jpeg), length(length) {}

    bool next(uint8_t *block) {
        if (!jpeg || length < 4 || pos == length) return false;
        unsigned offset = 0;
        if (!pos) {
            memcpy(block, magic, sizeof(magic));
            le16(block + 4, 2);
            le16(block + 6, 0);
            le16(block + 8, hudConfig::width);
            le16(block + 10, hudConfig::height);
            le32(block + 12, 2);
            le32(block + 16, length);
            offset = 20;
        }
        const uint32_t remaining = length - pos;
        const unsigned room = blockSize - offset;
        const unsigned count = remaining < room ? remaining : room;
        memcpy(block + offset, jpeg + pos, count);
        memset(block + offset + count, 0, room - count);
        pos += count;
        return true;
    }

private:
    const uint8_t *jpeg;
    uint32_t length;
    uint32_t pos = 0;
};
} // namespace trofeoProtocol
