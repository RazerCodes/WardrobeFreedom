#pragma once

#include <vise.hpp>
#include <vise/game_ui.hpp>

namespace wardrobe {
bool outfit_wheel_hair_available(uintptr_t image);
uint32_t toggle_outfit_wheel_hair(vise::Host host);
void sync_hair_preferences(const vise_gameui_api_v1& ui);
void stop_hair_preferences();
bool saved_hair_restore_due(vise::NativeHandle ped, uint64_t now);
uint32_t restore_saved_hair(vise::Host host, uint64_t now);
}
