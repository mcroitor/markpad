#pragma once

#include <QFont>
#include <QImage>
#include <QPageLayout>
#include <QSet>
#include <QTextDocument>
#include <array>
#include <memory>

#include "session.h"

struct Style {
  QPageLayout page{QPageSize(QPageSize::A4), QPageLayout::Portrait,
                   QMarginsF(20, 20, 20, 20), QPageLayout::Millimeter};
  std::array<QFont, 7> fonts;
  QFont code;
  QFont codeBlock;
  int formulaSize = 11;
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
};
struct Rendered {
  std::unique_ptr<QTextDocument> doc;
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
};
Rendered Render(const Input& input);
struct OutlineEntry {
  enum Kind { Heading, Table, Image, Link } kind;
  QString label, destination;
  int level, end;
};
QList<OutlineEntry> DocumentOutline(const QString& source);
QImage Math(const QString& body, QString& error, double& baseline);
QString EscapeMarkdown(QString text);
QString PageBreakEdit(const QString& source, Selection sel);
void DrawPageFurniture(QPainter& painter, const Style& style,
                       const QRectF& content, int page);
void DrawPage(QPainter& painter, QTextDocument& doc, const Style& style,
              int page);
