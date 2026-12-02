
#pragma once
#include "core.h"
#include <mutex>
#include <memory>
#include <stop_token>
#include <thread>

namespace cs {
struct ReleaseAsset {
    std::wstring name,url,digest;
    uint64_t bytes{};
};
struct ReleaseInfo {
    std::wstring tag,notes,page;
    std::optional<ReleaseAsset> asset;
};
enum class UpdateStatus { NotConfigured, Ready, Checking, Current, Available, NoRelease, NoAsset, Downloading,
                          Downloaded, Cancelled, NetworkError, RateLimited, Invalid, Checksum, Signature, Storage,
                          ReusePackage, RedownloadPackage, VerifyingPackage, OpenPackage, Installing, InstallerStopped };
enum class UpdateRestart { None, Succeeded, Recovered };
struct UpdateReport {
    UpdateStatus status=UpdateStatus::Ready;
    ReleaseInfo release;
    std::wstring checked;
    fs::path file;
    std::shared_ptr<Handle> verifiedFile;
};
UpdateStatus updateHttpStatus(DWORD code,bool metadata);
bool newerVersion(std::wstring_view candidate,std::wstring_view current);
ReleaseInfo parseRelease(std::wstring_view json,std::wstring_view repository,bool portable);
bool checkDigest(const std::vector<BYTE>& bytes,std::wstring_view hex);
UpdateReport fetchUpdate(bool portable,std::stop_token stop,std::wstring_view installedVersion=version);
UpdateReport fetchAsset(UpdateReport report,std::stop_token stop,
                        std::wstring_view installedVersion=version,const fs::path& folder={},
                        bool fresh=false,std::atomic_uint* progress=nullptr);
UpdateReport verifyDownloaded(UpdateReport report,std::stop_token stop,const fs::path& folder={},
                              std::wstring_view installedVersion=version);
struct Updates {
    std::mutex lock;
    std::jthread request;
    std::optional<UpdateReport> completed;
    UpdateReport current;
    Handle installer;
    std::atomic_uint progress{};
    explicit Updates(bool configured) { if (!configured) current.status=UpdateStatus::NotConfigured; }
};
}
