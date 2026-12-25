#pragma once

#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <string>
#include <vector>

namespace wardrobe {

// The clothes a player took off, kept across restarts and character switches.
// Entries belong to a character, the outfit slot worn and one region. No ped handles are stored.
class RemovedClothes {
public:
    struct Entry {
        uint32_t character{};
        uint32_t outfit{};
        uint32_t region{}; // 0 upper, 1 lower
        uint32_t layers{};
        std::vector<uint64_t> items;
    };

    void open(std::filesystem::path file) {
        path_ = std::move(file);
        entries_.clear();
        dirty_ = false;
        std::ifstream input(path_);
        std::string line;
        if (!input || !std::getline(input, line) || line.rfind(header, 0) != 0)
            return;
        while (entries_.size() < limit && std::getline(input, line)) {
            std::istringstream fields(line);
            Entry entry;
            fields >> std::hex >> entry.character >> entry.outfit >> entry.region >> entry.layers;
            if (!fields || !entry.character || !entry.outfit || entry.region > 1 || entry.layers > 7)
                continue;
            uint64_t item{};
            while (entry.items.size() < item_limit && fields >> item)
                if (item)
                    entry.items.push_back(item);
            // A damaged entry is dropped as a whole, never restored in part.
            if (entry.items.empty() || !fields.eof())
                continue;
            entries_.push_back(std::move(entry));
        }
    }

    void remember(Entry entry) {
        if (entry.items.empty())
            return;
        std::erase_if(entries_, [&](const Entry& old) {
            return old.character == entry.character && old.outfit == entry.outfit && old.region == entry.region;
        });
        if (entries_.size() >= limit)
            entries_.erase(entries_.begin());
        entries_.push_back(std::move(entry));
        dirty_ = true;
    }

    const Entry* find(uint32_t character, uint32_t outfit, uint32_t region) const {
        const auto found = std::find_if(entries_.begin(), entries_.end(), [&](const Entry& entry) {
            return entry.character == character && entry.outfit == outfit && entry.region == region;
        });
        return found == entries_.end() ? nullptr : &*found;
    }

    bool empty() const { return entries_.empty(); }

    // Called from the tick, never from a game hook. False only when writing failed.
    bool flush() {
        if (!dirty_)
            return true;
        dirty_ = false; // one attempt per change, so a read-only folder is not hammered
        if (path_.empty())
            return false;
        auto temporary = path_;
        temporary += L".tmp";
        std::ofstream out(temporary, std::ios::trunc);
        out << header << '\n' << std::hex << std::uppercase;
        for (const auto& entry : entries_) {
            out << entry.character << ' ' << entry.outfit << ' ' << entry.region << ' ' << entry.layers;
            for (const auto item : entry.items)
                out << ' ' << item;
            out << '\n';
        }
        out.close();
        if (out && MoveFileExW(temporary.c_str(), path_.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            return true;
        DeleteFileW(temporary.c_str());
        return false;
    }

private:
    static constexpr const char* header = "removed-clothes 1";
    static constexpr size_t limit = 64;
    static constexpr size_t item_limit = 128;
    std::filesystem::path path_;
    std::vector<Entry> entries_;
    bool dirty_{};
};

// "<plugin name>.removed.txt" next to the plugin this code is linked into.
inline std::filesystem::path removed_clothes_file() {
    static const int anchor = 0;
    HMODULE module{};
    wchar_t path[32768]{};
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<const wchar_t*>(&anchor), &module))
        return {};
    const auto length = GetModuleFileNameW(module, path, static_cast<DWORD>(std::size(path)));
    if (!length || length >= std::size(path))
        return {};
    return std::filesystem::path(path).replace_extension(L".removed.txt");
}

} // namespace wardrobe
