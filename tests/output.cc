#include <QAbstractTextDocumentLayout>
#include <QAction>
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QPainter>
#include <QPdfWriter>
#include <QPrintEngine>
#include <QPrinter>
#include <QPrinterInfo>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBlock>

#include "editor.h"

// Explicitly invoked only under an isolated queue or Microsoft Print to PDF.
int main(int argc, char** argv) {
  QApplication app(argc, argv);
  const bool capture = argc == 4 && QString(argv[3]) == "--print";
  if (argc != 3 && !capture) return 2;
  QTemporaryDir profile;
  QString path = QFileInfo(argv[1]).absoluteFilePath();
  if (!profile.isValid() || !QFileInfo::exists(path) ||
      !QDir().mkpath(argv[2]) || !QDir::setCurrent(argv[2]))
    return 2;
  qputenv("MARKPAD_PROFILE", profile.path().toUtf8());
  QSettings::setDefaultFormat(QSettings::IniFormat);
  QSettings::setPath(QSettings::IniFormat, QSettings::UserScope,
                     profile.path());
  Preferences prefs;
  prefs.style.highlights.enabled = !qEnvironmentVariableIsSet("MARKPAD_NO_HIGHLIGHT");
  prefs.style.highlights.mono = qEnvironmentVariableIsSet("MARKPAD_MONO");
  prefs.recovery = false;
  prefs.style.numbers = true;
  prefs.style.contents = true;
  prefs.Store();
  Window window;
  window.show();
  window.Start(path);
  if (!QTest::qWaitForWindowExposed(&window)) return 9;
  // Exercise the same unsaved revision for every zoom and output device.
  auto* source = window.findChild<QPlainTextEdit*>("source");
  if (int count = qEnvironmentVariableIntValue("MARKPAD_DIAGRAM_BENCH");
      count > 0) {
    window.findChild<QAction*>("mode2")->trigger();
    auto* surface = window.findChild<Surface*>();
    QString body = "Paragraph\n\n";
    for (int i = 0; i < count; ++i)
      body +=
          QString("```mermaid\nflowchart LR\nA[Step %1] --> B[Done]\n```\n\n")
              .arg(i / 2);
    auto show = [&](QString label) {
      auto before = DiagramRequestCount();
      QElapsedTimer timer;
      timer.start();
      source->setPlainText(body);
      bool ready = QTest::qWaitFor(
          [&] {
            return surface->model.doc &&
                   surface->model.doc->toPlainText().contains(label) &&
                   surface->model.pendingDiagrams.isEmpty() &&
                   std::count_if(surface->model.spans.cbegin(),
                                 surface->model.spans.cend(),
                                 [](const Span& x) {
                                   return x.kind == "diagram";
                                 }) == count;
          },
          60000);
      qInfo() << label << timer.elapsed() << DiagramRequestCount() - before;
      return ready;
    };
    if (!show("Paragraph")) return 30;
    body.replace("Paragraph", "Nearby");
    if (!show("Nearby")) return 31;
    body.replace(0, 6, "Changed");
    body.replace(body.indexOf("Step 0"), 6, "Edited");
    if (!show("Changed")) return 32;
    auto before = DiagramRequestCount();
    QElapsedTimer timer;
    timer.start();
    auto paper = window.OutputSnapshot();
    auto result = RenderOutput(paper);
    {
      QPdfWriter pdf("bench.pdf");
      auto layout = paper.style.page;
      layout.setMode(QPageLayout::FullPageMode);
      pdf.setPageLayout(layout);
      if (!result.diagramIssues.isEmpty() ||
          !PaintPages(pdf, *result.doc, paper.style, 1))
        return 33;
    }
    qInfo() << "PDF" << timer.elapsed() << DiagramRequestCount() - before;
    return 0;
  }
  if (qEnvironmentVariableIsSet("MARKPAD_CODE_BENCH")) {
    for (int lines : {1, 10000}) {
      QString body =
          "```cpp\n" + QString("return 42;\n").repeated(lines) + "```\n";
      source->setPlainText(body.repeated(lines == 1 ? 100 : 1));
      app.processEvents();
      auto cursor = source->textCursor();
      cursor.setPosition(14);
      source->setTextCursor(cursor);
      QElapsedTimer timer;
      timer.start();
      for (int i = 0; i < 10; ++i) {
        source->insertPlainText("1");
        app.processEvents();
      }
      const auto typing = timer.restart();
      window.findChild<QAction*>("mode2")->trigger();
      window.findChild<QAction*>("mode0")->trigger();
      app.processEvents();
      const auto switching = timer.restart();
      {
        Input input;
        input.source = source->toPlainText();
        input.paper = true;
        auto output = Render(input);
        QPdfWriter writer("bench.pdf");
        auto page = input.style.page;
        page.setMode(QPageLayout::FullPageMode);
        writer.setPageLayout(page);
        if (!PaintPages(writer, *output.doc, input.style, 1)) return 5;
      }
      qInfo() << lines << "lines/block, ms: ten edits, Paged, PDF" << typing
              << switching << timer.elapsed();
      window.findChild<QAction*>("mode0")->trigger();
      window.findChild<QAction*>("mode2")->trigger();
    }
    return 0;
  }
  source->moveCursor(QTextCursor::End);
  window.findChild<QAction*>("mode2")->trigger();
  source->insertPlainText("\n\nUNSAVED-REVISION");
  QList<QRectF> positions;
  QString text;
  for (QString state : {"MP", "MC", "P"}) {
    if (state == "MC") window.findChild<QAction*>("mode1")->trigger();
    if (state == "P") {
      window.findChild<QAction*>("mode2")->trigger();
      window.findChild<QAction*>("mode0")->trigger();
    }
    auto paper = window.OutputSnapshot();
    auto rendered = RenderOutput(paper);
    if (!rendered.error.isEmpty() || paper.width || !paper.paper ||
        rendered.doc->toPlainText().count("UNSAVED-REVISION") != 1)
      return 24;
    QList<QRectF> blocks;
    for (auto b = rendered.doc->begin(); b.isValid(); b = b.next())
      blocks << rendered.doc->documentLayout()->blockBoundingRect(b);
    if (!positions.isEmpty() &&
        (positions != blocks || text != rendered.doc->toPlainText()))
      return 25;
    positions = blocks;
    text = rendered.doc->toPlainText();
    QPdfWriter writer(state + ".pdf");
    auto page = paper.style.page;
    page.setMode(QPageLayout::FullPageMode);
    writer.setPageLayout(page);
    writer.setResolution(720);
    if (!PaintPages(writer, *rendered.doc, paper.style, 1)) return 26;
    qInfo() << state << rendered.doc->pageCount() << "pages";
  }
  auto* surface = window.findChild<Surface*>();
  if (!QTest::qWaitFor([&] { return surface->model.pendingDiagrams.isEmpty(); },
                       30000))
    return 27;
  auto& result = surface->model;
  if (!result.error.isEmpty()) return 3;
  Input input = window.OutputSnapshot();
  auto output = RenderOutput(input);
  auto web = RenderOutput(window.OutputSnapshot(true));
  if (!output.diagramSources.isEmpty() &&
      (std::any_of(output.diagramIssues.cbegin(), output.diagramIssues.cend(),
                   [](const auto& issue) { return !issue.suggestion; }) ||
       !web.html.contains("alt=\"Mermaid diagram\"")))
    return 29;
  if (!AtomicWrite("export.html", web.html.toUtf8()).isEmpty()) return 28;
  auto& doc = *output.doc;
  if (doc.pageCount() != result.doc->pageCount()) return 18;
  auto screen = result.doc->begin();
  for (auto b = doc.begin(); b.isValid(); b = b.next(), screen = screen.next())
    if (!screen.isValid() ||
        doc.documentLayout()->blockBoundingRect(b) !=
            result.doc->documentLayout()->blockBoundingRect(screen))
      return 19;
  auto layout = prefs.style.page;
  layout.setMode(QPageLayout::FullPageMode);
  QFile map("anchors.tsv");
  if (!map.open(QFile::WriteOnly)) return 4;
  QTextStream log(&map);
  QList<QRectF> reference;
  for (auto block = doc.begin(); block.isValid(); block = block.next()) {
    auto r = doc.documentLayout()->blockBoundingRect(block);
    reference.append(r);
    log << 1 + int(r.y() / doc.pageSize().height()) << '\t' << r.x() << '\t'
        << r.y() << '\t' << block.text().left(35) << '\n';
  }
  qInfo() << "pages" << doc.pageCount() << "diagnostics" << result.warnings;
  QFile objects("formulas.tsv");
  if (!objects.open(QFile::WriteOnly)) return 15;
  QTextStream coords(&objects);
  const auto margin = prefs.style.page.paintRectPoints().topLeft();
  const double height = doc.pageSize().height();
  const bool listingTest = path.endsWith("/1.0.5/pages.md");
  QList<QPair<int, QRect>> probes;
  if (listingTest && prefs.style.highlights.enabled) {
    input.style.highlights.enabled = false;
    auto plain = Render(input);
    if (plain.doc->pageCount() != doc.pageCount()) return 20;
    for (int n : {1, 80, 160}) {
      auto label = QString("int x%1 = ").arg(n);
      auto b = doc.find(label).block();
      auto before = plain.doc->find(label).block();
      if (!b.isValid() || !before.isValid()) return 21;
      auto rect = doc.documentLayout()->blockBoundingRect(b);
      if (rect != plain.doc->documentLayout()->blockBoundingRect(before))
        return 22;
      auto line = b.layout()->lineAt(0);
      double y = rect.y() + line.y();
      int page = int(y / height);
      auto x = rect.x() + margin.x();
      probes.append({page, QRectF(2 * (x + line.cursorToX(0)),
                                  2 * (y - page * height + margin.y()),
                                  2 * (line.cursorToX(3) - line.cursorToX(0)),
                                  2 * line.height())
                               .toAlignedRect()});
    }
  }
  for (const auto& span : result.spans) {
    if (span.kind != "formula" || span.visual.b - span.visual.a != 1) continue;
    auto block = doc.findBlock(span.visual.a);
    auto origin = doc.documentLayout()->blockBoundingRect(block).topLeft();
    int offset = span.visual.a - block.position();
    auto line = block.layout()->lineForTextPosition(offset);
    if (!line.isValid()) return 16;
    double y = origin.y() + line.y();
    int page = int(y / height);
    double left = margin.x() + origin.x() + line.cursorToX(offset);
    double right = margin.x() + origin.x() + line.cursorToX(offset + 1);
    double top = margin.y() + y - page * height;
    coords << page << '\t' << left << '\t' << top << '\t' << right << '\t'
           << top + line.height() << '\n';
  }
  coords.flush();
  if (coords.status() != QTextStream::Ok) return 17;
  for (int z = 0; z < 3; ++z) {
    int scale = std::array{75, 100, 150}[z];
    auto* action = window.findChild<QAction*>(
        scale == 100 ? "reset" : "zoom" + QString::number(scale));
    if (!action) return 10;
    action->trigger();
    app.processEvents();
    if (!qFuzzyCompare(surface->zoom, scale / 75.) || !surface->paged)
      return 11;
    if (!window.grab().save(QString("zoom-%1.png").arg(scale))) return 12;
    int index = 0;
    for (auto block = result.doc->begin(); block.isValid();
         block = block.next()) {
      if (index >= reference.size() ||
          result.doc->documentLayout()->blockBoundingRect(block) !=
              reference[index++])
        return 13;
    }
    if (index != reference.size()) return 14;
    QPdfWriter pdf(QString("export-%1.pdf").arg(z));
    pdf.setPageLayout(layout);
    pdf.setResolution(720);
    if (!PaintPages(pdf, doc, prefs.style, 1)) return 5;
    for (int i = 0; i < doc.pageCount(); ++i) {
      QImage image(layout.fullRectPoints().size() * 2, QImage::Format_RGB32);
      image.fill(Qt::white);
      QPainter painter(&image);
      painter.scale(2, 2);
      DrawPage(painter, doc, prefs.style, i);
      painter.end();
      for (const auto& [page, box] : std::as_const(probes)) {
        if (page != i) continue;
        auto expected =
            prefs.style.highlights.Colors(true, false)[listing::Type];
        int hits = 0;
        for (int y = box.top(); y <= box.bottom(); ++y)
          for (int x = box.left(); x <= box.right(); ++x) {
            auto pixel = image.pixelColor(x, y);
            if (qAbs(pixel.red() - expected.red()) <= 12 &&
                qAbs(pixel.green() - expected.green()) <= 12 &&
                qAbs(pixel.blue() - expected.blue()) <= 12)
              ++hits;
          }
        if (!hits) return 23;
      }
      if (!image.save(QString("map-%1-%2.png").arg(z).arg(i))) return 7;
    }
    if (capture) {
#ifdef Q_OS_WIN
      const QString name = "Microsoft Print to PDF";
      auto info = QPrinterInfo::printerInfo(name);
      if (info.isNull() ||
          info.makeAndModel().compare(name, Qt::CaseInsensitive))
        return 8;
      QPrinter printer(info, QPrinter::HighResolution);
      if (!printer.isValid() || printer.printerName() != name ||
          printer.outputFormat() != QPrinter::NativeFormat)
        return 8;
      printer.setPageLayout(layout);
      printer.setFullPage(true);
      // QPrinter::setOutputFileName would switch to Qt's own PDF writer.
      auto file = QDir::toNativeSeparators(
          QDir().absoluteFilePath(QString("print-%1.pdf").arg(z)));
      printer.printEngine()->setProperty(QPrintEngine::PPK_OutputFileName,
                                         file);
      if (!PaintPages(printer, doc, prefs.style, 1)) return 8;
#else
      qCritical() << "No isolated virtual print queue configured";
      return 8;
#endif
    }
  }
}
