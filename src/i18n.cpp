#include "i18n.hpp"

#include <cstddef>
#include <iterator>

namespace i18n {
namespace {

constexpr const char* utf8_texts[]{
#define MESSAGE(key, text) text,
#include "translations.inc"
#undef MESSAGE
};

} // namespace

const char* utf8(Text key) noexcept {
    const auto index = static_cast<std::size_t>(key);
    return index < std::size(utf8_texts) ? utf8_texts[index] : "";
}

} // namespace i18n
