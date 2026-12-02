#include "app.h"
#include <shellapi.h>

namespace cs {
namespace {
bool samePath(HANDLE file,const fs::path& path) {
    std::wstring actual(32768,L'\0');
    const DWORD length=GetFinalPathNameByHandleW(file,actual.data(),static_cast<DWORD>(actual.size()),FILE_NAME_NORMALIZED);
    if (!length || length>=actual.size()) return false;
    actual.resize(length);
    const auto expected=L"\\\\?\\"+path.native();
    return CompareStringOrdinal(actual.c_str(),-1,expected.c_str(),-1,TRUE)==CSTR_EQUAL;
}
bool normalDirectory(const fs::path& path) {
    if (!absoluteLocal(path) || GetDriveTypeW(path.root_path().c_str())==DRIVE_REMOTE) return false;
    auto part=path.root_path();
    for (const auto& name:path.relative_path()) {
        if (name.empty()) continue;
        part/=name;
        const auto attributes=GetFileAttributesW(part.c_str());
        if (attributes==INVALID_FILE_ATTRIBUTES || (attributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))!=FILE_ATTRIBUTE_DIRECTORY)
            return false;
    }
    Handle folder(CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
        nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    if (!folder) return false;
    BY_HANDLE_FILE_INFORMATION info{};
    return GetFileInformationByHandle(folder.value,&info) &&
        (info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))==FILE_ATTRIBUTE_DIRECTORY &&
        samePath(folder.value,path);
}
bool plainFile(const fs::path& path) {
    const auto attributes=GetFileAttributesW(path.c_str());
    return attributes!=INVALID_FILE_ATTRIBUTES && !(attributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY));
}
bool removeTemp(const fs::path& path,ULONGLONG cutoff) {
    Handle file(CreateFileW(path.c_str(),DELETE|FILE_READ_ATTRIBUTES,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
                            FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    BY_HANDLE_FILE_INFORMATION info{};
    if (!file || !GetFileInformationByHandle(file.value,&info) || info.nNumberOfLinks!=1 ||
        (info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY)) || !samePath(file.value,path)) return false;
    const auto modified=(static_cast<ULONGLONG>(info.ftLastWriteTime.dwHighDateTime)<<32)|info.ftLastWriteTime.dwLowDateTime;
    if (modified>cutoff) return false;
    FILE_DISPOSITION_INFO disposition{TRUE};
    return SetFileInformationByHandle(file.value,FileDispositionInfo,&disposition,sizeof disposition)!=FALSE;
}
bool dateFolder(std::wstring_view name) {
    return name.size()==10 && name[4]==L'-' && name[7]==L'-' &&
        name.substr(0,4).find_first_not_of(L"0123456789")==name.npos &&
        name.substr(5,2).find_first_not_of(L"0123456789")==name.npos &&
        name.substr(8,2).find_first_not_of(L"0123456789")==name.npos;
}
bool guidTemp(std::wstring_view name,std::wstring_view suffix) {
    constexpr std::wstring_view prefix=L".ClipboardSaver-";
    if (!name.starts_with(prefix) || !name.ends_with(suffix) || name.size()!=prefix.size()+38+suffix.size()) return false;
    const auto id=std::wstring(name.substr(prefix.size(),38));
    GUID guid{};
    return IIDFromString(id.c_str(),&guid)==S_OK;
}
bool profileTemp(std::wstring_view name) {
    for (const auto prefix:{L"ClipboardSaver.ini.tmp.",L"Favorites.txt.tmp.",L"SavedIndex.tsv.tmp."}) {
        if (!name.starts_with(prefix)) continue;
        const auto pid=name.substr(std::wstring_view(prefix).size());
        return !pid.empty() && pid.size()<=10 && pid.find_first_not_of(L"0123456789")==pid.npos;
    }
    return false;
}
template<class Visit> void visitFolder(const fs::path& path,Visit visit) {
    if (!normalDirectory(path)) return;
    std::error_code ec;
    for (fs::directory_iterator it(path,ec),end;!ec && it!=end;it.increment(ec)) visit(it->path());
}
}

unsigned cleanTemporaryFiles(const Settings& settings,const fs::path& config,bool staleOnly) {
    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    auto cutoff=(static_cast<ULONGLONG>(now.dwHighDateTime)<<32)|now.dwLowDateTime;
    if (staleOnly) cutoff-=24ull*60*60*10000000;
    unsigned removed=0;
    visitFolder(config.parent_path().lexically_normal(),[&](const fs::path& file) {
        if (profileTemp(file.filename().native()) && removeTemp(file,cutoff)) ++removed;
    });
    try {
#ifdef CS_UI_FIXTURE
        const auto updates=fs::path(modulePath()).parent_path()/L"QaUpdates";
#else
        const auto updates=updateDownloadFolder().lexically_normal();
#endif
        visitFolder(updates,[&](const fs::path& file) {
            const auto name=file.filename().native();
            if ((guidTemp(name,L".part") || guidTemp(name,L".part.exe")) && removeTemp(file,cutoff)) ++removed;
        });
    } catch (...) {}
    const auto exports=settings.folder.lexically_normal();
#ifdef CS_UI_FIXTURE
    const auto directory=fs::path(modulePath()).parent_path();
    auto root=config.parent_path().filename()==L"QaConfig"?directory.parent_path():directory;
    const auto relative=exports.lexically_relative(root);
    if (relative.empty() || relative.begin()->native()==L"..") return removed;
#endif
    const auto inspect=[&](const fs::path& file) {
        if (guidTemp(file.filename().native(),L".tmp") && removeTemp(file,cutoff)) ++removed;
    };
    for (const auto& dir:{exports,exports/L"Images",exports/L"Text"}) {
        visitFolder(dir,[&](const fs::path& file) {
            inspect(file);
            if (dateFolder(file.filename().native())) visitFolder(file,inspect);
        });
    }
    return removed;
}

fs::path installedUninstaller() {
    const auto dir=fs::path(modulePath()).parent_path().lexically_normal();
    if (!plainFile(dir/L"installed.flag") || !normalDirectory(dir)) return {};
#ifdef CS_UI_FIXTURE
    constexpr auto key=LR"(Software\Microsoft\Windows\CurrentVersion\Uninstall\{3C678226-C40E-475C-AD29-7DBC516440E5}_is1)";
#else
    constexpr auto key=LR"(Software\Microsoft\Windows\CurrentVersion\Uninstall\{388FD0FE-99C6-4F25-9A5E-37643D445E1D}_is1)";
#endif
    std::wstring command(32768,L'\0');
    DWORD size=static_cast<DWORD>(command.size()*sizeof(wchar_t));
    if (RegGetValueW(HKEY_CURRENT_USER,key,L"UninstallString",RRF_RT_REG_SZ,nullptr,command.data(),&size)!=ERROR_SUCCESS)
        return {};
    int count{};
    auto args=std::unique_ptr<LPWSTR,decltype(&LocalFree)>(CommandLineToArgvW(command.c_str(),&count),LocalFree);
    if (!args || count!=1) return {};
    auto path=fs::path(args.get()[0]).lexically_normal();
    const auto name=path.filename().native();
    if (!path.is_absolute() || CompareStringOrdinal(path.parent_path().c_str(),-1,dir.c_str(),-1,TRUE)!=CSTR_EQUAL ||
        name.size()!=12 || !name.starts_with(L"unins") || !name.ends_with(L".exe") ||
        std::wstring_view(name).substr(5,3).find_first_not_of(L"0123456789")!=name.npos || !plainFile(path)) return {};
    auto data=path;
    data.replace_extension(L".dat");
    return plainFile(data)?path:fs::path{};
}

size_t App::clearCache() {
    const auto released=cacheBytes();
    closePreview();
    cancelView();
    for (auto& row:rows) {
        row.preview.reset();
        row.previewDeferred=false;
        row.previewFailed=false;
    }
    InvalidateRect(list,nullptr,FALSE);
    if (!worker || !worker->enqueue(Worker::Journal,[value=settings,path=config](FileSaver&,const Worker::Sink&) {
        cleanTemporaryFiles(value,path,true);
        journalEvent(LogLevel::Info,"Maintenance","Stale temporary files checked");
    })) journalEvent(LogLevel::Warn,"Maintenance","Temporary cleanup could not be queued");
    return released;
}

bool App::resetSettings(std::wstring& error) {
    auto value=Settings::defaults();
    value.uiLanguage=settings.uiLanguage;
    value.setupComplete=true;
    value.schema=settings.schema;
    if (!applied(value,error)) return false;
    regular={};
    const int width=compact?value.compactWidth:value.mainWidth;
    const int height=compact?value.compactHeight:value.mainHeight;
    SetWindowPos(window,nullptr,0,0,MulDiv(width,dpi,96),MulDiv(height,dpi,96),SWP_NOMOVE|SWP_NOACTIVATE|SWP_NOZORDER);
    journalEvent(LogLevel::Info,"Maintenance","Application preferences reset");
    return true;
}
}
