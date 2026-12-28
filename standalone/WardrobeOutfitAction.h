#pragma once

#include <vise.hpp>
#include <vise/game_ui.hpp>

namespace wardrobe {

vise::NativeHandle wardrobe_preview_actor(uintptr_t image);
enum class PreviewRefresh { Unavailable, Refused, Applied };
PreviewRefresh refresh_closet_preview(vise::Host host, uint32_t context, vise::NativeHandle wearer, vise::NativeHandle appearance);
bool copy_closet_preview(vise::Host host, uint32_t context, vise::NativeHandle wearer, uint32_t collection);
bool bind_stock_outfit_action(vise::Host host, uintptr_t image);
void stop_outfit_action(vise::Host host);
uint32_t native_wardrobe_context(uintptr_t image);
uint32_t active_wardrobe_context(uintptr_t image);
bool wardrobe_stand_engaged();
void set_wardrobe_keyboard_prompt(bool keyboard);
uint32_t wardrobe_l3_footer_context();
uint32_t wardrobe_underwear_footer_context();
uint32_t wardrobe_underwear_focus();
bool wardrobe_underwear_enabled();
bool tick_shower_grooming(vise::Host host, const vise_gameui_api_v1& ui, vise::NativeHandle actor, int direction);
void stop_shower_grooming(vise::Host host, const vise_gameui_api_v1& ui);
void tick_outfit_action(vise::Host host, uintptr_t image, uint32_t l3_footer_context);
uint64_t player_outfit_apply_revision() noexcept;
uintptr_t body_shape_actor(bool native_preview) noexcept;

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
