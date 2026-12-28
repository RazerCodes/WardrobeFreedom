#include "WardrobeOutfitAction.cpp"

#include <cstdio>
#include <map>
#include <vector>

namespace wardrobe {
OutfitPreviewScope::OutfitPreviewScope(vise::NativeHandle) {}
OutfitPreviewScope::~OutfitPreviewScope() {}
uint64_t player_outfit_apply_revision() noexcept { return 0; }
PreviewRefresh refresh_closet_preview(vise::Host host, uint32_t context, vise::NativeHandle wearer, vise::NativeHandle appearance) {
    if (!context || preview_context != context || !preview_actor.valid() || preview_actor == wearer)
        return PreviewRefresh::Unavailable;
    return get(host, INVENTORY::_APPLY_INVENTORY_ITEM_TO_PED, {preview_actor.lo, preview_actor.hi, appearance.lo, appearance.hi, 0})
        ? PreviewRefresh::Applied : PreviewRefresh::Refused;
}
bool copy_closet_preview(vise::Host host, uint32_t context, vise::NativeHandle wearer, uint32_t collection) {
    return context && preview_context == context && preview_actor.valid() && preview_actor != wearer &&
        get(host, MISC::_COPY_PED_OUTFIT_TO_COLLECTION, {preview_actor.lo, preview_actor.hi, collection});
}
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
    uint32_t character{lucia};
    uint32_t slot{7};
    vise::NativeHandle player{8, 1};
    bool unreadable{};
    std::vector<uint64_t> displayed;
    bool preview_does_not_change{};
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
    case PERSCHAR::_GET_PERSCHAR_INFO_HASH: result = test.character; break;
    case PERSCHAR::_GET_ACTIVE_PERSCHAR_OUTFIT_HASH: result = test.slot; break;
    case PERSCHAR::_SET_ACTIVE_PERSCHAR_OUTFIT_HASH: break;
    case MISC::_REQUEST_OUTFIT_COLLECTION:
        result = test.next_collection++;
        test.collections.emplace(static_cast<uint32_t>(result), std::vector<uint64_t>{});
        break;
    case MISC::_RELEASE_OUTFIT_COLLECTION:
        test.collections.erase(static_cast<uint32_t>(arg[0]));
        break;
    case MISC::_COPY_PED_OUTFIT_TO_COLLECTION:
        if (test.unreadable)
            result = 0;
        else
            test.collections.at(static_cast<uint32_t>(arg[2])) =
                vise::NativeHandle{arg[0], arg[1]} == test.player ? test.worn : test.displayed;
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
    case PLAYER::PLAYER_PED_ID:
        result = test.player.lo;
        call->returns[1] = test.player.hi;
        call->return_count = 2;
        break;
    case load_collection: break;
    case MISC::_HAS_OUTFIT_REQUEST_LOADED: break;
    case MISC::_GET_APPEARANCE_OF_OUTFIT_COLLECTION:
        result = 7;
        call->returns[1] = 4;
        call->return_count = 2;
        break;
    case INVENTORY::_APPLY_INVENTORY_ITEM_TO_PED:
        if (vise::NativeHandle{arg[0], arg[1]} == test.player)
            test.worn = test.collections.at(action.collection);
        else if (pending_preview.collection && vise::NativeHandle{arg[0], arg[1]} == preview_actor && arg[2] == 7 && arg[3] == 4) {
            if (!test.preview_does_not_change)
                test.displayed = test.collections.at(pending_preview.collection);
        } else {
            return VISE_ERR_INVALID_ARG;
        }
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
    if (!preview_context)
        release_pending_preview(host);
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
    UnderwearPreference underwear_policy;
    const UnderwearPieces stock_pair{0x44E21C9000000001ull, 0x44E21C9000000002ull};
    underwear_policy.remember(stock_pair);
    ok &= expect(!underwear_policy.matches(lucia_underwear_slot, stock_pair),
                 "default underwear preference does not change stock clothes");
    underwear_policy.toggle();
    UnderwearPreference reloaded_underwear;
    reloaded_underwear.load(underwear_policy.serialize());
    ok &= expect(reloaded_underwear.matches(lucia_underwear_slot, stock_pair) &&
                 !reloaded_underwear.matches(lucia_underwear_preview, stock_pair) &&
                 !reloaded_underwear.matches(lucia_underwear_slot, {stock_pair.upper, 3}),
                 "the enabled preference requires the worn slot and both exact garment IDs");
    ok &= expect(wheel_choice(true, false) == WheelChoice::Upper &&
                 wheel_choice(false, true) == WheelChoice::Lower &&
                 wheel_choice(false, false) == WheelChoice::None &&
                 wheel_choice(true, true) == WheelChoice::None &&
                 wheel_choice(false, false, true) == WheelChoice::Hair &&
                 wheel_choice(true, false, true) == WheelChoice::None &&
                 wheel_choice(false, true, true) == WheelChoice::None,
                 "direct Outfit wheel actions are separate and simultaneous inputs do nothing");
    ok &= expect(choose_keyboard_prompt(false, true, true) &&
                 !choose_keyboard_prompt(true, false, true) &&
                 choose_keyboard_prompt(true, false, false),
                 "physical keyboard activity wins over a translated pad and real pad activity switches back");

    preview_context = context;
    preview_actor = {12, 1};
    toggle(host, Removal::Lower);
    ok &= expect(!includes(state, pants) && includes(state, lower) && includes(state, hair) &&
                 includes(state, shirt) && includes(state, shoes) && state.commits == 1,
                 "R3 takes off pants and stages both lower-body layers without changing upper clothing");
    ok &= expect(state.displayed == state.worn, "R3 applies the resulting collection to the closet preview immediately");
    toggle(host, Removal::Lower);
    ok &= expect(includes(state, pants) && !includes(state, lower) && !includes(state, hair) &&
                 includes(state, shirt) && state.commits == 2,
                 "second R3 restores the exact former pants and removes only owned layers");
    ok &= expect(state.displayed == state.worn, "R3 restores the closet preview without changing the selected row");

    toggle(host, Removal::Upper);
    ok &= expect(!includes(state, shirt) && includes(state, upper) && includes(state, pants) &&
                 state.commits == 3, "L3 applies upper detail and leaves lower clothing alone");
    toggle(host, Removal::Upper);
    ok &= expect(includes(state, shirt) && !includes(state, upper) && state.commits == 4,
                 "second L3 restores the exact former shirt");
    ok &= expect(state.displayed == state.worn, "L3 shows the restored outfit on the preview actor");
    preview_actor = {};
    toggle(host, Removal::Upper);
    ok &= expect(pending_preview.collection && state.displayed != state.worn,
                 "L3 retains its collection while the wardrobe is still creating its preview ped");
    preview_actor = {12, 1};
    tick_pending_preview(host, context, ped, pending_preview.check_at);
    ok &= expect(pending_preview.submitted && state.displayed == state.worn,
                 "L3 sends the loaded appearance to the late preview without a second input");
    tick_pending_preview(host, context, ped, pending_preview.check_at);
    ok &= expect(pending_preview.collection && pending_preview.verified,
                 "the changed pieces are read back on the preview before the streaming collection is released");
    preview_actor = {};
    toggle(host, Removal::Upper);
    ++preview_selection_revision;
    preview_actor = {12, 1};
    tick_pending_preview(host, context, ped, GetTickCount64());
    ok &= expect(!pending_preview.collection && state.displayed != state.worn,
                 "a new list selection prevents the old pending outfit from painting the preview");
    state.displayed = state.worn;
    state.preview_does_not_change = true;
    toggle(host, Removal::Upper);
    tick_pending_preview(host, context, ped, pending_preview.check_at);
    ok &= expect(pending_preview.submitted && !pending_preview.verified && state.displayed != state.worn,
                 "a native success without changed pieces does not count as a refreshed preview");
    release_pending_preview(host);
    preview_actor = {};
    preview_context = 0;

    const UnderwearPieces native_pair{0x44E21C9039D4343Aull, 0x44E21C9068B65F37ull};
    const OutfitItems native_clothes{{native_pair.lower, shoes, native_pair.upper}, 3};
    const OutfitItems covered_clothes{{native_pair.lower, shoes, native_pair.upper, shirt}, 4};
    ok &= expect(observed_underwear(native_clothes) == native_pair && !observed_underwear(covered_clothes),
                 "Lucia's original kits are recognised without shop catalog entries and are rejected under ordinary clothing");
    state = {{shirt, pants, shoes}};
    state.slot = lucia_underwear_preview;
    state.displayed = {native_pair.lower, shoes, native_pair.upper};
    preview_context = context;
    preview_actor = {12, 1};
    underwear.toggle();
    update_underwear_preview(host, context, ped, state.slot, true, false, 1'000);
    tick_pending_preview(host, context, ped, 1'000);
    tick_pending_preview(host, context, ped, 1'250);
    ok &= expect(pending_preview.verified && includes(state, shirt) && includes(state, pants) &&
                 std::ranges::find(state.displayed, native_pair.lower) == state.displayed.end(),
                 "an already enabled setting updates the preview without equipping or changing the player's outfit");
    underwear.toggle();
    update_underwear_preview(host, context, ped, state.slot, true, true, 1'300);
    tick_pending_preview(host, context, ped, 1'300);
    ok &= expect(std::ranges::find(state.displayed, native_pair.lower) != state.displayed.end() && includes(state, pants),
                 "turning off a preview-only change restores the original underwear in the preview");
    release_pending_preview(host);
    reset_underwear_session();
    state = {{native_pair.lower, shoes, native_pair.upper}};
    state.slot = lucia_underwear_slot;
    preview_context = context;
    preview_actor = {12, 1};
    if (stage_underwear(host, context, ped, state.slot, state.slot, native_clothes, native_pair, false)) {
        action.request = {7, 4};
        finish(host, context, ped);
    }
    ok &= expect(!includes(state, native_pair.lower) && !includes(state, native_pair.upper) && includes(state, shoes),
                 "the switch removes the two exact native kits and keeps unrelated items");
    tick_pending_preview(host, context, ped, pending_preview.check_at);
    const bool verified_before_stock = pending_preview.verified;
    state.displayed = {native_pair.lower, shoes, native_pair.upper};
    tick_pending_preview(host, context, ped, pending_preview.check_at);
    ok &= expect(verified_before_stock && pending_preview.reapplied && state.displayed == state.worn,
                 "a late stock equip refresh on the same row reapplies the underwear preview once");
    release_pending_preview(host);
    preview_context = 0;
    preview_actor = {};
    std::ranges::reverse(state.worn);
    OutfitItems reordered{};
    if (read_worn_outfit(host, ped, reordered) &&
        stage_underwear(host, 0, ped, state.slot, state.slot, reordered, {}, true)) {
        action.request = {7, 4};
        finish(host, 0, ped);
    }
    ok &= expect(includes(state, native_pair.lower) && includes(state, native_pair.upper) && includes(state, shoes),
                 "the switch restores the original pair after the engine changes item order");
    reset_underwear_session();
    underwear.remember(native_pair);
    underwear.toggle();
    previous_underwear_context = context;
    const auto now = GetTickCount64();
    tick_underwear(host, 0, ped, 0, false, now);
    if (action.collection) {
        action.request = {7, 4};
        finish(host, 0, ped);
    }
    ok &= expect(!includes(state, native_pair.lower) && !includes(state, native_pair.upper) && includes(state, shoes),
                 "a stock re-equip in the same slot is reapplied after closing even without a new build event");
    underwear.load({});
    reset_underwear_session();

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

    // A restart is a fresh in-memory store reading the same save payload.
    auto restart = [&] {
        const auto blob = removed_clothes.serialize();
        outfit_guard = {};
        next_recall = 0;
        removed_clothes = {};
        removed_clothes.load(blob);
    };
    auto recall = [&] { next_recall = 0; tick_recall(host, GetTickCount64()); };

    outfit_guard = {};
    state = {{shirt, pants, shoes}};
    toggle(host, Removal::Upper);
    toggle(host, Removal::Lower);
    const auto bare = state.worn;
    restart();
    toggle(host, Removal::Upper);
    ok &= expect(includes(state, shirt) && !includes(state, pants), "a toggle after a restart brings the exact top back");
    toggle(host, Removal::Lower);
    ok &= expect(includes(state, pants) && !includes(state, lower) && !includes(state, hair),
                 "the other region comes back as well and leaves no layers behind");

    // Put back on, not saved in the game, loaded again: bare once more.
    state.worn = bare;
    restart();
    recall();
    ok &= expect(outfit_guard.upper.count == 1 && outfit_guard.lower.count == 1 &&
                 outfit_guard.owned_layers == (upper_detail | lower_detail | lower_hair),
                 "loading an older save still knows the clothes and the layers");

    // The same without a restart: guard and ped stay, only the outfit is the older one again.
    toggle(host, Removal::Upper);
    ok &= expect(!outfit_guard.upper.count && outfit_guard.lower.count == 1, "one region restored, the other still open");
    state.worn = bare;
    toggle(host, Removal::Upper);
    ok &= expect(includes(state, shirt) && !includes(state, upper) && outfit_guard.lower.count == 1,
                 "an older save loaded in the same session gets its clothes back too");

    state.worn = {shirt, pants, shoes};
    restart();
    recall();
    ok &= expect(!outfit_guard.ped.valid() && state.worn.size() == 3, "worn clothes are never treated as removed");

    state.worn = {replacement_shirt, shoes};
    restart();
    recall();
    ok &= expect(!outfit_guard.upper.count && outfit_guard.lower.count == 1, "each region is checked on its own");

    state.worn = bare;
    state.slot = 9;
    restart();
    recall();
    ok &= expect(!outfit_guard.ped.valid(), "another outfit slot does not get these clothes");

    state.slot = 7;
    state.unreadable = true;
    recall();
    ok &= expect(!outfit_guard.ped.valid(), "an unreadable outfit is not accepted");
    state.unreadable = false;
    recall();
    ok &= expect(outfit_guard.upper.count == 1, "and the next pass tries again");

    state.character = jason;
    state.player = {12, 3};
    state.worn = {shoes};
    recall();
    ok &= expect(!outfit_guard.ped.valid(), "switching to Jason does not hand him Lucia's clothes");
    state.character = lucia;
    state.player = {16, 5};
    state.worn = bare;
    recall();
    ok &= expect(outfit_guard.ped == state.player && outfit_guard.upper.count == 1,
                 "switching back to Lucia finds hers under a new ped");

    // A new top is taken off: only that one may return, never both.
    outfit_guard = {};
    state.player = ped;
    state.worn = {replacement_shirt, shoes};
    toggle(host, Removal::Upper);
    restart();
    toggle(host, Removal::Upper);
    ok &= expect(includes(state, replacement_shirt) && !includes(state, shirt), "old and new clothes are not mixed");

    std::ostringstream broken;
    broken << "removed-clothes 1\nD058819F 7 0 1 zz\nD058819F 7 5 1 1\nD058819F 7 1 0 " << std::hex << pants << "\n";
    removed_clothes.load(broken.str());
    ok &= expect(!removed_clothes.find(lucia, 7, 0) && removed_clothes.find(lucia, 7, 1), "damaged lines are skipped");
    removed_clothes.load(std::string(4096, '\xff'));
    ok &= expect(removed_clothes.empty(), "foreign data is ignored");

    struct SaveFixture {
        uint64_t generation{1};
        int32_t present{0};
        std::string blob;
    } save;
    vise_gameui_api_v1 ui{};
    ui.ctx = &save;
    ui.save_data_get = [](void* ctx, const char*, uint64_t* generation, char* buffer,
                          uint32_t capacity, uint32_t* size, int32_t* present) -> vise_status_t {
        const auto& fixture = *static_cast<SaveFixture*>(ctx);
        if (fixture.blob.size() > capacity)
            return VISE_ERR_OUT_OF_MEMORY;
        *generation = fixture.generation;
        *present = fixture.present;
        *size = static_cast<uint32_t>(fixture.blob.size());
        std::memcpy(buffer, fixture.blob.data(), *size);
        return VISE_OK;
    };
    ui.save_data_set = [](void* ctx, const char*, uint64_t generation, const char* data,
                          uint32_t size) -> vise_status_t {
        auto& fixture = *static_cast<SaveFixture*>(ctx);
        if (fixture.generation != generation || fixture.present < 0)
            return VISE_ERR_NOT_FOUND;
        fixture.blob.assign(data, size);
        return VISE_OK;
    };

    OutfitSave scoped;
    RemovedClothes clothes;
    ok &= expect(scoped.poll(ui, clothes), "slot A is recognized");
    clothes.remember({lucia, 7, 0, 0, {shirt}});
    scoped.publish(ui, clothes);
    const auto slot_a = save.blob;
    save = {2, 0, {}};
    ok &= expect(scoped.poll(ui, clothes) && clothes.empty(), "slot B cannot see clothing from slot A");
    clothes.remember({lucia, 7, 0, 0, {replacement_shirt}});
    scoped.publish(ui, clothes);
    const auto slot_b = save.blob;
    save = {3, 1, slot_a};
    ok &= expect(scoped.poll(ui, clothes) && clothes.find(lucia, 7, 0) &&
                 clothes.find(lucia, 7, 0)->items[0] == shirt, "loading slot A brings back only its shirt");
    save = {4, 1, slot_b};
    ok &= expect(scoped.poll(ui, clothes) && clothes.find(lucia, 7, 0) &&
                 clothes.find(lucia, 7, 0)->items[0] == replacement_shirt, "loading slot B brings back only its shirt");
    save = {5, -1, {}};
    ok &= expect(scoped.poll(ui, clothes) && clothes.empty(), "an unread payload cannot borrow clothing");
    clothes.remember({lucia, 7, 1, 0, {pants}});
    scoped.publish(ui, clothes);
    ok &= expect(save.blob.empty(), "an unread payload cannot overwrite a save");

    RemovedClothes crowded;
    for (uint32_t slot = 1; slot <= 32; ++slot)
        crowded.remember({lucia, slot, 0, 0, std::vector<uint64_t>(128, 0xffffffffffffffffull)});
    const auto compact = crowded.serialize();
    crowded.load(compact);
    const auto newest = crowded.find(lucia, 32, 0);
    ok &= expect(compact.size() <= RemovedClothes::capacity && newest && newest->items.size() == 128 &&
                 !crowded.find(lucia, 1, 0), "the VISE limit evicts whole old outfits and keeps the newest");

    begin(host, 0, ped, Removal::Upper);
    ok &= expect(action.collection && action_context_matches(0), "the change also runs without an open wardrobe");
    action.request = {7, 4};
    finish(host, 0, ped);
    ok &= expect(!action.collection && !includes(state, replacement_shirt), "and is applied there");

    state = {{shirt, pants, shoes}};
    outfit_guard = {};
    pending_restore = {};
    removed_clothes = {};
    const auto loose_hair = catalog_item(31);
    const auto tied_hair = (uint64_t{0xC9DA2588} << 32) | item_id(loose_hair);
    state.worn.push_back(loose_hair);
    toggle(host, Removal::Upper);
    ok &= expect(!includes(state, shirt) && includes(state, pants), "upper toggle removes only the top");
    hair_redress = {ped, lucia, state.slot, item_id(loose_hair), GetTickCount64()};
    ++state.slot;  // the title redressed the same clothes in a different runtime outfit record
    std::ranges::replace(state.worn, loose_hair, tied_hair);
    settle_wheel_hair(host, ped, GetTickCount64());
    ok &= expect(outfit_guard.outfit == state.slot && outfit_guard.upper.count == 1 &&
                 removed_clothes.find(lucia, state.slot, 0), "hair-only redress carries the exact removed top");
    begin_restore(host, ped);
    toggle(host, Removal::Upper);
    ok &= expect(includes(state, shirt) && includes(state, pants) && includes(state, tied_hair),
                 "restoring the top after a hairstyle change keeps the new hair and trousers");

    grooming::preferences = {};
    grooming::preferences.remember(false, 0);
    const auto grooming_payload = grooming::preferences.serialize();
    grooming::preferences = {};
    grooming::preferences.load(grooming_payload);
    ok &= expect(grooming::preferences.get(false) == 0 && !grooming::preferences.get(true),
                 "smooth survives a save round-trip and remains character-specific");

    state = {{shirt, pants, shoes, hair}};
    outfit_guard = {};
    removed_clothes = {};
    toggle(host, Removal::Lower);
    ok &= expect(!includes(state, pants) && !includes(state, hair) && includes(state, lower) &&
                 includes(state, shirt), "lower toggle uses saved smooth instead of the default layer");
    toggle(host, Removal::Lower);
    ok &= expect(includes(state, pants) && !includes(state, hair),
                 "the removed default layer is never remembered as clothing");
    const auto styled = (grooming::family << 32) | grooming::choices[4].item;
    grooming::preferences.remember(false, item_id(styled));
    toggle(host, Removal::Lower);
    ok &= expect(includes(state, styled) && !includes(state, hair) && !includes(state, pants),
                 "the selected variant takes the place of the default");
    toggle(host, Removal::Lower);
    ok &= expect(includes(state, pants) && !includes(state, styled),
                 "putting trousers back removes the mod-owned alternate layer");

    HairPreferences hair_choices;
    const HairPreferences::Choice lucia_hair{12, 24, 36};
    const HairPreferences::Choice jason_hair{12, 36, 36};
    hair_choices.remember(false, lucia_hair);
    hair_choices.remember(true, jason_hair);
    HairPreferences reloaded_hair;
    reloaded_hair.load(hair_choices.serialize());
    ok &= expect(reloaded_hair.get(false, 12) == lucia_hair &&
                 reloaded_hair.get(true, 12) == jason_hair &&
                 !reloaded_hair.get(false, 13).item, "hair state round-trips separately and only matches the same hairstyle");
    reloaded_hair.load({});
    ok &= expect(reloaded_hair.empty(), "another save without a hair preference does not inherit one");

    return ok ? 0 : 1;
}

namespace wardrobe { bool alternate_wardrobe_keys() { return false; } }

namespace wardrobe {
uint32_t toggle_outfit_wheel_hair(vise::Host) { return 0; }
void sync_hair_preferences(const vise_gameui_api_v1&) {}
bool saved_hair_restore_due(vise::NativeHandle, uint64_t) { return false; }
uint32_t restore_saved_hair(vise::Host, uint64_t) { return 0; }
bool outfit_wheel_input(bool, bool, bool) { return false; }
WheelChoice outfit_wheel_choice(vise::Host, bool, bool, bool, bool) { return WheelChoice::None; }
}

namespace wardrobe { uint32_t wardrobe_underwear_footer_context() { return 0; } }
