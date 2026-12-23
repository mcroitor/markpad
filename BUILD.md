# Markpad · Сборка из исходников

Для `markpad-docx` установите libzip с заголовками и конфигурацией CMake:
`pacman -S mingw-w64-ucrt-x86_64-libzip` (MSYS2 UCRT64, проверена 1.12.1)
или `sudo apt install libzip-dev` (Ubuntu 26.04, проверена 1.11.4).
Лицензия libzip — BSD-3-Clause. Для чтения и записи XML используется Qt Core.
Устанавливайте `markpad-docx.dll` рядом с программой в Windows и
`libmarkpad-docx.so` в `lib/markpad` в Linux. Установка через CMake учитывает
эти пути. Word и LibreOffice нужны только для проверки совместимости.

Перед конфигурацией подготовьте Merman Standard 0.13.1 для x86-64.
`tools/merman.py` использует `curl` и `tar`, сверяет SHA-256 официального
архива и распаковывает SDK в `.work/merman-win` или `.work/merman-linux`.
Для автономной сборки заранее положите проверенный архив в `.work/merman.zip`
или `.work/merman.tar.xz`. Windows SDK собран MSVC, его DLL требует
Microsoft Visual C++ Redistributable x64 (VCRUNTIME140.dll).
Сам помощник собирается тем же GCC, что и Markpad. Для отладки редактора
без SDK доступен `-DMARKPAD_MERMAN=OFF`; выпускные проверки требуют `ON`.

Для проверки распакованной поставки передайте `tools/check_merman_package.py`
папку с `markpad.exe` в Windows или каталог `usr` из DEB в Ubuntu.
Скрипт проверяет файлы и вызывает помощник для пяти типов диаграмм.
Измерения и сценарии приведены в [отчёте 1.0.7](docs/verification-1.0.7.ru.md).
Проверки GitHub Alerts, образцы экспорта и команда виртуальной печати —
в [отчёте 1.0.8](docs/verification-1.0.8.ru.md).

Проверяемые комплекты — [TASK.md](TASK.md), D-02. Нужны GCC с C++20, CMake ≥ 3.22, Ninja, Qt ≥ 6.8 (Core, Gui, Widgets, Concurrent, PrintSupport, Svg, Test, плагины платформы, JPEG и печати), Python 3.10+ для вспомогательных команд, Git. Qt SVG для Windows UCRT64: `mingw-w64-ucrt-x86_64-qt6-svg`, Ubuntu: `qt6-svg-dev`. Для GUI-тестов необходим графический сеанс. Используйте отдельные каталоги сборки для Windows и WSL.

В Markdown команда **View → Document Tree** (`F9`) открывает справа дерево заголовков, таблиц, изображений и ссылок. Щелчок или Enter переводит курсор сразу за соответствующую разметку. Выбор панели сохраняется в профиле. Статические локальные SVG без внешних зависимостей отображаются в обоих визуальных режимах и встраиваются в HTML в виде PNG. Пример: `run.cmd fixtures\casa.ru.md`.

## Подготовка

В корне исходников, **один раз**, если указанных каталогов ещё нет:

```sh
git -c core.autocrlf=false clone --branch 1.0.7 --depth 1 https://github.com/mcroitor/TeXRender.git .work/texrender
git -c core.autocrlf=false clone --branch 0.29.0.gfm.13 --depth 1 https://github.com/github/cmark-gfm.git .work/cmark
```

Локальные ревизии проверяет `tools/deps.py`. Не редактируйте их. Скрипт собирает статические библиотеки в Release отдельно каждым компилятором и устанавливает их только в `.work/win` или `.work/linux`. Для новой копии исходников можно перенести каталоги с `.git` без сети. Контрольные файлы в `fixtures/` переносите побайтно.

Чтобы обновить существующую копию TeXRender перед запуском `tools/deps.py`:

```sh
git -C .work/texrender fetch --depth 1 origin tag 1.0.7
git -C .work/texrender checkout --detach 1.0.7
```

После обновления выполните `tools/deps.py` отдельно в каждой ОС, затем пересоберите
все конфигурации Markpad в свежих каталогах или с `--clean-first` после имени
конфигурации в `tools/build.py`. Структура `Options` передаётся по значению:
нельзя смешивать заголовки и библиотеку разных версий. CMake требует ровно 1.0.7.

### Windows · PowerShell

```powershell
$env:Path = "C:\msys64\ucrt64\bin;$env:Path"
python tools/deps.py
python tools/merman.py
python tools/build.py Debug
python tools/build.py Release
.\build\win-Release\markpad.exe
```

UCRT64 должен быть раньше других Qt (включая MiKTeX).

### Windows x64 · Статическая сборка

Для статической Qt установите в терминале MSYS2 UCRT64 зависимости `Qt6Gui` и инструменты сборки. Пакет `nsis` нужен для установщика.

```sh
pacman -S --needed mingw-w64-ucrt-x86_64-{qt6-static,pkgconf,libwebp,libtiff,nsis}
```

После подготовки исходников зависимостей выполните в PowerShell из корня проекта:

```powershell
$env:Path = "C:\msys64\ucrt64\bin;$env:Path"
python tools/deps.py
python tools/merman.py
cmake -S . -B build/win-static -G Ninja -DCMAKE_BUILD_TYPE=Release -DMARKPAD_STATIC=ON "-DCMAKE_PREFIX_PATH=C:/msys64/ucrt64/qt6-static;$PWD/.work/win"
cmake --build build/win-static -j 4
ctest --test-dir build/win-static --no-tests=error --output-on-failure
cpack --config build/win-static/CPackConfig.cmake -B build/packages-win
cpack --config build/win-static/CPackConfig.cmake -G NSIS -B build/packages-win
```

Используйте отдельный каталог сборки: CMake запоминает пути к Qt и зависимостям. В Windows обе сборки требуют `libTeXRender.dll` рядом с `markpad.exe`. При переходе со старой сборки повторите `python tools/deps.py texrender`. Для обновления закройте приложение и замените DLL на совместимую по ABI версию для UCRT64. В статической сборке Qt встроена в EXE. Проверить импорты можно командой `objdump -p build/win-static/markpad.exe | Select-String 'DLL Name'`.

### Ubuntu 26.04 · WSL 2 с WSLg

```sh
python3 tools/deps.py
python3 tools/merman.py
python3 tools/build.py Debug
python3 tools/build.py Release
./build/linux-Release/markpad
```

Эквивалент для чистой сборки под Linux:

```sh
cmake -S . -B build/linux-Release -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$PWD/.work/linux"
cmake --build build/linux-Release -j 3
ctest --test-dir build/linux-Release --no-tests=error --output-on-failure
```

`document` проверяет модель на копиях файлов. `workflow` использует отдельный временный профиль, реальное окно и синтетические клавиши. Для замеров D-06 при запуске `workflow` задайте `MARKPAD_BENCH=1`, для снимков — `MARKPAD_SHOTS` (существующая папка). Путь к `fixtures` передаётся первым аргументом. Для ручной проверки используйте `MARKPAD_PROFILE` с путём к временной папке и **копию** документа. Для проверки восстановления завершайте только тестовый процесс. Без переменной используется системный профиль Qt. Указанный при запуске путь открывается как документ.

`python tools/exercise.py bench` запускает профиль D-06 в Release.
`python tools/exercise.py print` использует Microsoft Print to PDF в Windows.
`python tools/output_check.py .work/capture-win` сравнивает захват очереди и PDF
с эталонами при 75/100/150% (PyMuPDF, NumPy и Pillow). Проверяются 88 формул
в `fixtures/pages.md`. Для проверки без очереди используйте `python tools/exercise.py pdf`
и `python tools/output_check.py .work/capture-win --pdf-only` (в Linux — `python3`
и `.work/capture-linux`). Этот вариант не подтверждает печать. Для `math-output.md`
добавьте `--math` к обеим командам и суффикс `-math` к пути захвата. Для сравнения
начертаний запустите `checks` с `MARKPAD_SHOTS`, указывающим на существующий каталог.

В приложении: `Alt+1`, `Alt+2`, `Alt+3` переключают режимы. `Ctrl+M` открывает формулу. `Ctrl+Shift+Enter` вставляет разрыв. `Edit → Settings` — стили, параметры бумаги и клавиши. Восстановление предлагается при запуске без аргументов. Для файлов с недоступной соседней папкой предусмотрено резервное место в профиле.

## Проверка подсветки

Подсветка кода реализована на C++ и Qt. CMake копирует `modules/highlights`
в каталог сборки; встроенные Classic и псевдонимы доступны также из ресурсов Qt.
Проверка примеров конфигурации: `python tools/check_examples.py` (jsonschema
4.18+). CTest `document` проверяет роли для всех примеров `cases.json`.
Утилита `output_check` запускается отдельно:

```powershell
$env:MARKPAD_NO_HIGHLIGHT = "1"
.\build\win-Release\output_check.exe fixtures/1.0.5/pages.md build/plain
Remove-Item Env:MARKPAD_NO_HIGHLIGHT
.\build\win-Release\output_check.exe fixtures/1.0.5/pages.md build/color --print
$env:MARKPAD_MONO = "1"
.\build\win-Release\output_check.exe fixtures/1.0.5/pages.md build/mono --print
Remove-Item Env:MARKPAD_MONO
python tools/check_listing_output.py build/plain build/color build/mono --print
```

Для сравнения нужен PyMuPDF. Эталон `build/plain` создаётся с отключённой
подсветкой и тем же межстрочным интервалом в блоках кода. Параметр
`--print` использует Microsoft Print to PDF. Для проверки только PDF
уберите его во всех командах. При `MARKPAD_CODE_BENCH=1` программа вместо
снимков измеряет десять вставок, переход в Paged и создание PDF.

## Зависимости и права

- Qt 6 — динамические библиотеки по умолчанию, статические для `MARKPAD_STATIC`. Условия зависят от модуля и комплекта (LGPL/GPL либо коммерческая лицензия); проверить уведомления конкретного комплекта перед распространением.
- TeXRender 1.0.7 `338e2e75b4ca9291535613f7be259db9ca94f044` — MIT. В `share/TeXRender` локального префикса сохраняются LICENSE, stb-LICENSE, GUST-FONT-LICENSE, LPPL-1.3c и исходный архив Latin Modern Math. CPack включает этот каталог в ZIP и DEB.
- cmark-gfm 0.29.0.gfm.13 `587a12bb54d95ac37241377e6ddc93ea0e45439b` — BSD и уведомления компонентов в `.work/cmark/COPYING`.
- Python/PyMuPDF, NumPy и Pillow нужны только для измерений.

Версию приложения задаёт `project` в `CMakeLists.txt`. Перед
следующим выпуском увеличьте её явно: номер запуска CI не влияет на версию.
После слияния PR в `main` GitHub Actions использует тег `v<версия>` и пакеты
ZIP и установщик `-setup.exe` со статической Qt для Windows x64, DEB для Ubuntu 26.04 amd64 и `SHA256SUMS`. Распакуйте ZIP
целиком или выполните `sudo apt install ./markpad-<версия>-ubuntu-26.04-amd64.deb`.
