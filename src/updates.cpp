
#include "app.h"

namespace cs {
namespace {
constexpr S labels[]{
    S::UpdateNotConfigured,S::UpdateReady,S::UpdateChecking,S::UpdateCurrent,S::UpdateAvailable,
    S::UpdateNoRelease,S::UpdateNoAsset,S::UpdateDownloading,S::UpdateDownloaded,S::UpdateCancelled,
    S::UpdateNetwork,S::UpdateRate,S::UpdateInvalid,S::UpdateChecksum,S::UpdateSignerFailed,S::UpdateStorage,
    S::UpdateReuse,S::UpdateRedownload,S::UpdateReverify,S::UpdateDownloaded
};
bool configured() { return *CS_UPDATE_REPOSITORY!=0; }
}
void App::checkUpdates() {
    if (!updates) updates=std::make_unique<Updates>(configured());
    if (!configured() || updates->request.joinable()) return;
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
    if (!updates || updates->request.joinable() || !updates->current.release.asset ||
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
    model->request=std::jthread([model,target,report=model->current](std::stop_token stop) mutable {
        auto result=verifyDownloaded(std::move(report),stop);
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
        const auto prompt=packagePortable()?S::UpdateOpenZipConfirm:(*CS_UPDATE_SIGNER?S::UpdateInstallConfirm:S::UpdateUnsignedConfirm);
        if (settingsWindow && locked &&
            MessageBoxW(settingsWindow,tr(prompt),tr(S::Updates),MB_YESNO|MB_ICONQUESTION)==IDYES) {
            const auto& path=updates->current.file;
            auto opened=ShellExecuteW(settingsWindow,L"open",path.c_str(),nullptr,path.parent_path().c_str(),SW_SHOWNORMAL);
            if (reinterpret_cast<INT_PTR>(opened)<=32) {
                journalEvent(LogLevel::Warn,"Updates","Windows did not launch the verified package");
                MessageBoxW(settingsWindow,tr(S::UpdateLaunchFailed),tr(S::Updates),MB_OK|MB_ICONWARNING);
            }
        }
    }
    if (outcome==UpdateStatus::Available) {
        setStatus(tr(S::UpdateAvailable));
        if (settings.notice && !IsWindowVisible(window)) updateTray(false,tr(S::UpdateAvailable));
    }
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
bool App::updateRunning() const { return updates && updates->request.joinable(); }
bool App::updateDownloading() const { return updates && updates->current.status==UpdateStatus::Downloading; }
bool App::packageAvailable() const {
    return updates && updates->current.status==UpdateStatus::Downloaded && !updates->current.file.empty();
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
}
