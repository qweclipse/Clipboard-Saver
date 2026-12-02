
#include "app.h"
#include <shellapi.h>

namespace cs {
namespace {
constexpr S labels[]{
    S::UpdateNotConfigured,S::UpdateReady,S::UpdateChecking,S::UpdateCurrent,S::UpdateAvailable,
    S::UpdateNoRelease,S::UpdateNoAsset,S::UpdateDownloading,S::UpdateDownloaded,S::UpdateCancelled,
    S::UpdateNetwork,S::UpdateRate,S::UpdateInvalid,S::UpdateChecksum,S::UpdateSignerFailed,S::UpdateStorage,
    S::UpdateReuse,S::UpdateRedownload,S::UpdateReverify,S::UpdateDownloaded,S::UpdateInstalling,S::UpdateInstallerStopped
};
bool configured() { return *CS_UPDATE_REPOSITORY!=0; }
}
void App::checkUpdates() {
    if (!updates) updates=std::make_unique<Updates>(configured());
    if (!configured() || updateRunning()) return;
    updates->current.status=UpdateStatus::Checking;
    const bool portable=!fs::is_regular_file(fs::path(modulePath()).parent_path()/L"installed.flag");
    const auto model=updates.get();
    const HWND destination=window;
    model->request=std::jthread([model,destination,portable](std::stop_token stop) {
        UpdateReport result;
        try {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
            result=fetchUpdate(portable,stop);
            winrt::uninit_apartment();
        } catch (...) { result.status=UpdateStatus::Invalid; }
        {
            std::scoped_lock lock(model->lock);
            model->completed=std::move(result);
        }
        PostMessageW(destination,updateReady,0,0);
    });
    journalEvent(LogLevel::Info,"Updates","User requested a release check");
}
void App::downloadUpdate(bool fresh) {
    if (!updates || updateRunning() || !updates->current.release.asset ||
        !newerVersion(updates->current.release.tag,version)) return;
    updates->current.status=UpdateStatus::Downloading;
    updates->progress.store(0,std::memory_order_relaxed);
    auto model=updates.get();
    HWND destination=window;
    model->request=std::jthread([model,destination,report=model->current,fresh](std::stop_token stop) mutable {
        UpdateReport result;
        try {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
            result=fetchAsset(std::move(report),stop,version,{},fresh,&model->progress);
            winrt::uninit_apartment();
        } catch (...) { result.status=UpdateStatus::Invalid; }
        {
            std::scoped_lock lock(model->lock);
            model->completed=std::move(result);
        }
        PostMessageW(destination,updateReady,0,0);
    });
    journalEvent(LogLevel::Info,"Updates","User requested verified download");
}
void App::openUpdatePackage() {
    if (!packageAvailable() || updateRunning()) return;
    auto model=updates.get();
    model->current.status=UpdateStatus::VerifyingPackage;
    const auto target=window;
    fs::path folder;
#ifdef CS_UI_FIXTURE
    if (fixtureUpdateConsent) folder=fs::path(modulePath()).parent_path()/L"QaUpdates";
#endif
    model->request=std::jthread([model,target,report=model->current,folder](std::stop_token stop) mutable {
        auto result=verifyDownloaded(std::move(report),stop,folder);
        {
            std::scoped_lock lock(model->lock);
            model->completed=std::move(result);
        }
        PostMessageW(target,updateReady,0,0);
    });
}
void App::openUpdateFolder() {
    if (packageAvailable()) openFolder(updates->current.file.parent_path());
}
void App::onUpdateReady() {
    if (!updates) return;
    {
        std::scoped_lock lock(updates->lock);
        if (!updates->completed) return;
        updates->current=std::move(*updates->completed);
        updates->completed.reset();
    }
    if (updates->request.joinable()) updates->request.join();
    const auto outcome=updates->current.status;
    if (outcome==UpdateStatus::ReusePackage && settingsWindow) {
        const auto choice=MessageBoxW(settingsWindow,tr(S::UpdateReuseConfirm),tr(S::Updates),MB_YESNOCANCEL|MB_ICONQUESTION);
        if (choice==IDYES) updates->current.status=UpdateStatus::Downloaded;
        else if (choice==IDNO) downloadUpdate(true);
    }
    if (outcome==UpdateStatus::RedownloadPackage && settingsWindow &&
        MessageBoxW(settingsWindow,tr(S::UpdateRedownloadConfirm),tr(S::Updates),MB_YESNO|MB_ICONWARNING)==IDYES)
        downloadUpdate(true);
    if (outcome==UpdateStatus::OpenPackage) {
        auto locked=std::exchange(updates->current.verifiedFile,{});
        updates->current.status=UpdateStatus::Downloaded;
        const bool portable=packagePortable();
        std::wstring message=tr(portable?S::UpdateOpenZipConfirm:S::UpdateInstallConfirm);
        if (!portable) {
            message+=L"\n\n"+std::wstring(tr(S::CurrentVersion))+L"  "+version+
                L"\n"+tr(S::LatestVersion)+L"  "+updates->current.release.tag;
            if (!*CS_UPDATE_SIGNER) message+=L"\n\n"+std::wstring(tr(S::UpdateUnsignedConfirm));
        }
        bool confirmed=false;
        if (settingsWindow && locked) {
#ifdef CS_UI_FIXTURE
            if (fixtureUpdateConsent) confirmed=*fixtureUpdateConsent;
            else
#endif
                confirmed=MessageBoxW(settingsWindow,message.c_str(),tr(S::Updates),
                    MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)==IDYES;
        }
        if (confirmed) {
            const auto& path=updates->current.file;
            std::wstring parameters;
            if (!portable) {
                auto target=fs::path(modulePath()).parent_path().native();
                if (target.ends_with(L'\\')) target+=L'.';
                const auto& tag=updates->current.release.tag;
                parameters=L"/CSUPDATE=\""+target+L"\" /DIR=\""+target+L"\" /NORESTART /CSTARGET="+
                    (tag.starts_with(L'v')?tag.substr(1):tag)+L" /LANG="+(language()==Language::English?L"en":L"ru");
            }
#ifdef CS_UI_FIXTURE
            if (fixtureUpdateConsent) {
                writeUnicode(path.parent_path()/L"confirm.txt",message);
                writeUnicode(path.parent_path()/L"launch.txt",parameters);
                if (settingsWindow) PostMessageW(settingsWindow,WM_APP+30,0,0);
                return;
            }
#endif
            if (!portable) updates->current.status=UpdateStatus::Installing;
            const auto directory=path.parent_path();
            SHELLEXECUTEINFOW launch{sizeof launch};
            launch.fMask=SEE_MASK_NOCLOSEPROCESS|SEE_MASK_NOASYNC;
            launch.hwnd=settingsWindow;
            launch.lpVerb=L"open";
            launch.lpFile=path.c_str();
            launch.lpParameters=portable?nullptr:parameters.c_str();
            launch.lpDirectory=directory.c_str();
            launch.nShow=SW_SHOWNORMAL;
            if (!ShellExecuteExW(&launch)) {
                const auto error=GetLastError();
                updates->current.status=UpdateStatus::Downloaded;
                journalEvent(error==ERROR_CANCELLED?LogLevel::Info:LogLevel::Warn,"Updates",
                    "Windows did not launch the verified package",error);
                if (error!=ERROR_CANCELLED)
                    MessageBoxW(settingsWindow,tr(S::UpdateLaunchFailed),tr(S::Updates),MB_OK|MB_ICONWARNING);
            } else {
                Handle process(launch.hProcess);
                if (!portable) {
                    journalEvent(LogLevel::Info,"Updates","Verified installer started with restart requested");
                    if (process && SetTimer(window,updateInstallerTimer,300,nullptr))
                        updates->installer.value=std::exchange(process.value,nullptr);
                    else updates->current.status=UpdateStatus::Downloaded;
                }
            }
        } else if (!portable && settingsWindow) journalEvent(LogLevel::Info,"Updates","User declined the verified update");
    }
    if (outcome==UpdateStatus::Available) {
        setStatus(tr(S::UpdateAvailable));
        if (settings.notice && !IsWindowVisible(window)) updateTray(false,tr(S::UpdateAvailable));
    }
    if (settingsWindow) PostMessageW(settingsWindow,WM_APP+30,0,0);
}
void App::pollUpdateInstaller() {
    if (!updates || !updates->installer) return;
    if (WaitForSingleObject(updates->installer.value,0)==WAIT_TIMEOUT && SetTimer(window,updateInstallerTimer,300,nullptr)) return;
    Handle stopped(std::exchange(updates->installer.value,nullptr));
    DWORD code{};
    GetExitCodeProcess(stopped.value,&code);
    updates->current.status=UpdateStatus::InstallerStopped;
    journalEvent(LogLevel::Info,"Updates","Installer exited with the previous instance still running",code);
    if (settingsWindow) PostMessageW(settingsWindow,WM_APP+30,0,0);
}
void App::cancelUpdates() { if (updates) updates->request.request_stop(); }
void App::stopUpdates() {
    cancelUpdates();
    if (updates && updates->request.joinable()) updates->request.join();
}
void App::openRelease() {
    if (!updates || updates->current.release.page.empty()) return;
    const auto& page=updates->current.release.page;
    const std::wstring prefix=L"https://github.com/"+std::wstring(CS_UPDATE_REPOSITORY)+L"/releases/tag/";
    if (!configured() || !page.starts_with(prefix)) return;
    ShellExecuteW(settingsWindow?settingsWindow:window,L"open",page.c_str(),nullptr,nullptr,SW_SHOWNORMAL);
}
std::wstring App::updateText() const {
    std::wstring text=std::wstring(tr(S::CurrentVersion))+L"  "+version+L"\r\n";
    if (updateRestart==UpdateRestart::Succeeded) text+=std::wstring(tr(S::UpdateSucceeded))+L"\r\n\r\n";
    if (updateRestart==UpdateRestart::Recovered) text+=std::wstring(tr(S::UpdateRecovered))+L"\r\n\r\n";
    if (!updates) return text+tr(configured()?S::UpdateReady:S::UpdateNotConfigured);
    const auto& result=updates->current;
    text+=tr(labels[static_cast<unsigned>(result.status)]);
    if (updateDownloading()) text+=L" "+std::to_wstring(updates->progress.load(std::memory_order_relaxed))+L"%";
    if (!result.checked.empty()) text+=L"\r\n"+std::wstring(tr(S::CheckedAt))+L"  "+result.checked;
    if (!result.release.tag.empty()) text+=L"\r\n"+std::wstring(tr(S::LatestVersion))+L"  "+result.release.tag;
    if (result.release.asset) text+=L"\r\n"+std::wstring(tr(S::PackageSize))+L"  "+
        std::to_wstring((result.release.asset->bytes+1023)/1024)+L" KiB";
    if (!result.file.empty()) text+=L"\r\n"+result.file.native();
    if (packageAvailable() && packagePortable()) text+=L"\r\n\r\n"+std::wstring(tr(S::UpdatePortableGuide));
    if (!result.release.notes.empty()) text+=L"\r\n\r\n"+result.release.notes;
    return text;
}
bool App::updateRunning() const { return updates && (updates->request.joinable() || updates->installer); }
bool App::updateCancellable() const { return updates && updates->request.joinable(); }
bool App::updateDownloading() const { return updates && updates->current.status==UpdateStatus::Downloading; }
bool App::packageAvailable() const {
    return updates && !updates->current.file.empty() &&
        (updates->current.status==UpdateStatus::Downloaded || updates->current.status==UpdateStatus::InstallerStopped);
}
bool App::packagePortable() const {
    return updates && updates->current.release.asset && updates->current.release.asset->name.ends_with(L".zip");
}
bool App::releaseAvailable() const { return updates && !updates->current.release.page.empty(); }
bool App::downloadAvailable() const {
    return updates && !updateRunning() && updates->current.release.asset &&
           newerVersion(updates->current.release.tag,version);
}
bool App::updateConfigured() const { return configured(); }
#ifdef CS_UI_FIXTURE
bool App::loadFixtureUpdate(bool confirm) {
    const auto root=fs::path(modulePath()).parent_path();
    if (!fs::is_regular_file(root/L"installed.flag") || updateRunning()) return false;
    const auto folder=root/L"QaUpdates";
    auto report=parseRelease(readUnicode(folder/L"release.json",16384),CS_UPDATE_REPOSITORY,false);
    if (!report.asset || !newerVersion(report.tag,version)) return false;
    updates=std::make_unique<Updates>(true);
    updates->current.file=folder/(L"ClipboardSaver-"+report.tag+L"-Setup-x64.exe");
    updates->current.release=std::move(report);
    updates->current.status=UpdateStatus::Downloaded;
    fixtureUpdateConsent=confirm;
    if (settingsWindow) PostMessageW(settingsWindow,WM_APP+30,0,0);
    return true;
}
#endif
}
