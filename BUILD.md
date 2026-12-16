# Markpad · Сборка из исходников

Проверяемые комплекты — [TASK.md](TASK.md), D-02. Нужны GCC с C++20, CMake ≥ 3.22, Ninja, Qt ≥ 6.8 (Core, Gui, Widgets, Concurrent, PrintSupport, Svg, Test, плагины платформы, JPEG и печати), Python 3.10+ для вспомогательных команд, Git. Qt SVG для Windows UCRT64: `mingw-w64-ucrt-x86_64-qt6-svg`, Ubuntu: `qt6-svg-dev`. Для GUI-тестов необходим графический сеанс. Используйте отдельные каталоги сборки для Windows и WSL.

В Markdown команда **View → Document Tree** (`F9`) открывает справа дерево заголовков, таблиц, изображений и ссылок. Щелчок или Enter переводит курсор сразу за соответствующую разметку. Выбор панели сохраняется в профиле. Статические локальные SVG без внешних зависимостей отображаются в обоих визуальных режимах и встраиваются в HTML в виде PNG. Пример: `run.cmd fixtures\casa.ru.md`.

## Подготовка

В корне исходников, **один раз**, если указанных каталогов ещё нет:

```sh
git -c core.autocrlf=false clone --branch 1.0.4 --depth 1 https://github.com/mcroitor/TeXRender.git .work/texrender
git -c core.autocrlf=false clone --branch 0.29.0.gfm.13 --depth 1 https://github.com/github/cmark-gfm.git .work/cmark
```

Локальные ревизии проверяет `tools/deps.py`. Не редактируйте их. Скрипт собирает статические библиотеки в Release отдельно каждым компилятором и устанавливает их только в `.work/win` или `.work/linux`. Для новой копии исходников можно перенести каталоги с `.git` без сети. Контрольные файлы в `fixtures/` переносите побайтно.

Чтобы обновить существующую копию TeXRender перед запуском `tools/deps.py`:

```sh
git -C .work/texrender fetch --depth 1 origin tag 1.0.4
git -C .work/texrender checkout --detach 1.0.4
```

### Windows · PowerShell

```powershell
$env:Path = "C:\msys64\ucrt64\bin;$env:Path"
python tools/deps.py
python tools/build.py Debug
python tools/build.py Release
.\build\win-Release\markpad.exe
```

UCRT64 должен быть раньше других Qt (включая MiKTeX).

### Windows x64 · Статическая сборка

Установите в MSYS2 UCRT64 пакеты `mingw-w64-ucrt-x86_64-qt6-static` и `mingw-w64-ucrt-x86_64-pkgconf`. После подготовки исходников зависимостей выполните в PowerShell из корня проекта:

```powershell
$env:Path = "C:\msys64\ucrt64\bin;$env:Path"
python tools/deps.py
cmake -S . -B build/win-static -G Ninja -DCMAKE_BUILD_TYPE=Release -DMARKPAD_STATIC=ON "-DCMAKE_PREFIX_PATH=C:/msys64/ucrt64/qt6-static;$PWD/.work/win"
cmake --build build/win-static -j 4
ctest --test-dir build/win-static --no-tests=error --output-on-failure
cpack --config build/win-static/CPackConfig.cmake -B build/packages-win
```

Используйте отдельный каталог сборки: CMake запоминает пути к Qt и зависимостям. Для запуска достаточно `build/win-static/markpad.exe`. Архив `build/packages-win/markpad-<версия>-windows-x64-static.zip` также содержит лицензии. Проверить импортируемые системные библиотеки можно командой `objdump -p build/win-static/markpad.exe | Select-String 'DLL Name'`.

### Ubuntu 26.04 · WSL 2 с WSLg

```sh
python3 tools/deps.py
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

`python tools/exercise.py bench` запускает профиль D-06 в Release. `python tools/exercise.py print` использует только Microsoft Print to PDF в Windows или специальную временную очередь WSL из [P0](prototype/RESULTS.md), требует `.work/fixtures/pages.md`. Команда измерения `python tools/output_check.py .work/capture-win` (или `capture-linux`) использует PyMuPDF, NumPy и Pillow. Проверка переключает команды масштаба 75/100/150% реального окна, сравнивает геометрию блоков и вызывает общую процедуру рисования с захватом листов через адаптер прототипа, без взаимодействия с диалогом принтера.

В приложении: `Alt+1`, `Alt+2`, `Alt+3` переключают режимы. `Ctrl+M` открывает формулу. `Ctrl+Shift+Enter` вставляет разрыв. `Edit → Settings` — стили, параметры бумаги и клавиши. Восстановление предлагается при запуске без аргументов. Для файлов с недоступной соседней папкой предусмотрено резервное место в профиле.

## Зависимости и права

- Qt 6 — динамические библиотеки по умолчанию, статические для `MARKPAD_STATIC`. Условия зависят от модуля и комплекта (LGPL/GPL либо коммерческая лицензия); проверить уведомления конкретного комплекта перед распространением.
- TeXRender 1.0.4 `e11367cf323a8bae44142864034175513e983490` — MIT. В `share/TeXRender` локального префикса сохраняются LICENSE, stb-LICENSE, GUST-FONT-LICENSE, LPPL-1.3c и исходный архив Latin Modern Math.
- cmark-gfm 0.29.0.gfm.13 `587a12bb54d95ac37241377e6ddc93ea0e45439b` — BSD и уведомления компонентов в `.work/cmark/COPYING`.
- Python/PyMuPDF, NumPy и Pillow для измерений [прототипа](prototype/RESULTS.md) не связаны с приложением.

После слияния PR в `main` GitHub Actions проверяет коммит слияния и публикует GitHub Release `v0.1.N`, где `N` — номер запуска workflow. В релиз входят ZIP для Windows x64, DEB для Ubuntu 26.04 amd64 и `SHA256SUMS`. Распакуйте ZIP целиком или установите пакет командой `sudo apt install ./markpad-<версия>-ubuntu-26.04-amd64.deb`, подставив номер версии.
