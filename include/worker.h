
#pragma once
#include "core.h"
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.ApplicationModel.DataTransfer.h>
#include <winrt/Windows.Storage.Streams.h>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

namespace cs {
namespace dt = winrt::Windows::ApplicationModel::DataTransfer;
namespace streams = winrt::Windows::Storage::Streams;
inline constexpr UINT workReady = WM_APP + 1;
inline constexpr UINT historyReady = WM_APP + 2;
inline constexpr UINT historyChanged = WM_APP + 3;
inline constexpr UINT trayAction = WM_APP + 4;
inline constexpr UINT compactAction = WM_APP + 5;
inline constexpr UINT listClick = WM_APP + 6;
inline constexpr UINT settingsGone = WM_APP + 7;

struct Item {
    dt::ClipboardHistoryItem native{nullptr};
    Stamp stamp;
    bool image{}, text{};
    DWORD sequence{};
#ifdef CS_UI_FIXTURE
    std::shared_ptr<Payload> fixture;
    unsigned fixtureWidth{}, fixtureHeight{}, fixtureStyle{};
    bool current() const { return sequence || (!native && !fixture && !fixtureWidth); }
#else
    bool current() const { return !native; }
#endif
};
struct WorkResult {
    enum Type { Saved, Details, Search, ViewerImage, ViewerText } type = Saved;
    std::wstring id, message, snippet;
    std::optional<Preview> preview;
    fs::path path;
    unsigned version{};
    bool automatic{}, duplicate{}, match{}, clipped{}, cancelled{};
};

class Worker {
public:
    enum Priority { User, Auto, Peek, Journal, View, PriorityCount };
    using Sink = std::function<void(WorkResult)>;
    using Job = std::function<void(FileSaver&, const Sink&)>;
private:
    struct Task { Job run; size_t bytes{}; };
    std::mutex lock;
    std::condition_variable available;
    std::deque<Task> tasks[PriorityCount];
    size_t autoBytes{};
    std::deque<WorkResult> results;
    bool stopping = false;
    std::thread running;
public:
    Worker(HWND window, fs::path index);
    ~Worker();
    bool enqueue(Priority priority, Job job);
    bool saveAuto(Settings settings,Stamp stamp,Payload payload);
    void clear(Priority priority);
    bool urgent();
    std::deque<WorkResult> take();
};

class AutoCapture {
    struct Request { ClipboardMoment clipboard; Settings settings; Stamp stamp; unsigned epoch; ULONGLONG started; };
    Worker& worker;
    std::mutex lock;
    std::condition_variable_any wake;
    std::optional<Request> pending;
    std::optional<ClipboardMoment> active,lastSnapshot;
    unsigned epoch{};
    std::jthread thread;
    void run(std::stop_token stop);
public:
    explicit AutoCapture(Worker& saver) : worker(saver),thread([this](std::stop_token stop){run(stop);}) {}
    void submit(ClipboardMoment clipboard,const Settings& settings);
    void cancel();
};

std::wstring shorten(std::wstring_view value);
bool containsText(std::wstring_view value, std::wstring_view query);
using CancelWork = std::function<bool()>;
Payload itemData(const Item& item, Kind kind, const CancelWork& cancel = {});
Payload readData(const dt::DataPackageView& view, Kind kind, const CancelWork& cancel = {});
std::optional<Kind> preferred(const Item& item, const Settings& settings);
SYSTEMTIME historyTime(const dt::ClipboardHistoryItem& item);
}
