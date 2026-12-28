#pragma once

#include <vise.hpp>

namespace wardrobe {
void tick_shower_camera(vise::Host host, double delta, bool enabled);
void stop_shower_camera(vise::Host host);
}
