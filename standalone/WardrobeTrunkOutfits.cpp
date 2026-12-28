#include "WardrobeDataFolder.h"

#include <windows.h>
#include <psapi.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>

#if __has_include(<vise/script_program_1021.hpp>)
#include <vise/script_program_1021.hpp>
#endif

namespace wardrobe::trunk {
namespace {
#include "../third_party/trunk-outfits/trunk_sites.h"

constexpr uintptr_t CODE = 0x180;
const uintptr_t FIRST = CODE + g_blocks[0].code;
const uintptr_t SPAN = CODE + g_blocks[std::size(g_blocks) - 1].code + g_blocks[std::size(g_blocks) - 1].len;
constexpr unsigned accessory_capacity = 3;
constexpr ULONGLONG settle_ms = 5000;
constexpr size_t maximum_copies = 8;
using Bytes = std::array<unsigned char, 256>;
enum class ScriptState { Unknown, Original, Patched, Mixed };

uintptr_t image{};
unsigned slots{};
std::atomic<int> active_limit{};
std::filesystem::path log_path;
std::array<unsigned char, 8> save_counter_operand{};

void log(const char* message, const void* address = nullptr) {
    FILE* file{};
    if (_wfopen_s(&file, log_path.c_str(), L"a") == 0) {
        if (address)
            std::fprintf(file, "%s at %p\n", message, address);
        else
            std::fprintf(file, "%s\n", message);
        std::fclose(file);
    }
}

bool peek(const void* from, void* to, size_t size) {
    SIZE_T read{};
    return ReadProcessMemory(GetCurrentProcess(), from, to, size, &read) && read == size;
}

uint64_t fingerprint(const unsigned char* bytes, unsigned size) {
    uint64_t value = 0xcbf29ce484222325ULL;
    for (unsigned index = 0; index < size; ++index)
        value = (value ^ bytes[index]) * 0x100000001b3ULL;
    return value;
}

void fill_block(Bytes& bytes, const Block& block) {
    for (unsigned index = block.first; index < block.first + block.count; ++index)
        bytes[g_patches[index].pos] = g_patches[index].val;
    if (block.n >= 0)
        bytes[block.n] = g_enc_u8[slots];
    if (block.a >= 0)
        bytes[block.a] = g_enc_u8[accessory_capacity];
    if (block.w >= 0)
        std::memcpy(bytes.data() + block.w, save_counter_operand.data(), save_counter_operand.size());
}

ScriptState inspect(const unsigned char* base) {
    bool original = false;
    bool modified = false;
    for (const auto& block : g_blocks) {
        Bytes observed{};
        if (!peek(base + CODE + block.code, observed.data(), block.len))
            return ScriptState::Unknown;
        const bool stock = fingerprint(observed.data(), block.len) == block.hash;
        auto desired = observed;
        fill_block(desired, block);
        const bool installed = desired == observed;
        if (!stock && !installed)
            return ScriptState::Unknown;
        original |= stock && !installed;
        modified |= installed && !stock;
    }
    if (!modified)
        return ScriptState::Original;
    return original ? ScriptState::Mixed : ScriptState::Patched;
}

constexpr uint32_t shared_hash = 0x08D17348;

struct ScriptCopy {
    unsigned char* base{};
    ScriptState state{};
    ULONGLONG since{};
    bool reported{};
};

bool install_capacity(unsigned char* base) {
    std::array<Bytes, std::size(g_blocks)> pending{};
    if (inspect(base) != ScriptState::Original)
        return false;
    for (size_t index = 0; index < pending.size(); ++index) {
        const auto& block = g_blocks[index];
        auto& bytes = pending[index];
        if (!peek(base + CODE + block.code, bytes.data(), block.len))
            return false;
        auto updated = bytes;
        fill_block(updated, block);
        if (fingerprint(bytes.data(), block.len) != block.hash && bytes != updated)
            return false;
        bytes = updated;
    }
    __try {
        for (size_t index = 0; index < pending.size(); ++index)
            std::memcpy(base + CODE + g_blocks[index].code, pending[index].data(), g_blocks[index].len);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return inspect(base) == ScriptState::Patched;
}

unsigned char* registered_shared() {
#if __has_include(<vise/script_program_1021.hpp>)
    const auto program = vise::core::loaded_program_1021(image, shared_hash);
    uintptr_t code{};
    uint32_t size{};
    if (program && peek(reinterpret_cast<const void*>(program + 0xE8), &code, sizeof code) &&
        peek(reinterpret_cast<const void*>(program + 0xF8), &size, sizeof size) &&
        code > CODE && size >= SPAN - CODE) {
        auto* const base = reinterpret_cast<unsigned char*>(code - CODE);
        if (inspect(base) != ScriptState::Unknown)
            return base;
    }
#endif
    return nullptr;
}

// A runner can map scripts outside the known title registry. Inspect only
// committed resident candidates, and leave ambiguous copies alone.
unsigned char* find_resident_script(uintptr_t stride) {
    std::array<PSAPI_WORKING_SET_EX_INFORMATION, 512> batch{};
    size_t used{};
    unsigned batches{};
    unsigned char* original{};
    unsigned char* installed{};
    bool ambiguous_original{};
    bool ambiguous_installed{};
    auto collect = [&] {
        if (used && K32QueryWorkingSetEx(GetCurrentProcess(), batch.data(),
                                        static_cast<DWORD>(used * sizeof(batch[0])))) {
            for (size_t index = 0; index < used; ++index) {
                if (!batch[index].VirtualAttributes.Valid)
                    continue;
                auto* candidate = static_cast<unsigned char*>(batch[index].VirtualAddress) - FIRST;
                Bytes prefix{};
                const auto& first = g_blocks[0];
                if (!peek(candidate + FIRST, prefix.data(), first.len))
                    continue;
                auto desired = prefix;
                fill_block(desired, first);
                if (prefix != desired && fingerprint(prefix.data(), first.len) != first.hash)
                    continue;
                switch (inspect(candidate)) {
                case ScriptState::Original:
                    ambiguous_original |= original && original != candidate;
                    original = candidate;
                    break;
                case ScriptState::Patched:
                    ambiguous_installed |= installed && installed != candidate;
                    installed = candidate;
                    break;
                default:
                    break;
                }
            }
        }
        used = 0;
    };

    uintptr_t start{}, end{};
    MEMORY_BASIC_INFORMATION memory{};
    constexpr DWORD readable = PAGE_READWRITE | PAGE_READONLY | PAGE_WRITECOPY |
                               PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    for (uintptr_t position = 0x10000;
         VirtualQuery(reinterpret_cast<const void*>(position), &memory, sizeof memory);) {
        const auto first = reinterpret_cast<uintptr_t>(memory.BaseAddress);
        const auto next = first + memory.RegionSize;
        if (next <= position)
            break;
        position = next;
        const bool candidate_region = memory.State == MEM_COMMIT && memory.Type != MEM_IMAGE &&
            (memory.Protect & readable) && !(memory.Protect & (PAGE_GUARD | PAGE_NOCACHE | PAGE_WRITECOMBINE));
        if (!candidate_region) {
            start = end = 0;
            continue;
        }
        if (first != end)
            start = (first + stride - 1) & ~(stride - 1);
        end = next;
        while (start + SPAN <= end) {
            batch[used++].VirtualAddress = reinterpret_cast<void*>(start + FIRST);
            start += stride;
            if (used == batch.size()) {
                collect();
                if (++batches % 32 == 0)
                    Sleep(1);
            }
        }
    }
    collect();
    if (original)
        return ambiguous_original ? nullptr : original;
    return ambiguous_installed ? nullptr : installed;
}

void observe(ScriptCopy& copy, ULONGLONG now) {
    const auto current = inspect(copy.base);
    if (current != copy.state) {
        copy.state = current;
        copy.since = now;
        copy.reported = false;
        return;
    }
    if (current == ScriptState::Original && now - copy.since >= settle_ms) {
        const bool installed = install_capacity(copy.base);
        copy.state = inspect(copy.base);
        copy.since = now;
        log(installed ? "Vehicle wardrobe capacity applied" : "Vehicle wardrobe write could not be verified",
            copy.base);
    } else if (current == ScriptState::Mixed && !copy.reported && now - copy.since >= 10000) {
        copy.reported = true;
        log("Partial vehicle script change detected", copy.base);
    }
}
}

extern "C" __declspec(dllexport) volatile LONG g_lines[2] = {-1, -1};

namespace {
void report_save_lines() {
    static std::array<LONG, 2> previous{-1, -1};
    static std::array<LONG, 2> reported{};
    const std::array<LONG, 2> observed{g_lines[0], g_lines[1]};
    if (observed[0] < 0 && observed[1] < 0)
        return;
    if (observed != previous) {
        previous = observed;
        return;
    }
    LONG first = (std::min)(observed[0], observed[1]) + 1;
    LONG second = (std::max)(observed[0], observed[1]) + 1 - first;
    const std::array<LONG, 2> counts = observed[0] < observed[1] ? std::array{first, second}
                                                               : std::array{second, first};
    g_lines[0] = g_lines[1] = -1;
    previous = {-1, -1};
    if (reported != counts) {
        reported = counts;
        char message[128]{};
        std::snprintf(message, sizeof message, "Vehicle outfit save: %ld Lucia lines, %ld Jason lines",
                      counts[0], counts[1]);
        log(message);
    }
}

DWORD WINAPI run(void*) {
    std::array<ScriptCopy, maximum_copies> copies{};
    copies[0].base = reinterpret_cast<unsigned char*>(0x230A000000ULL);
    const auto started = GetTickCount64();
    auto last_seen = started;
    auto registry_at = started;
    auto scan_at = started;
    auto fine_at = started + 30000;
    bool warned{};
    for (;;) {
        const auto now = GetTickCount64();
        report_save_lines();
        bool found = false;
        bool waiting = false;
        bool patched = false;
        for (auto& copy : copies) {
            if (!copy.base)
                continue;
            observe(copy, now);
            found |= copy.state != ScriptState::Unknown;
            waiting |= copy.state == ScriptState::Original;
            patched |= copy.state == ScriptState::Patched;
        }
        active_limit.store(patched ? static_cast<int>(slots) : 0, std::memory_order_relaxed);
        if (found)
            last_seen = now;
        if (!waiting) {
            unsigned char* candidate{};
            if (now >= registry_at) {
                registry_at = now + 2000;
                candidate = registered_shared();
            }
            if (!candidate && now >= scan_at) {
                scan_at = now + (found ? 60000 : 5000);
                candidate = find_resident_script(0x10000);
            }
            if (!candidate && !found && now >= fine_at) {
                fine_at = now + 60000;
                candidate = find_resident_script(0x1000);
            }
            if (candidate) {
                const auto tracked = std::ranges::find(copies, candidate, &ScriptCopy::base);
                if (tracked == copies.end()) {
                    auto slot = std::ranges::find(copies.begin() + 1, copies.end(),
                                                  ScriptState::Unknown, &ScriptCopy::state);
                    if (slot == copies.end())
                        slot = copies.end() - 1;
                    *slot = {candidate};
                }
            }
        }
        if (!warned && !found && last_seen == started && now - started >= 180000) {
            warned = true;
            log("Vehicle outfit script is not loaded");
        }
        Sleep(waiting ? 20 : 250);
    }
}
}

bool start(uintptr_t title, unsigned limit) {
    if (!title)
        return false;
    image = title;
    slots = std::clamp(limit, 5u, 200u);
    log_path = log_file(L"trunk_outfits.log");
    const auto address = reinterpret_cast<uintptr_t>(&g_lines[0]);
    constexpr std::array<unsigned char, 8> operand_masks{0x85, 0x94, 0xA7, 0xB6, 0xC1, 0xD0, 0xE3, 0xF2};
    for (size_t index = 0; index < save_counter_operand.size(); ++index)
        save_counter_operand[index] = g_enc_u8[(address >> (8 * index)) & 255] ^
                                      operand_masks.front() ^ operand_masks[index];
    const auto thread = CreateThread(nullptr, 0, run, nullptr, 0, nullptr);
    if (!thread)
        return false;
    CloseHandle(thread);
    return true;
}

int current_limit() noexcept { return active_limit.load(std::memory_order_relaxed); }
}

bool start_trunk_outfits(uintptr_t image, unsigned limit) { return wardrobe::trunk::start(image, limit); }
int active_trunk_outfit_limit() noexcept { return wardrobe::trunk::current_limit(); }
