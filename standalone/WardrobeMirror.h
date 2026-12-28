#pragma once

#include <vise.hpp>

namespace wardrobe {
bool start_wardrobe_mirror(vise::Host host, uintptr_t image);
void tick_wardrobe_mirror(vise::Host host);
void stop_wardrobe_mirror();
}
