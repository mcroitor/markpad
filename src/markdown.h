#pragma once

#include <QFont>
#include <QImage>
#include <QPageLayout>
#include <QSet>
#include <QTextBlock>
#include <QTextDocument>
#include <array>
#include <memory>

#include "diagrams.h"
#include "docx/docx.h"
#include "highlights.h"
#include "session.h"

enum class FormulaFont { Normal, Bold, Italic, BoldItalic };
struct Style {
  listing::Config highlights;
  QPageLayout page{QPageSize(QPageSize::A4), QPageLayout::Portrait,
                   QMarginsF(20, 20, 20, 20), QPageLayout::Millimeter};
  std::array<QFont, 7> fonts;
  QFont code;
  QFont codeBlock;
  bool codeBorder = false, codeBackground = false;
  QColor codeBorderColor{"#808080"};
  int codePadding = 8;
  int formulaSize = 11;
  FormulaFont formulaFont = FormulaFont::Normal;
  int spacing = 6, leading = 115, indent = 0;
  Qt::Alignment alignment = Qt::AlignLeft;
  bool numbers = false, contents = false;
  struct MarginText {
    bool enabled = false;
    QString text;
  };
  MarginText header, footer;
  bool MarginFits(bool top) const;
  Style();
};

struct Span {
  Selection source, visual;
  QString kind;
  bool direct = false;
  bool fenced = false;
  bool WouldCloseFence(const QString& source_text, Selection range,
                       const QString& replacement) const;
};
struct Formula {
  Selection source, body;
  QString error;
  bool display = false;
  bool compact = false;
  int errorPosition = -1;
};
enum class AlertKind { None, Note, Tip, Important, Warning, Caution };
struct Alert {
  AlertKind kind = AlertKind::None;
  Selection source, markerLine, token, body;
  QTextBlock first, last;
  Selection Visual() const {
    return {first.position(), last.position() + last.length() - 1};
  }
};
QString AlertTitle(AlertKind kind);
QColor AlertColor(AlertKind kind, bool dark);
QList<Alert> MarkdownAlerts(const QString& source);
// Half-open UTF-16 positions in the exact source snapshot passed to AnalyzeSource.
struct SourceRun {
  int begin, end;
  bool bold, italic;
  bool link = false, url = false;
  bool operator==(const SourceRun&) const = default;
};
struct SourceAnalysis {
  QList<SourceRun> runs;
  // Zero-based, single-line top-level paragraphs without shared definitions.
  QSet<int> independent;
  QList<Formula> formulas;
  QList<Alert> alerts;
  QList<listing::Fence> fences;
};
SourceAnalysis AnalyzeSource(const QString& source, const listing::Config& config);
bool ChangeAlert(Session& session, AlertKind kind);
struct Rendered {
  QList<Alert> alerts;
  struct DiagramIssue {
    Selection source;
    QString message;
    bool suggestion = false;
  };
  QList<DiagramIssue> diagramIssues;
  QStringList pendingDiagrams;
  QList<int> pendingPositions;
  QSet<QString> diagramSources;
  std::unique_ptr<QTextDocument> doc;
  struct CodeBlock {
    QTextBlock first, last;
    bool colored = false;
    listing::FenceKind kind = listing::FenceKind::Code;
    listing::Presentation presentation = listing::Presentation::Listing;
    QList<listing::Line> sourceLines{};
  };
  QList<CodeBlock> codeBlocks;
  bool darkCode = false;
  QString listingError;
  QList<Span> spans;
  QList<Formula> formulas;
  QList<Span> elements;
  QStringList warnings;
  QString html;
  QString error;
  int fallback = 0;
  int ToView(int source) const;
  int ToSource(int view, bool left = false) const;
  Selection Range(Selection visual) const;
  bool Editable(Selection visual) const;
  QString LiteralPaste(Selection source, const QString& text) const;
};
struct Input {
  QString source, path;
  Style style;
  QSet<QString> allowed;
  int width = 0;  // zero = paginated, otherwise continuous width in points
  bool export_html = false;
  bool separators = false;
  bool paper = false, darkCode = false;
  bool mermaid = false;
  Diagrams diagrams{};
  bool monochrome = false;
  docx::Parts assets{};
};
docx::Result ExportWord(Input input, Cancellation cancel = {});
docx::Result ImportWord(QString file, Cancellation cancel = {});
QList<listing::Fence> CodeFences(const QString& source,
                                 const listing::Config& config,
                                 QList<Formula>& formulas);
Rendered Render(const Input& input);
Rendered RenderOutput(Input input, Cancellation cancel = {});
struct OutlineEntry {
  enum Kind { Heading, Table, Image, Link } kind;
  QString label, destination;
  int level, end;
};
QList<OutlineEntry> DocumentOutline(const QString& source);
struct Diagnostic {
  enum Rule {
    UnclosedFence,
    HeadingJump,
    MissingReference,
    ExtraCells,
    Mermaid,
    MissingH1,
    MisplacedH1,
    DuplicateH1
  } rule;
  enum Severity { Warning, Suggestion } severity;
  Selection source;  // Half-open UTF-16 range in the normalized source.
  int line, column;  // One-based, column counts Unicode scalars.
  QString message;
};
QList<Diagnostic> MarkdownDiagnostics(const QString& source);
QList<Formula> FormulaRanges(const QString& source);
struct MathResult {
  QImage image;
  int width = 0, height = 0, baseline = 0;
  QString error;
  int offset = -1;
  QString Diagnostic(int start = 0) const;
};
MathResult Math(const QString& body, bool display, FormulaFont font);
QString EscapeMarkdown(QString text);
QString PageBreakEdit(const QString& source, Selection sel);
void DrawPageFurniture(QPainter& painter, const Style& style,
                       const QRectF& content, int page);
void DrawAlerts(QPainter& painter, QTextDocument& doc, QRectF clip,
                bool mono = false);
void DrawPage(QPainter& painter, QTextDocument& doc, const Style& style,
              int page);
