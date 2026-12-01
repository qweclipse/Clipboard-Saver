
#include "updates.h"
#include "diagnostics.h"
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Data.Json.h>
#include <winhttp.h>
#include <wintrust.h>
#include <softpub.h>
#include <shlobj.h>
#include <bcrypt.h>
#include <array>
#include <cwctype>
#include <cstring>

namespace cs {
namespace {
constexpr uint64_t maxAsset=32ull<<20;
struct Failure { UpdateStatus state; DWORD code=0; };
struct Http {
    HINTERNET handle=nullptr;
    explicit Http(HINTERNET h) : handle(h) {}
    ~Http() { if (handle) WinHttpCloseHandle(handle); }
    operator HINTERNET() const { return handle; }
};
std::optional<std::array<unsigned,3>> versionTuple(std::wstring_view text) {
    if (text.starts_with(L"v")) text.remove_prefix(1);
    std::array<unsigned,3> value{};
    for (size_t i=0;i<value.size();++i) {
        auto dot=text.find(L'.');
        auto part=text.substr(0,dot);
        if (part.empty() || part.size()>8 || part.find_first_not_of(L"0123456789")!=part.npos) return {};
        for (auto c:part) value[i]=value[i]*10+c-L'0';
        if ((i<2)!=(dot!=text.npos)) return {};
        if (dot!=text.npos) text.remove_prefix(dot+1);
    }
    return value;
}
bool safeHex(std::wstring_view value) {
    return value.size()==64 && value.find_first_not_of(L"0123456789abcdefABCDEF")==value.npos;
}
std::wstring fromUtf8(const std::vector<BYTE>& data) {
    if (data.empty() || data.size()>INT_MAX) throw Failure{UpdateStatus::Invalid};
    auto text=reinterpret_cast<const char*>(data.data());
    int count=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text,static_cast<int>(data.size()),nullptr,0);
    if (!count) throw Failure{UpdateStatus::Invalid};
    std::wstring result(count,L'\0');
    MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text,static_cast<int>(data.size()),result.data(),count);
    return result;
}
void verifyStop(std::stop_token stop,ULONGLONG deadline) {
    if (stop.stop_requested()) throw Failure{UpdateStatus::Cancelled};
    if (GetTickCount64()>=deadline) throw Failure{UpdateStatus::NetworkError,ERROR_TIMEOUT};
}
std::vector<BYTE> get(std::wstring url,bool metadata,size_t limit,std::stop_token stop,std::atomic_uint* progress=nullptr) {
    if (stop.stop_requested()) throw Failure{UpdateStatus::Cancelled};
    const auto deadline=GetTickCount64()+(metadata?15000:35000);
    Http session(WinHttpOpen(L"ClipboardSaver/" CS_WIDE_VERSION,WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                            WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0));
    if (!session || !WinHttpSetTimeouts(session,4500,4500,4500,4500))
        throw Failure{UpdateStatus::NetworkError,GetLastError()};
    for (int h=0;h<4;++h) {
        verifyStop(stop,deadline);
        URL_COMPONENTSW split{sizeof split};
        split.dwHostNameLength=split.dwUrlPathLength=split.dwExtraInfoLength=split.dwUserNameLength=split.dwPasswordLength=DWORD(-1);
        if (!WinHttpCrackUrl(url.c_str(),0,0,&split) || split.nScheme!=INTERNET_SCHEME_HTTPS ||
            split.nPort!=INTERNET_DEFAULT_HTTPS_PORT || split.dwUserNameLength || split.dwPasswordLength)
            throw Failure{UpdateStatus::Invalid};
        auto host=std::wstring(split.lpszHostName,split.dwHostNameLength);
        if (metadata ? host!=L"api.github.com" :
            (h==0 ? host!=L"github.com" :
             host!=L"release-assets.githubusercontent.com" && host!=L"objects.githubusercontent.com"))
            throw Failure{UpdateStatus::Invalid};
        std::wstring path(split.lpszUrlPath,split.dwUrlPathLength);
        if (split.dwExtraInfoLength) path.append(split.lpszExtraInfo,split.dwExtraInfoLength);
        Http connection(WinHttpConnect(session,host.c_str(),INTERNET_DEFAULT_HTTPS_PORT,0));
        if (!connection) throw Failure{UpdateStatus::NetworkError,GetLastError()};
        Http request(WinHttpOpenRequest(connection,L"GET",path.c_str(),nullptr,WINHTTP_NO_REFERER,
                        WINHTTP_DEFAULT_ACCEPT_TYPES,WINHTTP_FLAG_SECURE));
        DWORD deny=WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        if (!request || !WinHttpSetOption(request,WINHTTP_OPTION_REDIRECT_POLICY,&deny,sizeof deny))
            throw Failure{UpdateStatus::NetworkError,GetLastError()};
        constexpr auto headers=L"Accept: application/vnd.github+json\r\nX-GitHub-Api-Version: 2022-11-28\r\n";
        if (!WinHttpSendRequest(request,metadata?headers:WINHTTP_NO_ADDITIONAL_HEADERS,
                metadata?DWORD(-1):0,WINHTTP_NO_REQUEST_DATA,0,0,0) || !WinHttpReceiveResponse(request,nullptr)) {
            verifyStop(stop,deadline);
            throw Failure{UpdateStatus::NetworkError,GetLastError()};
        }
        DWORD status=0,size=sizeof status;
        if (!WinHttpQueryHeaders(request,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,
                                  WINHTTP_HEADER_NAME_BY_INDEX,&status,&size,WINHTTP_NO_HEADER_INDEX))
            throw Failure{UpdateStatus::NetworkError,GetLastError()};
        if (!metadata && (status==301||status==302||status==307||status==308)) {
            std::array<wchar_t,8192> next{};
            size=sizeof next;
            if (!WinHttpQueryHeaders(request,WINHTTP_QUERY_LOCATION,WINHTTP_HEADER_NAME_BY_INDEX,next.data(),
                                     &size,WINHTTP_NO_HEADER_INDEX)) throw Failure{UpdateStatus::Invalid};
            url=next.data();
            continue;
        }
        const auto response=updateHttpStatus(status,metadata);
        if (response!=UpdateStatus::Ready) throw Failure{response,status};
        std::vector<BYTE> result;
        std::array<BYTE,32768> chunk{};
        for (;;) {
            verifyStop(stop,deadline);
            DWORD copied=0;
            if (!WinHttpReadData(request,chunk.data(),static_cast<DWORD>(chunk.size()),&copied))
                throw Failure{UpdateStatus::NetworkError,GetLastError()};
            if (!copied) break;
            if (copied>limit-result.size()) throw Failure{UpdateStatus::Invalid};
            result.insert(result.end(),chunk.begin(),chunk.begin()+copied);
            if (progress) progress->store(static_cast<unsigned>(result.size()*100ull/limit),std::memory_order_relaxed);
        }
        return result;
    }
    throw Failure{UpdateStatus::Invalid};
}
bool supportedPackage(const std::vector<BYTE>& bytes,bool zip) {
    if (zip) return bytes.size()>4 && memcmp(bytes.data(),"PK\x03\x04",4)==0;
    if (bytes.size()<64 || bytes[0]!='M' || bytes[1]!='Z') return false;
    DWORD offset{};
    memcpy(&offset,bytes.data()+0x3c,sizeof offset);
    return offset<=bytes.size()-4 && memcmp(bytes.data()+offset,"PE\0\0",4)==0;
}
bool verifySigner(const fs::path& path) {
    const std::wstring_view pinned=CS_UPDATE_SIGNER;
    WINTRUST_FILE_INFO file{sizeof file,path.c_str()};
    WINTRUST_DATA data{};
    data.cbStruct=sizeof data;
    data.dwUIChoice=WTD_UI_NONE;
    data.fdwRevocationChecks=WTD_REVOKE_NONE;
    data.dwUnionChoice=WTD_CHOICE_FILE;
    data.pFile=&file;
    data.dwStateAction=WTD_STATEACTION_VERIFY;
    data.dwProvFlags=WTD_CACHE_ONLY_URL_RETRIEVAL;
    GUID action=WINTRUST_ACTION_GENERIC_VERIFY_V2;
    LONG status=WinVerifyTrust(nullptr,&action,&data);
    bool valid=status==TRUST_E_NOSIGNATURE && pinned.empty();
    if (status==ERROR_SUCCESS && !pinned.empty()) {
        auto info=WTHelperProvDataFromStateData(data.hWVTStateData);
        auto signer=info?WTHelperGetProvSignerFromChain(info,0,FALSE,0):nullptr;
        if (signer && signer->csCertChain) {
            std::array<wchar_t,512> cn{};
            if (CertGetNameStringW(signer->pasCertChain[0].pCert,CERT_NAME_SIMPLE_DISPLAY_TYPE,0,nullptr,
                                  cn.data(),static_cast<DWORD>(cn.size()))>1)
                valid=pinned==cn.data();
        }
    }
    data.dwStateAction=WTD_STATEACTION_CLOSE;
    WinVerifyTrust(nullptr,&action,&data);
    return valid;
}
fs::path downloads() {
    PWSTR path{};
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Downloads,0,nullptr,&path))) throw Failure{UpdateStatus::Storage};
    auto release=std::unique_ptr<wchar_t,decltype(&CoTaskMemFree)>(path,CoTaskMemFree);
    return fs::path(path)/L"ClipboardSaver";
}
const ReleaseAsset& official(const UpdateReport& report,std::wstring_view installed) {
    if (!report.release.asset || !newerVersion(report.release.tag,installed) || !*CS_UPDATE_REPOSITORY)
        throw Failure{UpdateStatus::NoAsset};
    const auto& asset=*report.release.asset;
    if ((asset.name!=L"ClipboardSaver-Portable-x64.zip" && asset.name!=L"ClipboardSaver-Setup-x64.exe") ||
        asset.url!=L"https://github.com/"+std::wstring(CS_UPDATE_REPOSITORY)+L"/releases/download/"+
            report.release.tag+L"/"+asset.name || !asset.bytes || asset.bytes>maxAsset || !safeHex(asset.digest))
        throw Failure{UpdateStatus::Invalid};
    return asset;
}
std::shared_ptr<Handle> verifyPackage(const fs::path& path,const ReleaseAsset& asset,std::stop_token stop) {
    auto file=std::make_shared<Handle>(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,
        OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_SEQUENTIAL_SCAN,nullptr));
    BY_HANDLE_FILE_INFORMATION info{};
    if (!*file || !GetFileInformationByHandle(file->value,&info) ||
        info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY))
        throw Failure{UpdateStatus::Storage,GetLastError()};
    if (info.nFileSizeHigh || info.nFileSizeLow!=asset.bytes) throw Failure{UpdateStatus::Checksum};
    std::vector<BYTE> bytes(static_cast<size_t>(asset.bytes));
    for (size_t offset=0;offset<bytes.size();) {
        if (stop.stop_requested()) throw Failure{UpdateStatus::Cancelled};
        const auto block=static_cast<DWORD>(std::min<size_t>(bytes.size()-offset,65536));
        DWORD read{};
        if (!ReadFile(file->value,bytes.data()+offset,block,&read,nullptr) || read!=block)
            throw Failure{UpdateStatus::Storage,GetLastError()};
        offset+=read;
    }
    const bool zip=asset.name.ends_with(L".zip");
    if (!checkDigest(bytes,asset.digest)) throw Failure{UpdateStatus::Checksum};
    if (!supportedPackage(bytes,zip)) throw Failure{UpdateStatus::Invalid};
    if (!zip && !verifySigner(path)) throw Failure{UpdateStatus::Signature};
    const auto ads=path.native()+L":Zone.Identifier";
    Handle zone(CreateFileW(ads.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    char flag[128]{};
    DWORD size{};
    if (!zone || !ReadFile(zone.value,flag,sizeof flag,&size,nullptr) ||
        std::string_view(flag,size).find("[ZoneTransfer]\r\nZoneId=3\r\n")==std::string_view::npos)
        throw Failure{UpdateStatus::Invalid};
    return file;
}
}

UpdateStatus updateHttpStatus(DWORD code,bool metadata) {
    switch (code) {
    case 200: return UpdateStatus::Ready;
    case 404: return metadata?UpdateStatus::NoRelease:UpdateStatus::NetworkError;
    case 403: case 429: return UpdateStatus::RateLimited;
    default: return UpdateStatus::NetworkError;
    }
}
bool newerVersion(std::wstring_view candidate,std::wstring_view current) {
    auto a=versionTuple(candidate), b=versionTuple(current);
    return a && b && *a>*b;
}
ReleaseInfo parseRelease(std::wstring_view json,std::wstring_view repository,bool portable) {
    namespace j=winrt::Windows::Data::Json;
    j::JsonObject doc;
    if (!j::JsonObject::TryParse(json,doc)) throw Failure{UpdateStatus::Invalid};
    if (doc.GetNamedBoolean(L"draft",true) || doc.GetNamedBoolean(L"prerelease",true))
        throw Failure{UpdateStatus::NoRelease};
    ReleaseInfo result;
    result.tag=doc.GetNamedString(L"tag_name",L"");
    if (!versionTuple(result.tag)) throw Failure{UpdateStatus::Invalid};
    const std::wstring root=L"https://github.com/"+std::wstring(repository)+L"/releases/";
    result.page=root+L"tag/"+result.tag;
    result.notes=std::wstring(doc.GetNamedString(L"body",L"")).substr(0,16000);
    const auto assets=doc.GetNamedArray(L"assets",nullptr);
    const std::wstring expected=portable?L"ClipboardSaver-Portable-x64.zip":L"ClipboardSaver-Setup-x64.exe";
    if (assets) for (const auto& value:assets) {
        const auto asset=value.GetObject();
        std::wstring name(asset.GetNamedString(L"name",L""));
        if (name!=expected) continue;
        std::wstring url(asset.GetNamedString(L"browser_download_url",L""));
        std::wstring hash(asset.GetNamedString(L"digest",L""));
        const auto length=asset.GetNamedNumber(L"size",0);
        if (url!=root+L"download/"+result.tag+L"/"+expected || !hash.starts_with(L"sha256:") ||
            !safeHex(std::wstring_view(hash).substr(7)) || !(length>0 && length<=maxAsset) ||
            static_cast<uint64_t>(length)!=length) continue;
        result.asset=ReleaseAsset{std::move(name),std::move(url),hash.substr(7),static_cast<uint64_t>(length)};
        break;
    }
    return result;
}
bool checkDigest(const std::vector<BYTE>& bytes,std::wstring_view hex) {
    if (!safeHex(hex) || bytes.size()>ULONG_MAX) return false;
    BCRYPT_ALG_HANDLE algorithm{};
    if (BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0) return false;
    BYTE output[32]{};
    const auto status=BCryptHash(algorithm,nullptr,0,const_cast<BYTE*>(bytes.data()),static_cast<ULONG>(bytes.size()),
                                 output,sizeof output);
    BCryptCloseAlgorithmProvider(algorithm,0);
    if (status<0) return false;
    constexpr std::wstring_view chars=L"0123456789abcdef";
    for (size_t i=0;i<32;++i) if (towlower(hex[i*2])!=chars[output[i]>>4] ||
        towlower(hex[i*2+1])!=chars[output[i]&15]) return false;
    return true;
}
UpdateReport fetchUpdate(bool portable,std::stop_token stop,std::wstring_view installedVersion) {
    UpdateReport report;
    SYSTEMTIME when{};
    GetLocalTime(&when);
    report.checked=clockLabel(when,true)+L" "+clockLabel(when,false);
    if (stop.stop_requested()) { report.status=UpdateStatus::Cancelled; return report; }
    std::wstring repo=CS_UPDATE_REPOSITORY;
    if (repo.empty()) { report.status=UpdateStatus::NotConfigured; return report; }
    try {
        report.release=parseRelease(fromUtf8(get(L"https://api.github.com/repos/"+repo+L"/releases/latest",true,2<<20,stop)),repo,portable);
        report.status=!newerVersion(report.release.tag,installedVersion)?UpdateStatus::Current:
                      report.release.asset?UpdateStatus::Available:UpdateStatus::NoAsset;
    } catch (const Failure& error) {
        report.status=error.state;
        journalEvent(LogLevel::Warn,"Updates","Metadata request did not complete",error.code);
    } catch (...) { report.status=UpdateStatus::Invalid; }
    return report;
}
UpdateReport fetchAsset(UpdateReport report,std::stop_token stop,
                        std::wstring_view installedVersion,const fs::path& folder,bool fresh,std::atomic_uint* progress) {
    fs::path temp;
    try {
        if (stop.stop_requested()) throw Failure{UpdateStatus::Cancelled};
        const auto& asset=official(report,installedVersion);
        const bool zip=asset.name.ends_with(L".zip");
        const auto dir=folder.empty()?downloads():folder;
        ensureLocalDirectory(dir);
        const auto prefix=L"ClipboardSaver-"+report.release.tag;
        const auto suffix=zip?L"-Portable-x64.zip":L"-Setup-x64.exe";
        auto final=dir/(prefix+suffix);
        if (!fresh && GetFileAttributesW(final.c_str())!=INVALID_FILE_ATTRIBUTES) {
            report.file=final;
            try {
                verifyPackage(final,asset,stop);
                report.status=UpdateStatus::ReusePackage;
            } catch (const Failure& error) {
                if (error.state==UpdateStatus::Cancelled) throw;
                report.status=UpdateStatus::RedownloadPackage;
            }
            return report;
        }
        auto bytes=get(asset.url,false,static_cast<size_t>(asset.bytes),stop,progress);
        if (bytes.size()!=asset.bytes || !checkDigest(bytes,asset.digest)) throw Failure{UpdateStatus::Checksum};
        if (!supportedPackage(bytes,zip)) throw Failure{UpdateStatus::Invalid};
        if (stop.stop_requested()) throw Failure{UpdateStatus::Cancelled};
        GUID unique{};
        if (FAILED(CoCreateGuid(&unique))) throw Failure{UpdateStatus::Storage};
        wchar_t id[40]{};
        StringFromGUID2(unique,id,40);
        temp=dir/(std::wstring(id)+(zip?L".part":L".part.exe"));
        {
            Handle file(CreateFileW(temp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
            DWORD wrote=0;
            if (!file || !WriteFile(file.value,bytes.data(),static_cast<DWORD>(bytes.size()),&wrote,nullptr) ||
                wrote!=bytes.size() || !FlushFileBuffers(file.value)) throw Failure{UpdateStatus::Storage,GetLastError()};
        }
        if (!zip && !verifySigner(temp)) throw Failure{UpdateStatus::Signature};
        {
            auto ads=temp.native()+L":Zone.Identifier";
            Handle zone(CreateFileW(ads.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
            DWORD count{};
            constexpr char downloaded[]="[ZoneTransfer]\r\nZoneId=3\r\n";
            if (!zone || !WriteFile(zone.value,downloaded,sizeof downloaded-1,&count,nullptr) || count!=sizeof downloaded-1)
                throw Failure{UpdateStatus::Storage,GetLastError()};
        }
        if (stop.stop_requested()) throw Failure{UpdateStatus::Cancelled};
        if (fresh || GetFileAttributesW(final.c_str())!=INVALID_FILE_ATTRIBUTES)
            final=dir/(prefix+L"-"+id+suffix);
        if (!MoveFileExW(temp.c_str(),final.c_str(),MOVEFILE_WRITE_THROUGH)) {
            const auto error=GetLastError();
            if (error!=ERROR_ALREADY_EXISTS && error!=ERROR_FILE_EXISTS) throw Failure{UpdateStatus::Storage,error};
            final=dir/(prefix+L"-"+id+suffix);
            if (!MoveFileExW(temp.c_str(),final.c_str(),MOVEFILE_WRITE_THROUGH))
                throw Failure{UpdateStatus::Storage,GetLastError()};
        }
        temp.clear();
        report.file=final;
        report.status=UpdateStatus::Downloaded;
        journalEvent(LogLevel::Info,"Updates","Package downloaded and verified; not executed");
    } catch (const Failure& error) {
        report.status=stop.stop_requested()?UpdateStatus::Cancelled:error.state;
        journalEvent(LogLevel::Warn,"Updates","Package download did not complete",error.code);
    } catch (...) { report.status=UpdateStatus::Storage; }
    if (!temp.empty()) DeleteFileW(temp.c_str());
    return report;
}
UpdateReport verifyDownloaded(UpdateReport report,std::stop_token stop,const fs::path& folder,
                              std::wstring_view installedVersion) {
    try {
        if (stop.stop_requested()) throw Failure{UpdateStatus::Cancelled};
        const auto& asset=official(report,installedVersion);
        const auto dir=(folder.empty()?downloads():folder).lexically_normal();
        ensureLocalDirectory(dir);
        const auto filename=report.file.filename().native();
        if (report.file.parent_path().lexically_normal()!=dir ||
            !filename.starts_with(L"ClipboardSaver-"+report.release.tag+L"-") ||
            !filename.ends_with(asset.name.ends_with(L".zip")?L"Portable-x64.zip":L"Setup-x64.exe"))
            throw Failure{UpdateStatus::Invalid};
        report.verifiedFile=verifyPackage(report.file,asset,stop);
        report.status=UpdateStatus::OpenPackage;
    } catch (const Failure& error) {
        report.status=error.state;
        journalEvent(LogLevel::Warn,"Updates","Package revalidation failed",error.code);
    } catch (...) { report.status=UpdateStatus::Storage; }
    return report;
}
}
