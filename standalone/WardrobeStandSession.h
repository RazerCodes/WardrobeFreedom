#pragma once

#include <atomic>
#include <cstdint>

namespace wardrobe {

// The wardrobe and the mirror share the Shop_Menu binding. The native
// WardrobeStand lifecycle identifies which interaction owns the binding.
class WardrobeStandSession {
public:
    static constexpr uint32_t opened = 0xB71BAED6;
    static constexpr uint32_t closed = 0x850D1803;
    static constexpr uint32_t wardrobe = 0xCC1D5E76;

    void observe(uint32_t event, uint32_t stand, uint32_t now) {
        if (event == opened)
            session_.store(stand == wardrobe ? uint64_t(now) << 32 : 0, std::memory_order_release);
        else if (event == closed && stand == wardrobe)
            clear();
    }

    uint32_t context(uint32_t binding, uint32_t now) {
        auto session = session_.load(std::memory_order_acquire);
        if (!session)
            return 0;
        const auto bound = static_cast<uint32_t>(session);
        if (bound) {
            if (bound == binding)
                return bound;
            session_.compare_exchange_strong(session, 0, std::memory_order_acq_rel);
            return 0;
        }
        // Opening can reach the binding registry a few frames after the event.
        const auto age = now - static_cast<uint32_t>(session >> 32);
        if (age > 2500) {
            session_.compare_exchange_strong(session, 0, std::memory_order_acq_rel);
            return 0;
        }
        return binding && session_.compare_exchange_strong(session, session | binding, std::memory_order_acq_rel)
            ? binding : 0;
    }

    bool engaged() const { return session_.load(std::memory_order_acquire) != 0; }
    void clear() { session_.store(0, std::memory_order_release); }

private:
    std::atomic<uint64_t> session_{};
};

}
