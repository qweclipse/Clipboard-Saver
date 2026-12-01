
#include "worker.h"
#include "diagnostics.h"
#include <windows.h>

namespace cs {
namespace {
template <class Operation>
auto completed(Operation operation, std::chrono::steady_clock::time_point deadline, const CancelWork& cancel) {
    using namespace std::chrono;
    auto remaining = duration_cast<winrt::Windows::Foundation::TimeSpan>(deadline - steady_clock::now());
    if (cancel) {
        while (operation.Status() == winrt::Windows::Foundation::AsyncStatus::Started) {
            if (cancel() || steady_clock::now() >= deadline) {
                operation.Cancel();
                throw Error(tr(S::ProviderTimeout));
            }
            Sleep(12);
        }
    } else if (remaining <= remaining.zero() ||
        operation.wait_for(remaining) == winrt::Windows::Foundation::AsyncStatus::Started) {
        operation.Cancel();
        throw Error(tr(S::ProviderTimeout));
    }
    return operation.GetResults();
}
}
Worker::Worker(HWND window, fs::path index) : running([this, window, index = std::move(index)] {
    Sink done = [this, window](WorkResult result) {
        std::scoped_lock guard(lock);
        if (stopping) return;
        const bool notify = results.empty();
        results.push_back(std::move(result));
        if (notify) PostMessageW(window, workReady, 0, 0);
    };
    if (FAILED(RoInitialize(RO_INIT_MULTITHREADED))) {
        WorkResult result;
        result.message = tr(S::WorkerInitFailed);
        done(std::move(result));
        std::scoped_lock guard(lock);
        stopping = true;
        return;
    }
    FileSaver saver(index);
    for (;;) {
        Task task;
        {
            std::unique_lock guard(lock);
            available.wait(guard, [this] {
                return stopping || std::ranges::any_of(tasks, [](const auto& queue) { return !queue.empty(); });
            });
            if (stopping && tasks[Journal].empty() && tasks[User].empty() && tasks[Auto].empty()) break;
            for (auto& queue : tasks) if (!queue.empty()) {
                task = std::move(queue.front());
                queue.pop_front();
                break;
            }
        }
        try { task.run(saver, done); }
        catch (...) {
            WorkResult result;
            result.message = errorText();
            done(std::move(result));
        }
        if (task.bytes) {
            task.run={};
            std::scoped_lock guard(lock);
            autoBytes-=task.bytes;
        }
    }
    RoUninitialize();
}) {}
Worker::~Worker() {
    {
        std::scoped_lock guard(lock);
        stopping = true;
        for (int i : {Peek, View}) tasks[i].clear();
    }
    available.notify_one();
    running.join();
}
bool Worker::enqueue(Priority priority, Job job) {
    {
        std::scoped_lock guard(lock);
        auto& queue = tasks[priority];
        constexpr size_t limit[]{8, 4, 1, 64, 50};
        if (stopping || queue.size() >= limit[priority]) return false;
        queue.push_back({std::move(job)});
    }
    available.notify_one();
    return true;
}
void Worker::clear(Priority priority) {
    std::scoped_lock guard(lock);
    if (priority==Auto) for (const auto& task:tasks[Auto]) autoBytes-=task.bytes;
    tasks[priority].clear();
}
bool Worker::urgent() {
    std::scoped_lock guard(lock);
    return stopping || !tasks[User].empty() || !tasks[Auto].empty();
}
std::deque<WorkResult> Worker::take() {
    std::scoped_lock guard(lock);
    std::deque<WorkResult> pending;
    pending.swap(results);
    return pending;
}

std::wstring shorten(std::wstring_view value) {
    std::wstring result;
    unsigned lines = 1;
    for (wchar_t ch : value) {
        if (result.size() >= 360 || lines > 3) {
            if (!result.empty() && result.back() >= 0xd800 && result.back() <= 0xdbff) result.pop_back();
            result += L"…";
            break;
        }
        if (ch == L'\r') continue;
        if (ch == L'\n') ++lines;
        if (ch == L'\t') ch = L' ';
        if (ch >= 32 || ch == L'\n') result += ch;
    }
    return result;
}
bool containsText(std::wstring_view value, std::wstring_view query) {
    return query.empty() || (!value.empty() && query.size() <= INT_MAX && value.size() <= INT_MAX &&
        FindNLSStringEx(LOCALE_NAME_USER_DEFAULT, FIND_FROMSTART | NORM_IGNORECASE,
                        value.data(), static_cast<int>(value.size()), query.data(), static_cast<int>(query.size()),
                        nullptr, nullptr, nullptr, 0) >= 0);
}
SYSTEMTIME historyTime(const dt::ClipboardHistoryItem& item) {
    ULARGE_INTEGER stamp{};
    stamp.QuadPart = static_cast<ULONGLONG>(item.Timestamp().time_since_epoch().count());
    FILETIME utc{stamp.LowPart, stamp.HighPart}, local{};
    SYSTEMTIME time{};
    if (FileTimeToLocalFileTime(&utc, &local)) FileTimeToSystemTime(&local, &time);
    return time;
}
std::optional<Kind> preferred(const Item& item, const Settings& settings) {
    if (item.text && (settings.prefer || !item.image)) return Kind::Text;
    if (item.image) return Kind::Image;
    return std::nullopt;
}
#ifdef CS_UI_FIXTURE
Payload fixtureImage(unsigned width,unsigned height,unsigned variant,const CancelWork& cancel);
#endif
Payload itemData(const Item& item, Kind kind, const CancelWork& cancel) {
#ifdef CS_UI_FIXTURE
    if (item.fixture) return *item.fixture;
    if (item.fixtureWidth) return fixtureImage(item.fixtureWidth,item.fixtureHeight,item.fixtureStyle,cancel);
#endif
    return readData(item.native.Content(), kind, cancel);
}
Payload readData(const dt::DataPackageView& view, Kind kind, const CancelWork& cancel) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(6);
    Payload result;
    result.kind = kind;
    if (kind == Kind::Text) {
        auto text = completed(view.GetTextAsync(), deadline,cancel);
        if (text.size() > 32u * 1024 * 1024) throw Error(tr(S::HistoryTextTooLarge));
        result.text = text;
        return result;
    }
    streams::IRandomAccessStream stream{nullptr};
    if (view.Contains(dt::StandardDataFormats::Bitmap())) {
        stream = completed(completed(view.GetBitmapAsync(), deadline,cancel).OpenReadAsync(), deadline,cancel);
    } else {
        auto data = completed(view.GetDataAsync(L"PNG"), deadline,cancel);
        if (auto ref = data.try_as<streams::IRandomAccessStreamReference>())
            stream = completed(ref.OpenReadAsync(), deadline,cancel);
        else stream = data.try_as<streams::IRandomAccessStream>();
    }
    if (!stream) throw Error(tr(S::ImageFormatUnavailable));
    const auto bytes = stream.Size();
    if (!bytes || bytes > 256ull * 1024 * 1024) throw Error(tr(S::ImageStreamTooLarge));
    auto input = stream.GetInputStreamAt(0);
    streams::DataReader reader(input);
    result.image.resize(static_cast<size_t>(bytes));
    for (size_t offset = 0; offset < bytes;) {
        if (cancel && cancel()) throw Error(tr(S::ProviderTimeout));
        uint32_t block = static_cast<uint32_t>(std::min<uint64_t>(bytes - offset, 1u << 20));
        if (completed(reader.LoadAsync(block), deadline,cancel) != block)
            throw Error(tr(S::ImageStreamTruncated));
        reader.ReadBytes(winrt::array_view<uint8_t>(result.image.data() + offset, result.image.data() + offset + block));
        offset += block;
    }
    return result;
}
}
