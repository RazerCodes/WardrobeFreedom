#pragma once

#include <cstdint>

namespace wardrobe {
// Bit positions follow SDL's gamepad button numbers.
enum PadButton : unsigned { pad_a = 0, pad_b = 1, pad_x = 2, pad_y = 3, pad_left = 13, pad_right = 14 };
constexpr bool pad_down(uint32_t buttons, PadButton button) { return (buttons >> button & 1u) != 0; }
// Buttons held on the connected gamepads. Reads only, opens no device.
uint32_t pad_buttons();
}
