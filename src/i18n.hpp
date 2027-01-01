#pragma once

#include <cstddef>

namespace i18n {

// Menu order. Add a language: a value here (before Count), a row in `languages` (i18n.cpp),
// a translation file in src/lang/ and a system-language mapping in resolve().
enum class Language {
    English,
    SimplifiedChinese,
    German,
    French,
    Spanish,
    Italian,
    PortugueseBrazil,
    Dutch,
    Japanese,
    Arabic,
    Count,
};

constexpr std::size_t language_count = static_cast<std::size_t>(Language::Count);

// System follows the Windows display language; every other value pins one Language.
enum class Preference { System };

[[nodiscard]] constexpr Preference preference_for(Language language) noexcept {
    return static_cast<Preference>(static_cast<int>(language) + 1);
}

enum class Text {
#define MESSAGE(key, en, zh) key,
#include "translations.inc"
#undef MESSAGE
    Count,
};

// UTF-8 for ImGui. Arabic comes back shaped and in visual (left-to-right) order, because ImGui
// has no Arabic shaping or right-to-left layout. Untranslated messages fall back to English.
[[nodiscard]] const char* utf8(Language language, Text key) noexcept;
// UTF-16 for Win32 controls, in logical order (Windows shapes and lays out the text).
[[nodiscard]] const wchar_t* wide(Language language, Text key) noexcept;
// The language's own name, for language menus ("Deutsch", "日本語"): UTF-8, Arabic shaped like utf8().
[[nodiscard]] const char* native_name_utf8(Language language) noexcept;

[[nodiscard]] Preference load_preference() noexcept;
[[nodiscard]] bool save_preference(Preference preference) noexcept;
[[nodiscard]] Language resolve(Preference preference) noexcept;

} // namespace i18n
