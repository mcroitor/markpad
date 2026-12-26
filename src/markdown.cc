#include "markdown.h"

#include <cmark-gfm-core-extensions.h>
#include <texrender/render.h>

#include <QAbstractTextDocumentLayout>
#include <QBitArray>
#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QImageReader>
#include <QMap>
#include <QPainter>
#include <QRegularExpression>
#include <QSvgRenderer>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextTable>
#include <QUrl>
#include <QXmlStreamReader>
#include <algorithm>
#include <mutex>
#include <tuple>

#include "format.h"

using Node = cmark_node;
QString AlertTitle(AlertKind kind) {
  static const QString names[]{"",          "Note",    "Tip",
                               "Important", "Warning", "Caution"};
  return names[int(kind)];
}
QColor AlertColor(AlertKind kind, bool dark) {
  static const char* light[]{"",        "#145da8", "#137339",
                             "#7141ad", "#885500", "#b32431"};
  static const char* night[]{"",        "#94caff", "#7be398",
                             "#d3afff", "#ffce76", "#ff989d"};
  return QColor((dark ? night : light)[int(kind)]);
}
namespace {
constexpr double alertBar = 2.5, alertInset = alertBar + 8;
QString AlertIcon(AlertKind kind, QString ink) {
  static const char* paths[]{
      "",
      "M10 1a9 9 0 1 0 0 18a9 9 0 1 0 0-18 M10 5v.5 M9 9h1v5 M8 14h4",
      "M7 14C7 11 4 11 4 7a6 6 0 1 1 12 0c0 4-3 4-3 7z M8 17h4 M9 19h2",
      "M2 2h16v13h-7l-5 4v-4H2z M10 5v4 M10 12v.2",
      "M10 1L19 18H1z M10 7v4 M10 14v.3",
      "M6 1h8l5 5v8l-5 5H6l-5-5V6z M6 10h8"};
  return QString(
             "<svg xmlns=\"http://www.w3.org/2000/svg\" aria-hidden=\"true\" "
             "viewBox=\"0 0 20 20\" width=\"20\" height=\"20\"><path "
             "fill=\"none\" stroke=\"%1\" stroke-width=\"1.7\" "
             "stroke-linejoin=\"round\" stroke-linecap=\"round\" "
             "d=\"%2\"/></svg>")
      .arg(ink, paths[int(kind)]);
}
QString AlertStyles() {
  QString css =
      "<style>.markdown-alert{border-left:2.5pt solid var(--ink);"
      "padding-left:8pt;margin:1em 0}.markdown-alert-title{font-weight:bold;"
      "color:var(--ink)}.markdown-alert-title svg{height:1em;width:1em;"
      "vertical-align:-.14em;margin-right:.4em}";
  for (int i = 1; i <= int(AlertKind::Caution); ++i)
    css += ".markdown-alert-" + AlertTitle(AlertKind(i)).toLower() +
           "{--ink:" + AlertColor(AlertKind(i), false).name() + "}";
  return css +
         "@media print{.markdown-alert{--ink:black}.markdown-alert-title"
         "{break-after:avoid}}</style>";
}
// Qt's image layout ignores baselineOffset. AlignBaseline reserves the
// format font's (integer) descent. Reserve at least the ink below the
// math baseline and paint only the exact, unrounded formula rectangle.
constexpr int mathObject = QTextFormat::UserObject + 1;
constexpr int mathAscent = QTextFormat::UserProperty + 1;
class MathObject final : public QObject, public QTextObjectInterface {
  Q_OBJECT
  Q_INTERFACES(QTextObjectInterface)
 public:
  using QObject::QObject;
  QSizeF intrinsicSize(QTextDocument*, int, const QTextFormat& fmt) override {
    auto ascent = fmt.doubleProperty(mathAscent);
    auto height = fmt.doubleProperty(QTextFormat::ImageHeight);
    if (ascent > 0)
      height = ascent + QFontMetrics(fmt.toCharFormat().font()).descent();
    return {fmt.doubleProperty(QTextFormat::ImageWidth), height};
  }
  void drawObject(QPainter* painter, const QRectF& rect, QTextDocument* doc,
                  int, const QTextFormat& fmt) override {
    auto name = fmt.stringProperty(QTextFormat::ImageName);
    auto image =
        doc->resource(QTextDocument::ImageResource, QUrl(name)).value<QImage>();
    painter->save();
    // Filter when downsampling; filtering a second time in the printer's
    // high-resolution rasterizer can wash out thin fraction rules.
    const auto deviceWidth = painter->deviceTransform().mapRect(rect).width();
    painter->setRenderHint(QPainter::SmoothPixmapTransform,
                           deviceWidth < image.width());
    painter->drawImage(
        QRectF(rect.topLeft(),
               QSizeF(fmt.doubleProperty(QTextFormat::ImageWidth),
                      fmt.doubleProperty(QTextFormat::ImageHeight))),
        image);
    painter->restore();
  }
};
std::mutex parser_mutex;
using Tree = std::unique_ptr<Node, decltype(&cmark_node_free)>;

// Both the visible document and prospective code edits use the same grammar.
// Hold parser_mutex while working with the shared GFM extensions.
Tree ParseGfm(const QByteArray& raw) {
  cmark_gfm_core_extensions_ensure_registered();
  auto* parser = cmark_parser_new(CMARK_OPT_DEFAULT);
  for (auto name : {"table", "strikethrough", "autolink", "tasklist"})
    cmark_parser_attach_syntax_extension(parser,
                                         cmark_find_syntax_extension(name));
  cmark_parser_feed(parser, raw.constData(), raw.size());
  Tree tree(cmark_parser_finish(parser), cmark_node_free);
  cmark_parser_free(parser);
  return tree;
}
QString Kind(Node* n) {
  return QString::fromLatin1(cmark_node_get_type_string(n));
}
QString Literal(Node* n) {
  return QString::fromUtf8(cmark_node_get_literal(n));
}
QString Label(Node* node) {
  QString out = Literal(node);
  for (auto* n = cmark_node_first_child(node); n; n = cmark_node_next(n))
    out += Label(n);
  return out;
}
QString SafeUrl(const QString& raw) {
  if (raw.contains(QRegularExpression("[\\x00-\\x20\\x7f]"))) return {};
  QUrl url(raw, QUrl::StrictMode);
  if (!url.isValid()) return {};
  if (raw.startsWith('#') || url.scheme() == "mailto" ||
      ((url.scheme() == "https" || url.scheme() == "http") &&
       !url.host().isEmpty()))
    return url.toString(QUrl::FullyEncoded).toHtmlEscaped();
  return {};
}
// Only self-contained static drawings enter the renderer. The rest of the
// application (including standalone HTML) receives pixels, never SVG markup.
QImage StaticSvg(const QString& path) {
  QFile file(path);
  constexpr int limit = 4 * 1024 * 1024;
  if (!file.open(QIODevice::ReadOnly) || file.size() > limit) return {};
  const auto bytes = file.read(limit + 1);
  if (bytes.size() > limit) return {};
  QXmlStreamReader xml(bytes);
  static const QSet<QString> shapes{
      "svg",      "g",       "rect",           "circle",
      "ellipse",  "path",    "line",           "polygon",
      "polyline", "text",    "tspan",          "title",
      "desc",     "defs",    "linearGradient", "radialGradient",
      "stop",     "clipPath"};
  bool root = false;
  while (!xml.atEnd()) {
    auto token = xml.readNext();
    if (token == QXmlStreamReader::DTD ||
        token == QXmlStreamReader::ProcessingInstruction ||
        token == QXmlStreamReader::EntityReference)
      return {};
    if (!xml.isStartElement()) continue;
    if ((!root && xml.name() != u"svg") ||
        !shapes.contains(xml.name().toString()))
      return {};
    root = true;
    for (const auto& attr : xml.attributes()) {
      const auto name = attr.name().toString().toLower();
      if (name.startsWith("on") || name == "href" || name == "src" ||
          name == "base")
        return {};
    }
  }
  if (!root || xml.hasError()) return {};
  QSvgRenderer renderer;
  renderer.setAnimationEnabled(false);
  if (!renderer.load(bytes) || renderer.animated()) return {};
  auto size = renderer.defaultSize();
  if (size.isEmpty()) return {};
  if (qMax(size.width(), size.height()) > 4096)
    size.scale(4096, 4096, Qt::KeepAspectRatio);
  const int density = qMax(size.width(), size.height()) <= 2048 ? 2 : 1;
  QImage image(size * density, QImage::Format_ARGB32_Premultiplied);
  if (image.isNull()) return {};
  image.fill(Qt::transparent);
  QPainter painter(&image);
  renderer.render(&painter);
  painter.end();
  image.setDevicePixelRatio(density);
  return image;
}

QImage Resource(const Input& in, QString path) {
  if (in.assets.contains(path)) return QImage::fromData(in.assets.value(path));
  if (path.startsWith("//") || path.startsWith("\\\\") ||
      (QDir::isRelativePath(path) && !QUrl(path).scheme().isEmpty()))
    return {};
  path = QUrl::fromPercentEncoding(path.toUtf8());
  if (path.startsWith("//") || path.startsWith("\\\\")) return {};
  QString base =
      in.path.isEmpty() ? QString() : QFileInfo(in.path).canonicalPath();
  if (QDir::isRelativePath(path) && base.isEmpty()) return {};
  QFileInfo file(QDir(base), path);
  QString resolved = file.canonicalFilePath();
  if (resolved.isEmpty() || !file.isFile()) return {};
  if (!in.allowed.contains(resolved) &&
      (base.isEmpty() || !resolved.startsWith(base + "/")))
    return {};
  if (file.suffix().compare("svg", Qt::CaseInsensitive) == 0)
    return StaticSvg(resolved);
  QImageReader reader(resolved);
  reader.setDecideFormatFromContent(true);
  auto type = reader.format().toLower();
  if (type != "png" && type != "jpeg") return {};
  return reader.read();
}
QFont Pixels(QFont f) {
  if (f.pointSizeF() > 0) f.setPixelSize(qRound(f.pointSizeF()));
  f.setHintingPreference(QFont::PreferNoHinting);
  return f;
}

// Shared by rendering and prospective edits so formula bodies can never
// become block delimiters in only one of the two syntax trees.
class ParsedSource {
 public:
  explicit ParsedSource(const QString& source) : s(source), utf(s.toUtf8()) {
    starts.append(0);
    for (int i = 0; i < utf.size(); ++i)
      if (utf[i] == '\n') starts.append(i + 1);
    offsets.resize(utf.size() + 1);
    int p = 0;
    for (int i = 0; i < s.size(); ++i) {
      int n = s[i].isHighSurrogate()  ? 4
              : s[i].unicode() < 128  ? 1
              : s[i].unicode() < 2048 ? 2
                                      : 3;
      for (int j = 0; j < n && p < utf.size(); ++j) offsets[p++] = i;
      if (n == 4) ++i;
    }
    offsets.last() = s.size();
  }
  Tree Parse(QList<Formula>& formulas) const {
    auto root = ParseGfm(utf);
    QList<Selection> literalPairs;
    if (!s.contains('$')) return root;
    Scan(root.get(), formulas, &literalPairs);
    QByteArray masked = utf;
    for (auto range : literalPairs) {
      int first = std::lower_bound(offsets.begin(), offsets.end(), range.a) -
                  offsets.begin();
      for (int j = first; offsets[j] < range.b; ++j) masked[j] = '\x02';
    }
    QList<int> blockStarts;
    for (const auto& f : formulas) {
      int first = std::lower_bound(offsets.begin(), offsets.end(), f.source.a) -
                  offsets.begin();
      for (int j = first; j < masked.size() && offsets[j] < f.source.b; ++j)
        if (masked[j] != '\n') masked[j] = f.display ? ' ' : '\x01';
      if (f.display) blockStarts.append(first);
    }
    // A thematic break interrupts paragraphs on either side, even without
    // blank lines. Keep line numbers and all non-formula columns unchanged.
    if (!blockStarts.empty()) {
      QByteArray blocks;
      int from = 0;
      for (int start : blockStarts) {
        blocks.append(masked.constData() + from, start - from);
        blocks.append("***");
        from = start + 2;
      }
      blocks.append(masked.constData() + from, masked.size() - from);
      masked.swap(blocks);
    }
    if (!formulas.empty() || !literalPairs.empty()) root = ParseGfm(masked);
    // Markdown emphasis and punctuation escapes inside a literal $$ pair
    // must not change its spelling. Restore it after inline parsing.
    if (!literalPairs.empty()) {
      auto* it = cmark_iter_new(root.get());
      auto pair = literalPairs.cbegin();
      while (pair != literalPairs.cend() &&
             cmark_iter_next(it) != CMARK_EVENT_DONE) {
        auto* node = cmark_iter_get_node(it);
        if (cmark_node_get_type(node) != CMARK_NODE_TEXT) continue;
        auto range = Range(node);
        while (pair != literalPairs.cend() && pair->a < range.a) ++pair;
        if (pair == literalPairs.cend() || pair->b > range.b) continue;
        QByteArray value(cmark_node_get_literal(node));
        int from = 0;
        while (pair != literalPairs.cend() && pair->b <= range.b) {
          auto raw = s.mid(pair->a, pair->b - pair->a).toUtf8();
          int pos = value.indexOf(QByteArray(raw.size(), '\x02'), from);
          if (pos >= 0) {
            value.replace(pos, raw.size(), raw);
            from = pos + raw.size();
          }
          ++pair;
        }
        cmark_node_set_literal(node, value.constData());
      }
      cmark_iter_free(it);
    }
    return root;
  }

  listing::Fence Fence(Node* node, const listing::Config& config,
                       bool highlight = true) const {
    listing::Fence f;
    const int first = cmark_node_get_start_line(node);
    auto lineStart = [&](int line) { return offsets[starts[line]]; };
    auto lineEnd = [&](int line) -> int {
      return line + 1 < starts.size() ? lineStart(line + 1) - 1 : s.size();
    };
    f.opening = {Range(node).a, lineEnd(first - 1)};
    f.language = QString::fromUtf8(cmark_node_get_fence_info(node)).trimmed();
    for (int i = 0; i < f.language.size(); ++i) {
      auto c = f.language[i];
      if (c.isSpace()) {
        f.language.truncate(i);
        break;
      }
      if (c >= 'A' && c <= 'Z') f.language[i] = c.toLower();
    }
    f.lexer = config.aliases.value(f.language);
    f.literal = Literal(node);
    int line = first;
    for (int p = 0; p < f.literal.size() && line < starts.size(); ++line) {
      int end = f.literal.indexOf('\n', p);
      if (end < 0) end = f.literal.size();
      int len = end - p, pos = lineEnd(line) - len;
      // The GFM container prefix may change on every line. For partial
      // tabs leave synthesized indentation outside the mapped suffix.
      int skip = 0;
      while (skip < len && f.literal[p + skip] == ' ') ++skip;
      auto matches = [&](int trim) {
        return pos + trim >= lineStart(line) &&
               QStringView(s).mid(pos + trim, len - trim) ==
                   QStringView(f.literal).mid(p + trim, len - trim);
      };
      if (matches(0)) skip = 0;
      if (matches(skip)) f.lines.append({p + skip, pos + skip, len - skip});
      p = end + 1;
    }
    if (line < starts.size() && cmark_node_get_end_line(node) == line + 1) {
      int end = lineEnd(line);
      while (end > lineStart(line) && s[end - 1].isSpace()) --end;
      int start = end;
      while (start > lineStart(line) && s[start - 1] == s[f.opening.a]) --start;
      f.closed = end - start >= 3;
      if (f.closed) f.closing = {start, end};
    }
    if (highlight && config.enabled && !f.literal.isEmpty()) {
      try {
        f.tokens = listing::Lex(config, f.lexer, f.literal);
      } catch (const std::exception& e) {
        f.error = QString::fromUtf8(e.what());
      }
      if (f.tokens.isEmpty()) {
        if (f.error.isEmpty())
          f.error = QCoreApplication::translate("Markdown", "Lexer failed");
        f.error = QString("%1 (%2, line %3)").arg(f.error, f.lexer).arg(first);
        f.tokens.append({0, int(f.literal.size()), listing::Plain});
      }
    }
    return f;
  }
  QList<listing::Fence> Fences(const listing::Config& config,
                               QList<Formula>& formulas) const {
    std::lock_guard guard(parser_mutex);
    auto tree = Parse(formulas);
    QList<listing::Fence> fences;
    auto* it = cmark_iter_new(tree.get());
    while (cmark_iter_next(it) != CMARK_EVENT_DONE) {
      auto* n = cmark_iter_get_node(it);
      int length, offset;
      char marker;
      if (cmark_node_get_type(n) == CMARK_NODE_CODE_BLOCK &&
          cmark_node_get_fenced(n, &length, &offset, &marker))
        fences.append(Fence(n, config));
    }
    cmark_iter_free(it);
    return fences;
  }
  QList<Formula> Ranges() const {
    std::lock_guard guard(parser_mutex);
    QList<Formula> formulas;
    Scan(ParseGfm(utf).get(), formulas);
    return formulas;
  }
  QString Title(Node* node, const QList<Formula>& formulas) const {
    QString title = Label(node);
    if (!title.contains(QChar(1))) return title;
    const auto heading = Range(node);
    qsizetype from = 0;
    for (const auto& formula : formulas) {
      if (formula.source.a >= heading.b) break;
      if (formula.source.a < heading.a || formula.source.b > heading.b)
        continue;
      auto raw = s.mid(formula.source.a, formula.source.b - formula.source.a);
      // Masking preserved UTF-8 byte lengths, not QString lengths.
      const auto bytes = raw.toUtf8().size();
      const auto start = title.indexOf(QString(bytes, QChar(1)), from);
      if (start < 0) continue;
      title.replace(start, bytes, raw);
      from = start + raw.size();
    }
    return title;
  }

  QList<Diagnostic> Diagnostics() const;
  QList<OutlineEntry> Outline() const {
    std::lock_guard guard(parser_mutex);
    QList<Formula> formulas;
    auto root = Parse(formulas);
    HideMarkers(root.get());
    QList<OutlineEntry> result;
    int last_link = 0;
    std::unique_ptr<cmark_iter, decltype(&cmark_iter_free)> it(
        cmark_iter_new(root.get()), cmark_iter_free);
    while (auto event = cmark_iter_next(it.get())) {
      if (event == CMARK_EVENT_DONE) break;
      if (event != CMARK_EVENT_ENTER) continue;
      auto* n = cmark_iter_get_node(it.get());
      auto type = cmark_node_get_type(n);
      OutlineEntry entry{};
      if (type == CMARK_NODE_HEADING) {
        entry.kind = OutlineEntry::Heading;
        entry.level = cmark_node_get_heading_level(n);
        entry.label = Title(n, formulas).simplified();
      } else if (type == CMARK_NODE_IMAGE || type == CMARK_NODE_LINK) {
        entry.kind =
            type == CMARK_NODE_IMAGE ? OutlineEntry::Image : OutlineEntry::Link;
        entry.destination = QString::fromUtf8(cmark_node_get_url(n));
        entry.label = Title(n, formulas).simplified();
        if (entry.label.isEmpty()) entry.label = entry.destination;
      } else if (Kind(n) == "table") {
        entry.kind = OutlineEntry::Table;
      } else
        continue;
      entry.end = Range(n).b;
      // Setext headings can end at column zero of the following blank line.
      while (entry.end > 0 && s[entry.end - 1] == '\n') --entry.end;
      if (type == CMARK_NODE_LINK) {
        // The GFM email autolinker can create nodes without source columns.
        if (!cmark_node_get_start_line(n)) {
          auto* parent = cmark_node_parent(n);
          while (parent && !cmark_node_get_start_line(parent))
            parent = cmark_node_parent(parent);
          if (!parent || entry.label.isEmpty()) continue;
          auto scope = Range(parent);
          auto at = s.indexOf(entry.label, qMax(last_link, scope.a));
          if (at < 0 || at + entry.label.size() > scope.b) continue;
          entry.end = at + entry.label.size();
        }
        last_link = entry.end;
      }
      result.append(std::move(entry));
    }
    return result;
  }

  Selection Lines(Node* node) const {
    int first = cmark_node_get_start_line(node) - 1;
    int after = cmark_node_get_end_line(node);
    return {offsets[starts[first]],
            after < starts.size() ? offsets[starts[after]] - 1 : int(s.size())};
  }
  Alert Classify(Node* node) const {
    Alert a;
    if (cmark_node_get_type(node) != CMARK_NODE_BLOCK_QUOTE ||
        cmark_node_get_type(cmark_node_parent(node)) != CMARK_NODE_DOCUMENT)
      return a;
    a.source = Lines(node);
    int start = a.source.a;
    int end = s.indexOf('\n', start);
    if (end < 0) end = s.size();
    static const QRegularExpression marker(
        R"(^ {0,3}> {0,4}(\[!([A-Za-z]+)\])[ \t]*$)");
    auto match = marker.matchView(QStringView(s).mid(start, end - start));
    if (!match.hasMatch()) return a;
    for (int i = 1; i <= int(AlertKind::Caution); ++i) {
      if (match.capturedView(2).compare(AlertTitle(AlertKind(i)),
                                        Qt::CaseInsensitive) != 0)
        continue;
      a.kind = AlertKind(i);
      a.token = {start + int(match.capturedStart(1)),
                 start + int(match.capturedEnd(1))};
      a.markerLine = {start, end + (end < s.size())};
      a.body = {qMin(a.markerLine.b, a.source.b), a.source.b};
      break;
    }
    return a;
  }
  // Remove just the marker and its break in the presentation tree. This
  // preserves reference definitions, masked math and original coordinates.
  void HideMarkers(Node* root) const {
    if (!s.contains("[!")) return;
    for (auto* node = cmark_node_first_child(root); node;
         node = cmark_node_next(node)) {
      if (Classify(node).kind == AlertKind::None) continue;
      auto* paragraph = cmark_node_first_child(node);
      if (!paragraph ||
          cmark_node_get_start_line(paragraph) !=
              cmark_node_get_start_line(node) ||
          (Kind(paragraph) != "paragraph" && Kind(paragraph) != "heading"))
        continue;
      while (auto* child = cmark_node_first_child(paragraph)) {
        bool stop = Kind(child) == "softbreak" || Kind(child) == "linebreak";
        if (!stop &&
            cmark_node_get_start_line(child) > cmark_node_get_start_line(node))
          break;
        cmark_node_free(child);
        if (stop) break;
      }
      if (!cmark_node_first_child(paragraph)) cmark_node_free(paragraph);
    }
  }

 protected:
  const QString& s;
  QByteArray utf;
  QList<int> starts, offsets;

 public:
  Selection Line(int index) const {
    return {offsets[starts[index]],
            index + 1 < starts.size() ? offsets[starts[index + 1]] - 1
                                      : int(s.size())};
  }
  int LineCount() const { return starts.size(); }
  Selection Range(Node* node, int lineShift = 0) const {
    // cmark uses the opening paragraph's byte column for continuation
    // lines, even if their quote prefix is shorter, longer, or absent.
    auto* para = cmark_node_parent(node);
    while (para && CMARK_NODE_TYPE_INLINE ==
                       (cmark_node_get_type(para) & CMARK_NODE_TYPE_MASK))
      para = cmark_node_parent(para);
    auto at = [&](int line, int column) {
      if (para && cmark_node_get_type(para) == CMARK_NODE_PARAGRAPH &&
          line > cmark_node_get_start_line(para) && line <= starts.size()) {
        int begin = starts[line - 1], p = begin;
        auto indent = [&] {
          while (p < utf.size() && (utf[p] == ' ' || utf[p] == '\t')) ++p;
        };
        indent();
        for (auto* parent = cmark_node_parent(para);
             parent && p < utf.size() && utf[p] == '>';
             parent = cmark_node_parent(parent)) {
          if (cmark_node_get_type(parent) != CMARK_NODE_BLOCK_QUOTE) continue;
          ++p;
          indent();
        }
        column += p - begin - (cmark_node_get_start_column(para) - 1);
      }
      int b = starts.value(line - 1, 0) + qMax(0, column);
      return offsets.value(b, s.size());
    };
    int a = at(cmark_node_get_start_line(node) + lineShift,
               cmark_node_get_start_column(node) - 1);
    int b = at(cmark_node_get_end_line(node) + lineShift,
               cmark_node_get_end_column(node));
    return {a, qMax(a, b)};
  }

 private:
  void Scan(Node* root, QList<Formula>& formulas,
            QList<Selection>* literalPairs = nullptr) const {
    QVector<bool> literal(s.size() + 1);
    auto* it = cmark_iter_new(root);
    while (auto event = cmark_iter_next(it)) {
      if (event == CMARK_EVENT_DONE) break;
      if (event != CMARK_EVENT_ENTER) continue;
      auto* n = cmark_iter_get_node(it);
      QString kind = Kind(n);
      auto r = Range(n);
      if (kind == "code" || kind == "code_block" || kind == "html_block" ||
          kind == "html_inline" || kind == "image")
        std::fill(literal.begin() + r.a, literal.begin() + r.b, true);
      if (kind == "link") {
        auto* last = cmark_node_last_child(n);
        const bool label = r.a < r.b && s[r.a] == '[';
        int end = label && last ? qBound(r.a, Range(last).b, r.b) : r.a;
        std::fill(literal.begin() + end, literal.begin() + r.b, true);
      }
    }
    cmark_iter_free(it);
    auto escaped = [&](int n) {
      int p = n;
      while (p && s[p - 1] == '\\') --p;
      return (n - p) % 2;
    };
    int pending = -1, bodyStart = -1;
    auto pad = [](QChar c) { return c == ' ' || c == '\t'; };
    for (int a = 0, b; a < s.size(); a = b + 1) {
      b = s.indexOf('\n', a);
      if (b < 0) b = s.size();
      int left = a, right = b;
      while (left < b && s[left] == ' ') ++left;
      while (right > left && pad(s[right - 1])) --right;
      if (right - left < 2 || s[left] != '$' || s[left + 1] != '$') {
        // A later standalone opener must not close an unmatched delimiter
        // across an independent inline formula.
        if (pending >= 0) {
          for (int i = left; i < right; ++i)
            if (s[i] == '$' && !escaped(i)) {
              pending = -1;
              break;
            }
        }
        continue;
      }
      if (right == left + 2) {
        if (pending >= 0) {
          if (a > bodyStart) {
            formulas.append({{pending, b}, {bodyStart, a - 1}, {}, true});
            std::fill(literal.begin() + pending, literal.begin() + b, true);
          }
          pending = -1;
        } else if (!literal[left]) {
          pending = a;
          bodyStart = b + 1;
        }
        continue;
      }
      pending = -1;
      if (left - a > 3 || literal[left] || right - left < 5 ||
          s[right - 1] != '$' || s[right - 2] != '$' || escaped(right - 2))
        continue;
      int start = left + 2, end = right - 2;
      while (start < end && pad(s[start])) ++start;
      while (end > start && pad(s[end - 1]) && !escaped(end - 1)) --end;
      if (start == end || QStringView(s).mid(start, end - start).contains('$'))
        continue;
      formulas.append({{a, b}, {start, end}, {}, true, true});
      std::fill(literal.begin() + a, literal.begin() + b, true);
    }
    int open = -1;
    for (int i = 0; i < s.size(); ++i) {
      if (literal[i] || s[i] == '\n') {
        open = -1;
        continue;
      }
      if (s[i] != '$') continue;
      if (i + 1 < s.size() && s[i + 1] == '$') {
        open = -1;
        // Do not consume a later single-dollar expression after a stray pair.
        int end = i + 2;
        while (end < s.size() && s[end] != '\n' && !literal[end] &&
               (s[end] != '$' || escaped(end)))
          ++end;
        if (end + 1 < s.size() && !literal[end] && s[end] == '$' &&
            s[end + 1] == '$') {
          if (literalPairs && !escaped(i)) literalPairs->append({i, end + 2});
          i = end + 1;
        }
        while (i + 1 < s.size() && s[i + 1] == '$') ++i;
        continue;
      }
      if (escaped(i)) continue;
      if (open >= 0 && i > open + 1 && !s[i - 1].isSpace() &&
          (i + 1 == s.size() || !s[i + 1].isDigit())) {
        formulas.append({{open, i + 1}, {open + 1, i}, {}, false});
        open = -1;
      } else
        open =
            i + 1 < s.size() && !s[i + 1].isSpace() && s[i + 1] != '$' ? i : -1;
    }
    std::sort(formulas.begin(), formulas.end(),
              [](auto& a, auto& b) { return a.source.a < b.source.a; });
  }
};

// GFM drops cells beyond the header width. Inspect only rows identified by
// the parser, preserving the original offsets of the discarded text.
Selection ExtraCells(QStringView s, const QBitArray& formula, int start,
                     int end, int columns) {
  while (start < end && s[start].isSpace()) ++start;
  while (end > start && s[end - 1].isSpace()) --end;
  if (start < end && s[start] == '|') ++start;
  for (int i = start; i < end; ++i) {
    if (formula.testBit(i)) continue;
    if (s[i] == '\\') {
      ++i;
      continue;
    }
    if (s[i] != '|' || --columns != 0) continue;
    int a = i + 1;
    while (a < end && s[a].isSpace()) ++a;
    if (a == end) break;  // Optional final delimiter.
    if (s[end - 1] == '|' && !formula.testBit(end - 1)) {
      int p = end - 1;
      while (p > a && s[p - 1] == '\\') --p;
      if ((end - 1 - p) % 2 == 0) --end;
    }
    while (end > a && s[end - 1].isSpace()) --end;
    return a < end ? Selection{a, end} : Selection{i, i + 1};
  }
  return {};
}

// cmark removes leading reference definitions from the inline content but
// keeps the block's original start line. GFM autolinks may lack positions.
int DefinitionLines(Node* block, int contentEnd) {
  auto* last = cmark_node_last_child(block);
  while (last && !cmark_node_get_end_line(last))
    last = cmark_node_previous(last);
  return last ? qMax(0, contentEnd - cmark_node_get_end_line(last)) : 0;
}

bool StandaloneComment(Node* node) {
  if (cmark_node_get_type(node) != CMARK_NODE_HTML_BLOCK) return false;
  const auto raw = Literal(node).trimmed();
  return raw.startsWith("<!--") && raw.endsWith("-->") &&
         raw.indexOf("-->", 4) == raw.size() - 3 &&
         raw != "<!-- pagebreak -->";
}

struct HeadingLocation {
  int line;
  Selection range;
};

HeadingLocation LocateHeading(const ParsedSource& parsed, const QString& source,
                              Node* node) {
  const int first = cmark_node_get_start_line(node);
  const int last = qMin(cmark_node_get_end_line(node), parsed.LineCount());
  // A Setext node can end on the line after its underline, even when
  // that line begins another block. Only inspect the recognized heading.
  const QChar marker = cmark_node_get_heading_level(node) == 1 ? '=' : '-';
  for (int line = first + 1; line <= last; ++line) {
    const auto row = parsed.Line(line - 1);
    const auto value = QStringView(source).mid(row.a, row.b - row.a).trimmed();
    if (value.isEmpty() || value.count(marker) != value.size()) continue;
    const int start = first + DefinitionLines(node, line - 1);
    return {start, {parsed.Line(start - 1).a, row.b}};
  }
  return {first, parsed.Range(node)};
}

QList<Diagnostic> ParsedSource::Diagnostics() const {
  QList<Diagnostic> issues;
  // Calculate columns incrementally after sorting so one long line with
  // many unresolved links doesn't require scanning its prefix repeatedly.
  auto add = [&](Diagnostic::Rule rule, Selection range, QString message) {
    if (range.a < 0 || range.a >= range.b || range.b > s.size()) return;
    issues.append({rule,
                   rule == Diagnostic::HeadingJump ? Diagnostic::Suggestion
                                                   : Diagnostic::Warning,
                   range, 0, 0, std::move(message)});
  };
  auto tr = [](const char* text) {
    return QCoreApplication::translate("MarkdownDiagnostics", text);
  };
  QList<Formula> formulas;
  QBitArray text(s.size());
  QBitArray continuation(starts.size());
  {
    std::lock_guard guard(parser_mutex);
    auto root = Parse(formulas);
    auto* first = cmark_node_first_child(root.get());
    while (first && StandaloneComment(first)) first = cmark_node_next(first);
    int previous = 0, titleLine = 0;
    for (auto* n = first; n; n = cmark_node_next(n)) {
      if (cmark_node_get_type(n) != CMARK_NODE_HEADING) continue;
      const int level = cmark_node_get_heading_level(n);
      if (level == 1) {
        const auto title = LocateHeading(*this, s, n);
        if (titleLine) {
          add(Diagnostic::DuplicateH1, title.range,
              tr("Only one H1 is allowed. The first H1 is on line %1.")
                  .arg(titleLine));
        } else {
          titleLine = title.line;
          if (n != first)
            add(Diagnostic::MisplacedH1, title.range,
                tr("Move the H1 heading to the start of the document."));
        }
      } else if (previous && level > previous + 1) {
        add(Diagnostic::HeadingJump, LocateHeading(*this, s, n).range,
            tr("Heading jumps from H%1 to H%2. Consider H%3.")
                .arg(previous)
                .arg(level)
                .arg(previous + 1));
      }
      previous = level;
    }
    if (first && !titleLine) {
      int line = cmark_node_get_start_line(first);
      if (cmark_node_get_type(first) == CMARK_NODE_HEADING)
        line = LocateHeading(*this, s, first).line;
      else if (cmark_node_get_type(first) == CMARK_NODE_PARAGRAPH)
        line += DefinitionLines(first, cmark_node_get_end_line(first));
      if (line > 0 && line <= LineCount())
        add(Diagnostic::MissingH1, Line(line - 1),
            tr("Start the document with a level-one heading (H1)."));
    }
    QBitArray formula(s.size());
    for (const auto& f : formulas) formula.fill(true, f.source.a, f.source.b);
    std::unique_ptr<cmark_iter, decltype(&cmark_iter_free)> it(
        cmark_iter_new(root.get()), cmark_iter_free);
    int links = 0;
    listing::Config plain;
    plain.enabled = false;
    while (auto event = cmark_iter_next(it.get())) {
      if (event == CMARK_EVENT_DONE) break;
      auto* node = cmark_iter_get_node(it.get());
      auto type = cmark_node_get_type(node);
      if (type == CMARK_NODE_LINK || type == CMARK_NODE_IMAGE) {
        links += event == CMARK_EVENT_ENTER ? 1 : -1;
        continue;
      }
      if (event != CMARK_EVENT_ENTER || links) continue;
      if (type == CMARK_NODE_CODE_BLOCK) {
        int length, offset;
        char marker;
        if (!cmark_node_get_fenced(node, &length, &offset, &marker)) continue;
        auto fence = Fence(node, plain);
        if (!fence.closed)
          add(Diagnostic::UnclosedFence, fence.opening,
              tr("Unclosed code block. Add a closing fence of at least %1 %2 "
                 "characters.")
                  .arg(length)
                  .arg(QChar::fromLatin1(marker)));
      } else if (type == CMARK_NODE_PARAGRAPH) {
        const int first = cmark_node_get_start_line(node);
        const int last = cmark_node_get_end_line(node);
        if (first > 0 && last > first && last <= starts.size())
          continuation.fill(true, first, last);
      } else if (type == CMARK_NODE_TEXT) {
        // Resolved references, HTML, code, and definitions are not plain text.
        auto r = Range(node);
        text.fill(true, r.a, r.b);
      } else if (Kind(node) == "table") {
        int cols = cmark_gfm_extensions_get_table_columns(node);
        int quotes = 0;
        for (auto* p = cmark_node_parent(node); p; p = cmark_node_parent(p))
          if (cmark_node_get_type(p) == CMARK_NODE_BLOCK_QUOTE) ++quotes;
        auto* row = cmark_node_first_child(node);
        while (row && (row = cmark_node_next(row))) {
          int line = cmark_node_get_start_line(row);
          if (line < 1 || line > starts.size()) continue;
          int end = line < starts.size() ? offsets[starts[line]] - 1 : s.size();
          // cmark gives every row the header's start column. The actual
          // amount of indentation and quote padding may differ per row.
          int start = offsets[starts[line - 1]];
          for (int q = 0; q < quotes; ++q) {
            while (start < end && s[start].isSpace()) ++start;
            if (start < end && s[start] == '>') ++start;
          }
          auto extra = ExtraCells(s, formula, start, end, cols);
          if (extra.a != extra.b)
            add(Diagnostic::ExtraCells, extra,
                tr("Extra table cells are omitted. The header defines %1 "
                   "columns.")
                    .arg(cols));
        }
      }
    }
  }
  for (const auto& f : formulas) text.fill(false, f.source.a, f.source.b);
  // Only explicit references ([text][id], [text][]) are actionable.
  // A single bracketed phrase is valid ordinary prose.
  QList<int> brackets;
  int lastOpen = -1, lastClose = -1, sourceLine = 0;
  for (int i = 0; i < s.size(); ++i) {
    if (s[i] == '\n') {
      if (!continuation.testBit(++sourceLine)) brackets.clear();
      continue;
    }
    if (!text.testBit(i)) continue;
    if (s[i] == '\\') {
      if (i + 1 < s.size() && s[i + 1] != '\n') ++i;
    } else if (s[i] == '[') {
      brackets.append(i);
    } else if (s[i] == ']' && !brackets.isEmpty()) {
      int open = brackets.takeLast();
      if (lastOpen >= 0 && lastClose + 1 == open) {
        auto label = s.mid(open + 1, i - open - 1);
        if (label.isEmpty())
          label = s.mid(lastOpen + 1, lastClose - lastOpen - 1);
        if (!label.trimmed().isEmpty() && label.size() <= 999) {
          int start = lastOpen;
          if (start && s[start - 1] == '!') --start;
          add(Diagnostic::MissingReference, {start, i + 1},
              tr("No definition for reference [%1].").arg(label));
        }
        lastOpen = -1;
      } else {
        lastOpen = open;
        lastClose = i;
      }
    }
  }
  std::stable_sort(
      issues.begin(), issues.end(),
      [](const auto& a, const auto& b) { return a.source.a < b.source.a; });
  int pos = 0, line = 1, column = 1;
  for (auto& issue : issues) {
    while (pos < issue.source.a) {
      auto c = s[pos++];
      if (c == '\n') {
        ++line;
        column = 1;
      } else if (!c.isLowSurrogate()) {
        ++column;
      }
    }
    issue.line = line;
    issue.column = column;
  }
  return issues;
}

class Builder : private ParsedSource {
 public:
  explicit Builder(const Input& input) : ParsedSource(input.source), in(input) {
    result.darkCode = in.darkCode;
    result.doc = std::make_unique<QTextDocument>();
    auto& doc = *result.doc;
    auto* layout = doc.documentLayout();
    layout->registerHandler(mathObject, new MathObject(layout));
    doc.setUndoRedoEnabled(false);
    if (in.monochrome) doc.setProperty("monochrome", true);
    doc.setDocumentMargin(0);
    doc.setDefaultFont(Pixels(in.style.fonts[0]));
    doc.setUseDesignMetrics(true);
    auto size = in.style.page.paintRectPoints().size();
    if (in.width) size = QSize(in.width, -1);
    doc.setPageSize(size);
    cur = QTextCursor(&doc);
    doc.setLayoutEnabled(false);
  }
  Rendered Run() {
    std::lock_guard guard(parser_mutex);
    auto root = Parse(result.formulas);
    HideMarkers(root.get());
    // Page destinations and headings must come from the same final tree.
    if (in.style.contents && !in.width) Index(root.get());
    result.html =
        "<!doctype html><html lang=\"en\"><head><meta "
        "charset=\"utf-8\"><title>Markpad</title></head><body>";
    Children(root.get(), {});
    if (!result.alerts.isEmpty())
      result.html.insert(result.html.indexOf("</head>"), AlertStyles());
    result.html += "</body></html>";
    Finalize();
    return std::move(result);
  }

 private:
  const Input& in;
  Rendered result;
  QTextCursor cur;
  bool first = true, pending_break = false;
  bool inAlert = false;
  int depth = 0, quote = 0;
  QString prefix;
  bool engineReported = false;
  QList<QTextBlock> toc, heads;
  QStringList titles;
  using MathKey = std::tuple<QString, bool, FormulaFont>;
  QMap<MathKey, MathResult> equations;
  void Block(int level = 0, bool center = false) {
    QTextBlockFormat bf;
    bf.setHeadingLevel(level);
    bf.setAlignment(center ? Qt::AlignHCenter : in.style.alignment);
    bf.setBottomMargin(in.style.spacing);
    bf.setLeftMargin(quote * 18 + qMax(0, depth - 1) * 16 +
                     (inAlert ? alertInset : 0));
    bf.setTextIndent(center ? 0 : in.style.indent);
    bf.setLineHeight(center ? 100 : in.style.leading,
                     QTextBlockFormat::ProportionalHeight);
    if (!first && pending_break && !in.width)
      bf.setPageBreakPolicy(QTextFormat::PageBreak_AlwaysBefore);
    pending_break = false;
    if (first)
      cur.setBlockFormat(bf);
    else
      cur.insertBlock(bf, QTextCharFormat());
    first = false;
    if (!prefix.isEmpty()) {
      cur.insertText(prefix);
      prefix.clear();
    }
  }
  void Index(Node* root) {
    auto* it = cmark_iter_new(root);
    while (auto event = cmark_iter_next(it)) {
      if (event == CMARK_EVENT_DONE) break;
      auto* n = cmark_iter_get_node(it);
      if (event != CMARK_EVENT_ENTER ||
          cmark_node_get_type(n) != CMARK_NODE_HEADING)
        continue;
      Block();
      titles.append(Title(n, result.formulas));
      cur.insertText(titles.last() + "   …");
      toc.append(cur.block());
    }
    pending_break = !toc.isEmpty();
    cmark_iter_free(it);
  }
  void Finalize() {
    auto& doc = *result.doc;
    if (!result.alerts.isEmpty())
      doc.setProperty("alerts", QVariant::fromValue(result.alerts));
    // Qt collapses adjacent paragraph margins and ignores the two outer ones.
    const int pad = in.style.codePadding;
    if (pad && !result.codeBlocks.isEmpty()) {
      auto* frame = doc.rootFrame();
      auto margins = frame->frameFormat();
      for (const auto& code : result.codeBlocks) {
        auto previous = code.first.previous();
        if (!previous.isValid()) {
          margins.setTopMargin(pad);
        } else {
          QTextCursor start(code.first);
          auto format = start.blockFormat();
          format.setTopMargin(previous.blockFormat().bottomMargin() + pad);
          start.setBlockFormat(format);
        }
        if (!code.last.next().isValid()) {
          margins.setBottomMargin(pad);
        } else {
          QTextCursor end(code.last);
          auto format = end.blockFormat();
          format.setBottomMargin(format.bottomMargin() + pad);
          end.setBlockFormat(format);
        }
      }
      frame->setFrameFormat(margins);
    }
    doc.setLayoutEnabled(true);
    auto* layout = doc.documentLayout();
    if (!in.width) {
      if (doc.pageSize().height() < 16 || doc.pageSize().width() < 20) {
        result.error = QCoreApplication::translate(
            "Markdown", "The printable area is too small.");
        return;
      }
      for (int pass = 0; pass < 12; ++pass) {
        bool changed = false;
        for (auto& head : heads) {
          if (!head.next().isValid()) continue;
          auto h = layout->blockBoundingRect(head);
          auto next = layout->blockBoundingRect(head.next());
          auto height = doc.pageSize().height();
          if (int(h.top() / height) != int(next.top() / height) &&
              h.height() + 20 < height &&
              !head.blockFormat().pageBreakPolicy().testFlag(
                  QTextFormat::PageBreak_AlwaysBefore)) {
            QTextCursor c(head);
            auto fmt = c.blockFormat();
            fmt.setPageBreakPolicy(QTextFormat::PageBreak_AlwaysBefore);
            c.setBlockFormat(fmt);
            changed = true;
          }
        }
        for (const auto& a : result.alerts) {
          if (a.first == a.last) continue;
          auto top = [&](QTextBlock block) {
            auto box = layout->blockBoundingRect(block);
            return box.top() + (block.layout()->lineCount()
                                    ? block.layout()->lineAt(0).y()
                                    : 0.);
          };
          double height = doc.pageSize().height();
          if (int(top(a.first) / height) == int(top(a.first.next()) / height))
            continue;
          QTextCursor c(a.first);
          auto format = c.blockFormat();
          if (!a.first.previous().isValid() ||
              format.pageBreakPolicy().testFlag(
                  QTextFormat::PageBreak_AlwaysBefore)) {
            result.error = QCoreApplication::translate(
                "Markdown",
                "The alert title and first line do not fit on a page.");
            return;
          }
          format.setPageBreakPolicy(QTextFormat::PageBreak_AlwaysBefore);
          c.setBlockFormat(format);
          changed = true;
        }
        for (int i = 0; i < qMin(toc.size(), heads.size()); ++i) {
          int page = 1 + int(layout->blockBoundingRect(heads[i]).top() /
                             doc.pageSize().height());
          QString title = titles[i] + "   " + QString::number(page);
          if (title == toc[i].text()) continue;
          QTextCursor c(toc[i]);
          c.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
          int delta = title.size() - c.selectedText().size();
          c.insertText(title);
          for (auto& span : result.spans) {
            span.visual.a += delta;
            span.visual.b += delta;
          }
          changed = true;
        }
        if (!changed) break;
        // Replacing early TOC blocks invalidates the tail of Qt's lazy layout.
        // Complete a full pass before measuring the new heading destinations.
        doc.markContentsDirty(0, doc.characterCount());
        layout->documentSize();
        if (pass == 11)
          result.error = QCoreApplication::translate(
              "Markdown", "Page destinations did not stabilize.");
      }
    }
    layout->documentSize();
    for (auto b = doc.begin(); b.isValid(); b = b.next()) {
      if (b.length() > 1 && b.layout()->lineCount() == 0) {
        result.error = QCoreApplication::translate(
                           "Markdown", "Missing layout for block %1")
                           .arg(b.blockNumber() + 1);
        break;
      }
    }
  }
  void TextRun(QString text, Selection r, QTextCharFormat fmt,
               QString kind = "text") {
    if (text.isEmpty()) return;
    if (inAlert && kind == "text" && r.b - r.a > text.size() &&
        QStringView(s).mid(r.a, text.size()) == text &&
        QStringView(s)
            .mid(r.a + text.size(), r.b - r.a - text.size())
            .trimmed()
            .isEmpty())
      r.b = r.a + text.size();
    int pos = cur.position();
    // A page break applies only to the first line of a multiline literal.
    auto block = cur.blockFormat();
    if (text.contains('\n') &&
        block.pageBreakPolicy().testFlag(QTextFormat::PageBreak_AlwaysBefore)) {
      block.setPageBreakPolicy(QTextFormat::PageBreak_Auto);
      const auto lines = text.split('\n');
      for (int i = 0; i < lines.size(); ++i) {
        if (i) cur.insertBlock(block, fmt);
        cur.insertText(lines[i], fmt);
      }
    } else
      cur.insertText(text, fmt);
    result.spans.append({r,
                         {pos, cur.position()},
                         kind,
                         text == QStringView(s).mid(r.a, r.b - r.a)});
    result.html += text.toHtmlEscaped();
  }
  void Picture(const QImage& image, const QString& alt, Selection r,
               double factor, double baseline = 0, bool display = false,
               QSizeF diagramSize = {}) {
    const bool diagram = !diagramSize.isEmpty();
    int pos = cur.position();
    auto name = "markpad:" + QString::number(image.cacheKey());
    auto& doc = *result.doc;
    doc.addResource(QTextDocument::ImageResource, QUrl(name), image);
    QTextImageFormat format;
    format.setName(name);
    format.setToolTip(alt);
    factor = qMin(factor, qMax(1., doc.pageSize().width() -
                                       cur.blockFormat().leftMargin()) /
                              image.width());
    if (!in.width)
      factor = qMin(factor, (doc.pageSize().height() - (display ? 0 : 12)) /
                                image.height());
    // Keep pagination independent of rounding and size caps in raster output.
    format.setWidth(diagram ? diagramSize.width() : image.width() * factor);
    format.setHeight(diagram ? diagramSize.height() : image.height() * factor);
    if (baseline > 0 && !display) {
      auto font = doc.defaultFont();
      const double below = (image.height() - baseline) * factor;
      int descent = QFontMetrics(font).descent();
      if (descent > 0 && descent < below) {
        font.setPixelSize(qCeil(font.pixelSize() * below / descent));
        while (font.pixelSize() < 4096 && QFontMetrics(font).descent() < below)
          font.setPixelSize(font.pixelSize() + 1);
      }
      format.setFont(font);
      format.setVerticalAlignment(QTextCharFormat::AlignBaseline);
      format.setProperty(mathAscent, baseline * factor);
    }
    if (baseline > 0) {
      format.setObjectType(mathObject);
      cur.insertText(QString(QChar::ObjectReplacementCharacter), format);
    } else
      cur.insertImage(format);
    result.spans.append({r,
                         {pos, cur.position()},
                         diagram    ? "diagram"
                         : baseline ? "formula"
                                    : "image",
                         false});
    if (in.export_html) {
      QByteArray data;
      QBuffer buffer(&data);
      buffer.open(QIODevice::WriteOnly);
      image.save(&buffer, "PNG");
      result.html += "<img alt=\"" + alt.toHtmlEscaped() + "\"";
      if (diagram)
        result.html +=
            QString(" style=\"width:%1pt;max-width:100%;height:auto\"")
                .arg(format.width());
      if (baseline > 0) {
        result.html +=
            QString(" style=\"width:%1pt;height:%2pt;vertical-align:%3pt\"")
                .arg(format.width())
                .arg(format.height())
                .arg(display ? 0 : (baseline - image.height()) * factor);
      }
      result.html += " src=\"data:image/png;base64," +
                     QString::fromLatin1(data.toBase64()) + "\">";
    }
  }
  void Equation(Formula& f, QTextCharFormat fmt) {
    auto body = s.mid(f.body.a, f.body.b - f.body.a);
    MathKey key{body, f.display, in.style.formulaFont};
    auto it = equations.constFind(key);
    if (it == equations.cend())
      it = equations.insert(key, Math(body, f.display, in.style.formulaFont));
    auto raw = s.mid(f.source.a, f.source.b - f.source.a);
    if (it->image.isNull()) {
      f.error = it->Diagnostic(f.body.a);
      if (it->offset >= 0) f.errorPosition = f.body.a + it->offset;
      ++result.fallback;
      fmt.setForeground(Qt::darkRed);
      fmt.setToolTip(f.error);
      result.warnings << f.error;
      result.html += "<span style=\"white-space:pre-wrap\" title=\"" +
                     f.error.toHtmlEscaped() + "\">";
      TextRun(raw, f.source, fmt, "formula");
      result.html += "</span>";
    } else
      Picture(it->image, raw, f.source, in.style.formulaSize / 32.,
              it->baseline, f.display);
  }
  void Inline(Node* n, QTextCharFormat fmt) {
    auto range = Range(n);
    auto start = range.a;
    auto it = std::lower_bound(
        result.formulas.begin(), result.formulas.end(), start,
        [](const Formula& f, int offset) { return f.source.b <= offset; });
    if (it == result.formulas.end() || it->source.a >= range.b) {
      TextRun(Literal(n), range, fmt);
      return;
    }
    // cmark already decoded entities and punctuation escapes. Locate the
    // masked bytes in that decoded text, while retaining original offsets.
    auto decoded = Literal(n);
    int consumed = 0;
    for (; it != result.formulas.end() && it->source.a < range.b; ++it) {
      auto overlap =
          s.mid(qMax(start, it->source.a),
                qMin(range.b, it->source.b) - qMax(start, it->source.a));
      int count = overlap.toUtf8().size();
      int marker = decoded.indexOf(QString(count, QChar(1)), consumed);
      if (marker < 0) {
        TextRun(s.mid(start, range.b - start), {start, range.b}, fmt);
        return;
      }
      if (it->source.a >= start) {
        TextRun(decoded.mid(consumed, marker - consumed), {start, it->source.a},
                fmt);
        Equation(*it, fmt);
      }
      consumed = marker + count;
      start = it->source.b;
    }
    if (start < range.b) TextRun(decoded.mid(consumed), {start, range.b}, fmt);
  }
  void Table(Node* node, QTextCharFormat fmt) {
    int cols = cmark_gfm_extensions_get_table_columns(node), rows = 0;
    auto align = cmark_gfm_extensions_get_table_alignments(node);
    for (auto* r = cmark_node_first_child(node); r; r = cmark_node_next(r))
      ++rows;
    if (cols <= 0 || rows <= 0 || qint64(cols) * rows > 1000000) {
      result.error = QCoreApplication::translate(
          "Markdown", "Table exceeds layout limits.");
      return;
    }
    if (pending_break) Block();
    QTextTableFormat tf;
    tf.setHeaderRowCount(1);
    tf.setCellPadding(3);
    tf.setCellSpacing(0);
    tf.setBorderCollapse(true);
    tf.setWidth(QTextLength(QTextLength::PercentageLength, 100));
    if (inAlert) tf.setLeftMargin(alertInset);
    auto* table = cur.insertTable(rows, cols, tf);
    int row = 0;
    result.html += "<table>";
    for (auto* r = cmark_node_first_child(node); r;
         r = cmark_node_next(r), ++row) {
      int col = 0;
      result.html += "<tr>";
      for (auto* cell = cmark_node_first_child(r); cell && col < cols;
           cell = cmark_node_next(cell), ++col) {
        cur = table->cellAt(row, col).firstCursorPosition();
        auto bf = cur.blockFormat();
        bf.setAlignment(align[col] == 'r'   ? Qt::AlignRight
                        : align[col] == 'c' ? Qt::AlignHCenter
                                            : Qt::AlignLeft);
        cur.setBlockFormat(bf);
        fmt.setFontWeight(row == 0 ? QFont::Bold : QFont::Normal);
        result.html += row ? "<td>" : "<th>";
        result.elements.append({Range(cell), {}, "table_cell"});
        if (!cmark_node_first_child(cell)) {
          auto r = Range(cell);
          if (r.a > 0 && r.a <= s.size()) {
            int pos = cur.position();
            result.spans.append({{r.a, r.a}, {pos, pos}, "empty_cell", true});
          }
        }
        Children(cell, fmt);
        result.html += row ? "</td>" : "</th>";
      }
      result.html += "</tr>";
    }
    result.html += "</table>";
    cur = table->lastCursorPosition();
    cur.movePosition(QTextCursor::NextBlock);
    first = false;
  }
  void Children(Node* node, QTextCharFormat fmt) {
    int number = cmark_node_get_list_start(node);
    for (auto* n = cmark_node_first_child(node); n; n = cmark_node_next(n)) {
      auto kind = Kind(n);
      auto r = Range(n);
      const bool item = kind == "item" || kind == "tasklist";
      if (item) {
        prefix =
            kind == "tasklist"
                ? (cmark_gfm_extensions_get_tasklist_item_checked(n) ? "☑ "
                                                                     : "☐ ")
            : cmark_node_get_list_type(node) == CMARK_ORDERED_LIST
                ? QString::number(number++) + ". "
                : "• ";
      }
      auto* next = cmark_node_next(n);
      const bool joinsList =
          next && (item || (depth && cmark_node_get_type(next) == CMARK_NODE_LIST));
      const int before = joinsList ? cur.position() : 0;
      Visit(n, kind, r, fmt);
      // Adjacent items, including the transition into a nested list, use
      // line spacing. Keep paragraph spacing within an item and after the list.
      if (joinsList && cur.position() != before) {
        auto format = cur.blockFormat();
        format.setBottomMargin(0);
        cur.setBlockFormat(format);
      }
    }
  }
  void AlertBlock(Node* node, Alert a, QTextCharFormat fmt) {
    inAlert = true;
    Block();
    auto bf = cur.blockFormat();
    bf.setTextIndent(0);
    bf.setAlignment(Qt::AlignLeft);
    bf.setLeftMargin(alertInset + result.doc->defaultFont().pixelSize() * 1.4);
    cur.setBlockFormat(bf);
    a.first = cur.block();
    auto title = AlertTitle(a.kind);
    QTextCharFormat label;
    label.setFontWeight(QFont::Bold);
    label.setForeground(in.monochrome ? QColor(Qt::black)
                                      : AlertColor(a.kind, false));
    int pos = cur.position();
    cur.insertText(title, label);
    result.spans.append({a.token, {pos, cur.position()}, "alert"});
    result.html += "<div class=\"markdown-alert markdown-alert-" +
                   title.toLower() + "\"><p class=\"markdown-alert-title\">" +
                   AlertIcon(a.kind, "currentColor") + title + "</p>";
    Children(node, fmt);
    result.html += "</div>";
    a.last = cur.block();
    result.alerts.append(a);
    inAlert = false;
  }
  void Visit(Node* n, QString kind, Selection r, QTextCharFormat fmt) {
    QString tag;
    if (kind == "text") {
      Inline(n, fmt);
      return;
    }
    if (kind == "softbreak" || kind == "linebreak") {
      if (!result.spans.isEmpty()) {
        int last = result.spans.last().source.b;
        auto* next = cmark_node_next(n);
        if (next && Range(next).a < last) return;
      }
      cur.insertText(kind == "softbreak" ? " " : QString(QChar::LineSeparator),
                     fmt);
      result.html += kind == "softbreak" ? "\n" : "<br>";
      return;
    }
    if (kind == "thematic_break") {
      auto it = std::lower_bound(
          result.formulas.begin(), result.formulas.end(), r.a,
          [](const Formula& f, int at) { return f.source.a < at; });
      if (it != result.formulas.end() && it->source.a == r.a && it->display) {
        result.elements.append({it->source, {}, "formula"});
        Block(0, true);
        result.html += "<div style=\"text-align:center\">";
        Equation(*it, fmt);
        result.html += "</div>";
        return;
      }
    }
    result.elements.append({r, {}, kind});
    if (kind == "html_block" && Literal(n).trimmed() == "<!-- pagebreak -->" &&
        cmark_node_get_type(cmark_node_parent(n)) == CMARK_NODE_DOCUMENT) {
      result.elements.last().kind = "break";
      if (in.width || in.separators) {
        Block();
        auto html = result.html;
        TextRun("────  " +
                    QCoreApplication::translate("Markdown", "Page break") +
                    "  ────",
                r, fmt, "break");
        result.html = html;
      }
      if (!pending_break && !first)
        result.html += "<div style=\"break-before:page\"></div>";
      pending_break = true;
      return;
    }
    if (kind == "table") {
      Table(n, fmt);
      return;
    }
    if (kind == "paragraph" || kind == "heading") {
      int level = kind == "heading" ? cmark_node_get_heading_level(n) : 0;
      Block(level);
      if (level) {
        heads.append(cur.block());
        fmt.setFont(Pixels(in.style.fonts[level]));
      }
      tag = level ? "h" + QString::number(level) : "p";
    } else if (kind == "html_block" || kind == "html_inline" ||
               kind == "code_block" || kind == "code") {
      auto raw = Literal(n);
      if (raw.endsWith('\n')) raw.chop(1);
      int length = 0, offset = 0;
      char fence = 0;
      const bool fenced = kind == "code_block" &&
                          cmark_node_get_fenced(n, &length, &offset, &fence);
      listing::Fence listingData;
      if (fenced) {
        listingData = Fence(n, in.style.highlights, !in.export_html);
        if (in.mermaid && listing::EligibleForDiagram(listingData)) {
          const auto& f = listingData;
          result.diagramSources.insert(f.literal);
          auto it = in.diagrams.constFind(f.literal);
          if (it == in.diagrams.cend()) {
            if (result.diagramSources.size() > 256)
              result.diagramIssues.append(
                  {f.opening, "Diagram document limit exceeded"});
            else if (result.pendingDiagrams.size() < 256 &&
                     !result.pendingDiagrams.contains(f.literal)) {
              result.pendingDiagrams.append(f.literal);
              result.pendingPositions.append(f.opening.a);
            }
          } else if (!it->image.isNull()) {
            Block(0, true);
            auto& doc = *result.doc;
            double width =
                doc.pageSize().width() - cur.blockFormat().leftMargin() - 24;
            double scale = qMin(1., qMax(1., width) / it->points.width());
            if (!in.width)
              scale = qMin(scale, qMax(1., doc.pageSize().height() -
                                               in.style.spacing - 16) /
                                      it->points.height());
            if (scale < .5 || it->reduced)
              result.diagramIssues.append(
                  {f.opening,
                   QCoreApplication::translate(
                       "Mermaid", "Diagram reduced. Check readability."),
                   true});
            result.html += "<div style=\"text-align:center\">";
            Picture(it->image, "Mermaid diagram", r, 1, 0, false,
                    it->points * scale);
            result.html += "</div>";
            return;
          } else if (!it->unavailable || !engineReported) {
            engineReported |= it->unavailable;
            auto target = f.opening;
            for (const auto& line : f.lines) {
              if (it->offset < line.literal ||
                  it->offset >= line.literal + line.length)
                continue;
              target.a = line.source + it->offset - line.literal;
              target.b = target.a + (s.at(target.a).isHighSurrogate() ? 2 : 1);
              break;
            }
            result.diagramIssues.append({target, it->error});
          }
        }
      }
      if (kind.endsWith("_block")) Block();
      if (fenced) {
        int newline = s.indexOf('\n', r.a);
        if (newline >= r.a && newline < r.b) r.a = newline + 1;
        // cmark removes list/quote prefixes from its literal. Count physical
        // lines instead of guessing where the closing delimiter starts.
        auto after_body = cmark_node_get_start_line(n) + raw.count('\n') + 1;
        r.b = after_body < starts.size() ? offsets[starts[after_body]] - 1
                                         : s.size();
      } else {
        int p = s.indexOf(raw, r.a);
        if (p >= r.a && p + raw.size() <= r.b) r = {p, p + int(raw.size())};
      }
      fmt.setFont(
          Pixels(kind == "code_block" ? in.style.codeBlock : in.style.code));
      result.html += kind.endsWith("_block") ? "<pre><code>" : "<code>";
      const auto firstLine = cur.block();
      if (kind == "code_block") {
        auto format = cur.blockFormat();
        // Qt copies the paragraph format to every line inserted by TextRun.
        // Only the last line should separate the listing from the next block.
        format.setBottomMargin(0);
        format.setLeftMargin(format.leftMargin() + in.style.codePadding);
        format.setRightMargin(in.style.codePadding);
        cur.setBlockFormat(format);
      }
      const int begin = cur.position();
      TextRun(raw, r, fmt, kind);
      if (kind == "code_block") {
        auto format = cur.blockFormat();
        format.setBottomMargin(in.style.spacing);
        cur.setBlockFormat(format);
        result.codeBlocks.append({firstLine, cur.block()});
      }
      if (fenced) {
        if (!raw.isEmpty()) result.spans.last().fenced = true;
        const auto& config = in.style.highlights;
        const auto& fence = listingData;
        auto& listingBlock = result.codeBlocks.last();
        listingBlock.kind = listing::Classify(fence);
        listingBlock.presentation = listing::ChoosePresentation(fence, false);
        if (!raw.isEmpty() && !result.spans.last().direct)
          listingBlock.sourceLines = fence.lines;
        if (!raw.isEmpty() && config.enabled && !in.export_html) {
          if (result.listingError.isEmpty()) result.listingError = fence.error;
          const auto colors = config.Colors(in.paper, in.darkCode);
          auto token = fence.tokens.cbegin();
          for (auto block = firstLine; block.isValid(); block = block.next()) {
            QList<QTextLayout::FormatRange> formats;
            const int left = block.position() - begin,
                      right = left + block.length() - 1;
            while (token != fence.tokens.cend() && token->start < right) {
              int a = qMax(left, token->start), b = qMin(right, token->end);
              if (a < b) {
                QTextCharFormat color;
                color.setProperty(QTextFormat::UserProperty, int(token->role));
                color.setForeground(colors[token->role]);
                formats.append({a - left, b - a, color});
              }
              if (token->end > right) break;
              ++token;
            }
            block.layout()->setFormats(formats);
            if (block == cur.block()) break;
          }
          result.codeBlocks.last().colored = true;
        }
      }
      result.html += kind.endsWith("_block") ? "</code></pre>" : "</code>";
      return;
    } else if (kind == "thematic_break") {
      Block();
      auto h = result.html;
      TextRun("────────────────────────", r, fmt, "rule");
      result.html = h + "<hr>";
      return;
    } else if (kind == "image") {
      auto path = QString::fromUtf8(cmark_node_get_url(n)), alt = Label(n);
      auto image = Resource(in, path);
      if (image.isNull()) {
        result.warnings << QCoreApplication::translate(
                               "Markdown", "Missing or blocked image: %1")
                               .arg(path);
        TextRun(alt.isEmpty()
                    ? QCoreApplication::translate("Markdown", "[Image]")
                    : alt,
                r, fmt, "image");
      } else
        Picture(image, alt, r, .75 / image.devicePixelRatio());
      return;
    } else if (kind == "link") {
      auto url = SafeUrl(QString::fromUtf8(cmark_node_get_url(n)));
      if (!url.isEmpty()) {
        result.html += "<a href=\"" + url + "\">";
        const bool mono = in.monochrome || (in.paper && in.style.highlights.mono);
        fmt.setForeground(mono ? QColor(Qt::black) : QColor("#16599e"));
        fmt.setFontUnderline(true);
      }
      Children(n, fmt);
      if (!url.isEmpty()) result.html += "</a>";
      return;
    } else if (kind == "strong") {
      fmt.setFontWeight(QFont::Bold);
      tag = "strong";
    } else if (kind == "emph") {
      fmt.setFontItalic(true);
      tag = "em";
    } else if (kind == "strikethrough") {
      fmt.setFontStrikeOut(true);
      tag = "del";
    } else if (kind == "block_quote") {
      auto a = Classify(n);
      if (a.kind != AlertKind::None) {
        result.elements.last().source = a.source;
        AlertBlock(n, a, fmt);
        return;
      }
      ++quote;
      fmt.setFontItalic(true);
      tag = "blockquote";
    } else if (kind == "list") {
      ++depth;
      tag = cmark_node_get_list_type(n) == CMARK_ORDERED_LIST ? "ol" : "ul";
    } else if (kind == "item" || kind == "tasklist")
      tag = "li";
    if (!tag.isEmpty()) result.html += "<" + tag + ">";
    if (kind == "tasklist") result.html += prefix;
    Children(n, fmt);
    if (!tag.isEmpty()) result.html += "</" + tag + ">";
    if (kind == "list") --depth;
    if (kind == "block_quote") --quote;
  }
};
}  // namespace

#include "markdown.moc"

namespace {
// Only inspect the suffix of a link already recognized by cmark. Its last
// child ends before the closing bracket (or before the closing code ticks).
Selection Destination(QStringView text, Selection link, int afterLabel) {
  if (link.a >= link.b || text[link.b - 1] != ')') return {};
  int p = qMax(link.a, afterLabel);
  while (p < link.b && text[p] == '`') ++p;
  if (text.mid(p, 2) != u"](") return {};
  p += 2;
  while (p < link.b && text[p].isSpace()) ++p;
  const bool angle = p < link.b && text[p] == '<';
  if (angle) ++p;
  const int begin = p;
  // Nested parentheses are part of the destination. The final ')' is
  // excluded by the node boundary; an optional title follows whitespace.
  while (p < link.b - 1) {
    if (angle ? text[p] == '>' : text[p].isSpace()) break;
    if (text[p] == '\\' && p + 1 < link.b - 1) ++p;
    ++p;
  }
  return {begin, p};
}
}  // namespace

SourceAnalysis AnalyzeSource(const QString& source,
                             const listing::Config& config) {
  SourceAnalysis result;
  std::lock_guard guard(parser_mutex);
  ParsedSource parsed(source);
  auto root = parsed.Parse(result.formulas);
  const bool local = !source.contains("]:") && !source.contains('$');
  // Delimiter ranges can overlap (***text***). Only text leaves carry
  // inherited font properties. Masked math may share a leaf with prose.
  auto math = result.formulas.cbegin();
  int bold = 0, italic = 0, images = 0, lineShift = 0;
  bool link = false;
  int continuation = -1;
  auto add = [&](int begin, int end) {
    if (begin < end && (bold || italic || link))
      result.runs.append({begin, end, bold > 0, italic > 0, link});
  };
  std::unique_ptr<cmark_iter, decltype(&cmark_iter_free)> it(
      cmark_iter_new(root.get()), cmark_iter_free);
  for (auto event = cmark_iter_next(it.get()); event != CMARK_EVENT_DONE;
       event = cmark_iter_next(it.get())) {
    auto* n = cmark_iter_get_node(it.get());
    const auto type = cmark_node_get_type(n);
    const int delta = event == CMARK_EVENT_ENTER ? 1 : -1;
    if (type == CMARK_NODE_IMAGE) images += delta;
    if (type == CMARK_NODE_STRONG) bold += delta;
    if (type == CMARK_NODE_EMPH) italic += delta;
    if (images) continue;
    if (type == CMARK_NODE_PARAGRAPH) {
      continuation = -1;
      lineShift = 0;
      if (local && event == CMARK_EVENT_ENTER &&
          cmark_node_parent(n) == root.get() &&
          cmark_node_get_start_line(n) == cmark_node_get_end_line(n))
        result.independent.insert(cmark_node_get_start_line(n) - 1);
      // Leading reference definitions are removed from inline content,
      // while cmark retains the original paragraph start line.
      if (event == CMARK_EVENT_ENTER && cmark_node_last_child(n)) {
        const int start = parsed.Range(n).a;
        if (start < source.size() && source[start] == '[')
          lineShift = DefinitionLines(n, cmark_node_get_end_line(n));
      }
    }
    if (type == CMARK_NODE_LINK) {
      link = event == CMARK_EVENT_ENTER;
      if (!link && cmark_node_get_start_line(n)) {
        auto r = parsed.Range(n, lineShift);
        auto* last = cmark_node_last_child(n);
        int after = last ? parsed.Range(last, lineShift).b : r.a + 1;
        auto url = Destination(source, r, after);
        if (url.a < url.b)
          result.runs.append({url.a, url.b, false, false, false, true});
      }
    }
    if (event != CMARK_EVENT_ENTER) continue;
    if (type == CMARK_NODE_BLOCK_QUOTE) {
      auto alert = parsed.Classify(n);
      if (alert.kind != AlertKind::None) result.alerts.append(alert);
    } else if (type == CMARK_NODE_CODE_BLOCK) {
      int length, offset;
      char marker;
      if (cmark_node_get_fenced(n, &length, &offset, &marker))
        result.fences.append(parsed.Fence(n, config));
    } else if (type == CMARK_NODE_TEXT) {
      auto r = parsed.Range(n, lineShift);
      const auto literal = Literal(n);
      if (!cmark_node_get_start_line(n)) {
        // GFM splits email addresses out of a positioned text node. Its
        // following fragments have no coordinates. Only advance through
        // exact contiguous matches, never search inside other nodes.
        if (continuation < 0 ||
            QStringView(source).mid(continuation, literal.size()) != literal) {
          continuation = -1;
          continue;
        }
        r = {continuation, continuation + int(literal.size())};
      } else if (link && cmark_node_parent(n) &&
                 cmark_node_get_type(cmark_node_parent(n)) == CMARK_NODE_LINK &&
                 r.a == parsed.Range(cmark_node_parent(n), lineShift).a) {
        // Bare URLs often start one column too early, overlapping the
        // preceding text. Anchor to the verified suffix instead.
        if (!QStringView(source).mid(r.a, r.b - r.a).endsWith(literal))
          continue;
        r.a = r.b - literal.size();
      } else if (QStringView(source).mid(r.a, r.b - r.a).startsWith(literal)) {
        r.b = r.a + literal.size();
      }
      continuation = r.b;
      if (!bold && !italic && !link) continue;
      while (math != result.formulas.cend() && math->source.b <= r.a) ++math;
      for (auto f = math; f != result.formulas.cend() && f->source.a < r.b;
           ++f) {
        add(r.a, f->source.a);
        r.a = f->source.b;
      }
      add(r.a, r.b);
    }
  }
  return result;
}

QList<Alert> MarkdownAlerts(const QString& source) {
  QList<Alert> alerts;
  if (!source.contains("[!")) return alerts;
  std::lock_guard guard(parser_mutex);
  ParsedSource parsed(source);
  QList<Formula> formulas;
  auto root = parsed.Parse(formulas);
  for (auto* n = cmark_node_first_child(root.get()); n;
       n = cmark_node_next(n)) {
    auto alert = parsed.Classify(n);
    if (alert.kind != AlertKind::None) alerts.append(alert);
  }
  return alerts;
}

bool ChangeAlert(Session& session, AlertKind kind) {
  std::lock_guard guard(parser_mutex);
  const auto& s = session.text.body;
  ParsedSource parsed(s);
  QList<Formula> math;
  auto root = parsed.Parse(math);
  int a = session.pos.start(), b = session.pos.end();
  const bool caret = a == b;
  Node* first = nullptr;
  int gap = a;
  for (auto* n = cmark_node_first_child(root.get()); n;
       n = cmark_node_next(n)) {
    auto r = parsed.Lines(n);
    if (r.b < a || r.a > b) continue;
    if (!caret &&
        (r.a < a || r.b > b || !s.mid(gap, r.a - gap).trimmed().isEmpty()))
      return false;
    if (Kind(n) != "paragraph" && Kind(n) != "block_quote") return false;
    if (first && (Kind(first) != "paragraph" || Kind(n) != "paragraph"))
      return false;
    if (!first) first = n;
    gap = r.b;
  }
  if (!caret && (!first || parsed.Lines(first).a != a || gap != b))
    return false;
  if (caret && first) {
    for (const auto& f : math)
      if (a >= f.source.a && a < f.source.b) return false;
    std::unique_ptr<cmark_iter, decltype(&cmark_iter_free)> it(
        cmark_iter_new(first), cmark_iter_free);
    while (cmark_iter_next(it.get()) != CMARK_EVENT_DONE) {
      auto* n = cmark_iter_get_node(it.get());
      auto type = Kind(n);
      if (type != "table" && type != "code_block" && type != "code" &&
          type != "html_block")
        continue;
      auto range = type == "code" ? parsed.Range(n) : parsed.Lines(n);
      if (a >= range.a && a <= range.b) return false;
    }
    a = parsed.Lines(first).a;
    b = parsed.Lines(first).b;
  }
  Alert old = first ? parsed.Classify(first) : Alert{};
  if (kind == old.kind) return kind != AlertKind::None;
  Selection edit{a, b}, next = session.pos;
  const auto token = "[!" + AlertTitle(kind).toUpper() + "]";
  const auto header = "> " + token + "\n";
  QString replacement;
  bool wrap = false;
  if (old.kind != AlertKind::None) {
    if (kind != AlertKind::None) {
      edit = old.token;
      replacement = token;
    } else if (old.markerLine.b >= b) {
      replacement = "> ";
    } else {
      edit = old.markerLine;
    }
  } else if (!first) {
    if ((a && s[a - 1] != '\n') || (a < s.size() && s[a] != '\n')) return false;
    replacement = header + "> ";
  } else if (Kind(first) == "block_quote") {
    edit.b = a;
    replacement = header;
  } else {
    wrap = true;
    replacement = header;
    int at = a;
    for (const auto& line : s.mid(a, b - a).split('\n')) {
      if (at != a) replacement += '\n';
      replacement += line.trimmed().isEmpty() ? ">" : "> ";
      if (caret && session.pos.a >= at && session.pos.a <= at + line.size())
        next.a = next.b = a + int(replacement.size()) + session.pos.a - at;
      replacement += line;
      at += line.size() + 1;
    }
  }
  int delta = replacement.size() - (edit.b - edit.a);
  // Require one exact replacement container. Lazy continuations can otherwise
  // absorb neighbours, or a second marker can become the new header.
  auto candidate = QString(s).replace(edit.a, edit.b - edit.a, replacement);
  ParsedSource check(candidate);
  QList<Formula> after;
  auto tree = check.Parse(after);
  for (auto* n = cmark_node_first_child(tree.get()); n;
       n = cmark_node_next(n)) {
    auto r = check.Lines(n);
    if (r.a != a || r.b != b + delta || Kind(n) != "block_quote" ||
        check.Classify(n).kind != kind)
      continue;
    if (!caret) {
      next = next.a < next.b ? Selection{a, r.b} : Selection{r.b, a};
    } else if (!wrap) {
      int p = session.pos.a;
      p = p >= edit.b ? p + delta : p < edit.a ? p : edit.a;
      next = {p, p};
    }
    session.Edit(edit, replacement, next, wrap);
    return true;
  }
  return false;
}

formatting::Structure formatting::Analyze(const QString& source) {
  std::lock_guard guard(parser_mutex);
  ParsedSource parsed(source);
  QList<Formula> formulas;
  auto root = parsed.Parse(formulas);
  Structure result;
  // GFM XML omits source coordinates but retains hierarchy, attributes,
  // literals, links, breaks and list properties. Include masked math too.
  auto* xml = cmark_render_xml(root.get(), CMARK_OPT_DEFAULT);
  if (!xml) {
    result.unsafe = true;
    return result;
  }
  result.semantic = xml;
  cmark_get_default_mem_allocator()->free(xml);
  for (const auto& f : formulas) {
    result.semantic += '\0';
    result.semantic += source.mid(f.source.a, f.source.b - f.source.a).toUtf8();
  }
  listing::Config plain;
  plain.enabled = false;
  QBitArray math(source.size());
  for (const auto& f : formulas) math.fill(true, f.source.a, f.source.b);
  std::unique_ptr<cmark_iter, decltype(&cmark_iter_free)> it(
      cmark_iter_new(root.get()), cmark_iter_free);
  while (auto event = cmark_iter_next(it.get())) {
    if (event == CMARK_EVENT_DONE) break;
    if (event != CMARK_EVENT_ENTER) continue;
    auto* n = cmark_iter_get_node(it.get());
    auto kind = Kind(n);
    if (kind == "code_block") {
      int length, offset;
      char marker;
      if (cmark_node_get_fenced(n, &length, &offset, &marker) &&
          !parsed.Fence(n, plain).closed)
        result.unsafe = true;
    }
    if (kind == "tasklist")
      result.semantic +=
          cmark_gfm_extensions_get_tasklist_item_checked(n) ? '1' : '0';
    int cols = kind == "table" ? cmark_gfm_extensions_get_table_columns(n) : 0;
    if (cols) {
      result.semantic += QByteArray::number(cols) + ':';
      result.semantic.append(reinterpret_cast<const char*>(
                                 cmark_gfm_extensions_get_table_alignments(n)),
                             cols);
    }
    if (cmark_node_parent(n) != root.get()) continue;
    if (cols) {
      const int last = cmark_node_get_end_line(n);
      const int first = cmark_node_get_start_line(n);
      if (first < 1 || last > parsed.LineCount()) continue;
      for (int i = first + 1; i < last; ++i) {
        const auto row = parsed.Line(i);
        const auto extra = ExtraCells(source, math, row.a, row.b, cols);
        if (extra.a != extra.b) {
          cols = 0;
          break;
        }
      }
    }
    auto alert = parsed.Classify(n);
    if (alert.kind != AlertKind::None) {
      result.semantic += '\0';
      result.semantic += AlertTitle(alert.kind).toUtf8();
      result.semantic +=
          source.mid(alert.source.a, alert.source.b - alert.source.a).toUtf8();
    }
    bool simple = kind == "paragraph" || kind == "heading";
    for (auto* child = cmark_node_first_child(n); child && simple;
         child = cmark_node_next(child))
      simple = Kind(child) == "text" || Kind(child) == "softbreak";
    result.blocks.append(
        {cmark_node_get_start_line(n) - 1, cmark_node_get_end_line(n) - 1,
         kind == "heading" ? cmark_node_get_heading_level(n) : 0, cols,
         simple});
  }
  return result;
}

Style::Style() {
  code = QFontDatabase::systemFont(QFontDatabase::FixedFont);
  code.setPointSize(11);
  codeBlock = code;
  std::array<int, 7> sizes{11, 18, 16, 15, 14, 13, 12};
  for (int i = 0; i < 7; ++i) {
    fonts[i].setPointSize(sizes[i]);
    fonts[i].setBold(i > 0);
  }
}
QList<listing::Fence> CodeFences(const QString& source,
                                 const listing::Config& config,
                                 QList<Formula>& formulas) {
  formulas.clear();
  return ParsedSource(source).Fences(config, formulas);
}
QList<Formula> FormulaRanges(const QString& source) {
  return ParsedSource(source).Ranges();
}
QString MathResult::Diagnostic(int start) const {
  if (offset < 0) return error;
  return error + QCoreApplication::translate("Markdown", " at position %1")
                     .arg(start + offset + 1);
}
MathResult Math(const QString& body, bool display, FormulaFont font) {
  auto bytes = body.toUtf8();
  texrender::Options options;
  options.formula_style = display ? texrender::FormulaStyle::kBlock
                                  : texrender::FormulaStyle::kLine;
  using Font = texrender::FontStyle;
  constexpr Font fonts[]{Font::kNormal, Font::kBold, Font::kItalic,
                         Font::kBoldItalic};
  options.font_style = fonts[int(font)];
  auto res =
      texrender::Render(bytes.toStdString(), texrender::Format::kPng, options);
  MathResult result;
  if (auto* img = std::get_if<texrender::Image>(&res)) {
    result.image =
        QImage::fromData(img->bytes.data(), img->bytes.size(), "PNG");
    result.width = img->width;
    result.height = img->height;
    result.baseline = img->baseline;
    if (result.image.isNull())
      result.error = QCoreApplication::translate(
          "Markdown", "Cannot decode formula image.");
    return result;
  }
  auto& err = std::get<texrender::Error>(res);
  using Code = texrender::ErrorCode;
  switch (err.code) {
    case Code::kEmpty:
      result.error = QCoreApplication::translate("Markdown", "Empty formula");
      break;
    case Code::kUnknownCommand:
      result.error =
          QCoreApplication::translate("Markdown", "Unknown TeX command");
      break;
    case Code::kSyntax:
      result.error =
          QCoreApplication::translate("Markdown", "Invalid formula syntax");
      break;
    case Code::kLimit:
      result.error =
          QCoreApplication::translate("Markdown", "Formula limit exceeded");
      break;
    case Code::kInvalidOption:
      result.error =
          QCoreApplication::translate("Markdown", "Invalid formula options");
      break;
    case Code::kEncoding:
      result.error =
          QCoreApplication::translate("Markdown", "Formula encoding failed");
      break;
  }
  if (err.position)
    result.offset = QString::fromUtf8(bytes.left(*err.position)).size();
  return result;
}
Rendered Render(const Input& input) { return Builder(input).Run(); }
static void OutputDiagrams(Input& input, Cancellation cancel) {
  if (input.mermaid) {
    listing::Config plain;
    plain.enabled = false;
    QList<Formula> math;
    QStringList sources;
    for (const auto& fence : CodeFences(input.source, plain, math))
      if (listing::EligibleForDiagram(fence)) sources.append(fence.literal);
    input.diagrams = BuildDiagrams(sources, true, cancel);
  }
}
docx::Result ImportWord(QString file, Cancellation cancel) {
  auto result = docx::Import(file, cancel);
  if (!result.error.isEmpty() || result.markdown.isEmpty()) return result;
  // Check the active constructs with the exact grammar used for preview.
  std::lock_guard guard(parser_mutex);
  ParsedSource source(result.markdown);
  QList<Formula> formulas;
  auto root = source.Parse(formulas);
  bool valid = formulas.empty();
  int images = 0, breaks = 0, links = 0, headings = 0, tables = 0;
  std::unique_ptr<cmark_iter, decltype(&cmark_iter_free)> it(
      cmark_iter_new(root.get()), cmark_iter_free);
  while (valid) {
    auto event = cmark_iter_next(it.get());
    if (event == CMARK_EVENT_DONE) break;
    if (event != CMARK_EVENT_ENTER) continue;
    auto* n = cmark_iter_get_node(it.get());
    auto kind = Kind(n);
    if (kind == "heading") ++headings;
    if (kind == "table") ++tables;
    if (kind == "image") {
      ++images;
      valid = result.images.contains(QString::fromUtf8(cmark_node_get_url(n)));
    } else if (kind == "link") {
      valid = links < result.links.size() &&
              result.links[links] == QString::fromUtf8(cmark_node_get_url(n));
      ++links;
    } else if (kind == "html_block") {
      valid = Literal(n).trimmed() == "<!-- pagebreak -->";
      ++breaks;
    } else if (kind == "html_inline" || kind == "code_block" ||
               kind == "thematic_break" || kind == "code" ||
               source.Classify(n).kind != AlertKind::None)
      valid = false;
  }
  if (!valid || images != result.pictures || links != result.links.size() ||
      breaks != result.breaks || headings != result.headings ||
      tables != result.tables) {
    result = {};
    result.error =
        "The Markdown parser could not preserve the imported structure safely.";
  }
  return result;
}
docx::Result ExportWord(Input input, Cancellation cancel) {
  OutputDiagrams(input, cancel);
  std::unique_lock lock(parser_mutex);
  ParsedSource source(input.source);
  QList<Formula> formulas;
  auto root = source.Parse(formulas);
  source.HideMarkers(root.get());
  auto convert = [&](auto&& self, Node* n, int depth) -> docx::Node {
    docx::Node out;
    if (cancel && cancel->load()) return out;
    out.line = cmark_node_get_start_line(n);
    out.kind = Kind(n);
    if (depth > 128) {
      out.kind = "unsupported";
      return out;
    }
    if (out.kind == "block_quote") {
      auto alert = source.Classify(n);
      if (alert.kind != AlertKind::None) out.text = AlertTitle(alert.kind);
    } else if (out.kind == "heading")
      out.level = cmark_node_get_heading_level(n);
    else if (out.kind == "list") {
      out.level = cmark_node_get_list_type(n) == CMARK_ORDERED_LIST;
      if (out.level) out.start = cmark_node_get_list_start(n);
    } else if (out.kind == "tasklist")
      out.text =
          cmark_gfm_extensions_get_tasklist_item_checked(n) ? "[x] " : "[ ] ";
    else if (out.kind == "image") {
      out.text = Label(n);
      out.image = Resource(input, QString::fromUtf8(cmark_node_get_url(n)));
      return out;
    } else if (out.kind == "link")
      out.url = QString::fromUtf8(cmark_node_get_url(n));
    else if (out.kind == "code_block") {
      out.text = Literal(n);
      int length = 0, offset = 0;
      char fence = 0;
      if (cmark_node_get_fenced(n, &length, &offset, &fence)) {
        auto f = source.Fence(n, input.style.highlights, false);
        out.url = f.language;
        if (listing::EligibleForDiagram(f)) {
          out.kind = "diagram";
          if (input.mermaid) out.image = input.diagrams.value(f.literal).image;
        }
      }
    } else if (out.kind == "text" && Literal(n).contains(QChar(1))) {
      auto range = source.Range(n);
      auto value = Literal(n);
      out.kind = "group";
      int pos = 0;
      auto plain = [&](QString text) {
        auto& part = out.children.emplaceBack();
        part.kind = "text";
        part.line = out.line;
        part.text = text;
      };
      for (auto& f : formulas) {
        if (f.source.b <= range.a || f.source.a >= range.b) continue;
        int left = qMax(range.a, f.source.a), right = qMin(range.b, f.source.b);
        int count = input.source.mid(left, right - left).toUtf8().size();
        int at = value.indexOf(QString(count, QChar(1)), pos);
        if (at < 0) continue;
        plain(value.mid(pos, at - pos));
        if (f.source.a >= range.a) {
          auto& eq = out.children.emplaceBack();
          eq.kind = "formula";
          eq.line = out.line;
          eq.text = input.source.mid(f.source.a, f.source.b - f.source.a);
          eq.image = Math(input.source.mid(f.body.a, f.body.b - f.body.a),
                          f.display, input.style.formulaFont)
                         .image;
        }
        pos = at + count;
      }
      plain(value.mid(pos));
    } else if (!cmark_node_first_child(n))
      out.text = Literal(n);
    for (auto* child = cmark_node_first_child(n); child;
         child = cmark_node_next(child))
      out.children.append(self(self, child, depth + 1));
    if (out.kind == "table") {
      auto* align = cmark_gfm_extensions_get_table_alignments(n);
      int count = cmark_gfm_extensions_get_table_columns(n);
      if (align)
        for (auto& row : out.children)
          for (int i = 0; i < count && i < row.children.size(); ++i)
            row.children[i].level = align[i];
    }
    return out;
  };
  auto& layout = input.style.page;
  auto font = input.style.fonts[0];
  auto model = convert(convert, root.get(), 0);
  root.reset();
  lock.unlock();
  return docx::Export(
      model,
      {layout.fullRectPoints().size(), layout.marginsPoints(), font.family(),
       font.pointSizeF() > 0 ? font.pointSizeF() : 12},
      cancel);
}
Rendered RenderOutput(Input input, Cancellation cancel) {
  OutputDiagrams(input, cancel);
  return Render(input);
}
QList<OutlineEntry> DocumentOutline(const QString& source) {
  return ParsedSource(source).Outline();
}
QList<Diagnostic> MarkdownDiagnostics(const QString& source) {
  return ParsedSource(source).Diagnostics();
}
int Rendered::ToView(int source) const {
  for (const auto& a : alerts) {
    if (source >= a.source.a && source < a.token.b) return a.first.position();
    if (source == a.source.b) return a.Visual().b;
    if (a.first == a.last && source >= a.token.b && source <= a.source.b)
      return a.Visual().b;
  }
  int last = 0, end = 0;
  for (auto& x : spans) {
    if (source < x.source.a)
      return x.source.a - source <= source - end ? x.visual.a : last;
    if (source <= x.source.b)
      return x.direct ? x.visual.a + source - x.source.a
             : source - x.source.a < x.source.b - source ? x.visual.a
                                                         : x.visual.b;
    last = x.visual.b;
    end = x.source.b;
  }
  return last;
}
int Rendered::ToSource(int view, bool left) const {
  for (const auto& a : alerts) {
    if (a.first == a.last && view == a.Visual().b) return a.source.b;
    if (view >= a.first.position() &&
        view < a.first.position() + a.first.length())
      return a.token.a;
  }
  int last = 0, directEnd = -1;
  for (auto& x : spans) {
    if (view == x.visual.a && x.kind == "empty_cell") return x.source.a;
    if (view < x.visual.a) return left || view == directEnd ? last : x.source.a;
    if (view < x.visual.b || (view == x.visual.b && left))
      return x.direct ? x.source.a + view - x.visual.a
                      : (view == x.visual.a ? x.source.a : x.source.b);
    last = x.source.b;
    directEnd = x.direct ? x.visual.b : -1;
  }
  return last;
}
Selection Rendered::Range(Selection view) const {
  int a = ToSource(view.start()), b = ToSource(view.end(), true);
  for (const auto& alert : alerts) {
    auto v = alert.Visual();
    if (view.start() <= v.a && view.end() >= v.b) {
      if (view.start() == v.a) a = alert.source.a;
      if (view.end() == v.b) b = alert.source.b;
    }
  }
  if (view.a == view.b) {
    for (auto& x : spans)
      if (x.visual.b == view.a && x.direct) {
        a = x.source.b;
        break;
      }
    b = a;
  }
  return view.a <= view.b ? Selection{a, b} : Selection{b, a};
}
bool Rendered::Editable(Selection v) const {
  for (const auto& a : alerts) {
    auto region = a.Visual();
    if (v.end() < region.a || v.start() > region.b) continue;
    if (a.first == a.last && v.a == v.b && v.a == region.b) continue;
    if (v.start() < a.first.position() + a.first.length() || v.end() > region.b)
      return false;
  }
  if (spans.isEmpty()) return doc->isEmpty();
  if (v.start() < spans.first().visual.a) return false;
  for (auto& x : spans) {
    if (x.kind == "diagram" &&
        (v.a == v.b ? v.a >= x.visual.a && v.a <= x.visual.b
                    : v.start() < x.visual.b && v.end() > x.visual.a &&
                          (v.start() != x.visual.a || v.end() != x.visual.b)))
      return false;
    if (v.a == v.b && !x.direct && v.a > x.visual.a && v.a < x.visual.b)
      return false;
    if (x.direct || x.visual.b <= v.start() || x.visual.a >= v.end()) continue;
    if (v.start() > x.visual.a || v.end() < x.visual.b) return false;
  }
  if (v.a != v.b) {
    auto r = Range(v);
    if (r.start() == r.end()) return false;
    for (auto& x : elements) {
      if (x.kind != "link" && x.kind != "emph" && x.kind != "strong" &&
          x.kind != "strikethrough" && x.kind != "code" &&
          x.kind != "table_cell" && x.kind != "code_block")
        continue;
      bool inside_start = r.start() > x.source.a && r.start() < x.source.b;
      bool inside_end = r.end() > x.source.a && r.end() < x.source.b;
      if (inside_start != inside_end &&
          !(r.start() >= x.source.a && r.end() <= x.source.b))
        return false;
    }
  }
  return true;
}
bool Span::WouldCloseFence(const QString& source_text, Selection range,
                           const QString& replacement) const {
  if (!fenced || range.start() < source.a || range.end() > source.b)
    return false;
  // Include the complete prefix: indentation is relative to the enclosing
  // lists and quotes. Stop before the original closing fence. Every body line
  // must still be literal, even if the very last line looks like a fence.
  const auto openingLine = QStringView(source_text).left(source.a).count('\n');
  auto candidate = source_text.left(source.b);
  candidate.replace(range.start(), range.end() - range.start(),
                    Text::Parse(replacement).body);
  candidate += '\n';
  auto expected = QStringView(candidate).mid(source.a).count('\n');
  std::lock_guard guard(parser_mutex);
  QList<Formula> formulas;
  auto tree = ParsedSource(candidate).Parse(formulas);
  std::unique_ptr<cmark_iter, decltype(&cmark_iter_free)> it(
      cmark_iter_new(tree.get()), cmark_iter_free);
  while (cmark_iter_next(it.get()) != CMARK_EVENT_DONE) {
    auto* node = cmark_iter_get_node(it.get());
    if (cmark_node_get_type(node) == CMARK_NODE_CODE_BLOCK &&
        cmark_node_get_start_line(node) == openingLine)
      return Literal(node).count('\n') != expected;
  }
  return true;
}

QString Rendered::LiteralPaste(Selection source, const QString& text) const {
  for (const auto& span : spans) {
    if ((span.kind == "code" || span.kind == "code_block") &&
        source.start() >= span.source.a && source.end() <= span.source.b)
      return text;
  }
  return EscapeMarkdown(text);
}
QString EscapeMarkdown(QString text) {
  static const QRegularExpression syntax(R"(([\\`*_\[\]{}()#+.!<>|~$&=-]))");
  QString out;
  int position = 0;
  auto matches = syntax.globalMatch(text);
  while (matches.hasNext()) {
    auto m = matches.next();
    out +=
        text.mid(position, m.capturedStart() - position) + "\\" + m.captured();
    position = m.capturedEnd();
  }
  return out + text.mid(position);
}
QString PageBreakEdit(const QString& source, Selection sel) {
  QString before = source.left(sel.start()), after = source.mid(sel.end());
  return (before.isEmpty() || before.endsWith("\n\n") ? QString()
          : before.endsWith('\n')                     ? "\n"
                                                      : "\n\n") +
         "<!-- pagebreak -->" +
         (after.isEmpty() || after.startsWith("\n\n") ? QString()
          : after.startsWith('\n')                    ? "\n"
                                                      : "\n\n");
}

namespace {
constexpr int kMarginFlags =
    Qt::AlignCenter | int(Qt::TextWordWrap) | int(Qt::TextWrapAnywhere);
QFont MarginFont(const Style& style) {
  auto font = style.fonts[0];
  font.setPixelSize(10);  // Logical page units are typographic points.
  return font;
}
// Coordinates relative to the top left of the document body.
QRectF MarginBox(const Style& style, bool top) {
  const auto body = style.page.paintRectPoints();
  const auto sheet = style.page.fullRectPoints();
  if (top)
    return {0., -double(body.y()), double(body.width()), double(body.y())};
  return {0., double(body.height()), double(body.width()),
          double(sheet.bottom() - body.bottom())};
}
struct FooterLayout {
  QRectF number, text;
  QString label;
  int numberFlags = Qt::AlignCenter;
  int textFlags = kMarginFlags;
};

FooterLayout LayoutFooter(const Style& style, int page) {
  const auto box = MarginBox(style, false);
  FooterLayout row{box, box, {}};
  if (!style.numbers) return row;
  row.label = QString::number(page + 1);
  if (!style.footer.enabled || style.footer.text.trimmed().isEmpty())
    return row;

  const QFontMetricsF metrics(MarginFont(style));
  // Reserve a stable gutter so the footer does not rewrap at page 10 or 100.
  const auto gutter = qMax(metrics.horizontalAdvance("8888"),
                           metrics.horizontalAdvance(row.label)) +
                      8;
  const bool odd = (page % 2 == 0);  // Page indices start at zero.
  if (odd)
    row.text.adjust(0, 0, -gutter, 0);
  else
    row.text.adjust(gutter, 0, 0, 0);
  row.textFlags = (kMarginFlags & ~int(Qt::AlignHCenter)) | Qt::AlignAbsolute |
                  (odd ? Qt::AlignLeft : Qt::AlignRight);
  // For a multi-line footer, align the number with its first line.
  const auto lines =
      metrics.boundingRect(row.text, row.textFlags, style.footer.text);
  row.number.setTop(lines.top());
  row.numberFlags =
      Qt::AlignTop | Qt::AlignAbsolute | (odd ? Qt::AlignRight : Qt::AlignLeft);
  return row;
}
}  // namespace

bool Style::MarginFits(bool top) const {
  const auto& block = top ? header : footer;
  const QFontMetricsF metrics(MarginFont(*this));
  if (!top && numbers && MarginBox(*this, false).height() < metrics.height())
    return false;
  if (!block.enabled || block.text.trimmed().isEmpty()) return true;
  const auto box = top ? MarginBox(*this, true) : LayoutFooter(*this, 0).text;
  if (box.isEmpty()) return false;
  const auto bounds = metrics.boundingRect(box, kMarginFlags, block.text);
  return bounds.width() <= box.width() && bounds.height() <= box.height();
}

void DrawPageFurniture(QPainter& p, const Style& style, const QRectF& content,
                       int page) {
  p.save();
  p.translate(content.topLeft());
  p.setPen(Qt::black);
  p.setFont(MarginFont(style));
  if (style.header.enabled)
    p.drawText(MarginBox(style, true), kMarginFlags, style.header.text);
  const auto row = LayoutFooter(style, page);
  if (style.numbers) p.drawText(row.number, row.numberFlags, row.label);
  if (style.footer.enabled)
    p.drawText(row.text, row.textFlags, style.footer.text);
  p.restore();
}

void DrawAlerts(QPainter& p, QTextDocument& doc, QRectF clip, bool mono) {
  const auto alerts = doc.property("alerts").value<QList<Alert>>();
  if (alerts.isEmpty()) return;
  auto* layout = doc.documentLayout();
  p.save();
  p.setClipRect(clip, Qt::IntersectClip);
  p.setRenderHint(QPainter::Antialiasing);
  double em = doc.defaultFont().pixelSize();
  for (const auto& a : alerts) {
    auto start = layout->blockBoundingRect(a.first);
    auto end = layout->blockBoundingRect(a.last);
    auto line = a.first.layout()->lineAt(0);
    double y = start.top() + line.y();
    if (y > clip.bottom() || end.bottom() < clip.top()) continue;
    QColor ink = mono ? Qt::black : AlertColor(a.kind, false);
    p.fillRect(QRectF(0, y, alertBar, end.bottom() - y).intersected(clip), ink);
    QRectF icon(alertInset, y + (line.height() - em) / 2, em, em);
    if (icon.intersects(clip)) {
      QSvgRenderer svg(AlertIcon(a.kind, ink.name()).toUtf8());
      svg.render(&p, icon);
    }
  }
  p.restore();
}

void DrawPage(QPainter& p, QTextDocument& doc, const Style& style, int page) {
  p.save();
  auto margins = style.page.paintRectPoints().topLeft();
  double y = doc.pageSize().height() * page;
  p.translate(margins.x(), margins.y() - y);
  auto bounds = QRectF(QPointF(0, y), doc.pageSize());
  DrawPageFurniture(p, style, bounds, page);
  p.setClipRect(bounds);
  DrawAlerts(p, doc, bounds, doc.property("monochrome").toBool());
  QAbstractTextDocumentLayout::PaintContext ctx;
  ctx.clip = bounds;
  ctx.palette.setColor(QPalette::Text, Qt::black);
  doc.documentLayout()->draw(&p, ctx);
  p.restore();
}
