#include "WardrobeMirror.h"
#include "WardrobeDataFolder.h"
#include "WardrobeMemory.h"
#include "WardrobeMirrorSites.h"

#include <windows.h>
#include <vise_game.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace wardrobe {
namespace {
using Address = uintptr_t;
using Id = uint32_t;
using namespace vise::natives;
constexpr Address shop_root_slot = 0xABB8E50;
constexpr Address price_root_slot = 0xABB9AA8;
constexpr Id salon_tariff = 0xC96FEC6B;
constexpr Id mirror_tariff = 0x3B79583B;
constexpr Id cash = 0x7C407083;
constexpr Id lucia = 0xD058819F;
constexpr Id jason = 0x072B3FF4;

struct ListHeader {
    Address elements{};
    uint16_t count{}, capacity{};
    uint32_t padding{};
};
struct ShopRow { Id item{}, flags{}; std::array<uint32_t, 4> metadata{}; };
struct PageIndex { Id item{}, page{}; };
struct Currency { Id kind{}; uint32_t amount{}; };
struct Tariff {
    Id kind{};
    std::array<uint32_t, 3> before{};
    ListHeader payment;
    std::array<uint32_t, 4> after{};
};
static_assert(sizeof(ListHeader) == 16 && sizeof(ShopRow) == 24);
static_assert(sizeof(PageIndex) == 8 && sizeof(Tariff) == 48);

struct Style { Id character, item, menu, page; bool magazine; };
std::vector<Style> styles;

class MirrorPurchases {
public:
    static constexpr uint32_t capacity = 4096;

    void load(std::string_view blob) {
        owned.clear();
        changed = false;
        std::istringstream input{std::string(blob)};
        unsigned version{};
        if (!(input >> version) || version != 1)
            return;
        Id character{}, item{};
        while (input >> std::hex >> character >> item) {
            if (item && (character == lucia || character == jason))
                owned.emplace(character, item);
        }
    }

    bool contains(Id character, Id item) const { return owned.contains({character, item}); }
    void add(Id character, Id item) { changed |= owned.emplace(character, item).second; }
    bool dirty() const { return changed; }
    void saved() { changed = false; }

    std::string serialize() const {
        std::ostringstream result;
        result << '1' << std::hex;
        for (const auto& [character, item] : owned)
            result << '\n' << character << ' ' << item;
        return result.str();
    }

private:
    std::set<std::pair<Id, Id>> owned;
    bool changed{};
};

MirrorPurchases purchases;
OutfitSave save{"WardrobeFreedom.MirrorStyles"};
vise_gameui_api_v1 ui{};
Address game{};
uint64_t next_tick{};
size_t inventory_cursor{};
bool legacy_imported{};
bool refresh{};

bool copy_from(Address at, void* data, size_t size) {
    SIZE_T count{};
    return at >= 0x10000 &&
        ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(at), data, size, &count) &&
        count == size;
}

template<class T>
bool read(Address at, T& result) { return copy_from(at, &result, sizeof result); }

template<class T>
bool write(Address at, const T& value) {
    SIZE_T count{};
    return WriteProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(at), &value, sizeof value, &count) &&
        count == sizeof value;
}

template<class T>
bool read_list(Address at, ListHeader& header, std::vector<T>& rows) {
    if (!read(at, header) || header.count > header.capacity || header.count > 16384)
        return false;
    rows.resize(header.count);
    return rows.empty() || copy_from(header.elements, rows.data(), rows.size() * sizeof(T));
}

// The game can keep old array pointers across a catalog swap. The ASI is
// pinned by the wardrobe extension entry point and retains published arrays.
std::vector<void*> live_buffers;
std::map<Address, ListHeader> published;
Address current_shop{}, current_prices{};

template<class T>
bool publish(Address at, const ListHeader& original, const std::vector<T>& rows) {
    if (rows.empty() || rows.size() > UINT16_MAX)
        return false;
    ListHeader live{};
    if (!read(at, live) || live.elements != original.elements || live.count != original.count ||
        live.capacity != original.capacity)
        return false;
    auto buffer = std::make_unique<T[]>(rows.size());
    std::copy(rows.begin(), rows.end(), buffer.get());
    void* allocated = buffer.get();
    // Reserve ownership before exposing the pointer to the game.
    live_buffers.push_back(allocated);
    const auto address = reinterpret_cast<Address>(allocated);
    if (!write(at, address)) {
        live_buffers.pop_back();
        return false;
    }
    buffer.release();
    const auto count = static_cast<uint16_t>(rows.size());
    const uint32_t sizes = count | (uint32_t(count) << 16);
    if (!write(at + offsetof(ListHeader, count), sizes))
        return false;
    published[at] = {address, count, count, original.padding};
    return true;
}

bool parse_style_map() {
    // Style IDs and page assignments are compatibility data from the MIT
    // reference. The engine interaction and inventory tracker are local code.
    std::ifstream file(data_folder() / L"mirror.txt");
    std::string line;
    std::set<std::pair<Id, Id>> seen;
    while (std::getline(file, line)) {
        std::istringstream fields(line);
        std::string record, character, page;
        Id item{};
        unsigned magazine{};
        if (!(fields >> record >> character >> std::hex >> item >> page >> magazine) || record != "STYLE" ||
            (character != "lucia" && character != "jason") || !item)
            continue;
        const auto who = character == "lucia" ? lucia : jason;
        if (!page.starts_with(character + "-"))
            continue;
        Id key{};
        const auto* begin = page.data() + character.size() + 1;
        const auto* end = page.data() + page.size();
        const auto parsed = std::from_chars(begin, end, key, 16);
        if (parsed.ec != std::errc{} || parsed.ptr != end || !seen.emplace(who, item).second)
            continue;
        styles.push_back({who, item, who == lucia ? 0xF5244559u : 0xE993EC0Du, key, magazine == 1});
    }
    return !styles.empty();
}

void import_legacy_tracker() {
    // Preserve known purchases from previous Wardrobe Freedom installations.
    std::ifstream file(plugin_folder().parent_path() / L"scripts/.data/mirror_tracker.json", std::ios::binary);
    if (!file)
        return;
    std::array<char, 8192> bytes{};
    file.read(bytes.data(), bytes.size());
    if (!file.eof())
        return;
    const std::string_view text(bytes.data(), static_cast<size_t>(file.gcount()));
    for (const auto& [key, character] : {std::pair{"\"lucia\"", lucia}, std::pair{"\"jason\"", jason}}) {
        const auto key_at = text.find(key);
        if (key_at == text.npos)
            continue;
        const auto start = text.find('{', key_at);
        if (start == text.npos)
            continue;
        const auto end = text.find('}', start);
        if (end == text.npos)
            continue;
        std::string_view fields = text.substr(start + 1, end - start - 1);
        while (!fields.empty()) {
            const auto open = fields.find('"');
            if (open == fields.npos)
                break;
            const auto close = fields.find('"', open + 1);
            if (close == fields.npos)
                break;
            const auto colon = fields.find(':', close + 1);
            if (colon == fields.npos)
                break;
            const auto comma = fields.find(',', colon + 1);
            const auto value = fields.substr(colon + 1, comma == fields.npos ? fields.size() : comma - colon - 1);
            Id item{};
            const auto parsed = std::from_chars(fields.data() + open + 1, fields.data() + close, item, 16);
            if (parsed.ec == std::errc{} && parsed.ptr == fields.data() + close &&
                value.find("true") != value.npos &&
                std::any_of(styles.begin(), styles.end(), [&](const Style& style) {
                    return style.character == character && style.item == item;
                }))
                purchases.add(character, item);
            if (comma == fields.npos)
                break;
            fields.remove_prefix(comma + 1);
        }
    }
}

void sample_inventory(vise::Host host) {
    const vise::game::NativeInvoker native(host);
    const auto ped = native.call<vise::NativeHandle>(PLAYER::PLAYER_PED_ID);
    if (!ped.valid())
        return;
    const auto actor = native.call<vise::NativeHandle>(PERSCHAR::_GET_PERSCHAR_INDEX_FROM_PED_INDEX, ped);
    if (!actor.valid())
        return;
    const Id who = native.call<Id>(PERSCHAR::_GET_PERSCHAR_INFO_HASH, actor);
    if (who != lucia && who != jason)
        return;
    const auto inventory = native.try_call<int32_t>(INVENTORY::_INVENTORY_GET_INVENTORY_ID_FROM_PED, ped);
    if (!inventory || *inventory == -1)
        return;
    // Keep an inventory sweep spread across frames. Known styles need no further probes.
    for (unsigned i = 0, calls = 0; i < styles.size() && calls < 24; ++i) {
        const auto& style = styles[inventory_cursor++ % styles.size()];
        if (style.character != who || style.magazine || purchases.contains(who, style.item))
            continue;
        ++calls;
        if (native.call<int32_t>(INVENTORY::_INVENTORY_GET_ITEM_QUANTITY_WITH_ITEMID,
                                 *inventory, style.item, false) > 0) {
            purchases.add(who, style.item);
            refresh = true;
        }
    }
}

Address menu_list(Address root, Address offset, unsigned stride, Id wanted) {
    ListHeader rows;
    if (!read(root + offset, rows) || rows.count > rows.capacity || rows.count > 4096)
        return 0;
    for (unsigned i = 0; i < rows.count; ++i) {
        const auto address = rows.elements + size_t(i) * stride;
        Id entry{};
        if (!read(address, entry))
            break;
        if (entry == wanted)
            return address + 8;
    }
    return 0;
}

void find_pages(Address list, const std::set<Id>& wanted, std::map<Id, Address>& pages,
                unsigned depth, unsigned& budget) {
    ListHeader header;
    std::vector<Address> children;
    if (depth > 12 || !budget || !read_list(list, header, children))
        return;
    for (const auto child : children) {
        if (!budget)
            break;
        --budget;
        Id page{};
        if (!read(child, page))
            continue;
        if (wanted.contains(page))
            pages.try_emplace(page, child + 0x28);
        find_pages(child + 0x18, wanted, pages, depth + 1, budget);
    }
}

bool ensure_mirror_tariff(Address root, Id item) {
    ListHeader table;
    if (!read(root + 0x30, table) || !table.count || table.count > table.capacity)
        return false;
    size_t first{}, last = table.count;
    while (first < last) {
        const auto mid = first + (last - first) / 2;
        Id id{};
        if (!read(table.elements + mid * 40, id))
            return false;
        if (id < item)
            first = mid + 1;
        else
            last = mid;
    }
    Id id{};
    const auto record = table.elements + first * 40;
    if (first >= table.count || !read(record, id) || id != item)
        return false;
    ListHeader header;
    std::vector<Tariff> tariffs;
    if (!read_list(record + 0x18, header, tariffs) || tariffs.size() > 64)
        return false;
    const auto mirror = std::find_if(tariffs.begin(), tariffs.end(), [](const auto& t) { return t.kind == mirror_tariff; });
    const auto salon = std::find_if(tariffs.begin(), tariffs.end(), [](const auto& t) { return t.kind == salon_tariff; });
    const auto chosen = mirror != tariffs.end() ? mirror : salon;
    if (chosen == tariffs.end())
        return false;
    std::vector<Currency> cost(chosen->payment.count);
    if (chosen->payment.count > chosen->payment.capacity || cost.size() > 64 ||
        (!cost.empty() && !copy_from(chosen->payment.elements, cost.data(), cost.size() * sizeof(Currency))))
        return false;
    if (mirror != tariffs.end() &&
        std::none_of(cost.begin(), cost.end(), [](const auto& charge) { return charge.amount != 0; }))
        return true;
    static Currency free_at_mirror{cash, 0};
    Tariff free = *chosen;
    free.kind = mirror_tariff;
    free.payment = {reinterpret_cast<Address>(&free_at_mirror), 1, 1, chosen->payment.padding};
    if (mirror != tariffs.end())
        *mirror = free;
    else
        tariffs.push_back(free);
    return publish(record + 0x18, header, tariffs);
}

bool update_menu(Address shop, Address prices, Id menu, unsigned& count) {
    std::set<Id> wanted;
    for (const auto& style : styles)
        if (style.menu == menu)
            wanted.insert(style.page);
    const auto menu_rows = menu_list(shop, 0x10, 40, menu);
    const auto index_at = menu_list(shop, 0x20, 24, menu);
    std::map<Id, Address> pages;
    unsigned budget = 8192;
    find_pages(menu_rows, wanted, pages, 0, budget);
    ListHeader index_header;
    std::vector<PageIndex> index;
    if (pages.size() != wanted.size() || !read_list(index_at, index_header, index) ||
        !std::is_sorted(index.begin(), index.end(), [](const auto& a, const auto& b) { return a.item < b.item; }))
        return false;
    struct PageUpdate { Address address; ListHeader header; std::vector<ShopRow> rows; };
    std::vector<PageUpdate> updates;
    bool index_changed = false;
    bool all_priced = true;
    for (const auto& [page, at] : pages) {
        PageUpdate update{at, {}, {}};
        if (!read_list(at, update.header, update.rows) || update.rows.empty())
            return false;
        for (const auto& style : styles) {
            if (style.menu != menu || style.page != page ||
                (!style.magazine && !purchases.contains(style.character, style.item)))
                continue;
            if (!ensure_mirror_tariff(prices, style.item)) {
                all_priced = false;
                continue;
            }
            const auto pos = std::lower_bound(index.begin(), index.end(), style.item,
                [](const PageIndex& a, Id item) { return a.item < item; });
            if (pos == index.end() || pos->item != style.item) {
                index.insert(pos, {style.item, page});
                index_changed = true;
            }
            if (std::none_of(update.rows.begin(), update.rows.end(),
                             [&](const ShopRow& row) { return row.item == style.item; })) {
                const auto model = std::find_if(update.rows.begin(), update.rows.end(), [](const ShopRow& row) {
                    return row.flags == 0xD3B360C4 && row.metadata == std::array<uint32_t, 4>{};
                });
                if (model == update.rows.end())
                    return false;
                auto row = *model;
                row.item = style.item;
                update.rows.push_back(row);
            }
            ++count;
        }
        if (update.rows.size() > update.header.count)
            updates.push_back(std::move(update));
    }
    if (index_changed && !publish(index_at, index_header, index))
        return false;
    for (const auto& update : updates)
        if (!publish(update.address, update.header, update.rows))
            return false;
    return all_priced;
}

// Scan incrementally so locating a relocated script cannot stall the frame.
constexpr Address script_code_offset = 0x182;
constexpr Id missing_piece_operand = 0xAD3C0F1E;
Address scan_at = 0x10000, search_page{}, search_end{}, length_script{};
uint64_t length_seen{};
bool length_applied{};

uint64_t digest(const std::array<uint8_t, 24>& bytes) {
    uint64_t hash = 0xcbf29ce484222325ull;
    for (const auto byte : bytes)
        hash = (hash ^ byte) * 0x100000001b3ull;
    return hash;
}

bool script_matches(Address base, bool patched) {
    for (const auto& site : mirror_layout::hair_length_sites) {
        const auto operand = base + script_code_offset + site.offset;
        std::array<uint8_t, 24> prefix{};
        Id value{};
        if (!read(operand - prefix.size(), prefix) || digest(prefix) != site.prefix ||
            !read(operand, value) || value != (patched ? missing_piece_operand : site.operand))
            return false;
    }
    return true;
}

Address step_script_search() {
    constexpr Address granularity = 0x10000;
    constexpr Address needed = script_code_offset + mirror_layout::hair_length_sites.back().offset + 4;
    for (unsigned budget = 0; budget < 96; ++budget) {
        if (search_page && search_page < search_end) {
            const auto candidate = search_page;
            search_page += granularity;
            if (script_matches(candidate, false) || script_matches(candidate, true))
                return candidate;
            continue;
        }
        MEMORY_BASIC_INFORMATION region{};
        if (!VirtualQuery(reinterpret_cast<const void*>(scan_at), &region, sizeof region)) {
            scan_at = 0x10000;
            search_page = search_end = 0;
            break;
        }
        const auto begin = reinterpret_cast<Address>(region.BaseAddress);
        scan_at = begin + region.RegionSize;
        if (region.State != MEM_COMMIT || region.Type != MEM_PRIVATE || region.RegionSize < needed ||
            (region.Protect & (PAGE_GUARD | PAGE_NOACCESS)))
            continue;
        search_page = (begin + granularity - 1) & ~(granularity - 1);
        search_end = scan_at - needed + 1;
    }
    return 0;
}

void tick_length_rule(vise::Host host, uint64_t now) {
    if (!length_script) {
        for (const Address recent : {0x204A000000ull, 0x230A000000ull}) {
            if (script_matches(recent, false) || script_matches(recent, true)) {
                length_script = recent;
                break;
            }
        }
        if (!length_script)
            length_script = step_script_search();
        length_seen = now;
        length_applied = length_script && script_matches(length_script, true);
        return;
    }
    if (!script_matches(length_script, length_applied)) {
        length_script = 0;
        return;
    }
    if (length_applied || now - length_seen < 5000)
        return;

    size_t written{};
    for (const auto& site : mirror_layout::hair_length_sites) {
        if (!write(length_script + script_code_offset + site.offset, missing_piece_operand))
            break;
        ++written;
    }
    if (written == mirror_layout::hair_length_sites.size()) {
        length_applied = true;
        host.log(VISE_LOG_INFO, "wardrobe mirror: native hair length sites verified and updated");
        return;
    }
    for (size_t i = 0; i < written; ++i) {
        const auto& site = mirror_layout::hair_length_sites[i];
        write(length_script + script_code_offset + site.offset, site.operand);
    }
    length_script = 0;
}

bool catalog_changed() {
    for (const auto& [at, expected] : published) {
        ListHeader live{};
        if (!read(at, live) || live.count != expected.count || live.elements != expected.elements)
            return true;
    }
    return false;
}
}

bool start_wardrobe_mirror(vise::Host host, uintptr_t image) {
    if (!parse_style_map())
        return false;
    game = image;
    refresh = true;
    host.log(VISE_LOG_INFO, "wardrobe mirror: native catalog and inventory tracking active");
    return true;
}

void tick_wardrobe_mirror(vise::Host host) {
    const auto now = GetTickCount64();
    if (!game || now < next_tick)
        return;
    next_tick = now + 500;
    if (!ui.save_data_get)
        query_game_ui(ui);
    if (save.poll(ui, purchases)) {
        refresh = true;
        if (save.available() && !legacy_imported) {
            import_legacy_tracker();
            legacy_imported = true;
        }
    }
    sample_inventory(host);
    tick_length_rule(host, now);
    save.publish(ui, purchases);

    Address shop{}, prices{};
    if (!read(game + shop_root_slot, shop) || !shop ||
        !read(game + price_root_slot, prices) || !prices)
        return;
    if (shop != current_shop || prices != current_prices || catalog_changed()) {
        published.clear();
        refresh = true;
        current_shop = shop;
        current_prices = prices;
    }
    if (!refresh)
        return;
    unsigned count{};
    const auto lucia_ready = update_menu(shop, prices, 0xF5244559, count);
    const auto jason_ready = update_menu(shop, prices, 0xE993EC0D, count);
    refresh = !lucia_ready || !jason_ready;
    if (!refresh) {
        char message[100]{};
        std::snprintf(message, sizeof message, "wardrobe mirror: %u eligible styles in the native catalog", count);
        host.log(VISE_LOG_INFO, message);
    }
}

void stop_wardrobe_mirror() {
    game = 0;
    styles.clear();
    purchases = {};
    save = OutfitSave{"WardrobeFreedom.MirrorStyles"};
    ui = {};
    next_tick = 0;
    inventory_cursor = 0;
    legacy_imported = false;
    current_shop = current_prices = 0;
    published.clear();
    length_script = search_page = search_end = 0;
    scan_at = 0x10000;
    length_applied = false;
}
}
