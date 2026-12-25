#include "WardrobeOutfitAction.h"

#include <vise.hpp>

namespace wardrobe {
bool start_outfit_completion(vise::Host host);
void tick_outfit_completion(vise::Host host);
void stop_outfit_completion(vise::Host host);
bool start_wardrobe_footer(vise::Host host, uintptr_t image);
void tick_wardrobe_footer();
void stop_wardrobe_footer();
}

namespace {
vise::Host host{nullptr};
vise_handle_t tick{};
uintptr_t image{};
bool active{};
// Another game build: no hooks and no footer, only the keys, which use native functions alone.
bool natives_only{};

void VISE_CALL on_tick(void*, double) {
    if (natives_only) {
        wardrobe::tick_outfit_action(host, 0, 0);
        return;
    }
    wardrobe::tick_outfit_completion(host);
    wardrobe::tick_wardrobe_footer();
    wardrobe::tick_outfit_action(host, image, wardrobe::wardrobe_l3_footer_context());
}

void stop() {
    if (vise_handle_valid(tick))
        host.unregister_tick(tick);
    tick = {};
    if (natives_only)
        wardrobe::stop_outfit_action(host);
    natives_only = false;
    if (active) {
        wardrobe::stop_wardrobe_footer();
        wardrobe::stop_outfit_action(host);
        wardrobe::stop_outfit_completion(host);
    }
    active = false;
    image = 0;
}
}

VISE_PLUGIN_ENTRY(const vise_host_api_v1* api, vise_plugin_info_v1* info) {
    host = vise::Host(api);
    const auto status = host.check();
    if (status != VISE_OK)
        return status;
    const auto result = vise::fill_info(info, "Wardrobe Freedom", "1.2.0", "Wardrobe Freedom");
    if (result != VISE_OK)
        return result;

    vise_target_image_info_v1 title{};
    title.size = sizeof(title);
    if (host.target_image(&title) != VISE_OK || !title.base_address)
        return VISE_ERR_NOT_SUPPORTED;
    if (title.coff_timestamp != 0x6AF783D4 || title.image_size != 0x0B06D000) {
        if (!host.has_natives()) {
            host.log(VISE_LOG_WARN, "Wardrobe Freedom: unknown game build and no native functions");
            return VISE_ERR_NOT_SUPPORTED;
        }
        natives_only = true;
        const auto registered = host.register_tick(&on_tick, nullptr, &tick);
        if (registered != VISE_OK) {
            stop();
            return registered;
        }
        host.log(VISE_LOG_WARN, "Wardrobe Freedom: unknown game build. Only Num 7 and Num 9 work; "
                                "the game may put clothes back on by itself");
        return VISE_OK;
    }
    image = static_cast<uintptr_t>(title.base_address);
    if (!wardrobe::start_outfit_completion(host))
        return VISE_ERR_UNAVAILABLE;
    active = true;
    if (!wardrobe::bind_stock_outfit_action(host, image) || !wardrobe::start_wardrobe_footer(host, image)) {
        stop();
        return VISE_ERR_UNAVAILABLE;
    }
    const auto tick_status = host.register_tick(&on_tick, nullptr, &tick);
    if (tick_status != VISE_OK) {
        stop();
        return tick_status;
    }
    host.log(VISE_LOG_INFO, "Wardrobe Freedom: standalone outfit completion and stock wardrobe controls active");
    return VISE_OK;
}

VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1*) {
    stop();
}
