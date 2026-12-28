#pragma once

#include <vise.hpp>

namespace wardrobe {

void initialize_wardrobe_settings();
void tick_wardrobe_settings(vise::Host host, bool owns_extensions);
void stop_wardrobe_settings();
bool alternate_wardrobe_keys();
}
