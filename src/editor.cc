#include "editor.h"

#include <QActionGroup>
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
#include <QScrollBar>
#include <QSplitter>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStyleHints>
#include <QSyntaxHighlighter>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTextTable>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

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
              const bool hadFormulas = !formulas.empty();
              auto previous = std::move(lines);
              Analyze(d->toPlainText());
              // Qt automatically refreshes the edited block. Request a full
              // pass only when other lines may also have changed roles.
              const auto edited = d->findBlock(at).blockNumber();
              previous.remove(edited);
              const bool hasLine = lines.contains(edited);
              auto changed = lines.take(edited);
              const bool refresh =
                  hadFormulas || !formulas.empty() || previous != lines;
              if (hasLine) lines.insert(edited, std::move(changed));
              if (refresh && !pending) {
                pending = true;
                QTimer::singleShot(0, this, [this] {
                  pending = false;
                  rehighlight();
                });
              }
            });
    setDocument(d);
    Refresh();
  }
  void Refresh() {
    colors = config.Colors(
        false, editor->palette().color(QPalette::Base).lightness() < 128);
    if (languages != config.aliases || active != config.enabled)
      Analyze(document()->toPlainText());
    rehighlight();
  }

 private:
  QPlainTextEdit* editor;
  const listing::Config& config;
  listing::Palette colors;
  QHash<QString, QString> languages;
  bool active = false;
  QHash<int, QList<listing::Token>> lines;
  void Analyze(const QString& source) {
    languages = config.aliases;
    active = config.enabled;
    lines.clear();
    editor->setProperty("listingError", QString());
    if (!source.contains("```") && !source.contains("~~~")) {
      formulas =
          source.contains('$') ? FormulaRanges(source) : QList<Formula>{};
      return;
    }
    for (const auto& f : CodeFences(source, config, formulas)) {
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
  bool pending = false;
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
        QRegularExpression(R"(!?\[.*?\]\(.*?\)|`[^`]*`)"),
        QRegularExpression(R"(^ *<!-- pagebreak --> *$)")};
    static const QColor colors[]{"#4288ce", "#ba7760", "#348f83", "#9d68c7"};
    for (int i = 0; i < patterns.size(); ++i) {
      auto matches = patterns[i].globalMatch(line);
      while (matches.hasNext()) {
        auto m = matches.next();
        setFormat(m.capturedStart(), m.capturedLength(), colors[i]);
      }
    }
    for (; it != formulas.cend() && it->source.a < start + line.size(); ++it)
      setFormat(it->source.a - start, it->source.b - it->source.a, colors[3]);
  }
};
constexpr auto mime_name = "application/x-markpad-markdown-v1";
}  // namespace

Window::Window() {
  prefs.Load();
  resize(1140, 780);
  stack = new QStackedWidget;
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
  split->setFocusProxy(code);
  split->setChildrenCollapsible(false);
  split->addWidget(code);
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
  split->setStretchFactor(0, 1);
  split->setStretchFactor(1, 0);
  split->setSizes({860, 280});
  stack->addWidget(split);
  stack->addWidget(visual);
  auto* central = new QWidget;
  auto* layout = new QVBoxLayout(central);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);
  layout->addWidget(stack, 1);
  setCentralWidget(central);
  stats = new QLabel;
  status = new QLabel;
  status->setTextFormat(Qt::PlainText);
  statusBar()->addWidget(status, 1);
  statusBar()->addPermanentWidget(stats);
  resize_timer.setSingleShot(true);
  connect(&resize_timer, &QTimer::timeout, this, [this] {
    if (mode == 1) Show();
  });
  visual->reflow = [this] { resize_timer.start(80); };
  visual->moved = [this] {
    if (!syncing) {
      session.pos = visual->model.Range(visual->Selected());
      Update();
    }
  };
  visual->insert = [this](QString text) { Insert(text); };
  visual->activate = [this](int pos) { Activate(pos); };
  connect(code->document(), &QTextDocument::contentsChange, this,
          [this](int at, int removed, int added) {
            if (syncing || mode) return;
            QString text = code->toPlainText().mid(at, added);
            int end = at + text.size();
            session.Edit(
                {at, qMin(int(session.text.body.size()), at + removed)}, text,
                {end, end});
            Update();
          });
  auto remember = [this] {
    if (!syncing && !mode) {
      session.pos = {code->textCursor().anchor(),
                     code->textCursor().position()};
      Update();
    }
  };
  connect(code, &QPlainTextEdit::selectionChanged, this, remember);
  connect(code, &QPlainTextEdit::cursorPositionChanged, this, remember);
  connect(&backup, &QTimer::timeout, this, &Window::Recovery);
  Setup();
  actions["mode0"]->setChecked(true);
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
  Apply();
  Show();
}
void Window::Start(QString path) {
  if (!path.isEmpty())
    File(false, path);
  else
    Recover();
  code->setFocus();
}
QAction* Window::Add(QMenu* menu, QString id, QString title, QKeySequence key,
                     std::function<void()> fn, bool toolbar) {
  QAction* a = menu->addAction(title);
  a->setObjectName(id);
  a->setShortcut(key);
  a->setToolTip(title);
  actions.insert(id, a);
  defaults.insert(id, key);
  connect(a, &QAction::triggered, this, [this, fn] {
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
  Add(file, "print", tr("Print…"), QKeySequence::Print,
      [this] { Output("print"); });
  Add(file, "exit", tr("Exit"), QKeySequence("Ctrl+Q"), [this] { close(); });
  tools->addSeparator();
  auto* edit = menuBar()->addMenu(tr("&Edit"));
  Add(
      edit, "undo", tr("Undo"), QKeySequence::Undo,
      [this] {
        session.Undo();
        Show();
      },
      true);
  Add(
      edit, "redo", tr("Redo"), QKeySequence::Redo,
      [this] {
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
  auto* view = menuBar()->addMenu(tr("&View"));
  SetupOutline(view);
  SetupDiagnostics(view);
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
  auto* group = new QActionGroup(modeBar);
  const QStringList labels{tr("Markdown"), tr("WYSIWYG (Continuous layout)"),
                           tr("WYSIWYG (Page layout)")};
  for (int i = 0; i < 3; ++i) {
    auto* action = Add(modes, "mode" + QString::number(i), labels[i],
                       QKeySequence("Alt+" + QString::number(i + 1)),
                       [this, i] { Mode(i); });
    action->setCheckable(true);
    group->addAction(action);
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
    if (!syncing && !mode && actions["outline"]->isChecked()) {
      // Disable stale offsets until the new source has been parsed.
      outline->setEnabled(false);
      outline_timer.start();
    }
  });
  auto jump = [this](QTreeWidgetItem* item) {
    if (mode || !item || outline_timer.isActive()) return;
    auto cursor = code->textCursor();
    cursor.setPosition(item->data(0, Qt::UserRole).toInt());
    code->setTextCursor(cursor);
    code->centerCursor();
    code->setFocus();
  };
  connect(outline, &QTreeWidget::itemClicked, this, jump);
  connect(outline, &QTreeWidget::itemActivated, this, jump);
}

void Window::RefreshOutline() {
  outline_timer.stop();
  outline->setEnabled(true);
  if (mode || !actions["outline"]->isChecked()) return;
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
  setWindowTitle((session.path.isEmpty() ? tr("Untitled")
                                         : QFileInfo(session.path).fileName()) +
                 (session.Dirty() ? " *" : "") + " — Markpad");
  actions["undo"]->setEnabled(session.CanUndo());
  actions["redo"]->setEnabled(session.CanRedo());
  for (auto key : {"cut", "copy"})
    actions[key]->setEnabled(session.pos.a != session.pos.b);
  if (counted != session.revision) {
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
  if (mode == 2 && visual->model.doc) {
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
  input.darkCode =
      prefs.style.codeBackground &&
      (prefs.theme == 2 ||
       (!prefs.theme &&
        visual->palette().color(QPalette::Base).lightness() < 128));
  if (!paged) input.width = visual->ContinuousWidth();
  return input;
}
void Window::Show(bool source_changed) {
  Flush();
  syncing = true;
  status->clear();
  if (!mode) {
    if (source_changed && code->toPlainText() != session.text.body)
      code->setPlainText(session.text.body);
    RefreshOutline();
    Select();
  } else {
    visual->paged = mode == 2;
    visual->prefs = prefs;
    visual->zoom = zoom / 75.;
    auto data = Render(Snapshot(mode == 2));
    if (!data.error.isEmpty())
      status->setText(data.error);
    else if (!data.warnings.isEmpty())
      status->setText(tr("%1 warnings: %2")
                          .arg(data.warnings.size())
                          .arg(data.warnings.first()));
    status->setToolTip(data.warnings.join("\n").toHtmlEscaped());
    visual->Set(std::move(data), session.pos);
  }
  syncing = false;
  Update();
}
void Window::Select() {
  if (mode) {
    visual->Select(session.pos);
    return;
  }
  auto cursor = code->textCursor();
  cursor.setPosition(session.pos.a);
  cursor.setPosition(session.pos.b, QTextCursor::KeepAnchor);
  code->setTextCursor(cursor);
  code->ensureCursorVisible();
}
void Window::Mode(int n) {
  if (n) find_bar->hide();
  // Showing the splitter may reformat the still-hidden source document.
  // Ignore its notifications until Show has installed the current revision.
  syncing = true;
  mode = n;
  actions["outline"]->setEnabled(!mode);
  for (int i = 0; i < 3; ++i)
    actions["mode" + QString::number(i)]->setChecked(n == i);
  stack->setCurrentIndex(n ? 1 : 0);
  Show();
  stack->currentWidget()->setFocus();
}
void Window::Zoom(int n) {
  zoom = qBound(30, n, 300);
  auto f = prefs.style.code;
  f.setPointSizeF(f.pointSizeF() * zoom / 100.);
  code->setFont(f);
  static_cast<Source*>(code)->GutterSize(prefs.lines);
  if (mode == 2) {
    visual->zoom = zoom / 75.;
    visual->ResizeScroll();
    visual->Reveal();
    Update();
  } else
    Show(false);
}
void Window::Apply() {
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
  if (mode) {
    auto v = visual->Selected();
    if (!visual->model.Editable(v)) {
      if (Confirm(tr("This range cannot be edited without changing its markup. "
                     "Open it in Markdown?")))
        Mode(0);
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
          Mode(0);
        return;
      }
    } else if (text == "\n")
      text = "\n\n";
    if (external) text = visual->model.LiteralPaste(session.pos, text);
    // A single alphanumeric inside a plain word cannot create a Markdown
    // delimiter. Retain the shaped document and let Qt reflow the changed
    // block.
    auto& data = visual->model;
    int p = session.pos.b;
    auto& s = session.text.body;
    if (!external && text.size() == 1 && text[0].isLetterOrNumber() &&
        session.pos.a == p && p > 0 && p + 1 < s.size() &&
        s[p - 1].isLetterOrNumber() && s[p].isLetterOrNumber() &&
        !prefs.style.contents && !data.fallback && v.a == v.b) {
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
        if (mode == 2 && s.size() > 50000 && !visual->cursor.currentTable()) {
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
  if (!action && mode && !visual->model.Editable(visual->Selected())) {
    if (Confirm(tr("This cut crosses protected markup. Edit it in Markdown?")))
      Mode(0);
    return;
  }
  if (!action && mode) {
    for (const auto& span : visual->model.spans) {
      if (span.WouldCloseFence(session.text.body, sel, {})) {
        if (Confirm(tr(
                "This cut can close a code delimiter. Edit it in Markdown?")))
          Mode(0);
        return;
      }
    }
  }
  if (mode) {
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
      if (mode) Show(false);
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
  if (e->type() == QEvent::KeyPress && mode) {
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
