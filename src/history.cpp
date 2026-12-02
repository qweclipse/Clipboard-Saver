
#include "app.h"
#include <shobjidl.h>
#include <windowsx.h>
#include <psapi.h>

namespace cs {
namespace {
fs::path chooseFile(HWND owner, const Settings& settings, const Stamp& stamp, Kind kind) {
    ComPtr<IFileSaveDialog> dialog;
    check(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)), tr(S::SaveDialog));
    auto extension = kind == Kind::Image ? L"png" : L"txt";
    COMDLG_FILTERSPEC filter{kind == Kind::Image ? tr(S::PngImage) : tr(S::Utf8Text),
                             kind == Kind::Image ? L"*.png" : L"*.txt"};
    dialog->SetFileTypes(1, &filter);
    dialog->SetDefaultExtension(extension);
    dialog->SetOptions(FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR | FOS_NODEREFERENCELINKS);
    dialog->SetTitle(tr(S::SaveAsTitle));
    SYSTEMTIME time = stamp.time;
    if (!settings.copyTime || !time.wYear) GetLocalTime(&time);
    auto suggested = exportPath(settings, time, kind, 1);
    dialog->SetFileName(suggested.filename().c_str());
    auto candidate = fs::is_directory(suggested.parent_path()) ? suggested.parent_path() : settings.folder;
    if (absoluteLocal(candidate) && GetDriveTypeW(candidate.root_path().c_str()) != DRIVE_REMOTE) {
        ComPtr<IShellItem> initial;
        if (SUCCEEDED(SHCreateItemFromParsingName(candidate.c_str(), nullptr, IID_PPV_ARGS(&initial))))
            dialog->SetDefaultFolder(initial.Get());
    }
    HRESULT status = dialog->Show(owner);
    if (status == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return {};
    check(status, tr(S::ChooseLocation));
    ComPtr<IShellItem> item;
    check(dialog->GetResult(&item), tr(S::ChooseFile));
    wchar_t* path{};
    check(item->GetDisplayName(SIGDN_FILESYSPATH, &path), tr(S::LocalPath));
    const auto free = std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)>(path, CoTaskMemFree);
    return path;
}

std::wstring rowName(const Row& row, bool saved, bool favorite) {
    auto name = row.snippet.empty() ? (row.item.current() ? tr(S::CurrentContents) :
                row.item.image ? tr(S::Image) : tr(row.details ? S::EmptyText : S::Text)) : row.snippet;
    if (row.item.stamp.time.wYear) name += L" " + clockLabel(row.item.stamp.time, true) + L" " +
        clockLabel(row.item.stamp.time, false);
    if (saved) name += tr(S::SavedTag);
    if (favorite) name += tr(S::FavoriteTag);
    return name;
}
}

S historyStateLabel(HistoryState state) {
    if (state==HistoryState::Enabled) return S::HistoryIndicatorOn;
    if (state==HistoryState::Disabled) return S::HistoryIndicatorOff;
    return S::HistoryIndicatorUnknown;
}

bool App::checkHistoryState() {
#ifdef CS_UI_FIXTURE
    const auto next=fixtureHistoryState;
    const DWORD error=next==HistoryState::Unknown?ERROR_NOT_SUPPORTED:0;
#else
    auto next=HistoryState::Unknown;
    DWORD error{};
    try {
        next=dt::Clipboard::IsHistoryEnabled()?HistoryState::Enabled:HistoryState::Disabled;
    } catch (const winrt::hresult_error& failure) {
        error=static_cast<DWORD>(failure.code().value);
    }
#endif
    if (historyStateChecked && next==historyState) return false;
    historyState=next;
    historyStateChecked=true;
    historyDirty=true;
    SetDlgItemTextW(window,HistoryIndicator,tr(historyStateLabel(next)));
    InvalidateRect(GetDlgItem(window,HistoryIndicator),nullptr,FALSE);
    ShowWindow(GetDlgItem(window,SystemSettings),next==HistoryState::Disabled?SW_SHOWNA:SW_HIDE);
    if (settingsWindow) PostMessageW(settingsWindow,historyStateChanged,0,0);
    if (next==HistoryState::Unknown)
        journalEvent(LogLevel::Warn,"History","Could not determine Windows clipboard history state",error);
    else if (next==HistoryState::Enabled)
        journalEvent(LogLevel::Info,"History","Windows clipboard history enabled");
    else {
        journalEvent(LogLevel::Info,"History","Windows clipboard history disabled");
#ifndef CS_UI_FIXTURE
        DWORD allowed{}, bytes=sizeof allowed;
        if (RegGetValueW(HKEY_LOCAL_MACHINE,L"Software\\Policies\\Microsoft\\Windows\\System",L"AllowClipboardHistory",
                RRF_RT_REG_DWORD,nullptr,&allowed,&bytes)==ERROR_SUCCESS && !allowed)
            journalEvent(LogLevel::Warn,"History","Windows policy disallows clipboard history",ERROR_ACCESS_DISABLED_BY_POLICY);
#endif
    }
    return true;
}

void App::openHistorySettings(HWND owner) {
#ifdef CS_UI_FIXTURE
    (void)owner;
    journalEvent(LogLevel::Info,"History","Fixture requested ms-settings:clipboard");
#else
    const auto result=reinterpret_cast<INT_PTR>(ShellExecuteW(owner,L"open",L"ms-settings:clipboard",nullptr,nullptr,SW_SHOWNORMAL));
    if (result<=32) {
        journalEvent(LogLevel::Warn,"History","Could not open Windows clipboard settings",static_cast<DWORD>(result));
        MessageBoxW(owner,tr(S::HistorySettingsFailed),tr(S::AppTitle),MB_OK|MB_ICONWARNING);
    }
#endif
}

void App::refreshHistory() {
    if (quitting) return;
    checkHistoryState();
    if (!IsWindowVisible(window)) return;
    closeHover();
    if (historyState!=HistoryState::Enabled) {
        if (auto operation=std::exchange(history,nullptr)) {
            KillTimer(window,historyTimeout);
            try { operation.Cancel(); } catch (...) {}
        }
        listing=false;
        historyDirty=false;
        setSource(historyState==HistoryState::Disabled?S::HistoryDisabled:S::HistoryUnavailable);
        liveFallback();
        return;
    }
#ifdef CS_UI_FIXTURE
    if (rows.empty() || showingCurrent) rows = fixtureRows();
    showingCurrent=false;
    historyAvailable = true;
    setSource(S::HistorySource);
    rebuildList();
    KillTimer(window,viewTimer);
    requestPreviews();
    return;
#endif
    historyDirty = false;
    if (listing) {
        historyDirty = true;
        return;
    }
    // The access check belongs on the foreground UI thread. Detail and file I/O use the worker.
    if (GetForegroundWindow() != window) {
        historyDirty = true;
        if (!historyAvailable) setStatus(tr(S::FocusForHistory));
        return;
    }
    auto dispatchChange = [target = window](auto const&, auto const&) {
        PostMessageW(target, historyChanged, 0, 0);
    };
    if (!historyEvents) {
        try {
            historySubscription = dt::Clipboard::HistoryChanged(dispatchChange);
            historyEvents = true;
        } catch (...) {}
    }
    historyAvailable = false;
    try {
        if (sourceStatus!=S::HistoryLoading) setStatus(tr(S::HistoryLoading));
        history = dt::Clipboard::GetHistoryItemsAsync();
        listing = true;
        history.Completed([target = window](auto const&, auto) { PostMessageW(target, historyReady, 0, 0); });
        SetTimer(window, historyTimeout, 7000, nullptr);
    } catch (const winrt::hresult_error& error) {
        journalEvent(LogLevel::Error, "History", "GetHistoryItemsAsync failed", static_cast<DWORD>(error.code().value));
        history = nullptr;
        listing = false;
        setSource(S::HistoryRequestFailed);
        liveFallback();
    }
}
void App::finishHistory() {
    if (!history || history.Status() == winrt::Windows::Foundation::AsyncStatus::Started) return;
    KillTimer(window, historyTimeout);
    listing = false;
    auto operation = std::exchange(history, nullptr);
    if (!IsWindowVisible(window) || quitting) return;
    try {
        auto result = operation.GetResults();
        if (result.Status() != dt::ClipboardHistoryItemsResultStatus::Success) {
            const bool denied = result.Status() == dt::ClipboardHistoryItemsResultStatus::AccessDenied;
            checkHistoryState();
            setSource(denied ? S::HistoryDenied : historyState==HistoryState::Disabled?S::HistoryDisabled:S::HistoryUnavailable);
            if (denied) journalEvent(LogLevel::Warn, "History", "Access denied", ERROR_ACCESS_DENIED);
            liveFallback();
        } else {
            std::vector<Row> next;
            for (auto item : result.Items()) {
                try {
                    auto view = item.Content();
                    bool image = view.Contains(dt::StandardDataFormats::Bitmap()) || view.Contains(L"PNG");
                    bool text = view.Contains(dt::StandardDataFormats::Text());
                    if (!image && !text) continue;
                    std::wstring id(item.Id());
                    auto previous = std::find_if(rows.begin(), rows.end(), [&](const Row& row) {
                        return row.item.stamp.id == id;
                    });
                    Row row;
                    if (previous != rows.end()) row = std::move(*previous);
                    row.item = {item, {historyTime(item), std::move(id)}, image, text};
                    row.requested = false;
                    next.push_back(std::move(row));
                } catch (const winrt::hresult_error&) {}
            }
            cancelView();
            rows = std::move(next);
            std::ranges::stable_sort(rows, [](const Row& a, const Row& b) {
                return a.item.native.Timestamp() > b.item.native.Timestamp();
            });
            historyAvailable = true;
            if (std::exchange(showingCurrent,false))
                journalEvent(LogLevel::Info,"History","Windows clipboard history access restored");
            setSource(rows.empty() ? S::HistoryEmpty : S::HistorySource);
            journalEvent(LogLevel::Debug, "History", "System history loaded");
            rebuildList();
            searchItems();
            KillTimer(window,viewTimer);
            requestPreviews();
        }
    } catch (const winrt::hresult_error& error) {
        journalEvent(LogLevel::Warn, "History", "History result failed", static_cast<DWORD>(error.code().value));
        setSource(S::HistoryUnavailable);
        liveFallback();
    } catch (...) {
        journalEvent(LogLevel::Error, "History", "History result failed");
        setSource(S::HistoryUnavailable);
        liveFallback();
    }
    if (historyDirty) SetTimer(window, historyTimer, 160, nullptr);
}
void App::liveFallback() {
    cancelView();
    historyAvailable = false;
    showingCurrent=true;
    rows.clear();
#ifdef CS_UI_FIXTURE
    auto current=fixtureRows();
    if (!current.empty()) {
        rows.push_back(std::move(current.front()));
        rows.front().item.sequence=fixtureClipboardSequence;
    }
#else
    static const UINT png = RegisterClipboardFormatW(L"PNG");
    bool image = IsClipboardFormatAvailable(CF_DIB) || IsClipboardFormatAvailable(CF_DIBV5) ||
                 IsClipboardFormatAvailable(CF_BITMAP) ||
                 (png && IsClipboardFormatAvailable(png));
    bool text = IsClipboardFormatAvailable(CF_UNICODETEXT) != FALSE;
    if (text || image) {
        Row row;
        row.item.sequence = GetClipboardSequenceNumber();
        row.item.stamp.id = L"current:" + std::to_wstring(row.item.sequence);
        row.item.image = image;
        row.item.text = text;
        row.details = true;
        rows.push_back(std::move(row));
    }
#endif
    setStatus({});
    rebuildList();
}
Row* App::selection() {
    const auto index = SendMessageW(list, LB_GETCURSEL, 0, 0);
    return index >= 0 && static_cast<size_t>(index) < visible.size() && visible[index] < rows.size()
        ? &rows[visible[index]] : nullptr;
}
void App::rebuildList() {
    std::wstring selected;
    if (auto row = selection()) selected = row->item.stamp.id;
    hoverRow = -1;
    hoverAction = 0;
    visible.clear();
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    SendMessageW(list, LB_RESETCONTENT, 0, 0);
    size_t index = 0;
    for (size_t i = 0; i < rows.size(); ++i) {
        const auto& row = rows[i];
        const bool favorite = favorites.contains(row.item.stamp.id);
        if (category == Images && !row.item.image) continue;
        if (category == Text && !row.item.text) continue;
        if (category == Favorites && !favorite) continue;
        if (!query.empty() && !showingCurrent && (!row.searched || !row.matched)) continue;
        if (category == Recent && visible.size() >= 8) break;
        auto item = rowName(row, saved.contains(row.item.stamp.id), favorite);
        if (SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(item.c_str())) < 0) break;
        if (row.item.stamp.id == selected) index = visible.size();
        visible.push_back(i);
    }
    if (!visible.empty()) {
        SendMessageW(list, LB_SETCURSEL, index, 0);
    }
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list, nullptr, TRUE);
    syncScroll();
    if (hoverItem && !std::ranges::any_of(visible,[&](size_t i){return rows[i].item.stamp.id==hoverItem->stamp.id;}))
        closePreview();
    if (IsWindowVisible(window)) SetTimer(window, viewTimer, 45, nullptr);
    if (!query.empty() && visible.empty() && historyAvailable) {
        const bool pending = std::ranges::any_of(rows, [](const Row& row) {
            return row.item.text && !row.searched;
        });
        setStatus(pending ? tr(S::SearchInProgress) : tr(S::NoMatches));
    }
}
void App::cancelView() {
    ++viewVersion;
    if (worker) worker->clear(Worker::View);
    for (auto& row : rows) row.requested = false;
    KillTimer(window, viewTimer);
}
void App::searchItems() {
    if (query.empty() || !IsWindowVisible(window)) return;
    const auto producer = worker.get();
    const auto epoch = viewVersion.load();
    for (auto& row : rows) {
        if (!row.item.text || row.item.current() || row.searched || row.requested) continue;
        auto item = row.item;
        row.requested = worker->enqueue(Worker::View, [item = std::move(item), query = query, version = epoch, producer, generation = &viewVersion]
            (FileSaver&, const Worker::Sink& finish) {
                WorkResult result;
                result.type = WorkResult::Search;
                result.id = item.stamp.id;
                result.version = version;
                CancelWork cancel = [&] { return producer->urgent() || generation->load() != version; };
                try {
                    if (cancel()) { result.cancelled = true; finish(std::move(result)); return; }
                    auto data = itemData(item, Kind::Text, cancel);
                    result.match = containsText(data.text, query);
                    if (result.match) result.snippet = shorten(data.text);
                } catch (...) {}
                result.cancelled = cancel();
                finish(std::move(result));
            });
        if (!row.requested) break;
    }
}
void App::requestPreviews() {
    if (!IsWindowVisible(window)) return;
    if (!query.empty()) searchItems();
    if (visible.empty()) return;
    RECT rect{};
    GetClientRect(list, &rect);
    int height = static_cast<int>(SendMessageW(list, LB_GETITEMHEIGHT, 0, 0));
    if (height <= 0) return;
    const auto top = static_cast<size_t>(SendMessageW(list, LB_GETTOPINDEX, 0, 0));
    const size_t end = std::min(visible.size(), top + rect.bottom / height + 2);
    for (size_t i = 0; i < visible.size(); ++i)
        if (i < top || i >= end) rows[visible[i]].previewDeferred = false;
    const auto producer = worker.get();
    const auto epoch = viewVersion.load();
    for (size_t i = top; i < end; ++i) {
        auto& row = rows[visible[i]];
        row.lastUsed = GetTickCount64();
        if (row.requested || (row.details && (!row.item.image || row.preview || row.previewFailed ||
                                             row.previewDeferred || !settings.cache)))
            continue;
        auto item = row.item;
        if (item.current()) continue;
        row.requested = worker->enqueue(Worker::View, [item = std::move(item), version = epoch, producer, generation = &viewVersion,
                                                       needText = row.snippet.empty(), cache = settings.cache]
            (FileSaver&, const Worker::Sink& finish) {
                WorkResult result;
                result.type = WorkResult::Details;
                result.id = item.stamp.id;
                result.version = version;
                CancelWork cancel = [&] { return producer->urgent() || generation->load() != version; };
                if (!cancel() && item.text && needText) {
                    try { result.snippet = shorten(itemData(item, Kind::Text, cancel).text); } catch (...) {}
                }
                if (!cancel() && item.image && cache) {
                    try {
                        auto data = itemData(item, Kind::Image, cancel);
                        if (cancel()) { result.cancelled = true; finish(std::move(result)); return; }
                        auto factory = imagingFactory();
                        result.preview = makePreview(factory.Get(), decodeImage(factory.Get(), data).Get(), 240, 168);
                    } catch (const winrt::hresult_error& error) {
                        if (!cancel()) journalEvent(LogLevel::Warn, "Images", "Image stream unavailable", static_cast<DWORD>(error.code().value));
                        result.message = tr(S::PreviewUnavailable);
                    } catch (...) {
                        if (!cancel()) journalEvent(LogLevel::Warn, "Images", "Preview could not be decoded");
                        result.message = tr(S::PreviewUnavailable);
                    }
                }
                result.cancelled = cancel();
                finish(std::move(result));
            });
        if (!row.requested) break;
    }
}
size_t App::cacheBytes() const {
    size_t bytes=0;
    for (const auto& row:rows) if (row.preview) bytes+=row.preview->pixels.size();
    return bytes;
}
bool App::trimCache(size_t bytesNeeded) {
    size_t total=cacheBytes(),max=static_cast<size_t>(settings.cache)<<20;
    PROCESS_MEMORY_COUNTERS_EX memory{sizeof memory};
    if (settings.memory && GetProcessMemoryInfo(GetCurrentProcess(),
        reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof memory)) {
        const size_t limit = static_cast<size_t>(settings.memory) << 20;
        const size_t used = memory.PrivateUsage > total ? memory.PrivateUsage - total : 0;
        max = std::min(max, used < limit ? limit - used : size_t(0));
        const bool over = used >= limit;
        if (over && !memoryWarning) journalEvent(LogLevel::Warn, "Memory", "Soft memory limit exceeded");
        memoryWarning = over;
    }
    auto top = SendMessageW(list, LB_GETTOPINDEX, 0, 0);
    auto rowHeight = SendMessageW(list, LB_GETITEMHEIGHT, 0, 0);
    RECT rect{};
    GetClientRect(list, &rect);
    std::vector<bool> onscreen(rows.size(), false);
    if (bytesNeeded && top >= 0 && rowHeight > 0) {
        size_t end = std::min(visible.size(), static_cast<size_t>(top + rect.bottom / rowHeight + 2));
        for (size_t i = static_cast<size_t>(top); i < end; ++i) onscreen[visible[i]] = true;
    }
    while (total && total + bytesNeeded > max) {
        auto oldest = rows.end();
        for (auto it = rows.begin(); it != rows.end(); ++it) {
            if (it->preview && !onscreen[it - rows.begin()] &&
                (oldest == rows.end() || it->lastUsed < oldest->lastUsed)) oldest = it;
        }
        if (oldest == rows.end()) break;
        total -= oldest->preview->pixels.size();
        oldest->preview.reset();
    }
    InvalidateRect(list, nullptr, FALSE);
    return total + bytesNeeded <= max;
}

void App::processResults() {
    if (!worker) return;
    bool redraw = false;
    for (auto& result : worker->take()) {
        if (result.type==WorkResult::ViewerImage || result.type==WorkResult::ViewerText) {
            if (viewer && hoverItem && result.version==previewEpoch && result.id==hoverItem->stamp.id) {
                if (!result.message.empty()) viewer->error(result.message.c_str());
                else viewer->display(std::move(result.preview),result.snippet,result.clipped);
            }
            continue;
        }
        if (result.type == WorkResult::Saved) {
            if (!result.path.empty()) {
                if (!result.id.empty()) {
                    if (saved.size() >= 512) saved.erase(saved.begin());
                    saved[result.id] = result.path;
                    redraw = true;
                }
                if (!result.duplicate || !result.automatic)
                    setStatus(result.duplicate ? tr(S::AlreadySaved) : tr(S::SavedPrefix) + result.path.filename().native());
                if (settings.notice && settings.successNotice && !result.duplicate &&
                    (result.automatic || !IsWindowVisible(window)))
                    updateTray(false, tr(S::FileSaved));
            } else if (!result.message.empty()) {
                setStatus(result.message);
                if (settings.notice && !IsWindowVisible(window)) updateTray(false, result.message.c_str(), true);
            }
            continue;
        }
        if (result.version != viewVersion) continue;
        auto row = std::find_if(rows.begin(), rows.end(), [&](const Row& candidate) {
            return candidate.item.stamp.id == result.id;
        });
        if (row == rows.end()) continue;
        row->requested = false;
        if (result.cancelled) {
            if (IsWindowVisible(window)) SetTimer(window,viewTimer,80,nullptr);
            continue;
        }
        if (!result.snippet.empty()) row->snippet = std::move(result.snippet);
        if (result.type == WorkResult::Search) {
            row->searched = true;
            row->matched = result.match;
        } else {
            row->details = true;
            if (result.preview) {
                row->width = result.preview->sourceWidth;
                row->height = result.preview->sourceHeight;
                row->previewDeferred = !trimCache(result.preview->pixels.size());
                if (!row->previewDeferred) row->preview = std::move(result.preview);
            }
            row->previewFailed = !result.message.empty();
        }
        redraw = true;
    }
    if (redraw) rebuildList();
}
void App::clipboardEvent(ClipboardMoment event) {
    if (selectingClipboard || event==observed) return;
    observed=event;
    if (settings.automatic && !paused && (settings.images || settings.text)) {
        if (!autoCapture) autoCapture=std::make_unique<AutoCapture>(*worker);
        autoCapture->submit(event,settings);
    }
    if (IsWindowVisible(window) && !historyAvailable && showingCurrent && !listing) {
        if (hoverItem && hoverItem->current()) closePreview();
        liveFallback();
    }
}
void App::saveCurrent(DWORD sequence,const fs::path& path,std::optional<Kind> kind) {
    Stamp at;
    GetLocalTime(&at.time);
    at.id = L"current:" + std::to_wstring(sequence);
    bool queued=worker->enqueue(Worker::User,
        [sequence,value=settings,stamp=std::move(at),path,kind](FileSaver& saver,const Worker::Sink& finish) {
            WorkResult result;
            result.id = stamp.id;
            try {
                ClipResult data;
                for (int attempt = 0; attempt < 5; ++attempt) {
#ifdef CS_UI_FIXTURE
                    return;
#else
                    data=currentClipboard(nullptr,sequence,false,value,kind);
#endif
                    if (data.status!=ClipResult::Busy && data.status!=ClipResult::Pending) break;
                    Sleep(35);
                }
                if (data.status == ClipResult::Ready) {
                    auto file=saver.save(value,stamp,data.payload,path);
                    result.path = std::move(file.path);
                    result.duplicate = file.duplicate;
                } else if (data.status==ClipResult::Busy || data.status==ClipResult::Pending) {
                    journalEvent(LogLevel::Warn, "Clipboard", "Clipboard remained busy");
                    result.message = tr(S::ClipboardBusy);
                }
                else if (data.status == ClipResult::Changed) result.message = tr(S::ClipboardChanged);
                else result.message = tr(S::ClipboardEmpty);
            } catch (...) {
                journalEvent(LogLevel::Error, "Storage", "Current clipboard save failed");
                result.message = errorText();
            }
            finish(std::move(result));
        });
    if (!queued) {
        journalEvent(LogLevel::Warn, "Worker", "Save queue full");
        setStatus(tr(S::QueueFull));
        if (settings.notice && !IsWindowVisible(window))
            updateTray(false, tr(S::QueueFull), true);
    } else setStatus(tr(S::SavingCurrent));
}
void App::saveRow(Row& row, Kind kind, bool choosePath) {
    auto item = row.item;
    fs::path path;
    if (choosePath) {
        menuOpen = true;
        try { path = chooseFile(window, settings, item.stamp, kind); }
        catch (...) { menuOpen = false; throw; }
        menuOpen = false;
        if (path.empty()) return;
    }
    if (item.current()) {
        saveCurrent(item.sequence,path,kind);
        return;
    }
    auto queued = worker->enqueue(Worker::User, [item = std::move(item), kind, path, value = settings]
        (FileSaver& saver, const Worker::Sink& finish) {
            WorkResult result;
            result.id = item.stamp.id;
            try {
                auto data = itemData(item, kind);
                auto file = saver.save(value, item.stamp, data, path);
                result.path = std::move(file.path);
                result.duplicate = file.duplicate;
            } catch (const winrt::hresult_error& error) {
                journalEvent(LogLevel::Warn, "History", "Item data unavailable", static_cast<DWORD>(error.code().value));
                result.message = tr(S::HistoryItemGone);
            } catch (...) {
                journalEvent(LogLevel::Error, "Storage", "History item save failed");
                result.message = errorText();
            }
            finish(std::move(result));
        });
    if (!queued) journalEvent(LogLevel::Warn, "Worker", "Save queue full");
    setStatus(queued ? tr(S::SavingItem) : tr(S::QueueFull));
}

void App::copyRow(Row& row,bool paste) {
    if (row.item.current()) return;
    cancelChoice();
    cancelPaste();
    const auto target=pasteTarget;
    selectingClipboard=true;
    try {
#ifdef CS_UI_FIXTURE
        selectingClipboard=false;
        observed={fixtureClipboardSequence,nullptr};
#else
        auto result = dt::Clipboard::SetHistoryItemAsContent(row.item.native);
        selectingClipboard=false;
        if (result != dt::SetHistoryItemAsContentStatus::Success) {
            journalEvent(LogLevel::Warn,"Paste","Clipboard history selection failed");
            setStatus(tr(S::CopyFailedRefresh));
            return;
        }
        observed=clipboardMoment();
#endif
        if (paste) queuePaste(target,observed.sequence);
#ifdef CS_UI_FIXTURE
        else ++fixtureCopies;
#else
        else if (compact && settings.closeAfterCopy) hide();
        else setStatus(tr(S::ItemCopied));
#endif
    } catch (...) {
        selectingClipboard=false;
        journalEvent(LogLevel::Warn,"Paste","Could not set clipboard history item");
        setStatus(tr(S::CopyUnavailable));
    }
}
void App::deleteRow(Row& row) {
    if (row.item.current()) return;
#ifdef CS_UI_FIXTURE
    return; // Synthetic items have no Windows clipboard representation.
#endif
    auto item = row.item;
    menuOpen = true;
    const auto answer = MessageBoxW(window, tr(S::ConfirmRemove),
        L"Clipboard Saver", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2);
    menuOpen = false;
    if (answer != IDYES) return;
    try {
        if (!dt::Clipboard::DeleteItemFromHistory(item.native)) {
            setStatus(tr(S::RemoveUnavailable));
            return;
        }
    } catch (...) { setStatus(tr(S::RemoveDenied)); return; }
    if (favorites.erase(item.stamp.id)) {
        std::wstring ids;
        for (const auto& id : favorites) ids += id + L'\n';
        try { writeUnicode(config.parent_path() / L"Favorites.txt", ids); } catch (...) {}
    }
    refreshHistory();
}
void App::readFavorites() {
    auto data = readUnicode(config.parent_path() / L"Favorites.txt", 512 << 10);
    size_t start = 0;
    while (start < data.size() && favorites.size() < 1024) {
        size_t end = data.find(L'\n', start);
        auto id = data.substr(start, end - start);
        if (!id.empty() && id.size() < 256) favorites.insert(std::move(id));
        if (end == data.npos) break;
        start = end + 1;
    }
}
void App::starRow(Row& row) {
    if (row.item.current()) return;
    auto update = favorites;
    auto id = row.item.stamp.id;
    if (!update.erase(id)) {
        if (update.size() >= 1024) throw Error(tr(S::FavoritesFull));
        update.insert(id);
    }
    std::wstring ids;
    for (const auto& entry : update) ids += entry + L'\n';
    writeUnicode(config.parent_path() / L"Favorites.txt", ids);
    favorites.swap(update);
    rebuildList();
}
void App::listContext(POINT position) {
    if (position.x != -1 || position.y != -1) {
        POINT local = position;
        ScreenToClient(list, &local);
        auto hit = SendMessageW(list, LB_ITEMFROMPOINT, 0, MAKELPARAM(local.x, local.y));
        if (HIWORD(hit) || LOWORD(hit) >= visible.size()) return;
        SendMessageW(list, LB_SETCURSEL, LOWORD(hit), 0);
    } else {
        RECT rect{};
        if (SendMessageW(list, LB_GETITEMRECT, SendMessageW(list, LB_GETCURSEL, 0, 0),
            reinterpret_cast<LPARAM>(&rect)) == LB_ERR) return;
        position = {rect.left + MulDiv(30, dpi, 96), rect.top + MulDiv(20, dpi, 96)};
        ClientToScreen(list, &position);
    }
    auto row = selection();
    if (!row) return;
    cancelChoice();
    const auto menuItem = row->item.stamp.id;
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
#ifdef CS_UI_FIXTURE
    ++fixtureMenus;
    DestroyMenu(menu);
    return;
#endif
    closeHover();
    auto kind = preferred(row->item, settings);
    if (kind) {
        if (settings.previews) AppendMenuW(menu,MF_STRING,ViewItem,tr(S::ViewItem));
        AppendMenuW(menu, MF_STRING, Save, (tr(S::SaveMenu) + keyLabel(settings.keys[SaveKey])).c_str());
        AppendMenuW(menu, MF_STRING, SaveAs, tr(S::SaveAs));
        if (row->item.image && row->item.text) {
            AppendMenuW(menu, MF_STRING, SaveOther, *kind == Kind::Image ? tr(S::SaveText) : tr(S::SaveImage));
            AppendMenuW(menu, MF_STRING, SaveAsOther, *kind == Kind::Image ? tr(S::SaveTextAs) : tr(S::SaveImageAs));
        }
    }
    if (auto it = saved.find(row->item.stamp.id); it != saved.end() && fs::is_regular_file(it->second))
        AppendMenuW(menu, MF_STRING, Reveal, tr(S::RevealFile));
    if (!row->item.current()) {
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu,MF_STRING,Copy,tr(S::CopyOnlyMenu));
        const bool target=pasteTarget.valid();
        AppendMenuW(menu,MF_STRING|(target?MF_ENABLED:MF_GRAYED),CopyAndPaste,tr(S::CopyPaste));
        AppendMenuW(menu, MF_STRING, Favorite, favorites.contains(row->item.stamp.id)
            ? tr(S::Unfavorite) : tr(S::Favorite));
        AppendMenuW(menu, MF_STRING, Remove, tr(S::Remove));
    }
    const std::pair<int,Glyph> symbols[]{
        {ViewItem,row->item.image?Glyph::Image:Glyph::Text},{Save,Glyph::Save},{SaveAs,Glyph::Save},
        {SaveOther,Glyph::Save},{SaveAsOther,Glyph::Save},{Reveal,Glyph::Folder},
        {Copy,Glyph::Clipboard},{CopyAndPaste,Glyph::Clipboard},{Favorite,Glyph::Star},{Remove,Glyph::Exit}
    };
    using MenuBitmap=std::unique_ptr<std::remove_pointer_t<HBITMAP>,decltype(&DeleteObject)>;
    std::vector<MenuBitmap> graphics;
    for (auto [id,glyph] : symbols) {
        MENUITEMINFOW info{sizeof info,MIIM_FTYPE};
        if (!GetMenuItemInfoW(menu,id,FALSE,&info)) continue;
        MenuBitmap menuIcon(iconBitmap(glyph,MulDiv(16,dpi,96),GetSysColor(COLOR_MENUTEXT)),DeleteObject);
        if (!menuIcon) continue;
        info.fMask=MIIM_BITMAP;
        info.hbmpItem=menuIcon.get();
        SetMenuItemInfoW(menu,id,FALSE,&info);
        graphics.push_back(std::move(menuIcon));
    }
    menuOpen = true;
    auto command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY,
                                  position.x, position.y, 0, window, nullptr);
    DestroyMenu(menu);
    menuOpen = false;
    if (command) {
        const auto chosen = std::ranges::find_if(visible, [&](size_t index) {
            return rows[index].item.stamp.id == menuItem;
        });
        if (chosen == visible.end()) setStatus(tr(S::HistoryItemGone));
        else {
            SendMessageW(list,LB_SETCURSEL,static_cast<WPARAM>(chosen-visible.begin()),0);
            runCommand(command);
        }
    }
}
}
