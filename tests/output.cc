#include <QAbstractTextDocumentLayout>
#include <QAction>
#include <QApplication>
#include <QDir>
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
  source->moveCursor(QTextCursor::End);
  source->insertPlainText("\n\nUNSAVED-REVISION");
  window.findChild<QAction*>("mode2")->trigger();
  auto* surface = window.findChild<Surface*>();
  auto& result = surface->model;
  if (!result.error.isEmpty()) return 3;
  auto& doc = *result.doc;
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
    for (auto block = doc.begin(); block.isValid(); block = block.next()) {
      if (index >= reference.size() ||
          doc.documentLayout()->blockBoundingRect(block) != reference[index++])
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
