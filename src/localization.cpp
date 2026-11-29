#include "localization.h"
#include <atomic>
#include <array>

namespace cs {
namespace {
std::atomic<Language> selected{Language::Russian};
struct Entry { const wchar_t* ru; const wchar_t* en; };
constexpr Entry strings[]{
#define CS_STRING(id, ru, en) {ru, en},
#include "../resources/strings.inc"
#undef CS_STRING
};
static_assert(std::size(strings) == static_cast<unsigned>(S::Count));
static_assert([] { for (auto entry : strings) if (!*entry.ru || !*entry.en) return false; return true; }());
}
Language language() noexcept { return selected.load(std::memory_order_relaxed); }
void setLanguage(Language value) noexcept { selected.store(value, std::memory_order_relaxed); }
const wchar_t* tr(S id, Language value) noexcept {
    const auto& entry = strings[static_cast<unsigned>(id)];
    return value == Language::English ? entry.en : entry.ru;
}
}
