# Clipboard Saver

<img src="resources/icons/clipboard.svg" alt="Clipboard Saver" width="36">

[English](README.md) · [Скачать](https://github.com/qweclipse/Clipboard-Saver/releases)

[![Последний релиз](https://img.shields.io/github/v/release/qweclipse/Clipboard-Saver)](https://github.com/qweclipse/Clipboard-Saver/releases)
[![Сборка Windows](https://github.com/qweclipse/Clipboard-Saver/actions/workflows/release.yml/badge.svg)](https://github.com/qweclipse/Clipboard-Saver/actions/workflows/release.yml)
[![Лицензия MIT](https://img.shields.io/badge/license-MIT-blue)](LICENSE)

Clipboard Saver — легковесная утилита Windows для просмотра системной истории буфера и сохранения изображений в PNG и текста в UTF-8.

![Настройки компактного окна](docs/design/release-1.2.1/selection-geometry-dark-en.png)

## Установка

Скачайте `ClipboardSaver-Setup-x64.exe` или `ClipboardSaver-Portable-x64.zip` и сверяйте SHA-256 с `SHA256SUMS.txt`. Setup устанавливает приложение для текущего пользователя. Портативную версию достаточно распаковать в доступный для записи каталог. Настройки хранятся рядом с EXE в `ClipboardSaver.ini`. Сборки пока не подписаны. [GitHub Releases](https://github.com/qweclipse/Clipboard-Saver/releases) · [Установка и перенос](docs/INSTALL.md)

Минимальная платформа — Windows 10 1809 x64. Windows 11 x64 входит в число целевых платформ. Объём фактической проверки описан в [отчёте](docs/TEST_REPORT.md). Для просмотра предыдущих записей включите системную историю буфера.

## Использование

- `Ctrl+Shift+V` открывает компактное окно. Для него и главного окна можно отдельно выбрать вставку, копирование или выделение по щелчку.
- `Ctrl+S` сохраняет выбранную запись, `Ctrl+Alt+S` сохраняет текущее содержимое буфера. Примеры имён файлов — `2026-11-29_16-42-15.png` и `2026-11-29_16-42-15.txt`.
- Наведите указатель для предпросмотра или дважды щёлкните по карточке для отдельного окна. Изображение можно увеличить, текст — выделить и скопировать.
- Во вкладке «Интерфейс» настраиваются размеры и положение компактного окна, блокировка изменения размера и действие по щелчку. В трее переключается режим сохранения. Замену Win+V можно включить отдельно.

## Производительность и конфиденциальность

Приложение использует Win32 и обработку по событиям. В базовой версии 1.2.0 рабочий набор UiFixture в простое составил 9,11 МиБ. [Сравнение и методика](docs/PERFORMANCE.md)

Clipboard Saver использует историю Windows, не ведёт отдельную постоянную историю содержимого и не отправляет буфер по сети. Запросы к GitHub выполняются только при проверке или загрузке обновления по инициативе пользователя. [Обновления](docs/UPDATES.md) · [Безопасность](SECURITY.md) · [Ограничения](docs/KNOWN_LIMITATIONS.md)

Для сборки нужны Visual Studio 2022 и CMake. [Сборка из исходников](docs/BUILD.md) · [История изменений](docs/CHANGELOG.md) · [Лицензия MIT](LICENSE) · [Сторонние лицензии](THIRD_PARTY_NOTICES.md)
