#include "WardrobeOutfitAction.h"
#include "WardrobeExtensions.h"
#include "WardrobeSettings.h"
#include "WardrobeWheel.h"
#include "WardrobeShowerCamera.h"
#include "WardrobeMirror.h"
#include "WardrobeBodyShape.h"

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
bool shower_enabled{};
bool body_shape_enabled{};
void VISE_CALL on_tick(void*, double delta) {
    wardrobe::tick_wardrobe_mirror(host);
    wardrobe::tick_outfit_completion(host);
    wardrobe::tick_wardrobe_settings(host, body_shape_enabled);
    wardrobe::tick_wardrobe_footer();
    wardrobe::tick_shower_camera(host, delta, shower_enabled);
    wardrobe::tick_outfit_action(host, image, wardrobe::wardrobe_l3_footer_context());
    if (body_shape_enabled) {
        wardrobe::tick_body_shape(host, image, wardrobe::lucia_bust_settings());
    }
}

void stop() {
    if (vise_handle_valid(tick))
        host.unregister_tick(tick);
    tick = {};
    if (active) {
        if (body_shape_enabled) {
            wardrobe::stop_body_shape(image);
        }
        wardrobe::stop_wardrobe_mirror();
        wardrobe::stop_shower_camera(host);
        wardrobe::stop_wardrobe_footer();
        wardrobe::stop_wardrobe_settings();
        wardrobe::stop_outfit_wheel(host);
        wardrobe::stop_outfit_action(host);
        wardrobe::stop_outfit_completion(host);
    }
    active = body_shape_enabled = false;
    image = 0;
}
}

VISE_PLUGIN_ENTRY(const vise_host_api_v1* api, vise_plugin_info_v1* info) {
    host = vise::Host(api);
    const auto status = host.check();
    if (status != VISE_OK)
        return status;
    const auto result = vise::fill_info(info, "Wardrobe Freedom", "1.3.0", "Wardrobe Freedom");
    if (result != VISE_OK)
        return result;

    vise_target_image_info_v1 title{};
    title.size = sizeof(title);
    if (host.target_image(&title) != VISE_OK || !title.base_address)
        return VISE_ERR_NOT_SUPPORTED;
    if (title.coff_timestamp != 0x6AF783D4 || title.image_size != 0x0B06D000) {
        host.log(VISE_LOG_WARN, "Wardrobe Freedom: wardrobe UI unsupported for this game build");
        return VISE_ERR_NOT_SUPPORTED;
    }
    image = static_cast<uintptr_t>(title.base_address);
    wardrobe::initialize_wardrobe_settings();
    if (!wardrobe::start_outfit_completion(host))
        return VISE_ERR_UNAVAILABLE;
    active = true;
    if (!wardrobe::bind_stock_outfit_action(host, image) || !wardrobe::start_wardrobe_footer(host, image)) {
        stop();
        return VISE_ERR_UNAVAILABLE;
    }
    if (!wardrobe::start_outfit_wheel(host, image))
        host.log(VISE_LOG_WARN, "Wardrobe Freedom: native Outfit wheel hook unavailable");
    shower_enabled = wardrobe::standalone_shower_enabled();
    body_shape_enabled = wardrobe::standalone_body_shape_enabled();
    const auto tick_status = host.register_tick(&on_tick, nullptr, &tick);
    if (tick_status != VISE_OK) {
        stop();
        return tick_status;
    }
    wardrobe::start_wardrobe_extensions(host, image);
    host.log(VISE_LOG_INFO, "Wardrobe Freedom: standalone outfit completion and stock wardrobe controls active");
    return VISE_OK;
}

VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1*) {
    stop();
}
