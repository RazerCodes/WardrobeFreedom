#include "WardrobeBodyShape.h"
#include "WardrobeOutfitAction.h"

#include <windows.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <optional>
#include <vector>

namespace wardrobe {
namespace {
constexpr uint64_t lucia_model = 0x6B13B6B43F959856ull;
constexpr uintptr_t model_bitmap_rva = 0x076D5CC0;
constexpr uintptr_t model_table_rva = 0x076D5C98;
constexpr uintptr_t model_stride_rva = 0x076D5CA0;
constexpr uintptr_t rig_slot_rva = 0x0A95DF30;
constexpr uint32_t body_group = 0x2DEEFADD;
// The native Lucia torso channels.
constexpr std::array<uint32_t, 3> bust_controls{0x377B0101, 0x8A7D0C78, 0x48F90678};
constexpr auto control_count = bust_controls.size();
using Targets = std::array<std::optional<float>, control_count>;

struct RigInput {
    uint32_t name;
    uint32_t group;
    uint16_t reserved;
    uint16_t register_index;
};
static_assert(sizeof(RigInput) == 12);

struct RigIdentity {
    uintptr_t ped{};
    uintptr_t rig{};
    uintptr_t program{};
    uintptr_t registers{};
    uintptr_t table{};
    uint32_t count{};
    bool operator==(const RigIdentity&) const = default;
};

struct DrivenRig {
    RigIdentity id{};
    uint64_t model{};
    std::array<uintptr_t, control_count> addresses{};
    std::array<float, control_count> original{};
    Targets written;
    uintptr_t first_address{};
    std::vector<float> sample;
    std::optional<LuciaBustOptions> last_confirmed;
};

DrivenRig active;
DrivenRig preview;
std::vector<RigInput> inputs;

bool read_bytes(uintptr_t address, void* value, size_t size) {
    if (address < 0x10000 || address > 0x7FFFFFFFFFFFull)
        return false;
    SIZE_T actual{};
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address),
                             value, size, &actual) && actual == size;
}

template <typename T>
bool read(uintptr_t address, T& value) {
    return read_bytes(address, &value, sizeof(value));
}

bool write_float(uintptr_t address, float value) {
    SIZE_T actual{};
    return WriteProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(address),
                              &value, sizeof(value), &actual) && actual == sizeof(value);
}

uint64_t ped_model(uintptr_t image, uintptr_t ped) {
    uintptr_t draw{}, bitmap{}, table{}, model_info{};
    uint32_t index{}, stride{};
    uint8_t used{};
    uint64_t key{};
    if (!ped || !read(ped + 0x20, draw) || !read(draw + 0x5C, index))
        return 0;
    index &= 0x3FFFFF;
    if (index == 0x3FFFFF ||
        !read(image + model_bitmap_rva, bitmap) || !read(bitmap + index / 8, used) ||
        !(used & (1u << (index % 8))) ||
        !read(image + model_table_rva, table) ||
        !read(image + model_stride_rva, stride) || stride < 8 || stride > 128 ||
        !read(table + static_cast<uintptr_t>(index) * stride, model_info) ||
        !read(model_info + 0x60, key))
        return 0;
    return key;
}

bool describe_rig(uintptr_t ped, uintptr_t rig, RigIdentity& id) {
    std::array<uint8_t, 2> status{};
    id = {};
    id.ped = ped;
    id.rig = rig;
    return rig && read(rig + 0xE8, status) && status[0] == 1 && status[1] == 1 &&
           read(rig + 0x70, id.program) && read(rig + 0x68, id.registers) && id.registers &&
           read(id.program, id.table) && read(id.program + 0x30, id.count) &&
           id.count > 0 && id.count <= 32768;
}

bool identify(uintptr_t image, uintptr_t ped, uint64_t model, RigIdentity& id) {
    uintptr_t container{}, rig{};
    uint8_t slot{}, index{};
    return model && ped_model(image, ped) == model &&
           read(ped + 0xD8, container) &&
           read(image + rig_slot_rva, slot) && slot <= 31 &&
           read(container + 0xC0 + slot, index) && index <= 24 &&
           read(container + 0x10 + static_cast<uintptr_t>(index) * 8, rig) &&
           describe_rig(ped, rig, id);
}

bool identify_bound_preview(uintptr_t image, const DrivenRig& guard, RigIdentity& live) {
    const auto& expected = guard.id;
    uintptr_t container{};
    if (!guard.model || ped_model(image, expected.ped) != guard.model ||
        !read(expected.ped + 0xD8, container))
        return false;
    std::array<uintptr_t, 25> rigs{};
    if (!read(container + 0x10, rigs))
        return false;
    for (const auto candidate : rigs)
        if (candidate == expected.rig)
            return describe_rig(expected.ped, candidate, live);
    return false;
}

void replace_binding(DrivenRig& previous, DrivenRig next) {
    if (previous.id.ped == next.id.ped && previous.model == next.model) {
        next.last_confirmed = previous.last_confirmed;
        if (previous.id.rig == next.id.rig && previous.id.program == next.id.program &&
            previous.id.table == next.id.table && previous.id.registers == next.id.registers) {
            for (size_t i = 0; i < control_count; ++i) {
                if (previous.addresses[i] == next.addresses[i] && previous.written[i]) {
                    next.original[i] = previous.original[i];
                    next.written[i] = previous.written[i];
                }
            }
        }
    }
    previous = std::move(next);
}

bool bind(const RigIdentity& id, uint64_t model, DrivenRig& result) {
    DrivenRig next{};
    next.id = id;
    next.model = model;
    if (result.model == model && result.id.program == id.program &&
        result.id.table == id.table && result.id.count == id.count) {
        for (size_t i = 0; i < control_count; ++i) {
            if (result.addresses[i])
                next.addresses[i] = id.registers + (result.addresses[i] - result.id.registers);
        }
    } else {
        inputs.resize(id.count);
        if (!read_bytes(id.table, inputs.data(), inputs.size() * sizeof(RigInput)))
            return false;
        for (const auto& entry : inputs) {
            if (entry.group != body_group)
                continue;
            for (size_t i = 0; i < control_count; ++i) {
                if (entry.name != bust_controls[i])
                    continue;
                const auto address = id.registers + static_cast<uintptr_t>(entry.register_index) * sizeof(float);
                if (next.addresses[i] || std::ranges::find(next.addresses, address) != next.addresses.end())
                    return false;
                next.addresses[i] = address;
            }
        }
    }
    auto minimum = UINTPTR_MAX;
    uintptr_t maximum{};
    for (const auto address : next.addresses) {
        if (!address)
            continue;
        minimum = std::min(minimum, address);
        maximum = std::max(maximum, address);
    }
    if (!maximum)
        return false;
    next.first_address = minimum;
    next.sample.resize((maximum - minimum) / sizeof(float) + 1);
    replace_binding(result, std::move(next));
    return true;
}

size_t matching_controls(const DrivenRig& rig, const Targets& targets) {
    size_t matches{};
    for (size_t i = 0; i < control_count; ++i)
        matches += rig.addresses[i] && targets[i].has_value();
    return matches;
}

// The display ped can use a different local slot. Prefer the normal actor
// slot when it contains every requested control. Otherwise require a single
// best matching rig on that same verified model.
bool bind_preview(uintptr_t image, uintptr_t ped, uint64_t model,
                  const Targets& targets, DrivenRig& result) {
    uintptr_t container{};
    if (!model || ped_model(image, ped) != model || !read(ped + 0xD8, container))
        return false;
    const auto expected = static_cast<size_t>(std::ranges::count_if(targets, [](const auto& value) {
        return value.has_value();
    }));
    if (!expected)
        return false;
    RigIdentity normal{};
    DrivenRig found{};
    if (identify(image, ped, model, normal) && bind(normal, model, found) &&
        matching_controls(found, targets) == expected) {
        replace_binding(result, std::move(found));
        return true;
    }

    std::array<uintptr_t, 25> rigs{};
    if (!read(container + 0x10, rigs))
        return false;
    size_t best{};
    bool tied{};
    for (const auto address : rigs) {
        RigIdentity id{};
        if (!address || address == found.id.rig || !describe_rig(ped, address, id))
            continue;
        DrivenRig candidate{};
        if (!bind(id, model, candidate))
            continue;
        const auto count = matching_controls(candidate, targets);
        if (count > best) {
            found = std::move(candidate);
            best = count;
            tied = false;
        } else if (count && count == best) {
            tied = true;
        }
    }
    if (!best || tied)
        return false;
    replace_binding(result, std::move(found));
    return true;
}

bool read_finite(uintptr_t address, float& value) {
    return read(address, value) && std::isfinite(value) && std::abs(value) <= 100.0f;
}

void restore(uintptr_t image, DrivenRig& rig) {
    RigIdentity live{};
    const auto still_owned = &rig == &preview ? identify_bound_preview(image, rig, live)
                                              : identify(image, rig.id.ped, rig.model, live);
    if (still_owned && live == rig.id) {
        for (size_t i = 0; i < rig.addresses.size(); ++i) {
            float value{};
            if (rig.written[i] && read_finite(rig.addresses[i], value) && value == *rig.written[i])
                write_float(rig.addresses[i], rig.original[i]);
        }
    }
    const auto reported = rig.last_confirmed;
    rig = {};
    rig.last_confirmed = reported;
}

bool read_registers(DrivenRig& rig) {
    return read_bytes(rig.first_address, rig.sample.data(), rig.sample.size() * sizeof(float));
}

bool register_value(const DrivenRig& rig, size_t index, float& value) {
    const auto address = rig.addresses[index];
    if (!address)
        return false;
    value = rig.sample[(address - rig.first_address) / sizeof(float)];
    return std::isfinite(value) && std::abs(value) <= 100.f;
}

Targets update_rig(vise::Host host, uintptr_t image, DrivenRig& rig, uintptr_t ped,
                   uint64_t model, const LuciaBustOptions& options, const Targets* player_targets) {
    static uintptr_t last_preview_attempt{};
    static ULONGLONG next_preview_attempt{};
    RigIdentity id{};
    if (player_targets) {
        const auto expected = static_cast<size_t>(std::ranges::count_if(*player_targets, [](const auto& value) {
            return value.has_value();
        }));
        if (rig.id.ped && (rig.id.ped != ped || rig.model != model))
            restore(image, rig);
        if (!ped || !expected)
            return {};
        if (rig.id.ped != ped || !identify_bound_preview(image, rig, id) || id != rig.id ||
            (rig.last_confirmed != options && matching_controls(rig, *player_targets) < expected)) {
            const auto now = GetTickCount64();
            if (ped == last_preview_attempt && now < next_preview_attempt)
                return {};
            last_preview_attempt = ped;
            next_preview_attempt = now + 50;
            if (!bind_preview(image, ped, model, *player_targets, rig))
                return {};
            id = rig.id;
        }
    } else {
        if (!identify(image, ped, model, id)) {
            if (rig.id.ped && (rig.id.ped != ped || rig.model != model))
                restore(image, rig);
            return {};
        }
        if (rig.id != id || rig.model != model) {
            if (rig.id.ped && (rig.id.ped != ped || rig.model != model))
                restore(image, rig);
            if (!bind(id, model, rig))
                return {};
        }
    }

    if (!read_registers(rig))
        return {};
    RigIdentity current{};
    const auto live = player_targets ? identify_bound_preview(image, rig, current)
                                     : identify(image, ped, model, current);
    if (!live || current != id)
        return {};

    const Targets wanted{options.size / 100.f, options.fullness / 100.f, 0.f};
    Targets applied;
    bool any_write{};
    for (size_t i = 0; i < control_count; ++i) {
        float value{};
        if (!register_value(rig, i, value))
            continue;
        const auto owned = rig.written[i] && value == *rig.written[i];
        const auto baseline = owned ? rig.original[i] : value;
        const auto target = player_targets ? (*player_targets)[i] : wanted[i];
        if (!target) {
            if (!owned || write_float(rig.addresses[i], baseline))
                rig.written[i].reset();
            continue;
        }
        if (value != *target) {
            if (!write_float(rig.addresses[i], *target))
                continue;
            rig.original[i] = baseline;
            rig.written[i] = target;
            any_write = true;
        } else if (!owned) {
            rig.written[i].reset();
        }
        applied[i] = target;
    }

    if (any_write && !read_registers(rig))
        return {};
    for (size_t i = 0; i < control_count; ++i) {
        float value{};
        if (applied[i] && (!register_value(rig, i, value) || value != *applied[i]))
            applied[i].reset();
    }
    if (rig.last_confirmed != options &&
        std::ranges::all_of(applied, [](const auto& value) { return value.has_value(); })) {
        rig.last_confirmed = options;
        char line[150]{};
        std::snprintf(line, sizeof(line), "Wardrobe Freedom: Lucia body shape applied to %s (size=%u, fullness=%u)",
                      player_targets ? "native preview" : "player", options.size, options.fullness);
        host.log(VISE_LOG_INFO, line);
    }
    return applied;
}

} // namespace

void stop_body_shape(uintptr_t image) {
    if (active.id.ped)
        restore(image, active);
    if (preview.id.ped)
        restore(image, preview);
    active.last_confirmed.reset();
    preview.last_confirmed.reset();
}

void tick_body_shape(vise::Host host, uintptr_t image, LuciaBustOptions options) {
    const auto player = body_shape_actor(false);
    if (!options.enabled || ped_model(image, player) != lucia_model) {
        if (active.id.ped || preview.id.ped)
            stop_body_shape(image);
        return;
    }
    const auto applied = update_rig(host, image, active, player, lucia_model, options, nullptr);
    const auto candidate = body_shape_actor(true);
    const auto clone = candidate != player && ped_model(image, candidate) == lucia_model ? candidate : 0;
    update_rig(host, image, preview, clone, lucia_model, options, &applied);
    if (!clone)
        preview.last_confirmed.reset();
}

} // namespace wardrobe
