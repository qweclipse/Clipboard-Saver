#include "worker.h"
#include "diagnostics.h"
#include <chrono>

namespace cs {
using namespace std::chrono_literals;

bool Worker::saveAuto(Settings settings,Stamp stamp,Payload payload) {
    const size_t bytes=payload.kind==Kind::Image?payload.image.capacity():payload.text.capacity()*sizeof(wchar_t);
    const size_t budget=settings.memory?std::min<size_t>(size_t(settings.memory)<<20,maxClipboardImage):maxClipboardImage;
    {
        std::scoped_lock guard(lock);
        auto& queue=tasks[Auto];
        // Retain accepted snapshots. An oversized snapshot can occupy the budget by itself.
        if (stopping || queue.size()>=4 || bytes>maxClipboardImage ||
            (autoBytes && autoBytes+bytes>budget)) return false;
        queue.push_back({[value=std::move(settings),stamp=std::move(stamp),data=std::move(payload)]
            (FileSaver& saver,const Sink& finish) {
                WorkResult result;
                result.automatic=true;
                result.id=stamp.id;
                try {
                    auto file=saver.save(value,stamp,data);
                    result.path=std::move(file.path);
                    result.duplicate=file.duplicate;
                    journalEvent(LogLevel::Debug,"AutoSave",file.duplicate?"Duplicate skipped":"Snapshot saved");
                } catch (const Error& error) {
                    const bool full=error.code==ERROR_DISK_FULL || error.code==ERROR_HANDLE_DISK_FULL ||
                        error.code==static_cast<DWORD>(HRESULT_FROM_WIN32(ERROR_DISK_FULL)) ||
                        error.code==static_cast<DWORD>(STG_E_MEDIUMFULL);
                    journalEvent(LogLevel::Error,"AutoSave",full?"Disk is full":"Snapshot export failed",error.code);
                    result.message=error.message;
                } catch (...) {
                    journalEvent(LogLevel::Error,"AutoSave","Snapshot export failed");
                    result.message=errorText();
                }
                finish(std::move(result));
            },bytes});
        autoBytes+=bytes;
    }
    available.notify_one();
    return true;
}

void AutoCapture::submit(ClipboardMoment clipboard,const Settings& settings) {
    std::scoped_lock guard(lock);
    if (lastSnapshot==clipboard || active==clipboard || (pending && pending->clipboard==clipboard)) return;
    if (pending) journalEvent(LogLevel::Warn,"AutoSave","New clipboard event superseded an unread event");
    Stamp stamp;
    GetLocalTime(&stamp.time);
    stamp.id=L"current:"+std::to_wstring(clipboard.sequence);
    pending=Request{clipboard,settings,std::move(stamp),epoch,GetTickCount64()};
    wake.notify_one();
}
void AutoCapture::cancel() {
    std::scoped_lock guard(lock);
    pending.reset();
    active.reset();
    lastSnapshot.reset();
    ++epoch;
    wake.notify_one();
}

void AutoCapture::run(std::stop_token stop) {
    constexpr std::chrono::milliseconds retry[]{10ms,25ms,50ms,100ms,100ms};
    while (!stop.stop_requested()) {
        std::unique_lock guard(lock);
        if (!wake.wait(guard,stop,[&]{return pending.has_value();})) return;
        auto request=std::move(*pending);
        pending.reset();
        active=request.clipboard;
        guard.unlock();
        try {
            for (size_t attempt=0;!stop.stop_requested();++attempt) {
                auto data=currentClipboard(nullptr,request.clipboard.sequence,true,request.settings,{},request.clipboard.owner);
                guard.lock();
                if (epoch!=request.epoch || stop.stop_requested()) break;
                switch (data.status) {
                case ClipResult::Ready:
                    lastSnapshot=ClipboardMoment{data.sequence,request.clipboard.owner};
                    if (pending && pending->clipboard==lastSnapshot) pending.reset();
                    journalEvent(LogLevel::Debug,"AutoSave","Clipboard snapshot captured",0,
                        static_cast<unsigned>(GetTickCount64()-request.started));
                    if (!worker.saveAuto(std::move(request.settings),std::move(request.stamp),std::move(data.payload)))
                        journalEvent(LogLevel::Warn,"AutoSave","Save queue count or byte budget reached");
                    break;
                case ClipResult::Busy: case ClipResult::Pending:
                    if (!attempt) journalEvent(LogLevel::Debug,"AutoSave",data.status==ClipResult::Busy?
                        "Clipboard busy, retrying":"Advertised clipboard data pending, retrying");
                    if (data.status==ClipResult::Pending) {
                        request.clipboard.sequence=data.sequence;
                        active=request.clipboard;
                        if (pending && pending->clipboard==active) pending.reset();
                    }
                    if (!pending && attempt<std::size(retry)) {
                        wake.wait_for(guard,stop,retry[attempt],[&]{return pending.has_value() || epoch!=request.epoch;});
                        if (!pending && epoch==request.epoch && !stop.stop_requested()) { guard.unlock(); continue; }
                    }
                    if (pending || (epoch==request.epoch && !stop.stop_requested()))
                        journalEvent(LogLevel::Warn,"AutoSave",pending?"New clipboard event replaced unread data":
                            data.status==ClipResult::Busy?"Clipboard remained busy":"Advertised clipboard data never became available");
                    break;
                case ClipResult::Changed:
                    journalEvent(LogLevel::Warn,"AutoSave","Clipboard changed before snapshot");
                    break;
                case ClipResult::Excluded:
                    journalEvent(LogLevel::Debug,"AutoSave","Clipboard monitoring excluded by source");
                    break;
                case ClipResult::Disabled:
                    journalEvent(LogLevel::Debug,"AutoSave","Available clipboard formats are disabled");
                    break;
                case ClipResult::Unsupported:
                    journalEvent(LogLevel::Debug,"AutoSave","Clipboard has no supported format");
                    break;
                case ClipResult::TooLarge:
                    journalEvent(LogLevel::Warn,"AutoSave","Clipboard item exceeds the size limit");
                    break;
                }
                break;
            }
        } catch (...) {
            journalEvent(LogLevel::Warn,"AutoSave","Clipboard snapshot failed");
        }
        if (!guard.owns_lock()) guard.lock();
        if (epoch==request.epoch) active.reset();
    }
}
}
