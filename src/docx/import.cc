#include <QBuffer>
#include <QFileInfo>
#include <QImageReader>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>

#include "package.h"
namespace docx {
namespace {
bool on(const Element& e, QString key) {
  auto val = e.get(key).val();
  return e.has(key) && val != "0" && val != "off" && val != "false";
}
QString escape(QString s) {
  s.replace('\n', ' ').replace('\r', ' ').replace('\t', ' ');
  static const QRegularExpression special(R"(([\\`*_\[\]<>|~$&#]))");
  static const QRegularExpression marker(R"((^|\s)(\d{1,9})([.)])(?=\s))");
  s.replace(special, "\\\\1");
  s.replace(marker, "\\1\\2\\\\3");
  s.replace('-', QStringLiteral("&#45;")).replace('+', QStringLiteral("&#43;"));
  s.replace('=', QStringLiteral("&#61;")).replace(':', QStringLiteral("&#58;"));
  s.replace('@', QStringLiteral("&#64;")).replace("www.", "www&#46;");
  return s;
}
struct Format {
  bool bold = false, italic = false, strike = false, hidden = false;
  bool operator==(const Format&) const = default;
  void apply(const Element& e) {
    if (e.has("b")) bold = on(e, "b");
    if (e.has("i")) italic = on(e, "i");
    if (e.has("strike")) strike = on(e, "strike");
    if (e.has("vanish")) hidden = on(e, "vanish");
    hidden |= on(e, "webHidden") || on(e, "specVanish");
  }
};
struct Reader {
  const Package& package;
  Result result;
  QMap<QString, Element> styles, abstracts, nums;
  QMap<QString, QString> images;
  QString location, heading, folder;
  int fields = 0, tableNo = 0, paraNo = 0;
  QList<int> widths;
  QStringList moves;
  bool revision(const Element& e) {
    auto tag = e.tag;
    if (tag == "moveFromRangeStart" || tag == "moveToRangeStart") {
      auto id = e.attr("id");
      require(!id.isEmpty(), "Missing move revision ID");
      moves << tag.chopped(5) + ":" + id;
      warn("REVISION", "Unresolved move; meaning may change",
           "Skipped; resolve revisions in Word");
      return true;
    }
    if (tag == "moveFromRangeEnd" || tag == "moveToRangeEnd") {
      require(!moves.empty() &&
                  moves.takeLast() == tag.chopped(3) + ":" + e.attr("id"),
              "Unmatched move revision");
      return true;
    }
    if (!moves.empty()) return true;
    if (tag == "ins" || tag == "del" || tag == "moveFrom" || tag == "moveTo") {
      warn("REVISION", "Unresolved revision; meaning may change",
           "Skipped; resolve revisions in Word");
      return true;
    }
    return false;
  }
  QMap<QString, int> counters;
  explicit Reader(const Package& p) : package(p) {}
  void warn(QString code, QString why, QString action = "Skipped",
            bool skip = true) {
    auto& list = result.issues;
    if (!list.empty() && list.last().code == "I-" + code &&
        list.last().location == location && list.last().reason == why) {
      ++list.last().count;
      return;
    }
    require(list.size() < 50000, "Too many conversion issues");
    list.append({"I-" + code, location, why, action, skip});
  }
  void styleLoss() {
    warn("STYLE", "Unsupported formatting", "Kept text", false);
  }
  QList<Element> chain(QString id) {
    QList<Element> out;
    QSet<QString> seen;
    while (!id.isEmpty()) {
      if (seen.contains(id) || !styles.contains(id) || seen.size() >= 64) {
        styleLoss();
        break;
      }
      seen.insert(id);
      auto e = styles.value(id);
      out.prepend(e);
      id = e.get("basedOn").val();
    }
    return out;
  }
  QString picture(const Element& d) {
    auto& in = d.get(wp + "#inline");
    auto& image =
        in.get(a + "#graphic").get(a + "#graphicData").get(pic + "#pic");
    auto id = image.get(pic + "#blipFill").get(a + "#blip").attr("embed", r);
    auto link = package.links.value(id);
    if (!link.external && link.type == r + "/image" &&
        package.parts.contains(link.target)) {
      if (!images.contains(link.target)) {
        auto bytes = package.parts.value(link.target);
        QBuffer buffer(&bytes);
        buffer.open(QIODevice::ReadOnly);
        QByteArray type = bytes.startsWith("\x89PNG\r\n\x1a\n") ? "png"
                          : bytes.startsWith("\xff\xd8")        ? "jpeg"
                                                                : "";
        if (type.isEmpty()) {
          warn("IMAGE", "Expected PNG or JPEG");
          return {};
        }
        QImageReader decoder(&buffer, type);
        decoder.setAutoDetectImageFormat(false);
        auto fmt = decoder.format();
        auto size = decoder.size();
        QString path;
        if ((fmt == "png" || fmt == "jpeg") && size.isValid() &&
            qint64(size.width()) * size.height() <= 32000000 &&
            !decoder.read().isNull()) {
          path = folder +
                 QString("/image-%1.")
                     .arg(result.images.size() + 1, 3, 10, QChar('0')) +
                 (fmt == "png" ? "png" : "jpg");
          result.images.insert(path, bytes);
        }
        images.insert(link.target, path);
      }
      auto path = images.value(link.target);
      if (!path.isEmpty()) {
        ++result.pictures;
        return "![" + escape(in.get(wp + "#docPr").attr("descr", {})) + "](" +
               path + ")";
      }
    }
    warn("IMAGE", "Unavailable or unsupported inline picture");
    return {};
  }
  QString content(const Element& parent, Format base, bool cell = false) {
    QString out, pending;
    Format current;
    auto flush = [&] {
      auto text = escape(pending);
      pending.clear();
      auto inner = text.trimmed();
      QString stars(current.bold * 2 + current.italic, '*');
      QString strike = current.strike ? "~~" : "";
      if (!inner.isEmpty() && (!stars.isEmpty() || !strike.isEmpty())) {
        if (!out.isEmpty() && out.back() == '*')
          styleLoss();
        else
          text.replace(text.indexOf(inner), inner.size(),
                       strike + stars + inner + stars + strike);
      }
      out += text;
    };
    for (auto& child : parent.children) {
      check(package.cancel);
      auto tag = child.tag;
      if (revision(child)) continue;
      if (tag == "pPr" || tag == "bookmarkStart" || tag == "bookmarkEnd" ||
          tag == "proofErr")
        continue;
      if (tag == "r") {
        auto& pr = child.get("rPr");
        auto f = base;
        for (auto& style : chain(pr.get("rStyle").val()))
          f.apply(style.get("rPr"));
        f.apply(pr);
        if (pr.has("color") || pr.has("u") ||
            !pr.get("rFonts").attr("ascii").isEmpty() || pr.has("sz") ||
            pr.has("highlight") || pr.has("vertAlign"))
          styleLoss();
        if (f.hidden && !fields) warn("UNSUPPORTED", "Hidden text");
        for (auto& part : child.children) {
          auto k = part.tag;
          if (k == "fldChar") {
            auto type = part.attr("fldCharType");
            if (type == "begin") {
              if (!fields++) warn("UNSUPPORTED", "Word field");
            } else if (type == "end")
              require(--fields >= 0, "Unmatched field end");
            else
              require(fields && type == "separate", "Invalid field boundary");
            continue;
          }
          if (fields || f.hidden || k == "rPr" || k == "lastRenderedPageBreak")
            continue;
          require(k != "instrText", "Field without start");
          if (k == "t") {
            if (current != f) flush();
            current = f;
            pending += part.text;
            continue;
          }
          flush();
          if (k == "drawing")
            out += picture(part);
          else if (k == "tab")
            out += "&#9;";
          else if (k == "br" && part.attr("type") == "page") {
            if (parent.tag == "p" &&
                parent.children.size() == 1 + parent.has("pPr") &&
                child.children.size() == 1 + child.has("rPr") && !cell) {
              out += "<!-- pagebreak -->";
              ++result.breaks;
            } else
              warn("BREAK", "Page break inside content");
          } else if (k == "br" || k == "cr")
            out += "  \n";
          else
            warn(k == "math" ? "MATH" : "UNSUPPORTED", k);
        }
      } else if (tag == "hyperlink") {
        flush();
        auto text = content(child, base, cell);
        auto l = package.links.value(child.attr("id", r));
        if (text.isEmpty()) continue;
        if (l.type == r + "/hyperlink" && l.external && safeLink(l.target)) {
          auto target = QUrl(l.target)
                            .toString(QUrl::FullyEncoded)
                            .replace("(", "%28")
                            .replace(")", "%29")
                            .replace("|", "%7C");
          result.links << target;
          out +=
              "[" + text + "](" + QString(target).replace("&", "&amp;") + ")";
        } else {
          out += text;
          warn("LINK", "Unsupported hyperlink", "Kept label", false);
        }
      } else if (!fields)
        warn(tag == "math" ? "MATH" : "UNSUPPORTED", tag);
    }
    flush();
    return out;
  }
  QString paragraph(const Element& p) {
    auto& pr = p.get("pPr");
    auto id = pr.get("pStyle").val();
    int level = 0;
    bool quote = false;
    Format fmt;
    Element num;
    auto properties = [&](const Element& props) {
      if (props.has("outlineLvl"))
        level = props.get("outlineLvl").val().toInt() + 1;
      if (props.has("numPr")) num = props.get("numPr");
    };
    if (id.isEmpty() && styles.contains("Normal")) id = "Normal";
    for (auto& style : chain(id)) {
      auto key = style.attr("styleId");
      if (key.startsWith("Heading")) level = key.mid(7).toInt();
      if (key == "Quote") quote = true;
      properties(style.get("pPr"));
      auto props = style.get("rPr");
      if (!level)
        fmt.apply(props);
      else
        fmt.hidden |= on(props, "vanish") || on(props, "webHidden");
    }
    properties(pr);
    auto alignment = pr.get("jc").val();
    if ((!alignment.isEmpty() && alignment != "start" && alignment != "left") ||
        pr.has("spacing") || pr.has("ind"))
      styleLoss();
    auto text = content(p, fmt);
    if (text.trimmed().isEmpty()) return {};
    if (text == "<!-- pagebreak -->") return text;
    if (text.startsWith(' ')) text.replace(0, 1, "&#32;");
    if (text.endsWith(' ')) text.replace(text.size() - 1, 1, "&#32;");
    if (level > 0 && level <= 6) {
      ++result.headings;
      heading = text.left(100);
      widths.clear();
      return QString(level, '#') + " " + text;
    }
    if (level > 6 && level != 10) styleLoss();
    ++result.paragraphs;
    auto key = num.get("numId").val();
    if (!key.isEmpty() && key != "0") {
      int depth = num.get("ilvl").val().toInt();
      auto instance = nums.value(key);
      auto def = abstracts.value(instance.get("abstractNumId").val());
      for (auto& l : def.children) {
        if (l.tag != "lvl" || l.attr("ilvl").toInt() != depth || depth < 0 ||
            depth > 2 || depth > widths.size())
          continue;
        auto type = l.get("numFmt").val();
        if (type != "bullet" && type != "decimal") break;
        auto pattern = l.get("lvlText").val();
        auto placeholder = "%" + QString::number(depth + 1);
        if (type == "decimal" && !pattern.isEmpty() &&
            pattern != placeholder + "." && pattern != placeholder + ")")
          break;
        int begin = l.has("start") ? l.get("start").val().toInt() : 1;
        for (auto& o : instance.children)
          if (o.tag == "lvlOverride" && o.attr("ilvl").toInt() == depth &&
              o.has("startOverride"))
            begin = o.get("startOverride").val().toInt();
        QString index = key + ":" + QString::number(depth);
        int number = counters.value(index, begin);
        if (number < 0 || number > 999999999) break;
        counters[index] = number + 1;
        for (int i = depth + 1; i < 3; ++i)
          counters.remove(key + ":" + QString::number(i));
        QString marker =
            type == "bullet" ? "- " : QString::number(number) + ". ";
        widths.resize(depth);
        int indent = 0;
        for (auto v : widths) indent += v;
        widths.append(marker.size());
        return QString(indent, ' ') + marker +
               text.replace("\n", "\n" + QString(indent + marker.size(), ' '));
      }
      warn("NUMBERING", "Unsupported list", "Kept paragraph", false);
    }
    widths.clear();
    return quote ? "> " + text.replace("\n", "\n> ") : text;
  }
  QString table(const Element& table) {
    widths.clear();
    bool header = false;
    int cols = 0, priority = 5;
    QString place = location;
    auto reject = [&](int rank, QString where) {
      if (rank < priority) {
        priority = rank;
        place = where;
      }
    };
    QList<QList<Element>> rows;
    for (auto& row : table.children) {
      if (row.tag == "tblPr" || row.tag == "tblGrid") continue;
      if (row.tag != "tr") {
        reject(4, location);
        continue;
      }
      auto& pr = row.get("trPr");
      if (on(pr, "tblHeader")) {
        if (!rows.empty()) reject(3, location);
        header = true;
      }
      if (pr.get("gridBefore").val().toInt() ||
          pr.get("gridAfter").val().toInt())
        reject(3, location);
      auto& cells = rows.emplaceBack();
      for (auto& cell : row.children) {
        if (cell.tag == "trPr" || cell.tag == "tblPrEx") continue;
        if (cell.tag != "tc") {
          reject(4, location);
          continue;
        }
        auto where =
            location +
            QString(", row %1 cell %2").arg(rows.size()).arg(cells.size() + 1);
        auto& props = cell.get("tcPr");
        if (props.has("hMerge") || props.has("vMerge") ||
            props.get("gridSpan").val().toInt() > 1)
          reject(1, where);
        int count = 0;
        auto inspect = [&](auto&& self, const Element& e) -> void {
          if (e.tag == "tbl") {
            reject(2, where);
            return;
          }
          if (e.tag == "p")
            ++count;
          else if (e.tag == "tcPr" || e.tag == "rPr" || e.tag == "t")
            return;
          else if (e.tag == "pPr" && !e.has("numPr"))
            return;
          else if (e.tag != "r" && e.tag != "hyperlink")
            reject(4, where);
          for (auto& part : e.children) self(self, part);
        };
        for (auto& part : cell.children) inspect(inspect, part);
        if (count != 1) reject(4, where);
        cells.append(cell.get("p"));
      }
      if (!cols) cols = cells.size();
      if (!cols || cells.size() != cols) reject(3, location);
    }
    int grid = 0;
    for (auto& col : table.get("tblGrid").children)
      if (col.tag == "gridCol") ++grid;
    if (rows.empty() || (grid && grid != cols)) reject(3, location);
    if (priority < 5) {
      location = place;
      QStringList codes = {"MERGE", "NESTED", "GRID", "CONTENT"};
      warn("TBL-" + codes[priority - 1],
           QStringList{"Merged cells", "Nested table",
                       "Irregular grid or header",
                       "Unsupported cell content"}[priority - 1],
           "Skipped entire table");
      return {};
    }
    if (!header)
      warn("TBL-HEADER", "No explicit header", "Used first row", false);
    QStringList lines;
    for (auto& row : rows) {
      QStringList values;
      for (auto& cell : row) {
        auto value = content(cell, {}, true);
        if (header && lines.empty() && value.startsWith("**") &&
            value.endsWith("**") && value.count("**") == 2)
          value = value.mid(2, value.size() - 4);
        values << value;
      }
      lines << "| " + values.join(" | ") + " |";
      if (lines.size() == 1) lines << "|" + QString(" --- |").repeated(cols);
    }
    ++result.tables;
    return lines.join('\n');
  }
};
}  // namespace
Result convert(const Package& p, QString path) {
  Reader reader(p);
  reader.folder =
      QUrl::toPercentEncoding(QFileInfo(path).completeBaseName()) + ".assets";
  QSet<QString> loaded;
  for (auto l : p.links) {
    if (l.external) continue;
    if (l.type == r + "/styles" || l.type == r + "/numbering") {
      require(!loaded.contains(l.type),
              "Duplicate styles or numbering relationship");
      loaded.insert(l.type);
      auto root = p.xml(l.target);
      for (auto& e : root.children) {
        if (e.tag == "style") reader.styles[e.attr("styleId")] = e;
        if (e.tag == "num") reader.nums[e.attr("numId")] = e;
        if (e.tag == "abstractNum")
          reader.abstracts[e.attr("abstractNumId")] = e;
      }
    } else if (l.type == r + "/header" || l.type == r + "/footer") {
      if (loaded.contains(l.target)) continue;
      loaded.insert(l.target);
      auto meaningful = [](auto&& self, const Element& e) -> bool {
        if (!e.text.trimmed().isEmpty() || e.tag == "drawing" ||
            e.tag == "fldChar" || e.tag == "fldSimple" || e.tag == "pict" ||
            e.tag == "tbl")
          return true;
        for (auto& child : e.children)
          if (self(self, child)) return true;
        return false;
      };
      if (!meaningful(meaningful, p.xml(l.target))) continue;
      reader.location = l.target;
      reader.warn("UNSUPPORTED", "Header or footer");
    }
  }
  auto doc = p.xml(p.main);
  require(doc.tag == "document" && doc.has("body"),
          "Invalid WordprocessingML body");
  QStringList blocks;
  for (auto& e : doc.get("body").children) {
    check(p.cancel);
    reader.location =
        reader.heading.isEmpty() ? QString() : reader.heading + " / ";
    if (e.tag != "p" && reader.revision(e)) continue;
    QString block;
    bool list = !reader.widths.empty();
    if (e.tag == "p") {
      reader.location += "Paragraph " + QString::number(++reader.paraNo);
      block = reader.paragraph(e);
    } else if (e.tag == "tbl") {
      reader.location += "Table " + QString::number(++reader.tableNo);
      if (!reader.fields) block = reader.table(e);
    } else if (e.tag != "sectPr") {
      reader.location += e.tag;
      reader.warn(e.tag == "math" ? "MATH" : "UNSUPPORTED", e.tag);
    }
    if (block.isEmpty()) continue;
    if (list && !reader.widths.empty() && !blocks.empty())
      blocks.last() += "\n" + block;
    else
      blocks << block;
  }
  require(!reader.fields, "Unclosed field");
  require(reader.moves.isEmpty(), "Unclosed move revision");
  if (!blocks.empty()) reader.result.markdown = blocks.join("\n\n") + "\n";
  return reader.result;
}
}  // namespace docx
