#include "updates.h"
#include <winrt/base.h>
#include <iostream>
#include <stdexcept>

namespace {
void expect(bool value, const char* failure) {
    if (!value) throw std::runtime_error(failure);
}
constexpr std::wstring_view digest=L"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
std::wstring metadata(std::wstring_view tag, std::wstring_view name, std::wstring_view origin,
                      std::wstring_view hash, bool unstable=false) {
    return L"{\"draft\":false,\"prerelease\":" + std::wstring(unstable?L"true":L"false") +
        L",\"tag_name\":\"" + std::wstring(tag) + L"\",\"body\":\"synthetic notes\",\"assets\":[{\"name\":\"" +
        std::wstring(name) + L"\",\"browser_download_url\":\"" + std::wstring(origin) +
        L"/sample/project/releases/download/" + std::wstring(tag) + L"/" + std::wstring(name) +
        L"\",\"size\":3,\"digest\":\"sha256:" + std::wstring(hash) + L"\"}]}";
}
}
int wmain(int argc,wchar_t** argv) {
    try {
        winrt::init_apartment();
        using namespace cs;
        if (argc==2 && std::wstring_view(argv[1])==L"--live") {
            const auto result=fetchUpdate(false,{});
            if (result.status==UpdateStatus::NoRelease) std::cout << "Official GitHub channel: no stable release.\n";
            else if (result.status==UpdateStatus::Current) std::cout << "Official GitHub channel: installed version is current.\n";
            else {
                std::cout << "Official GitHub channel status " << static_cast<int>(result.status) << '\n';
                return 1;
            }
            winrt::uninit_apartment();
            return 0;
        }
        if (argc==4 && std::wstring_view(argv[1])==L"--download-from") {
            const std::wstring_view older=argv[2];
            auto result=fetchUpdate(false,{},older);
            expect(result.status==UpdateStatus::Available && result.release.asset &&
                   result.release.tag==L"v"+std::wstring(version),"this build was not offered by the official update channel");
            std::wcout << L"Available " << result.release.tag << L", " << result.release.asset->bytes << L" bytes\n";
            result=fetchAsset(std::move(result),{},older,fs::path(argv[3]));
            expect(result.status==UpdateStatus::Downloaded && fs::is_regular_file(result.file),
                   "official installer download, manifest digest, or package policy failed");
            std::wcout << L"SHA-256 verified with production updater: " << result.release.asset->digest << L"\n";
            const auto current=fetchUpdate(false,{});
            expect(current.status==UpdateStatus::Current && current.release.tag==result.release.tag,
                   "this build was not reported as current");
            std::wcout << version << L" is current.\n";
            winrt::uninit_apartment();
            return 0;
        }
        constexpr auto exe=L"ClipboardSaver-Setup-x64.exe", zip=L"ClipboardSaver-Portable-x64.zip";
        constexpr auto repo=L"sample/project", origin=L"https://github.com";
        const auto stable=metadata(L"v1.10.0",exe,origin,digest);
        auto release=parseRelease(stable,repo,false);
        expect(release.asset && release.asset->bytes==3 && release.notes==L"synthetic notes","stable installer metadata");
        expect(!parseRelease(stable,repo,true).asset,"installer accepted for portable client");
        expect(parseRelease(metadata(L"v1.10.0",zip,origin,digest),repo,true).asset.has_value(),"portable asset");
        expect(!parseRelease(metadata(L"v1.10.0",exe,L"https://example.invalid",digest),repo,false).asset,"foreign origin accepted");
        expect(!parseRelease(metadata(L"v1.10.0",exe,origin,L"abcd"),repo,false).asset,"short digest accepted");
        bool rejected=false;
        try { parseRelease(metadata(L"v2.0.0",exe,origin,digest,true),repo,false); } catch (...) { rejected=true; }
        expect(rejected,"prerelease accepted");
        rejected=false;
        try { parseRelease(L"{malformed",repo,false); } catch (...) { rejected=true; }
        expect(rejected,"malformed JSON accepted");
        expect(newerVersion(L"v1.10.0",L"1.2.9") && !newerVersion(L"1.1.9",L"1.2.0") &&
               !newerVersion(L"1.2.0",L"1.2.0") && !newerVersion(L"2.0.0-beta",L"1.2.0"),"numeric stable versions");
        expect(checkDigest({'a','b','c'},digest) && !checkDigest({'A','b','c'},digest),"known SHA-256 and mismatch");
        expect(updateHttpStatus(200,true)==UpdateStatus::Ready &&
               updateHttpStatus(404,true)==UpdateStatus::NoRelease &&
               updateHttpStatus(404,false)==UpdateStatus::NetworkError &&
               updateHttpStatus(429,true)==UpdateStatus::RateLimited &&
               updateHttpStatus(503,true)==UpdateStatus::NetworkError &&
               updateHttpStatus(0,false)==UpdateStatus::NetworkError,"HTTP failure mapping");
        std::stop_source stopped;
        stopped.request_stop();
        expect(fetchUpdate(false,stopped.get_token()).status==UpdateStatus::Cancelled,"cancel before I/O");
        UpdateReport queued;
        queued.release=std::move(release);
        expect(fetchAsset(queued,stopped.get_token()).status==UpdateStatus::Cancelled,"download cancel before I/O");
        queued.release.tag=L"v1.0.0";
        expect(fetchAsset(queued,{}).status==UpdateStatus::NoAsset,"downgrade prevented");
        if (std::wstring_view(CS_UPDATE_REPOSITORY).empty())
            expect(fetchUpdate(false,{}).status==UpdateStatus::NotConfigured,"blank repository triggered transport");
        winrt::uninit_apartment();
        std::cout << "Stable release, package filtering, version comparison, SHA-256, and cancellation passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
    } catch (...) { std::cerr << "Unexpected update exception\n"; }
    return 1;
}
