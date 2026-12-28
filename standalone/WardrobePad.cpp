#include "WardrobePad.h"

#include <windows.h>
#include <Xinput.h>
#include <iterator>

namespace wardrobe {

uint32_t pad_buttons() {
    constexpr PadButton watched[]{pad_a, pad_b, pad_x, pad_y, pad_left, pad_right};
    uint32_t held{};
    // Read the gamepad the runner already opened, without changing its mapping.
    if (const auto sdl = GetModuleHandleW(L"SDL3.dll")) {
        const auto ids = reinterpret_cast<uint32_t* (*)(int*)>(GetProcAddress(sdl, "SDL_GetGamepads"));
        const auto from_id = reinterpret_cast<void* (*)(uint32_t)>(GetProcAddress(sdl, "SDL_GetGamepadFromID"));
        const auto button = reinterpret_cast<bool (*)(void*, int)>(GetProcAddress(sdl, "SDL_GetGamepadButton"));
        const auto free_ids = reinterpret_cast<void (*)(void*)>(GetProcAddress(sdl, "SDL_free"));
        const auto lock = reinterpret_cast<void (*)()>(GetProcAddress(sdl, "SDL_LockJoysticks"));
        const auto unlock = reinterpret_cast<void (*)()>(GetProcAddress(sdl, "SDL_UnlockJoysticks"));
        if (ids && from_id && button && free_ids && lock && unlock) {
            lock();
            int count{};
            auto* pads = ids(&count);
            bool connected = false;
            for (int i = 0; pads && i < count; ++i) {
                if (auto* device = from_id(pads[i])) {
                    connected = true;
                    for (const auto id : watched)
                        held |= uint32_t(button(device, id)) << id;
                }
            }
            free_ids(pads);
            unlock();
            if (connected)
                return held;
        }
    }

    const auto xinput = GetModuleHandleW(L"xinput1_4.dll");
    const auto state = xinput ? reinterpret_cast<DWORD (WINAPI*)(DWORD, XINPUT_STATE*)>(
        GetProcAddress(xinput, "XInputGetState")) : nullptr;
    XINPUT_STATE pad{};
    if (!state || state(0, &pad) != ERROR_SUCCESS)
        return 0;
    constexpr WORD masks[]{XINPUT_GAMEPAD_A, XINPUT_GAMEPAD_B, XINPUT_GAMEPAD_X, XINPUT_GAMEPAD_Y,
                           XINPUT_GAMEPAD_DPAD_LEFT, XINPUT_GAMEPAD_DPAD_RIGHT};
    for (size_t i = 0; i < std::size(watched); ++i)
        held |= uint32_t((pad.Gamepad.wButtons & masks[i]) != 0) << watched[i];
    return held;
}

} // namespace wardrobe
