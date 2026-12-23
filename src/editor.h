#pragma once

#include <QAbstractScrollArea>
#include <QFutureWatcher>
#include <QMainWindow>
#include <QPlainTextEdit>
#include <QSettings>
#include <QTimer>
#include <functional>

#include "format.h"
#include "markdown.h"

class QSplitter;
enum class Layout { M, C, P, MC, MP };
enum class ViewAction { Markdown, Continuous, Paged };
constexpr bool SourceVisible(Layout l) {
  return l != Layout::C && l != Layout::P;
}
constexpr bool VisualVisible(Layout l) { return l != Layout::M; }
constexpr bool VisualEditable(Layout l) { return !SourceVisible(l); }
constexpr bool IsPaged(Layout l) { return l == Layout::P || l == Layout::MP; }
constexpr bool Paired(Layout l) { return SourceVisible(l) && VisualVisible(l); }
constexpr Layout EnsureMarkdown(Layout l) {
  return SourceVisible(l) ? l : IsPaged(l) ? Layout::MP : Layout::MC;
}
constexpr Layout Toggle(Layout l, ViewAction action) {
  using enum Layout;
  constexpr Layout transitions[][3] = {
      {M, MC, MP}, {MC, C, P}, {MP, C, P}, {C, M, MP}, {P, MC, M}};
  return transitions[int(l)][int(action)];
}
class QLabel;
class QPrinter;
class QPagedPaintDevice;
bool PaintPages(QPagedPaintDevice& device, QTextDocument& doc,
                const Style& style, double fit,
                const std::function<bool(int)>& cancelled = {});
class QToolBar;
class QMenu;
class QLineEdit;
class QCheckBox;
class QPushButton;
class QTreeWidget;

struct Preferences {
  Style style;
  bool formatOnSave = false;
  bool mermaid = true;
  FormatRules formatRules{true, true, true, true};
  bool recovery = true, wrap = true, lines = true;
  int interval = 60, theme = 0;
  std::array<bool, 4> marks{};
  QMap<QString, QKeySequence> keys;
  void Load();
  QStringList ResolveShortcuts(const QMap<QString, QKeySequence>& defaults);
  void Store() const;
};

class Surface : public QAbstractScrollArea {
  Q_OBJECT
 public:
  Surface();
  Rendered model;
  QTextCursor cursor;
  double zoom = 1;
  bool paged = false, readOnly = false, resizing = false;
  int TopSource() const;
  void ScrollToSource(int position);
  Preferences prefs;
  std::function<void()> moved, reflow;
  std::function<void(QString)> insert;
  std::function<void(int)> activate;
  std::function<void(int)> editAlert;
  std::function<void(Selection)> editDiagram;
  void Set(Rendered data, Selection pos);
  void Select(Selection pos);
  void Reveal();
  void PreviewInsertion(QString text);
  void EndPreview();
  void ResizeScroll();
  int ContinuousWidth() const;
  Selection Selected() const;
  int Hit(QPointF point, Qt::HitTestAccuracy accuracy = Qt::FuzzyHit) const;
  QRectF Caret() const;
  QVariant inputMethodQuery(Qt::InputMethodQuery query) const override;

 protected:
  void paintEvent(QPaintEvent*) override;
  void resizeEvent(QResizeEvent*) override;
  void mousePressEvent(QMouseEvent*) override;
  void mouseMoveEvent(QMouseEvent*) override;
  void mouseDoubleClickEvent(QMouseEvent*) override;
  void keyPressEvent(QKeyEvent*) override;
  void inputMethodEvent(QInputMethodEvent*) override;
  bool viewportEvent(QEvent*) override;

 private:
  QPointF Origin(int page) const;
  int PageStride() const;
  QImage preview;
  QPointF preview_origin;
};

class Window : public QMainWindow {
  Q_OBJECT
 public:
  Window();
  ~Window() override;
  void Start(QString path);
  const Session& Document() const { return session; }
  Input OutputSnapshot(bool html = false) const;

 signals:
  void documentRevisionChanged();
  void diagramsChanged();

 protected:
  void closeEvent(QCloseEvent*) override;
  bool eventFilter(QObject*, QEvent*) override;

 private:
  Session session;
  Preferences prefs;
  QPlainTextEdit* code;
  std::function<void()> refreshHighlight;
  QTreeWidget* outline;
  QTimer outline_timer;
  void SetupOutline(QMenu* view);
  void RefreshOutline();
  void SetupDiagnostics(QMenu* view);
  Surface* visual;
  QSplitter* panes;
  QLabel* previewLabel;
  QToolBar* tools;
  QLabel *stats, *status;
  QSettings store;
  QTimer backup, resize_timer, commit;
  QString pending;
  void Flush();
  quint64 counted = ~quint64(0);
  QString totals;
  Layout layoutState = Layout::M;
  int zoom = 100, ratio = 500;
  bool scrolling = false, layoutReady = false;
  bool previewLeading = false;
  QTimer refresh, deadline;
  QTimer diagramTimer;
  QFutureWatcher<Diagrams> diagramWorker;
  Cancellation diagramCancel;
  Diagrams diagrams;
  bool diagramBusy = false;
  void StartDiagrams();
  void EditDiagram(Selection block);
  void RetryDiagrams();
  quint64 displayed = ~quint64(0);
  QString displayedText;
  QList<QAction*> mutations;
  void Scroll(bool fromSource);
  void RefreshVisual();
  void UpdateCommands();
  void FocusEditor();
  bool syncing = false;
  QSet<QString> allowed;
  QMap<QString, QAction*> actions;
  QMap<QString, QKeySequence> defaults;
  Input Snapshot(bool paged = true) const;
  void Setup();
  QWidget *find_bar, *replace_row;
  QLineEdit *query, *replacement;
  QCheckBox* match_case;
  QLabel* match_count;
  QPushButton *previous_match, *next_match, *replace_one, *replace_all;
  QList<Selection> matches;
  quint64 match_revision = ~quint64(0);
  int current_match = -1, search_start = 0;
  void SetupFind(QMenu* menu);
  void OpenFind(bool replace);
  void ResetFind();
  void UpdateMatches();
  void Navigate(int direction);
  void Replace(bool all);
  QAction* Add(QMenu*, QString id, QString title, QKeySequence key,
               std::function<void()> fn, bool toolbar = false);
  void Settings();
  void Apply();
  void Update();
  void Show(bool source_changed = true);
  void Select();
  void SetLayout(Layout next);
  void Zoom(int n);
  void Edit(Selection r, QString replacement, Selection next = {-1, -1});
  void Insert(QString text, bool external = false);
  void Clipboard(int action);
  void Format(QString cmd);
  void Equation(int pos, bool display = false);
  void Activate(int pos);
  void Table(QString cmd);
  void File(bool create, QString file = {});
  void Word(bool importing, QString file = {});
  bool WordReport(QString confirm = {});
  QString wordReport;
  QMenu* recent;
  static constexpr int recentLimit = 5;
  void UpdateRecent(QString path = {});
  bool Save(bool as);
  bool ApplyFormatting(QString path = {}, bool bom = false);
  bool Abandon();
  void Recovery();
  void Remember();
  void Recover();
  void Output(QString type);
  void Error(QString text);
  bool Confirm(QString text);
};
