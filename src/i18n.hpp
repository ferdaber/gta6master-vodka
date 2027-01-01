#pragma once

namespace i18n {

enum class Text {
#define MESSAGE(key, text) key,
#include "translations.inc"
#undef MESSAGE
    Count,
};

// UTF-8 for ImGui.
[[nodiscard]] const char* utf8(Text key) noexcept;

} // namespace i18n
