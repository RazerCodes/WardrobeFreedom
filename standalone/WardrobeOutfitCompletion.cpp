#include "WardrobeOutfitAction.h"

#include <algorithm>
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
constexpr uintptr_t local_player_rva = 0xAB56E38;
constexpr uintptr_t ped_pool_rva = 0xABB6918;
constexpr uintptr_t outfit_mutex_rva = 0xAAD44E0;
constexpr uintptr_t enter_mutex_rva = 0x4B40;
constexpr uintptr_t leave_mutex_rva = 0x4D9DAB0;
constexpr uintptr_t apply_appearance_rva = 0x19E4E60;
constexpr uintptr_t copy_appearance_rva = 0x1AD8A60;
constexpr size_t ped_pool_limit = 4096;
constexpr auto build_entry = std::to_array<uint8_t>({
    0x55, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x53, 0x48, 0x81, 0xEC, 0xA8, 0, 0, 0});
constexpr auto check_entry = std::to_array<uint8_t>({
    0x8B, 0x02, 0x84, 0xC9, 0x75, 0x13, 0x89, 0xC1, 0x83, 0xE1, 0x18, 0x83, 0xF9, 0x10});
constexpr auto resolver_entry = std::to_array<uint8_t>({0x56, 0x48, 0x83, 0xEC, 0x20, 0xE8, 0x86, 0x8F, 0x1C, 0xFB});
constexpr auto enter_mutex_entry = std::to_array<uint8_t>({
    0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x28, 0x8B, 0x69, 0x1C});
constexpr auto leave_mutex_entry = std::to_array<uint8_t>({0x48, 0x8B, 0x01, 0xFF, 0x49, 0x10, 0x75, 0x2A});
constexpr auto apply_appearance_entry = std::to_array<uint8_t>({
    0x56, 0x57, 0x53, 0x48, 0x81, 0xEC, 0x90, 0x00, 0x00, 0x00, 0x48, 0x8B, 0xB4, 0x24, 0xD8, 0x00});
constexpr auto copy_appearance_entry = std::to_array<uint8_t>({0x41, 0xB0, 0x02, 0xE9, 0xA8, 0x03, 0x00, 0x00});
constexpr uint32_t skip_fallbacks = 0x02 | 0x04 | 0x08;

using BuildOutfit = uint64_t(uint32_t, void*, void*, void*, void*, uint32_t);
using NeedsCompletion = uint8_t(bool, uint32_t*);
using ResolvePed = void*(const uint64_t*);
using NativeMutex = void(void*);
using ApplyAppearance = uint8_t(void*, const void*, uint8_t, void*, const void*, const void*);
using CopyAppearance = uint8_t(void*, uint32_t);

uintptr_t image{};
BuildOutfit* stock_build{};
NeedsCompletion* stock_needs_completion{};
vise_handle_t build_hook{}, check_hook{};
std::atomic<void*> player{}, preview{};
std::atomic<bool> observed{};
std::atomic<uint64_t> apply_revision{};
thread_local bool skip_completion{};
thread_local void* synchronous_preview{};

struct PedPool {
    uintptr_t objects{}, vtable{}, model{};
    uint32_t stride{};
    bool operator==(const PedPool&) const = default;
};

struct PoolPed {
    uintptr_t address{};
    uint32_t entity{};
    bool operator==(const PoolPed&) const = default;
};

struct PreviewSearch {
    PedPool pool{};
    uintptr_t wearer{};
    uint32_t context{};
    size_t cursor{}, count{}, baseline_count{};
    std::array<PoolPed, 8> sample{}, baseline{};
    bool baseline_ready{};
    PoolPed previous{}, confirmed{};
    uint64_t next_scan{}, expires{};
};

PreviewSearch search;
bool can_access_preview_clone{};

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
    if (!image || !actor.valid())
        return nullptr;
    const uint64_t handle[]{actor.lo, actor.hi};
    __try {
        return reinterpret_cast<ResolvePed*>(image + resolve_ped_rva)(handle);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

bool read_bytes(uintptr_t address, void* value, size_t size) {
    SIZE_T actual{};
    return address >= 0x10000 && address <= 0x7FFFFFFFFFFFull &&
        ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address), value, size, &actual) &&
        actual == size;
}

template <typename T>
bool read(uintptr_t address, T& value) {
    return read_bytes(address, &value, sizeof(value));
}

PedPool preview_pool(uintptr_t wearer) {
    PedPool pool{};
    uintptr_t pool_header{};
    if (wearer && read(wearer, pool.vtable) && pool.vtable &&
        read(wearer + 0x20, pool.model) && pool.model &&
        read(image + ped_pool_rva, pool_header) && read(pool_header, pool.objects) && pool.objects &&
        read(pool_header + 8, pool.stride) && pool.stride >= 0x100 && pool.stride <= 0x10000)
        return pool;
    return {};
}

PoolPed pool_ped(uintptr_t address, uintptr_t vtable) {
    uintptr_t model{};
    uint32_t entity{};
    const auto& pool = search.pool;
    if (address != search.wearer && vtable == pool.vtable &&
        read(address + 0x20, model) && model == pool.model &&
        read(address + 0x9C, entity) && entity &&
        (entity & 0xFFFFu) == (address - pool.objects) / pool.stride)
        return {address, entity};
    return {};
}

// Reuse the live same-model ped pool layout established for the native
// wardrobe preview. Look for an actor born after the real stand opened.
bool scan_preview_pool() {
    static std::array<std::byte, 0x20000> bytes{};
    LARGE_INTEGER start{}, frequency{}, now{};
    QueryPerformanceCounter(&start);
    QueryPerformanceFrequency(&frequency);
    const auto stride = search.pool.stride;
    const auto baseline_end = search.baseline.begin() + search.baseline_count;
    while (search.cursor < ped_pool_limit && search.count < search.sample.size()) {
        const auto count = std::min(ped_pool_limit - search.cursor, bytes.size() / stride);
        const auto first = search.pool.objects + search.cursor * stride;
        const auto readable = read_bytes(first, bytes.data(), count * stride);
        for (size_t i = 0; i < count; ++i) {
            const auto address = first + i * stride;
            uintptr_t vtable{};
            if (readable) {
                std::memcpy(&vtable, bytes.data() + i * stride, sizeof(vtable));
            } else if (!read(address, vtable)) {
                return true; // End of the allocated slots.
            }
            const auto candidate = pool_ped(address, vtable);
            if (!candidate.address || (search.context &&
                std::find(search.baseline.begin(), baseline_end, candidate) != baseline_end))
                continue;
            search.sample[search.count++] = candidate;
            if (search.count == search.sample.size())
                return true;
        }
        search.cursor += count;
        if (QueryPerformanceCounter(&now) && now.QuadPart - start.QuadPart >= frequency.QuadPart / 1'000)
            break;
    }
    return search.cursor == ped_pool_limit;
}

bool confirmed_clone_is_live() {
    uintptr_t vtable{};
    const auto address = search.confirmed.address;
    return address && read(address, vtable) && pool_ped(address, vtable) == search.confirmed;
}

void update_clone(vise::Host host, uint32_t context, bool engaged, uintptr_t wearer, bool has_native_target) {
    const auto pool = can_access_preview_clone ? preview_pool(wearer) : PedPool{};
    const auto now = GetTickCount64();
    if (wearer != search.wearer || pool != search.pool) {
        search = {};
        search.pool = pool;
        search.wearer = wearer;
    }
    if (context != search.context) {
        search.context = context;
        search.cursor = search.count = 0;
        search.previous = search.confirmed = {};
        search.next_scan = now;
        search.expires = now + 5'000;
        if (!context)
            search.baseline_ready = false;
    }
    if (!pool.objects || has_native_target)
        return;
    if (search.confirmed.address) {
        if (confirmed_clone_is_live())
            return;
        search.previous = search.confirmed = {};
    }
    if ((!context && (engaged || search.baseline_ready)) ||
        (context && (!search.baseline_ready || now > search.expires)) ||
        now < search.next_scan || !scan_preview_pool())
        return;

    if (!context) {
        search.baseline = search.sample;
        search.baseline_count = search.count;
        search.baseline_ready = search.count < search.sample.size();
        search.next_scan = now + 1'000;
    } else {
        const auto candidate = search.count == 1 ? search.sample[0] : PoolPed{};
        if (candidate.address && candidate == search.previous) {
            search.confirmed = candidate;
            host.log(VISE_LOG_INFO, "wardrobe completion: native closet clone identified by its entity slot");
        }
        search.previous = candidate;
        search.next_scan = now + (candidate.address ? 0 : 50);
    }
    search.cursor = search.count = 0;
}

template <typename Operation>
bool with_closet_clone(const Operation& operation) noexcept {
    if (!can_access_preview_clone || !confirmed_clone_is_live())
        return false;
    auto* const mutex = reinterpret_cast<void*>(image + outfit_mutex_rva);
    auto* const enter = reinterpret_cast<NativeMutex*>(image + enter_mutex_rva);
    auto* const leave = reinterpret_cast<NativeMutex*>(image + leave_mutex_rva);
    bool result{};
    __try {
        enter(mutex);
        __try {
            if (confirmed_clone_is_live())
                result = operation(reinterpret_cast<void*>(search.confirmed.address));
        } __finally {
            leave(mutex);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return result;
}

template <size_t Size>
bool entry_matches(uintptr_t rva, const std::array<uint8_t, Size>& expected) {
    std::array<uint8_t, Size> actual{};
    return read_bytes(image + rva, actual.data(), actual.size()) && actual == expected;
}
}

OutfitPreviewScope::OutfitPreviewScope(vise::NativeHandle actor)
    : previous_(synchronous_preview) {
    synchronous_preview = player.load() && actor.valid() ? resolve_actor(actor) : nullptr;
}

OutfitPreviewScope::~OutfitPreviewScope() {
    synchronous_preview = previous_;
}

uintptr_t body_shape_actor(bool native_preview) noexcept {
    return reinterpret_cast<uintptr_t>(native_preview ? preview.load() : player.load());
}

uint64_t player_outfit_apply_revision() noexcept {
    return apply_revision.load(std::memory_order_relaxed);
}

PreviewRefresh refresh_closet_preview(vise::Host host, uint32_t context, vise::NativeHandle wearer, vise::NativeHandle appearance) {
    if (!context || active_wardrobe_context(image) != context)
        return PreviewRefresh::Unavailable;
    const auto player_ped = resolve_actor(wearer);
    if (!player_ped || player_ped != player.load())
        return PreviewRefresh::Unavailable;
    const auto from_stock = wardrobe_preview_actor(image);
    const auto stock_ped = resolve_actor(from_stock);
    if (stock_ped && stock_ped != player_ped) {
        const OutfitPreviewScope scope(from_stock);
        vise::NativeCall call;
        for (const auto argument : {from_stock.lo, from_stock.hi, appearance.lo, appearance.hi, uint64_t{0}})
            call.push_u64(argument);
        if (host.invoke_native(vise::natives::INVENTORY::_APPLY_INVENTORY_ITEM_TO_PED, call) == VISE_OK &&
            call.ctx.return_count && call.ctx.returns[0])
            return PreviewRefresh::Applied;
    }
    if (search.context == context && search.wearer == reinterpret_cast<uintptr_t>(player_ped)) {
        if (confirmed_clone_is_live()) {
            // The inventory native resolves a GUID before applying the loaded
            // appearance. For a menu clone without a GUID, pass its confirmed
            // CPed to that routine with the same mode and empty callbacks.
            const auto applied = with_closet_clone([&](void* clone) {
                const uint64_t key[]{appearance.lo, appearance.hi};
                const std::array<uint64_t, 4> no_callback{};
                return reinterpret_cast<ApplyAppearance*>(image + apply_appearance_rva)(
                    clone, key, 2, nullptr, no_callback.data(), no_callback.data()) != 0;
            });
            return applied ? PreviewRefresh::Applied : PreviewRefresh::Refused;
        }
        search.expires = std::max<uint64_t>(search.expires, GetTickCount64() + 750);
    }
    return stock_ped && stock_ped != player_ped ? PreviewRefresh::Refused : PreviewRefresh::Unavailable;
}

bool copy_closet_preview(vise::Host host, uint32_t context, vise::NativeHandle wearer, uint32_t collection) {
    const auto player_ped = resolve_actor(wearer);
    if (!context || active_wardrobe_context(image) != context || !player_ped || player_ped != player.load())
        return false;
    const auto from_stock = wardrobe_preview_actor(image);
    if (const auto stock_ped = resolve_actor(from_stock); stock_ped && stock_ped != player_ped) {
        vise::NativeCall call;
        call.push_u64(from_stock.lo);
        call.push_u64(from_stock.hi);
        call.push_u32(collection);
        if (host.invoke_native(vise::natives::MISC::_COPY_PED_OUTFIT_TO_COLLECTION, call) == VISE_OK && call.return_u32())
            return true;
    }
    return search.context == context && search.wearer == reinterpret_cast<uintptr_t>(player_ped) &&
        with_closet_clone([&](void* clone) {
            return reinterpret_cast<CopyAppearance*>(image + copy_appearance_rva)(clone, collection) != 0;
        });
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
    can_access_preview_clone = title.image_size >= ped_pool_rva + sizeof(uintptr_t) &&
        entry_matches(enter_mutex_rva, enter_mutex_entry) && entry_matches(leave_mutex_rva, leave_mutex_entry) &&
        entry_matches(apply_appearance_rva, apply_appearance_entry) && entry_matches(copy_appearance_rva, copy_appearance_entry);
    host.log(VISE_LOG_INFO, "wardrobe completion: player and wardrobe preview fallback hooks ready");
    return true;
}

void tick_outfit_completion(vise::Host host) {
    if (!vise_handle_valid(build_hook))
        return;
    vise::NativeCall result;
    const auto status = host.invoke_native(vise::natives::PLAYER::PLAYER_PED_ID, result);
    const auto actor = status == VISE_OK && result.ctx.return_count >= 2 ? result.return_handle() : vise::NativeHandle{};
    uintptr_t local{};
    read(image + local_player_rva, local);
    const auto player_ped = local ? reinterpret_cast<void*>(local) : resolve_actor(actor);
    player = player_ped;
    const auto stock_ped = player_ped ? resolve_actor(wardrobe_preview_actor(image)) : nullptr;
    const auto context = active_wardrobe_context(image);
    update_clone(host, context, wardrobe_stand_engaged(), reinterpret_cast<uintptr_t>(player_ped), stock_ped && stock_ped != player_ped);
    preview = stock_ped && stock_ped != player_ped ? stock_ped :
        context && search.context == context && confirmed_clone_is_live() ? reinterpret_cast<void*>(search.confirmed.address) : nullptr;
    static bool logged{};
    if (!logged && observed.load(std::memory_order_relaxed)) {
        logged = true;
        host.log(VISE_LOG_INFO, "wardrobe completion: suppressed automatic fallback on an owned outfit build");
    }
}

void stop_outfit_completion(vise::Host host) {
    player = preview = nullptr;
    search = {};
    can_access_preview_clone = false;
    if (vise_handle_valid(build_hook))
        host.unregister_hook(build_hook);
    if (vise_handle_valid(check_hook))
        host.unregister_hook(check_hook);
    build_hook = check_hook = {};
}
}
