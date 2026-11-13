# Task 059 — Paged/PDF equivalence and page-only zoom

## Статус и владелец

- Статус: `Done`.
- Владелец: координатор; исполнитель: `cpp-developer`/`test-writer`.
- Приоритет: P1 (owner QA после первого релиза).

## Контекст

Владелец обнаружил два дефекта:

1. PDF не эквивалентен paged WYSIWYG, хотя paged-режим задуман как предпросмотр
   будущего файла.
2. Zoom в paged-режиме менял размер шрифта и вызывал reflow вместо увеличения
   страницы.

Причина обоих дефектов — смешение layout-координат и экранного масштаба, а также
двойное применение полей PDF.

## Цель

Сделать paged canvas и PDF геометрически эквивалентными, а zoom — масштабом
просмотра без изменения документа и пагинации.

## Область работ

**Включено:** фиксированный layout scale, экранный DPI и пользовательский zoom
как view transform, исправление origin PDF, экспорт PDF из unscaled projection,
тесты zoom/DPI/page count и margin placement.

**Не включено:** pixel-perfect raster equality, изменение формата Markdown,
физическая печать, новые page-size настройки.

## Ограничения и предположения

- Layout выполняется при 96 DPI; PDF и canvas используют один масштаб раскладки.
- Экранный DPI и zoom применяются только при рисовании и hit-testing.
- PDF всегда экспортируется в 100% layout независимо от текущего zoom и режима.
- PDF/print по-прежнему отказывают при overflow.
- Pixel-perfect не обещается; проверяется размер страницы, поля, page count,
  порядок блоков и положение текста.

## Критерии приёмки

1. Изменение zoom в paged-режиме не меняет font sizes, `QTextDocument` width,
   page count и PDF.
2. Изменение экранного scale не меняет page plan и page count.
3. PDF использует layout 96 DPI и рисует содержимое внутри заданных полей без
   двойного сдвига.
4. Page count canvas и PDF совпадает после zoom на fixture.
5. PDF export доступен из любого режима и использует unscaled WYSIWYG projection.
6. Автоматические тесты Windows/Linux проходят.

## План проверок

- PageCanvas: zoom ×2 и view scale ×2 не меняют text width/page count, увеличивают
  только page rect.
- Smoke: paged zoom сохраняет heading/body font size и page count; PDF parity
  после zoom.
- Внешняя проверка PDF: `pdftotext -bbox` — текст начинается примерно на 56.7 pt
  при поле 20 mm, а не на 113 pt.
- Полный CTest Windows UCRT64 и Ubuntu WSL.

## Зависимости и открытые вопросы

Tasks 047/054. Owner visual sign-off и native QA остаются в Task 055.

## Исполнительский промпт

Раздели layout и view scale, исправь origin PDF и проверь эквивалентность
paged/PDF на fixtures при разном zoom. Не меняй Markdown и не обещай
pixel-perfect. Покрой поведение тестами и обнови документацию.

## Итог выполнения

- `PageCanvas` всегда строит план при 96 DPI; screen DPI и `zoom` применяются
  только к page rect, painter transform и hit-testing. Page count и reflow от
  zoom не зависят.
- `ContinuousEditor`/MainWindow применяют zoom в paged-режиме как page zoom;
  font sizes и WYSIWYG typography не масштабируются.
- PDF painter больше не сдвигается на `paintRect.topLeft()`: поля применялись
  дважды. `pdftotext -bbox` подтверждает x≈56.64 pt/y≈55.95 pt при поле 20 mm.
- PDF/print в paged-режиме используют unscaled projection; в continuous/Markdown
  экспорт строит отдельную unscaled WYSIWYG-проекцию, поэтому zoom не влияет на
  файл.
- Тесты: `zoomScalesPageWithoutReflow`, `pagedZoomScalesPageNotTypography`,
  parity после zoom, полный CTest Windows 9/9 и Linux 8/8.
- Ограничение: pixel-perfect не заявлен; native visual QA остаётся в Task 055.
