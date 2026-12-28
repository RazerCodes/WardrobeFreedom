#pragma once

#include <vise.hpp>

namespace wardrobe {
bool standalone_hair_enabled();
bool standalone_shower_enabled();
bool standalone_body_shape_enabled();
void start_wardrobe_extensions(vise::Host host, uintptr_t image);
}
