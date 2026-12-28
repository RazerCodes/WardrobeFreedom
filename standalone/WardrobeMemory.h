#pragma once

#include "WardrobeGameUi.h"

#include <algorithm>
#include <array>
#include <string_view>
#include <cstdint>
#include <optional>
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

    void load(std::string_view blob) {
        entries_.clear();
        dirty_ = false;
        std::istringstream input{std::string(blob)};
        std::string line;
        if (!input || !std::getline(input, line) || line != header)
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

    static constexpr uint32_t capacity = 4096;

    std::string serialize() const {
        std::string blob = header;
        blob += '\n';
        // Evict old entries as whole records. A single record fits in one payload.
        std::vector<std::string> rows;
        size_t length = blob.size();
        for (auto it = entries_.rbegin(); it != entries_.rend(); ++it) {
            std::ostringstream out;
            out << std::hex << it->character << ' ' << it->outfit << ' ' << it->region << ' ' << it->layers;
            for (const auto item : it->items)
                out << ' ' << item;
            out << '\n';
            auto row = out.str();
            if (length + row.size() > capacity)
                break;
            length += row.size();
            rows.push_back(std::move(row));
        }
        blob.reserve(length);
        for (auto it = rows.rbegin(); it != rows.rend(); ++it)
            blob += *it;
        return blob;
    }

    bool dirty() const { return dirty_; }
    void saved() { dirty_ = false; }

private:
    static constexpr const char* header = "removed-clothes 1";
    static constexpr size_t limit = 64;
    static constexpr size_t item_limit = 128;
    std::vector<Entry> entries_;
    bool dirty_{};
};

// The host advances the generation whenever the story loads a save.  An unread
// payload cannot be migrated from the global v1.2 file or overwritten.
class OutfitSave {
public:
    explicit OutfitSave(const char* key = "WardrobeFreedom.RemovedClothes") : name(key) {}
    bool available() const { return available_; }

    template <typename State>
    bool poll(const vise_gameui_api_v1& ui, State& clothes) {
        std::array<char, State::capacity> buffer{};
        uint64_t generation{};
        uint32_t size{};
        int32_t present{};
        if (!ui.save_data_get ||
            ui.save_data_get(ui.ctx, name, &generation, buffer.data(),
                             State::capacity, &size, &present) != VISE_OK ||
            size > buffer.size())
            return false;
        const bool available = present >= 0;
        if (seen_ && generation == generation_ && available == available_)
            return false;
        generation_ = generation;
        seen_ = true;
        available_ = available;
        clothes.load(present == 1 ? std::string_view(buffer.data(), size) : std::string_view{});
        return true;
    }

    template <typename State>
    void publish(const vise_gameui_api_v1& ui, State& clothes) const {
        if (!available_ || !clothes.dirty() || !ui.save_data_set)
            return;
        const auto blob = clothes.serialize();
        if (ui.save_data_set(ui.ctx, name, generation_, blob.data(),
                             static_cast<uint32_t>(blob.size())) == VISE_OK)
            clothes.saved();
    }

private:
    const char* name;
    uint64_t generation_{};
    bool seen_{};
    bool available_{};
};

// Each story save keeps one accepted shower selection per original character.
// Zero is an explicit smooth selection, distinct from an absent preference.
class GroomingPreferences {
public:
    static constexpr uint32_t capacity = 64;
    static constexpr uint32_t unset = UINT32_MAX;
    void load(std::string_view blob) {
        values_ = {unset, unset};
        dirty_ = false;
        std::istringstream input{std::string(blob)};
        unsigned version{};
        std::array<uint32_t, 2> data{};
        if (input >> version >> std::hex >> data[0] >> data[1] && version == 1)
            values_ = data;
    }

    std::optional<uint32_t> get(bool jason) const {
        const auto value = values_[jason];
        return value == unset ? std::nullopt : std::optional<uint32_t>{value};
    }

    void remember(bool jason, uint32_t item) {
        if (values_[jason] != item) {
            values_[jason] = item;
            dirty_ = true;
        }
    }

    std::string serialize() const {
        std::ostringstream out;
        out << "1 " << std::hex << values_[0] << ' ' << values_[1];
        return out.str();
    }

    bool dirty() const { return dirty_; }
    void saved() { dirty_ = false; }

private:
    std::array<uint32_t, 2> values_{unset, unset};
    bool dirty_{};
};

// One explicit state per character. Its item hash identifies the hairstyle.
class HairPreferences {
public:
    struct Choice {
        uint32_t item{}, state{}, loose{};
        bool operator==(const Choice&) const = default;
    };

    static constexpr uint32_t capacity = 96;

    void load(std::string_view blob) {
        choices_ = {};
        dirty_ = false;
        std::istringstream input{std::string(blob)};
        unsigned version{};
        std::array<Choice, 2> data{};
        if (!(input >> version) || version != 1)
            return;
        for (auto& choice : data) {
            if (!(input >> std::hex >> choice.item >> choice.state >> choice.loose))
                return;
            if (!choice.item || !choice.state)
                choice = {};
        }
        choices_ = data;
    }

    Choice get(bool jason, uint32_t item) const {
        const auto choice = choices_[jason];
        return item && choice.item == item ? choice : Choice{};
    }

    bool empty() const { return !choices_[0].item && !choices_[1].item; }

    void remember(bool jason, Choice choice) {
        if (choice.item && choice.state && choices_[jason] != choice) {
            choices_[jason] = choice;
            dirty_ = true;
        }
    }

    std::string serialize() const {
        std::ostringstream out;
        out << "1" << std::hex;
        for (const auto& choice : choices_)
            out << ' ' << choice.item << ' ' << choice.state << ' ' << choice.loose;
        return out.str();
    }

    bool dirty() const { return dirty_; }
    void saved() { dirty_ = false; }

private:
    std::array<Choice, 2> choices_{};
    bool dirty_{};
};

} // namespace wardrobe
