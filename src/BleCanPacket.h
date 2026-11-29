#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
namespace bleCan {
struct Frame {
    uint32_t id;
    bool extended;
    uint8_t size, data[8];
};

// Each notification is one complete batch. Validate it before emitting frames.
template<class Sink>
bool decode(const uint8_t *p, size_t size, Sink sink) {
    if (size < 2) return false;
    size_t pos = 2;
    for (unsigned i = 0; i < p[0]; ++i) {
        if (size - pos < 7 || p[pos+6] > 8 || size - pos - 7 < p[pos+6]) return false;
        pos += 7 + p[pos+6];
    }
    if (pos != size) return false;
    pos = 2;
    for (unsigned i = 0; i < p[0]; ++i) {
        uint32_t wire = uint32_t(p[pos+2]) | uint32_t(p[pos+3]) << 8 |
                        uint32_t(p[pos+4]) << 16 | uint32_t(p[pos+5]) << 24;
        Frame f{};
        f.size = p[pos+6];
        f.extended = (wire >> 31) != 0;
        f.id = wire & 0x1fffffff;
        if (!(wire & 0x40000000) && (f.extended || f.id <= 0x7ff)) {
            memcpy(f.data,p+pos+7,f.size);
            sink(f);
        }
        pos += 7 + f.size;
    }
    return true;
}
}
