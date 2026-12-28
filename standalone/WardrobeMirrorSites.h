#pragma once
#include <array>
#include <cstdint>

namespace wardrobe::mirror_layout {
// GTA VI 1.0.2.1 shared-script layout.
// Prefix digests cover the 24 bytes before each length-test operand.
struct HairLengthSite { uint32_t offset; uint64_t prefix; uint32_t operand; };
inline constexpr std::array hair_length_sites{
    HairLengthSite{0x754309, 0x95dae3a89ecde0d4ull, 0xbe435fdeu},
    HairLengthSite{0x754342, 0x9454673b3239a24cull, 0x6041ae3du},
    HairLengthSite{0x96a09a, 0x9e5460ef7cd1e055ull, 0xbe435fdeu},
    HairLengthSite{0x96a0d4, 0x54834e5d1bade225ull, 0x6041ae3du},
    HairLengthSite{0x9bb91f, 0x2e8b8455524a3694ull, 0xbe435fdeu},
    HairLengthSite{0x9bb958, 0x6b474f78f1526b63ull, 0x6041ae3du},
    HairLengthSite{0x9bbf7b, 0xf5ee3c8907047697ull, 0xbe435fdeu},
    HairLengthSite{0x9bbfb4, 0xc8b66efa1e760d88ull, 0x6041ae3du},
};
}
