#include "WardrobeOutfitAction.h"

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
constexpr uint32_t last_observed_field = 0xC4AACF62;
constexpr uint32_t last_observed_offset = 0x0CC;
constexpr uint32_t l3_label_hash = 0x77689D71;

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
std::atomic<uintptr_t> registered_footer{};
bool pending_label{};
uintptr_t image_base{};

uint8_t* label_fields(const void* field, uint32_t offset) {
    __try {
        auto* const fields = const_cast<uint8_t*>(static_cast<const uint8_t*>(field)) - offset;
        uint32_t current_label{};
        std::memcpy(&current_label, fields + 0x74, sizeof(current_label));
        const auto owns_label = current_label == l3_label_hash;
        const auto context = active_wardrobe_context(image_base);
        if (!context || registered_footer.load(std::memory_order_acquire) != reinterpret_cast<uintptr_t>(fields)) {
            l3_footer_context.store(0, std::memory_order_release);
            return nullptr;
        }
        const auto stock_l3 = !owns_label && (fields[0x70] != 0 || fields[0x71] != 0);
        l3_footer_context.store(stock_l3 ? 0 : context, std::memory_order_release);
        if (stock_l3 || (owns_label && fields[0x70] == 1 && fields[0x71] == 1))
            return nullptr;

        std::memcpy(fields + 0x74, &l3_label_hash, sizeof(l3_label_hash));
        fields[0x70] = 1;
        fields[0x71] = 1;
        return fields;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        l3_footer_context.store(0, std::memory_order_release);
        return nullptr;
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

void notify_label_fields(const uint8_t* fields) {
    notify_original(fields + 0x70);
    notify_original(fields + 0x71);
    notify_original(fields + 0x74);
}

void observe_change(const void* field) {
    uint32_t offset{};
    auto* const changed = label_ready.load(std::memory_order_acquire) && field_offset(field, offset)
        ? label_fields(field, offset) : nullptr;
    notify_original(field);
    if (changed)
        notify_label_fields(changed);
}

void observe_registration(uint32_t name, const void* value, const void* field) {
    uint32_t offset{};
    const auto ours = name == last_observed_field && field_offset(field, offset);
    register_original(name, value, field);
    if (ours && offset == last_observed_offset) {
        l3_footer_context.store(0, std::memory_order_release);
        registered_footer.store(reinterpret_cast<uintptr_t>(field) - offset, std::memory_order_release);
        if (label_ready.load(std::memory_order_acquire)) {
            if (const auto* changed = label_fields(field, offset))
                notify_label_fields(changed);
        }
    }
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

void tick_wardrobe_footer() {
    if (!pending_label)
        return;
    using GetGameUi = int (VISE_CALL*)(void*, uint32_t);
    const auto core = GetModuleHandleW(L"vise_core.dll");
    const auto get_ui = core ? reinterpret_cast<GetGameUi>(
        GetProcAddress(core, "vise_core_get_gameui_api")) : nullptr;
    if (!get_ui || !get_ui(&game_ui, sizeof(game_ui)) ||
        game_ui.size < offsetof(vise_gameui_api_v1, text_clear) + sizeof(game_ui.text_clear) ||
        !game_ui.text_set)
        return;
    const auto status = game_ui.text_set(game_ui.ctx, l3_label_hash, "Toggle upper / R3: Toggle lower");
    if (status == VISE_ERR_UNAVAILABLE)
        return;
    pending_label = false;
    label_ready.store(status == VISE_OK, std::memory_order_release);
    host.log(status == VISE_OK ? VISE_LOG_INFO : VISE_LOG_WARN, status == VISE_OK
        ? "Wardrobe Freedom: native wardrobe footer ready"
        : "Wardrobe Freedom: host refused native wardrobe footer label");
}

uint32_t wardrobe_l3_footer_context() {
    return l3_footer_context.load(std::memory_order_acquire);
}

void stop_wardrobe_footer() {
    pending_label = false;
    if (label_ready.exchange(false, std::memory_order_acq_rel) && game_ui.text_clear)
        game_ui.text_clear(game_ui.ctx, l3_label_hash);
    registered_footer.store(0, std::memory_order_release);
    l3_footer_context.store(0, std::memory_order_release);
    if (vise_handle_valid(notify_hook))
        host.unregister_hook(notify_hook);
    if (vise_handle_valid(register_hook))
        host.unregister_hook(register_hook);
    register_hook = notify_hook = {};
}
}
