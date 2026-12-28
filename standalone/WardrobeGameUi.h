#pragma once

#include <windows.h>
#include <vise/game_ui.hpp>

namespace wardrobe {
inline bool query_game_ui(vise_gameui_api_v1& api) {
    using GetGameUi = int (VISE_CALL*)(void*, uint32_t);
    const auto core = GetModuleHandleW(L"vise_core.dll");
    const auto get_ui = core ? reinterpret_cast<GetGameUi>(
        GetProcAddress(core, "vise_core_get_gameui_api")) : nullptr;
    return get_ui && get_ui(&api, sizeof(api)) && api.version == VISE_GAMEUI_API_VERSION;
}
}
