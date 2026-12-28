#include "WardrobeSettings.h"
#include "WardrobeBodyShape.h"
#include "WardrobeDataFolder.h"
#include "WardrobeGameUi.h"
#include "WardrobeLocale.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bitset>
#include <mutex>

namespace wardrobe {
namespace {
enum Setting : size_t { key_layout, wardrobe_slots, trunk_slots, bust_enabled, bust_size, bust_fullness, shower_camera, count };

struct SettingRow {
    TextId tab;
    TextId section;
    TextId label;
    TextId help;
    const wchar_t* ini_section;
    const wchar_t* ini_key;
    int32_t initial;
    int32_t minimum;
    int32_t maximum;
};

constexpr std::array<SettingRow, count> schema{{
    {TextId::tab_controls, TextId::section_clothing, TextId::alternate, TextId::alternate_help,
        L"Wardrobe", L"AlternateKeys", 0, 0, 1},
    {TextId::tab_outfits, TextId::section_slots, TextId::wardrobe_limit, TextId::wardrobe_help,
        L"SavedOutfits", L"Limit", 20, 10, 31},
    {TextId::tab_outfits, TextId::section_slots, TextId::trunk_limit, TextId::trunk_help,
        L"TrunkOutfits", L"Limit", 10, 5, 200},
    {TextId::tab_body, TextId::lucia, TextId::bust_enable, TextId::bust_help,
        L"LuciaBodyShape", L"Enabled", 0, 0, 1},
    {TextId::tab_body, TextId::lucia, TextId::bust_size, TextId::bust_size_help,
        L"LuciaBodyShape", L"Size", 65, 0, 100},
    {TextId::tab_body, TextId::lucia, TextId::bust_fullness, TextId::bust_fullness_help,
        L"LuciaBodyShape", L"Fullness", 0, 0, 100},
    {TextId::tab_shower, TextId::section_camera, TextId::orbit, TextId::orbit_help,
        L"Shower", L"Camera", 1, 0, 1},
}};

std::array<int32_t, count> values{};
std::bitset<count> dirty{};
std::atomic<bool> alternate{};
std::mutex settings_mutex;
std::filesystem::path ini;
bool loaded{};
bool reported{};
bool language_dirty{};
ULONGLONG next_save{};

vise_gameui_api_v1 ui{};
uint32_t legacy_section{}, legacy_row{};

void load() {
    ini = wardrobe_config_path();
    languages.discover(ini.parent_path() / L"WardrobeFreedom" / L"Translations");
    wchar_t language[32]{};
    GetPrivateProfileStringW(L"General", L"Language", L"", language, 32, ini.c_str());
    languages.restore(language);
    for (size_t i = 0; i < schema.size(); ++i) {
        const auto& row = schema[i];
        const auto value = static_cast<int32_t>(
            GetPrivateProfileIntW(row.ini_section, row.ini_key, row.initial, ini.c_str()));
        values[i] = std::clamp(value, row.minimum, row.maximum);
    }
    alternate.store(values[key_layout] != 0, std::memory_order_relaxed);
    loaded = true;
}

void store(size_t index, int32_t value) {
    value = std::clamp(value, schema[index].minimum, schema[index].maximum);
    if (values[index] == value)
        return;
    values[index] = value;
    dirty.set(index);
    if (index == key_layout)
        alternate.store(value != 0, std::memory_order_relaxed);
}

void save(bool closing = false) {
    const auto now = GetTickCount64();
    if ((dirty.none() && !language_dirty) || (!closing && now < next_save))
        return;
    for (size_t i = 0; i < schema.size(); ++i) {
        if (!dirty[i])
            continue;
        const auto text = std::to_wstring(values[i]);
        if (WritePrivateProfileStringW(schema[i].ini_section, schema[i].ini_key, text.c_str(), ini.c_str()))
            dirty.reset(i);
    }
    if (language_dirty && WritePrivateProfileStringW(L"General", L"Language", languages.code(), ini.c_str()))
        language_dirty = false;
    next_save = now + (dirty.any() || language_dirty ? 2'000 : 250);
}

void poll_legacy(vise::Host host) {
    if (!ui.settings_section_add || !ui.settings_section_remove ||
        !ui.settings_row_add_ex || !ui.settings_row_poll || reported)
        return;
    if (!legacy_section) {
        const auto result = ui.settings_section_add(ui.ctx, "Wardrobe Freedom", &legacy_section);
        if (result != VISE_OK) {
            reported = result != VISE_ERR_UNAVAILABLE;
            return;
        }
    }
    if (!legacy_row) {
        const auto result = ui.settings_row_add_ex(ui.ctx, legacy_section,
            text(TextId::legacy_keys), 0, values[key_layout], &legacy_row);
        if (result == VISE_OK)
            host.log(VISE_LOG_INFO, "Wardrobe Freedom: legacy key layout switch registered");
        else
            reported = result != VISE_ERR_UNAVAILABLE;
        return;
    }
    int32_t value{}, changed{};
    const auto result = ui.settings_row_poll(ui.ctx, legacy_row, &value, &changed);
    if (result == VISE_OK && changed)
        store(key_layout, value);
    else if (result == VISE_ERR_NOT_FOUND)
        reported = true;
}

#if defined(WARDROBE_NATIVE_SETTINGS)
vise::Host page_host{nullptr};
vise_handle_t entry{};
uint32_t page{};
std::array<uint32_t, count> rows{};
uint32_t language_row{};
size_t page_language{};
bool page_owns_extensions{};
ULONGLONG retry_page_at{};
bool page_reported{};

void poll_page() {
    for (size_t i = 0; i < rows.size(); ++i) {
        if (!rows[i])
            continue;
        int32_t value{}, changed{};
        if (ui.settings_page_row_poll(ui.ctx, rows[i], &value, nullptr, &changed) == VISE_OK && changed)
            store(i, value);
    }
    int32_t value{}, changed{};
    if (language_row && ui.settings_page_row_poll(ui.ctx, language_row, &value, nullptr, &changed) == VISE_OK &&
        changed && value >= 0 && languages.select(static_cast<size_t>(value)))
        language_dirty = true;
}

int32_t VISE_CALL open_page(void*, vise_handle_t);

void destroy_page(bool keep_entry = false) {
    if (!keep_entry && vise_handle_valid(entry)) {
        page_host.unregister_pause_entry(entry);
        entry = {};
    }
    if (page)
        ui.settings_page_destroy(ui.ctx, page);
    page = 0;
    language_row = 0;
    rows = {};
}

bool native_page_available() {
    return ui.size >= offsetof(vise_gameui_api_v1, settings_page_open) + sizeof(ui.settings_page_open) &&
        ui.settings_page_create && ui.settings_page_destroy && ui.settings_page_tab_add &&
        ui.settings_page_section_add && ui.settings_page_row_add && ui.settings_page_row_poll &&
        ui.settings_page_row_set_int && ui.settings_page_open;
}

void install_page(vise::Host host, bool owns_extensions) {
    const auto now = GetTickCount64();
    if (now < retry_page_at)
        return;
    retry_page_at = now + 250;
    page_host = host;
    page_owns_extensions = owns_extensions;
    auto status = ui.settings_page_create(ui.ctx, "Wardrobe Freedom", &page);
    uint32_t tab{}, group{};
    auto previous_tab = TextId::count;
    for (size_t i = 0; status == VISE_OK && i < schema.size(); ++i) {
        if (!owns_extensions && i != key_layout)
            continue;
        const auto& row = schema[i];
        if (previous_tab != row.tab) {
            status = ui.settings_page_tab_add(ui.ctx, page, text(row.tab), &tab);
            if (status == VISE_OK)
                status = ui.settings_page_section_add(ui.ctx, tab, text(row.section), &group);
            previous_tab = row.tab;
        }
        if (status != VISE_OK)
            break;
        vise_gameui_settings_row_desc_v1 descriptor{};
        descriptor.size = sizeof(descriptor);
        descriptor.kind = row.maximum == 1 ? VISE_SETTINGS_ROW_BOOL : VISE_SETTINGS_ROW_INT;
        descriptor.label = text(row.label);
        descriptor.help = text(row.help);
        descriptor.int_value = values[i];
        descriptor.int_min = row.minimum;
        descriptor.int_max = row.maximum;
        descriptor.int_step = 1;
        descriptor.int_default = row.initial;
        status = ui.settings_page_row_add(ui.ctx, group, &descriptor, &rows[i]);
    }
    if (status == VISE_OK)
        status = ui.settings_page_tab_add(ui.ctx, page, text(TextId::tab_general), &tab);
    if (status == VISE_OK)
        status = ui.settings_page_section_add(ui.ctx, tab, text(TextId::section_language), &group);
    if (status == VISE_OK) {
        std::vector<const char*> names;
        for (size_t i = 0; i < languages.size(); ++i)
            names.push_back(languages.name(i));
        vise_gameui_settings_row_desc_v1 descriptor{};
        descriptor.size = sizeof(descriptor);
        descriptor.kind = VISE_SETTINGS_ROW_LIST;
        descriptor.label = text(TextId::language);
        descriptor.help = text(TextId::language_help);
        descriptor.int_value = descriptor.int_default = static_cast<int32_t>(languages.index());
        descriptor.options = names.data();
        descriptor.option_count = static_cast<uint32_t>(names.size());
        status = ui.settings_page_row_add(ui.ctx, group, &descriptor, &language_row);
    }
    if (status == VISE_OK && !vise_handle_valid(entry)) {
        vise_pause_entry_desc_v1 descriptor{};
        descriptor.size = sizeof(descriptor);
        descriptor.flags = VISE_PAUSE_ENTRY_FLAG_TOP_LEVEL;
        descriptor.label = vise::view(std::string_view{"Wardrobe Freedom"});
        descriptor.on_select = open_page;
        status = host.register_pause_entry(&descriptor, &entry);
    }
    if (status != VISE_OK) {
        destroy_page(vise_handle_valid(entry));
        if (status != VISE_ERR_UNAVAILABLE && !page_reported) {
            page_reported = true;
            host.log(VISE_LOG_WARN, "Wardrobe Freedom: native Settings page could not be registered");
        }
    } else {
        page_language = languages.index();
        host.log(VISE_LOG_INFO, "Wardrobe Freedom: native Settings page registered");
    }
}

int32_t VISE_CALL open_page(void*, vise_handle_t) {
    const std::unique_lock lock(settings_mutex, std::try_to_lock);
    if (!lock)
        return 1;
    if (page)
        poll_page();
    if (page && page_language != languages.index()) {
        destroy_page(true);
        retry_page_at = 0;
    }
    if (!page)
        install_page(page_host, page_owns_extensions);
    if (!page)
        return 1;
    for (size_t i = 0; i < rows.size(); ++i)
        if (rows[i])
            ui.settings_page_row_set_int(ui.ctx, rows[i], values[i]);
    return ui.settings_page_open(ui.ctx, page) == VISE_OK ? 0 : 1;
}
#endif
} // namespace

void initialize_wardrobe_settings() {
    const std::lock_guard lock(settings_mutex);
    if (!loaded)
        load();
}

bool alternate_wardrobe_keys() {
    return alternate.load(std::memory_order_relaxed);
}

LuciaBustOptions lucia_bust_settings() {
    const std::lock_guard lock(settings_mutex);
    return {values[bust_enabled] != 0, unsigned(values[bust_size]), unsigned(values[bust_fullness])};
}

void tick_wardrobe_settings(vise::Host host, bool owns_extensions) {
    const std::lock_guard lock(settings_mutex);
    if (!loaded)
        load();
    if (!ui.ctx && !query_game_ui(ui))
        return;
#if defined(WARDROBE_NATIVE_SETTINGS)
    if (native_page_available()) {
        if (page)
            poll_page();
        else
            install_page(host, owns_extensions);
    } else
#else
    (void)owns_extensions;
#endif
    {
        poll_legacy(host);
    }
    save();
}

void stop_wardrobe_settings() {
    const std::lock_guard lock(settings_mutex);
#if defined(WARDROBE_NATIVE_SETTINGS)
    if (page)
        poll_page();
    destroy_page();
    retry_page_at = 0;
    page_reported = false;
#endif
    save(true);
    if (legacy_section && ui.settings_section_remove)
        ui.settings_section_remove(ui.ctx, legacy_section);
    legacy_section = legacy_row = 0;
    reported = loaded = false;
    alternate.store(false, std::memory_order_relaxed);
    dirty.reset();
    language_dirty = false;
    next_save = 0;
    ui = {};
}
}
