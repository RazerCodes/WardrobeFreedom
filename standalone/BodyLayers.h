#pragma once

#include <array>
#include <cstdint>

namespace wardrobe {
enum class BodyRegion { Upper, Lower };
enum BodyLayer : uint8_t {
    upper_detail = 1u << 0,
    lower_detail = 1u << 1,
    lower_hair = 1u << 2,
};

struct LayerEntry {
    BodyLayer flag;
    BodyRegion region;
    uint64_t pair;
};

// Stock VISE outfit identifiers. NSFWear src/layers.rs documents these
// defaults for Lucia. Better Larp accepted all three in the prior collection
// probe. No NSFWear code, assets, or synthetic variants are used here.
inline constexpr std::array body_layers{
    LayerEntry{upper_detail, BodyRegion::Upper, 0x44E21C90C4A50FF5ull},
    LayerEntry{lower_detail, BodyRegion::Lower, 0x44E21C905BA5864Bull},
    LayerEntry{lower_hair, BodyRegion::Lower, 0x44E21C901058A252ull},
};

constexpr uint8_t region_layers(BodyRegion region) {
    return region == BodyRegion::Upper ? upper_detail : lower_detail | lower_hair;
}

constexpr uint32_t item_id(uint64_t pair) {
    return static_cast<uint32_t>(pair);
}

constexpr bool covers_region(uint32_t category, BodyRegion region) {
    if (category == 29)
        return true;
    return region == BodyRegion::Upper ? category <= 9 || category == 28
                                       : category >= 7 && category <= 14;
}

constexpr uint8_t missing_default_layers(uint8_t wanted, uint8_t present,
                                         bool upper_covered, bool lower_covered) {
    const auto covered = (upper_covered ? region_layers(BodyRegion::Upper) : 0) |
                         (lower_covered ? region_layers(BodyRegion::Lower) : 0);
    return static_cast<uint8_t>(wanted & ~present & ~covered);
}
} // namespace wardrobe
