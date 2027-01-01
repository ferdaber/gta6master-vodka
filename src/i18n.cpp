#include "i18n.hpp"

#include <Windows.h>

#include <array>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace i18n {
namespace {

constexpr std::size_t text_count = static_cast<std::size_t>(Text::Count);

struct Slot {
    const char* utf8{};
    const wchar_t* wide{};
};
using Table = std::array<Slot, text_count>;

struct Entry {
    Text key;
    const char* utf8;
    const wchar_t* wide;
};

constexpr Table english_table = [] {
    Table table{};
    std::size_t index = 0;
#define MESSAGE(key, en, zh) table[index++] = {en, L##en};
#include "translations.inc"
#undef MESSAGE
    return table;
}();

constexpr Table chinese_table = [] {
    Table table{};
    std::size_t index = 0;
#define MESSAGE(key, en, zh) table[index++] = {zh, L##zh};
#include "translations.inc"
#undef MESSAGE
    return table;
}();

// src/lang/*.inc hold TRANSLATION(Key, "text") lines. A missing key falls back to English.
template <std::size_t N>
constexpr Table build_table(const Entry (&entries)[N]) {
    Table table{};
    for (const auto& entry : entries) table[static_cast<std::size_t>(entry.key)] = {entry.utf8, entry.wide};
    return table;
}

#define TRANSLATION(key, text) {Text::key, text, L##text},
constexpr Entry german_entries[] = {
#include "lang/de.inc"
};
constexpr Entry french_entries[] = {
#include "lang/fr.inc"
};
constexpr Entry spanish_entries[] = {
#include "lang/es.inc"
};
constexpr Entry italian_entries[] = {
#include "lang/it.inc"
};
constexpr Entry portuguese_entries[] = {
#include "lang/pt-BR.inc"
};
constexpr Entry dutch_entries[] = {
#include "lang/nl.inc"
};
constexpr Entry japanese_entries[] = {
#include "lang/ja.inc"
};
constexpr Entry arabic_entries[] = {
#include "lang/ar.inc"
};
#undef TRANSLATION

constexpr Table german_table = build_table(german_entries);
constexpr Table french_table = build_table(french_entries);
constexpr Table spanish_table = build_table(spanish_entries);
constexpr Table italian_table = build_table(italian_entries);
constexpr Table portuguese_table = build_table(portuguese_entries);
constexpr Table dutch_table = build_table(dutch_entries);
constexpr Table japanese_table = build_table(japanese_entries);
constexpr Table arabic_table = build_table(arabic_entries);

struct LanguageInfo {
    Language language;
    const wchar_t* tag;  // Stored in the registry.
    const wchar_t* name; // Native name.
    const Table* table;
};

constexpr LanguageInfo languages[] = {
    {Language::English, L"en", L"English", &english_table},
    {Language::SimplifiedChinese, L"zh-CN", L"简体中文", &chinese_table},
    {Language::German, L"de", L"Deutsch", &german_table},
    {Language::French, L"fr", L"Français", &french_table},
    {Language::Spanish, L"es", L"Español", &spanish_table},
    {Language::Italian, L"it", L"Italiano", &italian_table},
    {Language::PortugueseBrazil, L"pt-BR", L"Português (Brasil)", &portuguese_table},
    {Language::Dutch, L"nl", L"Nederlands", &dutch_table},
    {Language::Japanese, L"ja", L"日本語", &japanese_table},
    {Language::Arabic, L"ar", L"العربية", &arabic_table},
};
static_assert(std::size(languages) == language_count);

constexpr bool languages_in_order() {
    for (std::size_t i = 0; i < std::size(languages); ++i)
        if (static_cast<std::size_t>(languages[i].language) != i) return false;
    return true;
}
static_assert(languages_in_order(), "languages[] must follow the Language enum order");

const LanguageInfo& info(Language language) noexcept {
    const auto index = static_cast<std::size_t>(language);
    return languages[index < std::size(languages) ? index : 0];
}

const Slot& lookup(Language language, Text key) noexcept {
    const auto index = static_cast<std::size_t>(key);
    const auto& slot = (*info(language).table)[index];
    return slot.utf8 ? slot : english_table[index];
}

constexpr wchar_t settings_key[] = L"Software\\gta6master";
constexpr wchar_t language_value[] = L"Language";

// ---- Arabic for ImGui -------------------------------------------------------------------
// ImGui draws code points one by one, left to right. Arabic needs contextual letter forms and
// right-to-left order, so convert each message once: pick the Presentation Forms-B glyph for
// every letter, then reorder runs (a small subset of the Unicode bidi algorithm with a
// right-to-left paragraph). Format placeholders ({}, {:.1f}, %d, %.1f) are kept as
// left-to-right tokens so std::format and printf still see them intact.

struct ArabicForms {
    char32_t isolated, final_form, initial, medial; // initial == 0: joins to the right only.
};

// U+0621 to U+064A. Letters that only join to the right have no initial or medial form.
constexpr ArabicForms arabic_forms[] = {
    {0xFE80, 0, 0, 0},                // 0621 hamza (does not join)
    {0xFE81, 0xFE82, 0, 0},           // 0622 alef with madda
    {0xFE83, 0xFE84, 0, 0},           // 0623 alef with hamza above
    {0xFE85, 0xFE86, 0, 0},           // 0624 waw with hamza
    {0xFE87, 0xFE88, 0, 0},           // 0625 alef with hamza below
    {0xFE89, 0xFE8A, 0xFE8B, 0xFE8C}, // 0626 yeh with hamza
    {0xFE8D, 0xFE8E, 0, 0},           // 0627 alef
    {0xFE8F, 0xFE90, 0xFE91, 0xFE92}, // 0628 beh
    {0xFE93, 0xFE94, 0, 0},           // 0629 teh marbuta
    {0xFE95, 0xFE96, 0xFE97, 0xFE98}, // 062A teh
    {0xFE99, 0xFE9A, 0xFE9B, 0xFE9C}, // 062B theh
    {0xFE9D, 0xFE9E, 0xFE9F, 0xFEA0}, // 062C jeem
    {0xFEA1, 0xFEA2, 0xFEA3, 0xFEA4}, // 062D hah
    {0xFEA5, 0xFEA6, 0xFEA7, 0xFEA8}, // 062E khah
    {0xFEA9, 0xFEAA, 0, 0},           // 062F dal
    {0xFEAB, 0xFEAC, 0, 0},           // 0630 thal
    {0xFEAD, 0xFEAE, 0, 0},           // 0631 reh
    {0xFEAF, 0xFEB0, 0, 0},           // 0632 zain
    {0xFEB1, 0xFEB2, 0xFEB3, 0xFEB4}, // 0633 seen
    {0xFEB5, 0xFEB6, 0xFEB7, 0xFEB8}, // 0634 sheen
    {0xFEB9, 0xFEBA, 0xFEBB, 0xFEBC}, // 0635 sad
    {0xFEBD, 0xFEBE, 0xFEBF, 0xFEC0}, // 0636 dad
    {0xFEC1, 0xFEC2, 0xFEC3, 0xFEC4}, // 0637 tah
    {0xFEC5, 0xFEC6, 0xFEC7, 0xFEC8}, // 0638 zah
    {0xFEC9, 0xFECA, 0xFECB, 0xFECC}, // 0639 ain
    {0xFECD, 0xFECE, 0xFECF, 0xFED0}, // 063A ghain
    {0x063B, 0, 0, 0}, {0x063C, 0, 0, 0}, {0x063D, 0, 0, 0}, {0x063E, 0, 0, 0}, {0x063F, 0, 0, 0},
    {0x0640, 0x0640, 0x0640, 0x0640}, // 0640 tatweel
    {0xFED1, 0xFED2, 0xFED3, 0xFED4}, // 0641 feh
    {0xFED5, 0xFED6, 0xFED7, 0xFED8}, // 0642 qaf
    {0xFED9, 0xFEDA, 0xFEDB, 0xFEDC}, // 0643 kaf
    {0xFEDD, 0xFEDE, 0xFEDF, 0xFEE0}, // 0644 lam
    {0xFEE1, 0xFEE2, 0xFEE3, 0xFEE4}, // 0645 meem
    {0xFEE5, 0xFEE6, 0xFEE7, 0xFEE8}, // 0646 noon
    {0xFEE9, 0xFEEA, 0xFEEB, 0xFEEC}, // 0647 heh
    {0xFEED, 0xFEEE, 0, 0},           // 0648 waw
    {0xFEEF, 0xFEF0, 0, 0},           // 0649 alef maksura
    {0xFEF1, 0xFEF2, 0xFEF3, 0xFEF4}, // 064A yeh
};

const ArabicForms* forms_of(char32_t c) noexcept {
    if (c < 0x0621 || c > 0x064A) return nullptr;
    const auto& forms = arabic_forms[c - 0x0621];
    return forms.final_form ? &forms : nullptr; // Non-joining letters keep their code point.
}

bool joins_left(char32_t c) noexcept { // Can connect to the following letter.
    const auto* forms = forms_of(c);
    return forms && forms->initial;
}

bool is_arabic_mark(char32_t c) noexcept {
    return (c >= 0x064B && c <= 0x065F) || c == 0x0670;
}

// Lam followed by an alef form becomes one ligature: {isolated, final}.
bool lam_alef(char32_t alef, char32_t& isolated, char32_t& final_form) noexcept {
    switch (alef) {
        case 0x0622: isolated = 0xFEF5; final_form = 0xFEF6; return true;
        case 0x0623: isolated = 0xFEF7; final_form = 0xFEF8; return true;
        case 0x0625: isolated = 0xFEF9; final_form = 0xFEFA; return true;
        case 0x0627: isolated = 0xFEFB; final_form = 0xFEFC; return true;
        default: return false;
    }
}

std::u32string shape(const std::u32string& input) {
    std::u32string letters;
    letters.reserve(input.size());
    for (const char32_t c : input)
        if (!is_arabic_mark(c)) letters.push_back(c); // ImGui cannot position combining marks.
    std::u32string output;
    output.reserve(letters.size());
    for (std::size_t i = 0; i < letters.size(); ++i) {
        const char32_t c = letters[i];
        const auto* forms = forms_of(c);
        if (!forms) {
            output.push_back(c);
            continue;
        }
        const bool from_previous = i > 0 && joins_left(letters[i - 1]);
        char32_t ligature_isolated{}, ligature_final{};
        if (c == 0x0644 && i + 1 < letters.size() && lam_alef(letters[i + 1], ligature_isolated, ligature_final)) {
            output.push_back(from_previous ? ligature_final : ligature_isolated);
            ++i;
            continue;
        }
        const bool to_next = forms->initial && i + 1 < letters.size() && forms_of(letters[i + 1]);
        if (from_previous && to_next) output.push_back(forms->medial);
        else if (from_previous) output.push_back(forms->final_form);
        else if (to_next) output.push_back(forms->initial);
        else output.push_back(forms->isolated);
    }
    return output;
}

enum class Direction { Neutral, Left, Right };

bool is_rtl(char32_t c) noexcept {
    return (c >= 0x0590 && c <= 0x08FF) || (c >= 0xFB1D && c <= 0xFDFF) || (c >= 0xFE70 && c <= 0xFEFF);
}

bool is_ltr(char32_t c) noexcept {
    if ((c >= U'A' && c <= U'Z') || (c >= U'a' && c <= U'z') || (c >= U'0' && c <= U'9')) return true;
    if (c < 0xC0 || c == 0xD7 || c == 0xF7) return false;
    if (c >= 0x2000 && c <= 0x2BFF) return false; // Punctuation, symbols, arrows.
    if (c >= 0x3000 && c <= 0x303F) return false; // CJK punctuation.
    if (c >= 0xFF00 && c <= 0xFF0F) return false;
    return !is_rtl(c);
}

char32_t mirror(char32_t c) noexcept {
    switch (c) {
        case U'(': return U')';
        case U')': return U'(';
        case U'[': return U']';
        case U']': return U'[';
        case U'{': return U'}';
        case U'}': return U'{';
        case U'<': return U'>';
        case U'>': return U'<';
        case U'«': return U'»';
        case U'»': return U'«';
        default: return c;
    }
}

// Length of a format placeholder starting at i, or 0.
std::size_t placeholder_length(const std::u32string& text, std::size_t i) {
    if (text[i] == U'{') {
        const auto end = text.find(U'}', i);
        if (end == std::u32string::npos || end - i > 12) return 0;
        for (auto j = i + 1; j < end; ++j)
            if (!(text[j] == U':' || text[j] == U'.' || (text[j] >= U'0' && text[j] <= U'9') ||
                  (text[j] >= U'a' && text[j] <= U'z'))) return 0;
        return end - i + 1;
    }
    if (text[i] == U'%' && i + 1 < text.size()) {
        if (text[i + 1] == U'%') return 2;
        std::size_t j = i + 1;
        while (j < text.size() && std::u32string_view(U"-+ #0123456789.lhzjt").find(text[j]) != std::u32string_view::npos)
            ++j;
        if (j < text.size() && std::u32string_view(U"diouxXeEfgGcspa").find(text[j]) != std::u32string_view::npos)
            return j - i + 1;
    }
    return 0;
}

// One line, right-to-left paragraph, to visual left-to-right order.
std::u32string reorder_line(const std::u32string& line) {
    struct Unit {
        std::size_t begin, length;
        Direction direction;
    };
    std::vector<Unit> units;
    for (std::size_t i = 0; i < line.size();) {
        if (const auto length = placeholder_length(line, i)) {
            units.push_back({i, length, Direction::Left});
            i += length;
            continue;
        }
        const char32_t c = line[i];
        units.push_back({i, 1, is_rtl(c) ? Direction::Right : is_ltr(c) ? Direction::Left : Direction::Neutral});
        ++i;
    }
    // Neutrals between two left-to-right units stay left-to-right; others take the paragraph's
    // right-to-left direction.
    for (std::size_t i = 0; i < units.size(); ++i) {
        if (units[i].direction != Direction::Neutral) continue;
        std::size_t end = i;
        while (end < units.size() && units[end].direction == Direction::Neutral) ++end;
        const auto before = i == 0 ? Direction::Right : units[i - 1].direction;
        const auto after = end == units.size() ? Direction::Right : units[end].direction;
        const auto resolved = before == Direction::Left && after == Direction::Left ? Direction::Left : Direction::Right;
        for (auto j = i; j < end; ++j) units[j].direction = resolved;
        i = end - 1;
    }
    std::u32string output;
    output.reserve(line.size());
    for (std::size_t end = units.size(); end > 0;) {
        std::size_t begin = end - 1;
        const auto direction = units[begin].direction;
        while (begin > 0 && units[begin - 1].direction == direction) --begin;
        if (direction == Direction::Left) {
            for (auto j = begin; j < end; ++j) output.append(line, units[j].begin, units[j].length);
        } else {
            for (auto j = end; j > begin; --j) output.push_back(mirror(line[units[j - 1].begin]));
        }
        end = begin;
    }
    return output;
}

std::u32string decode(std::string_view text) {
    std::u32string output;
    output.reserve(text.size());
    for (std::size_t i = 0; i < text.size();) {
        const auto byte = static_cast<unsigned char>(text[i]);
        const int length = byte < 0x80 ? 1 : (byte >> 5) == 0x6 ? 2 : (byte >> 4) == 0xE ? 3 : 4;
        char32_t c = length == 1 ? byte : length == 2 ? byte & 0x1F : length == 3 ? byte & 0x0F : byte & 0x07;
        for (int k = 1; k < length && i + k < text.size(); ++k)
            c = (c << 6) | (static_cast<unsigned char>(text[i + k]) & 0x3F);
        output.push_back(c);
        i += length;
    }
    return output;
}

void encode(char32_t c, std::string& output) {
    if (c < 0x80) {
        output.push_back(static_cast<char>(c));
    } else if (c < 0x800) {
        output.push_back(static_cast<char>(0xC0 | (c >> 6)));
        output.push_back(static_cast<char>(0x80 | (c & 0x3F)));
    } else if (c < 0x10000) {
        output.push_back(static_cast<char>(0xE0 | (c >> 12)));
        output.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
        output.push_back(static_cast<char>(0x80 | (c & 0x3F)));
    } else {
        output.push_back(static_cast<char>(0xF0 | (c >> 18)));
        output.push_back(static_cast<char>(0x80 | ((c >> 12) & 0x3F)));
        output.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
        output.push_back(static_cast<char>(0x80 | (c & 0x3F)));
    }
}

std::string arabic_for_imgui(std::string_view text) {
    // Text from "##" on is the hidden ImGui ID: keep it unchanged at the end.
    const auto id = text.find("##");
    const auto visible = decode(text.substr(0, id));
    std::string output;
    output.reserve(text.size() + 8);
    std::size_t line_begin = 0;
    while (line_begin <= visible.size()) {
        auto line_end = visible.find(U'\n', line_begin);
        if (line_end == std::u32string::npos) line_end = visible.size();
        for (const char32_t c : reorder_line(shape(visible.substr(line_begin, line_end - line_begin))))
            encode(c, output);
        if (line_end == visible.size()) break;
        output.push_back('\n');
        line_begin = line_end + 1;
    }
    if (id != std::string_view::npos) output.append(text.substr(id));
    return output;
}

const char* arabic_utf8(Text key) {
    static std::once_flag once;
    static std::vector<std::string> converted;
    std::call_once(once, [] {
        converted.reserve(text_count);
        for (std::size_t i = 0; i < text_count; ++i)
            converted.push_back(arabic_table[i].utf8 ? arabic_for_imgui(arabic_table[i].utf8) : std::string{});
    });
    const auto index = static_cast<std::size_t>(key);
    return arabic_table[index].utf8 ? converted[index].c_str() : english_table[index].utf8;
}

} // namespace

const char* utf8(Language language, Text key) noexcept {
    if (static_cast<std::size_t>(key) >= text_count) return "";
    if (language == Language::Arabic) {
        try {
            return arabic_utf8(key);
        } catch (...) {
            return english_table[static_cast<std::size_t>(key)].utf8;
        }
    }
    return lookup(language, key).utf8;
}

const wchar_t* wide(Language language, Text key) noexcept {
    if (static_cast<std::size_t>(key) >= text_count) return L"";
    return lookup(language, key).wide;
}

const char* native_name_utf8(Language language) noexcept {
    try {
        static const auto names = [] {
            std::array<std::string, language_count> result;
            for (std::size_t i = 0; i < language_count; ++i) {
                const wchar_t* name = languages[i].name;
                const int size = WideCharToMultiByte(CP_UTF8, 0, name, -1, nullptr, 0, nullptr, nullptr);
                if (size <= 1) continue;
                std::string text(static_cast<std::size_t>(size), '\0');
                WideCharToMultiByte(CP_UTF8, 0, name, -1, text.data(), size, nullptr, nullptr);
                text.pop_back();
                result[i] = languages[i].language == Language::Arabic ? arabic_for_imgui(text) : std::move(text);
            }
            return result;
        }();
        const auto index = static_cast<std::size_t>(language);
        return names[index < names.size() ? index : 0].c_str();
    } catch (...) {
        return "";
    }
}

Preference load_preference() noexcept {
    wchar_t value[16]{};
    DWORD size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, settings_key, language_value, RRF_RT_REG_SZ,
            nullptr, value, &size) == ERROR_SUCCESS) {
        const std::wstring_view tag(value);
        for (const auto& language : languages)
            if (tag == language.tag) return preference_for(language.language);
    }
    return Preference::System;
}

bool save_preference(Preference preference) noexcept {
    std::wstring_view tag = L"system";
    if (preference != Preference::System) tag = info(resolve(preference)).tag;
    const auto size = static_cast<DWORD>((tag.size() + 1) * sizeof(wchar_t));
    return RegSetKeyValueW(HKEY_CURRENT_USER, settings_key, language_value, REG_SZ,
        tag.data(), size) == ERROR_SUCCESS;
}

Language resolve(Preference preference) noexcept {
    const auto pinned = static_cast<int>(preference) - 1;
    if (pinned >= 0 && pinned < static_cast<int>(language_count)) return static_cast<Language>(pinned);

    // Follow the Windows display language.
    switch (PRIMARYLANGID(GetUserDefaultUILanguage())) {
        case LANG_CHINESE: return Language::SimplifiedChinese;
        case LANG_GERMAN: return Language::German;
        case LANG_FRENCH: return Language::French;
        case LANG_SPANISH: return Language::Spanish;
        case LANG_ITALIAN: return Language::Italian;
        case LANG_PORTUGUESE: return Language::PortugueseBrazil;
        case LANG_DUTCH: return Language::Dutch;
        case LANG_JAPANESE: return Language::Japanese;
        case LANG_ARABIC: return Language::Arabic;
        default: return Language::English;
    }
}

} // namespace i18n
