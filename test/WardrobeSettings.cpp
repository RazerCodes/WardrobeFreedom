#include "../standalone/WardrobeSettings.cpp"

#include <cstdio>
#include <vector>

namespace wardrobe {
namespace {
std::filesystem::path fixture;
std::vector<std::string> tabs;
std::vector<vise_gameui_settings_row_desc_v1> descriptors;
std::array<int32_t, count + 1> pending{};
std::bitset<count + 1> changed{};
bool registered{};
bool opened{};

vise_status_t VISE_CALL create(void*, const char*, uint32_t* id) {
    tabs.clear();
    descriptors.clear();
    *id = 1;
    return VISE_OK;
}
vise_status_t VISE_CALL destroy(void*, uint32_t) { return VISE_OK; }
vise_status_t VISE_CALL add_tab(void*, uint32_t, const char* label, uint32_t* id) {
    tabs.emplace_back(label);
    *id = static_cast<uint32_t>(tabs.size());
    return VISE_OK;
}
vise_status_t VISE_CALL add_section(void*, uint32_t tab, const char*, uint32_t* id) {
    *id = tab;
    return VISE_OK;
}
vise_status_t VISE_CALL add_row(void*, uint32_t, const vise_gameui_settings_row_desc_v1* row, uint32_t* id) {
    descriptors.push_back(*row);
    *id = static_cast<uint32_t>(descriptors.size());
    return VISE_OK;
}
vise_status_t VISE_CALL row_set(void*, uint32_t, int32_t) { return VISE_OK; }
vise_status_t VISE_CALL row_poll(void*, uint32_t id, int32_t* value, float*, int32_t* updated) {
    if (!id || id > pending.size())
        return VISE_ERR_INVALID_ARG;
    *value = pending[id - 1];
    *updated = changed[id - 1];
    changed.reset(id - 1);
    return VISE_OK;
}
vise_status_t VISE_CALL page_open(void*, uint32_t) {
    opened = true;
    return VISE_OK;
}
vise_status_t VISE_CALL add_entry(void*, const vise_pause_entry_desc_v1* desc, vise_handle_t* handle) {
    registered = desc && desc->on_select && (desc->flags & VISE_PAUSE_ENTRY_FLAG_TOP_LEVEL);
    *handle = {1, 1};
    return VISE_OK;
}
vise_status_t VISE_CALL remove_entry(void*, vise_handle_t) { return VISE_OK; }

bool expect(bool ok, const char* message) {
    std::printf("%s %s%c", ok ? "PASS" : "FAIL", message, 10);
    return ok;
}
} // namespace

std::filesystem::path wardrobe_config_path() { return fixture; }

bool check_settings(const std::filesystem::path& path) {
    fixture = std::filesystem::absolute(path);
    const auto translations = fixture.parent_path() / L"WardrobeFreedom" / L"Translations";
    std::filesystem::create_directories(translations);
    std::ofstream(translations / L"fr.lang") << "\xEF\xBB\xBF" << "language.name=Français\ntab.controls=Commandes\n";
    std::ofstream(translations / L"bad.lang") << "language.name=Invalid\nnot a key-value line\n";
    WritePrivateProfileStringW(L"General", L"Language", L"de", fixture.c_str());
    WritePrivateProfileStringW(L"Wardrobe", L"AlternateKeys", L"1", fixture.c_str());
    WritePrivateProfileStringW(L"SavedOutfits", L"Limit", L"25", fixture.c_str());
    WritePrivateProfileStringW(L"TrunkOutfits", L"Limit", L"10", fixture.c_str());
    WritePrivateProfileStringW(L"LuciaBodyShape", L"Size", L"42", fixture.c_str());
    WritePrivateProfileStringW(L"Shower", L"Camera", L"1", fixture.c_str());
    load();

    ui.settings_page_create = create;
    ui.settings_page_destroy = destroy;
    ui.settings_page_tab_add = add_tab;
    ui.settings_page_section_add = add_section;
    ui.settings_page_row_add = add_row;
    ui.settings_page_row_set_int = row_set;
    ui.settings_page_row_poll = row_poll;
    ui.settings_page_open = page_open;

    vise_host_api_v1 api{};
    api.size = sizeof(api);
    api.register_pause_entry = add_entry;
    api.unregister_pause_entry = remove_entry;
    install_page(vise::Host(&api), true);

    bool ok = expect(registered && tabs.size() == 5 && descriptors.size() == count + 1,
                     "Wardrobe Freedom registers one native entry with all settings and the language selector");
    if (descriptors.size() != count + 1)
        return false;
    ok &= expect(languages.size() == 3 && descriptors[count].option_count == 3 && tabs.front() == "Steuerung",
                 "the loader discovers a UTF-8 translation and ignores malformed files");
    ok &= expect(alternate_wardrobe_keys() &&
                 descriptors[wardrobe_slots].int_value == 25 &&
                 descriptors[bust_size].int_value == 42 &&
                 descriptors[trunk_slots].int_min == 5 && descriptors[trunk_slots].int_max == 200,
                 "native controls reuse saved values and supported limits");
    ok &= expect(open_page(nullptr, {}) == 0 && opened, "pause entry opens the native Wardrobe Freedom page");
    pending[key_layout] = 0;
    pending[trunk_slots] = 12;
    pending[bust_enabled] = 1;
    pending[bust_size] = 80;
    pending[shower_camera] = 0;
    for (const auto i : {key_layout, trunk_slots, bust_enabled, bust_size, shower_camera})
        changed.set(i);
    poll_page();
    save(true);
    ok &= expect(!alternate_wardrobe_keys() && lucia_bust_settings().enabled && lucia_bust_settings().size == 80,
                 "layout and body shape change in memory without a restart");
    ok &= expect(GetPrivateProfileIntW(L"TrunkOutfits", L"Limit", 0, fixture.c_str()) == 12 &&
                 GetPrivateProfileIntW(L"Shower", L"Camera", 1, fixture.c_str()) == 0 &&
                 GetPrivateProfileIntW(L"SavedOutfits", L"Limit", 0, fixture.c_str()) == 25 &&
                 GetPrivateProfileIntW(L"LuciaBodyShape", L"Size", 0, fixture.c_str()) == 80,
                 "changes persist to the original INI keys without replacing untouched settings");
    pending[count] = 2;
    changed.set(count);
    poll_page();
    save(true);
    wchar_t saved_language[16]{};
    GetPrivateProfileStringW(L"General", L"Language", L"", saved_language, 16, fixture.c_str());
    ok &= expect(std::wstring_view(saved_language) == L"fr" &&
                 std::string_view(text(TextId::tab_controls)) == "Commandes" &&
                 std::string_view(text(TextId::grooming_smooth)) == "Smooth" &&
                 open_page(nullptr, {}) == 0 && tabs.front() == "Commandes",
                 "switching persists the language ID, falls back to English and rebuilds the next settings view");
    destroy_page();
    return ok;
}
} // namespace wardrobe

int main(int argc, char** argv) {
    return argc == 2 && wardrobe::check_settings(argv[1]) ? 0 : 1;
}
