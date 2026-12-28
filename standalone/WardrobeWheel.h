#pragma once

#include <vise.hpp>

namespace wardrobe {
enum class WheelChoice { None, Upper, Lower, Hair };

// A simultaneous press is ambiguous and must not change any outfit.
constexpr WheelChoice wheel_choice(bool upper, bool lower, bool hair = false) {
    if (int(upper) + int(lower) + int(hair) != 1)
        return WheelChoice::None;
    if (hair)
        return WheelChoice::Hair;
    return upper ? WheelChoice::Upper : WheelChoice::Lower;
}

bool start_outfit_wheel(vise::Host host, uintptr_t image);
void stop_outfit_wheel(vise::Host host);
bool outfit_wheel_input(bool on_foot, bool alternate, bool keyboard);
WheelChoice outfit_wheel_choice(vise::Host host, bool can_change, bool upper, bool lower, bool direct_hair);
}
