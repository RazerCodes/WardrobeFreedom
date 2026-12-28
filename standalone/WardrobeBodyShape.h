#pragma once
#include <vise.hpp>

namespace wardrobe {
struct LuciaBustOptions {
    bool enabled{};
    unsigned size{65};
    unsigned fullness{};
    bool operator==(const LuciaBustOptions&) const = default;
};

LuciaBustOptions lucia_bust_settings();
void tick_body_shape(vise::Host host, uintptr_t image, LuciaBustOptions options);
void stop_body_shape(uintptr_t image);
}
