#include <windows.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.ApplicationModel.DataTransfer.h>
#include <fstream>

namespace dt = winrt::Windows::ApplicationModel::DataTransfer;
constexpr UINT done = WM_APP + 1;

winrt::fire_and_forget probe(HWND window) {
    std::ofstream report("history-probe.txt");
    report << "activated=" << (GetForegroundWindow() == window) << '\n';
    try {
        report << "enabled=" << dt::Clipboard::IsHistoryEnabled() << '\n';
        auto result = co_await dt::Clipboard::GetHistoryItemsAsync();
        report << "status=" << static_cast<int>(result.Status()) << '\n';
        if (result.Status() == dt::ClipboardHistoryItemsResultStatus::Success) {
            unsigned texts = 0, images = 0;
            for (const auto& item : result.Items()) {
                texts += item.Content().Contains(dt::StandardDataFormats::Text());
                images += item.Content().Contains(dt::StandardDataFormats::Bitmap());
            }
            report << "text_formats=" << texts << "\nbitmap_formats=" << images << '\n';
        }
    } catch (const winrt::hresult_error& e) {
        report << "HRESULT=0x" << std::hex << static_cast<unsigned>(e.code().value) << '\n';
    }
    report.close();
    PostMessageW(window, done, 0, 0);
}

LRESULT CALLBACK procedure(HWND window, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_TIMER && w == 1) {
        KillTimer(window, 1);
        probe(window);
        SetTimer(window, 2, 5000, nullptr);
        return 0;
    }
    if (msg == done || (msg == WM_TIMER && w == 2) || msg == WM_CLOSE) {
        DestroyWindow(window);
        return 0;
    }
    if (msg == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, msg, w, l);
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    WNDCLASSW cls{};
    cls.hInstance = instance;
    cls.lpfnWndProc = procedure;
    cls.lpszClassName = L"ClipboardSaver.HistoryProbe";
    cls.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    RegisterClassW(&cls);
    HWND window = CreateWindowW(cls.lpszClassName, L"Clipboard Saver — проверка Windows API",
        WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 400, 150, nullptr, nullptr, instance, nullptr);
    if (!window) return 1;
    ShowWindow(window, SW_SHOWNORMAL);
    SetForegroundWindow(window);
    SetTimer(window, 1, 250, nullptr);
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) DispatchMessageW(&msg);
    return 0;
}
