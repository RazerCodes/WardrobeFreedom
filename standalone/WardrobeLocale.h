#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>
#include <windows.h>

namespace wardrobe {

enum class TextId : size_t {
#define WF_TEXT(id, key, english, german) id,
#include "WardrobeLocaleText.inc"
#undef WF_TEXT
    count
};

class Languages {
    struct Message { std::string_view key; const char* english; const char* german; };
    static constexpr std::array messages{
#define WF_TEXT(id, key, english, german) Message{key, english, german},
#include "WardrobeLocaleText.inc"
#undef WF_TEXT
    };

    struct Language {
        std::wstring code;
        std::string name;
        std::array<std::string, messages.size()> values{};
    };

    static std::string_view trim(std::string_view text) {
        const auto start = text.find_first_not_of(" \t\r");
        return start == text.npos ? std::string_view{} : text.substr(start, text.find_last_not_of(" \t\r") - start + 1);
    }

    static bool valid_code(std::wstring_view code) {
        return code.size() >= 2 && code.size() <= 24 &&
            std::ranges::all_of(code, [](wchar_t ch) { return (ch >= L'a' && ch <= L'z') || ch == L'-'; });
    }

    static bool read_file(const std::filesystem::path& file, Language& language) {
        std::error_code error;
        const auto size = std::filesystem::file_size(file, error);
        if (error || !size || size > 32'768)
            return false;
        std::string bytes(static_cast<size_t>(size), '\0');
        std::ifstream input(file, std::ios::binary);
        if (!input.read(bytes.data(), static_cast<std::streamsize>(bytes.size())) ||
            !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), static_cast<int>(bytes.size()), nullptr, 0) ||
            bytes.find('\0') != bytes.npos)
            return false;
        std::string_view contents{bytes};
        if (contents.starts_with("\xEF\xBB\xBF"))
            contents.remove_prefix(3);
        while (!contents.empty()) {
            const auto end = contents.find('\n');
            const auto line = trim(contents.substr(0, end));
            contents.remove_prefix(end == contents.npos ? contents.size() : end + 1);
            if (line.empty() || line.front() == '#' || line.front() == ';')
                continue;
            const auto equal = line.find('=');
            if (equal == line.npos)
                return false;
            const auto key = trim(line.substr(0, equal));
            const auto value = trim(line.substr(equal + 1));
            if (value.empty() || value.size() > 200 ||
                std::ranges::any_of(value, [](unsigned char ch) { return ch < 0x20 || ch == 0x7f; }))
                return false;
            if (key == "language.name") {
                if (!language.name.empty())
                    return false;
                language.name = value;
            } else if (const auto found = std::ranges::find(messages, key, &Message::key); found != messages.end()) {
                auto& slot = language.values[static_cast<size_t>(found - messages.begin())];
                if (!slot.empty())
                    return false;
                slot = value;
            }
        }
        return !language.name.empty();
    }

    std::vector<Language> languages_{{L"en", "English"}, {L"de", "Deutsch"}};
    std::atomic<size_t> selected_{1};
    std::once_flag discovered_;

public:
    void discover(const std::filesystem::path& folder) {
        std::call_once(discovered_, [&] {
            std::error_code error;
            if (std::filesystem::is_symlink(std::filesystem::symlink_status(folder, error)) || error)
                return;
            auto merged = languages_;
            for (std::filesystem::directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) {
                const auto& file = it->path();
                if (file.extension() != L".lang" || !std::filesystem::is_regular_file(it->symlink_status(error)))
                    continue;
                auto code = file.stem().wstring();
                if (!valid_code(code))
                    continue;
                Language language{std::move(code), {}};
                if (!read_file(file, language))
                    continue;
                auto existing = std::ranges::find(merged, language.code, &Language::code);
                if (existing != merged.end())
                    *existing = std::move(language);
                else if (merged.size() < 128)
                    merged.push_back(std::move(language));
            }
            std::ranges::sort(merged.begin() + 2, merged.end(), {}, &Language::code);
            languages_ = std::move(merged);
        });
    }

    size_t index() const { return selected_.load(std::memory_order_acquire); }
    size_t size() const { return languages_.size(); }
    const wchar_t* code() const { return languages_[index()].code.c_str(); }
    const char* name(size_t i) const { return languages_[i].name.c_str(); }

    bool select(size_t i) {
        return i < languages_.size() && selected_.exchange(i, std::memory_order_acq_rel) != i;
    }

    void restore(std::wstring_view code) {
        const auto found = std::ranges::find(languages_, code, &Language::code);
        select(found == languages_.end() ? (code.empty() ? 1 : 0) : static_cast<size_t>(found - languages_.begin()));
    }

    const char* text(TextId id) const {
        const auto i = static_cast<size_t>(id);
        const auto language = index();
        const auto& replacement = languages_[language].values[i];
        if (!replacement.empty())
            return replacement.c_str();
        return language == 1 ? messages[i].german : messages[i].english;
    }
};

inline Languages languages;

inline const char* text(TextId id) { return languages.text(id); }
}
