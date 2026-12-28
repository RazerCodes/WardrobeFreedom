#include "WardrobeDataFolder.h"

#include <windows.h>
#include <psapi.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <new>
#include <type_traits>
#include <span>
#include <vector>

#if __has_include(<vise/script_program_1021.hpp>)
#include <vise/script_program_1021.hpp>
#include <vise_game.hpp>
#endif

namespace wardrobe::saved_outfits {
namespace {
using u8 = unsigned char;
using u16 = unsigned short;
using u32 = unsigned;
using u64 = unsigned long long;
#include "../third_party/saved-outfits/sites.h"
#include "../third_party/saved-outfits/native_sites.inc"

constexpr auto sorted_ids = [] {
    // The title and previous versions use the lower half of these game
    // slot values. The ascending order decides which slots survive a cap.
    auto ids = std::array<u16, 21>{
        0xFCCB, 0xED55, 0x649E, 0xD0B2, 0xF65A, 0xE6B6, 0x2B72,
        0x03AA, 0x8CF1, 0x5430, 0xB981, 0x2DBE, 0xE63F, 0x5AEC,
        0x590D, 0x5245, 0xBF1A, 0xBFC1, 0x76D8, 0x51C3, 0xD047
    };
    std::ranges::sort(ids);
    return ids;
}();
constexpr size_t stock_count = std::size(ITEMS);
constexpr size_t extra_count = sorted_ids.size();
constexpr int NF = static_cast<int>(std::size(R_FIND));

std::filesystem::path log_path;
SRWLOCK log_lock = SRWLOCK_INIT;
u8* g_game{};
u32 g_limit{};
size_t requested{};
FindItem g_find{};
std::atomic<bool> engine_slots_ready{};

void say(const char* format, ...) {
    char message[768]{};
    va_list arguments;
    va_start(arguments, format);
    std::vsnprintf(message, sizeof message, format, arguments);
    va_end(arguments);
    AcquireSRWLockExclusive(&log_lock);
    FILE* file{};
    if (_wfopen_s(&file, log_path.c_str(), L"a") == 0) {
        std::fprintf(file, "%s\n", message);
        std::fclose(file);
    }
    ReleaseSRWLockExclusive(&log_lock);
}

bool peek(const void* address, void* output, size_t size) {
    SIZE_T actual{};
    return ReadProcessMemory(GetCurrentProcess(), address, output, size, &actual) && actual == size;
}

u64 fnv(const u8* bytes, unsigned size) {
    u64 value = 0xcbf29ce484222325ULL;
    for (unsigned index = 0; index < size; ++index)
        value = (value ^ bytes[index]) * 0x100000001b3ULL;
    return value;
}

std::span<const u16> configured_ids() { return std::span{sorted_ids}.first(requested); }
u32 slot_id(u16 index) { return SLOT_BASE | index; }
u32 row_id(u16 index) { return ITEM_BASE | index; }

int row_index(u32 item) {
    if ((item & 0xFFFF0000) != ITEM_BASE)
        return -1;
    const auto ids = configured_ids();
    const auto key = static_cast<u16>(item);
    const auto found = std::ranges::lower_bound(ids, key);
    return found == ids.end() || *found != key ? -1 : static_cast<int>(found - ids.begin());
}

struct Slot { u32 hash; u8 flags, padding[3]; };
struct SlotList { Slot* data; u16 count, capacity; };

bool extend_engine_slots() {
    auto& list = *reinterpret_cast<SlotList*>(g_game + R_LIST);
    if (!list.data || list.count < stock_count || list.count > 512 || list.count > list.capacity)
        return false;
    const auto is_before = [](const Slot& item, u32 hash) { return item.hash < hash; };
    size_t missing{};
    for (const auto id : configured_ids()) {
        const auto* end = list.data + list.count;
        const auto* position = std::lower_bound(static_cast<const Slot*>(list.data), end, slot_id(id), is_before);
        missing += position == end || position->hash != slot_id(id);
    }
    const auto required = list.count + missing;
    if (required > list.capacity) {
        const auto reserve = reinterpret_cast<void(*)(SlotList*, int, int)>(g_game + R_GROW);
        reserve(&list, static_cast<int>(required + 8), list.count);
    }
    if (!list.data || list.capacity < required)
        return false;
    for (const auto id : configured_ids()) {
        auto* const end = list.data + list.count;
        auto* const position = std::lower_bound(list.data, end, slot_id(id), is_before);
        if (position != end && position->hash == slot_id(id))
            continue;
        std::move_backward(position, end, end + 1);
        *position = {slot_id(id), 0, {}};
        ++list.count;
    }
    return true;
}

void my_fill() {
    engine_slots_ready.store(false, std::memory_order_release);
    reinterpret_cast<void(*)()>(g_game + R_FILL)();
    bool installed{};
    __try { installed = extend_engine_slots(); }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
    engine_slots_ready.store(installed, std::memory_order_release);
    if (!installed)
        say("Outfit slots: stock slot definitions could not be extended");
}

struct alignas(16) SyntheticItem { std::array<u8, 0x60> bytes; };
std::array<SyntheticItem, extra_count> row_items{};

u8* my_find(void* database, u32 item) {
    const auto index = row_index(item);
    if (index < 0)
        return g_find(database, item);
    const auto* model = g_find(database, ITEMS[index % stock_count]);
    u32 type{};
    if (!model || !peek(model + 0xC, &type, sizeof type) || type != TYPE_OUTFIT)
        return nullptr;
    auto& row = row_items[index].bytes;
    decltype(SyntheticItem::bytes) value{};
    if (!peek(model, value.data(), value.size()))
        return nullptr;
    const auto slot = slot_id(sorted_ids[index]);
    std::memcpy(value.data() + 8, &item, sizeof item);
    std::memcpy(value.data() + 0x28, &slot, sizeof slot);
    if (row != value)
        row = value;
    return row.data();
}

u32 ownership_item(u32 inventory, int index) {
    const auto count = reinterpret_cast<CountOf>(g_game + R_COUNT);
    for (size_t offset = 0; offset < stock_count; ++offset) {
        const auto item = ITEMS[(index + offset) % stock_count];
        if (count(inventory, item, 0))
            return item;
    }
    return ITEMS[index % stock_count];
}

u8 my_guid(u32 inventory, void* parent, u32 item, u32 slot, void* out) {
    const auto caller = reinterpret_cast<GuidOf>(g_game + R_GUID);
    const auto index = row_index(item);
    return caller(inventory, parent, index < 0 ? item : ownership_item(inventory, index), slot, out);
}

int my_list(u32 inventory, u8* filter, int* count) {
    const auto caller = reinterpret_cast<ListOf>(g_game + R_LIST_OF);
    u32 item{};
    if (filter)
        std::memcpy(&item, filter + 4, sizeof item);
    const auto index = row_index(item);
    if (index < 0)
        return caller(inventory, filter, count);
    const auto replacement = ownership_item(inventory, index);
    int result{};
    std::memcpy(filter + 4, &replacement, sizeof replacement);
    __try { result = caller(inventory, filter, count); }
    __finally { std::memcpy(filter + 4, &item, sizeof item); }
    return result;
}

u64 my_count(u32 inventory, u32 item, u8 all) {
    const auto caller = reinterpret_cast<CountOf>(g_game + R_COUNT);
    const auto index = row_index(item);
    return caller(inventory, index < 0 ? item : ownership_item(inventory, index), all);
}

template<int Flag>
u8 my_unlock(u32 item, u32 context) {
    const auto caller = reinterpret_cast<Unlock>(g_game + T_UNL[Flag]);
    const auto index = row_index(item);
    if (index < 0)
        return caller(item, context);
    if constexpr (Flag != 2) {
        for (size_t offset = 0; offset < stock_count; ++offset)
            if (const auto result = caller(ITEMS[(index + offset) % stock_count], context))
                return result;
    }
    return 0;
}

#include "WardrobeSavedOutfitCalls.inc"
constexpr size_t NS = std::size(g_scripts);
constexpr unsigned no_capacity_operand = 0xFFFF;
using ScriptBytes = std::array<u8, 256>;
using CapacityBytes = std::array<u8, 4>;
std::array<CapacityBytes, 2> capacity_operands{};

void prepare() {
    const std::array ranges{g_limit, SLOT_BASE + g_limit};
    for (size_t variant = 0; variant < ranges.size(); ++variant)
        for (size_t byte = 0; byte < capacity_operands[variant].size(); ++byte)
            capacity_operands[variant][byte] =
                g_enc[(ranges[variant] >> (8 * byte)) & 0xFF] ^ g_key[byte];
}

int block_status(ScriptBytes bytes, const Block& site) {
    if (fnv(bytes.data(), site.len) == site.orig)
        return 1;
    if (site.thr != no_capacity_operand) {
        const auto& capacity = capacity_operands[site.rel];
        if (!std::equal(capacity.begin(), capacity.end(), bytes.begin() + site.thr))
            return 0;
        std::fill_n(bytes.begin() + site.thr, capacity.size(), u8{});
    }
    return fnv(bytes.data(), site.len) == site.done ? 2 : 0;
}

void apply_site(ScriptBytes& bytes, const Block& site) {
    for (unsigned index = site.first; index < site.first + site.count; ++index)
        bytes[g_patches[index].pos] = g_patches[index].val;
    if (site.thr != no_capacity_operand) {
        const auto& capacity = capacity_operands[site.rel];
        std::copy(capacity.begin(), capacity.end(), bytes.begin() + site.thr);
    }
}

constexpr uintptr_t shop_catalog = 0xABB8E50;
struct ListHead { uintptr_t data; u16 size, capacity; u32 reserved; };
struct Menu { u32 item, reserved; ListHead roots; uint64_t tail[2]; };
struct MapRow { u32 item, node; };
struct MenuMap { u32 menu, reserved; ListHead items; };
struct OutfitRow { u32 item; std::array<u8, 20> data; };
static_assert(sizeof(Menu) == 40 && sizeof(MenuMap) == 24 && sizeof(OutfitRow) == 24);

template<class T>
bool read(uintptr_t address, T& value) {
    return address && peek(reinterpret_cast<const void*>(address), &value, sizeof value);
}

template<class Item>
bool read_list(uintptr_t address, std::vector<Item>& entries, ListHead& head) {
    if (!read(address, head) || head.size > head.capacity)
        return false;
    entries.resize(head.size);
    return entries.empty() || (head.data && peek(reinterpret_cast<const void*>(head.data),
                                                  entries.data(), entries.size() * sizeof(Item)));
}

struct Page {
    uintptr_t list, menu_map;
    u32 key;
};

template<class Item>
bool has_items(const std::vector<Item>& entries, std::span<const u16> ids) {
    for (const auto id : ids)
        if (std::ranges::find(entries, row_id(id), &Item::item) == entries.end())
            return false;
    return true;
}

bool find_pages(uintptr_t location, uintptr_t menu_map, std::vector<Page>& pages,
                size_t& budget, unsigned depth) {
    if (!location || !budget || depth > 12)
        return false;
    --budget;
    ListHead head{};
    u32 key{};
    std::vector<OutfitRow> rows;
    if (!read(location, key) || !read_list(location + 0x28, rows, head))
        return false;
    const bool saved_page = std::ranges::all_of(ITEMS, [&](u32 id) {
        return std::ranges::find(rows, id, &OutfitRow::item) != rows.end();
    });
    if (saved_page && std::ranges::find(pages, location + 0x28, &Page::list) == pages.end())
        pages.push_back({location + 0x28, menu_map, key});
    std::vector<uintptr_t> children;
    if (!read_list(location + 0x18, children, head))
        return false;
    for (const auto child : children)
        if (!find_pages(child, menu_map, pages, budget, depth + 1))
            return false;
    return true;
}

struct PublishedList {
    uintptr_t header{};
    ListHead observed{};
    void* buffer{};
    u16 count{};
    bool installed{};
    PublishedList() = default;
    PublishedList(const PublishedList&) = delete;
    PublishedList& operator=(const PublishedList&) = delete;
    PublishedList(PublishedList&& prior) noexcept
        : header(prior.header), observed(prior.observed), buffer(prior.buffer),
          count(prior.count), installed(prior.installed) { prior.buffer = nullptr; }
    ~PublishedList() {
        if (buffer && !installed)
            VirtualFree(buffer, 0, MEM_RELEASE);
    }
};

template<class Item>
bool stage_list(uintptr_t address, u32 page, std::vector<PublishedList>& pending) {
    if (std::ranges::find(pending, address, &PublishedList::header) != pending.end())
        return true;
    std::vector<Item> entries;
    ListHead head{};
    if (!read_list(address, entries, head) || (address & 7))
        return false;
    const auto stock = std::ranges::find(entries, ITEMS[0], &Item::item);
    if (stock == entries.end())
        return false;
    auto pattern = *stock;
    if constexpr (std::is_same_v<Item, MapRow>)
        pattern.node = page;
    for (const auto id : configured_ids()) {
        pattern.item = row_id(id);
        if (std::ranges::find(entries, pattern.item, &Item::item) != entries.end())
            continue;
        if constexpr (std::is_same_v<Item, MapRow>) {
            const auto position = std::ranges::lower_bound(entries, pattern.item, {}, &Item::item);
            entries.insert(position, pattern);
        } else {
            entries.push_back(pattern);
        }
    }
    if (entries.size() == head.size)
        return true;
    if (entries.size() > (std::numeric_limits<u16>::max)())
        return false;
    auto& change = pending.emplace_back();
    change.observed = head;
    change.header = address;
    change.count = static_cast<u16>(entries.size());
    const auto bytes = entries.size() * sizeof(Item);
    change.buffer = VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!change.buffer)
        return false;
    std::memcpy(change.buffer, entries.data(), bytes);
    return true;
}

bool publish(std::span<PublishedList> pending) {
    for (const auto& entry : pending) {
        ListHead current{};
        MEMORY_BASIC_INFORMATION memory{};
        if (!read(entry.header, current) || current.data != entry.observed.data ||
            current.size != entry.observed.size || current.capacity != entry.observed.capacity ||
            VirtualQuery(reinterpret_cast<const void*>(entry.header), &memory, sizeof memory) != sizeof memory ||
            memory.State != MEM_COMMIT || (memory.Protect & PAGE_GUARD) ||
            !(memory.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE)))
            return false;
    }
    __try {
        for (auto& entry : pending) {
            // Publish the larger allocation before increasing the native count.
            auto* const header = reinterpret_cast<volatile uintptr_t*>(entry.header);
            *header = reinterpret_cast<uintptr_t>(entry.buffer);
            entry.installed = true; // game can retain the array for the rest of the session
            MemoryBarrier();
            *reinterpret_cast<volatile u32*>(header + 1) = entry.count | (u32(entry.count) << 16);
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

class OutfitPages {
public:
    void update(ULONGLONG now) {
        uintptr_t root{};
        if (!read(reinterpret_cast<uintptr_t>(g_game) + shop_catalog, root) || !root)
            return;
        if (root == catalog_ && present())
            return;
        if (now < next_)
            return;
        next_ = now + 5000;
        if (install(root)) {
            catalog_ = root;
            say("Outfit entries registered in %zu pages", pages_.size());
        }
    }

private:
    bool present() const {
        std::vector<OutfitRow> rows;
        std::vector<MapRow> map;
        ListHead head{};
        for (const auto& page : pages_)
            if (!read_list(page.list, rows, head) || !has_items(rows, configured_ids()) ||
                !read_list(page.menu_map, map, head) || !has_items(map, configured_ids()))
                return false;
        return !pages_.empty();
    }

    bool install(uintptr_t root) {
        ListHead head{}, maps_head{};
        std::vector<Menu> menus;
        std::vector<MenuMap> maps;
        if (!read_list(root + 0x10, menus, head) || !read_list(root + 0x20, maps, maps_head))
            return false;
        size_t budget = 65536;
        std::vector<Page> pages;
        for (size_t index = 0; index < menus.size(); ++index) {
            const auto map = std::ranges::find(maps, menus[index].item, &MenuMap::menu);
            const auto map_header = map == maps.end() ? uintptr_t{} :
                maps_head.data + (map - maps.begin()) * sizeof(MenuMap) + offsetof(MenuMap, items);
            ListHead roots{};
            std::vector<uintptr_t> nodes;
            if (!read_list(head.data + index * sizeof(Menu) + offsetof(Menu, roots), nodes, roots))
                return false;
            for (const auto location : nodes)
                if (!find_pages(location, map_header, pages, budget, 1))
                    return false;
        }
        if (pages.empty() || pages.size() > 8)
            return false;
        std::vector<PublishedList> pending;
        // Menu maps first. Visible rows may be consumed as soon as they appear.
        for (const auto& page : pages)
            if (!stage_list<MapRow>(page.menu_map, page.key, pending))
                return false;
        for (const auto& page : pages)
            if (!stage_list<OutfitRow>(page.list, page.key, pending))
                return false;
        if (!publish(pending))
            return false;
        pages_ = std::move(pages);
        return true;
    }

    ULONGLONG next_{};
    uintptr_t catalog_{};
    std::vector<Page> pages_;
};

enum class ScriptState { Unknown, Original, Patched, Mixed };
struct LoadedScript {
    u8* address{};
    ULONGLONG ready_at{};
    bool patched{};
};
using Scripts = std::array<LoadedScript, NS>;
constexpr size_t shared_script = 0;
constexpr size_t native_script = 1;

ScriptState inspect(const u8* base, const Script& script) {
    bool original = false, patched = false;
    for (int index = script.first; index < script.first + script.count; ++index) {
        const auto& block = g_blocks[index];
        ScriptBytes bytes{};
        if (block.len > bytes.size() || !peek(base + block.at, bytes.data(), block.len))
            return ScriptState::Unknown;
        const auto result = block_status(bytes, block);
        if (!result)
            return ScriptState::Unknown;
        original |= result == 1;
        patched |= result == 2;
    }
    if (!original)
        return ScriptState::Patched;
    return patched ? ScriptState::Mixed : ScriptState::Original;
}

bool commit_script(u8* base, const Script& script) {
    std::array<ScriptBytes, std::size(g_blocks)> changes{};
    for (int index = 0; index < script.count; ++index) {
        const auto& site = g_blocks[script.first + index];
        auto& bytes = changes[index];
        if (site.len > bytes.size() || !peek(base + site.at, bytes.data(), site.len) ||
            block_status(bytes, site) != 1)
            return false;
        apply_site(bytes, site);
        if (block_status(bytes, site) != 2)
            return false;
    }
    __try {
        for (int index = 0; index < script.count; ++index) {
            const auto& site = g_blocks[script.first + index];
            std::memcpy(base + site.at, changes[index].data(), site.len);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return inspect(base, script) == ScriptState::Patched;
}

bool track(Scripts& scripts, size_t index, uintptr_t base, ULONGLONG now) {
    if (!base || scripts[index].address)
        return false;
    auto* const address = reinterpret_cast<u8*>(base);
    const auto script = g_scripts[index];
    const auto& first = g_blocks[script.first];
    std::array<u8, 16> prefix{};
    if (!peek(address + first.at, prefix.data(), prefix.size()) || fnv(prefix.data(), 16) != first.pre ||
        inspect(address, script) != ScriptState::Original)
        return false;
    scripts[index] = {address, now + 5000, false};
    return true;
}

void find_registered(Scripts& scripts, ULONGLONG now) {
#if __has_include(<vise/script_program_1021.hpp>)
    constexpr std::array<uint32_t, NS> names{
        vise::game::joaat32("shared"), vise::game::joaat32("native"),
        vise::game::joaat32("b952"), vise::game::joaat32("story")
    };
    for (size_t index = 0; index < names.size(); ++index) {
        if (scripts[index].address)
            continue;
        const auto program = vise::core::loaded_program_1021(reinterpret_cast<uintptr_t>(g_game), names[index]);
        uintptr_t code{};
        if (program && read(program + 0xE8, code) && code > 0x180)
            track(scripts, index, code - 0x180, now);
    }
#else
    (void)scripts;
    (void)now;
#endif
}

bool missing(const Scripts& scripts) {
    return std::ranges::any_of(scripts, [](const LoadedScript& script) { return !script.address; });
}

void scan(Scripts& scripts, uintptr_t begin, uintptr_t end, uintptr_t step) {
    struct Batch {
        std::array<PSAPI_WORKING_SET_EX_INFORMATION, 512> pages{};
        std::array<size_t, 512> indices{};
        size_t size{};
    } batch;
    auto check_batch = [&] {
        if (batch.size && K32QueryWorkingSetEx(GetCurrentProcess(), batch.pages.data(),
                static_cast<DWORD>(batch.size * sizeof(batch.pages[0])))) {
            const auto now = GetTickCount64();
            for (size_t entry = 0; entry < batch.size; ++entry) {
                if (!batch.pages[entry].VirtualAttributes.Valid)
                    continue;
                const auto index = batch.indices[entry];
                const auto offset = g_blocks[g_scripts[index].first].at;
                const auto observed = reinterpret_cast<uintptr_t>(batch.pages[entry].VirtualAddress);
                track(scripts, index, observed - offset, now);
            }
        }
        batch.size = 0;
    };
    unsigned batches{};
    for (auto position = begin; position < end && missing(scripts);) {
        MEMORY_BASIC_INFORMATION memory{};
        if (!VirtualQuery(reinterpret_cast<const void*>(position), &memory, sizeof memory))
            break;
        const auto first = reinterpret_cast<uintptr_t>(memory.BaseAddress);
        const auto next = first + memory.RegionSize;
        if (next <= position)
            break;
        position = next;
        constexpr DWORD readable = PAGE_READWRITE | PAGE_READONLY | PAGE_WRITECOPY |
                                   PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
        if (memory.State != MEM_COMMIT || memory.Type == MEM_IMAGE || !(memory.Protect & readable) ||
            (memory.Protect & (PAGE_GUARD | PAGE_NOCACHE | PAGE_WRITECOMBINE)))
            continue;
        for (size_t index = 0; index < scripts.size(); ++index) {
            if (scripts[index].address)
                continue;
            const auto offset = g_blocks[g_scripts[index].first].at;
            const auto lower = (std::max)(first, begin);
            const auto upper = (std::min)(next, end);
            const auto start = lower > offset ? ((lower - offset + step - 1) & ~(step - 1)) + offset : offset + step;
            for (auto prefix = start; prefix + 16 <= upper && !scripts[index].address; prefix += step) {
                batch.pages[batch.size].VirtualAddress = reinterpret_cast<void*>(prefix);
                batch.indices[batch.size++] = index;
                if (batch.size == batch.pages.size()) {
                    check_batch();
                    if (++batches % 64 == 0)
                        Sleep(1);
                }
            }
        }
    }
    check_batch();
}

void update_scripts(Scripts& scripts, ULONGLONG now) {
    // The game must accept the extra slots before the shared script shows them.
    constexpr std::array<size_t, NS> order{native_script, shared_script, 2, 3};
    for (const auto index : order) {
        auto& current = scripts[index];
        if (!current.address)
            continue;
        const auto& descriptor = g_scripts[index];
        switch (inspect(current.address, descriptor)) {
        case ScriptState::Unknown:
        case ScriptState::Mixed:
            current = {};
            break;
        case ScriptState::Patched:
            current.patched = true;
            break;
        case ScriptState::Original:
            if (current.patched) {
                current.patched = false;
                current.ready_at = now + 5000;
            }
            if (now >= current.ready_at && (index != shared_script || scripts[native_script].patched)) {
                current.patched = commit_script(current.address, descriptor);
                current.ready_at = now + 5000;
                if (current.patched)
                    say("Outfit slots enabled in %s", descriptor.name);
            }
            break;
        }
    }
}

DWORD WINAPI run(void*) {
    if (!hook_engine())
        return 0;
    Scripts scripts{};
    OutfitPages pages;
    ULONGLONG registry_at{}, scan_at{}, wide_at{}, fine_at{}, catalog_at{};
    auto waiting_since = GetTickCount64();
    for (;; Sleep(100)) {
        const auto now = GetTickCount64();
        if (!engine_slots_ready.load(std::memory_order_acquire)) {
            waiting_since = now;
            continue;
        }
        update_scripts(scripts, now);
        if (missing(scripts)) {
            const auto early = now - waiting_since < 300000;
            if (now >= registry_at) {
                registry_at = now + 1000;
                find_registered(scripts, now);
            }
            uintptr_t lower = 0x1000000000ULL, upper = 0x4000000000ULL;
            const auto tracked = std::ranges::find_if(scripts, [](const auto& script) { return script.address != nullptr; });
            if (tracked != scripts.end()) {
                const auto address = reinterpret_cast<uintptr_t>(tracked->address);
                constexpr uintptr_t span = 0x800000000ULL;
                lower = address > span + 0x10000 ? address - span : 0x10000;
                upper = address + span;
            }
            if (missing(scripts) && now >= scan_at) {
                scan_at = now + (early ? 3000 : 20000);
                scan(scripts, lower, upper, 0x10000);
            }
            if (missing(scripts) && now >= wide_at) {
                wide_at = now + (early ? 15000 : 60000);
                scan(scripts, 0x10000, 0x7FFFFFFF0000ULL, 0x10000);
            }
            if (missing(scripts) && scripts[shared_script].address && now >= fine_at) {
                fine_at = now + 180000;
                scan(scripts, lower, upper, 0x1000);
            }
        }
        if (scripts[shared_script].patched && scripts[native_script].patched && now >= catalog_at) {
            catalog_at = now + 1000;
            try {
                pages.update(now);
            } catch (const std::bad_alloc&) {
                say("Outfit rows: catalogue allocation failed");
            }
        }
    }
}
}

bool start(uintptr_t image, unsigned limit) {
    const auto total = std::clamp(limit, 10u, 31u);
    if (!image || total <= stock_count)
        return false;
    g_game = reinterpret_cast<u8*>(image);
    requested = total - stock_count;
    g_limit = static_cast<u32>(configured_ids().back()) + 1;
    prepare();
    log_path = log_file(L"saved_outfits.log");
    const auto thread = CreateThread(nullptr, 0, run, nullptr, 0, nullptr);
    if (!thread)
        return false;
    CloseHandle(thread);
    return true;
}
}

bool start_saved_outfits(uintptr_t image, unsigned limit) {
    return wardrobe::saved_outfits::start(image, limit);
}
