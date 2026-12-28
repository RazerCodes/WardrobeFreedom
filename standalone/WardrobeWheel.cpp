#include "WardrobeWheel.h"
#include "WardrobeExtensions.h"
#include "WardrobeHair.h"
#include "WardrobeLocale.h"
#include <windows.h>

#include <vise_natives.hpp>

#include <array>
#include <atomic>
#include <cstring>

namespace wardrobe {
namespace {
// Game-owned WeaponWheelRoot and its notification fields on 1.0.2.1.
constexpr uint32_t panel_kind = 0xAAE9639C;
constexpr uint32_t wheel_kind = 0x2C790E9C;
constexpr uint32_t drop_action = 0xEA422238;
constexpr uint32_t frontend_left_stick = 0x43CDA5B0;
constexpr uint32_t game_menu_left_stick = 0xA8F6DE66;
constexpr ULONGLONG input_debounce_ms = 160;
constexpr uintptr_t notify_rva = 0x44D1200;
constexpr uintptr_t make_text_rva = 0x17593B0;
constexpr uintptr_t text_type_rva = 0x6501820;
constexpr uintptr_t pin_rva = 0x5171EC0;
constexpr uintptr_t unpin_rva = 0x5171EF0;
constexpr uintptr_t young_rva = 0xABCE178;
constexpr uintptr_t heap_rva = 0xABCE1E8;
constexpr uintptr_t cards_rva = 0xABCE1F8;
constexpr uintptr_t screen_manager_rva = 0x999ABD8;
constexpr uintptr_t visible_method_rva = 0x4DF8430;
constexpr size_t tile_offset = 0xFC;
constexpr size_t tab_offset = 0x104;
constexpr size_t put_on_offset = 0x13E;
constexpr auto no_pin = ~uint32_t{};

struct PromptRow {
    size_t text;
    size_t shown;
    size_t enabled;
};

constexpr PromptRow drop_row{0x120, 0x128, 0x129};
// Other native rows have fixed button glyphs, including A (hold Modify).
// Use the free Drop row and include the actual clothing controls in its text.
// The wheel uses the same native input tokens as the wardrobe footer.
constexpr std::array hair_captions{TextId::wheel_hair_keys, TextId::wheel_hair_alt};
constexpr std::array clothing_captions{TextId::wheel_keys, TextId::wheel_alt};

struct PromptOwnership {
    uintptr_t previous_text{};
    uint32_t previous_pin{no_pin};
    const char* caption{};
};

// The VM's pin table belongs to the title script thread.
thread_local PromptOwnership drop_prompt;

using Notify = void(uint32_t, uint8_t*);
Notify* notify_stock{};
vise_handle_t notify_hook{};
uintptr_t image{};
std::atomic<uintptr_t> panel_type{};
struct PanelNotifications {
    uint8_t* first_field{};
    bool both_flags{};

    uint8_t* update(uint8_t* field) {
        const auto address = reinterpret_cast<uintptr_t>(field);
        const auto start = reinterpret_cast<uintptr_t>(first_field);
        if (start && both_flags && address == start + 0x13) {
            *this = {};
            return field - (put_on_offset + 0x13);
        }
        if (start && address == start + 1)
            both_flags = true;
        else if ((address & 7) == 6)
            *this = {field, false};
        return nullptr;
    }
};
thread_local PanelNotifications notifications;
std::atomic<uint8_t*> panel{};
std::atomic<bool> allowed{};
std::atomic<bool> alternate_keys{};
std::atomic<bool> keyboard_prompts{};
std::atomic<bool> hair_available{};
ULONGLONG last_upper_press{}, last_hair_press{};

template<typename Fn>
Fn entry(uintptr_t rva) {
    return reinterpret_cast<Fn>(image + rva);
}

bool read_entry(uintptr_t rva, std::array<uint8_t, 16>& bytes) {
    SIZE_T count{};
    return ReadProcessMemory(GetCurrentProcess(), entry<const void*>(rva), bytes.data(),
                             bytes.size(), &count) && count == bytes.size();
}

bool verified(uintptr_t rva, uint64_t expected) {
    std::array<uint8_t, 16> bytes{};
    if (!read_entry(rva, bytes))
        return false;
    uint64_t hash = 0xcbf29ce484222325ull;
    for (const auto byte : bytes)
        hash = (hash ^ byte) * 0x100000001b3ull;
    return hash == expected;
}

bool in_outfits(const uint8_t* object) {
    return *reinterpret_cast<const int*>(object + tile_offset) == 3 &&
           *reinterpret_cast<const int*>(object + tab_offset) == 1;
}

uintptr_t& row_text(uint8_t* object, PromptRow row) {
    return *reinterpret_cast<uintptr_t*>(object + row.text);
}

bool owns_caption(const uint8_t* object, PromptRow row, const PromptOwnership& ownership) {
    if (!ownership.caption)
        return false;
    const auto* text = *reinterpret_cast<const uintptr_t* const*>(object + row.text);
    if (!text || text[1] != image + text_type_rva || !text[3])
        return false;
    const auto* value = *reinterpret_cast<const char* const*>(text[3] + 0x10);
    return value && std::strcmp(value, ownership.caption) == 0;
}

void mark_caption(uint8_t* object, PromptRow row, uintptr_t text) {
    row_text(object, row) = text;
    if (!text)
        return;
    const auto young = *entry<const uintptr_t*>(young_rva);
    const auto heap = *entry<const uintptr_t*>(heap_rva);
    auto* cards = *entry<uint8_t**>(cards_rva);
    const auto slot = reinterpret_cast<uintptr_t>(object + row.text) - heap;
    if (cards && text - young < 0x200000 && slot < 0x1000000)
        cards[slot >> 9] = 1;
}

void refresh_fields(uint8_t* object, PromptRow row) {
    for (const auto offset : {row.text, row.shown, row.enabled})
        notify_stock(panel_kind, object + offset);
}

void release_previous(PromptOwnership& ownership) {
    if (ownership.previous_pin != no_pin)
        entry<void(*)(uint32_t)>(unpin_rva)(ownership.previous_pin);
    ownership = {};
}

void clear_row(uint8_t* object, PromptRow row, PromptOwnership& ownership) {
    if (object && owns_caption(object, row, ownership)) {
        mark_caption(object, row, ownership.previous_text);
        object[row.shown] = object[row.enabled] = 0;
        refresh_fields(object, row);
    }
    release_previous(ownership);
}

bool fill_row(uint8_t* object, PromptRow row, PromptOwnership& ownership, const char* caption) {
    if (owns_caption(object, row, ownership)) {
        if (ownership.caption == caption && object[row.shown] && object[row.enabled])
            return true;
        clear_row(object, row, ownership);
    }
    if (object[row.shown] || object[row.enabled])
        return false;

    release_previous(ownership);
    const auto original = row_text(object, row);
    if (original) {
        uintptr_t header{};
        SIZE_T count{};
        if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(original),
                               &header, sizeof(header), &count) || count != sizeof(header))
            return false;
    }
    const auto pin = entry<uint32_t(*)(uint8_t*)>(pin_rva);
    const auto unpin = entry<void(*)(uint32_t)>(unpin_rva);
    const auto panel_pin = pin(object);
    if (panel_pin == no_pin)
        return false;
    // Preserve the game's original localized text even while this row is hidden.
    const auto original_pin = original ? pin(reinterpret_cast<uint8_t*>(original)) : no_pin;
    uintptr_t text{};
    if (!original || original_pin != no_pin)
        entry<void(*)(uintptr_t*, const char*)>(make_text_rva)(&text, caption);
    const bool ready = text && *reinterpret_cast<const uintptr_t*>(object) == panel_type.load(std::memory_order_relaxed) &&
        in_outfits(object) && !object[row.shown] && !object[row.enabled] && row_text(object, row) == original;
    if (ready) {
        ownership = {original, original_pin, caption};
        mark_caption(object, row, text);
        object[row.shown] = object[row.enabled] = 1;
        refresh_fields(object, row);
    } else if (original_pin != no_pin) {
        unpin(original_pin);
    }
    unpin(panel_pin);
    return ready;
}

void fill(uint8_t* object) {
    if (!allowed.load(std::memory_order_relaxed) || !in_outfits(object))
        return;
    const size_t layout = alternate_keys.load(std::memory_order_relaxed);
    const bool has_hair = hair_available.load(std::memory_order_relaxed);
    const bool keyboard = keyboard_prompts.load(std::memory_order_relaxed);
    const auto caption = keyboard ? (has_hair ? hair_captions[layout] : clothing_captions[layout])
                                  : (has_hair ? TextId::wheel_hair_pad : TextId::wheel_pad);
    fill_row(object, drop_row, drop_prompt, text(caption));
}

void clear_rows(uint8_t* object) {
    clear_row(object, drop_row, drop_prompt);
}

bool valid_panel(const uint8_t* object, uintptr_t type) {
    const auto tile = *reinterpret_cast<const unsigned*>(object + tile_offset);
    const auto tab = *reinterpret_cast<const unsigned*>(object + tab_offset);
    return type > 0xffff && tile <= 7 && tab <= 1 &&
           object[0x108] == (tab == 0) && object[0x10b] == (tab == 1);
}

void observe(uint8_t* field) {
    __try {
        auto* const current = panel.load(std::memory_order_relaxed);
        if (current && *reinterpret_cast<const uintptr_t*>(current) == panel_type.load(std::memory_order_relaxed)) {
            const auto offset = reinterpret_cast<uintptr_t>(field) - reinterpret_cast<uintptr_t>(current);
            if ((offset == tile_offset || offset == tab_offset) && !in_outfits(current)) {
                clear_rows(current);
                return;
            }
            if (offset == drop_row.enabled) {
                fill(current);
                return;
            }
        }

        // Only a complete native notification sequence identifies this panel.
        if (auto* object = notifications.update(field)) {
            const auto type = *reinterpret_cast<const uintptr_t*>(object);
            if (!valid_panel(object, type))
                return;
            if (current != object)
                clear_rows(nullptr);
            panel_type = type;
            panel.store(object, std::memory_order_relaxed);
            fill(object);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        notifications = {};
        panel.store(nullptr, std::memory_order_relaxed);
    }
}

void on_notify(uint32_t kind, uint8_t* field) {
    notify_stock(kind, field);
    if (kind == panel_kind && field)
        observe(field);
}

bool wheel_visible() {
    struct Screen { uint32_t id, unused; const uint8_t* screen; };
    __try {
        const auto* manager = *entry<const uint8_t**>(screen_manager_rva);
        if (!manager)
            return false;
        const auto* list = *reinterpret_cast<const Screen* const*>(manager + 0x20);
        const auto count = *reinterpret_cast<const uint16_t*>(manager + 0x28);
        if (!list || count > 1024)
            return false;
        for (size_t i = 0; i < count; ++i) {
            if (list[i].id != wheel_kind || !list[i].screen)
                continue;
            const auto* screen = list[i].screen;
            const auto* table = *reinterpret_cast<const uintptr_t* const*>(screen);
            return table && table[5] == image + visible_method_rva &&
                screen[0x3a] == 2 && !screen[0x38] && !screen[0x39] &&
                ((screen[0x34] & 2) || !(screen[0x34] & 1));
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return false;
}

bool pressed(vise::Host host, uint32_t action);

WheelChoice owned_choice(vise::Host host, bool upper, bool lower, bool direct_hair) {
    __try {
        const auto* object = panel.load(std::memory_order_relaxed);
        if (!object || *reinterpret_cast<const uintptr_t*>(object) != panel_type.load(std::memory_order_relaxed) ||
            !in_outfits(object))
            return WheelChoice::None;
        const bool has_hair = hair_available.load(std::memory_order_relaxed);
        // Input follows the focused Outfit tile even while its text is rebuilding.
        const bool native_drop = pressed(host, drop_action);
        const auto now = GetTickCount64();
        // Keep controller input scoped to the focused native Outfit tile.
        // Check both native menu bindings if the raw pad snapshot missed L3.
        const bool left_stick = upper || pressed(host, frontend_left_stick) ||
            pressed(host, game_menu_left_stick);
        const bool upper_press = (left_stick || (!has_hair && native_drop)) &&
            (!last_upper_press || now - last_upper_press >= input_debounce_ms);
        const auto hair_press = has_hair && (direct_hair || native_drop) &&
            (!last_hair_press || now - last_hair_press >= input_debounce_ms);
        const auto choice = wheel_choice(upper_press, lower, hair_press);
        if (choice == WheelChoice::Upper)
            last_upper_press = now;
        if (choice == WheelChoice::Hair)
            last_hair_press = now;
        return choice;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return WheelChoice::None;
    }
}

void clear_prompt() {
    __try {
        auto* object = panel.load(std::memory_order_relaxed);
        if (object && *reinterpret_cast<const uintptr_t*>(object) != panel_type.load(std::memory_order_relaxed))
            object = nullptr;
        clear_rows(object);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

bool pressed(vise::Host host, uint32_t action) {
    vise::NativeCall call;
    call.push_u32(0);
    call.push_u32(action);
    return host.invoke_native(vise::natives::PAD::IS_CONTROL_JUST_PRESSED, call) == VISE_OK &&
        call.return_u32() != 0;
}
}

bool start_outfit_wheel(vise::Host host, uintptr_t base) {
    image = base;
    if (!verified(notify_rva, 0x101B9B0B414465A1ull) ||
        !verified(make_text_rva, 0x88BFED0E7FA9E6FFull) ||
        !verified(pin_rva + 9, 0x39321222D5C672BBull) ||
        !verified(unpin_rva + 9, 0x595ED12C12BE4CB2ull))
        return false;
    std::array<uint8_t, 16> bytes{};
    if (!read_entry(notify_rva, bytes))
        return false;
    if (!standalone_hair_enabled())
        return false;
    hair_available = outfit_wheel_hair_available(base);
    return host.register_hook(notify_rva, &on_notify, &notify_stock, &notify_hook, bytes) == VISE_OK;
}

bool outfit_wheel_input(bool on_foot, bool alternate, bool keyboard) {
    if (!vise_handle_valid(notify_hook))
        return false;
    alternate_keys.store(alternate, std::memory_order_relaxed);
    keyboard_prompts.store(keyboard, std::memory_order_relaxed);
    const auto was_allowed = allowed.exchange(on_foot, std::memory_order_relaxed);
    if (!on_foot) {
        if (was_allowed)
            clear_prompt();
        return false;
    }
    if (!wheel_visible())
        return false;
    // Redressing can rebuild the prompts without moving focus. Reconcile from
    // the script tick as well as from the terminal panel notification.
    __try {
        auto* object = panel.load(std::memory_order_relaxed);
        if (object && *reinterpret_cast<const uintptr_t*>(object) == panel_type.load(std::memory_order_relaxed))
            fill(object);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return true;
}

WheelChoice outfit_wheel_choice(vise::Host host, bool can_change, bool upper, bool lower, bool direct_hair) {
    if (!can_change)
        return WheelChoice::None;
    return owned_choice(host, upper, lower, direct_hair);
}

void stop_outfit_wheel(vise::Host host) {
    allowed.store(false, std::memory_order_relaxed);
    if (vise_handle_valid(notify_hook)) {
        clear_prompt();
        host.unregister_hook(notify_hook);
        notify_hook = {};
    }
    panel.store(nullptr, std::memory_order_relaxed);
    panel_type = 0;
    alternate_keys.store(false, std::memory_order_relaxed);
    hair_available = false;
    stop_hair_preferences();
    last_upper_press = last_hair_press = 0;
}
}
