#include "vi/Profile.h"

namespace XBase::Detail::VI {
namespace {

constexpr GameProfile kProfiles[] = {
    {
        "scarlett-1.0.2.1",
        "Scarlett 1.0.2.1 (x64)",
        0x6AF783D4,
        0x0B06D000,
        true,
    },
};

} // namespace

const GameProfile* MatchProfile(std::uint32_t timestamp, std::uint32_t imageSize) {
    for (const GameProfile& candidate : kProfiles) {
        if (candidate.timestamp == timestamp && candidate.imageSize == imageSize) {
            return &candidate;
        }
    }
    return nullptr;
}

const GameProfile* MatchProfile(const IMAGE_NT_HEADERS64& headers) {
    if (headers.Signature != IMAGE_NT_SIGNATURE ||
        headers.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) {
        return nullptr;
    }
    return MatchProfile(headers.FileHeader.TimeDateStamp,
        headers.OptionalHeader.SizeOfImage);
}

} // namespace XBase::Detail::VI
