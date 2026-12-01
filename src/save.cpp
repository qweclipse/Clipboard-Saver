
#include "core.h"
#include "diagnostics.h"
#include <bcrypt.h>
#include <objbase.h>
#include <sstream>

namespace cs {
namespace {
constexpr std::wstring_view png = L".png";
constexpr std::wstring_view txt = L".txt";
constexpr size_t indexLimit = 2048;

void validateName(std::wstring_view name) {
    if (name.empty()) throw Error(tr(S::FilenameEmpty));
    if (name.size()>180) throw Error(tr(S::FilenameLong));
    if (name.front()==L' ' || name.back()==L' ' || name.back()==L'.')
        throw Error(tr(S::FilenameEdges));
    if (name.find_first_of(L"<>:\"/\\|?*{}")!=name.npos)
        throw Error(tr(S::BadFilenameCharacter));
    for (wchar_t ch : name) if (ch<32) throw Error(tr(S::BadFilenameCharacter));
    std::wstring base(name.substr(0, name.find(L'.')));
    while (!base.empty() && base.back() == L' ') base.pop_back();
    for (auto& ch : base) ch = static_cast<wchar_t>(towupper(ch));
    if (base == L"CON" || base == L"PRN" || base == L"AUX" || base == L"NUL" ||
        base == L"CONIN$" || base == L"CONOUT$" ||
        (base.size() == 4 && (base.starts_with(L"COM") || base.starts_with(L"LPT")) &&
         std::wstring_view(L"0123456789¹²³").find(base.back()) != std::wstring_view::npos))
        throw Error(tr(S::ReservedFilename));
}

struct Digest {
    BCRYPT_ALG_HANDLE algo{};
    BCRYPT_HASH_HANDLE hash{};
    ~Digest() {
        if (hash) BCryptDestroyHash(hash);
        if (algo) BCryptCloseAlgorithmProvider(algo, 0);
    }
    void begin() {
        if (BCryptOpenAlgorithmProvider(&algo, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0 ||
            BCryptCreateHash(algo, &hash, nullptr, 0, nullptr, 0, 0) < 0)
            throw Error(tr(S::CreateHashFailed));
    }
    void add(const void* value, ULONG size) const {
        if (size && BCryptHashData(hash, reinterpret_cast<PUCHAR>(const_cast<void*>(value)), size, 0) < 0)
            throw Error(tr(S::CalculateHashFailed));
    }
    std::wstring finish() const {
        BYTE bytes[32]{};
        if (BCryptFinishHash(hash, bytes, sizeof bytes, 0) < 0) throw Error(tr(S::FinishHashFailed));
        std::wstring hex;
        for (BYTE byte : bytes) {
            hex += L"0123456789abcdef"[byte >> 4];
            hex += L"0123456789abcdef"[byte & 15];
        }
        return hex;
    }
};
std::wstring hashData(const std::string& text, IWICImagingFactory* factory, IWICBitmapSource* source) {
    Digest digest;
    digest.begin();
    BYTE kind = source ? 1 : 0;
    digest.add(&kind, 1);
    if (!source) {
        digest.add(text.data(), static_cast<ULONG>(text.size()));
    } else {
        UINT dimensions[2]{};
        check(source->GetSize(&dimensions[0], &dimensions[1]), tr(S::ImageSize));
        digest.add(dimensions, sizeof dimensions);
        WICPixelFormatGUID original{};
        check(source->GetPixelFormat(&original), tr(S::ImageFormat));
        const bool deep = original == GUID_WICPixelFormat64bppRGBA || original == GUID_WICPixelFormat48bppRGB ||
                          original == GUID_WICPixelFormat16bppGray;
        BYTE precision = deep ? 16 : 8;
        digest.add(&precision, 1);
        ComPtr<IWICFormatConverter> converter;
        check(factory->CreateFormatConverter(&converter), tr(S::SetupImageComparison));
        check(converter->Initialize(source, deep ? GUID_WICPixelFormat64bppRGBA : GUID_WICPixelFormat32bppBGRA,
            WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom), tr(S::ConvertForComparison));
        UINT pitch = dimensions[0] * (deep ? 8 : 4);
        UINT batch = std::max(1u, (256u * 1024u) / pitch);
        std::vector<BYTE> strip(static_cast<size_t>(pitch) * std::min(batch, dimensions[1]));
        for (UINT y = 0; y < dimensions[1];) {
            UINT height = std::min(batch, dimensions[1] - y);
            WICRect region{0, static_cast<INT>(y), static_cast<INT>(dimensions[0]), static_cast<INT>(height)};
            check(converter->CopyPixels(&region, pitch, pitch * height, strip.data()), tr(S::ReadForComparison));
            digest.add(strip.data(), pitch * height);
            y += height;
        }
    }
    return digest.finish();
}
bool matchesFile(const fs::path& path) {
    if (!absoluteLocal(path) || GetDriveTypeW(path.root_path().c_str()) == DRIVE_REMOTE) return false;
    DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY));
}

struct TempFile {
    fs::path path;
    explicit TempFile(const fs::path& parent) {
        GUID id{};
        check(CoCreateGuid(&id), tr(S::TemporaryFilename));
        wchar_t name[40]{};
        StringFromGUID2(id, name, 40);
        path = parent / (std::wstring(L".ClipboardSaver-") + name + L".tmp");
        Handle file(CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (!file) fail(tr(S::CreateTempFile));
    }
    ~TempFile() { if (!path.empty()) DeleteFileW(path.c_str()); }
};
}

namespace {
std::wstring serialText(unsigned serial) {
    auto value=std::to_wstring(serial);
    if (value.size()<3) value.insert(0,3-value.size(),L'0');
    return value;
}
struct NamePlan {
    fs::path folder;
    std::wstring stem;
    std::wstring_view extension;
    bool numbered=false;

    fs::path at(unsigned serial,unsigned collision=0) const {
        auto name=stem;
        if (numbered) {
            auto digits=serialText(serial);
            for (size_t i=0;(i=name.find(L'\1',i))!=name.npos;i+=digits.size()) name.replace(i,1,digits);
        } else if (collision) name+=L"_"+serialText(collision);
        validateName(name);
        return folder/(name+std::wstring(extension));
    }
};
NamePlan namePlan(const Settings& settings,SYSTEMTIME time,Kind kind) {
    std::wstring date=clockLabel(time,true), clock=clockLabel(time,false);
    std::wstring type=kind==Kind::Image?L"Images":L"Text";
    NamePlan result{settings.folder.lexically_normal(),{},kind==Kind::Image?png:txt};
    if (settings.layout==1 || settings.layout==2) result.folder/=type;
    if (settings.layout==0 || settings.layout==2) result.folder/=date;
    std::wstring_view pattern=settings.pattern;
    if (pattern.size()>160) throw Error(tr(S::FilenameLong));
    bool hasToken=false;
    while (!pattern.empty()) {
        auto position=pattern.find_first_of(L"{}");
        auto literal=pattern.substr(0,position);
        if (literal.find(L'\1')!=literal.npos) throw Error(tr(S::BadFilenameCharacter));
        result.stem.append(literal);
        if (position==pattern.npos) break;
        if (pattern[position]==L'}') throw Error(tr(S::UnknownFilenameToken));
        hasToken=true;
        pattern.remove_prefix(position+1);
        auto end=pattern.find(L'}');
        if (end==pattern.npos) throw Error(tr(S::UnclosedFilenameToken));
        auto token=pattern.substr(0,end);
        if (token==L"default") result.stem+=settings.layout==0 || settings.layout==2?clock:date+L"_"+clock;
        else if (token==L"date") result.stem+=date;
        else if (token==L"time") result.stem+=clock;
        else if (token==L"ms") result.stem+=serialText(time.wMilliseconds);
        else if (token==L"type") result.stem+=type;
        else if (token==L"n") { result.stem+=L'\1'; result.numbered=true; }
        else throw Error(tr(S::UnknownFilenameToken));
        pattern.remove_prefix(end+1);
    }
    if (!hasToken) {
        validateName(result.stem);
        result.stem+=L"_\1";
        result.numbered=true;
    }
    return result;
}
}
fs::path exportPath(const Settings& settings,SYSTEMTIME time,Kind kind,unsigned serial) {
    return namePlan(settings,time,kind).at(serial);
}
std::wstring treePreview(const Settings& settings,const SYSTEMTIME* sampleTime) {
    SYSTEMTIME time{};
    if (sampleTime) time=*sampleTime;
    else GetLocalTime(&time);
    auto image = exportPath(settings, time, Kind::Image, 1).lexically_relative(settings.folder.lexically_normal());
    auto text = exportPath(settings, time, Kind::Text, 1).lexically_relative(settings.folder.lexically_normal());
    std::wstring result = settings.folder.native();
    if (image.parent_path() == text.parent_path()) {
        if (image.has_parent_path()) result += L"\r\n└─ " + image.parent_path().native() + L"\r\n   ";
        else result += L"\r\n";
        result += L"├─ " + image.filename().native() + L"\r\n";
        if (image.has_parent_path()) result += L"   ";
        result += L"└─ " + text.filename().native();
    } else {
        result += L"\r\n├─ " + image.parent_path().native() + L"\r\n│  └─ " + image.filename().native();
        result += L"\r\n└─ " + text.parent_path().native() + L"\r\n   └─ " + text.filename().native();
    }
    return result;
}

void FileSaver::loadIndex() {
    if (loaded) return;
    loaded = true;
    std::wistringstream stream(readUnicode(indexPath, 4 << 20));
    std::wstring line;
    while (records.size() < indexLimit && std::getline(stream, line)) {
        if (line.size() > 65 && line[64] == L'\t' &&
            line.find_first_not_of(L"0123456789abcdef") == 64 && absoluteLocal(fs::path(line.substr(65))))
            records.push_back({line.substr(0, 64), fs::path(line.substr(65))});
    }
}
void FileSaver::remember(const Record& record) {
    loadIndex();
    std::erase_if(records, [&](const Record& old) { return old.hash == record.hash; });
    if (records.size() == indexLimit) records.pop_back();
    records.insert(records.begin(), record);
    try {
        std::wstring data;
        for (const auto& item : records) data += item.hash + L'\t' + item.file.native() + L'\n';
        writeUnicode(indexPath, data);
    } catch (...) {
        // Saving has already succeeded. The in-memory index stays usable for this run.
    }
}
SaveResult FileSaver::save(const Settings& settings, const Stamp& stamp, const Payload& payload,
                          const fs::path& explicitFile, const std::atomic_uint* generation, unsigned epoch) {
    const auto started = GetTickCount64();
    const auto verifyActive = [&] {
        if (generation && generation->load() != epoch) {
            journalEvent(LogLevel::Info, "Storage", "Automatic save cancelled");
            throw Error(tr(S::AutoPaused));
        }
    };
    verifyActive();
    auto time = stamp.time;
    if (!settings.copyTime || !time.wYear) GetLocalTime(&time);
    const auto plan=explicitFile.empty()?std::optional(namePlan(settings,time,payload.kind)):std::nullopt;
    auto requested=plan?plan->at(1):explicitFile.lexically_normal();
    auto extension = payload.kind == Kind::Image ? png : txt;
    if (_wcsicmp(requested.extension().c_str(), extension.data()) != 0) requested += extension;
    validateName(requested.stem().native());
    rejectRemote(requested);

    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmapSource> image;
    std::string text;
    if (payload.kind == Kind::Image) {
        factory = imagingFactory();
        image = decodeImage(factory.Get(), payload);
    } else text = utf8(payload.text);

    std::wstring hash;
    if (settings.duplicate) {
        hash = hashData(text, factory.Get(), image.Get());
        if (explicitFile.empty()) {
            if (last.hash == hash && matchesFile(last.file)) return {last.file, true};
            if (settings.duplicate == 2) {
                loadIndex();
                for (const auto& record : records) {
                    if (record.hash == hash && matchesFile(record.file)) {
                        last = record;
                        return {record.file, true};
                    }
                }
            }
        }
    }

    verifyActive();
    try { ensureLocalDirectory(requested.parent_path()); }
    catch (const Error& error) {
        journalEvent(LogLevel::Error,"Storage","Export directory unavailable",error.code);
        throw;
    }
    TempFile temp(requested.parent_path());
    if (image) {
        try { encodePng(factory.Get(), image.Get(), temp.path); }
        catch (const Error& error) {
            journalEvent(LogLevel::Error,"Storage","PNG encoding failed",error.code);
            throw;
        }
    }
    {
        Handle file(CreateFileW(temp.path.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (!file) fail(tr(S::OpenTempFile));
        if (!image) {
            DWORD written{};
            if (!WriteFile(file.value, text.data(), static_cast<DWORD>(text.size()), &written, nullptr) ||
                written != text.size()) {
                const auto error=GetLastError();
                journalEvent(LogLevel::Error,"Storage","TXT write failed",error);
                fail(tr(S::WriteText),error);
            }
        }
        if (!FlushFileBuffers(file.value)) fail(tr(S::FlushFile));
    }
    const unsigned initial=plan && plan->numbered?1:0;
    unsigned number=initial;
    if (plan && (plan->numbered || settings.collision==0)) {
        if (auto it=nextNumbers.find(requested);it!=nextNumbers.end()) number=it->second;
    }
    for (;;) {
        verifyActive();
        auto target=plan?plan->at(plan->numbered?number:1,plan->numbered?0:number):requested;
        if (MoveFileExW(temp.path.c_str(), target.c_str(), MOVEFILE_WRITE_THROUGH)) {
            if (plan && (plan->numbered || (settings.collision==0 && number))) {
                if (nextNumbers.size()>=256 && !nextNumbers.contains(requested)) nextNumbers.erase(nextNumbers.begin());
                nextNumbers[requested]=number==UINT_MAX?number:number+1;
            }
            temp.path.clear();
            last = {hash, target};
            if (settings.duplicate == 2) remember(last);
            const auto duration = static_cast<unsigned>(GetTickCount64() - started);
            if (image) journalEvent(LogLevel::Info, "Storage", "Saved PNG", 0, duration);
            else journalEvent(LogLevel::Info, "Storage", "Saved TXT", 0, duration);
            return {std::move(target), false};
        }
        DWORD error = GetLastError();
        if (error!=ERROR_ALREADY_EXISTS && error!=ERROR_FILE_EXISTS &&
            !(error==ERROR_ACCESS_DENIED && GetFileAttributesW(target.c_str())!=INVALID_FILE_ATTRIBUTES))
            fail(tr(S::SaveFileOperation),error);
        if (!plan || settings.collision==1) throw Error(tr(S::FileExists));
        if (number==UINT_MAX) throw Error(tr(S::NoAvailableFilename));
        ++number;
    }
}
}
