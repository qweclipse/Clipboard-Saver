
#pragma once
#include "core.h"
#include <mutex>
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
                          Downloaded, Cancelled, NetworkError, RateLimited, Invalid, Checksum, Signature, Storage };
struct UpdateReport {
    UpdateStatus status=UpdateStatus::Ready;
    ReleaseInfo release;
    std::wstring checked;
    fs::path file;
};
UpdateStatus updateHttpStatus(DWORD code,bool metadata);
bool newerVersion(std::wstring_view candidate,std::wstring_view current);
ReleaseInfo parseRelease(std::wstring_view json,std::wstring_view repository,bool portable);
bool checkDigest(const std::vector<BYTE>& bytes,std::wstring_view hex);
UpdateReport fetchUpdate(bool portable,std::stop_token stop,std::wstring_view installedVersion=version);
UpdateReport fetchAsset(UpdateReport report,std::stop_token stop,
                        std::wstring_view installedVersion=version,const fs::path& folder={});
struct Updates {
    std::mutex lock;
    std::jthread request;
    std::optional<UpdateReport> completed;
    UpdateReport current;
    explicit Updates(bool configured) { if (!configured) current.status=UpdateStatus::NotConfigured; }
};
}
