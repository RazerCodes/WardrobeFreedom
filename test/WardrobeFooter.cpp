#include "../standalone/WardrobeFooter.cpp"

#include <cstdio>

namespace wardrobe {
namespace {
constexpr uint32_t first_context = 0x80000001u;
uint32_t active_context = first_context;
std::array<uint8_t, 0x30> object_type{};
std::array<uint8_t, 0x100> object{};
std::array<bool, 3> notified{};

const uint8_t* owner(const void*, uint8_t* managed) {
    *managed = 1;
    return object.data();
}

void ignore_registration(uint32_t, const void*, const void*) {}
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

bool check_footer() {
    const auto* type = object_type.data();
    std::memcpy(object_type.data() + 0x18, &wardrobe_type, sizeof(wardrobe_type));
    std::memcpy(object.data(), &type, sizeof(type));
    resolve_owner = owner;
    register_original = ignore_registration;
    notify_original = record_notification;
    label_ready = true;

    auto* fields = object.data() + 8;
    auto* last = fields + last_observed_offset;

    observe_change(last);
    bool ok = expect(wardrobe_l3_footer_context() == 0 && fields[0x71] == 0,
                     "unregistered footer cannot enable the L3 toggle");

    observe_registration(last_observed_field, nullptr, last);
    ok &= expect(wardrobe_l3_footer_context() == first_context && fields[0x71] == 1,
                 "registered footer claims L3 for the current page");
    ok &= expect(notified[0] && notified[1] && notified[2],
                 "initial registration publishes all three modified footer fields");

    const uint32_t native_label = 0x98765321;
    std::memcpy(fields + 0x74, &native_label, sizeof(native_label));
    fields[0x71] = 0; // The stock action is enabled one update before it is shown.
    observe_change(fields + 0x70);
    uint32_t label{};
    std::memcpy(&label, fields + 0x74, sizeof(label));
    ok &= expect(wardrobe_l3_footer_context() == 0 && label == native_label,
                 "enabled stock L3 keeps the input during the visibility transition");

    active_context = 0;
    observe_change(last);
    ok &= expect(wardrobe_l3_footer_context() == 0,
                 "closed wardrobe cannot claim L3");
    return ok;
}
}

int main() {
    return wardrobe::check_footer() ? 0 : 1;
}
