#include "../standalone/WardrobeFooter.cpp"
#include "../standalone/WardrobeStandSession.h"

#include <cstdio>

namespace wardrobe {
namespace {
constexpr uint32_t first_context = 0x80000001u;
uint32_t active_context = first_context;
uint32_t raw_context = first_context;
uint32_t underwear_test_focus{};
bool underwear_test_enabled{};
std::array<uint8_t, 0x30> object_type{};
std::array<uint8_t, 0x100> object{};
std::array<bool, 3> notified{};
bool registration_owns_field = true;

const uint8_t* owner(const void*, uint8_t* managed) {
    *managed = registration_owns_field ? 1 : 0;
    return registration_owns_field ? object.data() : nullptr;
}

void finish_registration(uint32_t, const void*, const void*) { registration_owns_field = false; }
void record_notification(const void* field) {
    auto* const fields = object.data() + 8;
    notified[0] |= field == fields + 0x70;
    notified[1] |= field == fields + 0x71;
    notified[2] |= field == fields + 0x74;
}

bool expect(bool ok, const char* message) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", message);
    return ok;
}
}

uint32_t active_wardrobe_context(uintptr_t) {
    return active_context;
}

uint32_t native_wardrobe_context(uintptr_t) { return raw_context; }
uint32_t wardrobe_underwear_focus() { return underwear_test_focus; }
bool wardrobe_underwear_enabled() { return underwear_test_enabled; }

bool check_footer() {
    const auto* type = object_type.data();
    std::memcpy(object_type.data() + 0x18, &wardrobe_type, sizeof(wardrobe_type));
    std::memcpy(object.data(), &type, sizeof(type));
    resolve_owner = owner;
    register_original = finish_registration;
    notify_original = record_notification;
    label_ready = true;

    auto* fields = object.data() + 8;
    auto* label_field = fields + l3_offsets[2];

    observe_change(label_field);
    bool ok = expect(wardrobe_l3_footer_context() == 0 && fields[0x71] == 0,
                     "unregistered footer cannot enable the L3 toggle");

    fields[0x70] = 1; // An enabled placeholder has no stock action label.
    observe_registration(0x4CDEF57D, nullptr, label_field);
    ok &= expect(wardrobe_l3_footer_context() == 0,
                 "an individual field does not register the original footer");

    registration_owns_field = true;
    observe_registration(footer_registration_field, nullptr, fields + footer_registration_offset);
    ok &= expect(!registration_owns_field && wardrobe_l3_footer_context() == first_context &&
                     fields[0x71] == 1,
                 "the terminal native registration claims L3 before the field owner expires");
    ok &= expect(notified[0] && notified[1] && notified[2],
                 "the original notifier receives all three L3 fields");
    registration_owns_field = true;

    // The title can build the active UI object by copying the registered template.
    const auto template_object = object;
    auto registered_template = object;
    active_context = 0;
    observe_registration(footer_registration_field, nullptr, fields + footer_registration_offset);
    object = template_object;
    object[8 + 0x71] = 0;
    const uint32_t blank_label = 0;
    std::memcpy(fields + 0x74, &blank_label, sizeof(blank_label));
    registered_footer.store(registered_template.data() + 8, std::memory_order_release);
    registration_owns_field = true;
    active_context = first_context;
    notified = {};
    observe_change(fields + 0x20);
    ok &= expect(wardrobe_l3_footer_context() == first_context && fields[0x71] == 1,
                 "the active native UI copy can claim L3 after template registration");
    ok &= expect(notified[0] && notified[1] && notified[2],
                 "the original notifier receives all fields on the active UI copy");

    notified = {};
    set_wardrobe_keyboard_prompt(true);
    uint32_t layout_label{};
    std::memcpy(&layout_label, label_field, sizeof(layout_label));
    ok &= expect(layout_label == keyboard_label_hash && notified[2],
                 "keyboard activity refreshes the active original caption");
    set_wardrobe_keyboard_prompt(false);
    std::memcpy(&layout_label, label_field, sizeof(layout_label));
    ok &= expect(layout_label == l3_label_hash,
                 "controller activity restores the controller caption");

    const uint32_t native_label = 0x98765321;
    std::memcpy(fields + 0x74, &native_label, sizeof(native_label));
    fields[0x71] = 0; // The stock action is enabled one update before it is shown.
    observe_change(fields + 0x70);
    uint32_t label{};
    std::memcpy(&label, fields + 0x74, sizeof(label));
    ok &= expect(wardrobe_l3_footer_context() == 0 && label == native_label,
                 "enabled stock L3 keeps the input during the visibility transition");

    underwear_label_ready = true;
    active_context = 0; // A complete outfit does not open the individual garment preview.
    const uint32_t hidden_stock_caption = 0x30416F12;
    std::memcpy(fields + underwear_offsets[2], &hidden_stock_caption, sizeof(hidden_stock_caption));
    fields[underwear_offsets[0]] = fields[underwear_offsets[1]] = 0;
    underwear_test_focus = first_context;
    observe_change(label_field);
    uint32_t extra_label{};
    std::memcpy(&extra_label, fields + underwear_offsets[2], sizeof(extra_label));
    ok &= expect(wardrobe_underwear_footer_context() == first_context && extra_label == underwear_off_label,
                 "the underwear option can claim a hidden and disabled stock button with a cached caption");
    underwear_test_enabled = true;
    observe_change(label_field);
    std::memcpy(&extra_label, fields + underwear_offsets[2], sizeof(extra_label));
    ok &= expect(extra_label == underwear_on_label, "underwear extra action reflects its current setting");
    underwear_test_focus = 0;
    observe_change(label_field);
    std::memcpy(&extra_label, fields + underwear_offsets[2], sizeof(extra_label));
    ok &= expect(!fields[underwear_offsets[0]] && !fields[underwear_offsets[1]] &&
                 !wardrobe_underwear_footer_context() && extra_label == hidden_stock_caption,
                 "leaving underwear restores the hidden stock caption and releases the action");
    std::memcpy(fields + underwear_offsets[2], &native_label, sizeof(native_label));
    fields[underwear_offsets[0]] = 0;
    fields[underwear_offsets[1]] = 1;
    underwear_test_focus = first_context;
    observe_change(label_field);
    std::memcpy(&extra_label, fields + underwear_offsets[2], sizeof(extra_label));
    ok &= expect(extra_label == native_label && !wardrobe_underwear_footer_context(),
                 "an enabled stock extra action keeps priority before rendering");
    fields[underwear_offsets[0]] = 1;
    fields[underwear_offsets[1]] = 0;
    observe_change(label_field);
    std::memcpy(&extra_label, fields + underwear_offsets[2], sizeof(extra_label));
    ok &= expect(extra_label == native_label && !wardrobe_underwear_footer_context(),
                 "a visible stock extra action keeps priority while disabled");

    WardrobeStandSession stand;
    constexpr uint32_t mirror = 0xF5244559;
    stand.observe(WardrobeStandSession::opened, mirror, 1000);
    ok &= expect(!stand.engaged() && stand.context(first_context, 1100) == 0,
                 "the shared mirror UI never claims closet controls");
    stand.observe(WardrobeStandSession::opened, WardrobeStandSession::wardrobe, 1500);
    ok &= expect(stand.engaged() && stand.context(0, 1510) == 0 && stand.context(first_context, 1600) == first_context,
                 "the wardrobe stand claims the binding even without a garment preview");
    stand.observe(WardrobeStandSession::closed, WardrobeStandSession::wardrobe, 1700);
    ok &= expect(stand.context(first_context, 1710) == 0,
                 "the close event clears the claim even if the UI binding is still alive");
    stand.observe(WardrobeStandSession::opened, WardrobeStandSession::wardrobe, 1800);
    ok &= expect(stand.context(first_context, 1900) == first_context &&
                 stand.context(first_context + 1, 2000) == 0,
                 "a reused UI cannot inherit a different wardrobe session");

    active_context = raw_context = 0;
    observe_change(label_field);
    ok &= expect(wardrobe_underwear_footer_context() == 0, "a closed wardrobe cannot claim the underwear action");
    ok &= expect(wardrobe_l3_footer_context() == 0,
                 "closed wardrobe cannot claim L3");
    return ok;
}
}

int main() {
    return wardrobe::check_footer() ? 0 : 1;
}

namespace wardrobe { bool alternate_wardrobe_keys() { return false; } }
