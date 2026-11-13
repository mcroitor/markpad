#ifndef MARKPAD_SRC_CONTINUOUS_EDITOR_H_
#define MARKPAD_SRC_CONTINUOUS_EDITOR_H_

#include <QWidget>
#include <optional>
#include <vector>

#include "document_session.h"
#include "markdown_document.h"
#include "settings.h"
#include "page_text_edit.h"

class QLabel;
class QTextDocument;
class QTextEdit;
class QTextCursor;
class QTextCharFormat;
class QTextTable;

namespace markpad {

class PageTextEdit;
class PageCanvas;

class ContinuousEditor final : public QWidget {
  Q_OBJECT

 public:
  explicit ContinuousEditor(QWidget* parent = nullptr);
  QTextEdit* editor() const { return editor_; }
  PageCanvas* canvas() const { return canvas_; }
  QWidget* inputWidget() const;
  void focusInput();
  QString render(const DocumentSnapshot& snapshot);
  QTextDocument* ensureProjection(const DocumentSnapshot& snapshot,
                                  QString* error);
  const DocumentToken& token() const { return token_; }
  markdown::ParseResult apply(const markdown::EditCommand& command) const;
  std::optional<qsizetype> sourcePosition(int position,
                                          bool forward = true) const;
  int viewPosition(qsizetype source, bool* exact) const;
  std::optional<size_t> headingNode() const;
  std::optional<size_t> taskNode() const;
  bool taskChecked() const;
  struct InlineState {
    std::optional<markdown::ToggleInlineStyle> command;
    bool checked = false;
    QString reason;
  };
  InlineState inlineState(markdown::InlineStyle style) const;
  void toggleInlineStyle(markdown::InlineStyle style);
  struct StructuralState {
    std::optional<markdown::EditCommand> command;
    bool checked = false;
    QString reason;
  };
  StructuralState blockquoteState() const;
  StructuralState listState(bool ordered) const;
  void toggleBlockquote();
  void changeListKind(bool ordered);
  enum class TableAction {
    kInsertRowAbove,
    kInsertRowBelow,
    kRemoveRow,
    kInsertColumnLeft,
    kInsertColumnRight,
    kRemoveColumn,
    kAlignLeft,
    kAlignCenter,
    kAlignRight,
    kRemoveTable
  };
  bool tableActionEnabled(TableAction action) const;
  void applyTableAction(TableAction action);
  bool blockInsertionEnabled() const;
  bool tableCreationEnabled() const;
  void insertTable(size_t columns = 2, size_t bodyRows = 1);
  void insertHorizontalRule();
  void insertFencedCode();
  bool linkCreationEnabled() const;
  void insertLink(const QString& url);
  bool imageCreationEnabled() const;
  void insertImage(const QString& src);
  void explainCursorMapping(bool exact);
  void setPaged(bool paged);
  bool paged() const { return paged_; }
  void setPageSetup(const PageSetup& setup);
  PageSetup pageSetup() const { return pageSetup_; }
  void setPageZoom(qreal zoom);
  qreal pageZoom() const { return pageZoom_; }
  void setWysiwygStyle(const WysiwygStyle& style) { style_ = style; }
  void setNormalLineWrapMode(QTextEdit::LineWrapMode mode);
  void setShowSpecialCharacters(bool show);
  bool showSpecialCharacters() const { return showSpecialCharacters_; }
  int pageCount() const;
  int currentPage() const;
  QString layoutWarning() const;

 signals:
  void commandRequested(const markpad::DocumentToken& token,
                        const markpad::markdown::EditCommand& command,
                        int cursor);
  void errorOccurred(const QString& message);
  void noticeMessage(const QString& message);

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  struct Run {
    size_t node;
    int start;
    int length;
  };
  struct CodeRun {
    size_t node;
    int start;
    int length;
  };
  struct CodeSpanRun {
    size_t node;
    int start;
    int length;
  };
  struct TableRun {
    QTextTable* widget;
    size_t node;
  };
  struct EmptyCellRun {
    size_t node;
    int start;
  };
  struct BreakRun {
    size_t node;
    int start;
    int length;
  };
  struct MarkerRun {
    size_t item;
    int start;
    int length;
  };
  struct TableContext {
    size_t node;
    int row;
    int column;
    int rows;
    int columns;
  };
  struct Context {
    int start;
    int end;
    std::optional<size_t> heading;
    std::optional<size_t> task;
    size_t block;
    std::optional<size_t> list;
    std::optional<size_t> quote;
  };
  struct Change {
    int position;
    int removed;
    int added;
  };
  void renderBlock(size_t node, QTextCursor& cursor, int depth = 0,
                   QString prefix = {}, std::optional<size_t> task = {},
                   std::optional<size_t> list = {},
                   std::optional<size_t> quote = {},
                   std::optional<size_t> item = {});
  void renderCodeBlock(size_t node, QTextCursor& cursor, int depth,
                       std::optional<size_t> list,
                       std::optional<size_t> quote);
  void renderTable(size_t node, QTextCursor& cursor, int depth);
  void renderHorizontalRule(QTextCursor& cursor, int depth);
  size_t insertionPosition() const;
  struct LinkSelection {
    size_t node;
    markdown::SourceRange range;
  };
  std::optional<LinkSelection> linkSelection() const;
  std::optional<TableContext> tableContext() const;
  std::optional<markdown::EditCommand> tableCommand(
      const TableContext& context, TableAction action) const;
  void renderInline(size_t node, QTextCursor& cursor, QTextCharFormat format,
                    bool allowEditing = true);
  void beginBlock(QTextCursor& cursor, int depth, bool justify = false);
  void opaque(QTextCursor& cursor, const QString& label, int depth,
              std::optional<size_t> block = {},
              std::optional<size_t> list = {},
              std::optional<size_t> quote = {});
  void changed();
  void restore(const QString& reason);
  void syncCursorToCanvas();
  void syncCursorToEditor();
  const Context* context() const;

  PageTextEdit* editor_;
  PageCanvas* canvas_;
  std::optional<markdown::Document> document_;
  DocumentToken token_;
  std::vector<Run> runs_;
  std::vector<CodeRun> codeRuns_;
  std::vector<CodeSpanRun> codeSpanRuns_;
  std::vector<TableRun> tableRuns_;
  std::vector<EmptyCellRun> emptyCellRuns_;
  std::vector<BreakRun> breakRuns_;
  std::vector<MarkerRun> markerRuns_;
  std::vector<Context> contexts_;
  std::vector<bool> mappedBlocks_;
  std::optional<Change> change_;
  QString renderedText_;
  bool rendering_ = false;
  bool firstBlock_ = true;
  bool paged_ = false;
  bool syncingCursor_ = false;
  bool showSpecialCharacters_ = false;
  PageSetup pageSetup_;
  qreal pageZoom_ = 1.0;
  WysiwygStyle style_;
};

}  // namespace markpad

#endif  // MARKPAD_SRC_CONTINUOUS_EDITOR_H_
