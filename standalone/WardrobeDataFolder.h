#pragma once

#include <filesystem>

namespace wardrobe {
std::filesystem::path plugin_folder();
std::filesystem::path wardrobe_config_path();
std::filesystem::path data_folder();
std::filesystem::path log_file(const wchar_t* name);
}
