#include "WardrobeHair.h"
#include "WardrobeMemory.h"

#include <vise_game.hpp>
#include <vise_natives.hpp>
#include <windows.h>

#include <array>
#include <optional>
#include <span>

namespace wardrobe {
namespace {
using vise::game::NativeInvoker;
using namespace vise::natives;

constexpr std::array<uint32_t, 2> characters{0xD058819F, 0x072B3FF4};
constexpr uint32_t looks_slot = 0x3DB5F65A;
constexpr uint32_t hair_category = 0x864B03AE;
constexpr uint32_t tied = 0xC9DA2588;
constexpr uint32_t loose = 0x44E21C90;

// GTA VI 1.0.2.1 wardrobe bindings. Item/state pairs are part of the title ABI.
constexpr uintptr_t outfit_entry = 0x1143140;
constexpr uintptr_t list_states_entry = 0x03E46030;
constexpr uintptr_t redress_entry = 0x027C6390;
constexpr uintptr_t catalog_lock = 0xAAD44E0;
constexpr uintptr_t enter_catalog = 0x4B40;
constexpr uintptr_t leave_catalog = 0x4D9DAB0;
constexpr uintptr_t mission_flag = 0x98F84A8;

struct ItemState { uint32_t item, state; };
struct OutfitView { uint32_t reserved, size; uintptr_t items; };
struct StateQuery { uint32_t capacity, size; uint32_t* output; };
struct HairContext {
    uint32_t actor, outfit;
    bool jason;
    ItemState hair;
};

class HairCatalog {
public:
    bool bind(uintptr_t image) {
        image_ = 0;
        if (!image ||
            !matches(image + outfit_entry, 0x077223AD2B886419ull) ||
            !matches(image + list_states_entry, 0xF7A947BAB736D51Eull) ||
            !matches(image + redress_entry, 0x1127449930D6EF45ull))
            return false;
        image_ = image;
        return true;
    }

    bool active() const { return image_ != 0; }

    bool can_redress(vise::Host host) const {
        const NativeInvoker native(host);
        uint8_t mission{};
        return active() && read(image_ + mission_flag, &mission, sizeof mission) && !mission &&
               !native.call<bool>(STREAMING::IS_PLAYER_SWITCH_IN_PROGRESS) &&
               native.call<bool>(0x0430B50DC8065BD9ull) && native.call<bool>(0xB7CB1BED799F158Eull);
    }

    std::optional<HairContext> current(vise::Host host) const {
        const NativeInvoker native(host);
        const auto player = native.call<vise::NativeHandle>(PLAYER::PLAYER_PED_ID);
        if (!player.valid() || native.call<bool>(ENTITY::IS_ENTITY_DEAD, player))
            return {};

        for (size_t index = 0; index < characters.size(); ++index) {
            const auto actor = characters[index];
            const auto persistent = native.call<vise::NativeHandle>(0xCFF4391AEED220A9ull, actor);
            if (!persistent.valid() ||
                native.call<vise::NativeHandle>(PERSCHAR::_GET_PERSCHAR_PED_INDEX, persistent) != player)
                continue;
            const auto outfit = native.call<uint32_t>(0x0E21C2761D0FB0EBull, actor, looks_slot);
            if (!outfit || (outfit & 0xFFFF) == 0xFFFF)
                return {};
            if (const auto hair = find_hair(native, outfit))
                return HairContext{actor, outfit, index == 1, *hair};
        }
        return {};
    }

    std::span<const uint32_t> states(uint32_t item, std::span<uint32_t> storage) const {
        StateQuery query{static_cast<uint32_t>(storage.size()), 0, storage.data()};
        auto* const lock = reinterpret_cast<void*>(image_ + catalog_lock);
        entry<void(*)(void*)>(enter_catalog)(lock);
        const auto found = entry<uint8_t(*)(uint8_t, uint32_t, StateQuery*)>(list_states_entry)(0, item, &query);
        entry<void(*)(void*)>(leave_catalog)(lock);
        return found && query.size <= storage.size() ? storage.first(query.size)
                                                     : std::span<const uint32_t>{};
    }

    bool apply(vise::Host host, const HairContext& context, uint32_t state) const {
        const NativeInvoker native(host);
        const uint64_t item_state = uint64_t(state) << 32 | context.hair.item;
        if (!native.call<bool>(0xE06C2F161AC98A65ull, context.outfit, item_state))
            return false;
        entry<void(*)(uint32_t)>(redress_entry)(context.actor);
        return true;
    }

private:
    static bool read(uintptr_t address, void* data, size_t size) {
        SIZE_T actual{};
        return address && ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address),
                                            data, size, &actual) && actual == size;
    }

    static bool matches(uintptr_t address, uint64_t expected) {
        std::array<uint8_t, 16> bytes{};
        if (!read(address, bytes.data(), bytes.size()))
            return false;
        uint64_t fingerprint = 0xcbf29ce484222325ull;
        for (const auto byte : bytes)
            fingerprint = (fingerprint ^ byte) * 0x100000001b3ull;
        return fingerprint == expected;
    }

    template<typename Function>
    Function entry(uintptr_t offset) const { return reinterpret_cast<Function>(image_ + offset); }

    std::optional<ItemState> find_hair(const NativeInvoker& native, uint32_t outfit) const {
        OutfitView view{};
        std::array<ItemState, 128> items{};
        const auto location = entry<uintptr_t(*)(uint32_t)>(outfit_entry)(outfit);
        if (!read(location, &view, sizeof view) || view.size > items.size() || !view.size ||
            !read(view.items, items.data(), view.size * sizeof(ItemState)))
            return {};
        for (const auto& pair : std::span{items}.first(view.size))
            if (pair.item && native.call<uint32_t>(0xDD880D8F2B9452E2ull, pair.item) == hair_category)
                return pair;
        return {};
    }

    uintptr_t image_{};
};

HairCatalog catalog;
HairPreferences preferences;
OutfitSave save{"WardrobeFreedom.HairState"};
constexpr unsigned restore_samples = 4;
struct RestoreWindow {
    vise::NativeHandle actor{};
    uint64_t retry_at{};
    unsigned attempts{};
};
RestoreWindow restore;

bool supports(std::span<const uint32_t> states, uint32_t value) {
    return value && std::ranges::find(states, value) != states.end();
}
}

bool outfit_wheel_hair_available(uintptr_t image) {
    return catalog.bind(image);
}

uint32_t toggle_outfit_wheel_hair(vise::Host host) {
    if (!catalog.can_redress(host))
        return 0;
    const auto context = catalog.current(host);
    if (!context)
        return 0;
    const auto& hair = context->hair;
    std::array<uint32_t, 40> storage{};
    const auto states = catalog.states(hair.item, storage);
    const auto untied = std::ranges::find_if(states, [](uint32_t value) { return value && value != tied; });
    if (untied == states.end() || !supports(states, tied))
        return 0;

    const auto saved = preferences.get(context->jason, hair.item);
    const auto default_loose = supports(states, loose) ? loose : *untied;
    const auto saved_loose = saved.loose != tied && supports(states, saved.loose) ? saved.loose : default_loose;
    const auto next = hair.state == tied ? saved_loose : tied;
    if (!catalog.apply(host, *context, next))
        return 0;
    preferences.remember(context->jason, {hair.item, next, next == tied ? hair.state : next});
    restore.attempts = restore_samples;
    return hair.item;
}

void sync_hair_preferences(const vise_gameui_api_v1& ui) {
    if (!catalog.active())
        return;
    if (save.poll(ui, preferences))
        restore = {};
    save.publish(ui, preferences);
}

void stop_hair_preferences() {
    catalog = {};
    restore = {};
    preferences = {};
    save = OutfitSave{"WardrobeFreedom.HairState"};
}

bool saved_hair_restore_due(vise::NativeHandle ped, uint64_t now) {
    if (!catalog.active() || preferences.empty() || !ped.valid())
        return false;
    if (ped != restore.actor)
        restore = {ped, now + 1500, 0};
    return restore.attempts < restore_samples && now >= restore.retry_at;
}

uint32_t restore_saved_hair(vise::Host host, uint64_t now) {
    restore.retry_at = now + 750;
    if (!catalog.can_redress(host))
        return 0;
    ++restore.attempts;
    const auto context = catalog.current(host);
    if (!context)
        return 0;
    const auto saved = preferences.get(context->jason, context->hair.item);
    if (!saved.item || saved.state == context->hair.state)
        return 0;
    std::array<uint32_t, 40> storage{};
    if (!supports(catalog.states(saved.item, storage), saved.state) || !catalog.apply(host, *context, saved.state))
        return 0;
    host.log(VISE_LOG_INFO, "wardrobe hair: restored the saved state of the current hairstyle");
    return saved.item;
}
}
