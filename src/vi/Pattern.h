#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace XBase::Detail::VI {

struct Pattern {
    std::vector<std::uint8_t> bytes;
    std::vector<std::uint8_t> masks;
    std::string text;

    [[nodiscard]] bool Empty() const { return bytes.empty(); }
};

struct PatternMatch {
    std::size_t count = 0;
    std::uintptr_t address = 0;
};

std::optional<Pattern> ParsePattern(std::string_view text);
PatternMatch ScanPattern(const std::uint8_t* data, std::size_t size,
    const Pattern& pattern, std::size_t stopAfter = 2);

} // namespace XBase::Detail::VI
