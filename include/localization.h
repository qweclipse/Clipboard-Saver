#pragma once
#include <cstdint>
#include "cs_version.h"
namespace cs {
enum class Language : uint8_t { Russian, English };
enum class S : uint16_t {
#define CS_STRING(id, ru, en) id,
#include "../resources/strings.inc"
#undef CS_STRING
    Count
};
inline constexpr wchar_t version[] = CS_WIDE_VERSION;
Language language() noexcept;
void setLanguage(Language value) noexcept;
const wchar_t* tr(S id, Language value) noexcept;
inline const wchar_t* tr(S id) noexcept { return tr(id, language()); }
}
