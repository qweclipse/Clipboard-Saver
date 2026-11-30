# Сборка Windows x64

Требуются Visual Studio Build Tools 2022 с компонентом «Разработка классических приложений на C++», Windows SDK с заголовками C++/WinRT, CMake 3.24+ и PowerShell 7. Для упаковки нужен Inno Setup 6.7 или новее. Приложение использует Win32, C++20, C++/WinRT, WIC и системные библиотеки Windows.

Из корня проекта выполните:

```powershell
./scripts/build-release.ps1
cmake --build build/release --config Release --target UiFixture
./tests/ui-fixture.ps1
./scripts/package-release.ps1 -Iscc (Get-Command ISCC.exe).Source -UseExistingBuild
```

Первый сценарий собирает Release x64 и запускает CTest. `UiFixture` запускается с отдельной конфигурацией и синтетической историей за пределами видимой области. Параметр `-MeasureOnly` сохраняет показатели истории, прокрутки и цикла изменения размеров настроек в JSON. Сценарий установки проверяет отдельный идентификатор установки и отдельный каталог настроек. [Выпуск](RELEASE.md) · [Тестирование](TEST_REPORT.md)

Параметры `-UpdateRepository` и `-UpdateSigner` задаются на этапе сборки. По умолчанию используется официальный репозиторий, а имя издателя остаётся пустым для неподписанной сборки. После сборки настроенного или подписанного EXE передайте `-UseExistingBuild` при упаковке. [Обновления](UPDATES.md)

Для регенерации векторных путей и ICO доступны `scripts/generate-glyphs.ps1` и `scripts/generate-app-icon.ps1`. При обычной сборке используются готовые ресурсы.
