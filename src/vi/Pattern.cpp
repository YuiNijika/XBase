#include "vi/Pattern.h"

#include <cctype>

namespace XBase::Detail::VI {
namespace {

int HexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

} // namespace

std::optional<Pattern> ParsePattern(std::string_view text) {
    Pattern pattern;
    pattern.text = std::string(text);
    std::size_t index = 0;
    while (index < text.size()) {
        while (index < text.size() &&
            (std::isspace(static_cast<unsigned char>(text[index])) || text[index] == ',')) {
            ++index;
        }
        if (index >= text.size()) break;
        const std::size_t start = index;
        while (index < text.size() &&
            !std::isspace(static_cast<unsigned char>(text[index])) && text[index] != ',') {
            ++index;
        }
        const std::string_view token = text.substr(start, index - start);
        if (token.size() != 2) return std::nullopt;
        if (token == "??") {
            pattern.bytes.push_back(0);
            pattern.masks.push_back(0);
            continue;
        }
        const int high = HexDigit(token[0]);
        const int low = HexDigit(token[1]);
        if (high < 0 || low < 0) return std::nullopt;
        pattern.bytes.push_back(static_cast<std::uint8_t>((high << 4) | low));
        pattern.masks.push_back(1);
    }
    if (pattern.bytes.empty()) return std::nullopt;
    return pattern;
}

PatternMatch ScanPattern(const std::uint8_t* data, std::size_t size,
    const Pattern& pattern, std::size_t stopAfter) {
    PatternMatch result;
    if (!data || pattern.Empty() || pattern.bytes.size() > size) return result;
    const std::size_t last = size - pattern.bytes.size();
    for (std::size_t offset = 0; offset <= last; ++offset) {
        bool matched = true;
        for (std::size_t i = 0; i < pattern.bytes.size(); ++i) {
            if (pattern.masks[i] && data[offset + i] != pattern.bytes[i]) {
                matched = false;
                break;
            }
        }
        if (!matched) continue;
        ++result.count;
        if (result.count == 1) {
            result.address = reinterpret_cast<std::uintptr_t>(data + offset);
        }
        if (stopAfter && result.count >= stopAfter) break;
    }
    return result;
}

} // namespace XBase::Detail::VI
