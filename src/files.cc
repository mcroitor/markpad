#include <QAbstractTextDocumentLayout>
#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QDir>
#include <QFileDialog>
#include <QFutureWatcher>
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPdfWriter>
#include <QPrintDialog>
#include <QPrinter>
#include <QProgressDialog>
#include <QPushButton>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStatusBar>
#include <QtConcurrentRun>

#include "editor.h"

void Window::Error(QString text) {
  QMessageBox box(QMessageBox::Warning, tr("Markpad"), {}, QMessageBox::Ok,
                  this);
  box.setTextFormat(Qt::PlainText);
  box.setText(text);
  box.exec();
}
bool Window::Confirm(QString text) {
  QMessageBox box(QMessageBox::Question, tr("Markpad"), {},
                  QMessageBox::Yes | QMessageBox::No, this);
  box.setDefaultButton(QMessageBox::No);
  box.setTextFormat(Qt::PlainText);
  box.setText(text);
  return box.exec() == QMessageBox::Yes;
}
void Window::Remember() {
  auto list = store.value("backups").toStringList();
  list.removeIf([](auto& p) { return !QFileInfo::exists(p); });
  if (!session.recovery.isEmpty() && !list.contains(session.recovery))
    list.append(session.recovery);
  store.setValue("backups", list);
  store.sync();
}
void Window::Recovery() {
  if (!prefs.recovery || !session.Dirty()) return;
  auto root = qEnvironmentVariable(
      "MARKPAD_PROFILE",
      QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation));
  auto folder = root + "/recovery";
  auto err = session.Backup(folder);
  if (!err.isEmpty() && !session.path.isEmpty()) {
    auto next = session.Backup(folder, true);
    if (next.isEmpty())
      statusBar()->showMessage(
          tr("Recovery moved to %1: %2").arg(session.recovery, err));
    err = next;
  }
  if (!err.isEmpty())
    statusBar()->showMessage(tr("Recovery failed: %1").arg(err));
  Remember();
}
void Window::Recover() {
  auto paths = store.value("backups").toStringList();
  for (auto& path : paths) {
    if (!QFileInfo::exists(path)) continue;
    Session restored;
    auto error = restored.Restore(path);
    if (!error.isEmpty()) {
      Error(path + "\n" + error);
      continue;
    }
    QMessageBox prompt(this);
    prompt.setTextFormat(Qt::PlainText);
    prompt.setWindowTitle(tr("Document recovery"));
    prompt.setText(
        tr("Recover unsaved changes to %1?")
            .arg(restored.path.isEmpty() ? tr("Untitled") : restored.path));
    if (restored.ExternalChange())
      prompt.setInformativeText(
          tr("The original file changed since recovery was recorded."));
    auto* restore = prompt.addButton(tr("Restore"), QMessageBox::AcceptRole);
    auto* discard = prompt.addButton(QMessageBox::Discard);
    prompt.addButton(tr("Later"), QMessageBox::RejectRole);
    prompt.exec();
    if (prompt.clickedButton() == restore) {
      session = std::move(restored);
      counted = ~quint64(0);
      ResetFind();
      Show();
      return;
    }
    if (prompt.clickedButton() == discard) restored.DiscardBackup();
  }
  Remember();
}
bool Window::Abandon() {
  if (!session.Dirty()) return true;
  auto response = QMessageBox::question(
      this, tr("Unsaved changes"),
      tr("Save changes before closing this document?"),
      QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel,
      QMessageBox::Cancel);
  if (response == QMessageBox::Save) return Save(false);
  return response == QMessageBox::Discard;
}
void Window::closeEvent(QCloseEvent* e) {
  if (!Abandon()) {
    e->ignore();
    return;
  }
  session.DiscardBackup();
  refresh.stop();
  diagramTimer.stop();
  if (diagramCancel) diagramCancel->store(true);
  deadline.stop();
  resize_timer.stop();
  store.setValue("workspace/layout", int(layoutState));
  store.setValue("workspace/ratio", ratio);
  store.setValue("workspace/sync", actions["syncScroll"]->isChecked());
  Remember();
  e->accept();
}
void Window::UpdateRecent(QString path) {
  auto paths = store.value("recentFiles").toStringList();
  if (!path.isEmpty()) {
    paths.removeIf([&](const QString& old) { return SameFile(old, path); });
    paths.prepend(path);
    paths = paths.mid(0, recentLimit);
    store.setValue("recentFiles", paths);
    store.setValue("folder", QFileInfo(path).absolutePath());
  }
  recent->setEnabled(!paths.isEmpty());
  const auto items = recent->actions();
  for (int i = 0; i < items.size(); ++i) {
    auto* item = items[i];
    item->setVisible(i < paths.size());
    if (i >= paths.size()) continue;
    item->setData(paths[i]);
    item->setText(QDir::toNativeSeparators(paths[i]).replace("&", "&&"));
  }
}
void Window::File(bool create, QString file) {
  if (!create && file.isEmpty()) {
    file = QFileDialog::getOpenFileName(
        this, tr("Open"), store.value("folder").toString(),
        tr("Markdown (*.md *.markdown);;All files (*)"));
    if (file.isEmpty()) return;
  }
  Session fresh;
  if (!create) {
    auto err = fresh.Load(file);
    if (!err.isEmpty()) {
      Error(err);
      return;
    }
  }
  if (!Abandon()) return;
  if (!create && fresh.ExternalChange()) {
    auto err = fresh.Load(file);
    if (!err.isEmpty()) {
      Error(err);
      return;
    }
  }
  session.DiscardBackup();
  Remember();
  session = std::move(fresh);
  ResetFind();
  allowed.clear();
  counted = ~quint64(0);
  if (!create) UpdateRecent(session.path);
  Show();
}
bool Window::Save(bool as) {
  Flush();
  const auto before = session.Snapshot();
  QString path = session.path;
  bool bom = session.bom;
  if (path.isEmpty() || as) {
    path = QFileDialog::getSaveFileName(
        this, tr("Save As"),
        path.isEmpty() ? store.value("folder").toString() : path,
        tr("Markdown (*.md)"));
    if (path.isEmpty()) return false;
    bool ok = false;
    auto with = tr("UTF-8 with BOM");
    auto choice = QInputDialog::getItem(this, tr("Encoding"), tr("Save as"),
                                        {tr("UTF-8 without BOM"), with},
                                        bom ? 1 : 0, false, &ok);
    if (!ok) return false;
    bom = choice == with;
    if (session.text.body.contains("![") &&
        (session.path.isEmpty() ||
         QFileInfo(path).dir() != QFileInfo(session.path).dir()) &&
        !Confirm(tr("Relative image paths may resolve differently in this "
                    "folder. Keep the original paths?")))
      return false;
  }
  if (SameFile(path, session.path) && session.ExternalChange() &&
      !Confirm(tr("The original file changed outside Markpad. Replace it?")))
    return false;
  if (SameFile(path, session.recovery)) {
    Error(tr("Choose a location other than the recovery copy."));
    return false;
  }
  if (session.revision != before.revision ||
      session.Snapshot().session != before.session) {
    Error(tr("Document changed while choosing the destination. Save again."));
    return false;
  }
  if (prefs.formatOnSave) {
    if (!ApplyFormatting(path, bom)) return false;
  } else {
    auto err = session.Save(path, bom);
    if (!err.isEmpty()) {
      Error(err);
      return false;
    }
    Show(false);
  }
  UpdateRecent(session.path);
  Remember();
  return true;
}

bool PaintPages(QPagedPaintDevice& device, QTextDocument& doc,
                const Style& style, double fit,
                const std::function<bool(int)>& cancelled) {
  QPainter painter;
  if (!painter.begin(&device)) return false;
  for (int page = 0; page < doc.pageCount(); ++page) {
    if ((cancelled && cancelled(page)) || (page && !device.newPage())) {
      if (auto* printer = dynamic_cast<QPrinter*>(&device)) printer->abort();
      return false;
    }
    painter.save();
    painter.scale(device.logicalDpiX() * fit / 72.,
                  device.logicalDpiY() * fit / 72.);
    DrawPage(painter, doc, style, page);
    painter.restore();
  }
  return painter.end();
}

Input Window::OutputSnapshot(bool html) const {
  auto input = Snapshot();
  input.paper = true;
  input.export_html = html;
  return input;
}
void Window::Output(QString type) {
  const bool printing = type == "print", html = type == "html";
  QString destination;
  QPrinter printer(QPrinter::HighResolution);
  double fit = 1;
  if (printing) {
    printer.setPageLayout(prefs.style.page);
    QPrintDialog dialog(&printer, this);
    dialog.setOption(QAbstractPrintDialog::PrintToFile, false);
    dialog.setOption(QAbstractPrintDialog::PrintPageRange, false);
    if (dialog.exec() != QDialog::Accepted) return;
    if (!printer.outputFileName().isEmpty()) {
      Error(tr("Use Export for file output."));
      return;
    }
    auto size = prefs.style.page.fullRectPoints().size();
    auto device = printer.pageLayout().fullRectPoints().size();
    if (size != device || printer.pageLayout().paintRectPoints().intersected(
                              prefs.style.page.paintRectPoints()) !=
                              prefs.style.page.paintRectPoints()) {
      if (!Confirm(tr("The printer cannot fit this layout. Scale the finished "
                      "pages uniformly?")))
        return;
      auto box = printer.pageLayout().paintRectPoints();
      fit = qMin(double(box.width()) / size.width(),
                 double(box.height()) / size.height());
    } else
      printer.setFullPage(true);
  } else {
    destination = QFileDialog::getSaveFileName(
        this, tr("Export"), store.value("folder").toString(),
        html ? tr("HTML (*.html)") : tr("PDF (*.pdf)"));
    if (destination.isEmpty()) return;
    if (SameFile(session.path, destination) ||
        SameFile(session.recovery, destination)) {
      Error(tr(
          "Choose a different file from the document and its recovery copy."));
      return;
    }
  }
  auto input = OutputSnapshot(html);
  input.monochrome = printing && printer.colorMode() == QPrinter::GrayScale;
  if (input.monochrome) input.style.highlights.mono = true;
  QProgressDialog progress(tr("Preparing output…"), tr("Cancel"), 0, 0, this);
  progress.setWindowModality(Qt::WindowModal);
  progress.setMinimumDuration(0);
  progress.setAutoClose(false);
  progress.setAutoReset(false);
  QFutureWatcher<std::shared_ptr<Rendered>> watcher;
  QEventLoop loop;
  connect(&watcher, &QFutureWatcherBase::finished, &loop, &QEventLoop::quit);
  auto cancel = std::make_shared<std::atomic_bool>(false);
  connect(&progress, &QProgressDialog::canceled, &loop,
          [cancel] { cancel->store(true); });
  watcher.setFuture(QtConcurrent::run([input, cancel] {
    auto result = std::make_shared<Rendered>(RenderOutput(input, cancel));
    result->doc->moveToThread(qApp->thread());
    return result;
  }));
  progress.show();
  loop.exec();
  auto result = watcher.result();
  if (progress.wasCanceled()) return;
  if (!result->error.isEmpty()) {
    progress.hide();
    Error(result->error);
    return;
  }
  QString err;
  QStringList failures;
  for (const auto& issue : result->diagramIssues)
    if (!issue.suggestion)
      failures << tr("Line %1: %2")
                      .arg(QStringView(input.source)
                               .left(issue.source.a)
                               .count('\n') +
                           1)
                      .arg(issue.message);
  if (!failures.empty()) {
    progress.hide();
    QMessageBox warning(QMessageBox::Warning, tr("Mermaid"), {},
                        QMessageBox::Cancel, this);
    warning.setTextFormat(Qt::PlainText);
    warning.setText(tr("Some diagrams could not be rendered.") + "\n" +
                    failures.mid(0, 8).join("\n"));
    auto* proceed = warning.addButton(tr("Continue with source code"),
                                      QMessageBox::AcceptRole);
    warning.exec();
    if (warning.clickedButton() != proceed) return;
  }
  if (html)
    err = AtomicWrite(destination, result->html.toUtf8());
  else {
    QSaveFile file(destination);
    std::unique_ptr<QPdfWriter> pdf;
    QPagedPaintDevice* device = &printer;
    if (!printing) {
      if (!file.open(QIODevice::WriteOnly)) {
        progress.hide();
        Error(file.errorString());
        return;
      }
      pdf = std::make_unique<QPdfWriter>(&file);
      auto layout = input.style.page;
      layout.setMode(QPageLayout::FullPageMode);
      pdf->setPageLayout(layout);
      pdf->setResolution(720);
      device = pdf.get();
    }
    auto& doc = *result->doc;
    progress.setRange(0, doc.pageCount());
    bool ok = PaintPages(*device, doc, input.style, fit, [&](int i) {
      progress.setValue(i);
      QCoreApplication::processEvents();
      return progress.wasCanceled();
    });
    pdf.reset();
    if (progress.wasCanceled()) return;
    if (!ok)
      err = tr("Output failed.");
    else if (!printing && !file.commit())
      err = file.errorString();
  }
  progress.hide();
  if (!err.isEmpty())
    Error(err);
  else
    statusBar()->showMessage(
        tr("Output complete. Formula fallbacks: %1. Warnings: %2")
            .arg(result->fallback)
            .arg(result->warnings.size()),
        10000);
}
