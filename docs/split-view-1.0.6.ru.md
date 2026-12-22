# Markpad 1.0.6 — двойной просмотр и блоки Mermaid

Ветка `feature/1.0.6-markdown-diagnostics`, база `f9a8a11`.
Проверки выполнялись на локальной рабочей копии. Исходные данные:
[таблица переходов](../fixtures/views.json), [ограды](../fixtures/mermaid/cases.json),
[длинный документ](../fixtures/scroll.md), [файл со смешанными окончаниями](../fixtures/roundtrip.md).

## Результаты

| Платформа | Конфигурация | CTest | Снимки |
|---|---|---|---|
| Windows x64, Qt 6.12.1 | Release | 2/2 | [MC](1.0.6-windows-MC.png) · [MP](1.0.6-windows-MP.png) |
| Windows x64, Qt 6.12.1 | Debug | 2/2 | |
| Windows x64, Qt 6.12.1 | Release, статическая Qt | 2/2 | |
| Ubuntu 26.04.1 в WSL, Qt 6.10.2 | Release, Wayland | 2/2 | [MC](1.0.6-linux-MC.png) · [MP](1.0.6-linux-MP.png) |
| Ubuntu 26.04.1 в WSL, Qt 6.10.2 | Debug, offscreen, ASan + UBSan | 2/2 | |

Оба сценария CTest прошли во всех пяти конфигурациях. Проверка тестовых
данных и `git diff --check` также прошли.

## Воспроизведение

В корне подготовленного проекта на Windows (PowerShell, UCRT64):

```powershell
$env:Path="C:\msys64\ucrt64\bin;$env:Path"
$env:QT_FORCE_STDERR_LOGGING=1
$env:MARKPAD_SHOTS="$PWD/build/1.0.6/shots"
New-Item -ItemType Directory -Force $env:MARKPAD_SHOTS
python tools/check_task.py
python tools/check_examples.py
python tools/build.py Release
ctest --test-dir build/win-106-debug --output-on-failure
ctest --test-dir build/win-static --output-on-failure
.\build\win-Release\output_check.exe fixtures/scroll.md build/1.0.6/windows-split-output --print
```

На Ubuntu:

```sh
mkdir -p build/1.0.6/shots-linux
MARKPAD_SHOTS="$PWD/build/1.0.6/shots-linux" python3 tools/build.py Release
QT_QPA_PLATFORM=offscreen build/linux-Release/output_check fixtures/scroll.md build/1.0.6/linux-split-output
QT_QPA_PLATFORM=offscreen CXXFLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer" \
  ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=halt_on_error=1 python3 tools/build.py Debug
```

`check_task.py` проверяет комплект данных. Поведение приложения проверяют
`document` и `workflow` через CTest. `output_check` запускается отдельно.

## Покрытие

- `document`: 14 примеров при включённой и выключенной подсветке.
  Сверяются язык, тип, тело, закрытие, привязки строк и выбор представления
  с обработчиком и без него. Отдельный пример в списке проверяет смену метки,
  удаление ограды и историю. Внутри Mermaid нет диагностики ссылок и формул.
- `workflow`: 15 переходов, повторный показ исходника, фокус, кнопки,
  меню и сочетания клавиш. Проверяется сохранение байтов после прохождения
  всех пяти состояний. В MC и MP проверяются копирование, блокировка правок,
  вертикальная привязка разделов 05 и 09 и строки `line_100`.
  Проверяются независимая прокрутка, переход к визуальному вводу до
  срабатывания таймера, общая отмена и восстановление настроек.
- F8: четыре замечания контрольного документа, повторные переходы,
  исправление, отмена, замена документа. F9 и поиск работают в паре.
- `output_check`: правка `UNSAVED-REVISION` в MP непосредственно перед
  выводом. В каждом состоянии используется снимок для печати. Сравниваются
  текст и прямоугольники блоков. PDF `P.pdf`, `MC.pdf`, `MP.pdf` содержат
  по 14 страниц на каждой ОС. Растры всех страниц совпали внутри каждой
  платформы при сравнении с помощью PyMuPDF. Дополнительно на Windows
  выполнена печать через Microsoft Print to PDF из P при масштабе 75, 100
  и 150 %. Во всех трёх заданиях 14 страниц с одинаковыми растрами,
  на последней видна несохранённая правка. В MC и MP проверен общий путь
  вёрстки и вывода в PDF без отдельного вызова драйвера принтера.

## Ограничения проверки

Предпросмотр обновляется по таймеру в потоке интерфейса. Предельная
задержка ввода на очень больших документах не измерялась. Без синхронизации
при замене нескольких несмежных фрагментов за одно обновление позиция
внутри изменённой области может сместиться к началу этой области.
Не проверялись физические принтеры, системные способы ввода с композицией,
сенсорная прокрутка, все сочетания масштабов экрана и аварийный отказ
движка вёрстки. Событие подтверждения IME проверялось через Qt Test.
Mermaid в 1.0.6 выводится текстом; движок диаграмм не подключён.
