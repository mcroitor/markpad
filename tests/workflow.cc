#include <QAbstractTextDocumentLayout>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QHelpEvent>
#include <QInputDialog>
#include <QInputMethodEvent>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QScrollBar>
#include <QSplitter>
#include <QStatusBar>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTextDocumentFragment>
#include <QToolBar>
#include <QToolButton>
#include <QToolTip>
#include <QTreeWidget>

#include "editor.h"
#include "source_bench.h"

namespace {
void Check(bool condition, const char* name) {
  if (!condition) qFatal("FAIL: %s", name);
  qInfo("PASS: %s", name);
}
QByteArray Read(QString path) {
  QFile f(path);
  Check(f.open(QFile::ReadOnly), "open reference");
  return f.readAll();
}
// Existing editing scenarios require a single, editable pane.
void Run(Window& window, QString id) {
  auto action = [&](QString key) { return window.findChild<QAction*>(key); };
  if (id == "mode0") {
    if (!action(id)->isChecked()) action(id)->trigger();
    for (auto key : {"mode1", "mode2"})
      if (action(key)->isChecked()) action(key)->trigger();
  } else if (id == "mode1" || id == "mode2") {
    if (!action(id)->isChecked()) action(id)->trigger();
    if (action("mode0")->isChecked()) action("mode0")->trigger();
  } else {
    action(id)->trigger();
  }
}
void WordWorkflow(QDir dir) {
  QSettings().clear();
  Window w;
  w.show();
  w.Start(dir.filePath("export.md"));
  auto before = w.Document().Snapshot();
  auto open = [&](QString name, bool accept, bool empty) {
    QTimer timer;
    bool seen = false;
    QObject::connect(&timer, &QTimer::timeout, &w, [&] {
      auto* box = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      if (!box || box->objectName() != "wordReport") return;
      seen = true;
      auto* button = box->findChild<QPushButton*>("confirmWord");
      Check(bool(button) != empty, "Word confirmation availability");
      if (accept)
        button->click();
      else
        box->reject();
    });
    timer.start(20);
    w.Start(dir.filePath(name + ".docx"));
    Check(seen, "Word report");
  };
  open("only-complex", false, true);
  open("horizontal", false, false);
  Check(w.Document().Snapshot().session == before.session &&
            w.Document().revision == before.revision &&
            w.Document().text.body == before.text.body,
        "cancel keeps active document");
  open("image", true, false);
  Check(w.Document().Dirty() && !w.Document().CanUndo() &&
            w.Document().path.isEmpty() && w.Document().assets.size() == 1 &&
            w.windowTitle().contains("image.md"),
        "new imported session");
  auto in = w.OutputSnapshot(true);
  auto output = RenderOutput(in);
  Check(output.html.contains("data:image/png") && ExportWord(in).pictures == 1,
        "temporary resource output");
  Run(w, "mode0");
  auto* source = w.findChild<QPlainTextEdit*>("source");
  source->moveCursor(QTextCursor::End);
  source->insertPlainText("\nUnsaved change\n");
  QTemporaryDir tmp;
  for (QString mode : {"mode0", "mode1", "mode2", "MC", "MP"}) {
    if (mode.startsWith("mode"))
      Run(w, mode);
    else {
      Run(w, "mode0");
      w.findChild<QAction*>(mode == "MC" ? "mode1" : "mode2")->trigger();
    }
    QApplication::processEvents();
    auto state = w.Document().Snapshot();
    auto path = tmp.filePath(mode + ".docx");
    auto doc = ExportWord(w.OutputSnapshot());
    Check(doc.error.isEmpty() && AtomicWrite(path, doc.archive).isEmpty() &&
              ImportWord(path).markdown.contains("Unsaved change") &&
              w.Document().revision == state.revision && w.Document().Dirty() &&
              w.Document().pos.a == state.pos.a &&
              w.Document().pos.b == state.pos.b,
          "Word snapshot in each mode");
  }
  QSettings().clear();
}
void AlertWorkflow(QDir dir, QDir temp) {
  QSettings().clear();
  const auto operations =
      QJsonDocument::fromJson(Read(dir.filePath("manifest.json")))["operations"]
          .toArray();
  Check(operations.size() == 9 && QDir().mkpath("alerts-actual"),
        "alert operations");
  for (QJsonValue op : operations) {
    QString name = op["name"].toString();
    auto before = Read(dir.filePath(name + ".in.md"));
    auto after = Read(dir.filePath(name + ".out.md"));
    auto path = temp.filePath(name + ".md");
    Check(AtomicWrite(path, before).isEmpty(), "alert input");
    Window w;
    w.show();
    w.Start(path);
    Run(w, "mode0");
    auto* source = w.findChild<QPlainTextEdit*>("source");
    auto* surface = w.findChild<Surface*>();
    auto line =
        source->document()->findBlockByNumber(op["fromLine"].toInt() - 1);
    QTextCursor c(line);
    if (name == "wrap") {
      auto end =
          source->document()->findBlockByNumber(op["toLine"].toInt() - 1);
      c.setPosition(end.position() + end.length() - 1);
      c.setPosition(line.position(), QTextCursor::KeepAnchor);
    } else if (name == "body-edit") {
      c = source->document()->find("Текст");
    } else if (!line.text().isEmpty()) {
      c.setPosition(line.position() + qMin(5, line.length() - 1));
    }
    source->setTextCursor(c);
    const auto& doc = w.Document();
    auto pos = doc.pos;
    if (name == "body-edit") {
      Run(w, "mode2");
      QInputMethodEvent input;
      input.setCommitString("Новый текст");
      QApplication::sendEvent(surface, &input);
    } else if (name == "format") {
      Run(w, "formatDocument");
    } else {
      if (name == "refuse")
        QTimer::singleShot(0, &w, [] {
          auto* box =
              qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
          Check(box != nullptr, "refusal message");
          box->accept();
        });
      int kind = 0;
      for (int i = 1; i <= 5; ++i)
        if (AlertTitle(AlertKind(i)).toUpper() == op["action"].toString())
          kind = i;
      Run(w, "alert" + QString::number(kind));
    }
    Check(
        doc.text.Encode(doc.bom) == after && doc.CanUndo() == (before != after),
        qPrintable(name));
    if (before != after) {
      Run(w, "undo");
      Check(doc.text.Encode(doc.bom) == before && !doc.Dirty() &&
                doc.pos.a == pos.a && doc.pos.b == pos.b,
            "alert undo");
      Run(w, "redo");
      Check(doc.text.Encode(doc.bom) == after, "alert redo");
    }
    Run(w, "save");
    Check(Read(path) == after &&
              AtomicWrite("alerts-actual/" + name + ".out.md", Read(path))
                  .isEmpty(),
          "saved bytes");
  }
  Preferences alertPrefs;
  alertPrefs.style.fonts[0].setPointSize(12);
  alertPrefs.formatOnSave = true;
  alertPrefs.Store();
  Window w;
  w.show();
  w.Start(dir.filePath("marker-only.md"));
  Check(QTest::qWaitForWindowExposed(&w), "alert editor");
  auto* surface = w.findChild<Surface*>();
  for (auto mode : {"mode1", "mode2"}) {
    Run(w, mode);
    QTest::keyClick(surface, Qt::Key_End);
    QTest::keyClicks(surface, "abc");
    Check(w.Document().text.body == "> [!TIP]\n> abc", "empty alert typing");
    auto header = surface->model.alerts.first().first;
    surface->cursor.setPosition(header.position() + 1);
    surface->moved();
    QTimer::singleShot(0, &w, [] {
      auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
      Check(box && box->button(QMessageBox::No),
            "offer source for protected title");
      box->button(QMessageBox::No)->click();
    });
    QTest::keyClicks(surface, "Z");
    Check(w.Document().text.body == "> [!TIP]\n> abc", "protected title");
    surface->cursor.movePosition(QTextCursor::End);
    surface->moved();
    QTest::keyClick(surface, Qt::Key_Home);
    QTest::keyClick(surface, Qt::Key_Backspace);
    Check(w.Document().text.body == "> [!TIP]\n> abc", "protected start");
    QTest::keyClick(surface, Qt::Key_End);
    QTest::keyClick(surface, Qt::Key_Return);
    Check(w.Document().text.body.endsWith("abc\n> "), "quote continuation");
    Run(w, "undo");
    Run(w, "alert4");
    Check(w.Document().text.body == "> [!WARNING]\n> abc", "visual type");
    Run(w, "undo");
    QTest::keyClick(surface, Qt::Key_A, Qt::ControlModifier);
    Run(w, "copy");
    Check(QApplication::clipboard()->text() == "> [!TIP]\n> abc",
          "alert clipboard");
    {
      Window empty;
      Run(empty, mode);
      Run(empty, "paste");
      Check(empty.Document().text.body == "> [!TIP]\n> abc",
            "paste whole alert");
    }
    w.findChild<QAction*>("mode0")->trigger();
    w.activateWindow();
    surface->setFocus();
    Check(surface->readOnly && QTest::qWaitFor([&] {
            return !w.findChild<QAction*>("alert1")->isEnabled();
          }),
          "read-only alert actions");
    QTest::keyClicks(surface, "bad");
    Run(w, "paste");
    Check(w.Document().text.body == "> [!TIP]\n> abc", "read-only alert");
    Run(w, "mode0");
    for (int i = 0; i < 3; ++i) Run(w, "undo");
    Check(!w.Document().Dirty(), "single undo for first letter");
  }
  auto* source = w.findChild<QPlainTextEdit*>("source");
  w.Start(dir.filePath("showcase.md"));
  w.resize(1280, 740);
  auto base = source->palette();
  for (bool dark : {false, true}) {
    auto palette = base;
    palette.setColor(QPalette::Base,
                     dark ? QColor("#202020") : QColor(Qt::white));
    source->setPalette(palette);
    Check(QTest::qWaitFor([&] {
            for (const auto& a : MarkdownAlerts(w.Document().text.body)) {
              auto line = source->document()->findBlock(a.token.a);
              bool found = false;
              for (const auto& f : line.layout()->formats())
                if (f.start == a.token.a - line.position() &&
                    f.length == a.token.b - a.token.a &&
                    f.format.foreground().color() == AlertColor(a.kind, dark))
                  found = true;
              if (!found) return false;
            }
            return true;
          }),
          "source alert palette");
  }
  source->setPalette(base);
  for (auto mode : {"mode1", "mode2"}) {
    w.findChild<QAction*>(mode)->trigger();
    for (bool pair : {true, false}) {
      if (!pair) Run(w, mode);
      int pages = surface->model.doc->pageCount();
      for (int zoom : {75, 100, 200}) {
        Run(w, zoom == 75 ? "zoom75" : "reset");
        if (zoom == 200)
          for (int i = 0; i < 10; ++i) Run(w, "in");
        QApplication::processEvents();
        Check(
            surface->readOnly == pair && surface->model.alerts.size() == 5 &&
                surface->model.html.count("<blockquote>") == 1 &&
                (!surface->paged || pages == surface->model.doc->pageCount()) &&
                !w.Document().Dirty(),
            "showcase zoom and layout");
        for (int i = 0; i < 5; ++i)
          Check(int(surface->model.alerts[i].kind) == i + 1, "showcase type");
      }
      Run(w, "reset");
    }
    Run(w, "mode0");
  }
  w.Start(dir.filePath("partial.md"));
  w.findChild<QAction*>("mode2")->trigger();
  source->moveCursor(QTextCursor::EndOfBlock);
  QTest::keyClicks(source, "NING]");
  auto marked = [&] {
    for (auto f : source->document()->begin().layout()->formats())
      if (f.start == 2 && f.length == 10 &&
          f.format.fontWeight() == QFont::Bold)
        return true;
    return false;
  };
  Check(QTest::qWaitFor(
            [&] { return surface->model.alerts.size() == 1 && marked(); }),
        "live alert and source marker");
  QTest::keyClick(source, Qt::Key_Backspace);
  Check(QTest::qWaitFor(
            [&] { return surface->model.alerts.isEmpty() && !marked(); }),
        "incomplete marker restores quote");
  for (int i = 0; i < 6; ++i) Run(w, "undo");
  Check(!w.Document().Dirty(), "undo partial marker typing");
  w.Start(dir.filePath("long.md"));
  QApplication::processEvents();
  auto longPaper = RenderOutput(w.OutputSnapshot());
  Check(surface->paged && surface->readOnly &&
            surface->model.doc->pageCount() == longPaper.doc->pageCount(),
        "long alert MP and paper pages");
  auto yPositions = [](const Rendered& view) {
    auto body = view.alerts.first().last;
    auto box = view.doc->documentLayout()->blockBoundingRect(body);
    QList<qreal> result;
    for (int i = 0; i < body.layout()->lineCount(); ++i)
      result.append(box.top() + body.layout()->lineAt(i).y());
    return result;
  };
  Check(yPositions(longPaper) == yPositions(surface->model),
        "long alert MP and paper line positions");
  auto target = w.Document().text.body.indexOf("Строка 090");
  auto block = source->document()->findBlock(target);
  source->verticalScrollBar()->setValue(block.firstLineNumber());
  Check(qAbs(surface->TopSource() - target) < 120, "inside long alert");
  Run(w, "syncScroll");
  int right = surface->TopSource();
  source->moveCursor(QTextCursor::Start);
  source->insertPlainText("x");
  Check(QTest::qWaitFor([&] {
          return surface->model.doc->toPlainText().startsWith("x") &&
                 qAbs(surface->TopSource() - right) < 120;
        }),
        "independent long alert scroll");
  Run(w, "undo");
  Run(w, "syncScroll");
  for (QString filename : {"mixed-eol.md", "diagram.md"}) {
    auto path = temp.filePath(filename);
    auto original = Read(dir.filePath(filename));
    auto content = original;
    QByteArray bom;
    if (content.startsWith("\xef\xbb\xbf")) {
      bom = content.first(3);
      content.remove(0, 3);
    }
    Check(AtomicWrite(path, bom + "#    Heading\r\n\r\n" + content).isEmpty(),
          "autoformat input");
    w.Start(path);
    Run(w, "save");
    Check(Read(path) == bom + "# Heading\r\n\r\n" + content,
          "autoformat around alert");
    auto revision = w.Document().revision;
    Run(w, "formatDocument");
    Run(w, "formatDocument");
    Check(w.Document().revision == revision, "format alert twice");
  }
#ifdef MARKPAD_MERMAN
  auto diagram = Read(dir.filePath("diagram.md"));
  diagram.replace("Input", "Initial");
  auto active = temp.filePath("active.md");
  Check(AtomicWrite(active, diagram).isEmpty(), "uncached diagram");
  w.Start(active);
  source->moveCursor(QTextCursor::Start);
  auto count = DiagramRequestCount();
  Check(QTest::qWaitFor([&] { return DiagramRequestCount() > count; }),
        "alert diagram request");
  Run(w, "alert4");
  auto ready = [&] {
    return surface->model.pendingDiagrams.isEmpty() &&
           surface->model.alerts.size() == 1 &&
           surface->model.alerts.first().kind == AlertKind::Warning &&
           std::any_of(surface->model.spans.cbegin(),
                       surface->model.spans.cend(),
                       [](const Span& s) { return s.kind == "diagram"; });
  };
  Check(QTest::qWaitFor(ready, 10000), "changed type and rendered diagram");
  source->setTextCursor(source->document()->find("Output"));
  source->insertPlainText("Latest");
  Check(QTest::qWaitFor(
            [&] {
              return ready() &&
                     surface->model.diagramSources.values().join("").contains(
                         "Latest");
            },
            10000),
        "new diagram after type change");
  auto paper = RenderOutput(w.OutputSnapshot());
  Check(paper.error.isEmpty() &&
            paper.diagramSources == surface->model.diagramSources &&
            paper.alerts.first().kind == AlertKind::Warning,
        "current output diagram");
  Run(w, "diagnostics");
  source->setTextCursor(source->document()->find("flowchart LR"));
  source->insertPlainText("not_a_diagram_12345");
  Check(QTest::qWaitFor(
            [&] {
              return !surface->model.diagramIssues.isEmpty() &&
                     surface->model.codeBlocks.size() == 2;
            },
            10000),
        "error restores alert listing");
  auto* rows = w.findChild<QTreeWidget*>("diagnosticsList");
  Check(QTest::qWaitFor([&] {
          return rows->isEnabled() && rows->topLevelItemCount() == 2 &&
                 rows->topLevelItem(0)->text(3).contains("H1");
        }),
        "alert error appears in F8");
  auto issue = surface->model.diagramIssues.first().source;
  rows->itemActivated(rows->topLevelItem(1), 0);
  auto at = source->document()->findBlock(issue.a);
  Check(source->textCursor().selectionStart() == issue.a &&
            at.text().startsWith("> ") && issue.a >= at.position() + 2,
        "alert F8 jumps past quote prefix");
  Run(w, "diagnostics");
  for (int i = 0; i < 3; ++i) Run(w, "undo");
#endif
  QSettings().clear();
}
void Release107(QDir fixtures, QDir temp) {
  QSettings().clear();
  auto path = temp.filePath("protected.md");
  auto original = Read(fixtures.filePath("1.0.7/format/protected.in.md"));
  auto expected = Read(fixtures.filePath("1.0.7/format/protected.out.md"));
  Check(AtomicWrite(path, original).isEmpty(), "format workflow setup");
  {
    Window w;
    w.show();
    w.Start(path);
    Check(QTest::qWaitForWindowExposed(&w), "1.0.7 window");
    auto* source = w.findChild<QPlainTextEdit*>("source");
    auto* surface = w.findChild<Surface*>();
    auto toggle = [&](int i) {
      w.findChild<QAction*>("mode" + QString::number(i))->trigger();
    };
    toggle(2);
    auto c = source->textCursor();
    c.setPosition(8);
    c.setPosition(4, QTextCursor::KeepAnchor);
    source->setTextCursor(c);
    QTest::keyClick(source, Qt::Key_L, Qt::ControlModifier | Qt::AltModifier);
    Check(w.Document().text.Encode(w.Document().bom) == expected &&
              w.Document().pos.a > w.Document().pos.b && surface->readOnly &&
              surface->paged,
          "format MP preserves reverse selection");
    auto rev = w.Document().revision;
    Run(w, "formatDocument");
    Check(w.Document().revision == rev, "no second history item");
    toggle(1);
    Run(w, "undo");
    Check(!w.Document().Dirty() && w.Document().text.Encode(true) == original,
          "one undo across layouts");
    Run(w, "redo");
    Check(w.Document().text.Encode(true) == expected, "format redo");
    Run(w, "undo");
    Run(w, "save");
    Check(Read(path) == original, "format on save off by default");
#ifdef MARKPAD_MERMAN
    w.Start(fixtures.filePath("1.0.7/diagrams/adjacent.md"));
    w.resize(1440, 820);
    w.statusBar()->clearMessage();
    auto ready = [&](int n) {
      return QTest::qWaitFor(
          [&] {
            return surface->model.pendingDiagrams.isEmpty() &&
                   std::count_if(
                       surface->model.spans.cbegin(),
                       surface->model.spans.cend(),
                       [](const Span& x) { return x.kind == "diagram"; }) == n;
          },
          10000);
    };
    Check(ready(2), "two asynchronous diagrams");
    for (auto key : {1, 2}) {
      if (key == 2) toggle(2);
      Check(ready(2), "diagram layout switch");
      if (qEnvironmentVariableIsSet("MARKPAD_SHOTS"))
        w.grab().save(qEnvironmentVariable("MARKPAD_SHOTS") +
                      (key == 1 ? "/mermaid-MC.png" : "/mermaid-MP.png"));
      toggle(0);
      auto span = *std::find_if(
          surface->model.spans.cbegin(), surface->model.spans.cend(),
          [](const Span& x) { return x.kind == "diagram"; });
      surface->cursor.setPosition(span.visual.a);
      surface->cursor.setPosition(span.visual.b, QTextCursor::KeepAnchor);
      surface->moved();
      Run(w, "copy");
      Check(QApplication::clipboard()->text().startsWith("```mermaid") &&
                QApplication::clipboard()->text().endsWith("```"),
            "copy whole diagram");
      if (key == 1) {
        auto prior = w.Document().text.body;
        auto removed = prior;
        removed.remove(span.source.a, span.source.b - span.source.a);
        Run(w, "cut");
        Check(w.Document().text.body == removed && ready(1),
              "cut just one diagram");
        Run(w, "undo");
        Check(w.Document().text.body == prior && ready(2),
              "restore one diagram");
      }
      Run(w, "editDiagram");
      Check(surface->readOnly && surface->paged == (key == 2) &&
                source->textCursor().selectedText().startsWith("flowchart"),
            "edit diagram in paired source");
    }
    Run(w, "diagnostics");
    auto* rows = w.findChild<QTreeWidget*>("diagnosticsList");
    source->insertPlainText("not_a_diagram_12345");
    Check(ready(1) && QTest::qWaitFor(
                          [&] {
                            return rows->isEnabled() &&
                                   rows->topLevelItemCount() == 1;
                          },
                          5000),
          "invalid diagram becomes code with F8 warning");
    Run(w, "undo");
    Check(
        ready(2) &&
            QTest::qWaitFor(
                [&] { return rows->isEnabled() && !rows->topLevelItemCount(); },
                5000),
        "undo repairs diagram and clears F8");
#endif
  }
  Preferences p;
  p.formatOnSave = true;
  p.Store();
  {
    Window w;
    w.Start(path);
    Run(w, "save");
    Check(Read(path) == expected && !w.Document().Dirty(),
          "atomic format and save");
    Run(w, "undo");
    Check(w.Document().Dirty() && w.Document().text.Encode(true) == original,
          "undo after format and save");
    Run(w, "redo");
    Check(!w.Document().Dirty(), "redo returns to saved position");
  }
  QSettings().clear();
}
void SplitChecks(QDir fixtures, QDir temp) {
  const QStringList names{"M", "C", "P", "MC", "MP"};
  auto transitions =
      QJsonDocument::fromJson(Read(fixtures.filePath("views.json"))).array();
  const auto path = temp.filePath("roundtrip.md");
  auto original = Read(fixtures.filePath("roundtrip.md"));
  Check(AtomicWrite(path, original).isEmpty(), "roundtrip fixture");
  Window w;
  w.show();
  w.Start(path);
  Check(QTest::qWaitForWindowExposed(&w), "split window");
  auto* source = w.findChild<QPlainTextEdit*>("source");
  auto* v = w.findChild<Surface*>();
  auto* panes = w.findChild<QSplitter*>("editors");
  auto* sync = w.findChild<QAction*>("syncScroll");
  auto action = [&](int i) {
    return w.findChild<QAction*>("mode" + QString::number(i));
  };
  auto button = [&](int i) -> QToolButton* {
    for (auto* b : w.findChildren<QToolButton*>())
      if (b->defaultAction() == action(i)) return b;
    return nullptr;
  };
  QSet<QString> visited;
  for (const auto& value : transitions) {
    auto row = value.toObject();
    auto before = row["before"].toString(), after = row["after"].toString();
    auto state = Layout(names.indexOf(before));
    int key = names.indexOf(row["action"].toString());
    Check(names.at(int(Toggle(state, ViewAction(key)))) == after &&
              names.at(int(EnsureMarkdown(state))) ==
                  (before.contains('M') ? before : "M" + before) &&
              EnsureMarkdown(EnsureMarkdown(state)) == EnsureMarkdown(state),
          "layout matrix");
    Run(w, "mode" + QString::number(before.size() == 1 ? int(state) : 0));
    if (before.size() == 2) action(before == "MC" ? 1 : 2)->trigger();
    if (key == 0)
      QTest::mouseClick(button(key), Qt::LeftButton);
    else if (key == 1)
      action(key)->trigger();
    else
      QTest::keyClick(w.focusWidget(), Qt::Key_3, Qt::AltModifier);
    QApplication::processEvents();
    QString checked;
    for (int i = 0; i < 3; ++i) {
      if (action(i)->isChecked()) checked += names[i];
      Check(button(i)->isChecked() == action(i)->isChecked() &&
                qobject_cast<QMenu*>(action(i)->parent())
                    ->actions()
                    .contains(action(i)),
            "toolbar matches menu");
    }
    Check(checked == after && source->isVisible() == after.contains('M') &&
              v->isVisible() == (after != "M") &&
              v->readOnly == (after.size() == 2) &&
              sync->isEnabled() == v->readOnly &&
              w.focusWidget() ==
                  (source->isVisible() ? static_cast<QWidget*>(source) : v),
          qPrintable(before + " -> " + after));
    visited.insert(after);
  }
  Run(w, "save");
  Check(visited.size() == 5 && transitions.size() == 15 &&
            !w.Document().CanUndo() && Read(path) == original,
        "all layouts preserve original bytes");
  Run(w, "mode0");
  auto cursor = source->textCursor();
  cursor.setPosition(5);
  cursor.setPosition(1, QTextCursor::KeepAnchor);
  source->setTextCursor(cursor);
  for (int key : {2, 1, 1})
    QTest::keyClick(source, Qt::Key(Qt::Key_1 + key), Qt::AltModifier);
  Check(!v->isVisible() && source->textCursor().anchor() == 5 &&
            source->textCursor().position() == 1,
        "reverse source selection");
  for (bool keyboard : {false, true}) {
    for (int i : {2, 1, 0, 2, 0, 2}) {
      if (keyboard)
        QTest::keyClick(w.focusWidget(), Qt::Key(Qt::Key_1 + i),
                        Qt::AltModifier);
      else
        QTest::mouseClick(button(i), Qt::LeftButton);
    }
    Check(action(0)->isChecked() && !v->isVisible(),
          "toolbar and keyboard cycle");
  }
  action(1)->trigger();
  Run(w, "find");
  auto* field = qobject_cast<QLineEdit*>(w.focusWidget());
  action(2)->trigger();
  Check(field && field == w.focusWidget(), "preserve search focus");
  QTest::keyClick(field, Qt::Key_Escape);
  action(2)->trigger();
  w.Start(fixtures.filePath("scroll.md"));
  auto body = source->toPlainText();
  for (int key : {1, 2}) {
    action(key)->trigger();
    QApplication::processEvents();
    Check(qAbs(panes->sizes()[0] - panes->sizes()[1]) <= 2, "equal split");
    source->verticalScrollBar()->setValue(0);
    if (qEnvironmentVariableIsSet("MARKPAD_SHOTS"))
      w.grab().save(qEnvironmentVariable("MARKPAD_SHOTS") +
                    (key == 1 ? "/MC.png" : "/MP.png"));
    const auto revision = w.Document().revision;
    v->setFocus();
    QTest::keyClick(v, Qt::Key_A, Qt::ControlModifier);
    QTest::keyClick(v, Qt::Key_C, Qt::ControlModifier);
    Check(QApplication::clipboard()->text().contains("line_100") &&
              !w.findChild<QAction*>("row+")->isEnabled() &&
              !w.findChild<QAction*>("paste")->isEnabled(),
          "preview copy only");
    QTest::keyClicks(v, "abc");
    QTest::keyClick(v, Qt::Key_V, Qt::ControlModifier);
    QTest::keyClick(v, Qt::Key_X, Qt::ControlModifier);
    QTest::keyClick(v, Qt::Key_B, Qt::ControlModifier);
    Run(w, "row+");
    for (auto key : {Qt::Key_Delete, Qt::Key_Backspace, Qt::Key_Return})
      QTest::keyClick(v, key);
    QInputMethodEvent ime;
    ime.setCommitString("edit");
    QApplication::sendEvent(v, &ime);
    Check(w.Document().revision == revision && !w.Document().Dirty() &&
              !w.Document().CanUndo() && w.Document().pos.b == 0,
          "preview rejects edits");
    source->setFocus();
    auto left = [&](QString label) {
      int pos = body.indexOf(label);
      Check(pos >= 0, "scroll target");
      auto block = source->document()->findBlock(pos);
      source->verticalScrollBar()->setValue(block.firstLineNumber());
      QApplication::processEvents();
    };
    left("## Раздел 05");
    Check(qAbs(v->TopSource() - body.indexOf("## Раздел 05")) < 12,
          "source to preview");
    v->ScrollToSource(body.indexOf("line_100"));
    QApplication::processEvents();
    Check(
        source->cursorForPosition({0, 0}).block().text().contains("line_100") &&
            w.Document().pos.b == 0 && w.focusWidget() == source,
        "listing to source");
    left("## Раздел 09");
    Check(qAbs(v->TopSource() - body.indexOf("## Раздел 09")) < 12,
          "page break anchor");
  }
  sync->trigger();
  v->ScrollToSource(body.indexOf("## Раздел 08"));
  auto c = source->textCursor();
  c.setPosition(body.indexOf("Начало раздела 02") + 2);
  source->setTextCursor(c);
  source->insertPlainText("xyz");
  Check(QTest::qWaitFor(
            [&] { return v->model.doc->toPlainText().contains("xyz"); }),
        "delayed preview");
  panes->setSizes({400, 600});
  QApplication::processEvents();
  action(1)->trigger();
  Check(qAbs(v->TopSource() - body.indexOf("## Раздел 08")) < 15,
        "independent anchor");
  sync->trigger();
  Check(v->TopSource() < body.indexOf("## Раздел 03"), "relink to source");
  action(2)->trigger();
  source->insertPlainText("j");
  action(0)->trigger();
  QTest::keyClick(v, Qt::Key_K);
  Check(w.Document().text.body.contains("xyzjk"),
        "fresh model on immediate exit");
  action(0)->trigger();
  v->setFocus();
  for (int i = 0; i < 3; ++i) Run(w, "undo");
  Check(source->toPlainText() == body && w.focusWidget() == source &&
            !w.Document().Dirty(),
        "shared undo");
  source->insertPlainText("late");
  QTimer::singleShot(0, &w, [] {
    auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
    Check(box && box->button(QMessageBox::Discard), "discard pending edit");
    box->button(QMessageBox::Discard)->click();
  });
  w.Start(path);
  Check(!v->model.doc->toPlainText().contains("line_100") &&
            source->toPlainText() == w.Document().text.body,
        "new file replaces preview");
  sync->trigger();
  panes->setSizes({350, 650});
  emit panes->splitterMoved(panes->sizes()[0], 1);
  w.close();
  Window restored;
  restored.show();
  restored.Start(path);
  Check(QTest::qWaitForWindowExposed(&restored) &&
            restored.findChild<Surface*>()->readOnly &&
            restored.findChild<Surface*>()->paged &&
            !restored.findChild<QAction*>("syncScroll")->isChecked() &&
            restored.findChild<QSplitter*>("editors")->sizes()[0] <
                restored.width() * .4,
        "restore layout ratio and synchronization");
  restored.findChild<QPlainTextEdit*>("source")->insertPlainText("pending");
  QTimer::singleShot(0, &restored, [] {
    auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
    Check(box && box->button(QMessageBox::Discard), "close pending edit");
    box->button(QMessageBox::Discard)->click();
  });
  Check(restored.close(), "close with pending preview");
  QSettings().remove("workspace");
  QSettings().setValue("workspace/layout", -99);
  Window fallback;
  Check(fallback.findChild<QAction*>("mode0")->isChecked() &&
            fallback.findChild<QAction*>("syncScroll")->isChecked() &&
            !fallback.findChild<QAction*>("syncScroll")->isEnabled(),
        "invalid settings fallback");
  QSettings().remove("workspace");
}
}  // namespace

static QTextCharFormat SourceFormat(QPlainTextEdit* source, int pos) {
  const auto block = source->document()->findBlock(pos);
  const int local = pos - block.position();
  for (auto range : block.layout()->formats())
    if (range.start <= local && local < range.start + range.length)
      return range.format;
  return {};
}

static void InlineWorkflow(QDir fixtures, QDir temp) {
  QSettings().clear();
  Window w;
  w.show();
  auto* source = w.findChild<QPlainTextEdit*>("source");
  auto path = temp.filePath("inline.md");
  auto load = [&](const QString& text) {
    Check(AtomicWrite(path, text.toUtf8()).isEmpty(), "inline setup");
    w.Start(path);
    QApplication::processEvents();
  };
  load("[sample](#x)");
  const auto ink = SourceFormat(source, 1).foreground();
  Check(ink.style() == Qt::SolidPattern, "source link foreground");
  const auto cases = QJsonDocument::fromJson(
      Read(fixtures.filePath("1.0.11/inline.json"))).array();
  for (QJsonValue item : cases) {
    const auto text = item["markdown"].toString();
    load(text);
    Run(w, "mode0");
    for (int mode : {0, 1, 2}) {
      if (mode) {
        w.findChild<QAction*>("mode" + QString::number(mode))->trigger();
        QApplication::processEvents();
      }
      for (QJsonValue probe : item["checks"].toArray()) {
        auto flags = probe["flags"].toArray();
        for (int p = probe["begin"].toInt(); p < probe["end"].toInt(); ++p) {
          const auto fmt = SourceFormat(source, p);
          if ((fmt.fontWeight() >= QFont::Bold) != flags.contains("b") ||
              fmt.fontItalic() != flags.contains("i") ||
              fmt.fontUnderline() != flags.contains("link") ||
              (fmt.foreground() == ink) !=
                  (flags.contains("link") || flags.contains("url")))
            qFatal("Wrong QTextLayout: %s at %d, mode %d",
                   qPrintable(item["id"].toString()), p, mode);
        }
      }
      Check(source->toPlainText() == text && !w.Document().Dirty() &&
                !w.Document().CanUndo() && !source->isReadOnly() &&
                (!mode || w.findChild<Surface*>()->readOnly),
            "inline styles preserve source and history");
      if (mode) Run(w, "mode0");
    }
  }
  load("*first\nsecond");
  source->moveCursor(QTextCursor::End);
  source->insertPlainText("*");
  auto italic = [&] { return SourceFormat(source, 1).fontItalic(); };
  Check(QTest::qWaitFor(italic), "update earlier line on close");
  Run(w, "undo");
  Check(QTest::qWaitFor([&] { return !italic(); }), "undo emphasis");
  Run(w, "redo");
  Check(QTest::qWaitFor(italic), "redo emphasis");
  Run(w, "undo");
  load("[one][id] and [id]");
  source->moveCursor(QTextCursor::End);
  source->insertPlainText("\n\n[id]: https://example.org");
  auto linked = [&] {
    return SourceFormat(source, 1).fontUnderline() &&
           SourceFormat(source, 15).fontUnderline();
  };
  Check(QTest::qWaitFor(linked), "reference definition updates earlier uses");
  Run(w, "undo");
  Check(QTest::qWaitFor([&] {
          return !SourceFormat(source, 1).fontUnderline() &&
                 !SourceFormat(source, 15).fontUnderline();
        }), "undo definition");
  Run(w, "redo");
  Check(QTest::qWaitFor(linked), "redo definition");
  Run(w, "undo");
  load("[**bold** and `code`](#id) **a $x*y*z$ b**");
  Check(!SourceFormat(source, 1).fontUnderline() &&
            SourceFormat(source, 3).fontUnderline() &&
            !SourceFormat(source, 15).fontUnderline() &&
            SourceFormat(source, 32).fontWeight() < QFont::Bold,
        "markers, code and formulas retain their own styling");
  source->selectAll();
  Run(w, "copy");
  Check(QApplication::clipboard()->text() == source->toPlainText(),
        "copy styled Markdown preserves markup");
}

int main(int argc, char** argv) {
  QApplication app(argc, argv);
  QTemporaryDir dir;
  Check(dir.isValid(), "temporary directory");
  qputenv("MARKPAD_PROFILE", dir.path().toUtf8());
  QSettings::setDefaultFormat(QSettings::IniFormat);
  QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.path());
  if (qEnvironmentVariableIsSet("MARKPAD_SOURCE_BENCH"))
    return SourceBenchmark(dir);
  {
    QSettings settings;
    Preferences prefs;
    prefs.Load();
    Check(prefs.style.page.pageSize().id() == QPageSize::A4, "default A4");
    for (bool letter : {false, true}) {
      settings.setValue("letter", letter);
      prefs.Load();
      Check(prefs.style.page.pageSize().id() ==
                    (letter ? QPageSize::Letter : QPageSize::A4) &&
                !settings.contains("paperSize"),
            "read legacy paper without rewriting profile");
    }
    for (QString key : {"A4", "A5", "B5", "Letter", "unknown"}) {
      settings.setValue("paperSize", key);
      prefs.Load();
      const auto expected = key == "unknown" ? QString("A4") : key;
      const auto page = prefs.style.page.pageSize();
      Check(key == "B5" ? page.id() == QPageSize::B5
                        : page.key() == expected,
            "paper priority");
      prefs.Store();
      Check(settings.value("paperSize") == expected, "persist paper");
    }
    settings.clear();
  }
  QDir fixtures(argv[1]);
  qInfo() << qVersion() << app.platformName();
  InlineWorkflow(fixtures, dir.path());
  QSettings().clear();
  for (QString id : {"bom", "multitable"}) {
    Preferences prefs;
    prefs.Load();
    prefs.formatOnSave = true;
    prefs.Store();
    const auto base = fixtures.filePath("1.0.11/tables/" + id);
    const auto original = Read(base + ".in.md");
    const auto path = dir.filePath(id + ".md");
    Check(AtomicWrite(path, original).isEmpty(), "R4 workflow setup");
    Window w;
    w.show();
    w.Start(path);
    auto* source = w.findChild<QPlainTextEdit*>("source");
    auto cursor = source->textCursor();
    cursor.movePosition(QTextCursor::End);
    cursor.setPosition(0, QTextCursor::KeepAnchor);
    source->setTextCursor(cursor);
    Run(w, "save");
    Check(Read(path) == Read(base + ".out.md") &&
              w.Document().pos.a > w.Document().pos.b,
          "R4 format on save with reverse selection");
    Run(w, "undo");
    Check(w.Document().text.Encode(w.Document().bom) == original &&
              w.Document().pos.a == w.Document().text.body.size() &&
              w.Document().pos.b == 0 && !w.Document().CanUndo(),
          "R4 undo restores bytes and selection");
  }
  QSettings().clear();
  WordWorkflow(fixtures.filePath("1.0.9"));
  AlertWorkflow(fixtures.filePath("1.0.8"), dir.path());
  SplitChecks(fixtures, dir.path());
  Release107(fixtures, dir.path());
  {
    Window w;
    w.show();
    w.Start(fixtures.filePath("1.0.6/diagnostics.md"));
    Check(QTest::qWaitForWindowExposed(&w), "diagnostics window");
    auto* source = w.findChild<QPlainTextEdit*>("source");
    auto* rows = w.findChild<QTreeWidget*>("diagnosticsList");
    auto run = [&](QString name) {
      Run(w, name);
      app.processEvents();
    };
    auto ready = [&](int count) {
      return QTest::qWaitFor(
          [&] {
            return rows->isEnabled() && rows->topLevelItemCount() == count;
          },
          5000);
    };
    Check(rows && !rows->isVisible(), "diagnostics initially hidden");
    const auto revision = w.Document().revision;
    const auto original = source->toPlainText();
    QTest::keyClick(source, Qt::Key_F8);
    Check(ready(4) && rows->isVisible(), "F8 shows diagnostics");
    w.findChild<QAction*>("mode1")->trigger();
    run("outline");
    run("find");
    Check(w.findChild<QTreeWidget*>("documentTree")->isVisible() &&
              rows->isVisible() && w.findChild<Surface*>()->readOnly,
          "outline, find and diagnostics coexist in MC");
    rows->setCurrentItem(rows->topLevelItem(1));
    QTest::keyClick(rows, Qt::Key_Return);
    Check(w.focusWidget() == source &&
              w.findChild<QAction*>("mode1")->isChecked(),
          "diagnostic in MC gives focus to source");
    run("outline");
    Run(w, "mode0");
    if (qEnvironmentVariableIsSet("MARKPAD_SHOTS"))
      w.grab().save(qEnvironmentVariable("MARKPAD_SHOTS") + "/diagnostics.png");
    for (auto mode : {"mode0", "mode1", "mode2"}) {
      run(mode);
      for (int repeat = 0; repeat < 2; ++repeat) {
        rows->setCurrentItem(rows->topLevelItem(1));
        rows->setFocus();
        QTest::keyClick(rows, Qt::Key_Return);
        app.processEvents();
        Check(
            source->isVisible() &&
                source->textCursor().selectedText() == "[описание][missing]" &&
                revision == w.Document().revision && !w.Document().Dirty(),
            "jump selects exact source without edit");
        Check(rows->topLevelItemCount() == 4 &&
                  w.findChild<QAction*>(mode)->isChecked(),
              "diagnostic keeps layout");
      }
    }
    source->insertPlainText("fixed");
    Check(!rows->isEnabled() && ready(3),
          "stale locations disabled during edits");
    run("undo");
    Check(ready(4) && source->toPlainText() == original,
          "diagnostics after undo");
    auto* item = rows->topLevelItem(2);
    QTest::mouseClick(rows->viewport(), Qt::LeftButton, Qt::NoModifier,
                      rows->visualItemRect(item).center());
    Check(source->textCursor().selectedText() == "лишняя ячейка",
          "click selects discarded table text");
    w.Start(fixtures.filePath("1.0.6/clean.md"));
    Check(ready(0), "new document clears previous diagnostics");
    const auto headings = dir.filePath("headings.md");
    const auto bytes = QByteArray::fromHex("efbbbf") +
                       QString("\r\n# 🌿 Название\r\n\r\nВторое\r\n===\r\n"
                               "### Подраздел\r\n").toUtf8();
    Check(AtomicWrite(headings, bytes).isEmpty(), "heading workflow setup");
    w.Start(headings);
    Check(ready(2) && rows->topLevelItem(0)->text(1) == "4:1" &&
              rows->topLevelItem(0)->text(3).contains("line 2") &&
              rows->topLevelItem(1)->text(1) == "6:1",
          "duplicate title and skipped level after BOM and CRLF");
    run("mode2");
    rows->setCurrentItem(rows->topLevelItem(0));
    QTest::keyClick(rows, Qt::Key_Return);
    Check(source->textCursor().selection().toPlainText() == "Второе\n===" &&
              w.findChild<Surface*>()->readOnly && !w.Document().Dirty() &&
              w.Document().text.Encode(w.Document().bom) == bytes,
          "F8 selects just the duplicate Setext title in MP");
    source->insertPlainText("Второе\n---");
    Check(!rows->isEnabled() && ready(0), "changing H1 to H2 fixes both issues");
    run("undo");
    Check(ready(2) && w.Document().text.Encode(w.Document().bom) == bytes,
          "undo restores both heading issues and original bytes");
    run("redo");
    Check(ready(0), "redo refreshes heading diagnostics");
    run("undo");
    Check(ready(2), "restore clean heading fixture");
    run("mode0");
    for (QString text : {"Intro\n\n# Title", "Intro\n\n## Section"}) {
      Check(AtomicWrite(headings, text.toUtf8()).isEmpty(), "title fixture");
      w.Start(headings);
      Check(ready(1), "one title warning");
      rows->itemActivated(rows->topLevelItem(0), 0);
      Check(source->textCursor().selectedText() ==
                    (text.contains("##") ? "Intro" : "# Title") &&
                !w.Document().Dirty() && !w.Document().CanUndo(),
            "jump to misplaced or missing title without editing");
    }
    Check(AtomicWrite(headings, "# Title\n### Section").isEmpty(),
          "heading jump fixture");
    w.Start(headings);
    Check(ready(1) && rows->topLevelItem(0)->text(3).contains("H2"),
          "suggest H2 after H1");
    source->setTextCursor(source->document()->find("###"));
    source->insertPlainText("##");
    Check(ready(0), "fix skipped level");
    run("undo");
    Check(ready(1), "undo restores heading jump");
    run("redo");
    Check(ready(0), "redo removes heading jump");
    run("undo");
    run("diagnostics");
    Check(!rows->isVisible(), "diagnostics hidden");
    QSettings().clear();
  }
  {
    Window w;
    w.show();
    w.Start(fixtures.filePath("1.0.5/cpp.md"));
    auto* editor = w.findChild<QPlainTextEdit*>("source");
    auto* surface = w.findChild<Surface*>();
    auto run = [&](QString name) {
      Run(w, name);
      app.processEvents();
    };
    auto original = editor->toPlainText();
    auto select = [&](int start, int length) {
      auto cursor = editor->textCursor();
      cursor.setPosition(start);
      cursor.setPosition(start + length, QTextCursor::KeepAnchor);
      editor->setTextCursor(cursor);
    };
    auto keyword = [&](QTextDocument* doc) {
      auto b = doc->find("return").block();
      for (const auto& r : b.layout()->formats())
        if (r.start == 0 && r.length >= 6) return r.format.foreground().color();
      return QColor();
    };
    app.processEvents();
    listing::Config classic;
    bool dark = editor->palette().color(QPalette::Base).lightness() < 128;
    auto ink = classic.Colors(false, dark)[listing::Keyword];
    Check(keyword(editor->document()) == ink, "source keyword");
    auto palette = editor->palette();
    for (bool night : {true, false}) {
      auto alternate = palette;
      alternate.setColor(QPalette::Base, night ? Qt::black : Qt::white);
      editor->setPalette(alternate);
      app.processEvents();
      Check(keyword(editor->document()) == classic.Colors(false, night)[listing::Keyword],
            "source follows background changes");
    }
    editor->setPalette(palette);
    app.processEvents();
    select(3, 3);
    editor->insertPlainText("unknown");
    app.processEvents();
    Check(keyword(editor->document()) != ink, "language change");
    run("undo");
    Check(keyword(editor->document()) == ink, "undo language");
    run("redo");
    run("undo");
    select(0, 0);
    editor->insertPlainText("`");
    app.processEvents();
    Check(keyword(editor->document()) == ink, "longer opening fence");
    run("undo");
    select(original.indexOf("return"), 6);
    for (auto mode : {"mode1", "mode2"}) {
      run(mode);
      Check(keyword(surface->model.doc.get()) ==
                classic.Colors(false, false)[listing::Keyword],
            "visual keyword");
      run("copy");
      Check(app.clipboard()->text() == "return", "copy token without format");
      surface->insert("break");
      Check(surface->model.doc->toPlainText().contains("break"),
            "visual code edit");
      run("undo");
      Check(keyword(surface->model.doc.get()) ==
                classic.Colors(false, false)[listing::Keyword],
            "visual undo restores keyword");
      run("mode0");
      select(original.indexOf("return"), 6);
    }
    const auto languages = listing::Config::Folder() + "/languages";
    const auto overridePath = languages + "/cpp.json";
    auto rules = Read(":/modules/highlights/languages/cpp.json");
    rules.replace("\"return\"", "\"other\"").replace("\"bool\"", "\"return\"");
    Check(QDir().mkpath(languages) && AtomicWrite(overridePath, rules).isEmpty(),
          "override C++ rules without changing aliases");
    for (bool accept : {false, true}) {
      const auto revision = w.Document().revision;
      QTimer::singleShot(0, &w, [&] {
        auto* dlg = app.activeModalWidget();
        dlg->findChild<QPushButton*>("reloadStyles")->click();
        auto* box = dlg->findChild<QComboBox*>("highlightStyle");
        box->setCurrentIndex(box->findData("ink"));
        auto* paper = dlg->findChild<QComboBox*>("paperSize");
        paper->setCurrentIndex(paper->findData("B5"));
        dlg->findChild<QComboBox*>("highlightOutput")->setCurrentIndex(1);
        dlg->findChild<QDialogButtonBox*>()
            ->button(accept ? QDialogButtonBox::Ok : QDialogButtonBox::Cancel)
            ->click();
      });
      run("settings");
      Preferences restored;
      restored.Load();
      Check(restored.style.page.pageSize().id() ==
                (accept ? QPageSize::B5 : QPageSize::A4),
            "ISO B5 respects OK and Cancel");
      Check(keyword(editor->document()) ==
                (accept ? restored.style.highlights.Colors(false, dark)[listing::Type]
                        : ink),
            "grammar reload respects OK and Cancel");
      Check(restored.style.highlights.id == (accept ? "ink" : "classic") &&
                restored.style.highlights.mono == accept &&
                editor->toPlainText() == original &&
                editor->textCursor().selectedText() == "return" &&
                !w.findChild<QAction*>("undo")->isEnabled() &&
                revision == w.Document().revision && !w.Document().Dirty(),
            "highlight settings preserve selection and history");
    }
    Check(QFile::remove(overridePath), "remove grammar override");
    QSettings().clear();
  }
  {
    Window w;
    w.show();
    w.activateWindow();
    app.processEvents();
    auto* source = w.findChild<QPlainTextEdit*>("source");
    auto* query = w.findChild<QLineEdit*>("findText");
    auto* replacement = w.findChild<QLineEdit*>("replaceText");
    auto* count = w.findChild<QLabel*>("matchCount");
    auto action = [&](QString name) { Run(w, name); };
    const QString original = "Кот 🐈 кот [кот](кот.md)";
    source->insertPlainText(original);
    source->moveCursor(QTextCursor::Start);
    QTest::keyClick(source, Qt::Key_F, Qt::ControlModifier);
    query->setText("кот");
    Check(query->isVisible() && count->text() == "1/4" &&
              source->textCursor().selectedText() == "Кот",
          "find includes hidden URL");
    QTest::keyClick(query, Qt::Key_Return, Qt::ShiftModifier);
    Check(count->text() == "4/4", "previous wraps to last");
    QTest::keyClick(query, Qt::Key_Return);
    Check(count->text() == "1/4", "next wraps to first");
    w.findChild<QCheckBox*>("matchCase")->click();
    Check(count->text() == "1/3", "match case updates results");
    QTest::keyClick(query, Qt::Key_Escape);
    Check(!query->isVisible(), "escape closes find");
    QTest::keyClick(source, Qt::Key_F3);
    Check(source->textCursor().selectionStart() == original.indexOf("[") + 1,
          "F3 repeats closed search");
    QTest::keyClick(source, Qt::Key_H, Qt::ControlModifier);
    Check(replacement->isVisible() && query->text() == "кот",
          "replace uses selected source");
    QTest::keyClicks(replacement, "tmp");
    QTest::keyClick(replacement, Qt::Key_Z, Qt::ControlModifier);
    Check(replacement->text().isEmpty() && source->toPlainText() == original,
          "undo in replacement field leaves document intact");
    source->moveCursor(QTextCursor::Start);
    source->insertPlainText("!");
    auto* one = w.findChild<QPushButton*>("replaceOne");
    one->click();
    Check(source->toPlainText() == "!" + original &&
              source->textCursor().selectedText() == "кот",
          "stale match requires reselection");
    one->click();
    Check(source->toPlainText() == "!Кот 🐈  [кот](кот.md)",
          "empty replacement deletes one match");
    replacement->setText("котик");
    w.findChild<QPushButton*>("replaceAll")->click();
    Check(source->toPlainText() == "!Кот 🐈  [котик](котик.md)",
          "replace all processes a single snapshot");
    action("mode1");
    action("undo");
    action("mode0");
    Check(source->toPlainText() == "!Кот 🐈  [кот](кот.md)" && !query->isVisible(),
          "undo replace all across modes");
    action("replace");
    query->setText("кот");
    replacement->setText("кот");
    w.findChild<QPushButton*>("replaceAll")->click();
    Check(w.findChild<QAction*>("redo")->isEnabled(),
          "identical replacement preserves redo");
    action("redo");
    Check(source->toPlainText() == "!Кот 🐈  [котик](котик.md)",
          "redo replace all");
    auto answer = [&](QMessageBox::StandardButton button) {
      QTimer::singleShot(0, &w, [&, button] {
        auto* box = qobject_cast<QMessageBox*>(app.activeModalWidget());
        Check(box && box->button(button), "expected confirmation");
        box->button(button)->click();
      });
    };
    action("mode2");
    answer(QMessageBox::No);
    action("find");
    Check(!source->isVisible() && !query->isVisible(),
          "decline source search without changing mode");
    answer(QMessageBox::Yes);
    action("replace");
    Check(source->isVisible() && replacement->isVisible(),
          "accept source search from page view");
    query->setText("absent");
    Check(count->text() == "0/0" && !one->isEnabled(),
          "disable replacement without matches");
    answer(QMessageBox::Discard);
    action("new");
    Check(!query->isVisible() && query->text().isEmpty() &&
              replacement->text().isEmpty(),
          "new document clears search and replacement");
  }
  {
    Window window;
    auto* recent = window.findChild<QMenu*>("recent");
    Check(recent && !recent->isEnabled(), "empty recent menu");
    for (int i = 0; i < 6; ++i) {
      auto path = dir.filePath(QString("a&b%1.md").arg(i));
      Check(AtomicWrite(path, QByteArray::number(i)).isEmpty(), "write recent file");
      window.Start(path);
    }
    auto items = recent->actions();
    Check(recent->isEnabled() && items.size() == 5 &&
              items.first()->data() == dir.filePath("a&b5.md") &&
              items.last()->data() == dir.filePath("a&b1.md"),
          "five latest files in reverse order");
    items.last()->trigger();
    auto* source = window.findChild<QPlainTextEdit*>("source");
    Check(source->toPlainText() == "1" &&
              items.first()->data() == dir.filePath("a&b1.md") &&
              items.last()->data() == dir.filePath("a&b2.md"),
          "recent reopens and moves an existing entry to the top");
    source->insertPlainText("edited");
    const auto draft = source->toPlainText();
    QTimer::singleShot(0, &window, [&] {
      auto* box = qobject_cast<QMessageBox*>(app.activeModalWidget());
      Check(box != nullptr, "recent prompts for unsaved changes");
      box->button(QMessageBox::Cancel)->click();
    });
    items.last()->trigger();
    window.findChild<QAction*>("guide")->trigger();
    auto* guide = window.findChild<QTextBrowser*>();
    Check(guide && guide->isWindow() && guide->isVisible() && guide->isReadOnly() &&
              guide->toPlainText().startsWith("Quick start") &&
              guide->toPlainText().contains("Save and export") &&
              guide->document()->resource(QTextDocument::ImageResource,
                                          QUrl("formula-styles.png")).isValid(),
          "separate Quick Guide renders Markdown and its illustration");
    guide->close();
    Check(source->toPlainText() == draft, "cancel and guide preserve edits");
  }
  {
    Window window;
    auto* recent = window.findChild<QMenu*>("recent");
    Check(recent->actions().first()->data() == dir.filePath("a&b1.md"),
          "recent order persists after cancellation and opening guide");
    QSettings().clear();
  }
  {
    Preferences saved, loaded;
    saved.style.codeBorder = saved.style.codeBackground = true;
    saved.style.codeBorderColor = QColor("#124578");
    saved.style.codePadding = 13;
    saved.Store();
    loaded.Load();
    Check(loaded.style.codeBorder && loaded.style.codeBackground &&
              loaded.style.codeBorderColor == saved.style.codeBorderColor &&
              loaded.style.codePadding == 13,
          "persist code block appearance");
    QSettings().clear();
  }
  for (bool paged : {false, true}) {
    Surface view;
    view.resize(800, 400);
    view.paged = paged;
    Input input{"```\nabc\ndef\n```\n\n`inline`\n\n    indented", {}, {}, {}};
    input.width = paged ? 0 : 500;
    view.Set(Render(input), {});
    Check(view.model.codeBlocks.size() == 2, "block code only, including indented");
    auto rect = [](const Rendered& model, QTextBlock block) {
      return model.doc->documentLayout()->blockBoundingRect(block);
    };
    input.style.codePadding = 0;
    auto plain = Render(input);
    auto padded = rect(view.model, view.model.doc->begin());
    auto original = rect(plain, plain.doc->begin());
    Check(view.model.doc->begin().layout()->lineAt(0).x() == 8 &&
              padded.top() == original.top() + 8 &&
              padded.width() == original.width() - 16 &&
              rect(view.model, view.model.codeBlocks.first().last).top() ==
                  rect(plain, plain.codeBlocks.first().last).top() + 8,
          "8 pt code padding without extra space between lines");
    auto& style = view.prefs.style;
    style.codeBorderColor = Qt::magenta;
    for (bool dark : {false, true}) {
      QPalette palette;
      palette.setColor(QPalette::Base, dark ? Qt::black : Qt::white);
      view.setPalette(palette);
      for (bool border : {false, true}) {
        for (bool background : {false, true}) {
          style.codeBorder = border;
          style.codeBackground = background;
          const auto image = view.viewport()->grab().toImage();
          auto center = view.Caret().center() + QPointF(100, 0);
          auto pixel = (center * image.devicePixelRatio()).toPoint();
          const int gray = background ? (dark ? 20 : 235) : 255;
          Check(image.pixelColor(pixel) == QColor(gray, gray, gray),
                "code fill follows palette and toggle");
          if (background && dark) {
            const auto caret = view.Caret();
            auto text = image.copy(QRectF(caret.topLeft() * image.devicePixelRatio(),
                                         QSizeF(36, caret.height()) *
                                             image.devicePixelRatio()).toAlignedRect());
            bool lightText = false;
            for (int y = 0; y < text.height(); ++y)
              for (int x = 0; x < text.width(); ++x)
                lightText |= text.pixelColor(x, y).green() > 128;
            Check(lightText, "light code text on inverted fill");
          }
          int edges = 0;
          for (int y = 0; y < image.height(); ++y)
            if (image.pixelColor(pixel.x(), y) == Qt::magenta &&
                (!y || image.pixelColor(pixel.x(), y - 1) != Qt::magenta))
              ++edges;
          Check(edges == (border ? 4 : 0), "one colored border per block");
        }
      }
    }
  }
  {
    Window window;
    const auto previous = app.applicationVersion();
    app.setApplicationVersion("9.8.7");
    QTimer::singleShot(0, &window, [&] {
      auto* box = qobject_cast<QMessageBox*>(app.activeModalWidget());
      Check(box && box->text().contains("Markpad " + app.applicationVersion()),
            "V105-09 About uses the running application version");
      box->accept();
    });
    window.findChild<QAction*>("about")->trigger();
    app.setApplicationVersion(previous);
  }
  for (QString variant : {"lf.md", "crlf-bom.md"}) {
    auto original = fixtures.filePath("preserve-" + variant);
    auto path = dir.filePath(variant);
    Check(QFile::copy(original, path), "disposable document");
    Window window;
    window.show();
    window.Start(path);
    Check(QTest::qWaitForWindowExposed(&window), "window exposed");
    auto* source = window.findChild<QPlainTextEdit*>("source");
    auto* surface = window.findChild<Surface*>();
    Check(source && surface, "editor views");
    auto run = [&](QString id) {
      auto* action = window.findChild<QAction*>(id);
      Check(action && action->isEnabled(), qPrintable(id));
      Run(window, id);
      app.processEvents();
    };
    for (auto mode : {"mode1", "mode2"}) {
      run(mode);
      if (qEnvironmentVariableIsSet("MARKPAD_SHOTS"))
        window.grab().save(qEnvironmentVariable("MARKPAD_SHOTS") + "/" + mode +
                           ".png");
      auto c = surface->model.doc->find("MARKER");
      Check(!c.isNull(), "find formatted text");
      surface->cursor = c;
      surface->moved();
      QTest::keyClicks(surface, "REVISED");
      run("save");
      Check(Read(path) == Read(fixtures.filePath("expected-" + variant)),
            "V01 exact edit");
      run("mode0");
      for (int i = 0; i < 7; ++i) run("undo");
      run("save");
      Check(Read(path) == Read(original), "V03 exact undo");
    }
    auto c = source->document()->find("MARKER");
    source->setTextCursor(c);
    QTest::keyClicks(source, "CHANGE");
    run("mode2");
    Check(surface->model.doc->toPlainText().contains("CHANGE"),
          "V02 source to pages");
    run("mode0");
    Check(source->toPlainText().contains("**CHANGE**"), "V01 switch");
    QTest::keyClick(source, Qt::Key_Z, Qt::ControlModifier);
    Check(source->toPlainText().contains("**CHANG**"), "V03 shortcut");
    QTest::keySequence(source, window.findChild<QAction*>("redo")->shortcut());
    Check(source->toPlainText().contains("**CHANGE**"), "V03 shortcut redo");
    run("mode2");
    QTest::keyClick(surface, Qt::Key_Z, Qt::ControlModifier);
    Check(surface->model.doc->toPlainText().contains("CHANG") &&
              !surface->model.doc->toPlainText().contains("CHANGE"),
          "V03 visual shortcut");
    run("mode0");
    if (qEnvironmentVariableIsSet("MARKPAD_SHOTS"))
      window.grab().save(qEnvironmentVariable("MARKPAD_SHOTS") + "/source.png");
  }
  {
    QString path = dir.filePath("boundaries.md");
    QString text =
        "|a|b|\n|---|---|\n|c|d|\n\n**abcdef**\n\n<https://"
        "example.org>\n\n> |a|b|\n> |---|---|\n> "
        "|c|d|\n\n<https://[::1]/>\n\n```text\n- example\n```\n\n2147483647. "
        "text";
    Check(AtomicWrite(path, text.toUtf8()).isEmpty(), "boundary fixture");
    Window w;
    w.show();
    w.Start(path);
    auto* source = w.findChild<QPlainTextEdit*>("source");
    auto* surface = w.findChild<Surface*>();
    auto at = [&](int position) {
      auto c = source->textCursor();
      c.setPosition(position);
      source->setTextCursor(c);
    };
    auto run = [&](QString id) { Run(w, id); };
    auto* bold = w.findChild<QAction*>("bold");
    auto* toolbar = w.findChild<QToolBar*>();
    auto* button = toolbar->widgetForAction(bold);
    Check(button && button->accessibleName() == bold->text() &&
              button->toolTip().contains(bold->text()) &&
              !bold->icon().isNull(),
          "V11 toolbar label and tooltip");
    Check(QTest::qWaitForWindowExposed(&w), "V11 toolbar exposed");
    auto center = button->rect().center();
    QHelpEvent tip(QEvent::ToolTip, center, button->mapToGlobal(center));
    QApplication::sendEvent(button, &tip);
    Check(QToolTip::text().contains(bold->text()) &&
              QToolTip::text().contains(
                  bold->shortcut().toString(QKeySequence::NativeText)),
          "V11 visible command tooltip");
    QToolTip::hideText();
    auto originalSize = w.size();
    w.resize(520, 500);
    app.processEvents();
    auto* overflow = toolbar->findChild<QToolButton*>("qt_toolbar_ext_button");
    Check(overflow && overflow->isVisible() &&
              w.findChild<QAction*>("break")->isEnabled(),
          "V11 narrow toolbar overflow");
    if (qEnvironmentVariableIsSet("MARKPAD_SHOTS"))
      w.grab().save(qEnvironmentVariable("MARKPAD_SHOTS") + "/narrow.png");
    w.resize(originalSize);
    app.processEvents();
    bool conflict = false;
    QTimer::singleShot(0, &w, [&] {
      auto* dlg = qobject_cast<QDialog*>(app.activeModalWidget());
      Check(dlg != nullptr, "V12 settings");
      auto* field = dlg->findChild<QKeySequenceEdit*>("shortcut-bold");
      Check(field != nullptr, "V12 shortcut field");
      field->setKeySequence(QKeySequence::SelectAll);
      QTimer::singleShot(0, dlg, [&] {
        auto* message = qobject_cast<QMessageBox*>(app.activeModalWidget());
        if (message) {
          conflict = message->text().contains("reserved");
          message->accept();
        }
      });
      dlg->findChild<QDialogButtonBox*>()
          ->button(QDialogButtonBox::Ok)
          ->click();
      dlg->reject();
    });
    run("settings");
    Check(conflict && bold->shortcut() == QKeySequence("Ctrl+B"),
          "R-13 reject Select All conflict");
    QTest::keyClick(source, Qt::Key_A, Qt::ControlModifier);
    Check(source->textCursor().selectionEnd() == text.size() &&
              source->textCursor().selectionStart() == 0,
          "R-13 Select All works");
    int code_end = text.indexOf("- example") + 9;
    for (auto mode : {"mode1", "mode2"}) {
      at(code_end);
      run(mode);
      QTest::keyClick(surface, Qt::Key_Return);
      run("mode0");
      auto expected = text;
      expected.insert(code_end, '\n');
      Check(source->toPlainText() == expected, "R-14 newline inside code");
      run("undo");
    }
    auto reject = [&](QString id) {
      bool seen = false;
      QTimer::singleShot(0, &w, [&] {
        auto* dialog = qobject_cast<QMessageBox*>(app.activeModalWidget());
        if (dialog) {
          seen = true;
          dialog->accept();
        }
      });
      run(id);
      Check(seen && source->toPlainText() == text, qPrintable(id));
    };
    at(text.indexOf("\n\n") + 1);
    reject("row-");
    at(text.indexOf("def"));
    reject("break");
    at(text.lastIndexOf("c|d"));
    reject("col+");
    QTimer answers;
    int field = 0;
    QObject::connect(&answers, &QTimer::timeout, &w, [&] {
      if (auto* d = qobject_cast<QInputDialog*>(app.activeModalWidget())) {
        d->setTextValue(field++ == 0 ? "Example" : "https://example.net");
        d->accept();
      }
    });
    for (auto needle : {"example", "::1"}) {
      at(text.indexOf(needle));
      run("mode1");
      field = 0;
      answers.start(10);
      run("link");
      answers.stop();
      Check(field == 2 && surface->isVisible(), "R-07 visual autolink");
      run("mode0");
      Check(source->toPlainText().contains("[Example](https://example.net)"),
            "R-07 link destination");
      run("undo");
      Check(source->toPlainText() == text, "R-07 undo");
    }
    at(text.size());
    run("mode2");
    QTest::keyClick(surface, Qt::Key_Return);
    run("mode0");
    Check(source->toPlainText() == text + "\n\n",
          "R-04 long number is ordinary text");
  }
  {
    QSettings profile;
    profile.setValue("shortcuts/bold", "Ctrl+A");
    profile.setValue("shortcuts/italic", "Ctrl+B");
    profile.sync();
    Window w;
    w.show();
    auto* bold = w.findChild<QAction*>("bold");
    auto* italic = w.findChild<QAction*>("italic");
    Check(bold->shortcut().isEmpty() &&
              italic->shortcut() == QKeySequence("Ctrl+B") &&
              w.statusBar()->currentMessage().contains(bold->text()),
          "R-15 legacy profile recovery");
    auto* source = w.findChild<QPlainTextEdit*>("source");
    QTest::keyClicks(source, "Word");
    QTest::keyClick(source, Qt::Key_A, Qt::ControlModifier);
    QTest::keyClick(source, Qt::Key_B, Qt::ControlModifier);
    Check(source->toPlainText() == "*Word*",
          "R-15 explicit binding has one owner");
    profile.remove("shortcuts");
    profile.sync();
  }
  for (auto mode : {"mode1", "mode2"}) {
    auto path = dir.filePath("fence.md");
    const QString text = "```cpp\n``\nnext\n```\n";
    Check(AtomicWrite(path, text.toUtf8()).isEmpty(), "R-08 fence fixture");
    Window w;
    w.show();
    w.Start(path);
    auto* source = w.findChild<QPlainTextEdit*>("source");
    auto* surface = w.findChild<Surface*>();
    auto cursor = source->textCursor();
    cursor.setPosition(text.indexOf("\nnext"));
    source->setTextCursor(cursor);
    Run(w, mode);
    bool warned = false;
    QTimer::singleShot(0, &w, [&] {
      if (auto* box = qobject_cast<QMessageBox*>(app.activeModalWidget())) {
        warned = box->text().contains("delimiter");
        box->done(QMessageBox::No);
      }
    });
    QInputMethodEvent input;
    input.setCommitString("`");
    QApplication::sendEvent(surface, &input);
    Run(w, "mode0");
    Check(warned && source->toPlainText() == text &&
              !w.findChild<QAction*>("undo")->isEnabled(),
          "R-08 blocked closing delimiter creates no edit");
    Run(w, mode);
    QInputMethodEvent allowed;
    allowed.setCommitString("\n    ```");
    QApplication::sendEvent(surface, &allowed);
    Run(w, "mode0");
    QString expected = text;
    expected.insert(text.indexOf("\nnext"), "\n    ```");
    Check(source->toPlainText() == expected,
          "R-16 indented delimiter stays literal");
    w.findChild<QAction*>("undo")->trigger();
    Check(source->toPlainText() == text, "R-16 undo indented literal");
    const QString nested = "- ~~~\n  abc\n  ~~~";
    Check(AtomicWrite(path, nested.toUtf8()).isEmpty(), "R-17 nested fixture");
    w.Start(path);
    cursor = source->textCursor();
    cursor.setPosition(nested.indexOf('\n') + 1);
    source->setTextCursor(cursor);
    Run(w, mode);
    warned = false;
    QTimer::singleShot(0, &w, [&] {
      if (auto* box = qobject_cast<QMessageBox*>(app.activeModalWidget())) {
        warned = box->text().contains("delimiter");
        box->done(QMessageBox::No);
      }
    });
    QInputMethodEvent close;
    close.setCommitString("    ~~~\n");
    QApplication::sendEvent(surface, &close);
    Run(w, "mode0");
    Check(warned && source->toPlainText() == nested &&
              !w.findChild<QAction*>("undo")->isEnabled(),
          "R-17 preserve list code on unsafe insertion");
  }
  {
    const auto path = dir.filePath("layout.md");
    const QString original = "Sample\n\n$$\n~~~\n$$\n\n~~~\nabc\n~~~";
    Check(AtomicWrite(path, original.toUtf8()).isEmpty(), "R-18 fixture");
    Window w;
    w.show();
    w.Start(path);
    Check(QTest::qWaitForWindowExposed(&w), "V11 layout window");
    auto* source = w.findChild<QPlainTextEdit*>("source");
    auto* surface = w.findChild<Surface*>();
    auto run = [&](QString id) {
      Run(w, id);
      app.processEvents();
    };
    for (auto mode : {"mode1", "mode2"}) {
      source->moveCursor(QTextCursor::Start);
      run(mode);
      for (auto zoom : {"zoom75", "reset", "zoom150"}) {
        run(zoom);
        auto caret = surface->Caret();
        auto point = caret.center();
        Check(surface->Hit(point) == 0, "V11 hit first letter after padding");
        auto image = surface->viewport()->grab().toImage();
        double dpr = image.devicePixelRatio();
        double left = caret.left();
        if (surface->paged)
          left -= surface->prefs.style.page.paintRectPoints().left() *
                  surface->zoom;
        int y = qRound(point.y() * dpr);
        Check(image.pixelColor(qRound((left - 6) * dpr), y) ==
                      QColor(Qt::white) &&
                  image.pixelColor(qRound((left - 11) * dpr), y) !=
                      QColor(Qt::white),
              "V11 white inset stays 8 logical pixels");
      }
      auto c = surface->model.doc->find("abc");
      Check(!c.isNull(), "R-18 visible code after formula");
      c.setPosition(c.selectionStart() + 1);
      surface->cursor = c;
      surface->moved();
      QTest::keyClick(surface, Qt::Key_Z);
      run("mode0");
      auto expected = original;
      expected.replace("abc", "azbc");
      Check(source->toPlainText() == expected,
            "R-18 edit after malformed formula");
      run("undo");
      Check(source->toPlainText() == original, "R-18 exact undo");
    }
  }
  {
    Input in;
    in.source = "First\n\n<!-- pagebreak -->\n\nSecond";
    in.style.page = QPageLayout(QPageSize(QPageSize::A7), QPageLayout::Portrait,
                                {}, QPageLayout::Point);
    Surface view;
    view.resize(620, 450);
    view.paged = true;
    view.prefs.style = in.style;
    view.moved = [] {};
    view.Set(Render(in), {});
    view.show();
    Check(
        QTest::qWaitForWindowExposed(&view) && view.model.doc->pageCount() == 2,
        "R-19 two sheets with zero margins");
    for (double scale : {1., 4. / 3., 2.}) {
      view.zoom = scale;
      view.ResizeScroll();
      view.verticalScrollBar()->setValue(0);
      auto size = view.model.doc->pageSize() * scale;
      auto first = view.model.doc->find("First");
      auto second = view.model.doc->find("Second");
      view.cursor.setPosition(first.selectionStart());
      auto origin = view.Caret().topLeft();
      auto image = view.viewport()->grab().toImage();
      auto white = [&](QPointF p) {
        return image.pixelColor((p * image.devicePixelRatio()).toPoint()) ==
               Qt::white;
      };
      for (auto delta : {6., 11.}) {
        bool inside = delta < 8;
        Check(white(origin + QPointF(-delta, 12)) == inside &&
                  white(origin + QPointF(size.width() + delta, 12)) == inside &&
                  white(origin + QPointF(12, -delta)) == inside,
              "V11 top and side padding");
      }
      view.verticalScrollBar()->setValue(view.verticalScrollBar()->maximum() /
                                         2);
      app.processEvents();
      origin = view.Caret().topLeft();
      QPointF bottom = origin + QPointF(5, size.height());
      image = view.viewport()->grab().toImage();
      Check(white(bottom + QPointF(0, 6)) && !white(bottom + QPointF(0, 11)),
            "V11 bottom padding");
      QTest::mouseClick(view.viewport(), Qt::LeftButton, Qt::NoModifier,
                        (bottom + QPointF(0, 4)).toPoint());
      Check(view.cursor.block() == first.block(),
            "R-19 lower padding stays on first page");
      view.verticalScrollBar()->setValue(view.verticalScrollBar()->maximum() /
                                         2);
      view.cursor.setPosition(second.selectionStart());
      auto upper = view.Caret().topLeft() + QPointF(4, -4);
      view.cursor.setPosition(first.selectionStart());
      QTest::mouseClick(view.viewport(), Qt::LeftButton, Qt::NoModifier,
                        upper.toPoint());
      Check(view.cursor.block() == second.block(),
            "R-19 upper padding stays on second page");
    }
  }
  {
    const auto path = dir.filePath("math-style.md");
    const QByteArray original = "\xef\xbb\xbf$x_1$\r\n$$x_1$$\r\n";
    Check(AtomicWrite(path, original).isEmpty(), "V105-03 BOM fixture");
    QSettings profile;
    profile.setValue("formulaFontStyle", "unknown");
    profile.sync();
    Preferences old;
    old.Load();
    Check(old.style.formulaFont == FormulaFont::Normal, "V105-03 fallback");
    Window w;
    w.show();
    w.Start(path);
    Run(w, "mode2");
    auto* view = w.findChild<Surface*>();
    view->Select({0, 5});
    view->moved();
    auto selected = view->Selected();
    for (int i : {1, 2, 3, -1, 0}) {
      QTimer::singleShot(0, &w, [&] {
        auto* dlg = qobject_cast<QDialog*>(app.activeModalWidget());
        auto* combo = dlg->findChild<QComboBox*>("formulaFontStyle");
        Check(combo && combo->count() == 4, "V105-03 choices");
        combo->setCurrentIndex(qMax(0, i));
        dlg->findChild<QDialogButtonBox*>()
            ->button(i < 0 ? QDialogButtonBox::Cancel : QDialogButtonBox::Ok)
            ->click();
      });
      w.findChild<QAction*>("settings")->trigger();
      Preferences loaded;
      loaded.Load();
      Check(int(loaded.style.formulaFont) == (i < 0 ? 3 : i) &&
                view->Selected().a == selected.a &&
                view->Selected().b == selected.b &&
                !w.findChild<QAction*>("undo")->isEnabled(),
            "V105-03 persisted style, selection, cancel");
    }
    w.findChild<QAction*>("save")->trigger();
    Check(Read(path) == original, "V105-03 unchanged file");
  }
  for (auto mode : {"mode1", "mode2"}) {
    const QString text =
        "Start $x_1^2$ then $x_1^2$.\n\n$$\n\\frac{1}{2}\n$$\n\nInvalid "
        "$a^$.\n  $$  x_1  $$ ";
    const auto path = dir.filePath("equations.md");
    Check(AtomicWrite(path, text.toUtf8()).isEmpty(), "V06 equation fixture");
    Window w;
    w.show();
    w.Start(path);
    Check(QTest::qWaitForWindowExposed(&w), "V06 window exposed");
    auto* source = w.findChild<QPlainTextEdit*>("source");
    auto* surface = w.findChild<Surface*>();
    auto run = [&](QString id) {
      Run(w, id);
      app.processEvents();
    };
    run(mode);
    auto click = [&](int index, double fraction, bool cancel,
                     bool multiline = false) {
      const auto formula = surface->model.formulas.at(index);
      auto left = surface->model.ToView(formula.source.a);
      auto right = surface->model.ToView(formula.source.b);
      surface->cursor.setPosition(left);
      surface->Reveal();
      auto point = surface->Caret().center();
      surface->cursor.setPosition(right);
      point.rx() += (surface->Caret().center().x() - point.x()) * fraction;
      bool opened = false;
      QTimer::singleShot(0, &w, [&] {
        auto* dialog = qobject_cast<QDialog*>(app.activeModalWidget());
        Check(dialog && dialog->windowTitle().contains("LaTeX"),
              "V06 LaTeX dialog");
        auto* edit = dialog->findChild<QPlainTextEdit*>();
        Check(edit &&
                  edit->toPlainText() ==
                      text.mid(formula.body.a, formula.body.b - formula.body.a),
              "V06 exact formula source");
        opened = true;
        edit->selectAll();
        edit->insertPlainText(multiline ? "x_2\n+y" : "\\sqrt{x+1}");
        if (qEnvironmentVariableIsSet("MARKPAD_SHOTS") && index == 2)
          dialog->grab().save(qEnvironmentVariable("MARKPAD_SHOTS") +
                              "/formula.png");
        if (cancel)
          QTest::keyClick(edit, Qt::Key_Escape);
        else if (multiline)
          dialog->findChild<QDialogButtonBox*>()
              ->button(QDialogButtonBox::Apply)
              ->click();
        else
          dialog->close();
      });
      QTest::mouseDClick(surface->viewport(), Qt::LeftButton, Qt::NoModifier,
                         point.toPoint());
      Check(opened, "V06 double-click formula");
      QString expected = text;
      if (!cancel) {
        if (multiline)
          expected.replace("  $$  x_1  $$ ", "  $$\n  x_2\n+y  \n  $$ ");
        else
          expected.replace(formula.body.a, formula.body.b - formula.body.a,
                           "\\sqrt{x+1}");
        Check(surface->model.formulas.at(index).error.isEmpty(),
              "V06 refreshed formula");
      }
      run("mode0");
      Check(source->toPlainText() == expected,
            "V06 update only selected expression");
      if (!cancel) run("undo");
      if (multiline) {
        run("redo");
        Check(source->toPlainText() == expected, "V105-05 redo conversion");
        run("undo");
      }
      Check(source->toPlainText() == text &&
                !w.findChild<QAction*>("undo")->isEnabled(),
            "V06 single undo or cancel");
      run(mode);
    };
    click(1, .8, false);
    click(0, .2, true);
    click(2, .75, false);
    click(3, .5, false);
    click(4, .5, false);
    click(4, .5, false, true);
    auto last = surface->model.formulas.last().source;
    surface->Select({last.a, last.a});
    surface->moved();
    bool previewChecked = false;
    QTimer::singleShot(0, &w, [&] {
      auto* dlg = qobject_cast<QDialog*>(app.activeModalWidget());
      Check(dlg && dlg->windowTitle().contains("Display"),
            "V105-05 Enter opens block");
      auto* field = dlg->findChild<QPlainTextEdit*>();
      const QString sum = "\\sum_{i=1}^{n}a_i";
      field->setPlainText(sum);
      auto expected = Math(sum, true, surface->prefs.style.formulaFont);
      for (auto* label : dlg->findChildren<QLabel*>()) {
        if (label->pixmap().isNull()) continue;
        previewChecked =
            label->pixmap().toImage().convertToFormat(
                QImage::Format_ARGB32_Premultiplied) ==
            expected.image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
      }
      dlg->findChild<QDialogButtonBox*>()
          ->button(QDialogButtonBox::Cancel)
          ->click();
    });
    QTest::keyClick(surface, Qt::Key_Return);
    Check(previewChecked && !w.findChild<QAction*>("undo")->isEnabled(),
          "V105-05 block preview and cancel");
    surface->Select(last);
    surface->moved();
    run("copy");
    Check(app.clipboard()->text() == text.mid(last.a),
          "V105-05 exact compact copy");
    run("mode0");
    source->moveCursor(QTextCursor::Start);
    QTimer::singleShot(0, &w, [&] {
      auto* dlg = qobject_cast<QDialog*>(app.activeModalWidget());
      Check(dlg && dlg->windowTitle().contains("Inline"), "V105-05 Ctrl+M");
      auto* field = dlg->findChild<QPlainTextEdit*>();
      auto* apply =
          dlg->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Apply);
      field->setPlainText("x\ny");
      Check(!apply->isEnabled(), "V105-05 inline newline rejected");
      field->setPlainText("x");
      dlg->close();
    });
    QTest::keyClick(source, Qt::Key_M, Qt::ControlModifier);
    Check(source->toPlainText() == text, "V105-05 new formula discarded");
    source->moveCursor(QTextCursor::End);
    source->insertPlainText("\n");
    run("paste");
    run("save");
    Window reopened;
    reopened.Start(path);
    Check(reopened.findChild<QPlainTextEdit*>("source")->toPlainText() ==
              text + "\n" + text.mid(last.a),
          "V105-05 paste, save and reopen");
  }
  {
    for (const auto& file :
         fixtures.entryList({"casa.ru.md", "sample*.svg"}, QDir::Files))
      Check(QFile::copy(fixtures.filePath(file), dir.filePath(file)),
            "V11 copy casa sample");
    Window w;
    w.show();
    w.Start(dir.filePath("casa.ru.md"));
    Check(QTest::qWaitForWindowExposed(&w), "V11 outline window");
    auto* source = w.findChild<QPlainTextEdit*>("source");
    auto* surface = w.findChild<Surface*>();
    auto* tree = w.findChild<QTreeWidget*>("documentTree");
    auto run = [&](QString id) {
      Run(w, id);
      app.processEvents();
    };
    Check(tree && !tree->isVisible(), "V11 optional document tree");
    QTest::keyClick(source, Qt::Key_F9);
    app.processEvents();
    Check(tree->isVisible() && tree->topLevelItemCount() == 1 &&
              tree->topLevelItem(0)->text(0) == "Дом" &&
              tree->topLevelItem(0)->childCount() == 5,
          "V11 casa heading hierarchy");
    const auto text = source->toPlainText();
    auto jump = [&](QString label, int expected) {
      auto matches =
          tree->findItems(label, Qt::MatchStartsWith | Qt::MatchRecursive);
      Check(matches.size() == 1, "V11 unique outline target");
      auto* item = matches.front();
      tree->scrollToItem(item);
      app.processEvents();
      QTest::mouseClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier,
                        tree->visualItemRect(item).center());
      Check(source->textCursor().position() == expected &&
                !source->textCursor().hasSelection() &&
                source->viewport()->rect().intersects(source->cursorRect()),
            "V11 jump to end of usage");
    };
    jump("Ограничения", text.indexOf("\n", text.indexOf("## Ограничения")));
    jump("Table 1", text.indexOf("\n\n## Пояснения"));
    jump("Image 3", text.indexOf("(sample3.svg)") + 13);
    Check(!w.findChild<QAction*>("undo")->isEnabled(),
          "V11 navigation is not an edit");
    auto shot = [&](QString name) {
      if (qEnvironmentVariableIsSet("MARKPAD_SHOTS"))
        w.grab().save(qEnvironmentVariable("MARKPAD_SHOTS") + "/" + name +
                      ".png");
    };
    shot("tree");
    for (auto mode : {"mode1", "mode2"}) {
      run(mode);
      Check(!tree->isVisible(), "V11 outline hidden in WYSIWYG");
      auto image = surface->viewport()->grab().toImage();
      int blue = 0;
      for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x)
          if (image.pixelColor(x, y) == QColor("#cfe8ff")) ++blue;
      Check(blue > 1000, "V10 visible SVG drawing in WYSIWYG");
      shot(QString("casa-") + mode);
    }
    run("mode0");
    Check(tree->isVisible() && source->toPlainText() == text,
          "V11 restore tree and source");
    source->moveCursor(QTextCursor::End);
    source->insertPlainText("\n\n[Новая ссылка](page.md) хвост");
    Check(QTest::qWaitFor([&] { return tree->isEnabled(); }, 2000),
          "V11 live outline refresh");
    jump("Новая ссылка", source->toPlainText().indexOf(" хвост"));
    run("outline");
    run("mode2");
    const auto pages = surface->model.doc->pageCount();
    auto changeMargins = [&](bool both) {
      QTimer::singleShot(0, &w, [&] {
        auto* dlg = qobject_cast<QDialog*>(app.activeModalWidget());
        auto* tabs = dlg->findChild<QTabWidget*>();
        tabs->setCurrentIndex(3);
        auto* header = dlg->findChild<QPlainTextEdit*>("headerText");
        auto* footer = dlg->findChild<QPlainTextEdit*>("footerText");
        if (both) {
          Check(!header->isEnabled() && !footer->isEnabled(),
                "Margins off by default");
          dlg->findChild<QCheckBox*>("footerEnabled")->click();
          header->setPlainText("Дом\nЗадача");
          footer->setPlainText("Материалы");
        }
        dlg->findChild<QCheckBox*>("headerEnabled")->click();
        Check(header->isEnabled() == both && footer->isEnabled(),
              "Independent margin controls");
        if (both && qEnvironmentVariableIsSet("MARKPAD_SHOTS"))
          dlg->grab().save(qEnvironmentVariable("MARKPAD_SHOTS") +
                           "/page-settings.png");
        dlg->findChild<QDialogButtonBox*>()
            ->button(QDialogButtonBox::Ok)
            ->click();
      });
      run("settings");
    };
    changeMargins(true);
    Check(surface->model.doc->pageCount() == pages && pages > 1,
          "Margins preserve pagination");
    surface->verticalScrollBar()->setValue(0);
    shot("page-header");
    surface->verticalScrollBar()->setValue(
        surface->verticalScrollBar()->maximum());
    shot("page-footer");
    auto pageImage = [&](const Style& style, int page = 1) {
      QImage image(style.page.fullRectPoints().size(), QImage::Format_RGB32);
      image.fill(Qt::white);
      QPainter painter(&image);
      DrawPage(painter, *surface->model.doc, style, page);
      painter.end();
      return image;
    };
    const auto withBoth = pageImage(surface->prefs.style);
    changeMargins(false);
    const auto withFooter = pageImage(surface->prefs.style);
    Preferences saved;
    saved.Load();
    Check(!saved.style.header.enabled &&
              saved.style.header.text == "Дом\nЗадача" &&
              saved.style.footer.enabled &&
              saved.style.footer.text == "Материалы",
          "Disabled margin text survives reload");
    const auto body = saved.style.page.paintRectPoints();
    const auto top = QRect(0, 0, withBoth.width(), body.top());
    const auto bottom = QRect(0, body.bottom() + 1, withBoth.width(),
                              withBoth.height() - body.bottom() - 1);
    QImage white = withBoth;
    white.fill(Qt::white);
    Check(withBoth.copy(top) != white.copy(top) &&
              withFooter.copy(top) == white.copy(top) &&
              withFooter.copy(bottom) != white.copy(bottom) &&
              withBoth.copy(bottom) == withFooter.copy(bottom) &&
              withBoth.copy(body) == withFooter.copy(body),
          "Second page output confines text to margins");
    auto ink = [](const QImage& image, QRect area) {
      QRect bounds;
      for (int y = area.top(); y <= area.bottom(); ++y)
        for (int x = area.left(); x <= area.right(); ++x)
          if (qGray(image.pixel(x, y)) < 200) bounds |= QRect(x, y, 1, 1);
      return bounds;
    };
    auto centered = [&](const QImage& image) {
      auto bounds = ink(image, bottom);
      return !bounds.isEmpty() &&
             qAbs(bounds.center().x() - body.center().x()) <= 2;
    };
    Check(centered(withFooter), "Footer alone centered");
    saved.style.numbers = true;
    auto left = bottom, right = bottom;
    left.setRight(body.center().x());
    right.setLeft(body.center().x() + 1);
    for (int page : {0, 1}) {
      auto image = pageImage(saved.style, page);
      auto number = ink(image, page == 0 ? right : left);
      auto footer = ink(image, page == 0 ? left : right);
      Check(!number.isEmpty() && footer.width() > number.width() * 3 &&
                qAbs(number.center().y() - footer.center().y()) <= 2,
            "Number and footer share a line and mirror on even pages");
      if (qEnvironmentVariableIsSet("MARKPAD_SHOTS"))
        image.copy(bottom).save(qEnvironmentVariable("MARKPAD_SHOTS") +
                                QString("/footer-%1.png").arg(page + 1));
    }
    saved.style.footer.enabled = false;
    Check(centered(pageImage(saved.style)), "Number alone centered");
    saved.style.footer.enabled = true;
    saved.style.footer.text = QString("Too long\n").repeated(40);
    Check(!saved.style.MarginFits(false), "Reject overflowing footer");
  }
  if (qEnvironmentVariableIsSet("MARKPAD_BENCH")) {
    auto src = Read(fixtures.filePath("pages.md"));
    QByteArray large;
    for (int i = 0; i < 10; ++i) {
      auto copy = src;
      for (auto label : {"A0", "R0", "L0"})
        copy.replace(label, QByteArray::number(i) + label);
      large += copy + "\n\n";
    }
    QString path = dir.filePath("benchmark.md");
    Check(AtomicWrite(path, large).isEmpty(), "D06 input");
    Window w;
    w.show();
    w.Start(path);
    Check(QTest::qWaitForWindowExposed(&w), "exposed");
    Run(w, "mode2");
    auto* v = w.findChild<Surface*>();
    app.processEvents();
    bool passed = true;
    for (int part : {0, 5, 9}) {
      auto* doc = v->model.doc.get();
      auto c = doc->find(QString::number(part) + (part == 9 ? "A080" : "A001"));
      Check(!c.isNull(), "profile anchor");
      c = doc->find("Replace", c);
      Check(!c.isNull(), "profile word");
      c.setPosition(c.selectionStart() + 2);
      v->cursor = c;
      v->moved();
      v->Reveal();
      auto* first_doc = doc;
      QList<double> paint, layout;
      for (int i = 0; i < 100; ++i) {
        QElapsedTimer timer;
        timer.start();
        QTest::keyClick(v, Qt::Key_X);
        auto typed = timer.nsecsElapsed();
        v->viewport()->repaint();
        paint.append(timer.nsecsElapsed() / 1e6);
        v->model.doc->documentLayout()->documentSize();
        app.processEvents();
        layout.append(timer.nsecsElapsed() / 1e6);
        if (qEnvironmentVariableIsSet("MARKPAD_TRACE") && i % 25 == 0)
          qInfo() << "key/paint ms" << typed / 1e6
                  << paint.last() - typed / 1e6;
      }
      Check(v->model.doc->toPlainText().contains("Re" + QString(100, 'x') +
                                                 "place"),
            "all keystrokes");
      std::sort(paint.begin(), paint.end());
      std::sort(layout.begin(), layout.end());
      qInfo() << "D06 p95 ms" << part << paint[94] << layout[94] << "local"
              << (first_doc == v->model.doc.get());
      passed &= paint[94] <= 100 && layout[94] <= 2000;
    }
    Check(passed, "D06 limits");
  }
}
