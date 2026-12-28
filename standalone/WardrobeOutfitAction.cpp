#include "WardrobeOutfitAction.h"
#include "WardrobeLocale.h"
#include "BodyLayers.h"
#include "WardrobeMemory.h"
#include "WardrobeUnderwear.h"
#include "WardrobeSettings.h"
#include "WardrobeWheel.h"
#include "WardrobeHair.h"
#include "WardrobeStandSession.h"

#include <vise_natives.hpp>
#include <vise_game.hpp>
#include <vise/game_input_pad.hpp>
#include <wardrobe_catalog_data.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <span>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <Xinput.h>
#include <initializer_list>
#include <mutex>

namespace wardrobe {
namespace {

using namespace vise::natives;
constexpr uint64_t load_collection = 0x564953454F434C31ull;
constexpr uint64_t read_collection_item = 0x564953454F434931ull;
constexpr uint32_t jason = 0x072B3FF4;
constexpr uint32_t lucia = 0xD058819F;
constexpr uint32_t lucia_hidden_upper[]{0x49400CA6, 0xCBED6043, 0xE9045A2A};
constexpr uint32_t left_thumb_click = 0x1000;
constexpr uint32_t right_thumb_click = 0x2000;
constexpr uint32_t wardrobe_binding_key = 0x37A25411;
constexpr uint32_t wardrobe_type = 0x4CA5E11C;
constexpr uintptr_t binding_registry_rva = 0x09E24948;

// Stock top, jacket and bra tags used by VISE's Scarlett wardrobe implementation.
constexpr uint32_t upper_tags[]{
    0x1B3E549C, 0xD0C4E8D3, 0xC4F25EB5,
    0xB7174333, 0x2530336D, 0x1D36A415, 0x3F50F104, 0xCDC8E407, 0xC18815D6,
    0x690FFEE0, 0x2CAA4535, 0x332E92D8, 0x70D4BE6A, 0x0818A780, 0x7C3C43E7,
    0x34596CE1, 0xB094E700, 0x05DCC7A8, 0xA997270C, 0x05028601, 0xF8B760F6,
    0xB82D0DBA, 0xAD664D61, 0x53D302D9, 0xE06D30CE, 0xECE2D351, 0x9DEBFCC2,
    0x485EE834, 0x52B16A2E, 0x995B4F19, 0xAC641C9A, 0x69BE105F, 0x58FED40C,
};

// Scarlett lower-garment tags from the same VISE wardrobe provider.
constexpr uint32_t lower_tags[]{
    0x1D4C528A, 0xC9A23663, 0xAED56539,  // Pants
    0x917311A8, 0x49C12CE0, 0xF5D208E9,  // Shorts
    0xA0E3AB7F, 0xDAB87ACE, 0xFC364CF7,  // Skirts
    0x4E347DC1, 0x6EDE472E, 0x121D2B2B,  // Base bottoms
};

struct OutfitItems {
    std::array<uint64_t, 128> items{};
    size_t count{};
    bool operator==(const OutfitItems&) const = default;
};

bool same_pieces(const OutfitItems& left, const OutfitItems& right) {
    return left.count == right.count &&
        std::is_permutation(left.items.begin(), left.items.begin() + left.count, right.items.begin());
}

enum class Removal { Upper, Lower, RestoreUpper, RestoreLower, Preserve, WithoutUnderwear, RestoreUnderwear };

bool temporary_underwear_action(Removal removal) {
    return removal == Removal::WithoutUnderwear || removal == Removal::RestoreUnderwear;
}

struct Action {
    uint32_t context{};
    uint32_t character{};
    uint32_t preview_outfit{};
    uint32_t worn_outfit{};
    uint32_t collection{};
    vise::NativeHandle ped{};
    vise::NativeHandle request{};
    OutfitItems original{};
    OutfitItems filtered{};
    ULONGLONG deadline{};
    Removal removal{Removal::Upper};
    uint8_t added_layers{};
};

Action action{};
struct OutfitGuard {
    vise::NativeHandle ped{};
    uint32_t character{};
    uint32_t outfit{};
    OutfitItems worn{};
    OutfitItems upper{};
    OutfitItems lower{};
    uint8_t owned_layers{};
};

OutfitGuard outfit_guard{};
RemovedClothes removed_clothes{};
OutfitSave outfit_save{};
UnderwearPreference underwear;
OutfitSave underwear_save{"WardrobeFreedom.LuciaUnderwear"};
std::atomic<uint32_t> underwear_focus{};
std::atomic<bool> underwear_enabled{};
struct UnderwearWear {
    vise::NativeHandle actor{};
    uint32_t context{};
    uint64_t revision{};
    ULONGLONG deadline{};
};
UnderwearWear underwear_wear{};
OutfitItems underwear_before{}, underwear_after{};
vise::NativeHandle underwear_actor{};
bool restore_underwear{};
bool probe_underwear{};
uint32_t previous_underwear_context{};
uint32_t previous_underwear_worn{};
ULONGLONG underwear_transition_until{};
ULONGLONG underwear_recheck_until{};
ULONGLONG next_underwear_check{};
ULONGLONG next_underwear_preview{};
vise_gameui_api_v1 save_ui{};
ULONGLONG next_recall{};
ULONGLONG verify_restored_at{};
struct GameNativeCall {
    uint64_t* args;
    uint64_t* result;
    int32_t arg_count;
    int32_t reserved;
};
using StockCommit = void(GameNativeCall*);
StockCommit* stock_commit{};
StockCommit* stock_quick_apply{};
StockCommit* stock_preview_apply{};
vise_handle_t quick_apply_hook{};
vise_handle_t preview_apply_hook{};
std::recursive_mutex action_lock;
struct Selection {
    uint32_t context{};
    uint64_t item{};
    ULONGLONG deadline{};
};
Selection stock_selection{};
struct PendingPreview {
    uint32_t context{}, character{}, selected_outfit{}, collection{};
    vise::NativeHandle wearer{}, appearance{};
    OutfitItems original{}, changed{};
    uint64_t selection_revision{}, deadline{}, check_at{};
    bool submitted{}, verified{}, watch_equip{}, reapplied{}, preview_only{};
};
PendingPreview pending_preview;
uint64_t preview_selection_revision{};
uint32_t preview_context{};
std::atomic<uint32_t> clothing_preview_context{};
vise::NativeHandle preview_actor{};
struct PendingRestore {
    Selection selection{};
    ULONGLONG settle_deadline{};
    ULONGLONG next_sample{};
    bool layer_only{};
    uint32_t hair_piece{};
};
PendingRestore pending_restore{};
struct HairRedress {
    vise::NativeHandle ped{};
    uint32_t character{}, outfit{}, piece{};
    uint64_t settle_at{};
};
HairRedress hair_redress{};
WheelChoice deferred_wheel_choice{};
bool previous_drop_held{};
uint64_t last_player_apply{};
ULONGLONG next_layer_watch{};
ULONGLONG next_layer_event_probe{};
vise_handle_t stock_commit_hook{};
uintptr_t hook_image{};
using ShopEvent = void(uint32_t, const void*, uint16_t);
ShopEvent* stock_shop_event{};
vise_handle_t shop_event_hook{};
WardrobeStandSession wardrobe_stand;

void observe_shop_event(uint32_t event, const void* data, uint16_t size) {
    if ((event == WardrobeStandSession::opened || event == WardrobeStandSession::closed) &&
        data && size >= sizeof(uint32_t)) {
        uint32_t stand{};
        std::memcpy(&stand, data, sizeof stand);
        wardrobe_stand.observe(event, stand, GetTickCount());
    }
    stock_shop_event(event, data, size);
}

uint32_t previous_context{};
uint32_t pressed_sticks{};
uint32_t queued_sticks{};
uint32_t queued_keys{};
uint32_t previous_keys{};
uint32_t previous_pad_buttons{};
bool previous_pad_motion{};
bool previous_keyboard_focus{};
bool keyboard_prompt{};
bool previous_keyboard_layout{};
bool previous_wheel_input{};

constexpr std::array<int, 16> wardrobe_keys{
    'U', 'O', VK_RETURN, VK_ESCAPE, VK_BACK, VK_SPACE, VK_UP, VK_DOWN, VK_LEFT,
    VK_RIGHT, 'W', 'A', 'S', 'D', VK_LBUTTON, VK_CONTROL
};

struct KeyboardState {
    uint32_t keys{};
    bool focused{};
    bool modified{};
};

template <size_t N>
KeyboardState read_keys(const std::array<int, N>& watched) {
    struct Api {
        decltype(&GetForegroundWindow) foreground{};
        decltype(&GetWindowThreadProcessId) process{};
        decltype(&GetAsyncKeyState) key{};
    };
    static const auto api = [] {
        const auto module = LoadLibraryExW(L"user32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!module)
            return Api{};
        return Api{
            reinterpret_cast<decltype(Api::foreground)>(GetProcAddress(module, "GetForegroundWindow")),
            reinterpret_cast<decltype(Api::process)>(GetProcAddress(module, "GetWindowThreadProcessId")),
            reinterpret_cast<decltype(Api::key)>(GetProcAddress(module, "GetAsyncKeyState"))
        };
    }();
    DWORD owner{};
    if (!api.foreground || !api.process || !api.key || !api.process(api.foreground(), &owner) ||
        owner != GetCurrentProcessId())
        return {};

    KeyboardState state{0, true, false};
    for (size_t i = 0; i < watched.size(); ++i)
        if (api.key(watched[i]) & 0x8000)
            state.keys |= 1u << i;
    state.modified = ((api.key(VK_SHIFT) | api.key(VK_CONTROL) | api.key(VK_MENU)) & 0x8000) != 0;
    return state;
}

KeyboardState read_keyboard() {
    auto watched = wardrobe_keys;
    if (alternate_wardrobe_keys()) {
        watched[0] = 'J';
        watched[1] = 'K';
    }
    return read_keys(watched);
}

constexpr uint32_t outfit_key_actions(uint32_t pressed, bool modified) {
    if (modified)
        return 0;
    return ((pressed & 1u) ? left_thumb_click : 0u) |
           ((pressed & 2u) ? right_thumb_click : 0u);
}

constexpr bool choose_keyboard_prompt(bool keyboard, bool keyboard_activity, bool pad_activity) {
    return keyboard_activity || (!pad_activity && keyboard);
}
bool reported_input{};
bool last_connected{};

uint32_t xinput_buttons(bool& connected, bool& motion, uint32_t& buttons) {
    using GetState = DWORD (WINAPI*)(DWORD, XINPUT_STATE*);
    static const auto get_state = []() -> GetState {
        const auto module = LoadLibraryExW(L"xinput1_4.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        return module ? reinterpret_cast<GetState>(GetProcAddress(module, "XInputGetState")) : nullptr;
    }();
    if (!get_state)
        return false;
    for (DWORD slot = 0; slot < XUSER_MAX_COUNT; ++slot) {
        XINPUT_STATE state{};
        if (get_state(slot, &state) == ERROR_SUCCESS) {
            connected = true;
            buttons = state.Gamepad.wButtons;
            motion = state.Gamepad.bLeftTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD ||
                     state.Gamepad.bRightTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD ||
                     std::abs(int(state.Gamepad.sThumbLX)) > XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE ||
                     std::abs(int(state.Gamepad.sThumbLY)) > XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE ||
                     std::abs(int(state.Gamepad.sThumbRX)) > XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE ||
                     std::abs(int(state.Gamepad.sThumbRY)) > XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE;
            uint32_t thumb_clicks = 0;
            if (state.Gamepad.wButtons & XINPUT_GAMEPAD_LEFT_THUMB)
                thumb_clicks |= left_thumb_click;
            if (state.Gamepad.wButtons & XINPUT_GAMEPAD_RIGHT_THUMB)
                thumb_clicks |= right_thumb_click;
            return thumb_clicks;
        }
    }
    return false;
}

bool invoke(vise::Host host, uint64_t native, std::initializer_list<uint64_t> args, vise::NativeCall& out) {
    for (const auto arg : args)
        out.push_u64(arg);
    return host.invoke_native(native, out) == VISE_OK;
}

uint64_t get(vise::Host host, uint64_t native, std::initializer_list<uint64_t> args = {}) {
    vise::NativeCall out;
    return invoke(host, native, args, out) ? out.return_u32() : 0;
}

vise::NativeHandle get_handle(vise::Host host, uint64_t native, std::initializer_list<uint64_t> args = {}) {
    vise::NativeCall out;
    return invoke(host, native, args, out) && out.ctx.return_count >= 2 ? out.return_handle() : vise::NativeHandle{};
}

uint32_t wardrobe_context(uintptr_t image) {
    __try {
        const auto* registry = reinterpret_cast<const uint8_t*>(image + binding_registry_rva);
        const auto groups = *reinterpret_cast<const uint32_t*>(registry);
        const auto* storage = *reinterpret_cast<const uint8_t* const*>(registry + 8);
        if (!storage || !groups || groups > 4096 || (groups & (groups - 1)))
            return 0;
        uint32_t hash = wardrobe_binding_key;
        hash = (hash ^ (hash >> 16)) * 0x85EBCA6B;
        hash = (hash ^ (hash >> 13)) * 0xC2B2AE35;
        hash ^= hash >> 16;
        for (uint32_t probe = 0; probe < groups; ++probe) {
            const auto* group = storage + (((hash >> 7) + probe) & (groups - 1)) * 0x190;
            for (auto i = 0u; i < 16; ++i) {
                if (group[i] != (hash & 0x7F))
                    continue;
                const auto* entry = group + 0x10 + i * 0x18;
                if (*reinterpret_cast<const uint32_t*>(entry) != wardrobe_binding_key)
                    continue;
                const auto* binding = *reinterpret_cast<const uint8_t* const*>(entry + 8);
                if (!binding || *reinterpret_cast<const uint32_t*>(binding + 0x4C8) != wardrobe_type)
                    return 0;
                const auto handle = *reinterpret_cast<const uint32_t*>(binding + 0x4C0);
                return handle & 0x80000000u ? handle : 0;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
    return 0;
}

uint32_t new_collection(vise::Host host) {
    const auto handle = static_cast<uint32_t>(get(host, MISC::_REQUEST_OUTFIT_COLLECTION));
    return (handle & 0xFFFFu) != 0xFFFFu ? handle : 0;
}

void release(vise::Host host, uint32_t collection) {
    if (collection)
        get(host, MISC::_RELEASE_OUTFIT_COLLECTION, {collection});
}

bool copy_items(vise::Host host, uint32_t collection, OutfitItems& items) {
    for (uint32_t slot = 0; slot < items.items.size(); ++slot) {
        vise::NativeCall call;
        if (!invoke(host, read_collection_item, {collection, slot}, call) || call.ctx.return_count == 0)
            return false;
        if (!call.ctx.returns[0])
            return true;
        items.items[items.count++] = call.ctx.returns[0];
    }
    return false;
}

uint32_t story_character(vise::Host host, vise::NativeHandle ped) {
    if (!ped.valid())
        return 0;
    const auto character = get_handle(host, PERSCHAR::_GET_PERSCHAR_INDEX_FROM_PED_INDEX, {ped.lo, ped.hi});
    if (!character.valid())
        return 0;
    const auto hash = static_cast<uint32_t>(
        get(host, PERSCHAR::_GET_PERSCHAR_INFO_HASH, {character.lo, character.hi}));
    return hash == jason || hash == lucia ? hash : 0;
}

uint32_t active_outfit(vise::Host host, uint32_t character, bool worn) {
    return static_cast<uint32_t>(
        get(host, PERSCHAR::_GET_ACTIVE_PERSCHAR_OUTFIT_HASH, {character, worn ? 1u : 0u}));
}

bool commit_worn_outfit(vise::Host host) {
    // Match the stock wardrobe's A commit: select the destination in the
    // preview, copy the collection, then promote the same outfit to worn.
    vise::NativeCall select;
    if (!invoke(host, PERSCHAR::_SET_ACTIVE_PERSCHAR_OUTFIT_HASH, {action.character, action.worn_outfit, 0}, select))
        return false;
    const auto copied = get(host, MISC::_COPY_OUTFIT_COLLECTION_TO_PERSCHAR_OUTFIT,
                            {action.character, action.collection, action.worn_outfit});
    vise::NativeCall update;
    if (!copied) {
        invoke(host, PERSCHAR::_SET_ACTIVE_PERSCHAR_OUTFIT_HASH, {action.character, action.preview_outfit, 0}, update);
        return false;
    }
    return invoke(host, PERSCHAR::_SET_ACTIVE_PERSCHAR_OUTFIT_HASH, {action.character, action.worn_outfit, 1}, update) &&
           active_outfit(host, action.character, true) == action.worn_outfit;
}

bool read_worn_outfit(vise::Host host, vise::NativeHandle ped, OutfitItems& current) {
    const auto collection = new_collection(host);
    if (!collection)
        return false;
    const auto copied = get(host, MISC::_COPY_PED_OUTFIT_TO_COLLECTION, {ped.lo, ped.hi, collection}) &&
                        copy_items(host, collection, current);
    release(host, collection);
    return copied;
}

bool same_outfit(vise::Host host) {
    OutfitItems current{};
    return read_worn_outfit(host, action.ped, current) &&
        (temporary_underwear_action(action.removal) ? same_pieces(current, action.original) : current == action.original);
}

// Inventory layout and the native unequip entry are the Scarlett wardrobe
// interfaces used by VISE's MIT-licensed wardrobe provider.
namespace grooming {
struct Option {
    uint32_t item;
    const char* title;
    bool selectable{true};
};
constexpr std::array choices{
    Option{0x1058A252u, "Lucia 1"},
    Option{0x87F58D72u, "Lucia 1", false},
    Option{0x76978833u, "Jason 1"},
    Option{0x5A0A328Bu, "Jason 1", false},
    Option{0xD3D9803Du, "Jason 3"},
    Option{0, "Glatt"}
};
constexpr uint64_t family = 0x44E21C90ull;
constexpr size_t unknown = choices.size();

size_t current_style(const OutfitItems& items) {
    size_t index = choices.size() - 1;
    for (size_t i = 0; i < items.count; ++i) {
        const auto item = items.items[i];
        for (size_t k = 0; k < choices.size() - 1; ++k) {
            if (static_cast<uint32_t>(item) != choices[k].item)
                continue;
            if ((item >> 32) != family || index != choices.size() - 1)
                return unknown;
            index = k;
        }
    }
    return index;
}

GroomingPreferences preferences;
OutfitSave save{"WardrobeFreedom.ShowerGrooming"};

bool is_variant(uint64_t pair) {
    return (pair >> 32) == family && item_id(pair) &&
        std::any_of(choices.begin(), choices.end(), [&](const Option& option) {
            return option.item == item_id(pair);
        });
}

std::optional<uint32_t> preferred(uint32_t character) {
    const auto item = preferences.get(character == jason);
    if (!item || std::none_of(choices.begin(), choices.end(), [&](const Option& option) {
            return option.item == *item;
        }))
        return std::nullopt;
    return item;
}

bool replace(vise::Host host, uint32_t collection, const OutfitItems& worn, uint32_t wanted) {
    bool found{};
    for (size_t i = 0; i < worn.count; ++i) {
        const auto pair = worn.items[i];
        if (!is_variant(pair))
            continue;
        if (item_id(pair) == wanted) {
            found = true;
        } else if (!get(host, MISC::_REMOVE_OUTFIT_COLLECTION_ITEM, {collection, pair})) {
            return false;
        }
    }
    return !wanted || found ||
        get(host, MISC::_INSERT_OUTFIT_COLLECTION_ITEM, {collection, (family << 32) | wanted});
}
}

bool has_pair(const OutfitItems& items, uint64_t pair) {
    return std::find(items.items.begin(), items.items.begin() + items.count, pair) !=
           items.items.begin() + items.count;
}

uint32_t category(uint64_t pair) {
    const auto* entry = vise_menu::wardrobe_catalog::find_wardrobe_item(static_cast<uint32_t>(pair));
    return entry ? entry->category_idx : UINT32_MAX;
}

bool is_upper(Removal removal) {
    return removal == Removal::Upper || removal == Removal::RestoreUpper;
}

OutfitItems& saved_region(Removal removal) {
    return is_upper(removal) ? outfit_guard.upper : outfit_guard.lower;
}

bool was_removed(uint64_t pair) {
    return has_pair(outfit_guard.upper, pair) || has_pair(outfit_guard.lower, pair);
}

bool is_hidden_upper_layer(uint64_t pair) {
    return std::ranges::find(lucia_hidden_upper, item_id(pair)) != std::end(lucia_hidden_upper);
}

uint8_t present_layers(const OutfitItems& items) {
    uint8_t mask{};
    const auto end = items.items.begin() + items.count;
    for (const auto& layer : body_layers) {
        if (std::any_of(items.items.begin(), end, [&layer](auto pair) {
                return item_id(pair) == item_id(layer.pair) || (layer.flag == lower_hair && grooming::is_variant(pair));
            }))
            mask |= layer.flag;
    }
    return mask;
}

bool region_is_covered(const OutfitItems& items, BodyRegion region) {
    return std::any_of(items.items.begin(), items.items.begin() + items.count, [region](auto pair) {
        return !is_hidden_upper_layer(pair) && covers_region(category(pair), region);
    });
}

uint8_t needed_layers(const OutfitItems& worn, uint8_t wanted) {
    return missing_default_layers(wanted, present_layers(worn),
        region_is_covered(worn, BodyRegion::Upper), region_is_covered(worn, BodyRegion::Lower));
}

bool insert_layers(vise::Host host, uint32_t collection, uint8_t layers) {
    for (const auto& layer : body_layers)
        if ((layers & layer.flag) &&
            !get(host, MISC::_INSERT_OUTFIT_COLLECTION_ITEM, {collection, layer.pair}))
            return false;
    return true;
}

bool preserve_body_layers() {
    return outfit_guard.owned_layers && outfit_guard.character == lucia;
}

bool layer_loss(uint64_t pair) {
    if ((outfit_guard.owned_layers & upper_detail) && is_hidden_upper_layer(pair))
        return true;
    return std::any_of(body_layers.begin(), body_layers.end(), [pair](const auto& layer) {
        return (outfit_guard.owned_layers & layer.flag) &&
            (item_id(pair) == item_id(layer.pair) || (layer.flag == lower_hair && grooming::is_variant(pair)));
    });
}

bool is_accessory_or_footwear(uint32_t type) {
    return type >= 15 && type <= 27;
}

void retain_removals() {
    if (outfit_guard.ped != action.ped || outfit_guard.character != action.character ||
        outfit_guard.outfit != action.worn_outfit)
        outfit_guard = {action.ped, action.character, action.worn_outfit, {}, {}, {}};
    outfit_guard.worn = action.filtered;
    outfit_guard.owned_layers |= action.added_layers;
    auto& saved = saved_region(action.removal);
    // A restore belongs to the last explicit toggle of this region.
    saved = {};
    for (size_t i = 0; i < action.original.count; ++i) {
        const auto pair = action.original.items[i];
        if (!grooming::is_variant(pair) && !has_pair(action.filtered, pair) && !has_pair(saved, pair) &&
            saved.count < saved.items.size())
            saved.items[saved.count++] = pair;
    }
    const auto upper = is_upper(action.removal);
    removed_clothes.remember({action.character, action.worn_outfit, upper ? 0u : 1u,
        static_cast<uint32_t>(outfit_guard.owned_layers &
            region_layers(upper ? BodyRegion::Upper : BodyRegion::Lower)),
        {saved.items.begin(), saved.items.begin() + saved.count}});
}

bool guard_matches(vise::NativeHandle ped, uint32_t character, uint32_t outfit) {
    return outfit_guard.ped == ped && outfit_guard.character == character && outfit_guard.outfit == outfit;
}

// Picks up remembered clothes after a restart or a character switch. An entry only counts while
// its region is still bare and none of its clothes are worn, so this never undresses anyone.
bool recall_removals(vise::NativeHandle ped, uint32_t character, uint32_t outfit, const OutfitItems& worn) {
    auto recalled = guard_matches(ped, character, outfit)
        ? outfit_guard : OutfitGuard{ped, character, outfit, {}, {}, {}, {}};
    recalled.worn = worn;
    for (const auto region : {BodyRegion::Upper, BodyRegion::Lower}) {
        const auto upper = region == BodyRegion::Upper;
        auto& saved = upper ? recalled.upper : recalled.lower;
        const auto* entry = removed_clothes.find(character, outfit, upper ? 0u : 1u);
        if (saved.count || !entry || region_is_covered(worn, region))
            continue;
        const auto worn_again = std::any_of(entry->items.begin(), entry->items.end(), [&worn](uint64_t item) {
            return std::any_of(worn.items.begin(), worn.items.begin() + worn.count, [item](uint64_t other) {
                return item_id(other) == item_id(item);
            });
        });
        if (worn_again)
            continue;
        for (const auto item : entry->items)
            saved.items[saved.count++] = item;
        recalled.owned_layers |= static_cast<uint8_t>(entry->layers & region_layers(region) & present_layers(worn));
    }
    if (!recalled.upper.count && !recalled.lower.count)
        return false;
    outfit_guard = recalled;
    return true;
}

bool stock_succeeded(const GameNativeCall* call) {
    return call && call->result && static_cast<uint32_t>(call->result[0]) != 0;
}

bool is_clothing_preview(uint32_t item) {
    using namespace vise_menu::wardrobe_catalog;
    constexpr std::array saved_outfits{
        0x08BD7232u, 0x1B501757u, 0x698933ECu, 0x5B4B9771u, 0x4CD67A87u,
        0x3EAFDE3Au, 0xB20AC4EEu, 0xA518AB0Au, 0x967E0DD5u, 0x4C28756Bu};
    const auto* entry = find_wardrobe_item(item);
    return (entry && kWardrobeCategories[entry->category_idx].group == 0) ||
        (item & 0xFFFF0000u) == 0x5AFD0000u ||
        std::find(saved_outfits.begin(), saved_outfits.end(), item) != saved_outfits.end();
}

void observe_preview_apply(GameNativeCall* call) {
    const std::unique_lock lock(action_lock, std::try_to_lock);
    const auto context = lock && call && call->args && call->arg_count == 7 ? wardrobe_context(hook_image) : 0;
    const OutfitPreviewScope scope(context ? vise::NativeHandle{call->args[2], call->args[3]} : vise::NativeHandle{});
    stock_preview_apply(call);
    if (!context)
        return;

    const auto selected = call->args[1];
    const bool success = stock_succeeded(call);
    if (selected)
        ++preview_selection_revision;
    if (selected)
        clothing_preview_context.store(success && is_clothing_preview(static_cast<uint32_t>(selected))
                                           ? context : 0, std::memory_order_release);
    if (!success)
        return;
    preview_context = context;
    preview_actor = {call->args[2], call->args[3]};
    if (outfit_guard.ped.valid() && selected)
        stock_selection = {context, selected, GetTickCount64() + 15'000};
}

void observe_quick_apply(GameNativeCall* call) {
    const std::unique_lock lock(action_lock, std::try_to_lock);
    const auto context = lock && call && call->args && call->arg_count == 5
        ? active_wardrobe_context(hook_image) : 0;
    const vise::NativeHandle target = context ? vise::NativeHandle{call->args[2], call->args[3]}
                                              : vise::NativeHandle{};
    const OutfitPreviewScope scope(target);
    stock_quick_apply(call);
    if (context && call->args[1])
        ++preview_selection_revision;
    if (context && stock_succeeded(call) && target.valid() && target != outfit_guard.ped) {
        preview_context = context;
        preview_actor = target;
    }
    if (!lock || !outfit_guard.ped.valid() || action.collection || hair_redress.ped.valid() || !call || !call->args ||
        call->arg_count < 4 || wardrobe_context(hook_image) || !stock_succeeded(call))
        return;
    const auto selected = call->args[1];
    if (vise::NativeHandle{call->args[2], call->args[3]} != outfit_guard.ped)
        return;

    const auto now = GetTickCount64();
    if (selected || stock_selection.context || now >= stock_selection.deadline)
        stock_selection = {0, selected, now + 1'200};
    if (preserve_body_layers())
        pending_restore = {{0, selected, now + 1'500}, now + 1'500, now + 125};
}

void observe_stock_commit(GameNativeCall* call) {
    const std::unique_lock lock(action_lock, std::try_to_lock);
    stock_commit(call);
    if (!lock || !outfit_guard.ped.valid() || action.collection || hair_redress.ped.valid() || !call || !call->args ||
        call->arg_count != 3 || static_cast<uint32_t>(call->args[0]) != outfit_guard.character || !stock_succeeded(call))
        return;

    const auto context = wardrobe_context(hook_image);
    const auto now = GetTickCount64();
    const auto selection = stock_selection;
    stock_selection = {};
    if (static_cast<uint32_t>(call->args[2]) != outfit_guard.outfit) {
        if (preserve_body_layers()) {
            pending_restore = {{context, 0, now + 90'000}, context ? 0 : now + 1'500, now + 125, true};
            return;
        }
        outfit_guard = {};
        pending_restore = {};
        return;
    }
    if (context == selection.context && now < selection.deadline) {
        pending_restore = {{context, selection.item, now + 90'000}, context ? 0 : now + 1'500};
    } else if (!context && !pending_restore.selection.context) {
        // Quick-menu removal copies its final outfit directly, without calling FORCE_APPLY.
        // Match it by actual accessory removal from the same player's worn outfit on the next tick.
        pending_restore = {{0, 0, now + 1'500}, now + 1'500};
    }
}

bool changed_accessories_or_layer(const OutfitItems& current) {
    const auto item_present = [](const OutfitItems& outfit, uint64_t item) {
        return std::any_of(outfit.items.begin(), outfit.items.begin() + outfit.count, [item](uint64_t other) {
            return static_cast<uint32_t>(other) == static_cast<uint32_t>(item);
        });
    };
    bool changed_accessory = false;
    for (size_t i = 0; i < outfit_guard.worn.count; ++i) {
        const auto pair = outfit_guard.worn.items[i];
        if (item_present(current, pair) || layer_loss(pair))
            continue;
        if (!is_accessory_or_footwear(category(pair)))
            return false;
        changed_accessory = true;
    }
    for (size_t i = 0; i < current.count; ++i) {
        const auto pair = current.items[i];
        if (item_present(outfit_guard.worn, pair) || was_removed(pair) || layer_loss(pair))
            continue;
        if (!is_accessory_or_footwear(category(pair)))
            return false;
        changed_accessory = true;
    }
    return changed_accessory || (preserve_body_layers() && needed_layers(current, outfit_guard.owned_layers));
}

bool same_item(uint64_t left, uint64_t right) {
    return static_cast<uint32_t>(left) == static_cast<uint32_t>(right);
}

bool matches_stock_selection(const OutfitItems& current, uint64_t selected) {
    if (!selected)
        return changed_accessories_or_layer(current);
    const auto selected_category = category(selected);
    if (selected_category > 28)
        return false;
    const bool footwear = selected_category == 15 || selected_category == 16;
    bool selected_category_changed = false;
    const auto changed_only_selection = [&](const OutfitItems& from, const OutfitItems& to) {
        for (size_t i = 0; i < from.count; ++i) {
            const auto pair = from.items[i];
            if (has_pair(to, pair) || layer_loss(pair))
                continue;
            if (same_item(pair, selected)) {
                selected_category_changed = true;
                continue;
            }
            if (was_removed(pair))
                continue;
            const auto changed_category = category(pair);
            if (changed_category != selected_category &&
                !(footwear && (changed_category == 15 || changed_category == 16)))
                return false;
            selected_category_changed = true;
        }
        return true;
    };
    return changed_only_selection(current, outfit_guard.worn) &&
           changed_only_selection(outfit_guard.worn, current) &&
           selected_category_changed;
}

bool matches_hair_redress(const OutfitItems& current, uint32_t hair_piece) {
    const auto compatible = [&](const OutfitItems& from, const OutfitItems& to) {
        const auto end = from.items.begin() + from.count;
        return std::all_of(from.items.begin(), end, [&](uint64_t pair) {
            return item_id(pair) == hair_piece || layer_loss(pair) ||
                   was_removed(pair) || has_pair(to, pair);
        });
    };
    return compatible(outfit_guard.worn, current) && compatible(current, outfit_guard.worn);
}

void change_wheel_hair(vise::Host host, vise::NativeHandle ped, uint64_t now, bool restore_saved = false) {
    if (ped == outfit_guard.ped && outfit_guard.outfit && (outfit_guard.upper.count || outfit_guard.lower.count)) {
        const auto outfit = active_outfit(host, outfit_guard.character, true);
        OutfitItems before{};
        if (outfit == outfit_guard.outfit && read_worn_outfit(host, ped, before)) {
            outfit_guard.worn = before;
            hair_redress = {ped, outfit_guard.character, outfit, 0, now + 400};
            pending_restore = {};
        }
    }
    const auto piece = restore_saved ? restore_saved_hair(host, now) : toggle_outfit_wheel_hair(host);
    if (hair_redress.ped.valid() && piece)
        hair_redress.piece = piece;
    else
        hair_redress = {};
}

void settle_wheel_hair(vise::Host host, vise::NativeHandle ped, uint64_t now) {
    if (!hair_redress.ped.valid() || now < hair_redress.settle_at)
        return;
    const auto refresh = hair_redress;
    hair_redress = {};
    if (ped != refresh.ped || story_character(host, ped) != refresh.character ||
        !guard_matches(ped, refresh.character, refresh.outfit))
        return;

    OutfitItems current{};
    const auto outfit = active_outfit(host, refresh.character, true);
    if (!outfit || !read_worn_outfit(host, ped, current) ||
        !matches_hair_redress(current, refresh.piece))
        return;
    if (outfit != refresh.outfit) {
        for (const auto region : {0u, 1u}) {
            if (const auto* saved = removed_clothes.find(refresh.character, refresh.outfit, region)) {
                auto copy = *saved;
                copy.outfit = outfit;
                removed_clothes.remember(std::move(copy));
            }
        }
        outfit_guard.outfit = outfit;
    }
    pending_restore = {{0, 0, now + 1'500}, now + 1'500, now, false, refresh.piece};
}

void begin_restore(vise::Host host, vise::NativeHandle ped) {
    const auto selected = pending_restore.selection.item;
    const bool from_wardrobe = pending_restore.selection.context != 0;
    if (ped != outfit_guard.ped || story_character(host, ped) != outfit_guard.character) {
        pending_restore = {};
        return;
    }
    const auto worn_outfit = active_outfit(host, outfit_guard.character, true);
    const bool rebase = worn_outfit != outfit_guard.outfit;
    if (!worn_outfit || (rebase && !preserve_body_layers())) {
        pending_restore = {};
        return;
    }
    const bool layer_only = pending_restore.layer_only || rebase;
    const auto preview = active_outfit(host, outfit_guard.character, false);
    const auto collection = new_collection(host);
    if (!collection)
        return;

    OutfitItems original{};
    OutfitItems filtered{};
    if (get(host, MISC::_COPY_PED_OUTFIT_TO_COLLECTION, {ped.lo, ped.hi, collection}) &&
        copy_items(host, collection, original)) {
        const auto hair_piece = pending_restore.hair_piece;
        const bool matching = hair_piece ? matches_hair_redress(original, hair_piece)
            : layer_only ? changed_accessories_or_layer(original) : matches_stock_selection(original, selected);
        if (matching) {
            const auto preferred = grooming::preferred(outfit_guard.character);
            const auto wanted_layers = preferred && !*preferred
                ? static_cast<uint8_t>(outfit_guard.owned_layers & ~lower_hair) : outfit_guard.owned_layers;
            auto add_layers = preserve_body_layers() &&
                (!selected || is_accessory_or_footwear(category(selected)))
                ? needed_layers(original, wanted_layers) : uint8_t{};
            const bool bare_lower = !region_is_covered(original, BodyRegion::Lower);
            pending_restore = {};
            if (rebase) {
                outfit_guard.outfit = worn_outfit;
                outfit_guard.worn = original;
            }
            const auto worn_end = original.items.begin() + original.count;
            if (selected && std::any_of(original.items.begin(), worn_end, [selected](uint64_t pair) {
                return same_item(pair, selected);
            })) {
                // A explicitly restored this item. Other removed garments still apply.
                for (auto* saved : {&outfit_guard.upper, &outfit_guard.lower}) {
                    const auto end = saved->items.begin() + saved->count;
                    saved->count = std::remove_if(saved->items.begin(), end, [selected](uint64_t pair) {
                        return same_item(pair, selected);
                    }) - saved->items.begin();
                }
            }
            bool valid = true;
            for (size_t i = 0; i < original.count; ++i) {
                const auto pair = original.items[i];
                if (((!layer_only && was_removed(pair)) ||
                     ((add_layers & upper_detail) && is_hidden_upper_layer(pair))) &&
                    !get(host, MISC::_REMOVE_OUTFIT_COLLECTION_ITEM, {collection, pair})) {
                    valid = false;
                    break;
                }
            }
            if (preferred && bare_lower)
                add_layers &= static_cast<uint8_t>(~lower_hair);
            if (valid && add_layers)
                valid = insert_layers(host, collection, add_layers);
            if (valid && preferred && bare_lower)
                valid = grooming::replace(host, collection, original, *preferred);
            if (valid && copy_items(host, collection, filtered)) {
                if (filtered == original) {
                    outfit_guard.worn = original;
                } else if (!from_wardrobe) {
                    if (get(host, load_collection, {collection})) {
                        action = {0, outfit_guard.character, preview, outfit_guard.outfit, collection, ped, {}, original,
                                  filtered, GetTickCount64() + 2'000, Removal::Preserve, add_layers};
                        return;
                    }
                } else {
                    action = {0, outfit_guard.character, preview, outfit_guard.outfit, collection, ped, {}, original,
                              filtered, GetTickCount64(), Removal::Preserve};
                    const auto applied = get(host, MISC::_FORCE_APPLY_OUTFIT_FROM_COLLECTION_TO_PED,
                                             {collection, 0, ped.lo, ped.hi, 0});
                    if (applied && commit_worn_outfit(host)) {
                        outfit_guard.worn = filtered;
                        verify_restored_at = GetTickCount64() + 400;
                        host.log(VISE_LOG_INFO, add_layers
                            ? "wardrobe action: restored Lucia body layers after a wardrobe change"
                            : "wardrobe action: applied the original clothing change with removals");
                    } else {
                        host.log(VISE_LOG_WARN, "wardrobe action: original force apply or outfit commit refused");
                    }
                    action = {};
                }
            }
        }
        if (layer_only)
            pending_restore = {};
    }
    release(host, collection);
}

void verify_restore(vise::Host host, vise::NativeHandle ped) {
    verify_restored_at = 0;
    if (ped != outfit_guard.ped || story_character(host, ped) != outfit_guard.character ||
        active_outfit(host, outfit_guard.character, true) != outfit_guard.outfit)
        return;
    OutfitItems worn{};
    if (!read_worn_outfit(host, ped, worn)) {
        host.log(VISE_LOG_WARN, "wardrobe action: player outfit readback failed");
        return;
    }
    const auto end = worn.items.begin() + worn.count;
    if (preserve_body_layers()) {
        const bool present = needed_layers(worn, outfit_guard.owned_layers) == 0;
        host.log(present ? VISE_LOG_INFO : VISE_LOG_WARN, present
            ? "wardrobe action: Lucia body layers confirmed on player"
            : "wardrobe action: Lucia body layer missing from player readback");
    }
    const auto returned = std::count_if(worn.items.begin(), end, [](uint64_t pair) {
        return was_removed(pair);
    });
    host.log(returned ? VISE_LOG_WARN : VISE_LOG_INFO, returned
        ? "wardrobe action: clothing returned after force apply"
        : "wardrobe action: player outfit readback confirms removal");
}

void tick_pending_restore(vise::Host host, uint32_t context, vise::NativeHandle ped) {
    const auto now = GetTickCount64();
    const auto& selection = pending_restore.selection;
    if (now >= selection.deadline || (context && context != selection.context)) {
        pending_restore = {};
        return;
    }
    // A updates the persistent outfit first. Its preview PED is not the player.
    // Wait until the original wardrobe closes and applies the selection to the player.
    if (context)
        return;
    if (!pending_restore.settle_deadline)
        pending_restore.settle_deadline = now + 1'500;
    if (now >= pending_restore.settle_deadline) {
        host.log(VISE_LOG_INFO, "wardrobe action: no matching player clothing change to preserve");
        pending_restore = {};
        return;
    }
    if (now >= pending_restore.next_sample) {
        pending_restore.next_sample = now + 50;
        begin_restore(host, ped);
    }
}

bool action_context_matches(uint32_t context) {
    return context == action.context;
}

void release_pending_preview(vise::Host host) {
    release(host, pending_preview.collection);
    pending_preview = {};
}

bool preview_has_change(const OutfitItems& current, const OutfitItems& before, const OutfitItems& after) {
    for (size_t i = 0; i < before.count; ++i)
        if (!has_pair(after, before.items[i]) && has_pair(current, before.items[i]))
            return false;
    for (size_t i = 0; i < after.count; ++i)
        if (!has_pair(before, after.items[i]) && !has_pair(current, after.items[i]))
            return false;
    return true;
}

void tick_pending_preview(vise::Host host, uint32_t context, vise::NativeHandle wearer, uint64_t now) {
    if (!pending_preview.collection)
        return;
    if (pending_preview.context != context || pending_preview.wearer != wearer ||
        pending_preview.selection_revision != preview_selection_revision ||
        pending_preview.selected_outfit != active_outfit(host, pending_preview.character, false)) {
        release_pending_preview(host);
        return;
    }
    // Keep the loaded look while this row is shown. Releasing it immediately
    // can drop streamed pieces even when the native accepted the appearance.
    const bool watch_equip = pending_preview.watch_equip && now < pending_preview.deadline;
    if ((pending_preview.verified && !watch_equip) || now < pending_preview.check_at)
        return;
    if (!pending_preview.appearance.valid())
        pending_preview.appearance = get_handle(host, MISC::_GET_APPEARANCE_OF_OUTFIT_COLLECTION, {pending_preview.collection});
    if (pending_preview.submitted) {
        const auto snapshot = new_collection(host);
        OutfitItems current{};
        const bool observed = snapshot && copy_closet_preview(host, context, wearer, snapshot) &&
            copy_items(host, snapshot, current);
        const bool previously_verified = pending_preview.verified;
        if (observed)
            pending_preview.verified = preview_has_change(current, pending_preview.original, pending_preview.changed);
        release(host, snapshot);
        if (pending_preview.verified) {
            if (!previously_verified)
                host.log(VISE_LOG_INFO, "wardrobe action: changed pieces confirmed on the native preview");
            pending_preview.check_at = now + 250;
            return;
        }
        if (observed && watch_equip && !pending_preview.reapplied &&
            refresh_closet_preview(host, context, wearer, pending_preview.appearance) == PreviewRefresh::Applied)
            pending_preview.reapplied = true;
    } else if (pending_preview.appearance.valid() &&
        get(host, MISC::_HAS_OUTFIT_REQUEST_LOADED, {pending_preview.appearance.lo, pending_preview.appearance.hi}) &&
        refresh_closet_preview(host, context, wearer, pending_preview.appearance) == PreviewRefresh::Applied) {
        pending_preview.submitted = true;
    }
    if (now >= pending_preview.deadline) {
        host.log(VISE_LOG_WARN, "wardrobe action: changed pieces could not be confirmed on the native preview");
        release_pending_preview(host);
        return;
    }
    pending_preview.check_at = now + (pending_preview.submitted ? 250 : 60);
}

void finish(vise::Host host, uint32_t context, vise::NativeHandle ped) {
    if (action_context_matches(context) && ped == action.ped && GetTickCount64() < action.deadline) {
        if (!action.request.valid() ||
            !get(host, MISC::_HAS_OUTFIT_REQUEST_LOADED, {action.request.lo, action.request.hi}))
            return;
        if (story_character(host, ped) == action.character &&
            active_outfit(host, action.character, false) == action.preview_outfit &&
            active_outfit(host, action.character, true) == action.worn_outfit && same_outfit(host) &&
            get(host, INVENTORY::_APPLY_INVENTORY_ITEM_TO_PED,
                {ped.lo, ped.hi, action.request.lo, action.request.hi, 0})) {
            const auto stored = temporary_underwear_action(action.removal) || commit_worn_outfit(host);
            if (stored) {
                release_pending_preview(host);
                if (context) {
                    const auto now = GetTickCount64();
                    pending_preview = {context, action.character, active_outfit(host, action.character, false),
                        action.collection, ped, action.request, action.original, action.filtered,
                        preview_selection_revision, now + 2'500};
                    pending_preview.watch_equip = action.removal == Removal::WithoutUnderwear;
                    if (pending_preview.watch_equip)
                        pending_preview.deadline = now + 4'000;
                    action.collection = 0;
                    tick_pending_preview(host, context, ped, now);
                }
                switch (action.removal) {
                case Removal::Upper:
                case Removal::Lower:
                    retain_removals();
                    if (action.added_layers)
                        verify_restored_at = GetTickCount64() + 400;
                    break;
                case Removal::RestoreUpper:
                case Removal::RestoreLower:
                    saved_region(action.removal) = {};
                    outfit_guard.owned_layers &= static_cast<uint8_t>(~region_layers(
                        is_upper(action.removal) ? BodyRegion::Upper : BodyRegion::Lower));
                    outfit_guard.worn = action.filtered;
                    break;
                case Removal::WithoutUnderwear:
                    underwear_before = action.original;
                    underwear_after = action.filtered;
                    underwear_actor = ped;
                    break;
                case Removal::RestoreUnderwear:
                    underwear_before = underwear_after = {};
                    underwear_actor = {};
                    break;
                case Removal::Preserve:
                    outfit_guard.worn = action.filtered;
                    verify_restored_at = GetTickCount64() + 400;
                    break;
                }
            }
            const char* message = "wardrobe action: native outfit commit was refused";
            if (stored) {
                switch (action.removal) {
                case Removal::Upper: message = "wardrobe action: L3 committed"; break;
                case Removal::Lower: message = "wardrobe action: R3 committed"; break;
                case Removal::RestoreUpper: message = "wardrobe action: L3 restored upper clothing"; break;
                case Removal::RestoreLower: message = "wardrobe action: R3 restored lower clothing"; break;
                case Removal::WithoutUnderwear: message = "wardrobe underwear: applied without changing the saved outfit"; break;
                case Removal::RestoreUnderwear: message = "wardrobe underwear: restored current outfit"; break;
                case Removal::Preserve: message = action.added_layers
                    ? "wardrobe action: restored Lucia body layers after a quick-menu change"
                    : "wardrobe action: quick-menu change retained removals"; break;
                }
            }
            host.log(stored ? VISE_LOG_INFO : VISE_LOG_WARN, message);
        } else {
            host.log(VISE_LOG_WARN, "wardrobe action: outfit changed or apply refused");
        }
    }
    release(host, action.collection);
    action = {};
}

// Preview is only a focus hint. A separate worn slot and a positively
// identified pair of garments are required before modifying the player.
UnderwearPieces observed_underwear(const OutfitItems& outfit) {
    UnderwearPieces result{};
    for (size_t i = 0; i < outfit.count; ++i) {
        const auto item = outfit.items[i];
        if (is_hidden_upper_layer(item))
            continue;
        const auto kind = category(item);
        if (kind == 6 || item_id(item) == lucia_stock_bra) {
            if (result.upper)
                return {};
            result.upper = item;
        } else if (kind == 13 || item_id(item) == lucia_stock_underwear) {
            if (result.lower)
                return {};
            result.lower = item;
        } else if (covers_region(kind, BodyRegion::Upper) || covers_region(kind, BodyRegion::Lower)) {
            return {};
        }
    }
    return result;
}

bool menu_press(vise::Host host, uint32_t control) {
    return get(host, PAD::IS_CONTROL_JUST_PRESSED, {0, control}) ||
           get(host, PAD::IS_CONTROL_JUST_PRESSED, {2, control});
}

void reset_underwear_session() {
    underwear_focus = 0;
    underwear_wear = {};
    underwear_actor = {};
    underwear_before = underwear_after = {};
    restore_underwear = probe_underwear = false;
    previous_underwear_context = previous_underwear_worn = 0;
    underwear_transition_until = 0;
    underwear_recheck_until = next_underwear_check = 0;
    next_underwear_preview = 0;
}

bool strip_underwear(vise::Host host, uint32_t collection, const OutfitItems& current, UnderwearPieces pieces) {
    bool valid = get(host, MISC::_REMOVE_OUTFIT_COLLECTION_ITEM, {collection, pieces.upper}) &&
                 get(host, MISC::_REMOVE_OUTFIT_COLLECTION_ITEM, {collection, pieces.lower});
    for (size_t i = 0; valid && i < current.count; ++i)
        if (is_hidden_upper_layer(current.items[i]))
            valid = get(host, MISC::_REMOVE_OUTFIT_COLLECTION_ITEM, {collection, current.items[i]}) != 0;
    OutfitItems stripped{};
    if (!valid || !copy_items(host, collection, stripped))
        return false;
    const auto preferred = grooming::preferred(lucia);
    auto wanted = static_cast<uint8_t>(region_layers(BodyRegion::Upper) | region_layers(BodyRegion::Lower));
    if (preferred)
        wanted &= static_cast<uint8_t>(~lower_hair);
    return insert_layers(host, collection, needed_layers(stripped, wanted)) &&
        (!preferred || grooming::replace(host, collection, stripped, *preferred));
}

void update_underwear_preview(vise::Host host, uint32_t context, vise::NativeHandle ped, uint32_t selection,
                              bool focused, bool turned_off, ULONGLONG now) {
    if (!focused || action.collection || (!turned_off && now < next_underwear_preview))
        return;
    const bool restoring = turned_off && pending_preview.preview_only && pending_preview.context == context &&
        pending_preview.wearer == ped && pending_preview.selected_outfit == selection;
    if (!restoring && (!underwear.enabled() || (pending_preview.collection && !pending_preview.verified)))
        return;
    next_underwear_preview = now + 500;
    const auto collection = new_collection(host);
    if (!collection)
        return;
    OutfitItems current{}, result{};
    bool valid = copy_closet_preview(host, context, ped, collection) && copy_items(host, collection, current);
    if (valid && restoring) {
        valid = same_pieces(current, pending_preview.changed);
        for (size_t i = 0; valid && i < current.count; ++i)
            if (!has_pair(pending_preview.original, current.items[i]))
                valid = get(host, MISC::_REMOVE_OUTFIT_COLLECTION_ITEM, {collection, current.items[i]}) != 0;
        for (size_t i = 0; valid && i < pending_preview.original.count; ++i)
            if (!has_pair(current, pending_preview.original.items[i]))
                valid = get(host, MISC::_INSERT_OUTFIT_COLLECTION_ITEM, {collection, pending_preview.original.items[i]}) != 0;
    } else if (valid) {
        const auto pieces = observed_underwear(current);
        const auto remembered = underwear.pieces();
        const bool stock_pair = item_id(pieces.upper) == lucia_stock_bra && item_id(pieces.lower) == lucia_stock_underwear;
        valid = pieces && (pieces == remembered || stock_pair) && strip_underwear(host, collection, current, pieces);
    }
    if (!valid || !copy_items(host, collection, result) || same_pieces(current, result) ||
        !get(host, load_collection, {collection})) {
        release(host, collection);
        if (restoring)
            release_pending_preview(host);
        return;
    }
    release_pending_preview(host);
    pending_preview = {context, lucia, selection, collection, ped, {}, current, result,
        preview_selection_revision, now + 4'000};
    pending_preview.watch_equip = !restoring;
    pending_preview.preview_only = !restoring;
}

bool stage_underwear(vise::Host host, uint32_t context, vise::NativeHandle ped,
                     uint32_t preview, uint32_t worn, const OutfitItems& current,
                     UnderwearPieces pieces, bool restore) {
    const auto collection = new_collection(host);
    if (!collection)
        return false;
    bool valid = get(host, MISC::_COPY_PED_OUTFIT_TO_COLLECTION, {ped.lo, ped.hi, collection}) != 0;
    if (valid && restore) {
        valid = same_pieces(current, underwear_after);
        for (size_t i = 0; valid && i < current.count; ++i) {
            if (!has_pair(underwear_before, current.items[i]))
                valid = get(host, MISC::_REMOVE_OUTFIT_COLLECTION_ITEM, {collection, current.items[i]}) != 0;
        }
        for (size_t i = 0; valid && i < underwear_before.count; ++i) {
            if (!has_pair(current, underwear_before.items[i]))
                valid = get(host, MISC::_INSERT_OUTFIT_COLLECTION_ITEM, {collection, underwear_before.items[i]}) != 0;
        }
    } else if (valid) {
        valid = strip_underwear(host, collection, current, pieces);
    }

    OutfitItems result{};
    if (valid && copy_items(host, collection, result) && result != current &&
        get(host, load_collection, {collection})) {
        action = {context, lucia, preview, worn, collection, ped, {}, current, result,
                  GetTickCount64() + 6'000, restore ? Removal::RestoreUnderwear : Removal::WithoutUnderwear};
        return true;
    }
    release(host, collection);
    return false;
}

void tick_underwear(vise::Host host, uint32_t context, vise::NativeHandle ped,
                    uint64_t revision, bool rebuilt, ULONGLONG now) {
    constexpr uint32_t accept = 0x43DBF61F;       // INPUT_GAME_MENU_ACCEPT
    constexpr uint32_t extra_option = 0xD596CFB0; // INPUT_GAME_MENU_EXTRA_OPTION
    constexpr uint64_t equip_window_ms = 3'000;
    const auto previous_focus = underwear_focus.exchange(0);
    if (!context) {
        if (previous_underwear_context && underwear.enabled())
            underwear_recheck_until = now + equip_window_ms;
        previous_underwear_context = previous_underwear_worn = 0;
        underwear_transition_until = 0;
        if ((!underwear.enabled() || (!rebuilt && !probe_underwear && now >= underwear_recheck_until)) && !restore_underwear)
            return;
    }
    if (!ped.valid() || story_character(host, ped) != lucia)
        return;

    const auto preview = active_outfit(host, lucia, false);
    const auto worn = active_outfit(host, lucia, true);
    if (context && context == previous_underwear_context && previous_underwear_worn &&
        previous_underwear_worn != lucia_underwear_slot && worn == lucia_underwear_slot)
        underwear_transition_until = now + equip_window_ms;
    if (context != previous_underwear_context || worn != lucia_underwear_slot)
        underwear_transition_until = 0;
    previous_underwear_context = context;
    previous_underwear_worn = worn;
    // Complete stock outfits use the wardrobe page directly. The individual
    // garment preview context is only the gate for the L3/R3 actions.
    const bool in_closet = context && active_wardrobe_context(hook_image) == context;
    const bool focused = in_closet &&
        preview == lucia_underwear_preview &&
        clothing_preview_context.load(std::memory_order_acquire) != context;
    if (focused)
        underwear_focus = context;

    bool enabled_now{};
    bool turned_off{};
    if (focused && wardrobe_underwear_footer_context() == context && menu_press(host, extra_option)) {
        underwear.toggle();
        underwear_enabled = underwear.enabled();
        enabled_now = underwear.enabled();
        turned_off = !enabled_now;
        next_underwear_preview = now;
        restore_underwear = !enabled_now && underwear_actor == ped;
        probe_underwear = enabled_now;
        char message[128]{};
        std::snprintf(message, sizeof(message), "wardrobe underwear: toggle=%s preview=%08X worn=%08X",
                      enabled_now ? "on" : "off", preview, worn);
        host.log(VISE_LOG_INFO, message);
    }
    update_underwear_preview(host, context, ped, preview, focused, turned_off, now);

    if (context && (focused || previous_focus == context) && menu_press(host, accept)) {
        underwear_wear = {ped, context, rebuilt ? revision - 1 : revision, now + equip_window_ms};
        underwear_recheck_until = now + equip_window_ms;
        next_underwear_check = now;
    }
    if (underwear_wear.deadline && (now > underwear_wear.deadline ||
            underwear_wear.context != context || underwear_wear.actor != ped))
        underwear_wear = {};
    if (worn != lucia_underwear_slot || action.collection)
        return;

    const bool accepted = underwear_wear.deadline && revision != underwear_wear.revision;
    const bool changed_slot = underwear_transition_until && now <= underwear_transition_until;
    // The title can re-equip the same slot without exposing a new build to
    // our hook. Check the actual two kits during the interaction and briefly
    // after it, including an apply queued by the game as the wardrobe closes.
    const bool recheck = underwear.enabled() && (in_closet || now < underwear_recheck_until) && now >= next_underwear_check;
    // The explicit toggle is also a valid confirmation when the native
    // underwear row is focused and its two pieces are already being worn.
    const bool learn = focused && (enabled_now || accepted || changed_slot || (recheck && !underwear.pieces()));
    if (!learn && !rebuilt && !restore_underwear && !probe_underwear && !recheck)
        return;
    next_underwear_check = now + 250;
    OutfitItems current{};
    if (!read_worn_outfit(host, ped, current))
        return;
    probe_underwear = false;

    if (restore_underwear) {
        restore_underwear = false;
        if (underwear_actor == ped && same_pieces(current, underwear_after))
            stage_underwear(host, context, ped, preview, worn, current, {}, true);
        return;
    }

    const auto pieces = observed_underwear(current);
    if (learn && pieces) {
        underwear_wear = {};
        underwear_transition_until = 0;
        underwear.remember(pieces);
        char message[160];
        std::snprintf(message, sizeof(message),
            "wardrobe underwear: confirmed focus=%08X worn=%08X upper=%08X lower=%08X",
            preview, worn, item_id(pieces.upper), item_id(pieces.lower));
        host.log(VISE_LOG_INFO, message);
    } else if (enabled_now && !pieces) {
        host.log(VISE_LOG_INFO, "wardrobe underwear: toggle saved; current outfit has no verified underwear pair");
        for (size_t i = 0; i < std::min(current.count, size_t{12}); ++i) {
            const auto pair = current.items[i];
            char message[96]{};
            std::snprintf(message, sizeof(message), "wardrobe underwear: worn item=%08X variant=%08X category=%u",
                          item_id(pair), static_cast<uint32_t>(pair >> 32), category(pair));
            host.log(VISE_LOG_INFO, message);
        }
    }

    // Outside the wardrobe, a matching slot without the same two garments
    // can be an unrelated story or clothing change. Never strip it.
    if (underwear.matches(worn, pieces)) {
        pending_restore = {};
        stage_underwear(host, context, ped, preview, worn, current, pieces, false);
    }
}

void begin(vise::Host host, uint32_t context, vise::NativeHandle ped, Removal removal) {
    const auto character = story_character(host, ped);
    if (!character)
        return;

    const auto preview = active_outfit(host, character, false);
    const auto worn = active_outfit(host, character, true);
    if (!preview || !worn) {
        host.log(VISE_LOG_INFO, "wardrobe action: no active native outfit");
        return;
    }
    const auto collection = new_collection(host);
    if (!collection) {
        host.log(VISE_LOG_INFO, "wardrobe action: could not allocate outfit collection");
        return;
    }
    OutfitItems original{};
    size_t removed = 0;
    const auto captured = get(host, MISC::_COPY_PED_OUTFIT_TO_COLLECTION, {ped.lo, ped.hi, collection}) &&
                          copy_items(host, collection, original);
    if (captured) {
        const auto tags = removal == Removal::Upper ? std::span<const uint32_t>{upper_tags}
                                                    : std::span<const uint32_t>{lower_tags};
        for (const auto tag : tags)
            while (removed < original.count &&
                   get(host, MISC::_REMOVE_OUTFIT_COLLECTION_ITEMS_WITH_TAG, {collection, tag}))
                ++removed;
    }
    const auto region = is_upper(removal) ? BodyRegion::Upper : BodyRegion::Lower;
    const auto allow_upper_layer = character == lucia && region == BodyRegion::Upper;
    if (captured && allow_upper_layer) {
        for (size_t i = 0; i < original.count; ++i) {
            const auto pair = original.items[i];
            const auto item = static_cast<uint32_t>(pair);
            if (is_hidden_upper_layer(item) &&
                get(host, MISC::_REMOVE_OUTFIT_COLLECTION_ITEM, {collection, pair}))
                ++removed;
        }
    }

    bool changed = removed != 0;
    uint8_t added_layers{};
    const auto preferred = region == BodyRegion::Lower
        ? grooming::preferred(character) : std::nullopt;
    if (changed && (character == lucia || preferred)) {
        OutfitItems stripped{};
        if (!copy_items(host, collection, stripped)) {
            release(host, collection);
            return;
        }
        const bool bare_lower = preferred && !region_is_covered(stripped, BodyRegion::Lower);
        if (character == lucia) {
            const auto standard = bare_lower
                ? static_cast<uint8_t>(region_layers(region) & ~lower_hair) : region_layers(region);
            added_layers = needed_layers(stripped, standard);
        }
        if (!insert_layers(host, collection, added_layers) ||
            (bare_lower && !grooming::replace(host, collection, stripped, *preferred))) {
            release(host, collection);
            host.log(VISE_LOG_WARN, "wardrobe action: title refused a body layer");
            return;
        }
        if (bare_lower && *preferred)
            added_layers |= lower_hair;
    }
    if (!changed && captured &&
        // Loading an older save can bare a region again that this session already restored.
        ((guard_matches(ped, character, worn) && saved_region(removal).count) ||
         recall_removals(ped, character, worn, original))) {
        const auto& saved = saved_region(removal);
        if (saved.count) {
            bool inserted_all = true;
            for (size_t i = 0; i < saved.count; ++i) {
                const auto pair = saved.items[i];
                if (!has_pair(original, pair) && !get(host, MISC::_INSERT_OUTFIT_COLLECTION_ITEM, {collection, pair})) {
                    inserted_all = false;
                    break;
                }
            }
            for (const auto& layer : body_layers) {
                if (!inserted_all || layer.region != region || !(outfit_guard.owned_layers & layer.flag))
                    continue;
                if (layer.flag == lower_hair)
                    inserted_all = grooming::replace(host, collection, original, 0);
                else if (has_pair(original, layer.pair))
                    inserted_all = get(host, MISC::_REMOVE_OUTFIT_COLLECTION_ITEM, {collection, layer.pair}) != 0;
            }
            changed = inserted_all;
            removal = is_upper(removal) ? Removal::RestoreUpper : Removal::RestoreLower;
        }
    }

    OutfitItems filtered{};
    if (changed && copy_items(host, collection, filtered) && filtered != original &&
        get(host, load_collection, {collection})) {
        action = {context, character, preview, worn, collection, ped, {}, original, filtered,
                  GetTickCount64() + 6'000, removal, static_cast<uint8_t>(added_layers & present_layers(filtered))};
        return;
    }
    release(host, collection);
    host.log(VISE_LOG_INFO, "wardrobe action: no eligible items or load was refused");
}

// Follows the player to the other character and brings back what was remembered for them.
void tick_recall(vise::Host host, ULONGLONG now) {
    if (now < next_recall)
        return;
    next_recall = now + 1'500;
    const auto ped = get_handle(host, PLAYER::PLAYER_PED_ID);
    if (!ped.valid())
        return;
    if (outfit_guard.ped.valid()) {
        if (outfit_guard.ped == ped)
            return;
        outfit_guard = {};
        stock_selection = {};
    }
    if (removed_clothes.empty())
        return;
    const auto character = story_character(host, ped);
    const auto outfit = character ? active_outfit(host, character, true) : 0;
    if (!outfit || (!removed_clothes.find(character, outfit, 0) && !removed_clothes.find(character, outfit, 1)))
        return;
    OutfitItems worn{};
    // An unreadable or empty outfit is still loading: the next pass tries again.
    if (read_worn_outfit(host, ped, worn) && worn.count && recall_removals(ped, character, outfit, worn))
        host.log(VISE_LOG_INFO, "wardrobe action: remembered removed clothing from an earlier session or character");
}

// A change is staged in a private collection before touching the actor.
// The title owns the shower, clothing, animation and all other slots.
namespace grooming {

bool same_other_items(const OutfitItems& before, const OutfitItems& after) {
    auto other = [](const OutfitItems& items) {
        auto result = items;
        const auto i = current_style(items);
        if (i < choices.size() && choices[i].item) {
            const auto pair = (family << 32) | choices[i].item;
            auto last = result.items.begin() + result.count;
            result.count = static_cast<size_t>(std::remove(result.items.begin(), last, pair) - result.items.begin());
        }
        std::sort(result.items.begin(), result.items.begin() + result.count);
        return result;
    };
    const auto a = other(before);
    const auto b = other(after);
    return a.count == b.count && std::equal(a.items.begin(), a.items.begin() + a.count, b.items.begin());
}

struct Preview {
    vise::NativeHandle actor{};
    uint32_t character{};
    uint32_t collection{};
    vise::NativeHandle request{};
    OutfitItems source{};
    size_t selection{unknown};
    uint64_t expires{};
};
Preview pending{};
void cancel(vise::Host host) {
    if (pending.collection)
        release(host, pending.collection);
    pending = {};
}

void step(vise::Host host, vise::NativeHandle actor, uint32_t character, size_t index) {
    if (pending.collection || index >= choices.size() || !actor.valid())
        return;
    const auto collection = new_collection(host);
    if (!collection)
        return;
    Preview trial{actor, character, collection};
    if (!get(host, MISC::_COPY_PED_OUTFIT_TO_COLLECTION, {actor.lo, actor.hi, collection}) ||
        !copy_items(host, collection, trial.source)) {
        release(host, collection);
        return;
    }
    const auto old = current_style(trial.source);
    if (old == unknown || old == index) {
        if (old == index)
            preferences.remember(character == jason, choices[index].item);
        release(host, collection);
        return;
    }
    const auto prior = (family << 32) | choices[old].item;
    const auto next = (family << 32) | choices[index].item;
    const auto removed = !choices[old].item ||
        get(host, MISC::_REMOVE_OUTFIT_COLLECTION_ITEM, {collection, prior});
    const auto inserted = removed && (!choices[index].item ||
        get(host, MISC::_INSERT_OUTFIT_COLLECTION_ITEM, {collection, next}));
    OutfitItems target{};
    if (!inserted || !copy_items(host, collection, target) ||
        current_style(target) != index || !same_other_items(trial.source, target) ||
        !get(host, load_collection, {collection})) {
        release(host, collection);
        host.log(VISE_LOG_WARN, "shower grooming: variant unavailable");
        return;
    }
    trial.selection = index;
    trial.expires = GetTickCount64() + 5000;
    pending = trial;
}

void finish_preview(vise::Host host, vise::NativeHandle actor, uint32_t character) {
    if (!pending.collection)
        return;
    if (!(actor == pending.actor) || character != pending.character || GetTickCount64() >= pending.expires) {
        cancel(host);
        return;
    }
    if (!pending.request.valid())
        pending.request = get_handle(host, MISC::_GET_APPEARANCE_OF_OUTFIT_COLLECTION, {pending.collection});
    const auto ticket = pending.request;
    if (!ticket.valid() || !get(host, MISC::_HAS_OUTFIT_REQUEST_LOADED, {ticket.lo, ticket.hi}))
        return;
    OutfitItems now{};
    if (read_worn_outfit(host, actor, now) && now == pending.source &&
        get(host, INVENTORY::_APPLY_INVENTORY_ITEM_TO_PED, {actor.lo, actor.hi, ticket.lo, ticket.hi, 0})) {
        preferences.remember(character == jason, choices[pending.selection].item);
        char message[100];
        std::snprintf(message, sizeof(message), "shower grooming: preview applied character=%08X variant=%08X",
                      character, choices[pending.selection].item);
        host.log(VISE_LOG_INFO, message);
    } else {
        host.log(VISE_LOG_WARN, "shower grooming: preview superseded or declined");
    }
    cancel(host);
}

// These controls belong to the stock shower session, not to a world prop.
constexpr uint64_t lucia_model = 0x6B13B6B43F959856ull;
constexpr uint64_t jason_model = 0xFBF1DAE41545B75Dull;
constexpr auto toggle_action = vise::game::joaat32("INPUT_FRONTEND_LS");
constexpr auto reset_action = vise::game::joaat32("INPUT_FRONTEND_RS");
constexpr auto previous_action = vise::game::joaat32("INPUT_FRONTEND_LEFT");
constexpr auto next_action = vise::game::joaat32("INPUT_FRONTEND_RIGHT");

struct Row {
    uint32_t id{};
    char label[256]{};

    void hide(const vise_gameui_api_v1& ui) {
        if (id && ui.prompt_hide)
            ui.prompt_hide(ui.ctx, id);
        *this = {};
    }

    void show(const vise_gameui_api_v1& ui, uint32_t control, const char* text) {
        int32_t visible{};
        if (id && std::strcmp(label, text) == 0 &&
            ui.prompt_shown(ui.ctx, id, &visible) == VISE_OK && visible)
            return;
        hide(ui);
        uint32_t handle{};
        if (ui.prompt_show_for(ui.ctx, text, control, &handle) == VISE_OK && handle) {
            id = handle;
            std::snprintf(label, sizeof label, "%s", text);
        }
    }

    bool pressed(const vise_gameui_api_v1& ui) const {
        int32_t tap{};
        return id && ui.prompt_pressed(ui.ctx, id, &tap) == VISE_OK && tap;
    }
};

struct Session {
    vise::NativeHandle actor{};
    uint32_t character{};
    size_t initial{unknown};
    size_t style{unknown};
    uint32_t previous{};
    uint64_t refresh{};
    uint64_t next_read{};
    uint64_t last_press{};
    bool editing{};
    bool focused{};
    Row toggle, prev, next, reset;
};
Session session{};

void hide_rows(const vise_gameui_api_v1& ui) {
    session.toggle.hide(ui);
    session.prev.hide(ui);
    session.next.hide(ui);
    session.reset.hide(ui);
}

void close(vise::Host host, const vise_gameui_api_v1& ui) {
    hide_rows(ui);
    cancel(host);
    session = {};
}

void caption(const vise_gameui_api_v1& ui, uint64_t now) {
    if (now < session.refresh)
        return;
    session.refresh = now + 300;
    if (!session.editing) {
        session.toggle.show(ui, toggle_action, text(TextId::grooming));
        session.prev.hide(ui);
        session.next.hide(ui);
        session.reset.hide(ui);
        return;
    }

    const auto& option = choices[session.style];
    const auto line = std::string(option.item ? option.title : text(TextId::grooming_smooth)) + " · " + text(TextId::grooming_done);
    session.toggle.show(ui, toggle_action, line.c_str());
    session.prev.show(ui, previous_action, text(TextId::grooming_prev));
    session.next.show(ui, next_action, text(TextId::grooming_next));
    session.reset.show(ui, reset_action, text(TextId::grooming_reset));
}

bool start(vise::Host host, vise::NativeHandle actor) {
    const auto character = story_character(host, actor);
    if (!character || !actor.valid())
        return false;
    vise::NativeCall model;
    if (!invoke(host, ENTITY::GET_ENTITY_MODEL, {actor.lo, actor.hi}, model) ||
        !model.ctx.return_count || model.ctx.returns[0] != (character == lucia ? lucia_model : jason_model))
        return false;
    session.actor = actor;
    session.character = character;
    host.log(VISE_LOG_INFO, "shower grooming: controls ready");
    return true;
}

uint32_t buttons(uintptr_t image, int direction, const KeyboardState& keyboard) {
    vise::core::GameInputPadState state{};
    const auto input = image && vise::core::read_game_input_pad(image, state) && state.connected;
    bool connected = false, moving = false;
    uint32_t buttons{};
    const auto sticks = xinput_buttons(connected, moving, buttons);
    const auto keys = (keyboard.modified ? 0u :
        ((keyboard.keys & 1u ? left_thumb_click : 0u) |
         (keyboard.keys & 2u ? right_thumb_click : 0u))) |
        ((input ? state.buttons : 0u) & (left_thumb_click | right_thumb_click)) | sticks;
    const auto arrows = keyboard.modified ? 0u : keyboard.keys;
    // The title suppresses frontend controls in this interaction. The same
    // left/right values are used by the normal shower zoom outside this mode.
    return keys | ((direction < 0 || (arrows & 4)) ? 1u : 0u) |
        ((direction > 0 || (arrows & 8)) ? 2u : 0u);
}

bool tick(vise::Host host, const vise_gameui_api_v1& ui, vise::NativeHandle actor, int direction) {
    if (!ui.prompt_show_for || !ui.prompt_hide || !ui.prompt_shown || !ui.prompt_pressed)
        return false;
    const auto now = GetTickCount64();
    if (!actor.valid() || action.collection || (hook_image && wardrobe_context(hook_image)) ||
        (session.actor.valid() && !(session.actor == actor))) {
        close(host, ui);
        return false;
    }
    if (!session.actor.valid() && !start(host, actor))
        return false;

    const auto keyboard = read_keys(std::array<int, 4>{'U', 'O', VK_LEFT, VK_RIGHT});
    const auto held = buttons(hook_image, direction, keyboard);
    const auto pressed = session.focused && keyboard.focused ? held & ~session.previous : 0u;
    session.previous = held;
    session.focused = keyboard.focused;

    const bool ready = session.focused && now >= session.last_press + 230;
    const bool toggle = (pressed & left_thumb_click) || session.toggle.pressed(ui);
    if (ready && toggle && session.editing) {
        cancel(host);
        session.editing = false;
        session.refresh = 0;
        session.last_press = now;
        caption(ui, now);
        return false;
    }
    if (pending.collection) {
        finish_preview(host, actor, session.character);
        if (!pending.collection) {
            session.style = unknown;
            session.next_read = now + 200;
            session.refresh = 0;
        }
        return session.editing;
    }

    if (!session.editing && (!ready || !toggle)) {
        caption(ui, now);
        return false;
    }
    const bool reset = (pressed & right_thumb_click) || session.reset.pressed(ui);
    const bool left = (pressed & 1u) || session.prev.pressed(ui);
    const bool right = (pressed & 2u) || session.next.pressed(ui);
    const bool change = ready && (reset || left != right);
    if (!session.editing || change || now >= session.next_read) {
        OutfitItems worn{};
        if (!read_worn_outfit(host, actor, worn) || (session.style = current_style(worn)) == unknown) {
            session.editing = false;
            session.last_press = now;
            session.refresh = 0;
            caption(ui, now);
            return false;
        }
        session.next_read = now + 600;
    }
    if (!session.editing) {
        session.editing = true;
        session.initial = session.style;
        session.last_press = now;
        session.refresh = 0;
        caption(ui, now);
        return true;
    }
    if (session.style == unknown)
        return true;
    caption(ui, now);
    if (!change)
        return true;

    session.last_press = now;
    auto pick = session.initial;
    if (!reset) {
        pick = session.style;
        const auto step_size = right ? 1 : choices.size() - 1;
        do {
            pick = (pick + step_size) % choices.size();
        } while (!choices[pick].selectable);
    }
    step(host, actor, session.character, pick);
    return true;
}

} // namespace grooming

} // namespace

uint32_t native_wardrobe_context(uintptr_t image) {
    return image ? wardrobe_context(image) : 0;
}

uint32_t active_wardrobe_context(uintptr_t image) {
    return wardrobe_stand.context(native_wardrobe_context(image), GetTickCount());
}

bool wardrobe_stand_engaged() {
    return wardrobe_stand.engaged();
}

vise::NativeHandle wardrobe_preview_actor(uintptr_t image) {
    const std::unique_lock lock(action_lock, std::try_to_lock);
    if (!lock)
        return {};
    if (preview_context && wardrobe_context(image) == preview_context)
        return preview_actor;
    preview_context = 0;
    preview_actor = {};
    return {};
}

bool bind_stock_outfit_action(vise::Host host, uintptr_t image) {
    constexpr std::array<uint8_t, 16> entry{
        0x56, 0x57, 0x48, 0x83, 0xec, 0x28, 0x83, 0x79, 0x10, 0x00, 0x48, 0x89, 0xce, 0x78, 0x38, 0x48};
    constexpr std::array<uint8_t, 16> entry_quick{
        0x56, 0x57, 0x48, 0x83, 0xec, 0x38, 0x83, 0x79, 0x10, 0x00, 0x48, 0x89, 0xce, 0x78, 0x48, 0x48};
    constexpr std::array<uint8_t, 16> entry_preview{
        0x56, 0x57, 0x48, 0x83, 0xec, 0x48, 0x83, 0x79, 0x10, 0x00, 0x48, 0x89, 0xce, 0x78, 0x5a, 0x48};
    hook_image = image;
    const auto status = host.register_hook(0x03E83650, &observe_stock_commit,
                                           &stock_commit, &stock_commit_hook, entry);
    host.log(status == VISE_OK ? VISE_LOG_INFO : VISE_LOG_WARN, status == VISE_OK
        ? "wardrobe action: stock outfit commit observer installed"
        : "wardrobe action: stock outfit commit hook was refused");
    if (status != VISE_OK)
        return false;
    const auto quick = host.register_hook(0x03E84630, &observe_quick_apply, &stock_quick_apply,
                                          &quick_apply_hook, entry_quick);
    const auto preview = host.register_hook(0x03E845B0, &observe_preview_apply, &stock_preview_apply,
                                            &preview_apply_hook, entry_preview);
    host.log(quick == VISE_OK && preview == VISE_OK ? VISE_LOG_INFO : VISE_LOG_WARN,
        quick == VISE_OK && preview == VISE_OK ? "wardrobe action: native preview and quick-menu apply attached"
                                              : "wardrobe action: a required native apply observer was refused");
    constexpr std::array<uint8_t, 16> entry_shop_event{
        0x56, 0x48, 0x81, 0xec, 0x00, 0x02, 0x00, 0x00, 0x48, 0x89, 0xd0, 0x89, 0xca, 0x45, 0x0f, 0xb7};
    const auto stand = host.register_hook(0x012CB120, &observe_shop_event, &stock_shop_event,
                                          &shop_event_hook, entry_shop_event);
    host.log(stand == VISE_OK ? VISE_LOG_INFO : VISE_LOG_WARN, stand == VISE_OK
        ? "wardrobe action: native wardrobe stand observer installed"
        : "wardrobe action: wardrobe stand unavailable; closet actions stay hidden");
    return quick == VISE_OK && preview == VISE_OK;
}

void stop_outfit_action(vise::Host host) {
    reset_underwear_session();
    underwear.load({});
    underwear_save = OutfitSave{"WardrobeFreedom.LuciaUnderwear"};
    underwear_enabled = false;
    const std::lock_guard lock(action_lock);
    for (auto handle : {shop_event_hook, preview_apply_hook, quick_apply_hook, stock_commit_hook})
        if (vise_handle_valid(handle))
            host.unregister_hook(handle);
    shop_event_hook = preview_apply_hook = quick_apply_hook = stock_commit_hook = {};
    wardrobe_stand.clear();
    release_pending_preview(host);
    preview_selection_revision = 0;
    action = {};
    outfit_guard = {};
    pending_restore = {};
    stock_selection = {};
    preview_actor = {};
    clothing_preview_context.store(0, std::memory_order_release);
    preview_context = previous_context = pressed_sticks = queued_sticks = queued_keys = 0;
    previous_keys = previous_pad_buttons = 0;
    previous_pad_motion = previous_keyboard_focus = keyboard_prompt = previous_wheel_input = previous_drop_held = false;
    hair_redress = {};
    deferred_wheel_choice = WheelChoice::None;
    verify_restored_at = 0;
    removed_clothes = {};
    outfit_save = OutfitSave{};
    grooming::save = OutfitSave{"WardrobeFreedom.ShowerGrooming"};
    grooming::preferences = {};
    save_ui = {};
    next_recall = 0;
}

bool tick_shower_grooming(vise::Host host, const vise_gameui_api_v1& ui, vise::NativeHandle actor, int direction) {
    const std::lock_guard lock(action_lock);
    return grooming::tick(host, ui, actor, direction);
}

void stop_shower_grooming(vise::Host host, const vise_gameui_api_v1& ui) {
    const std::lock_guard lock(action_lock);
    grooming::close(host, ui);
}

uint32_t wardrobe_underwear_focus() {
    return underwear_focus.load(std::memory_order_acquire);
}

bool wardrobe_underwear_enabled() {
    return underwear_enabled.load(std::memory_order_acquire);
}

void tick_outfit_action(vise::Host host, uintptr_t image, uint32_t l3_footer_context) {
    const std::unique_lock lock(action_lock, std::try_to_lock);
    if (!lock)
        return;
    const auto context = image ? wardrobe_context(image) : 0;
    if (clothing_preview_context.load(std::memory_order_acquire) != context)
        clothing_preview_context.store(0, std::memory_order_release);
    const auto closet_context = active_wardrobe_context(image);
    if (!closet_context || closet_context != context)
        l3_footer_context = 0;
    const auto player_apply = player_outfit_apply_revision();
    const bool rebuilt = player_apply != last_player_apply;
    last_player_apply = player_apply;
    const auto now = GetTickCount64();
    if (!save_ui.save_data_get)
        query_game_ui(save_ui);
    if (outfit_save.poll(save_ui, removed_clothes)) {
        previous_wheel_input = false;
        hair_redress = {};
        deferred_wheel_choice = WheelChoice::None;
        previous_drop_held = false;
        if (action.collection)
            release(host, action.collection);
        release_pending_preview(host);
        action = {};
        outfit_guard = {};
        stock_selection = {};
        pending_restore = {};
        verify_restored_at = next_recall = 0;
        queued_sticks = queued_keys = 0;
    }
    if (underwear_save.poll(save_ui, underwear)) {
        reset_underwear_session();
        underwear_enabled = underwear.enabled();
        probe_underwear = underwear.enabled();
    }
    sync_hair_preferences(save_ui);
    grooming::save.poll(save_ui, grooming::preferences);
    grooming::save.publish(save_ui, grooming::preferences);
    // The title temporarily changes the worn collection while showering.
    if (grooming::session.actor.valid() && !context && !action.collection)
        return;
    const auto idle = !context && !action.collection && !pending_restore.selection.deadline && !verify_restored_at;
    if (idle)
        tick_recall(host, now);
    const bool due_after_rebuild = rebuilt && now >= next_layer_event_probe;
    if (!context && !action.collection && !verify_restored_at &&
        !pending_restore.selection.deadline && preserve_body_layers() &&
        (due_after_rebuild || now >= next_layer_watch)) {
        next_layer_watch = now + 1'250;
        next_layer_event_probe = now + 300;
        pending_restore = {{0, 0, now + 450}, now + 450, now + (due_after_rebuild ? 100 : 0), true};
    }
    const auto ped = get_handle(host, PLAYER::PLAYER_PED_ID);
    tick_pending_preview(host, closet_context, ped, now);
    tick_underwear(host, context, ped, player_apply, rebuilt, now);
    underwear_save.publish(save_ui, underwear);
    const auto can_use_wheel = !context && !host.is_menu_open() && ped.valid() &&
        !get(host, PED::IS_PED_IN_ANY_VEHICLE, {ped.lo, ped.hi, 0});
    const auto wheel_input = outfit_wheel_input(can_use_wheel, alternate_wardrobe_keys(), keyboard_prompt);
    if (ped.valid() && outfit_guard.ped.valid() && ped != outfit_guard.ped) {
        outfit_guard = {};
        stock_selection = {};
        pending_restore = {};
        verify_restored_at = 0;
    }
    vise::core::GameInputPadState state{};
    const auto game_input_connected = (context || wheel_input) && vise::core::read_game_input_pad(image, state) && state.connected;
    bool xinput_connected = false;
    bool pad_motion = false;
    uint32_t pad_buttons{};
    const auto xinput_down = (context || wheel_input) ? xinput_buttons(xinput_connected, pad_motion, pad_buttons) : 0u;
    const bool xinput_drop = xinput_connected && (pad_buttons & XINPUT_GAMEPAD_B);
    if (game_input_connected) {
        pad_buttons |= state.buttons;
        pad_motion |= std::abs(state.left_x) > 0.3f || std::abs(state.left_y) > 0.3f ||
                      std::abs(state.right_x) > 0.3f || std::abs(state.right_y) > 0.3f ||
                      state.left_trigger > 0.2f || state.right_trigger > 0.2f;
    }
    const auto connected = game_input_connected || xinput_connected;
    const auto down = (game_input_connected ? state.buttons & (left_thumb_click | right_thumb_click) : 0u) |
                      xinput_down;
    if (context != previous_context) {
        host.log(VISE_LOG_INFO, context ? "wardrobe action: wardrobe binding active"
                                       : "wardrobe action: wardrobe binding closed");
        reported_input = false;
    }
    if (context && (!reported_input || connected != last_connected)) {
        host.log(VISE_LOG_INFO, connected ? "wardrobe action: controller available"
                                        : "wardrobe action: no GameInput or XInput controller");
        last_connected = connected;
        reported_input = true;
    }
    if (!context || context != previous_context)
        queued_sticks = 0;
    else
        queued_sticks |= down & ~pressed_sticks;
    // Without an affirmative footer claim, leave L3 with the original menu.
    const auto layout = alternate_wardrobe_keys();
    const auto keyboard = (context || wheel_input) ? read_keyboard() : KeyboardState{};
    const auto key_edges = layout == previous_keyboard_layout ? keyboard.keys & ~previous_keys : 0u;
    previous_keyboard_layout = layout;
    const auto wheel_sticks = previous_wheel_input && wheel_input ? down & ~pressed_sticks : 0u;
    const auto wheel_keys = previous_wheel_input && wheel_input && keyboard.focused && previous_keyboard_focus
        ? outfit_key_actions(key_edges, keyboard.modified) : 0u;
    const auto direct_input = wheel_sticks | wheel_keys;
    const bool drop_held = wheel_input &&
        ((game_input_connected && (state.buttons & 0x8)) ||
         xinput_drop ||
         (keyboard.focused && (keyboard.keys & (1u << 15))));
    const bool direct_drop = previous_wheel_input && drop_held && !previous_drop_held;
    previous_drop_held = drop_held;
    const auto wheel = outfit_wheel_choice(host, wheel_input,
        (direct_input & left_thumb_click) != 0, (direct_input & right_thumb_click) != 0, direct_drop);
    if (!wheel_input)
        deferred_wheel_choice = WheelChoice::None;
    else if (wheel != WheelChoice::None)
        deferred_wheel_choice = wheel;
    previous_wheel_input = wheel_input;
    const auto pad_activity = (pad_buttons & ~previous_pad_buttons) || (pad_motion && !previous_pad_motion);
    if ((context || wheel_input) && keyboard.focused) {
        keyboard_prompt = choose_keyboard_prompt(keyboard_prompt, key_edges != 0, pad_activity);
        if (context)
            set_wardrobe_keyboard_prompt(keyboard_prompt);
    }

    // The wardrobe owns the Rename action and shows no clothing prompts there.
    if (!context || l3_footer_context != context)
        queued_sticks = 0;
    if (!context || l3_footer_context != context || context != previous_context ||
        !keyboard.focused || !previous_keyboard_focus) {
        queued_keys = 0;
    } else {
        queued_keys |= outfit_key_actions(key_edges, keyboard.modified);
    }
    previous_keys = keyboard.keys;
    previous_keyboard_focus = keyboard.focused;
    previous_pad_buttons = pad_buttons;
    previous_pad_motion = pad_motion;
    const auto queued = queued_sticks | queued_keys;
    pressed_sticks = down;
    previous_context = context;
    if (context)
        hair_redress = {};
    else
        settle_wheel_hair(host, ped, now);
    if (action.collection) {
        const auto commit_context = action.context && !temporary_underwear_action(action.removal)
            ? active_wardrobe_context(image) : context;
        if (action_context_matches(commit_context) && ped == action.ped && !action.request.valid())
            action.request = get_handle(host, MISC::_GET_APPEARANCE_OF_OUTFIT_COLLECTION, {action.collection});
        finish(host, commit_context, ped);
    } else if (queued && ped.valid()) {
        const auto stick = queued & left_thumb_click ? left_thumb_click : right_thumb_click;
        queued_sticks &= ~stick;
        queued_keys &= ~stick;
        pending_restore = {};
        begin(host, context, ped, stick == left_thumb_click ? Removal::Upper : Removal::Lower);
    } else if (pending_restore.hair_piece) {
        tick_pending_restore(host, context, ped);
    } else if (!hair_redress.ped.valid() && deferred_wheel_choice != WheelChoice::None) {
        const auto next = deferred_wheel_choice;
        deferred_wheel_choice = WheelChoice::None;
        if (next == WheelChoice::Hair) {
            change_wheel_hair(host, ped, now);
            sync_hair_preferences(save_ui);
        } else {
            pending_restore = {};
            begin(host, 0, ped, next == WheelChoice::Upper ? Removal::Upper : Removal::Lower);
        }
    } else if (!hair_redress.ped.valid() && pending_restore.selection.deadline) {
        tick_pending_restore(host, context, ped);
    } else if (!hair_redress.ped.valid() && verify_restored_at && !context && now >= verify_restored_at) {
        verify_restore(host, ped);
    } else if (!hair_redress.ped.valid() && !wheel_input && can_use_wheel &&
               saved_hair_restore_due(ped, now)) {
        change_wheel_hair(host, ped, now, true);
    }
    outfit_save.publish(save_ui, removed_clothes);
}

} // namespace wardrobe
