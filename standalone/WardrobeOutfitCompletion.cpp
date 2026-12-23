#include "WardrobeOutfitAction.h"

#include <array>
#include <atomic>
#include <cstring>
#include <intrin.h>
#include <windows.h>
#include <vise_natives.hpp>

namespace wardrobe {
void stop_outfit_completion(vise::Host host);

namespace {
constexpr uintptr_t builder_rva = 0x2772770;
constexpr uintptr_t completeness_rva = 0x2777B70;
constexpr uintptr_t resolve_ped_rva = 0x526E340;
constexpr auto build_entry = std::to_array<uint8_t>({
    0x55, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x53, 0x48, 0x81, 0xEC, 0xA8, 0, 0, 0});
constexpr auto check_entry = std::to_array<uint8_t>({
    0x8B, 0x02, 0x84, 0xC9, 0x75, 0x13, 0x89, 0xC1, 0x83, 0xE1, 0x18, 0x83, 0xF9, 0x10});
constexpr auto resolver_entry = std::to_array<uint8_t>({0x56, 0x48, 0x83, 0xEC, 0x20, 0xE8, 0x86, 0x8F, 0x1C, 0xFB});
constexpr uint32_t skip_fallbacks = 0x02 | 0x04 | 0x08;

using BuildOutfit = uint64_t(uint32_t, void*, void*, void*, void*, uint32_t);
using NeedsCompletion = uint8_t(bool, uint32_t*);
using ResolvePed = void*(const uint64_t*);

uintptr_t image{};
BuildOutfit* stock_build{};
NeedsCompletion* stock_needs_completion{};
vise_handle_t build_hook{}, check_hook{};
std::atomic<void*> player{}, preview{};
std::atomic<bool> observed{};
std::atomic<uint64_t> apply_revision{};
thread_local bool skip_completion{};
thread_local void* synchronous_preview{};

struct RestoreScope {
    bool previous;
    ~RestoreScope() { skip_completion = previous; }
};

uint64_t build_outfit(uint32_t collection, void* ped, void* item, void* top, void* bottom, uint32_t flags) {
    const RestoreScope scope{skip_completion};
    const bool player_target = ped && ped == player.load();
    skip_completion = ped && (player_target || ped == synchronous_preview || ped == preview.load()) &&
        (collection & 0xFFFFu) != 0xFFFFu;
    const auto result = stock_build(collection, ped, item, top, bottom, skip_completion ? flags | skip_fallbacks : flags);
    if (player_target && skip_completion && (result & 0xFF))
        apply_revision.fetch_add(1, std::memory_order_relaxed);
    return result;
}

uint8_t needs_completion(bool male, uint32_t* state) {
    const auto needed = stock_needs_completion(male, state);
    const auto caller = reinterpret_cast<uintptr_t>(_ReturnAddress()) - image;
    if (needed && skip_completion && state && (caller == 0x2773133 || caller == 0x277345A || caller == 0x277381B)) {
        // The builder treats this result as “no fallback needed”. It owns its
        // successful cleanup and return; invalid input still returns upstream.
        observed.store(true, std::memory_order_relaxed);
        return 0;
    }
    return needed;
}

void* resolve_actor(vise::NativeHandle actor) noexcept {
    if (!actor.valid())
        return nullptr;
    const uint64_t handle[]{actor.lo, actor.hi};
    __try {
        return reinterpret_cast<ResolvePed*>(image + resolve_ped_rva)(handle);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}
}

OutfitPreviewScope::OutfitPreviewScope(vise::NativeHandle actor)
    : previous_(synchronous_preview) {
    synchronous_preview = player.load() && actor.valid() ? resolve_actor(actor) : nullptr;
}

OutfitPreviewScope::~OutfitPreviewScope() {
    synchronous_preview = previous_;
}

uint64_t player_outfit_apply_revision() noexcept {
    return apply_revision.load(std::memory_order_relaxed);
}

bool start_outfit_completion(vise::Host host) {
    vise_target_image_info_v1 title{};
    title.size = sizeof(title);
    if (host.target_image(&title) != VISE_OK || !title.base_address ||
        title.image_size < resolve_ped_rva + resolver_entry.size())
        return false;
    image = static_cast<uintptr_t>(title.base_address);
    if (std::memcmp(reinterpret_cast<const void*>(image + resolve_ped_rva), resolver_entry.data(), resolver_entry.size()) != 0 ||
        host.register_hook(completeness_rva, &needs_completion, &stock_needs_completion, &check_hook, check_entry) != VISE_OK ||
        host.register_hook(builder_rva, &build_outfit, &stock_build, &build_hook, build_entry) != VISE_OK) {
        stop_outfit_completion(host);
        host.log(VISE_LOG_WARN, "wardrobe completion: game entry or hook unavailable");
        return false;
    }
    host.log(VISE_LOG_INFO, "wardrobe completion: player and wardrobe preview fallback hooks ready");
    return true;
}

void tick_outfit_completion(vise::Host host) {
    if (!vise_handle_valid(build_hook))
        return;
    vise::NativeCall result;
    const auto status = host.invoke_native(vise::natives::PLAYER::PLAYER_PED_ID, result);
    const auto actor = status == VISE_OK && result.ctx.return_count >= 2 ? result.return_handle() : vise::NativeHandle{};
    player = resolve_actor(actor);
    preview = player.load() ? resolve_actor(wardrobe_preview_actor(image)) : nullptr;
    static bool logged{};
    if (!logged && observed.load(std::memory_order_relaxed)) {
        logged = true;
        host.log(VISE_LOG_INFO, "wardrobe completion: suppressed automatic fallback on an owned outfit build");
    }
}

void stop_outfit_completion(vise::Host host) {
    player = preview = nullptr;
    if (vise_handle_valid(build_hook))
        host.unregister_hook(build_hook);
    if (vise_handle_valid(check_hook))
        host.unregister_hook(check_hook);
    build_hook = check_hook = {};
}
}
