#include <QAction>
#include <QDockWidget>
#include <QFutureWatcher>
#include <QLabel>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QtConcurrentRun>
#include <algorithm>

#include "editor.h"

namespace {
class DiagnosticsPanel final : public QDockWidget {
 public:
  DiagnosticsPanel(Window* window, std::function<void(Selection)> jump)
      : QDockWidget(tr("Diagnostics"), window), owner(window) {
    setObjectName("diagnosticsPanel");
    setAllowedAreas(Qt::BottomDockWidgetArea | Qt::TopDockWidgetArea);
    auto* body = new QWidget;
    auto* layout = new QVBoxLayout(body);
    layout->setContentsMargins(4, 0, 4, 4);
    summary = new QLabel;
    layout->addWidget(summary);
    rows = new QTreeWidget;
    rows->setObjectName("diagnosticsList");
    rows->setAccessibleName(tr("Markdown diagnostics"));
    rows->setRootIsDecorated(false);
    rows->setUniformRowHeights(true);
    rows->setAlternatingRowColors(true);
    rows->setHeaderLabels(
        {tr("Severity"), tr("Line:column"), tr("Source"), tr("Message")});
    rows->setColumnWidth(2, 220);
    layout->addWidget(rows);
    setWidget(body);
    setFocusPolicy(Qt::StrongFocus);
    debounce.setSingleShot(true);
    connect(&debounce, &QTimer::timeout, this, [this] { Check(); });
    connect(&worker, &QFutureWatcherBase::finished, this, [this] {
      busy = false;
      if (isHidden()) return;
      if (requested != running) {
        if (!debounce.isActive()) Check();
        return;
      }
      markdown = worker.result();
      Refresh();
    });
    auto activate = [this, jump](QTreeWidgetItem* item) {
      if (!item || !rows->isEnabled() || requested != running ||
          owner->Document().revision != revision)
        return;
      jump({item->data(0, Qt::UserRole).toInt(),
            item->data(0, Qt::UserRole + 1).toInt()});
    };
    connect(rows, &QTreeWidget::itemClicked, this, activate);
    connect(rows, &QTreeWidget::itemActivated, this, activate);
  }

  ~DiagnosticsPanel() override { worker.waitForFinished(); }

  QList<Diagnostic> diagrams;
  void Refresh() {
    if (isHidden() || busy || debounce.isActive() || requested != running ||
        owner->Document().revision != revision)
      return;
    auto all = markdown + diagrams;
    std::stable_sort(all.begin(), all.end(),
                     [](const Diagnostic& a, const Diagnostic& b) {
                       return a.source.a < b.source.a;
                     });
    Populate(all);
  }

  void Invalidate(int delay = 250) {
    ++requested;
    debounce.stop();
    if (isHidden()) return;
    rows->setEnabled(false);
    summary->setText(tr("Checking Markdown…"));
    debounce.start(delay);
  }

 private:
  Window* owner;
  QTreeWidget* rows;
  QLabel* summary;
  QTimer debounce;
  QFutureWatcher<QList<Diagnostic>> worker;
  quint64 requested = 0, running = 0, revision = 0;
  bool busy = false;
  QList<Diagnostic> markdown;

  void Check() {
    if (busy || isHidden()) return;
    // One worker at a time. Edits and document replacements invalidate its
    // generation even if the new document has the same revision number.
    running = requested;
    revision = owner->Document().revision;
    busy = true;
    worker.setFuture(
        QtConcurrent::run(MarkdownDiagnostics, owner->Document().text.body));
  }

  void Populate(const QList<Diagnostic>& results) {
    rows->setUpdatesEnabled(false);
    rows->clear();
    int warnings = 0;
    const auto& source = owner->Document().text.body;
    for (const auto& d : results) {
      bool warning = d.severity == Diagnostic::Warning;
      warnings += warning;
      auto excerpt =
          source.mid(d.source.a, d.source.b - d.source.a).simplified();
      auto* item =
          new QTreeWidgetItem(rows, {warning ? tr("Warning") : tr("Suggestion"),
                                     QString("%1:%2").arg(d.line).arg(d.column),
                                     excerpt, d.message});
      item->setData(0, Qt::UserRole, d.source.a);
      item->setData(0, Qt::UserRole + 1, d.source.b);
      item->setToolTip(2, excerpt.toHtmlEscaped());
      item->setToolTip(3, d.message.toHtmlEscaped());
    }
    rows->setUpdatesEnabled(true);
    rows->setEnabled(true);
    if (!results.isEmpty() && hasFocus()) {
      rows->setCurrentItem(rows->topLevelItem(0));
      rows->setFocus();
    }
    summary->setText(results.isEmpty() ? tr("No Markdown issues found.")
                                       : tr("Warnings: %1   Suggestions: %2")
                                             .arg(warnings)
                                             .arg(results.size() - warnings));
  }
};
}  // namespace

void Window::SetupDiagnostics(QMenu* view) {
  auto* panel = new DiagnosticsPanel(this, [this](Selection range) {
    Flush();
    SetLayout(EnsureMarkdown(layoutState));
    session.pos = range;
    Select();
    code->centerCursor();
    Scroll(true);
    code->setFocus();
    Update();
  });
  addDockWidget(Qt::BottomDockWidgetArea, panel);
  connect(
      this, &Window::diagramsChanged, panel,
      [this, panel] {
        if (panel->diagrams.isEmpty() && visual->model.diagramIssues.isEmpty())
          return;
        panel->diagrams.clear();
        if (displayed == session.revision && prefs.mermaid) {
          for (const auto& issue : visual->model.diagramIssues) {
            auto before = QStringView(session.text.body).left(issue.source.a);
            int line = before.count('\n') + 1;
            int column = before.mid(before.lastIndexOf('\n') + 1)
                             .toString()
                             .toUcs4()
                             .size() +
                         1;
            panel->diagrams.append({Diagnostic::Mermaid,
                                    issue.suggestion ? Diagnostic::Suggestion
                                                     : Diagnostic::Warning,
                                    issue.source, line, column, issue.message});
          }
        }
        panel->Refresh();
      },
      Qt::QueuedConnection);
  panel->hide();
  auto* action = Add(view, "diagnostics", tr("Diagnostics"), QKeySequence("F8"),
                     [this, panel] {
                       panel->setVisible(actions["diagnostics"]->isChecked());
                       if (panel->isVisible()) panel->setFocus();
                     });
  action->setCheckable(true);
  connect(panel, &QDockWidget::visibilityChanged, this,
          [panel, action](bool shown) {
            action->setChecked(shown);
            panel->Invalidate(0);
          });
  connect(this, &Window::documentRevisionChanged, panel, [this, panel] {
    if (displayed != session.revision || !VisualVisible(layoutState))
      panel->diagrams.clear();
    panel->Invalidate();
  });
}
