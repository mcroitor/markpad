#include "editor.h"

#include <QAbstractTextDocumentLayout>
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QFileInfo>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QRegularExpression>
#include <QScopedValueRollback>
#include <QScrollBar>
#include <QSplitter>
#include <QStatusBar>
#include <QStyleHints>
#include <QSyntaxHighlighter>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTextDocumentFragment>
#include <QTextTable>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QtConcurrentRun>
#include <cmath>

#include "toolbar_icons.h"

namespace {
class Gutter : public QWidget {
 public:
  std::function<void(QPainter&)> paint;
  explicit Gutter(QWidget* p) : QWidget(p) {}
  void paintEvent(QPaintEvent*) override {
    QPainter p(this);
    paint(p);
  }
};
class Source : public QPlainTextEdit {
 public:
  Gutter numbers{this};
  Source() {
    numbers.paint = [this](QPainter& p) {
      p.fillRect(numbers.rect(), palette().alternateBase());
      p.setPen(palette().color(QPalette::PlaceholderText));
      for (auto b = firstVisibleBlock(); b.isValid(); b = b.next()) {
        auto top = blockBoundingGeometry(b).translated(contentOffset()).top();
        if (top > height()) break;
        p.drawText(0, top, numbers.width() - 7, fontMetrics().height(),
                   Qt::AlignRight, QString::number(b.blockNumber() + 1));
      }
    };
    connect(this, &QPlainTextEdit::updateRequest, this,
            [this] { numbers.update(); });
  }
  void GutterSize(bool shown) {
    int w = shown ? fontMetrics().horizontalAdvance("000000") + 8 : 0;
    setViewportMargins(w, 0, 0, 0);
    numbers.setGeometry(0, 0, w, height());
    numbers.setVisible(shown);
  }
  void resizeEvent(QResizeEvent* e) override {
    QPlainTextEdit::resizeEvent(e);
    numbers.resize(numbers.width(), height());
  }
};
QColor SourceLinkColor(const QPalette& palette) {
  auto luminance = [](QColor c) {
    auto linear = [](double v) {
      return v <= .04045 ? v / 12.92 : std::pow((v + .055) / 1.055, 2.4);
    };
    return .2126 * linear(c.redF()) + .7152 * linear(c.greenF()) +
           .0722 * linear(c.blueF());
  };
  const double base = luminance(palette.color(QPalette::Base)) + .05;
  for (auto color : {palette.color(QPalette::Link), QColor("#16599e"),
                     QColor("#85caff")}) {
    const double ink = luminance(color) + .05;
    if (color.alpha() == 255 && qMax(base, ink) >= 4.5 * qMin(base, ink))
      return color;
  }
  return base >= .225 ? Qt::black : Qt::white;
}

class Highlight : public QSyntaxHighlighter {
 public:
  Highlight(QPlainTextEdit* source, const listing::Config& settings)
      : QSyntaxHighlighter(static_cast<QObject*>(source->document())),
        editor(source),
        config(settings) {
    auto* d = source->document();
    connect(d, &QTextDocument::contentsChange, this,
            [this, d](int at, int removed, int added) {
              if (!removed && !added) return;
              if (!removed && added == 1 && UpdateWord(d->findBlock(at), at))
                return;
              const bool hadFormulas = !formulas.empty();
              const bool hadAlerts = !alerts.empty();
              auto previous = std::move(lines);
              auto priorRuns = std::move(runs);
              Analyze(d->toPlainText());
              // Qt automatically refreshes the edited block. Request a full
              // pass only when other lines may also have changed roles.
              const auto edited = d->findBlock(at).blockNumber();
              previous.remove(edited);
              const bool hasLine = lines.contains(edited);
              auto changed = lines.take(edited);
              const bool refresh = hadAlerts || !alerts.empty() ||
                                   hadFormulas || !formulas.empty() ||
                                   previous != lines;
              if (hasLine) lines.insert(edited, std::move(changed));
              if (!refresh && !fullRefresh) {
                for (auto i = priorRuns.cbegin(); i != priorRuns.cend(); ++i)
                  if (i.key() != edited && runs.value(i.key()) != i.value())
                    dirty.insert(i.key());
                for (auto i = runs.cbegin(); i != runs.cend(); ++i)
                  if (i.key() != edited && !priorRuns.contains(i.key()))
                    dirty.insert(i.key());
              }
              fullRefresh |= refresh;
              QueueRefresh();
            });
    setDocument(d);
    Refresh();
  }
  void Refresh() {
    linkColor = SourceLinkColor(editor->palette());
    colors = config.Colors(
        false, editor->palette().color(QPalette::Base).lightness() < 128);
    if (grammarRevision != config.revision || active != config.enabled)
      Analyze(document()->toPlainText());
    rehighlight();
  }

 private:
  QPlainTextEdit* editor;
  const listing::Config& config;
  listing::Palette colors;
  QColor linkColor;
  quint64 grammarRevision = 0;
  bool active = false;
  QHash<int, QList<listing::Token>> lines;
  QHash<int, QList<SourceRun>> runs;
  QSet<int> independent;
  QSet<int> dirty;
  bool queued = false, fullRefresh = false;
  QHash<int, Alert> alerts;
  // A letter inserted between two letters cannot change block boundaries.
  // Restrict this path to parser-confirmed standalone paragraphs. Fences,
  // math and alerts use absolute offsets, and references can affect distant
  // blocks, so documents containing them use the full analysis instead.
  bool UpdateWord(const QTextBlock& block, int at) {
    const int index = block.blockNumber();
    if (!independent.contains(index) || !lines.isEmpty() || !alerts.isEmpty() ||
        !formulas.isEmpty())
      return false;
    const auto text = block.text();
    const int p = at - block.position();
    if (p < 1 || p + 1 >= text.size() || !text[p - 1].isLetter() ||
        !text[p].isLetter() || !text[p + 1].isLetter() || text.contains('<'))
      return false;
    auto local = AnalyzeSource(text, config);
    if (!local.independent.contains(0)) return false;
    if (local.runs.empty())
      runs.remove(index);
    else
      runs.insert(index, std::move(local.runs));
    return true;
  }

  void QueueRefresh() {
    if (queued || (!fullRefresh && dirty.empty())) return;
    queued = true;
    QTimer::singleShot(0, this, [this] {
      queued = false;
      auto blocks = std::exchange(dirty, {});
      if (std::exchange(fullRefresh, false)) {
        rehighlight();
        return;
      }
      for (int index : blocks) {
        auto block = document()->findBlockByNumber(index);
        if (block.isValid()) rehighlightBlock(block);
      }
    });
  }
  void Analyze(const QString& source) {
    grammarRevision = config.revision;
    active = config.enabled;
    lines.clear();
    alerts.clear();
    auto analysis = AnalyzeSource(source, config);
    independent = std::move(analysis.independent);
    formulas = std::move(analysis.formulas);
    for (const auto& a : std::as_const(analysis.alerts))
      alerts.insert(a.source.a, a);
    runs.clear();
    for (auto run : std::as_const(analysis.runs)) {
      auto block = document()->findBlock(run.begin);
      for (; block.isValid() && block.position() < run.end;
           block = block.next()) {
        auto local = run;
        local.begin = qMax(0, run.begin - block.position());
        local.end = qMin(block.length() - 1, run.end - block.position());
        if (local.begin < local.end) runs[block.blockNumber()].append(local);
      }
    }
    editor->setProperty("listingError", QString());
    for (const auto& f : std::as_const(analysis.fences)) {
      if (!f.error.isEmpty() &&
          editor->property("listingError").toString().isEmpty())
        editor->setProperty("listingError", f.error);
      auto block = document()->findBlock(f.opening.a);
      lines[block.blockNumber()];
      if (f.closed) lines[document()->findBlock(f.closing.a).blockNumber()];
      auto t = f.tokens.cbegin();
      for (auto line : f.lines) {
        block = block.next();
        if (!block.isValid() || !block.contains(line.source))
          block = document()->findBlock(line.source);
        auto& ranges = lines[block.blockNumber()];
        const int end = line.literal + line.length;
        while (t != f.tokens.cend() && t->start < end) {
          int a = qMax(t->start, line.literal), b = qMin(t->end, end);
          int delta = line.source - line.literal - block.position();
          if (a < b) ranges.append({a + delta, b + delta, t->role});
          if (t->end > end) break;
          ++t;
        }
      }
    }
  }
  QList<Formula> formulas;
  void highlightBlock(const QString& line) override {
    int start = currentBlock().position();
    auto it = std::lower_bound(
        formulas.cbegin(), formulas.cend(), start,
        [](const Formula& f, int at) { return f.source.b <= at; });
    if (it != formulas.cend() && it->display && it->source.a <= start) {
      setCurrentBlockState(0);
      setFormat(0, line.size(), QColor("#9d68c7"));
      return;
    }
    auto code = lines.constFind(currentBlock().blockNumber());
    if (code != lines.cend()) {
      setFormat(0, line.size(), QColor("#739585"));
      for (auto token : code.value())
        setFormat(token.start, token.end - token.start,
                  colors[token.role]);
      return;
    }
    static const QList<QRegularExpression> patterns{
        QRegularExpression(R"(^ {0,3}#{1,6} .*)"),
        QRegularExpression(R"((?:^ *(?:[-+*>]|\d+\.) |[*_~`]+))"),
        QRegularExpression(R"(!\[.*?\]\(.*?\)|`[^`]*`)"),
        QRegularExpression(R"(^ *<!-- pagebreak --> *$)")};
    static const QColor colors[]{"#4288ce", "#ba7760", "#348f83", "#9d68c7"};
    for (int i = 0; i < patterns.size(); ++i) {
      auto matches = patterns[i].globalMatch(line);
      while (matches.hasNext()) {
        auto m = matches.next();
        setFormat(m.capturedStart(), m.capturedLength(), colors[i]);
      }
    }
    for (auto run : runs.value(currentBlock().blockNumber())) {
      for (int p = run.begin; p < run.end;) {
        auto fmt = format(p);
        int end = p + 1;
        while (end < run.end && format(end) == fmt) ++end;
        if (run.bold) fmt.setFontWeight(QFont::Bold);
        if (run.italic) fmt.setFontItalic(true);
        if (run.link || run.url) fmt.setForeground(linkColor);
        if (run.link) fmt.setFontUnderline(true);
        setFormat(p, end - p, fmt);
        p = end;
      }
    }
    for (; it != formulas.cend() && it->source.a < start + line.size(); ++it)
      setFormat(it->source.a - start, it->source.b - it->source.a, colors[3]);
    if (auto a = alerts.constFind(start); a != alerts.cend()) {
      QTextCharFormat marker;
      marker.setFontWeight(QFont::Bold);
      marker.setForeground(AlertColor(
          a->kind, editor->palette().color(QPalette::Base).lightness() < 128));
      setFormat(a->token.a - start, a->token.b - a->token.a, marker);
    }
  }
};
constexpr auto mime_name = "application/x-markpad-markdown-v1";
}  // namespace

Window::Window() {
  prefs.Load();
  resize(1140, 780);
  code = new Source;
  code->setObjectName("source");
  code->setAccessibleName(tr("Markdown source"));
  code->setUndoRedoEnabled(false);
  code->setAcceptDrops(false);
  auto* highlighter = new Highlight(code, prefs.style.highlights);
  refreshHighlight = [highlighter] { highlighter->Refresh(); };
  visual = new Surface;
  visual->viewport()->installEventFilter(this);
  auto* split = new QSplitter(Qt::Horizontal);
  split->setChildrenCollapsible(false);
  outline = new QTreeWidget;
  outline->setObjectName("documentTree");
  outline->setHeaderLabel(tr("Document Tree"));
  outline->setAccessibleName(tr("Document Tree"));
  outline->setUniformRowHeights(true);
  outline->setIndentation(16);
  outline->setMinimumWidth(160);
  outline->setIconSize({16, 16});
  outline->setTextElideMode(Qt::ElideRight);
  split->addWidget(outline);
  panes = new QSplitter(Qt::Horizontal);
  panes->setObjectName("editors");
  panes->setChildrenCollapsible(false);
  panes->addWidget(code);
  auto* right = new QWidget;
  auto* column = new QVBoxLayout(right);
  column->setContentsMargins(0, 0, 0, 0);
  previewLabel = new QLabel(tr("Preview · read only"));
  previewLabel->setAlignment(Qt::AlignCenter);
  previewLabel->setTextFormat(Qt::PlainText);
  column->addWidget(previewLabel);
  column->addWidget(visual, 1);
  panes->addWidget(right);
  right->hide();
  split->addWidget(panes);
  split->setStretchFactor(1, 1);
  split->setSizes({240, 900});
  connect(panes, &QSplitter::splitterMoved, this, [this] {
    const auto sizes = panes->sizes();
    if (sizes[0] && sizes[1])
      ratio = qBound(1, qRound(1000. * sizes[0] / (sizes[0] + sizes[1])), 999);
  });
  auto* central = new QWidget;
  auto* layout = new QVBoxLayout(central);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);
  layout->addWidget(split, 1);
  setCentralWidget(central);
  stats = new QLabel;
  status = new QLabel;
  status->setTextFormat(Qt::PlainText);
  statusBar()->addWidget(status, 1);
  statusBar()->addPermanentWidget(stats);
  resize_timer.setSingleShot(true);
  connect(&resize_timer, &QTimer::timeout, this, [this] {
    if (VisualVisible(layoutState) && !IsPaged(layoutState) &&
        !refresh.isActive())
      RefreshVisual();
  });
  for (auto* timer : {&refresh, &deadline}) {
    timer->setSingleShot(true);
    connect(timer, &QTimer::timeout, this, &Window::RefreshVisual);
  }
  connect(code->verticalScrollBar(), &QScrollBar::valueChanged, this,
          [this] { Scroll(true); });
  connect(visual->verticalScrollBar(), &QScrollBar::valueChanged, this, [this] {
    if (!visual->resizing) Scroll(false);
  });
  visual->reflow = [this] { resize_timer.start(80); };
  visual->moved = [this] {
    if (visual->readOnly) return UpdateCommands();
    if (!syncing) {
      session.pos = visual->model.Range(visual->Selected());
      Update();
    }
  };
  visual->insert = [this](QString text) { Insert(text); };
  visual->activate = [this](int pos) { Activate(pos); };
  visual->editAlert = [this](int at) {
    if (displayed != session.revision) return;
    SetLayout(EnsureMarkdown(layoutState));
    session.pos = {at, at};
    Select();
    code->setFocus();
  };
  connect(code->document(), &QTextDocument::contentsChange, this,
          [this](int at, int removed, int added) {
            if (syncing || !SourceVisible(layoutState)) return;
            QString text = code->toPlainText().mid(at, added);
            int end = at + text.size();
            session.Edit(
                {at, qMin(int(session.text.body.size()), at + removed)}, text,
                {end, end});
            if (Paired(layoutState)) {
              previewLeading = false;
              refresh.start(180);
              if (!deadline.isActive()) deadline.start(800);
            }
            Update();
          });
  auto remember = [this] {
    if (!syncing && SourceVisible(layoutState)) {
      session.pos = {code->textCursor().anchor(),
                     code->textCursor().position()};
      Update();
    }
  };
  connect(code, &QPlainTextEdit::selectionChanged, this, remember);
  connect(code, &QPlainTextEdit::cursorPositionChanged, this, remember);
  connect(&backup, &QTimer::timeout, this, &Window::Recovery);
  Setup();
  visual->addAction(actions["editDiagram"]);
  visual->editDiagram = [this](Selection block) { EditDiagram(block); };
  diagramTimer.setSingleShot(true);
  connect(&diagramTimer, &QTimer::timeout, this, &Window::StartDiagrams);
  connect(&diagramWorker, &QFutureWatcherBase::finished, this, [this] {
    diagramBusy = false;
    if (diagramCancel->load() || !prefs.mermaid ||
        !VisualVisible(layoutState) || displayed != session.revision) {
      if (!diagramTimer.isActive()) StartDiagrams();
      return;
    }
    const auto ready = diagramWorker.result();
    for (auto [literal, d] : ready.asKeyValueRange())
      diagrams.insert(literal, d);
    const int top = visual->TopSource();
    RefreshVisual();
    if (VisualEditable(layoutState)) visual->ScrollToSource(top);
  });
  connect(qApp, &QApplication::focusChanged, this,
          [this] { UpdateCommands(); });
  commit.setSingleShot(true);
  connect(&commit, &QTimer::timeout, this, &Window::Flush);
  for (auto* widget :
       {static_cast<QWidget*>(code), static_cast<QWidget*>(visual)}) {
    widget->installEventFilter(this);
    widget->setContextMenuPolicy(Qt::ActionsContextMenu);
    for (auto id : {"undo", "redo", "cut", "copy", "paste", "bold", "italic",
                    "formula", "break"})
      widget->addAction(actions[id]);
  }
  bool valid = false;
  int state =
      store.value("workspace/layout", store.value("mode", 0)).toInt(&valid);
  ratio = store.value("workspace/ratio", 500).toInt();
  QString linked = store.value("workspace/sync", true).toString();
  if (!valid || state < 0 || state > int(Layout::MP) || ratio <= 0 ||
      ratio >= 1000 || (linked != "true" && linked != "false")) {
    state = 0;
    ratio = 500;
    linked = "true";
  }
  actions["syncScroll"]->setChecked(linked == "true");
  Apply();
  SetLayout(Layout(state));
}
Window::~Window() {
  if (diagramCancel) diagramCancel->store(true);
  diagramWorker.waitForFinished();
  // QMainWindow may move focus while destroying the child editors, after
  // our action lists have already been destroyed.
  disconnect(qApp, &QApplication::focusChanged, this, nullptr);
}
void Window::Start(QString path) {
  if (!path.isEmpty())
    File(false, path);
  else
    Recover();
  FocusEditor();
}
QAction* Window::Add(QMenu* menu, QString id, QString title, QKeySequence key,
                     std::function<void()> fn, bool toolbar) {
  QAction* a = menu->addAction(title);
  a->setObjectName(id);
  a->setShortcut(key);
  a->setToolTip(title);
  actions.insert(id, a);
  defaults.insert(id, key);
  connect(a, &QAction::triggered, this, [this, a, fn] {
    if (visual->readOnly && focusWidget() == visual && mutations.contains(a))
      return;
    Flush();
    fn();
  });
  if (toolbar) tools->addAction(a);
  return a;
}
void Window::Setup() {
  tools = addToolBar(tr("Editing"));
  tools->setMovable(false);
  tools->setToolButtonStyle(Qt::ToolButtonIconOnly);
  tools->setIconSize({22, 22});
  auto* file = menuBar()->addMenu(tr("&File"));
  Add(file, "new", tr("New"), QKeySequence::New, [this] { File(true); }, true);
  Add(
      file, "open", tr("Open"), QKeySequence::Open, [this] { File(false); },
      true);
  Add(file, "importDocx", tr("Import Word Document (.docx)…"), {},
      [this] { Word(true); });
  Add(file, "docxReport", tr("Last Word conversion report…"), {}, [this] {
    WordReport();
  })->setEnabled(false);
  recent = file->addMenu(tr("Recent…"));
  recent->setObjectName("recent");
  for (int i = 0; i < recentLimit; ++i) {
    auto* item = recent->addAction(QString());
    connect(item, &QAction::triggered, this, [this, item] {
      Flush();
      File(false, item->data().toString());
    });
  }
  UpdateRecent();
  Add(
      file, "save", tr("Save"), QKeySequence::Save, [this] { Save(false); },
      true);
  Add(file, "saveas", tr("Save As…"), QKeySequence::SaveAs,
      [this] { Save(true); });
  auto* out = file->addMenu(tr("Export"));
  Add(out, "pdf", tr("PDF…"), {}, [this] { Output("pdf"); });
  Add(out, "html", tr("HTML…"), {}, [this] { Output("html"); });
  Add(out, "docx", tr("Word Document (.docx)…"), {}, [this] { Word(false); });
  Add(file, "print", tr("Print…"), QKeySequence::Print,
      [this] { Output("print"); });
  Add(file, "exit", tr("Exit"), QKeySequence("Ctrl+Q"), [this] { close(); });
  tools->addSeparator();
  auto* edit = menuBar()->addMenu(tr("&Edit"));
  Add(
      edit, "undo", tr("Undo"), QKeySequence::Undo,
      [this] {
        if (Paired(layoutState)) code->setFocus();
        session.Undo();
        Show();
      },
      true);
  Add(
      edit, "redo", tr("Redo"), QKeySequence::Redo,
      [this] {
        if (Paired(layoutState)) code->setFocus();
        session.Undo(true);
        Show();
      },
      true);
  Add(edit, "cut", tr("Cut"), QKeySequence::Cut, [this] { Clipboard(0); });
  Add(edit, "copy", tr("Copy"), QKeySequence::Copy, [this] { Clipboard(1); });
  Add(edit, "paste", tr("Paste"), QKeySequence::Paste,
      [this] { Clipboard(2); });
  SetupFind(edit);
  Add(
      edit, "settings", tr("Settings…"), QKeySequence("Ctrl+,"),
      [this] { Settings(); }, true);
  tools->addSeparator();
  auto* format = menuBar()->addMenu(tr("F&ormat"));
  auto* heading = format->addMenu(tr("Heading"));
  heading->menuAction()->setObjectName("heading");
  tools->addAction(heading->menuAction());
  for (int i = 0; i <= 6; ++i) {
    QString key = "h" + QString::number(i);
    Add(heading, key, i ? tr("H%1").arg(i) : tr("Paragraph"),
        QKeySequence("Ctrl+" + QString::number(i)),
        [this, key] { Format(key); });
  }
  auto command = [&](QString id, QString title, QString shortcut = {},
                     QMenu* group = nullptr) {
    Add(
        group ? group : format, id, title, QKeySequence(shortcut),
        [this, id] { Format(id); }, !group);
  };
  command("bold", tr("Bold"), "Ctrl+B");
  command("italic", tr("Italic"), "Ctrl+I");
  command("strike", tr("Strikethrough"));
  command("quote", tr("Blockquote"));
  auto* alerts = format->addMenu(tr("Alert"));
  const QStringList alertLabels{tr("Convert to Blockquote"),
                                tr("Note"),
                                tr("Tip"),
                                tr("Important"),
                                tr("Warning"),
                                tr("Caution")};
  for (int i = 1; i <= alertLabels.size(); ++i) {
    int k = i % alertLabels.size();
    if (!k) alerts->addSeparator();
    QString id = "alert" + QString::number(k);
    command(id, alertLabels[k], {}, alerts);
    actions[id]->setCheckable(k != 0);
  }
  connect(alerts, &QMenu::aboutToShow, this, [this] {
    AlertKind current = AlertKind::None;
    for (const auto& a : MarkdownAlerts(session.text.body))
      if (session.pos.start() >= a.source.a && session.pos.end() <= a.source.b)
        current = a.kind;
    for (int i = 1; i <= int(AlertKind::Caution); ++i)
      actions["alert" + QString::number(i)]->setChecked(i == int(current));
    actions["alert0"]->setEnabled(
        current != AlertKind::None &&
        !(visual->readOnly && focusWidget() == visual));
  });
  command("code", tr("Code"));
  command("fence", tr("Code Block"));
  command("rule", tr("Horizontal Line"));
  command("link", tr("Link"), "Ctrl+K");
  command("image", tr("Image"));
  auto* table = format->addMenu(tr("Table"));
  table->menuAction()->setObjectName("tableMenu");
  tools->addAction(table->menuAction());
  command("table", tr("Create Table"), {}, table);
  command("row+", tr("Add Row"), {}, table);
  command("row-", tr("Delete Row"), {}, table);
  command("col+", tr("Add Column"), {}, table);
  command("col-", tr("Delete Column"), {}, table);
  auto* list = format->addMenu(tr("List"));
  list->menuAction()->setObjectName("list");
  tools->addAction(list->menuAction());
  command("ol", tr("Ordered"), {}, list);
  command("ul", tr("Unordered"), {}, list);
  command("task", tr("Task"), {}, list);
  command("toggle", tr("Toggle Task"), "Ctrl+Return", list);
  command("indent", tr("Indent"), "Ctrl+]", list);
  command("outdent", tr("Outdent"), "Ctrl+[", list);
  auto* math = format->addMenu(tr("Formula"));
  math->menuAction()->setObjectName("math");
  tools->addAction(math->menuAction());
  Add(math, "formula", tr("Inline"), QKeySequence("Ctrl+M"),
      [this] { Equation(session.pos.start()); });
  Add(math, "display", tr("Display"), {},
      [this] { Equation(session.pos.start(), true); });
  command("break", tr("Page Break"), "Ctrl+Shift+Return");
  mutations = format->findChildren<QAction*>();
  format->addSeparator();
  Add(format, "formatDocument", tr("Format Document"),
      QKeySequence("Ctrl+Alt+L"), [this] { ApplyFormatting(); });
  mutations << actions["paste"] << actions["cut"];
  auto* view = menuBar()->addMenu(tr("&View"));
  SetupOutline(view);
  SetupDiagnostics(view);
  Add(view, "retryMermaid", tr("Retry Mermaid"), {},
      [this] { RetryDiagrams(); });
  Add(view, "editDiagram", tr("Edit Diagram Source"), {}, [this] {
    for (const auto& x : visual->model.spans)
      if (x.kind == "diagram" && visual->cursor.position() >= x.visual.a &&
          visual->cursor.position() <= x.visual.b)
        return EditDiagram(x.source);
  });
  Add(view, "syncScroll", tr("Synchronized scrolling"), {}, [this] {
    Scroll(true);
  })->setCheckable(true);
  Add(view, "full", tr("Full Screen"), QKeySequence("F11"),
      [this] { isFullScreen() ? showNormal() : showFullScreen(); });
  auto* zoomMenu = view->addMenu(tr("Zoom"));
  Add(zoomMenu, "in", tr("Zoom In"), QKeySequence::ZoomIn,
      [this] { Zoom(zoom + 10); });
  Add(zoomMenu, "out", tr("Zoom Out"), QKeySequence::ZoomOut,
      [this] { Zoom(zoom - 10); });
  Add(zoomMenu, "reset", tr("Reset Zoom"), QKeySequence("Ctrl+Shift+0"),
      [this] { Zoom(100); });
  for (int scale : {75, 150})
    Add(zoomMenu, "zoom" + QString::number(scale), tr("Zoom to %1%").arg(scale),
        {}, [this, scale] { Zoom(scale); });
  auto* modes = view->addMenu(tr("Switch Mode"));
  auto* modeBar = addToolBar(tr("Mode"));
  modeBar->setMovable(false);
  modeBar->setToolButtonStyle(Qt::ToolButtonIconOnly);
  modeBar->setIconSize(tools->iconSize());
  modeBar->setStyleSheet(
      "QToolButton:checked { background: palette(highlight); "
      "border: 1px solid palette(highlight); border-radius: 4px; }");
  const QStringList labels{tr("Markdown"), tr("WYSIWYG (Continuous layout)"),
                           tr("WYSIWYG (Page layout)")};
  for (int i = 0; i < 3; ++i) {
    auto* action =
        Add(modes, "mode" + QString::number(i), labels[i],
            QKeySequence("Alt+" + QString::number(i + 1)),
            [this, i] { SetLayout(Toggle(layoutState, ViewAction(i))); });
    action->setCheckable(true);
    modeBar->addAction(action);
  }
  for (auto* bar : {tools, modeBar}) {
    for (auto* action : bar->actions()) {
      if (action->isSeparator()) continue;
      action->setIcon(ToolbarIcon(action->objectName()));
      action->setIconVisibleInMenu(false);
      action->setToolTip(action->text());
      auto* button = qobject_cast<QToolButton*>(bar->widgetForAction(action));
      button->setAccessibleName(action->text());
      if (action->menu()) button->setPopupMode(QToolButton::InstantPopup);
    }
  }
  modeBar->setMinimumWidth(modeBar->sizeHint().width());
  auto* spacer = new QWidget(modeBar);
  spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
  modeBar->insertWidget(modeBar->actions().first(), spacer);
  auto* help = menuBar()->addMenu(tr("&Help"));
  Add(help, "guide", tr("Quick Guide"), QKeySequence::HelpContents, [this] {
    auto* guide = new QTextBrowser(this);
    guide->setWindowFlag(Qt::Window);
    guide->setAttribute(Qt::WA_DeleteOnClose);
    guide->setWindowTitle(tr("Quick Guide"));
    guide->resize(900, 680);
    guide->document()->setDocumentMargin(20);
    guide->setSource(QUrl("qrc:/docs/quick-start.md"),
                     QTextDocument::MarkdownResource);
    guide->show();
  });
  Add(help, "about", tr("About"), {}, [this] {
    QMessageBox::about(this, tr("About Markpad"),
                       tr("Markpad %1 — Yet Another Markdown Editor\nQt 6 · "
                          "cmark-gfm · TeXRender")
                           .arg(qApp->applicationVersion()));
  });
}
void Window::SetupOutline(QMenu* view) {
  tools->addSeparator();
  auto* toggle = Add(
      view, "outline", tr("Document Tree"), QKeySequence("F9"),
      [this] {
        const bool visible = actions["outline"]->isChecked();
        store.setValue("documentTree", visible);
        outline->setVisible(visible);
        RefreshOutline();
        code->setFocus();
      },
      true);
  toggle->setCheckable(true);
  toggle->setChecked(store.value("documentTree", false).toBool());
  outline->setVisible(toggle->isChecked());
  outline_timer.setSingleShot(true);
  outline_timer.setInterval(140);
  connect(&outline_timer, &QTimer::timeout, this, &Window::RefreshOutline);
  connect(code, &QPlainTextEdit::textChanged, this, [this] {
    if (!syncing && SourceVisible(layoutState) &&
        actions["outline"]->isChecked()) {
      // Disable stale offsets until the new source has been parsed.
      outline->setEnabled(false);
      outline_timer.start();
    }
  });
  auto jump = [this](QTreeWidgetItem* item) {
    if (!SourceVisible(layoutState) || !item || outline_timer.isActive())
      return;
    auto cursor = code->textCursor();
    cursor.setPosition(item->data(0, Qt::UserRole).toInt());
    code->setTextCursor(cursor);
    code->centerCursor();
    Scroll(true);
    code->setFocus();
  };
  connect(outline, &QTreeWidget::itemClicked, this, jump);
  connect(outline, &QTreeWidget::itemActivated, this, jump);
}

void Window::RefreshOutline() {
  outline_timer.stop();
  outline->setEnabled(true);
  if (!SourceVisible(layoutState) || !actions["outline"]->isChecked()) return;
  const auto entries = DocumentOutline(session.text.body);
  int scroll = outline->verticalScrollBar()->value();
  QSet<QString> collapsed;
  for (QTreeWidgetItemIterator it(outline); *it; ++it)
    if ((*it)->childCount() && !(*it)->isExpanded())
      collapsed.insert((*it)->data(0, Qt::UserRole + 1).toString());
  outline->setUpdatesEnabled(false);
  outline->clear();
  std::array<QTreeWidgetItem*, 7> parents{};
  parents[0] = outline->invisibleRootItem();
  int table = 0, image = 0, heading = 0, level = 0;
  for (const auto& entry : entries) {
    QString text = entry.label;
    QString icon;
    switch (entry.kind) {
      case OutlineEntry::Heading:
        while (level >= entry.level) --level;
        while (!parents[level]) --level;
        if (text.isEmpty()) text = tr("Untitled heading");
        break;
      case OutlineEntry::Table:
        text = tr("Table %1").arg(++table);
        icon = "tableMenu";
        break;
      case OutlineEntry::Image:
        text = tr("Image %1").arg(++image) +
               (text.isEmpty() ? QString() : " — " + text);
        icon = "image";
        break;
      case OutlineEntry::Link:
        icon = "link";
        if (text.isEmpty()) text = tr("Link");
        break;
    }
    auto* item = new QTreeWidgetItem(parents[level], {text});
    item->setData(0, Qt::UserRole, entry.end);
    item->setToolTip(0, (entry.destination.isEmpty() ? text : entry.destination)
                            .toHtmlEscaped());
    if (!icon.isEmpty()) item->setIcon(0, ToolbarIcon(icon));
    if (entry.kind == OutlineEntry::Heading) {
      level = entry.level;
      parents[level] = item;
      std::fill(parents.begin() + level + 1, parents.end(), nullptr);
      auto font = item->font(0);
      font.setBold(level <= 2);
      item->setFont(0, font);
      auto key = QString::number(++heading) + ":" + text;
      item->setData(0, Qt::UserRole + 1, key);
      item->setExpanded(!collapsed.contains(key));
    }
  }
  outline->setUpdatesEnabled(true);
  outline->verticalScrollBar()->setValue(scroll);
}

void Window::Update() {
  if (!find_bar->isHidden()) UpdateMatches();
  auto title = session.importedFrom.isEmpty()
                   ? tr("Untitled")
                   : QFileInfo(session.importedFrom).completeBaseName() + ".md";
  setWindowTitle(
      (session.path.isEmpty() ? title : QFileInfo(session.path).fileName()) +
      (session.Dirty() ? " *" : "") + " — Markpad");
  actions["undo"]->setEnabled(session.CanUndo());
  actions["redo"]->setEnabled(session.CanRedo());
  UpdateCommands();
  if (counted != session.revision) {
    if (diagramCancel) diagramCancel->store(true);
    counted = session.revision;
    emit documentRevisionChanged();
    auto& s = session.text.body;
    int words = 0;
    bool in_word = false;
    const auto scalars = s.toUcs4();
    for (auto cp : scalars) {
      if (QChar::isLetter(cp) || QChar::isDigit(cp)) {
        if (!in_word) ++words;
        in_word = true;
      } else if (!QChar::isMark(cp))
        in_word = false;
    }
    int lines = session.text.endings.size();
    auto chars = scalars.size() - lines;
    totals = (chars == 1 ? tr("1 character") : tr("%1 characters").arg(chars)) +
             "   " + (words == 1 ? tr("1 word") : tr("%1 words").arg(words)) +
             "   " +
             (lines == 0 ? tr("1 line") : tr("%1 lines").arg(lines + 1));
  }
  QString text = totals;
  if (IsPaged(layoutState) && visual->model.doc) {
    auto pages = visual->model.doc->pageCount();
    text += pages == 1 ? tr("   1 page") : tr("   %1 pages").arg(pages);
  }
  stats->setText(text +
                 tr("   UTF-8 %1   %2%")
                     .arg(session.bom ? tr("with BOM") : tr("without BOM"))
                     .arg(zoom));
}
Input Window::Snapshot(bool paged) const {
  Input input{session.text.body, session.path, prefs.style, allowed};
  input.assets = session.assets;
  input.mermaid = prefs.mermaid;
  input.diagrams = diagrams;
  input.darkCode =
      prefs.style.codeBackground &&
      (prefs.theme == 2 ||
       (!prefs.theme &&
        visual->palette().color(QPalette::Base).lightness() < 128));
  if (!paged) input.width = visual->ContinuousWidth();
  return input;
}
void Window::UpdateCommands() {
  actions["editDiagram"]->setEnabled(
      VisualVisible(layoutState) && visual->model.doc &&
      displayed == session.revision &&
      std::any_of(visual->model.spans.cbegin(), visual->model.spans.cend(),
                  [this](const Span& span) {
                    return span.kind == "diagram" &&
                           visual->cursor.position() >= span.visual.a &&
                           visual->cursor.position() <= span.visual.b;
                  }));
  actions["retryMermaid"]->setEnabled(prefs.mermaid &&
                                      VisualVisible(layoutState));
  const bool preview = visual->readOnly && focusWidget() == visual;
  for (auto* action : mutations) action->setEnabled(!preview);
  actions["cut"]->setEnabled(!preview && session.pos.a != session.pos.b);
  actions["copy"]->setEnabled(preview ? visual->cursor.hasSelection()
                                      : session.pos.a != session.pos.b);
}
void Window::Scroll(bool fromSource) {
  if (syncing || scrolling || !Paired(layoutState) ||
      !actions["syncScroll"]->isChecked())
    return;
  previewLeading = !fromSource;
  if (!visual->model.doc || displayed != session.revision) return;
  QScopedValueRollback lock(scrolling, true);
  if (fromSource) {
    visual->ScrollToSource(code->cursorForPosition({0, 0}).position());
  } else {
    auto* doc = code->document();
    int pos = qBound(0, visual->TopSource(), doc->characterCount() - 1);
    auto block = doc->findBlock(pos);
    doc->documentLayout()->blockBoundingRect(block);
    auto line = block.layout()->lineForTextPosition(pos - block.position());
    code->verticalScrollBar()->setValue(
        block.firstLineNumber() + (line.isValid() ? line.lineNumber() : 0));
  }
}
// Preserve an independent preview anchor across an insertion or replacement.
static int Relocate(int at, QStringView before, QStringView after) {
  if (before == after || !at) return at;
  int prefix = 0;
  while (prefix < at && prefix < before.size() && prefix < after.size() &&
         before[prefix] == after[prefix])
    ++prefix;
  if (prefix == at) return at;
  int a = before.size(), b = after.size();
  while (a > at && b > prefix && before[a - 1] == after[b - 1]) {
    --a;
    --b;
  }
  return a == at ? b : prefix;
}
void Window::StartDiagrams() {
  if (diagramBusy || !isVisible() || !VisualVisible(layoutState) ||
      !prefs.mermaid || displayed != session.revision ||
      visual->model.pendingDiagrams.isEmpty())
    return;
  diagramBusy = true;
  diagramCancel = std::make_shared<std::atomic_bool>(false);
  auto pending = visual->model.pendingDiagrams;
  const auto& positions = visual->model.pendingPositions;
  const int top = visual->TopSource();
  auto first = std::lower_bound(positions.begin(), positions.end(), top) -
               positions.begin();
  if (first > 0) --first;
  std::rotate(pending.begin(), pending.begin() + first, pending.end());
  // Show the current region first even if the document contains many diagrams.
  if (diagrams.isEmpty() && pending.size() > 8) pending.resize(8);
  diagramWorker.setFuture(QtConcurrent::run([pending, cancel = diagramCancel] {
    return BuildDiagrams(pending, false, cancel);
  }));
}
void Window::RetryDiagrams() {
  if (diagramCancel) diagramCancel->store(true);
  diagrams.clear();
  RefreshVisual();
}
void Window::EditDiagram(Selection block) {
  if (displayed != session.revision) return;
  Flush();
  SetLayout(EnsureMarkdown(layoutState));
  int start = session.text.body.indexOf('\n', block.a) + 1;
  int end = session.text.body.lastIndexOf('\n', block.b - 1);
  if (start <= 0 || end < start) return;
  session.pos = {start, end};
  Select();
  code->centerCursor();
  code->setFocus();
  Scroll(true);
  Update();
}
void Window::RefreshVisual() {
  refresh.stop();
  deadline.stop();
  resize_timer.stop();
  if (!VisualVisible(layoutState)) return;
  const bool paired = Paired(layoutState);
  const bool linked = paired && actions["syncScroll"]->isChecked();
  const bool followRight = linked && previewLeading;
  const bool fresh = counted == ~quint64(0);
  int anchor = 0;
  if (paired && !fresh) {
    anchor =
        linked && !followRight
            ? code->cursorForPosition({0, 0}).position()
            : Relocate(visual->TopSource(), displayedText, session.text.body);
  }
  // Only timers are queued. Snapshot, layout and installation run together
  // on the GUI thread, so no old document or geometry can finish later.
  scrolling = true;
  visual->paged = IsPaged(layoutState);
  visual->prefs = prefs;
  visual->zoom = zoom / 75.;
  auto data = Render(Snapshot(visual->paged));
  diagrams.removeIf(
      [&](auto it) { return !data.diagramSources.contains(it.key()); });
  status->clear();
  status->setToolTip(data.warnings.join("\n").toHtmlEscaped());
  if (!data.error.isEmpty() || !data.doc) {
    auto error = data.error.isEmpty() ? tr("Layout failed") : data.error;
    visual->Set({}, {});
    scrolling = false;
    if (!paired) SetLayout(Layout::M);
    previewLabel->setText(tr("Preview unavailable: %1").arg(error));
    status->setText(error);
    return;
  }
  if (!data.warnings.isEmpty())
    status->setText(tr("%1 warnings: %2")
                        .arg(data.warnings.size())
                        .arg(data.warnings.first()));
  previewLabel->setText(tr("Preview · read only"));
  if (!data.pendingDiagrams.isEmpty()) {
    diagramTimer.start(70);
    status->setText(tr("Rendering Mermaid…"));
  } else if (!data.diagramIssues.isEmpty())
    status->setText(data.diagramIssues.first().message);
  visual->Set(std::move(data), session.pos);
  displayed = session.revision;
  displayedText = session.text.body;
  emit diagramsChanged();
  if (paired) visual->ScrollToSource(anchor);
  scrolling = false;
  if (followRight) Scroll(false);
  if (!syncing) Update();
}
void Window::Show(bool source_changed) {
  Flush();
  syncing = true;
  status->clear();
  if (counted == ~quint64(0)) {
    diagrams.clear();
    if (diagramCancel) diagramCancel->store(true);
    visual->Set({}, {});
    displayedText.clear();
    displayed = ~quint64(0);
    visual->horizontalScrollBar()->setValue(0);
    visual->verticalScrollBar()->setValue(0);
  }
  if (SourceVisible(layoutState)) {
    if (source_changed && code->toPlainText() != session.text.body)
      code->setPlainText(session.text.body);
    RefreshOutline();
    if (source_changed) Select();
  }
  previewLeading = false;
  RefreshVisual();
  syncing = false;
  Update();
}
void Window::Select() {
  if (VisualEditable(layoutState)) {
    visual->Select(session.pos);
    return;
  }
  auto cursor = code->textCursor();
  cursor.setPosition(session.pos.a);
  cursor.setPosition(session.pos.b, QTextCursor::KeepAnchor);
  code->setTextCursor(cursor);
  code->ensureCursorVisible();
}
void Window::FocusEditor() {
  if (SourceVisible(layoutState))
    code->setFocus();
  else
    visual->setFocus();
}
void Window::SetLayout(Layout next) {
  const bool source = SourceVisible(next), pair = Paired(next);
  actions["mode0"]->setChecked(source);
  actions["mode1"]->setChecked(VisualVisible(next) && !IsPaged(next));
  actions["mode2"]->setChecked(IsPaged(next));
  if (layoutReady && next == layoutState) return;
  if (diagramCancel) diagramCancel->store(true);
  layoutReady = true;
  Flush();
  const bool keepSource = source && SourceVisible(layoutState);
  QWidget* findFocus = keepSource && find_bar->isAncestorOf(focusWidget())
                           ? focusWidget()
                           : nullptr;
  if (!source) find_bar->hide();
  syncing = true;
  layoutState = next;
  actions["outline"]->setEnabled(source);
  outline->setVisible(source && actions["outline"]->isChecked());
  actions["syncScroll"]->setEnabled(pair);
  visual->readOnly = pair;
  visual->setAttribute(Qt::WA_InputMethodEnabled, !pair);
  visual->setAccessibleName(pair ? tr("Preview · read only")
                                 : tr("Formatted document"));
  previewLabel->setVisible(pair);
  code->setVisible(source);
  panes->widget(1)->setVisible(VisualVisible(next));
  if (pair) panes->setSizes({ratio, 1000 - ratio});
  Show(!keepSource);
  if (findFocus)
    findFocus->setFocus();
  else
    FocusEditor();
  UpdateCommands();
}
void Window::Zoom(int n) {
  zoom = qBound(30, n, 300);
  auto f = prefs.style.code;
  f.setPointSizeF(f.pointSizeF() * zoom / 100.);
  code->setFont(f);
  static_cast<Source*>(code)->GutterSize(prefs.lines);
  if (layoutState == Layout::P) {
    visual->zoom = zoom / 75.;
    visual->ResizeScroll();
    visual->Reveal();
    Update();
  } else
    Show(false);
}
void Window::Apply() {
  if (diagramCancel) diagramCancel->store(true);
  diagrams.clear();
  qApp->styleHints()->setColorScheme(prefs.theme == 1 ? Qt::ColorScheme::Light
                                     : prefs.theme == 2
                                         ? Qt::ColorScheme::Dark
                                         : Qt::ColorScheme::Unknown);
  QStringList conflicts;
  for (const auto& id : prefs.ResolveShortcuts(defaults))
    conflicts.append(actions.value(id)->text());
  if (!conflicts.isEmpty())
    statusBar()->showMessage(tr("Shortcut conflict: %1 left unassigned. Review "
                                "Settings → Shortcuts.")
                                 .arg(conflicts.join(", ")),
                             15000);
  for (auto i = actions.begin(); i != actions.end(); ++i) {
    auto* action = i.value();
    action->setShortcut(prefs.keys.value(i.key()));
    if (!action->icon().isNull()) {
      auto key = action->shortcut().toString(QKeySequence::NativeText);
      action->setToolTip(key.isEmpty()
                             ? action->text()
                             : tr("%1 (%2)").arg(action->text(), key));
    }
  }
  code->setLineWrapMode(prefs.wrap ? QPlainTextEdit::WidgetWidth
                                   : QPlainTextEdit::NoWrap);
  if (prefs.recovery)
    backup.start(prefs.interval * 1000);
  else
    backup.stop();
  refreshHighlight();
  Zoom(zoom);
}
bool Window::ApplyFormatting(QString path, bool bom) {
  Flush();
  auto plan = FormatMarkdown(session.Snapshot(), prefs.formatRules);
  int left = SourceVisible(layoutState)
                 ? code->cursorForPosition({0, 0}).position()
                 : 0;
  int right =
      VisualVisible(layoutState)
          ? Relocate(visual->TopSource(), displayedText, session.text.body)
          : 0;
  auto error = session.Commit(plan.candidate, path, bom);
  if (!error.isEmpty()) {
    Error(error);
    return false;
  }
  if (session.text.body != plan.candidate.text.body)
    Show();
  else if (!plan.edits.isEmpty()) {
    Show();
    QScopedValueRollback guard(scrolling, true);
    if (SourceVisible(layoutState)) {
      auto block = code->document()->findBlock(plan.Map(left));
      code->document()->documentLayout()->blockBoundingRect(block);
      auto line = block.layout()->lineForTextPosition(plan.Map(left) -
                                                      block.position());
      code->verticalScrollBar()->setValue(
          block.firstLineNumber() + (line.isValid() ? line.lineNumber() : 0));
    }
    if (VisualVisible(layoutState)) visual->ScrollToSource(plan.Map(right));
  } else if (!path.isEmpty())
    Show(false);
  statusBar()->showMessage(
      plan.reason.isEmpty()
          ? tr("Formatting changes: %1").arg(plan.edits.size())
          : plan.reason,
      5000);
  return true;
}
void Window::Edit(Selection range, QString text, Selection next) {
  if (next.a < 0) {
    int p = range.start() + Text::Parse(text).body.size();
    next = {p, p};
  }
  session.Edit(range, text, next);
  Show();
}
void Window::Insert(QString text, bool external) {
  Flush();
  if (VisualEditable(layoutState)) {
    auto v = visual->Selected();
    if (!visual->model.Editable(v)) {
      if (Confirm(tr("This range cannot be edited without changing its markup. "
                     "Open it in Markdown?")))
        SetLayout(EnsureMarkdown(layoutState));
      return;
    }
    const auto& spans = visual->model.spans;
    auto code_span =
        std::find_if(spans.cbegin(), spans.cend(), [&](const Span& span) {
          return (span.kind == "code" || span.kind == "code_block") &&
                 span.source.a <= session.pos.start() &&
                 span.source.b >= session.pos.end();
        });
    if (code_span != spans.cend()) {
      if ((code_span->kind == "code" &&
           (text.contains('`') || text.contains('\n'))) ||
          code_span->WouldCloseFence(session.text.body, session.pos, text)) {
        if (Confirm(tr(
                "This input can close a code delimiter. Edit it in Markdown?")))
          SetLayout(EnsureMarkdown(layoutState));
        return;
      }
    }
    if (external) text = visual->model.LiteralPaste(session.pos, text);
    for (const auto& alert : visual->model.alerts) {
      if (v.start() < alert.Visual().a || v.end() > alert.Visual().b) continue;
      text.replace("\n", "\n> ");
      if (alert.first == alert.last) {
        int end = alert.source.b;
        if (alert.body.a == end)
          text.prepend("\n> ");
        else if (session.text.body[end - 1] == '>')
          text.prepend(' ');
        Edit({end, end}, text);
      } else {
        Edit(session.pos, text);
      }
      return;
    }
    if (code_span == spans.cend() && text == "\n") text = "\n\n";
    // A single alphanumeric inside a plain word cannot create a Markdown
    // delimiter. Retain the shaped document and let Qt reflow the changed
    // block.
    auto& data = visual->model;
    int p = session.pos.b;
    auto& s = session.text.body;
    if (data.alerts.isEmpty() && !external && text.size() == 1 &&
        text[0].isLetterOrNumber() && session.pos.a == p && p > 0 &&
        p + 1 < s.size() && s[p - 1].isLetterOrNumber() &&
        s[p].isLetterOrNumber() && !prefs.style.contents && !data.fallback &&
        v.a == v.b && diagrams.isEmpty() && data.pendingDiagrams.isEmpty()) {
      auto span = std::find_if(
          data.spans.begin(), data.spans.end(), [&](const Span& x) {
            return x.direct && x.kind == "text" && x.source.a < p &&
                   p < x.source.b && x.visual.a + p - x.source.a == v.a;
          });
      if (span != data.spans.end() &&
          visual->cursor.block().blockFormat().headingLevel() == 0) {
        session.Edit(session.pos, text, {p + 1, p + 1});
        auto shift = [](Selection& r, int at) {
          if (r.a >= at) ++r.a;
          if (r.b > at) ++r.b;
        };
        for (auto& x : data.spans) {
          shift(x.source, p);
          shift(x.visual, v.b);
        }
        for (auto& x : data.elements) shift(x.source, p);
        for (auto& f : data.formulas) {
          shift(f.source, p);
          shift(f.body, p);
        }
        pending = text;
        if (IsPaged(layoutState) && s.size() > 50000 &&
            !visual->cursor.currentTable()) {
          visual->PreviewInsertion(text);
          commit.start(0);
        } else
          Flush();
        return;
      }
    }
  }
  Edit(session.pos, text);
}
void Window::Flush() {
  if (pending.isEmpty()) return;
  commit.stop();
  visual->cursor.insertText(std::exchange(pending, QString()));
  visual->EndPreview();
  visual->ResizeScroll();
  visual->Reveal();
  Update();
}
void Window::Clipboard(int action) {
  auto* board = QApplication::clipboard();
  if (visual->readOnly && focusWidget() == visual) {
    if (action == 1 && displayed == session.revision) {
      auto selection = visual->Selected();
      for (const auto& a : visual->model.alerts) {
        if (selection.start() != a.Visual().a ||
            selection.end() != a.Visual().b)
          continue;
        auto text = session.text.body.mid(a.source.a, a.source.b - a.source.a);
        auto* mime = new QMimeData;
        mime->setData(mime_name, text.toUtf8());
        mime->setText(text);
        board->setMimeData(mime);
        return;
      }
      for (const auto& x : visual->model.spans) {
        if (x.kind != "diagram" || x.visual.a != selection.start() ||
            x.visual.b != selection.end())
          continue;
        auto text = session.text.body.mid(x.source.a, x.source.b - x.source.a);
        auto* mime = new QMimeData;
        mime->setData(mime_name, text.toUtf8());
        mime->setText(text);
        board->setMimeData(mime);
        return;
      }
    }
    if (action == 1 && visual->cursor.hasSelection())
      board->setText(visual->cursor.selection().toPlainText());
    return;
  }
  if (action == 2) {
    auto* mime = board->mimeData();
    if (!mime) return;
    if (mime->hasFormat(mime_name))
      Insert(QString::fromUtf8(mime->data(mime_name)));
    else if (mime->hasText())
      Insert(mime->text(), true);
    return;
  }
  auto sel = session.pos;
  if (!action && VisualEditable(layoutState) &&
      !visual->model.Editable(visual->Selected())) {
    if (Confirm(tr("This cut crosses protected markup. Edit it in Markdown?")))
      SetLayout(EnsureMarkdown(layoutState));
    return;
  }
  if (!action && VisualEditable(layoutState)) {
    for (const auto& span : visual->model.spans) {
      if (span.WouldCloseFence(session.text.body, sel, {})) {
        if (Confirm(tr(
                "This cut can close a code delimiter. Edit it in Markdown?")))
          SetLayout(EnsureMarkdown(layoutState));
        return;
      }
    }
  }
  if (VisualEditable(layoutState)) {
    for (auto& e : visual->model.elements)
      if ((e.kind == "link" || e.kind == "emph" || e.kind == "strong" ||
           e.kind == "strikethrough") &&
          visual->Selected().start() <= visual->model.ToView(e.source.a) &&
          visual->Selected().end() >= visual->model.ToView(e.source.b)) {
        sel = {qMin(sel.start(), e.source.a), qMax(sel.end(), e.source.b)};
      }
  }
  auto text = session.text.body.mid(sel.start(), sel.end() - sel.start());
  auto* mime = new QMimeData;
  mime->setData(mime_name, text.toUtf8());
  mime->setText(text);
  board->setMimeData(mime);
  if (!action) Edit(sel, {});
}
bool Window::eventFilter(QObject* object, QEvent* e) {
  if (object == code && e->type() == QEvent::PaletteChange) {
    QTimer::singleShot(0, this, [this] {
      refreshHighlight();
      if (VisualVisible(layoutState)) Show(false);
    });
  }
  if (!pending.isEmpty() &&
      (e->type() == QEvent::KeyPress || e->type() == QEvent::MouseButtonPress ||
       e->type() == QEvent::InputMethod || e->type() == QEvent::Wheel))
    Flush();
  // Keep the editing commands on the same action path even when the window
  // manager has not yet activated a newly exposed editor (notably WSLg).
  if (e->type() == QEvent::ShortcutOverride || e->type() == QEvent::KeyPress) {
    auto* key = static_cast<QKeyEvent*>(e);
    if (object == query || object == replacement) {
      const bool escape = key->key() == Qt::Key_Escape &&
                          key->modifiers() == Qt::NoModifier;
      const bool enter = object == query &&
                         (key->key() == Qt::Key_Return ||
                          key->key() == Qt::Key_Enter) &&
                         !(key->modifiers() & (Qt::ControlModifier |
                                               Qt::AltModifier | Qt::MetaModifier));
      if (escape || enter) {
        e->accept();
        if (e->type() == QEvent::KeyPress) {
          if (escape) {
            find_bar->hide();
            code->setFocus();
          } else {
            Navigate(key->modifiers() & Qt::ShiftModifier ? -1 : 1);
          }
        }
        return true;
      }
      // Keep clipboard and undo shortcuts local to the input field.
      return QMainWindow::eventFilter(object, e);
    }
    for (auto* action : actions)
      if (action->isEnabled() && !action->shortcut().isEmpty() &&
          action->shortcut() == QKeySequence(key->keyCombination())) {
        e->accept();
        if (e->type() == QEvent::KeyPress) action->trigger();
        return true;
      }
  }
  if (e->type() == QEvent::KeyPress && VisualEditable(layoutState)) {
    auto* k = static_cast<QKeyEvent*>(e);
    if (k->key() == Qt::Key_Tab || k->key() == Qt::Key_Backtab) {
      auto& c = visual->cursor;
      if (c.currentTable()) {
        c.movePosition(k->key() == Qt::Key_Tab ? QTextCursor::NextCell
                                               : QTextCursor::PreviousCell);
        visual->moved();
        visual->Reveal();
        return true;
      }
    }
  }
  return QMainWindow::eventFilter(object, e);
}
