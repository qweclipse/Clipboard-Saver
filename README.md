# Clipboard Saver

<img src="resources/icons/clipboard.svg" alt="Clipboard Saver" width="36">

[Русский](README.ru.md) · [Downloads](https://github.com/qweclipse/Clipboard-Saver/releases)

[![Latest release](https://img.shields.io/github/v/release/qweclipse/Clipboard-Saver)](https://github.com/qweclipse/Clipboard-Saver/releases)
[![Windows workflow](https://github.com/qweclipse/Clipboard-Saver/actions/workflows/release.yml/badge.svg)](https://github.com/qweclipse/Clipboard-Saver/actions/workflows/release.yml)
[![MIT license](https://img.shields.io/badge/license-MIT-blue)](LICENSE)
![Windows x64](https://img.shields.io/badge/platform-Windows%20x64-blue)
![C++20](https://img.shields.io/badge/C%2B%2B-20-blue)

Clipboard Saver is a lightweight Windows tray utility that browses the system clipboard history and saves images as PNG and text as UTF-8.

![Clipboard Saver history](docs/design/release-1.3.0/history-dark-en.png)

## Install or run portable

Download `ClipboardSaver-Setup-x64.exe` or `ClipboardSaver-Portable-x64.zip` from GitHub Releases and compare it with `SHA256SUMS.txt`. Setup installs for the current user. The portable version runs after extraction into a writable local folder. Its settings travel with `ClipboardSaver.ini`. Release builds are unsigned. [Download](https://github.com/qweclipse/Clipboard-Saver/releases) · [Installation guide](docs/INSTALL.md)

Windows 10 1809 or later on x64 is required. Windows 11 x64 is a target platform. See the [test report](docs/TEST_REPORT.md) for platforms and scenarios actually checked. Enable Windows clipboard history to browse previous items.

On first launch, choose a preset for ordinary clipboard use, automatic screenshot export, or custom settings. The setup window also covers shortcuts, the export folder, startup, notifications and theme. Reopen it from Settings → About.

![First-run setup in English](docs/design/release-1.3.0/setup-dark-en.png)

## Everyday use

- Press `Ctrl+Shift+V` to open compact history. It can copy and paste into the previous window, copy only, or just select. The main window has its own setting. If the original focus is lost, use `Ctrl+V` manually.
- Use `Ctrl+S` to save a selected item, or `Ctrl+Alt+S` to save the current clipboard item. Exports can use date folders and names such as `2026-11-29_16-42-15.png` or `2026-11-29_16-42-15.txt`.
- Select the same history item repeatedly to send a standard paste shortcut to the original app. Hover over an image thumbnail or text icon for a preview, or double-click to open a separate viewer. Set the compact window's size, position and resize lock under Interface.
- Use a plain filename such as `Screenshot` to save `Screenshot_001.png`, or build a template with token buttons, suggestions and live PNG/TXT examples.
- Record or reset shortcuts in Settings. Optional shortcuts can be disabled. Use the star and menu on compact cards without pasting the item.
- Search and star items, switch export modes in the tray, or enable the optional Win+V replacement. The interface supports English and Russian, with light, dark and system themes.
- Automatic mode saves new clipboard images as PNG and, if enabled, text as UTF-8 TXT. You can pause it from the tray. Text export can contain sensitive data. Clipboard sources can mark items to exclude from automatic monitoring.

## Performance and privacy

The native Win32 app uses event-driven processing. Clipboard capture and file export run independently. [Performance report](docs/PERFORMANCE.md) · [Screenshots](docs/design/release-1.3.0/)

Clipboard Saver uses Windows history without keeping a separate permanent content history. Exports and optional technical logs stay on the device. Network requests occur only when you request an update check or download. [Update workflow](docs/UPDATES.md) · [Security](SECURITY.md) · [Known limitations](docs/KNOWN_LIMITATIONS.md)

Build from source with Visual Studio 2022 and CMake. [Build instructions](docs/BUILD.md) · [Changelog](CHANGELOG.md) · [MIT license](LICENSE) · [Third-party notices](THIRD_PARTY_NOTICES.md)
