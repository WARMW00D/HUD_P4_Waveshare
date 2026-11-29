#pragma once

#include <array>
#include <charconv>
#include <cstdint>
#include <string_view>

namespace canLog {

struct Frame {
    uint32_t time;
    uint32_t id;
    uint8_t length;
    bool extended;
    std::array<uint8_t, 8> bytes;
};

namespace detail {
inline bool number(std::string_view text, uint32_t &result, int base = 10) {
    if (text.empty()) return false;
    auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), result, base);
    return error == std::errc{} && end == text.data() + text.size();
}

inline std::string_view token(std::string_view &line) {
    const auto first = line.find_first_not_of(" \t\r");
    if (first == std::string_view::npos) { line = {}; return {}; }
    line.remove_prefix(first);
    const auto end = line.find_first_of(" \t\r");
    auto part = line.substr(0, end);
    line.remove_prefix(part.size());
    return part;
}

} // namespace detail

inline bool parse(std::string_view line, Frame &out) {
    using detail::number;
    using detail::token;
    if (line.substr(0, 3) == "\xEF\xBB\xBF") line.remove_prefix(3);
    auto timestamp = token(line);
    if (timestamp.size() > 2 && timestamp.front() == '[' && timestamp.back() == ']')
        timestamp = timestamp.substr(1, timestamp.size() - 2);
    auto dot = timestamp.find('.');
    if (!number(timestamp.substr(0, dot), out.time)) return false;
    if (dot != std::string_view::npos) {
        auto fraction = timestamp.substr(dot + 1);
        if (fraction.empty() || fraction.find_first_not_of("0123456789") != std::string_view::npos)
            return false;
    }
    const auto type = token(line);
    if (type != "S" && type != "X") return false;
    out.extended = type == "X";
    const uint32_t maxId = out.extended ? 0x1FFFFFFF : 0x7FF;
    uint32_t length;
    if (!number(token(line), out.id, 16) || out.id > maxId ||
        !number(token(line), length) || length > out.bytes.size()) return false;
    out.length = static_cast<uint8_t>(length);
    for (unsigned i = 0; i < length; ++i) {
        const auto byte = token(line);
        uint32_t value;
        if (byte.size() != 2 || !number(byte, value, 16)) return false;
        out.bytes[i] = static_cast<uint8_t>(value);
    }
    return true;
}

} // namespace canLog
