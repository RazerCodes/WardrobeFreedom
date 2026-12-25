#include <windows.h>
#include <vise.h>

#include <array>
#include <cstdio>
#include <cstring>
#include <string_view>

namespace {
constexpr uint64_t image_size = 0x0B06D000;
constexpr uintptr_t actor_resolver = 0x526E340;
constexpr uintptr_t ui_resolver = 0x0133BDA0;
constexpr uintptr_t outfit_builder = 0x2772770;
constexpr uintptr_t preview_handler = 0x03E845B0;

struct State {
    const uint8_t* image;
    uint64_t refuse{};
    uint32_t timestamp{0x6AF783D4};
    unsigned id{};
    unsigned hooks{};
    bool tick{};
    vise_tick_fn on_tick{};
    unsigned natives{};
    bool refuse_tick{};
    bool live[8]{};
};

void unused_original() {}

vise_status_t VISE_CALL target(void* ctx, vise_target_image_info_v1* info) {
    auto& state = *static_cast<State*>(ctx);
    info->base_address = reinterpret_cast<uintptr_t>(state.image);
    info->image_size = image_size;
    info->coff_timestamp = state.timestamp;
    return VISE_OK;
}

vise_status_t VISE_CALL hook(void* ctx, const vise_hook_desc_v1* desc, vise_handle_t* handle) {
    auto& state = *static_cast<State*>(ctx);
    if (!desc || !desc->detour || !desc->original || !desc->expected || !desc->expected_len ||
        desc->target_rva == state.refuse || desc->target_rva + desc->expected_len > image_size ||
        state.id + 1 >= std::size(state.live))
        return VISE_ERR_UNAVAILABLE;
    *desc->original = reinterpret_cast<void*>(&unused_original);
    handle->id = ++state.id;
    handle->generation = 1;
    state.live[state.id] = true;
    ++state.hooks;
    return VISE_OK;
}

vise_status_t VISE_CALL unhook(void* ctx, vise_handle_t handle) {
    auto& state = *static_cast<State*>(ctx);
    if (!handle.id || handle.id >= std::size(state.live) || !state.live[handle.id])
        return VISE_ERR_NOT_FOUND;
    state.live[handle.id] = false;
    --state.hooks;
    return VISE_OK;
}

vise_status_t VISE_CALL register_tick(void* ctx, vise_tick_fn fn, void*, vise_handle_t* handle) {
    auto& state = *static_cast<State*>(ctx);
    if (!fn || state.refuse_tick)
        return VISE_ERR_INVALID_ARG;
    state.tick = true;
    state.on_tick = fn;
    *handle = {1, 1};
    return VISE_OK;
}

vise_status_t VISE_CALL unregister_tick(void* ctx, vise_handle_t) {
    static_cast<State*>(ctx)->tick = false;
    return VISE_OK;
}

template <size_t N>
bool place(uint8_t* image, uintptr_t offset, const std::array<uint8_t, N>& bytes) {
    auto* address = image + offset;
    auto* page = reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(address) & ~uintptr_t{0xFFF});
    if (!VirtualAlloc(page, 0x1000, MEM_COMMIT, PAGE_READWRITE))
        return false;
    std::memcpy(address, bytes.data(), bytes.size());
    return true;
}
}

int wmain(int argc, wchar_t** argv) {
    if (argc != 2)
        return 2;
    const auto dll = LoadLibraryW(argv[1]);
    if (!dll)
        return 1;
    using Init = vise_status_t(VISE_CALL*)(const vise_host_api_v1*, vise_plugin_info_v1*);
    using Shutdown = void(VISE_CALL*)(const vise_host_api_v1*);
    const auto init = reinterpret_cast<Init>(GetProcAddress(dll, "vise_plugin_init"));
    const auto shutdown = reinterpret_cast<Shutdown>(GetProcAddress(dll, "vise_plugin_shutdown"));
    auto* image = static_cast<uint8_t*>(VirtualAlloc(nullptr, image_size, MEM_RESERVE, PAGE_READWRITE));
    if (!init || !shutdown || !image)
        return 1;

    constexpr std::array<uint8_t, 10> actor_bytes{0x56,0x48,0x83,0xEC,0x20,0xE8,0x86,0x8F,0x1C,0xFB};
    constexpr std::array<uint8_t, 16> ui_bytes{
        0x48,0x8B,0x05,0xD1,0x23,0x89,0x09,0x49,0x89,0xC8,0x48,0x39,0xC8,0x77,0x3D,0x48};
    if (!place(image, actor_resolver, actor_bytes) || !place(image, ui_resolver, ui_bytes))
        return 1;

    State state{image};
    vise_host_api_v1 api{};
    api.size = sizeof(api);
    api.abi_major = VISE_ABI_MAJOR;
    api.abi_minor = VISE_ABI_MINOR;
    api.ctx = &state;
    api.target_image = target;
    api.register_hook = hook;
    api.unregister_hook = unhook;
    api.register_tick = register_tick;
    api.unregister_tick = unregister_tick;
    vise_plugin_info_v1 info{};

    api.abi_minor = VISE_ABI_MINOR - 1;
    if (init(&api, &info) == VISE_OK || state.hooks || state.tick)
        return 1;
    api.abi_minor = VISE_ABI_MINOR;

    // An unknown build without natives is refused. With them it runs, but without a single hook.
    state.timestamp = 1;
    if (init(&api, &info) == VISE_OK || state.hooks || state.tick)
        return 1;
    api.query_capability = [](void*, vise_str_view_t name, int32_t* present) -> vise_status_t {
        *present = std::string_view(name.data, name.len) == "natives";
        return VISE_OK;
    };
    api.invoke_native = [](void* ctx, uint64_t, vise_native_ctx_v1* call) -> vise_status_t {
        ++static_cast<State*>(ctx)->natives;
        call->return_count = 1;
        call->returns[0] = 0;
        return VISE_OK;
    };
    if (init(&api, &info) != VISE_OK || state.hooks || !state.tick)
        return 1;
    // Nothing of the image but the two resolvers is mapped, so any fixed address read here would crash.
    for (int i = 0; i < 3; ++i) {
        state.on_tick(nullptr, 0.016);
        Sleep(600);
    }
    if (!state.natives || state.hooks)
        return 1;
    shutdown(&api);
    if (state.tick)
        return 1;
    state = {image, outfit_builder};
    if (init(&api, &info) == VISE_OK || state.hooks || state.tick)
        return 1;
    state = {image, preview_handler};
    if (init(&api, &info) == VISE_OK || state.hooks || state.tick)
        return 1;
    state = {image, 0x01517F10};
    if (init(&api, &info) == VISE_OK || state.hooks || state.tick)
        return 1;
    state = {image};
    state.refuse_tick = true;
    if (init(&api, &info) == VISE_OK || state.hooks || state.tick)
        return 1;
    state = {image};
    if (init(&api, &info) != VISE_OK || state.hooks != 7 || !state.tick)
        return 1;
    if (!info.name.data || std::string_view(info.name.data, info.name.len) != "Wardrobe Freedom")
        return 1;
    shutdown(&api);
    if (state.hooks || state.tick)
        return 1;
    std::puts("ASI exports, ABI and title checks, hook and tick rollback, startup and shutdown passed.");
    VirtualFree(image, 0, MEM_RELEASE);
    FreeLibrary(dll);
}
