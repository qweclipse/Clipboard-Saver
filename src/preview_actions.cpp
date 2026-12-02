
#include "app.h"
#include <cmath>

namespace cs {
void App::closePreview() {
    ++previewEpoch;
    KillTimer(window,hoverTimer);
    KillTimer(window,closeTimer);
    hoverArmed=false;
    hoverItem.reset();
    if (worker) worker->clear(Worker::Peek);
    if (viewer) {
#ifndef CS_UI_FIXTURE
        const bool focus=viewer->contains(GetForegroundWindow());
#endif
        viewer.reset();
#ifndef CS_UI_FIXTURE
        if (focus && IsWindowVisible(window) && !quitting) SetForegroundWindow(window);
#endif
        journalEvent(LogLevel::Debug,"Preview","Viewer closed");
    }
}
void App::closeHover() {
    if (viewer && !viewer->isHover()) return;
    closePreview();
}
bool App::popupForeground(HWND other) const {
    return (viewer && viewer->contains(other)) || (tray && (tray==other || IsChild(tray,other)));
}
void App::leavePreview() {
    if (viewer && viewer->isHover())
        SetTimer(window,closeTimer,std::max(1u,settings.previewClose),nullptr);
    else if (hoverArmed) closeHover();
}
void App::considerHover(int index,POINT client) {
    if (!settings.previews || scroll.running || menuOpen || !IsWindowVisible(window) ||
        (viewer && !viewer->isHover())) return;
    if (index<0 || static_cast<size_t>(index)>=visible.size()) { leavePreview(); return; }
    const auto& item=rows[visible[index]].item;
    if (item.current() || (item.image && !settings.hoverImages) || (!item.image && !settings.hoverText)) {
        leavePreview();
        return;
    }
    auto r=cardThumbnail(cardBounds(historyRect(static_cast<size_t>(index)),dpi),dpi,compact,item.image);
    if (!PtInRect(&r,client)) { leavePreview(); return; }
    if (hoverItem && item.stamp.id==hoverItem->stamp.id) {
        KillTimer(window,closeTimer);
        return;
    }
    closeHover();
    MapWindowPoints(list,nullptr,reinterpret_cast<POINT*>(&r),2);
    hoverAnchor=r;
    hoverItem=item;
    hoverArmed=true;
    SetTimer(window,hoverTimer,std::max(1u,settings.previewDelay),nullptr);
}
void App::showPreview(const Item& selected,bool floating) {
    if (!settings.previews || (!selected.image && !selected.text)) return;
    Item item=selected;
    RECT anchor=hoverAnchor;
    if (!floating) {
        GetWindowRect(window,&anchor);
    }
    closePreview();
    hoverItem=std::move(item);
    hoverAnchor=anchor;
    viewer=std::make_unique<Viewer>();
    const Kind kind=hoverItem->image ? Kind::Image : Kind::Text;
    if (!viewer->open(window,anchor,floating,kind,settings,
            [this]{closePreview();},[this]{KillTimer(window,closeTimer);},
            [this]{leavePreview();},[this]{requestLarger(true);})) {
        closePreview();
        setStatus(tr(S::PreviewUnavailable));
        journalEvent(LogLevel::Warn,"Preview","Could not create viewer",GetLastError());
        return;
    }
    journalEvent(LogLevel::Debug,"Preview","Viewer opened");
    requestLarger(false);
}
void App::requestLarger(bool quality) {
    if (!viewer || !hoverItem) return;
    worker->clear(Worker::Peek);
    const auto epoch=++previewEpoch;
    auto dims=viewer->dimensions();
    const auto kind=hoverItem->image?Kind::Image:Kind::Text;
    const unsigned maxBytes=std::min(settings.memory?settings.memory:64u,64u)*1024u*1024u;
    const auto producer=worker.get();
    if (!producer->enqueue(Worker::Peek,
        [producer,item=*hoverItem,kind,epoch,generation=&previewEpoch,dims,maxBytes,quality
#ifndef CS_UI_FIXTURE
            ,value=settings
#endif
        ](FileSaver&,const Worker::Sink& finish) {
            WorkResult result;
            result.type=kind==Kind::Image?WorkResult::ViewerImage:WorkResult::ViewerText;
            result.version=epoch;
            result.id=item.stamp.id;
            CancelWork cancel=[&]{return generation->load()!=epoch || producer->urgent();};
            try {
                if (cancel()) { result.message=tr(S::PreviewInterrupted); finish(std::move(result)); return; }
                Payload payload;
#ifndef CS_UI_FIXTURE
                if (item.current()) {
                    auto current=currentClipboard(nullptr,item.sequence,false,value,kind);
                    if (current.status!=ClipResult::Ready) throw Error(tr(S::PreviewUnavailable));
                    payload=std::move(current.payload);
                } else
#endif
                    payload=itemData(item,kind,cancel);
                if (cancel()) { result.message=tr(S::PreviewInterrupted); finish(std::move(result)); return; }
                if (kind==Kind::Text) {
                    constexpr size_t cap=240000;
                    auto count=std::min(payload.text.size(),cap);
                    if (count<payload.text.size() && count && payload.text[count-1]>=0xd800 && payload.text[count-1]<=0xdbff) --count;
                    result.clipped=count<payload.text.size();
                    result.snippet.assign(payload.text.data(),count);
                } else {
                    const auto factory=imagingFactory();
                    const auto source=decodeImage(factory.Get(),payload);
                    UINT width{},height{};
                    check(source->GetSize(&width,&height),tr(S::ImageSize));
                    const double limit=std::sqrt((maxBytes*.45)/(double(width)*height*4));
                    const double baseline=std::min(double(std::max(200L,dims.right))/width,
                                                  double(std::max(150L,dims.bottom))/height);
                    const double scale=std::min({1.0,limit,quality?1.0:baseline});
                    result.clipped=quality && scale<1;
                    if (cancel()) { result.message=tr(S::PreviewInterrupted); finish(std::move(result)); return; }
                    result.preview=makePreview(factory.Get(),source.Get(),
                        std::max(1u,static_cast<unsigned>(width*scale)),
                        std::max(1u,static_cast<unsigned>(height*scale)),true);
                }
            } catch (...) {
                if (generation->load()!=epoch) return;
                result.message=cancel()?tr(S::PreviewInterrupted):tr(S::PreviewUnavailable);
                if (!cancel()) journalEvent(LogLevel::Warn,"Preview","Viewer data could not be loaded");
            }
            if (generation->load()==epoch) finish(std::move(result));
        })) viewer->error();
}
}
