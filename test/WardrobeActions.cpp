#include "WardrobeOutfitAction.cpp"

#include <cstdio>
#include <map>
#include <vector>

namespace wardrobe {
OutfitPreviewScope::OutfitPreviewScope(vise::NativeHandle) {}
OutfitPreviewScope::~OutfitPreviewScope() {}
uint64_t player_outfit_apply_revision() noexcept { return 0; }
void set_wardrobe_keyboard_prompt(bool) {}
}

namespace {
using namespace wardrobe;
constexpr vise::NativeHandle ped{8, 1};
constexpr uint32_t context = 0x80000022;

struct Fixture {
    std::vector<uint64_t> worn;
    std::map<uint32_t, std::vector<uint64_t>> collections;
    uint32_t next_collection{1};
    unsigned commits{};
    uint64_t reject_pair{};
};

uint64_t catalog_item(uint32_t wanted) {
    for (const auto& entry : vise_menu::wardrobe_catalog::kWardrobeItems)
        if (entry.category_idx == wanted)
            return uint64_t{0x44E21C90} << 32 | entry.item_hash;
    std::abort();
}

vise_status_t VISE_CALL native(void* data, uint64_t hash, vise_native_ctx_v1* call) {
    auto& test = *static_cast<Fixture*>(data);
    const auto* arg = call->args;
    call->return_count = 1;
    auto& result = call->returns[0];
    result = 1;
    switch (hash) {
    case PERSCHAR::_GET_PERSCHAR_INDEX_FROM_PED_INDEX:
        result = 9;
        call->returns[1] = 4;
        call->return_count = 2;
        break;
    case PERSCHAR::_GET_PERSCHAR_INFO_HASH: result = lucia; break;
    case PERSCHAR::_GET_ACTIVE_PERSCHAR_OUTFIT_HASH: result = 7; break;
    case PERSCHAR::_SET_ACTIVE_PERSCHAR_OUTFIT_HASH: break;
    case MISC::_REQUEST_OUTFIT_COLLECTION:
        result = test.next_collection++;
        test.collections.emplace(static_cast<uint32_t>(result), std::vector<uint64_t>{});
        break;
    case MISC::_RELEASE_OUTFIT_COLLECTION:
        test.collections.erase(static_cast<uint32_t>(arg[0]));
        break;
    case MISC::_COPY_PED_OUTFIT_TO_COLLECTION:
        test.collections.at(static_cast<uint32_t>(arg[2])) = test.worn;
        break;
    case read_collection_item: {
        const auto& items = test.collections.at(static_cast<uint32_t>(arg[0]));
        result = arg[1] < items.size() ? items[static_cast<size_t>(arg[1])] : 0;
        break;
    }
    case MISC::_REMOVE_OUTFIT_COLLECTION_ITEMS_WITH_TAG: {
        const bool upper = arg[1] == upper_tags[0];
        const bool lower = arg[1] == lower_tags[0];
        auto& items = test.collections.at(static_cast<uint32_t>(arg[0]));
        const auto found = std::find_if(items.begin(), items.end(), [&](auto item) {
            return (upper && category(item) == 0) || (lower && category(item) == 10);
        });
        if (found != items.end())
            items.erase(found);
        else
            result = 0;
        break;
    }
    case MISC::_INSERT_OUTFIT_COLLECTION_ITEM:
        if (arg[1] == test.reject_pair)
            result = 0;
        else
            test.collections.at(static_cast<uint32_t>(arg[0])).push_back(arg[1]);
        break;
    case MISC::_REMOVE_OUTFIT_COLLECTION_ITEM: {
        auto& items = test.collections.at(static_cast<uint32_t>(arg[0]));
        result = std::erase(items, arg[1]) != 0;
        break;
    }
    case load_collection: break;
    case MISC::_HAS_OUTFIT_REQUEST_LOADED: break;
    case INVENTORY::_APPLY_INVENTORY_ITEM_TO_PED:
        test.worn = test.collections.at(action.collection);
        break;
    case MISC::_COPY_OUTFIT_COLLECTION_TO_PERSCHAR_OUTFIT:
        ++test.commits;
        break;
    default:
        std::fprintf(stderr, "Unhandled fixture native %llx\n", static_cast<unsigned long long>(hash));
        return VISE_ERR_NOT_SUPPORTED;
    }
    return VISE_OK;
}

void toggle(vise::Host host, Removal region) {
    begin(host, context, ped, region);
    if (!action.collection)
        return;
    action.request = {7, 4};
    finish(host, context, ped);
}

bool includes(const Fixture& test, uint64_t item) {
    return std::ranges::find(test.worn, item) != test.worn.end();
}

bool expect(bool ok, const char* message) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", message);
    return ok;
}
}

int main() {
    const auto shirt = catalog_item(0);
    const auto pants = catalog_item(10);
    const auto shoes = catalog_item(15);
    const auto glasses = catalog_item(20);
    const auto upper = body_layers[0].pair;
    const auto lower = body_layers[1].pair;
    const auto hair = body_layers[2].pair;
    Fixture state{{shirt, pants, shoes}};
    vise_host_api_v1 api{};
    api.size = sizeof(api);
    api.ctx = &state;
    api.invoke_native = native;
    vise::Host host(&api);

    bool ok = expect(outfit_key_actions(1, false) == left_thumb_click &&
                     outfit_key_actions(2, false) == right_thumb_click &&
                     outfit_key_actions(3, false) == (left_thumb_click | right_thumb_click),
                     "U and O select the same actions as L3 and R3");
    ok &= expect(outfit_key_actions(3, true) == 0 && outfit_key_actions(4, false) == 0,
                 "chords and navigation keys do not toggle clothing");
    ok &= expect(choose_keyboard_prompt(false, true, true) &&
                 !choose_keyboard_prompt(true, false, true) &&
                 choose_keyboard_prompt(true, false, false),
                 "physical keyboard activity wins over a translated pad and real pad activity switches back");

    toggle(host, Removal::Lower);
    ok &= expect(!includes(state, pants) && includes(state, lower) && includes(state, hair) &&
                 includes(state, shirt) && includes(state, shoes) && state.commits == 1,
                 "R3 takes off pants and stages both lower-body layers without changing upper clothing");
    toggle(host, Removal::Lower);
    ok &= expect(includes(state, pants) && !includes(state, lower) && !includes(state, hair) &&
                 includes(state, shirt) && state.commits == 2,
                 "second R3 restores the exact former pants and removes only owned layers");

    toggle(host, Removal::Upper);
    ok &= expect(!includes(state, shirt) && includes(state, upper) && includes(state, pants) &&
                 state.commits == 3, "L3 applies upper detail and leaves lower clothing alone");
    toggle(host, Removal::Upper);
    ok &= expect(includes(state, shirt) && !includes(state, upper) && state.commits == 4,
                 "second L3 restores the exact former shirt");

    const auto replacement_shirt = shirt ^ (uint64_t{1} << 32);
    outfit_guard = {};
    state = {{shirt, pants, shoes}};
    toggle(host, Removal::Upper);
    // Stock A equips a different top while the first top is still remembered.
    state.worn.push_back(replacement_shirt);
    toggle(host, Removal::Upper);
    toggle(host, Removal::Upper);
    ok &= expect(includes(state, replacement_shirt) && !includes(state, shirt) &&
                 includes(state, pants) && includes(state, shoes),
                 "L3 restores the latest removed top only after a stock top change");

    const auto other_hair_variant = hair ^ (uint64_t{1} << 32);
    outfit_guard = {};
    state = {{shirt, pants, shoes, other_hair_variant}};
    toggle(host, Removal::Lower);
    ok &= expect(includes(state, lower) && includes(state, other_hair_variant) && !includes(state, hair) &&
                 outfit_guard.owned_layers == lower_detail, "existing layer variant remains foreign");
    toggle(host, Removal::Lower);
    ok &= expect(includes(state, pants) && includes(state, other_hair_variant) && !includes(state, lower),
                 "restoring trousers preserves the pre-existing variant");

    outfit_guard = {};
    state = {{shirt, pants, shoes}};
    state.reject_pair = hair;
    toggle(host, Removal::Lower);
    ok &= expect(state.commits == 0 && includes(state, pants) && !includes(state, lower) &&
                 state.collections.empty(), "refused body layer leaves the original outfit intact");

    const auto cap = catalog_item(17);
    state = {{shirt, pants, shoes, cap}};
    toggle(host, Removal::Lower);
    OutfitItems changed{};
    for (auto item : {shirt, shoes, glasses})
        changed.items[changed.count++] = item;
    ok &= expect(changed_accessories_or_layer(changed) &&
                 needed_layers(changed, outfit_guard.owned_layers) == (lower_detail | lower_hair),
                 "stock accessory change can retain either missing lower layer");
    changed.items[changed.count++] = pants;
    ok &= expect(needed_layers(changed, outfit_guard.owned_layers) == 0,
                 "explicitly worn trousers suppress lower layers");

    return ok ? 0 : 1;
}
