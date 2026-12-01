
#include "core.h"
#include <cstring>

namespace cs {
namespace {
struct ClipboardLock {
    bool opened;
    explicit ClipboardLock(HWND owner) : opened(OpenClipboard(owner) != FALSE) {}
    ~ClipboardLock() { if (opened) CloseClipboard(); }
};
struct LockedMemory {
    HGLOBAL value;
    const void* data;
    explicit LockedMemory(HGLOBAL memory) : value(memory), data(memory ? GlobalLock(memory) : nullptr) {}
    ~LockedMemory() { if (data) GlobalUnlock(value); }
};
constexpr size_t maxText = 64ull << 20;

bool contains(UINT id) {
    if (!id) return false;
    for (UINT format = EnumClipboardFormats(0); format; format = EnumClipboardFormats(format)) {
        if (id == format) return true;
    }
    return false;
}
ClipResult::Status monitoring() {
    static const UINT exclude = RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing");
    static const UINT history = RegisterClipboardFormatW(L"CanIncludeInClipboardHistory");
    if (contains(exclude)) return ClipResult::Excluded;
    if (!contains(history)) return ClipResult::Ready;
    auto data = GetClipboardData(history);
    LockedMemory lock(data);
    DWORD flag{};
    if (!lock.data) return ClipResult::Pending;
    if (GlobalSize(data) < sizeof flag) return ClipResult::Excluded;
    memcpy(&flag, lock.data, sizeof flag);
    return flag==1?ClipResult::Ready:ClipResult::Excluded;
}
bool copyText(Payload& payload) {
    auto data = GetClipboardData(CF_UNICODETEXT);
    LockedMemory lock(data);
    if (!lock.data) return false;
    size_t bytes = GlobalSize(data);
    if (bytes > maxText) throw Error(tr(S::ClipboardTextTooLarge),ERROR_FILE_TOO_LARGE);
    auto value = static_cast<const wchar_t*>(lock.data);
    auto length = wcsnlen_s(value, bytes / sizeof(wchar_t));
    if (length == bytes / sizeof(wchar_t)) throw Error(tr(S::ClipboardTextInvalid));
    payload.text.assign(value, length);
    payload.kind = Kind::Text;
    return true;
}
bool copyImage(Payload& payload) {
    static const UINT png = RegisterClipboardFormatW(L"PNG");
    for (UINT format : {png, UINT(CF_DIBV5), UINT(CF_DIB)}) {
        if (!format || !IsClipboardFormatAvailable(format)) continue;
        auto data = GetClipboardData(format);
        LockedMemory lock(data);
        if (!lock.data) continue;
        size_t bytes = GlobalSize(data);
        if (!bytes) continue;
        if (bytes > maxClipboardImage) throw Error(tr(S::ClipboardImageTooLarge),ERROR_FILE_TOO_LARGE);
        auto start = static_cast<const BYTE*>(lock.data);
        payload.image.assign(start, start + bytes);
        payload.kind = Kind::Image;
        payload.dib = format != png;
        return true;
    }
    // Windows synthesizes CF_DIB from CF_BITMAP when the source supplies only a GDI bitmap.
    return false;
}
}

ClipResult currentClipboard(HWND owner, DWORD expected, bool automatic, const Settings& settings,
                            std::optional<Kind> kind,std::optional<HWND> expectedOwner) {
    ClipboardLock clipboard(owner);
    if (!clipboard.opened) return {ClipResult::Busy, {}};
    if (expected!=GetClipboardSequenceNumber() || (expectedOwner && *expectedOwner!=GetClipboardOwner()))
        return {ClipResult::Changed,{}};
    const auto done=[](ClipResult::Status status,Payload payload={}) {
        return ClipResult{status,std::move(payload),GetClipboardSequenceNumber()};
    };
    if (automatic) {
        auto policy=monitoring();
        if (policy!=ClipResult::Ready) return done(policy);
    }
    Payload payload;
    bool text = kind ? *kind == Kind::Text : !automatic || settings.text;
    bool images = kind ? *kind == Kind::Image : !automatic || settings.images;
    const bool hasText=IsClipboardFormatAvailable(CF_UNICODETEXT)!=FALSE;
    static const UINT png=RegisterClipboardFormatW(L"PNG");
    const bool hasImage=(png && IsClipboardFormatAvailable(png)) || IsClipboardFormatAvailable(CF_DIBV5) ||
        IsClipboardFormatAvailable(CF_DIB) || IsClipboardFormatAvailable(CF_BITMAP);
    const bool readText=text && hasText,readImage=images && hasImage;
    if (!readText && !readImage)
        return done(automatic && (hasText || hasImage)?ClipResult::Disabled:ClipResult::Unsupported);
    try {
        const bool result=settings.prefer==0
            ? (readImage && copyImage(payload)) || (readText && copyText(payload))
            : (readText && copyText(payload)) || (readImage && copyImage(payload));
        return done(result?ClipResult::Ready:ClipResult::Pending,std::move(payload));
    } catch (const Error& error) {
        if (!automatic || error.code!=ERROR_FILE_TOO_LARGE) throw;
        return done(ClipResult::TooLarge);
    }
}
}
