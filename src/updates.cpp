
#include "app.h"

namespace cs {
namespace {
constexpr S labels[]{
    S::UpdateNotConfigured,S::UpdateReady,S::UpdateChecking,S::UpdateCurrent,S::UpdateAvailable,
    S::UpdateNoRelease,S::UpdateNoAsset,S::UpdateDownloading,S::UpdateDownloaded,S::UpdateCancelled,
    S::UpdateNetwork,S::UpdateRate,S::UpdateInvalid,S::UpdateChecksum,S::UpdateSignerFailed,S::UpdateStorage
};
bool configured() { return *CS_UPDATE_REPOSITORY!=0; }
}
void App::checkUpdates() {
    if (!updates) updates=std::make_unique<Updates>(configured());
    if (!configured() || updates->request.joinable()) return;
    updates->current.status=UpdateStatus::Checking;
    const bool portable=config.parent_path()==fs::path(modulePath()).parent_path();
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
void App::downloadUpdate() {
    if (!updates || updates->request.joinable() || !updates->current.release.asset ||
        !newerVersion(updates->current.release.tag,version)) return;
    updates->current.status=UpdateStatus::Downloading;
    auto model=updates.get();
    HWND destination=window;
    model->request=std::jthread([model,destination,report=model->current](std::stop_token stop) mutable {
        UpdateReport result;
        try {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
            result=fetchAsset(std::move(report),stop);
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
    if (!result.checked.empty()) text+=L"\r\n"+std::wstring(tr(S::CheckedAt))+L"  "+result.checked;
    if (!result.release.tag.empty()) text+=L"\r\n"+std::wstring(tr(S::LatestVersion))+L"  "+result.release.tag;
    if (result.release.asset) text+=L"\r\n"+std::wstring(tr(S::PackageSize))+L"  "+
        std::to_wstring((result.release.asset->bytes+1023)/1024)+L" KiB";
    if (!result.file.empty()) text+=L"\r\n"+result.file.native();
    if (!result.release.notes.empty()) text+=L"\r\n\r\n"+result.release.notes;
    return text;
}
bool App::updateRunning() const { return updates && updates->request.joinable(); }
bool App::releaseAvailable() const { return updates && !updates->current.release.page.empty(); }
bool App::downloadAvailable() const {
    return updates && !updateRunning() && updates->current.release.asset &&
           newerVersion(updates->current.release.tag,version);
}
bool App::updateConfigured() const { return configured(); }
}
