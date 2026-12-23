#pragma once

#include <vise.hpp>

namespace wardrobe {

vise::NativeHandle wardrobe_preview_actor(uintptr_t image);
bool bind_stock_outfit_action(vise::Host host, uintptr_t image);
void stop_outfit_action(vise::Host host);
uint32_t active_wardrobe_context(uintptr_t image);
void set_wardrobe_keyboard_prompt(bool keyboard);
uint32_t wardrobe_l3_footer_context();
void tick_outfit_action(vise::Host host, uintptr_t image, uint32_t l3_footer_context);
uint64_t player_outfit_apply_revision() noexcept;

class OutfitPreviewScope {
public:
    explicit OutfitPreviewScope(vise::NativeHandle actor);
    ~OutfitPreviewScope();
    OutfitPreviewScope(const OutfitPreviewScope&) = delete;
    OutfitPreviewScope& operator=(const OutfitPreviewScope&) = delete;

private:
    void* previous_{};
};

}
