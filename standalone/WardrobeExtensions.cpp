#include "WardrobeExtensions.h"
#include "WardrobeDataFolder.h"
#include "WardrobeMirror.h"

#include <windows.h>
#include <algorithm>
#include <system_error>

bool start_saved_outfits(uintptr_t image, unsigned limit);
bool start_trunk_outfits(uintptr_t image, unsigned limit);

namespace wardrobe {
namespace {
const char anchor{};

HMODULE own_module(DWORD flags) {
    HMODULE module{};
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | flags,
                      reinterpret_cast<LPCWSTR>(&anchor), &module);
    return module;
}

std::filesystem::path own_path() {
    wchar_t file[32768]{};
    const auto size = GetModuleFileNameW(own_module(GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT),
                                        file, static_cast<DWORD>(std::size(file)));
    return size && size < std::size(file) ? std::filesystem::path(file) : std::filesystem::path{};
}

const std::filesystem::path& config_path() {
    static const auto path = own_path().replace_extension(L".ini");
    return path;
}

bool present(const std::filesystem::path& file) {
    std::error_code error;
    return std::filesystem::is_regular_file(file, error);
}

bool competing_plugin(const wchar_t* file) {
    const auto folder = plugin_folder();
    return GetModuleHandleW(file) != nullptr || (!folder.empty() && present(folder / file));
}

unsigned limit(const wchar_t* section, unsigned fallback, unsigned minimum, unsigned maximum) {
    return std::clamp(GetPrivateProfileIntW(section, L"Limit", static_cast<INT>(fallback),
                                           config_path().c_str()), minimum, maximum);
}
}

std::filesystem::path plugin_folder() { return own_path().parent_path(); }
std::filesystem::path wardrobe_config_path() { return config_path(); }
std::filesystem::path data_folder() { return plugin_folder() / L"WardrobeFreedom"; }
std::filesystem::path log_file(const wchar_t* name) { return data_folder() / name; }

bool standalone_hair_enabled() {
    return !competing_plugin(L"LeonidaExtras.asi") && !competing_plugin(L"tie_up_hair.asi");
}

bool standalone_body_shape_enabled() {
    return !competing_plugin(L"LeonidaExtras.asi");
}

bool standalone_shower_enabled() {
    return !competing_plugin(L"LeonidaExtras.asi") &&
        GetPrivateProfileIntW(L"Shower", L"Camera", 1, config_path().c_str()) != 0;
}

void start_wardrobe_extensions(vise::Host host, uintptr_t image) {
    // The host may map the title separately from the runner executable.
    // Its timestamp and image size were checked at entry. API tests supply a
    // synthetic base without a mapped PE header.
    IMAGE_DOS_HEADER header{};
    SIZE_T count{};
    if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(image),
                           &header, sizeof header, &count) ||
        count != sizeof header || header.e_magic != IMAGE_DOS_SIGNATURE)
        return;

    static bool started{};
    if (started)
        return;
    if (competing_plugin(L"LeonidaExtras.asi")) {
        host.log(VISE_LOG_INFO, "Wardrobe Freedom: another plugin handles the outfit and mirror extensions");
        return;
    }

    const auto wardrobe_slots = limit(L"SavedOutfits", 20, 10, 31);
    const bool saved = wardrobe_slots > 10 && !competing_plugin(L"saved_outfits.asi");
    const bool trunk = !competing_plugin(L"trunk_outfits.asi");
    const auto catalog = data_folder() / L"mirror.txt";
    const bool mirror = !competing_plugin(L"mirror.asi") && present(catalog);
    if (!mirror && !present(catalog))
        host.log(VISE_LOG_WARN, "Wardrobe Freedom: mirror catalog is missing");
    if (!saved && !trunk && !mirror)
        return;

    std::error_code error;
    std::filesystem::create_directories(data_folder(), error);
    if (error) {
        host.log(VISE_LOG_ERROR, "Wardrobe Freedom: cannot create wardrobe extension data folder");
        return;
    }
    // The existing extensions own game callbacks until process exit.
    const auto module = own_module(GET_MODULE_HANDLE_EX_FLAG_PIN);
    if (!module) {
        host.log(VISE_LOG_ERROR, "Wardrobe Freedom: cannot keep wardrobe extensions loaded");
        return;
    }
    started = true;

    if (saved && !start_saved_outfits(image, wardrobe_slots))
        host.log(VISE_LOG_ERROR, "Wardrobe Freedom: could not start extra wardrobe slots");
    if (trunk && !start_trunk_outfits(image, limit(L"TrunkOutfits", 10, 5, 200)))
        host.log(VISE_LOG_ERROR, "Wardrobe Freedom: could not start extra vehicle slots");
    if (mirror && !start_wardrobe_mirror(host, image))
        host.log(VISE_LOG_ERROR, "Wardrobe Freedom: could not start all mirror styles");
}
}
