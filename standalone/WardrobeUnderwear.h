#pragma once

#include <cstdint>
#include <sstream>
#include <string>
#include <string_view>

namespace wardrobe {
inline constexpr uint32_t lucia_underwear_preview = 0x89DB5AEC;
inline constexpr uint32_t lucia_underwear_slot = 0x9D26590D;
// Original outfit kits, absent from the VISE shop inventory catalog.
inline constexpr uint32_t lucia_stock_bra = 0x39D4343A;
inline constexpr uint32_t lucia_stock_underwear = 0x68B65F37;

struct UnderwearPieces {
    uint64_t upper{};
    uint64_t lower{};

    explicit operator bool() const { return upper && lower && upper != lower; }
    bool operator==(const UnderwearPieces&) const = default;
};

class UnderwearPreference {
public:
    static constexpr uint32_t capacity = 64;
    void load(std::string_view blob) {
        enabled_ = dirty_ = false;
        pieces_ = {};
        std::istringstream input{std::string(blob)};
        unsigned version{}, enabled{};
        UnderwearPieces pieces;
        if (input >> version >> enabled >> std::hex >> pieces.upper >> pieces.lower &&
            version == 1 && enabled <= 1) {
            enabled_ = enabled != 0;
            if (pieces)
                pieces_ = pieces;
        }
    }

    bool enabled() const { return enabled_; }
    UnderwearPieces pieces() const { return pieces_; }

    void toggle() {
        enabled_ = !enabled_;
        dirty_ = true;
    }

    void remember(UnderwearPieces pieces) {
        if (pieces && pieces_ != pieces) {
            pieces_ = pieces;
            dirty_ = true;
        }
    }

    bool matches(uint32_t worn, UnderwearPieces pieces) const {
        return enabled_ && worn == lucia_underwear_slot && pieces && pieces_ == pieces;
    }

    std::string serialize() const {
        std::ostringstream stream;
        stream << "1 " << enabled_ << ' ' << std::hex << pieces_.upper << ' ' << pieces_.lower;
        return stream.str();
    }

    bool dirty() const { return dirty_; }
    void saved() { dirty_ = false; }

private:
    UnderwearPieces pieces_{};
    bool enabled_{};
    bool dirty_{};
};
}
