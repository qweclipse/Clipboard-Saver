
#include "worker.h"
#include <iostream>
#include <future>

using namespace cs;

int main() {
    try {
        winrt::init_apartment(winrt::apartment_type::single_threaded);
        const std::wstring sample = L"Синтетика\r\nȚară și emoji 😀\n";
        {
            dt::DataPackage package;
            package.SetText(sample);
            streams::InMemoryRandomAccessStream stream;
            streams::DataWriter writer(stream.GetOutputStreamAt(0));
            // Generated 1×1 RGBA PNG with one half-transparent pixel.
            constexpr BYTE png[]{
                0x89,0x50,0x4e,0x47,0x0d,0x0a,0x1a,0x0a,0x00,0x00,0x00,0x0d,0x49,0x48,0x44,0x52,
                0x00,0x00,0x00,0x01,0x00,0x00,0x00,0x01,0x08,0x06,0x00,0x00,0x00,0x1f,0x15,0xc4,0x89,
                0x00,0x00,0x00,0x0d,0x49,0x44,0x41,0x54,0x18,0x57,0x63,0x48,0x66,0x60,0xa8,0x07,0x00,
                0x02,0x10,0x00,0xe3,0xb9,0xb4,0x12,0xbe,0x00,0x00,0x00,0x00,0x49,0x45,0x4e,0x44,
                0xae,0x42,0x60,0x82
            };
            const auto data = std::vector<BYTE>(std::begin(png), std::end(png));
            writer.WriteBytes(data);
            winrt::handle completed(CreateEventW(nullptr, TRUE, FALSE, nullptr));
            if (!completed) throw std::runtime_error("test completion event");
            auto store = writer.StoreAsync();
            store.Completed([signal = completed.get()](const auto&, auto) { SetEvent(signal); });
            if (WaitForSingleObject(completed.get(), 5000) != WAIT_OBJECT_0 || store.GetResults() != data.size())
                throw std::runtime_error("incomplete stream");
            writer.DetachStream();
            stream.Seek(0);
            package.SetBitmap(streams::RandomAccessStreamReference::CreateFromStream(stream));
            auto view = package.GetView();
            std::exception_ptr error;
            std::thread reader([&] {
                try {
                    winrt::init_apartment(winrt::apartment_type::multi_threaded);
                    auto text = readData(view, Kind::Text);
                    if (text.text != sample || !containsText(text.text, L"țARĂ") || containsText(text.text, L"no match"))
                        throw std::runtime_error("text, Unicode search or line endings changed");
                    auto bitmap = readData(view, Kind::Image);
                    if (bitmap.image != data || bitmap.dib) throw std::runtime_error("bitmap stream changed");
                    {
                        auto factory = imagingFactory();
                        auto source = decodeImage(factory.Get(), bitmap);
                        auto preview = makePreview(factory.Get(), source.Get(), 240, 168);
                        if (preview.sourceWidth != 1 || preview.sourceHeight != 1 || preview.pixels.size() != 4)
                            throw std::runtime_error("bitmap decode or preview failed");
                    }
                    winrt::uninit_apartment();
                } catch (...) { error = std::current_exception(); }
            });
            reader.join();
            if (error) std::rethrow_exception(error);
        }
        {
            using namespace std::chrono_literals;
            std::promise<void> started;
            std::promise<bool> yielded;
            std::atomic_bool saved=false;
            {
                Worker worker(nullptr,{});
                if (!worker.enqueue(Worker::Peek,[&](FileSaver&,const Worker::Sink&) {
                    started.set_value();
                    const auto limit=std::chrono::steady_clock::now()+2s;
                    while (!worker.urgent() && std::chrono::steady_clock::now()<limit)
                        std::this_thread::sleep_for(4ms);
                    yielded.set_value(worker.urgent());
                }) || started.get_future().wait_for(2s)!=std::future_status::ready)
                    throw std::runtime_error("preview job did not start");
                if (!worker.enqueue(Worker::User,[&](FileSaver&,const Worker::Sink&) { saved=true; }))
                    throw std::runtime_error("manual save was not accepted");
                auto result=yielded.get_future();
                if (result.wait_for(1s)!=std::future_status::ready || !result.get())
                    throw std::runtime_error("preview did not yield to a queued manual save");
            }
            if (!saved) throw std::runtime_error("shutdown dropped an accepted manual save");
        }
        winrt::uninit_apartment();
        std::cout << "synthetic WinRT data package: MTA Unicode text, search, PNG stream, WIC thumbnail PASS\n";
    } catch (const winrt::hresult_error& error) {
        std::cerr << "WinRT HRESULT 0x" << std::hex << static_cast<unsigned>(error.code().value) << '\n';
        return 1;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    } catch (...) {
        std::cerr << utf8(errorText()) << '\n';
        return 1;
    }
}
