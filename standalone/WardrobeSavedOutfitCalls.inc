struct CallSite {
    u8* address;
    std::array<u8, 5> stock;
    std::array<u8, 5> installed;
};

template<size_t Count>
bool matches_code(uintptr_t offset, const u8 (&signature)[Count]) {
    std::array<u8, Count> actual{};
    return peek(g_game + offset, actual.data(), actual.size()) &&
           std::memcmp(actual.data(), signature, actual.size()) == 0;
}

bool branch_to(uintptr_t offset, uintptr_t destination, bool allow_jump = false) {
    std::array<u8, 5> call{};
    if (!peek(g_game + offset, call.data(), call.size()) ||
        (call.front() != 0xE8 && (!allow_jump || call.front() != 0xE9)))
        return false;
    int32_t displacement{};
    std::memcpy(&displacement, call.data() + 1, sizeof displacement);
    return static_cast<int64_t>(offset + call.size()) + displacement == static_cast<int64_t>(destination);
}

bool existing_detour(uintptr_t offset) {
    const auto* entry = g_game + offset;
    std::array<u8, 6> branch{};
    if (!peek(entry, branch.data(), branch.size()))
        return false;
    uintptr_t target{};
    int32_t displacement{};
    if (branch[0] == 0xE9) {
        std::memcpy(&displacement, branch.data() + 1, sizeof displacement);
        target = reinterpret_cast<uintptr_t>(entry + 5) + displacement;
    } else if (branch[0] == 0xFF && branch[1] == 0x25) {
        std::memcpy(&displacement, branch.data() + 2, sizeof displacement);
        if (!peek(entry + 6 + displacement, &target, sizeof target))
            return false;
    }
    MEMORY_BASIC_INFORMATION memory{};
    constexpr DWORD executable = PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    return target && VirtualQuery(reinterpret_cast<const void*>(target), &memory, sizeof memory) &&
           memory.State == MEM_COMMIT && (memory.Protect & executable);
}

u8* allocate_call_stubs() {
    SYSTEM_INFO system{};
    GetSystemInfo(&system);
    const auto step = static_cast<uintptr_t>(system.dwAllocationGranularity);
    const auto origin = reinterpret_cast<uintptr_t>(g_game) & ~(step - 1);
    constexpr uintptr_t reach = 0x70000000;
    for (uintptr_t distance = step; distance < reach; distance += step) {
        const uintptr_t addresses[2]{origin > distance ? origin - distance : 0, origin + distance};
        for (const auto address : addresses) {
            if (address) {
                if (auto* memory = VirtualAlloc(reinterpret_cast<void*>(address), 4096,
                                                MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE))
                    return static_cast<u8*>(memory);
            }
        }
    }
    return nullptr;
}

bool make_site(uintptr_t offset, const u8* destination, CallSite& call) {
    auto* const entry = g_game + offset;
    const auto relative = reinterpret_cast<intptr_t>(destination) - reinterpret_cast<intptr_t>(entry + 5);
    if (relative < (std::numeric_limits<int32_t>::min)() ||
        relative > (std::numeric_limits<int32_t>::max)() ||
        !peek(entry, call.stock.data(), call.stock.size()))
        return false;
    call.address = entry;
    call.installed = call.stock;
    const auto displacement = static_cast<int32_t>(relative);
    std::memcpy(call.installed.data() + 1, &displacement, sizeof displacement);
    return true;
}

bool switch_branch(const CallSite& site, bool restore) {
    const auto& expected = restore ? site.installed : site.stock;
    const auto& replacement = restore ? site.stock : site.installed;
    std::array<u8, 5> current{};
    if (!peek(site.address, current.data(), current.size()) || current != expected)
        return false;

    DWORD old{};
    auto* const branch = site.address;
    if (!VirtualProtect(branch, replacement.size(), PAGE_EXECUTE_READWRITE, &old))
        return false;
    const auto process = GetCurrentProcess();
    const auto operand = reinterpret_cast<uintptr_t>(branch + 1);
    if (operand % sizeof(uint64_t) <= sizeof(uint64_t) - sizeof(int32_t)) {
        int32_t encoded{};
        std::memcpy(&encoded, replacement.data() + 1, sizeof encoded);
        *reinterpret_cast<volatile int32_t*>(branch + 1) = encoded;
    } else {
        // Keep callers at the branch while a displacement spans aligned
        // words. The two-byte gate is removed only after the remaining
        // instruction bytes are visible to other threads.
        u16 opcode_and_low{};
        std::memcpy(&opcode_and_low, replacement.data(), sizeof opcode_and_low);
        *reinterpret_cast<volatile u16*>(branch) = 0xFEEB;
        FlushInstructionCache(process, branch, replacement.size());
        FlushProcessWriteBuffers();
        std::memcpy(branch + sizeof(u16), replacement.data() + sizeof(u16), replacement.size() - sizeof(u16));
        FlushInstructionCache(process, branch, replacement.size());
        FlushProcessWriteBuffers();
        *reinterpret_cast<volatile u16*>(branch) = opcode_and_low;
    }
    FlushInstructionCache(process, branch, replacement.size());
    DWORD ignored{};
    VirtualProtect(branch, replacement.size(), old, &ignored);
    return true;
}

bool hook_engine() {
    const bool item_entry_ok = matches_code(R_ITEM, S_ITEM) || existing_detour(R_ITEM);
    if (!item_entry_ok || !matches_code(R_CALL, S_CALL) || !matches_code(R_FILL, S_FILL) ||
        !matches_code(R_GROW, S_GROW)) {
        say("Outfit slots: incompatible native title functions");
        return false;
    }
    for (size_t index = 0; index < std::size(R_OWN); ++index)
        if (!matches_code(R_OWN[index], S_OWN[index]))
            return false;
    for (size_t index = 0; index < std::size(R_UNL); ++index)
        if (!branch_to(R_UNL[index], T_UNL[index]))
            return false;

    std::array<uintptr_t, std::size(R_FIND)> item_sites{};
    size_t items{};
    for (const auto offset : R_FIND)
        if (branch_to(offset, R_ITEM, true))
            item_sites[items++] = offset;
    if (item_sites.size() - items > 10) {
        say("Outfit slots: too many item calls belong to another provider");
        return false;
    }

    const std::array targets{
        reinterpret_cast<uintptr_t>(&my_find),
        reinterpret_cast<uintptr_t>(&my_guid), reinterpret_cast<uintptr_t>(&my_list),
        reinterpret_cast<uintptr_t>(&my_count),
        reinterpret_cast<uintptr_t>(&my_unlock<0>), reinterpret_cast<uintptr_t>(&my_unlock<1>),
        reinterpret_cast<uintptr_t>(&my_unlock<2>), reinterpret_cast<uintptr_t>(&my_unlock<3>),
        reinterpret_cast<uintptr_t>(&my_unlock<4>), reinterpret_cast<uintptr_t>(&my_unlock<5>),
        reinterpret_cast<uintptr_t>(&my_fill)
    };
    constexpr size_t stride = 16;
    constexpr u8 absolute_jump[]{0xFF, 0x25, 0, 0, 0, 0};
    auto* const stubs = allocate_call_stubs();
    if (!stubs)
        return false;
    for (size_t index = 0; index < targets.size(); ++index) {
        auto* const destination = stubs + index * stride;
        std::memcpy(destination, absolute_jump, sizeof absolute_jump);
        std::memcpy(destination + sizeof absolute_jump, &targets[index], sizeof(targets[index]));
    }

    std::array<CallSite, std::size(R_FIND) + std::size(R_OWN) + NU + 1> calls{};
    size_t pending{};
    auto stage = [&](uintptr_t offset, size_t target) {
        return make_site(offset, stubs + target * stride, calls[pending++]);
    };
    bool staged = true;
    for (size_t index = 0; index < items && staged; ++index)
        staged = stage(item_sites[index], 0);
    for (size_t index = 0; index < std::size(R_OWN) && staged; ++index)
        staged = stage(R_OWN[index], index + 1);
    for (size_t index = 0; index < std::size(R_UNL) && staged; ++index)
        staged = stage(R_UNL[index], index + 1 + std::size(R_OWN));
    if (staged)
        staged = stage(R_CALL, targets.size() - 1);
    DWORD old{};
    if (!staged || !VirtualProtect(stubs, targets.size() * stride, PAGE_EXECUTE_READ, &old)) {
        VirtualFree(stubs, 0, MEM_RELEASE);
        return false;
    }
    FlushInstructionCache(GetCurrentProcess(), stubs, targets.size() * stride);
    g_find = reinterpret_cast<FindItem>(g_game + R_ITEM);
    size_t installed{};
    while (installed < pending && switch_branch(calls[installed], false))
        ++installed;
    if (installed != pending) {
        while (installed > 0) {
            --installed;
            if (!switch_branch(calls[installed], true))
                say("Outfit slots: an item call changed during startup");
        }
        // A game thread may still be returning through a previously published stub.
        say("Outfit slots: native calls could not be installed");
        return false;
    }
    return true;
}
