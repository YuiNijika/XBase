#pragma once

#include <Windows.h>

#include <cstdint>
#include <string_view>

namespace XBase::Detail::VI {

struct GameProfile {
    std::string_view id;
    std::string_view name;
    std::uint32_t timestamp = 0;
    std::uint32_t imageSize = 0;
    bool validated = false;
};

const GameProfile* MatchProfile(const IMAGE_NT_HEADERS64& headers);
const GameProfile* MatchProfile(std::uint32_t timestamp, std::uint32_t imageSize);

} // namespace XBase::Detail::VI
