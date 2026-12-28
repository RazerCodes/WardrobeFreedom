#include "WardrobeLocale.h"
#include "WardrobeOutfitAction.h"
#include "WardrobeSettings.h"

#include <windows.h>
#include <vise.hpp>
#include <vise/game_ui.hpp>

#include <array>
#include <atomic>
#include <cstring>

namespace wardrobe {
namespace {
constexpr uint32_t wardrobe_type = 0x4CA5E11C;
constexpr uintptr_t register_field_rva = 0x0133BC10;
constexpr uintptr_t field_owner_rva = 0x0133BDA0;
constexpr uintptr_t notify_field_rva = 0x01517F10;
constexpr uint32_t l3_label_hash = 0x77689D71;
constexpr uint32_t keyboard_label_hash = 0xE6F3A11C;
constexpr uint32_t footer_registration_field = 0xC4AACF62;
constexpr uint32_t footer_registration_offset = 0xCC;
constexpr std::array<uint32_t, 3> l3_offsets{0x70, 0x71, 0x74};
constexpr std::array<uint32_t, 3> underwear_offsets{0x88, 0x89, 0x8C};
constexpr uint32_t underwear_on_label = 0x99F584BB;
constexpr uint32_t underwear_off_label = 0xD4F1B9C9;

using RegisterField = void(uint32_t, const void*, const void*);
using FieldOwner = const uint8_t*(const void*, uint8_t*);
using NotifyField = void(const void*);

RegisterField* register_original{};
FieldOwner* resolve_owner{};
NotifyField* notify_original{};
vise_handle_t register_hook{}, notify_hook{};
vise::Host host{nullptr};
vise_gameui_api_v1 game_ui{};
std::atomic<bool> label_ready{};
std::atomic<uint32_t> l3_footer_context{};
std::atomic<uint32_t> underwear_footer_context{};
std::atomic<bool> underwear_label_ready{};
const uint8_t* underwear_caption_owner{};
uint32_t underwear_previous_caption{};
std::atomic<const uint8_t*> registered_footer{};
std::atomic<const uint8_t*> active_caption_field{};
std::atomic<uint32_t> desired_caption{l3_label_hash};
bool pending_label{};
bool previous_layout{};
size_t previous_language{};
uintptr_t image_base{};

bool label_fields(uint8_t* fields, uint32_t context) {
    __try {
        uint32_t current_label{};
        std::memcpy(&current_label, fields + l3_offsets[2], sizeof(current_label));
        const auto owns_label = current_label == l3_label_hash || current_label == keyboard_label_hash;
        const auto caption = desired_caption.load(std::memory_order_acquire);
        // An enabled placeholder with no caption is not a stock action.
        const auto stock_l3 = current_label != 0 && !owns_label &&
            (fields[l3_offsets[0]] != 0 || fields[l3_offsets[1]] != 0);
        const auto before = l3_footer_context.exchange(stock_l3 ? 0 : context, std::memory_order_acq_rel);
        if (stock_l3)
            return false;
        if (before != context)
            host.log(VISE_LOG_INFO, "Wardrobe Freedom: L3 claimed for current wardrobe");
        if (current_label == caption && fields[l3_offsets[0]] == 1 && fields[l3_offsets[1]] == 1)
            return false;

        std::memcpy(fields + l3_offsets[2], &caption, sizeof(caption));
        fields[l3_offsets[0]] = 1;
        fields[l3_offsets[1]] = 1;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        l3_footer_context.store(0, std::memory_order_release);
        return false;
    }
}

bool field_offset(const void* field, uint32_t& offset) {
    if (!field)
        return false;
    __try {
        uint8_t managed{};
        const auto* object = resolve_owner(field, &managed);
        if (!managed || !object)
            return false;
        const auto* type = *reinterpret_cast<const uint8_t* const*>(object);
        if (!type || *reinterpret_cast<const uint32_t*>(type + 0x18) != wardrobe_type)
            return false;
        const auto start = reinterpret_cast<uintptr_t>(object) + 8;
        const auto address = reinterpret_cast<uintptr_t>(field);
        if (address < start || address - start >= 0x1000)
            return false;
        offset = static_cast<uint32_t>(address - start);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool update_footer(const uint8_t* fields) {
    const auto context = active_wardrobe_context(image_base);
    return context && label_ready.load(std::memory_order_acquire) && label_fields(const_cast<uint8_t*>(fields), context);
}

void notify_footer(const uint8_t* fields) {
    for (const auto offset : l3_offsets)
        notify_original(fields + offset);
}

void update_underwear_footer(uint8_t* fields, uint32_t context) {
    __try {
        uint32_t current{};
        std::memcpy(&current, fields + underwear_offsets[2], sizeof(current));
        const bool ours = current == underwear_on_label || current == underwear_off_label;
        const bool visible = context && wardrobe_underwear_focus() == context &&
            underwear_label_ready.load(std::memory_order_acquire);
        // The game can keep a caption in both hidden and disabled fields.
        // Only a shown or enabled stock action occupies the native button.
        if (!ours && (fields[underwear_offsets[0]] || fields[underwear_offsets[1]])) {
            underwear_footer_context = 0;
            if (underwear_caption_owner == fields) {
                underwear_caption_owner = nullptr;
                underwear_previous_caption = 0;
            }
            return;
        }
        underwear_footer_context = visible ? context : 0;
        if (!visible && !ours)
            return;
        if (visible && !ours) {
            underwear_caption_owner = fields;
            underwear_previous_caption = current;
        }
        const uint32_t original = underwear_caption_owner == fields ? underwear_previous_caption : 0;
        const uint32_t label = visible ? (wardrobe_underwear_enabled() ? underwear_on_label :
            underwear_off_label) : original;
        if (!visible && underwear_caption_owner == fields) {
            underwear_caption_owner = nullptr;
            underwear_previous_caption = 0;
        }
        const uint8_t flag = visible ? 1 : 0;
        if (current == label && fields[underwear_offsets[0]] == flag &&
            fields[underwear_offsets[1]] == flag)
            return;
        std::memcpy(fields + underwear_offsets[2], &label, sizeof(label));
        fields[underwear_offsets[0]] = fields[underwear_offsets[1]] = flag;
        for (const auto offset : underwear_offsets)
            notify_original(fields + offset);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        underwear_footer_context = 0;
    }
}

void observe_change(const void* field) {
    uint32_t offset{};
    const auto* fields = registered_footer.load(std::memory_order_acquire) && field_offset(field, offset)
        ? static_cast<const uint8_t*>(field) - offset : nullptr;
    // The title can notify an active UI copy after registering the footer template.
    const auto changed = fields && update_footer(fields);
    if (fields)
        active_caption_field.store(fields + l3_offsets[2], std::memory_order_release);
    notify_original(field);
    if (changed)
        notify_footer(fields);
    if (fields)
        update_underwear_footer(const_cast<uint8_t*>(fields), native_wardrobe_context(image_base));
}

void observe_registration(uint32_t name, const void* value, const void* field) {
    uint32_t offset{};
    // Resolve the managed field while the original registration owns its input.
    const auto is_footer = name == footer_registration_field && field_offset(field, offset) &&
        offset == footer_registration_offset;
    register_original(name, value, field);
    if (!is_footer)
        return;

    const auto* fields = static_cast<const uint8_t*>(field) - offset;
    l3_footer_context.store(0, std::memory_order_release);
    underwear_footer_context = 0;
    active_caption_field.store(fields + l3_offsets[2], std::memory_order_release);
    registered_footer.store(fields, std::memory_order_release);
    if (update_footer(fields))
        notify_footer(fields);
    update_underwear_footer(const_cast<uint8_t*>(fields), native_wardrobe_context(image_base));
}

}

bool start_wardrobe_footer(vise::Host candidate, uintptr_t image) {
    constexpr std::array<uint8_t, 16> entry{
        0x41, 0x57, 0x41, 0x56, 0x41, 0x54, 0x56, 0x57, 0x53, 0x48, 0x83, 0xec, 0x48, 0x4c, 0x89, 0xc6};
    constexpr std::array<uint8_t, 16> notify_entry{
        0x56, 0x57, 0x53, 0x48, 0x83, 0xec, 0x30, 0x48, 0x89, 0xce, 0xe8, 0x21, 0xfb, 0x26, 0xff, 0x48};
    constexpr std::array<uint8_t, 16> resolver_entry{
        0x48, 0x8b, 0x05, 0xd1, 0x23, 0x89, 0x09, 0x49, 0x89, 0xc8, 0x48, 0x39, 0xc8, 0x77, 0x3d, 0x48};
    const auto* const resolver = reinterpret_cast<const void*>(image + field_owner_rva);
    if (std::memcmp(resolver, resolver_entry.data(), resolver_entry.size()) != 0)
        return false;
    host = candidate;
    image_base = image;
    resolve_owner = reinterpret_cast<FieldOwner*>(image + field_owner_rva);
    pending_label = host.register_hook(register_field_rva, &observe_registration, &register_original,
                                       &register_hook, entry) == VISE_OK &&
                    host.register_hook(notify_field_rva, &observe_change, &notify_original,
                                       &notify_hook, notify_entry) == VISE_OK;
    return pending_label;
}

void set_wardrobe_keyboard_prompt(bool keyboard) {
    const auto caption = keyboard ? keyboard_label_hash : l3_label_hash;
    if (desired_caption.exchange(caption, std::memory_order_acq_rel) == caption)
        return;

    const auto* field = active_caption_field.load(std::memory_order_acquire);
    uint32_t offset{};
    if (!l3_footer_context.load(std::memory_order_acquire) ||
        !field_offset(field, offset) || offset != l3_offsets[2])
        return;
    if (update_footer(field - offset))
        notify_original(field);
}

void tick_wardrobe_footer() {
    const auto claimed = l3_footer_context.load(std::memory_order_acquire);
    const auto context = active_wardrobe_context(image_base);
    const auto* caption = active_caption_field.load(std::memory_order_acquire);
    uint32_t caption_offset{};
    if (field_offset(caption, caption_offset) && caption_offset == l3_offsets[2])
        update_underwear_footer(const_cast<uint8_t*>(caption - caption_offset), native_wardrobe_context(image_base));
    else
        underwear_footer_context = 0;
    if (claimed != context) {
        const auto* field = active_caption_field.load(std::memory_order_acquire);
        uint32_t offset{};
        if (claimed)
            l3_footer_context.store(0, std::memory_order_release);
        if (field_offset(field, offset) && offset == l3_offsets[2]) {
            auto* fields = const_cast<uint8_t*>(field - offset);
            uint32_t current{};
            std::memcpy(&current, field, sizeof current);
            if (!context && (current == l3_label_hash || current == keyboard_label_hash)) {
                std::memset(fields + l3_offsets[2], 0, sizeof current);
                fields[l3_offsets[0]] = fields[l3_offsets[1]] = 0;
                notify_footer(fields);
            } else if (context && update_footer(fields)) {
                notify_footer(fields);
            }
        }
    }
    const auto alternate = alternate_wardrobe_keys();
    pending_label |= languages.index() != previous_language;
    if (!pending_label) {
        if (alternate != previous_layout && game_ui.text_set &&
            game_ui.text_set(game_ui.ctx, keyboard_label_hash, alternate
                ? text(TextId::footer_alt) : text(TextId::footer_keys)) == VISE_OK)
            previous_layout = alternate;
        return;
    }
    using GetGameUi = int (VISE_CALL*)(void*, uint32_t);
    const auto core = GetModuleHandleW(L"vise_core.dll");
    const auto get_ui = core ? reinterpret_cast<GetGameUi>(
        GetProcAddress(core, "vise_core_get_gameui_api")) : nullptr;
    if (!get_ui || !get_ui(&game_ui, sizeof(game_ui)) ||
        game_ui.size < offsetof(vise_gameui_api_v1, text_clear) + sizeof(game_ui.text_clear) ||
        !game_ui.text_set)
        return;
    // The row draws its L3 icon behind the text. The title turns the token into its own R3 icon.
    const auto controller_status = game_ui.text_set(game_ui.ctx, l3_label_hash, text(TextId::footer_pad));
    const auto status = controller_status == VISE_OK
        ? game_ui.text_set(game_ui.ctx, keyboard_label_hash, alternate
            ? text(TextId::footer_alt) : text(TextId::footer_keys))
        : controller_status;
    if (status == VISE_ERR_UNAVAILABLE)
        return;
    const auto on_status = game_ui.text_set(game_ui.ctx, underwear_on_label, text(TextId::underwear_on));
    const auto off_status = game_ui.text_set(game_ui.ctx, underwear_off_label, text(TextId::underwear_off));
    if (on_status == VISE_ERR_UNAVAILABLE || off_status == VISE_ERR_UNAVAILABLE)
        return;
    underwear_label_ready = on_status == VISE_OK && off_status == VISE_OK;
    pending_label = false;
    previous_layout = alternate;
    previous_language = languages.index();
    label_ready.store(status == VISE_OK, std::memory_order_release);
    host.log(status == VISE_OK ? VISE_LOG_INFO : VISE_LOG_WARN, status == VISE_OK
        ? "Wardrobe Freedom: native wardrobe footer ready"
        : "Wardrobe Freedom: host refused native wardrobe footer label");
}

uint32_t wardrobe_l3_footer_context() {
    return l3_footer_context.load(std::memory_order_acquire);
}

uint32_t wardrobe_underwear_footer_context() {
    return underwear_footer_context.load(std::memory_order_acquire);
}

void stop_wardrobe_footer() {
    underwear_caption_owner = nullptr;
    underwear_previous_caption = 0;
    underwear_footer_context = 0;
    underwear_label_ready = false;
    pending_label = false;
    label_ready.store(false, std::memory_order_release);
    if (game_ui.text_clear) {
        game_ui.text_clear(game_ui.ctx, l3_label_hash);
        game_ui.text_clear(game_ui.ctx, keyboard_label_hash);
        game_ui.text_clear(game_ui.ctx, underwear_on_label);
        game_ui.text_clear(game_ui.ctx, underwear_off_label);
    }
    game_ui = {};
    desired_caption.store(l3_label_hash, std::memory_order_release);
    active_caption_field.store(nullptr, std::memory_order_release);
    registered_footer.store(nullptr, std::memory_order_release);
    l3_footer_context.store(0, std::memory_order_release);
    if (vise_handle_valid(notify_hook))
        host.unregister_hook(notify_hook);
    if (vise_handle_valid(register_hook))
        host.unregister_hook(register_hook);
    register_hook = notify_hook = {};
}
}
