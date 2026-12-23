#include <QBuffer>
#include <QUrl>
#include <QXmlStreamWriter>

#include "package.h"
namespace docx {
namespace {
struct Xml {
  QByteArray data;
  QXmlStreamWriter stream{&data};
  Xml(QString root, QString ns = {}) {
    stream.writeStartDocument();
    start(root);
    if (ns.isEmpty())
      stream.writeNamespace(w, "w");
    else
      stream.writeDefaultNamespace(ns);
  }
  void start(QString name) { stream.writeStartElement(name); }
  void attr(QString name, QString value) { stream.writeAttribute(name, value); }
  void end() { stream.writeEndElement(); }
  void empty(QString name, QString value = {}) {
    start("w:" + name);
    if (!value.isEmpty()) attr("w:val", value);
    end();
  }
  QByteArray finish() {
    stream.writeEndDocument();
    require(!stream.hasError(), "Cannot encode Word XML");
    return data;
  }
};
struct Writer {
  Page page;
  Cancel cancel;
  Result result;
  Parts parts;
  Xml doc{"w:document"}, links{"Relationships", rel}, numbers{"w:numbering"};
  int rid = 0, listId = 0, pictureId = 0;
  QString style;
  explicit Writer(Page p, Cancel c) : page(p), cancel(c) {
    doc.stream.writeNamespace(r, "r");
    doc.stream.writeNamespace(wp, "wp");
    doc.stream.writeNamespace(a, "a");
    doc.stream.writeNamespace(pic, "pic");
  }
  void loss(const Node& n, QString code, QString reason, QString action,
            bool skipped = false) {
    result.issues.append({"E-" + code, "Line " + QString::number(n.line),
                          reason, action, skipped});
  }
  QString relation(QString type, QString target, bool external = false) {
    QString id = "rId" + QString::number(++rid);
    links.start("Relationship");
    links.attr("Id", id);
    links.attr("Type", r + "/" + type);
    links.attr("Target", target);
    if (external) links.attr("TargetMode", "External");
    links.end();
    return id;
  }
  void styles() {
    Xml x("w:styles");
    for (int i = 0; i < 9; ++i) {
      auto id = i == 0   ? QString("Normal")
                : i == 7 ? QString("Quote")
                : i == 8 ? QString("CodeBlock")
                         : "Heading" + QString::number(i);
      x.start("w:style");
      x.attr("w:type", "paragraph");
      x.attr("w:styleId", id);
      if (!i) x.attr("w:default", "1");
      x.empty("name", i > 0 && i < 7 ? "heading " + QString::number(i) : id);
      if (i) x.empty("basedOn", "Normal");
      x.start("w:pPr");
      if (i > 0 && i < 7) {
        x.empty("keepNext");
        x.empty("outlineLvl", QString::number(i - 1));
      }
      if (i == 7) {
        x.start("w:ind");
        x.attr("w:left", "480");
        x.end();
      }
      x.end();
      x.start("w:rPr");
      x.start("w:rFonts");
      for (auto attr : {"w:ascii", "w:hAnsi"})
        x.attr(attr, i == 8 ? "Consolas" : page.font);
      x.end();
      if (i > 0 && i < 7) x.empty("b");
      x.empty("sz", QString::number(qRound(2 * page.points) +
                                    (i > 0 && i < 7 ? 14 - i * 2 : 0)));
      x.end();
      x.end();
    }
    parts["word/styles.xml"] = x.finish();
    relation("styles", "styles.xml");
  }
  void numbering() {
    for (int i = 0; i < 2; ++i) {
      numbers.start("w:abstractNum");
      numbers.attr("w:abstractNumId", QString::number(i));
      numbers.empty("multiLevelType", "multilevel");
      for (int j = 0; j < 9; ++j) {
        numbers.start("w:lvl");
        numbers.attr("w:ilvl", QString::number(j));
        numbers.empty("start", "1");
        numbers.empty("numFmt", i ? "decimal" : "bullet");
        numbers.empty("lvlText", i ? "%" + QString::number(j + 1) + "." : "•");
        numbers.start("w:pPr");
        numbers.start("w:ind");
        numbers.attr("w:left", QString::number(720 * (j + 1)));
        numbers.attr("w:hanging", "360");
        numbers.end();
        numbers.end();
        numbers.end();
      }
      numbers.end();
    }
  }
  bool alert = false;
  void paragraph(QString name = {}, int num = 0, int depth = 0, int align = 0) {
    doc.start("w:p");
    doc.start("w:pPr");
    doc.empty("pStyle",
              name.isEmpty() ? (style.isEmpty() ? "Normal" : style) : name);
    if (num) {
      doc.start("w:numPr");
      doc.empty("ilvl", QString::number(qBound(0, depth, 8)));
      doc.empty("numId", QString::number(num));
      doc.end();
    }
    if (alert) {
      doc.start("w:pBdr");
      doc.start("w:left");
      doc.attr("w:val", "single");
      doc.attr("w:sz", "16");
      doc.attr("w:space", "6");
      doc.attr("w:color", "526B85");
      doc.end();
      doc.end();
    }
    if (align)
      doc.empty("jc", align == 'c'   ? "center"
                      : align == 'r' ? "right"
                                     : "left");
    doc.end();
  }
  void text(QString value, int flags = 0) {
    if (value.isEmpty()) return;
    doc.start("w:r");
    doc.start("w:rPr");
    if (flags & 8) {
      doc.start("w:rFonts");
      doc.attr("w:ascii", "Consolas");
      doc.attr("w:hAnsi", "Consolas");
      doc.end();
    }
    if (flags & 1) doc.empty("b");
    if (flags & 2) doc.empty("i");
    if (flags & 4) doc.empty("strike");
    doc.end();
    int from = 0;
    for (int i = 0; i <= value.size(); ++i) {
      if (i < value.size() && value[i] != '\n' && value[i] != '\t') continue;
      if (i > from) {
        doc.start("w:t");
        doc.attr("xml:space", "preserve");
        doc.stream.writeCharacters(value.mid(from, i - from));
        doc.end();
      }
      if (i < value.size()) doc.empty(value[i] == '\n' ? "br" : "tab");
      from = i + 1;
    }
    doc.end();
  }
  void picture(const Node& n) {
    if (n.image.isNull()) {
      text(n.text, 8);
      loss(n, n.kind == "image" ? "IMAGE" : "SOURCE", "Image unavailable",
           "Kept label or source");
      return;
    }
    if (n.kind != "image") loss(n, "RASTER", n.kind, "Embedded PNG");
    QByteArray bytes;
    QBuffer buf(&bytes);
    require(buf.open(QIODevice::WriteOnly) && n.image.save(&buf, "PNG"),
            "PNG encoding failed");
    QString id = QString::number(++pictureId),
            file = "media/image" + id + ".png";
    parts["word/" + file] = bytes;
    ++result.pictures;
    auto size =
        n.image.deviceIndependentSize() * (n.kind == "formula" ? 0.42 : 0.75);
    QSizeF area = page.size.shrunkBy(page.margins);
    if (size.width() > area.width() || size.height() > area.height())
      size.scale(area, Qt::KeepAspectRatio);
    auto extent = [&](QString tag) {
      doc.start(tag);
      doc.attr("cx", QString::number(qRound(size.width() * 12700)));
      doc.attr("cy", QString::number(qRound(size.height() * 12700)));
      doc.end();
    };
    doc.start("w:r");
    doc.start("w:drawing");
    doc.start("wp:inline");
    extent("wp:extent");
    doc.start("wp:docPr");
    doc.attr("id", id);
    doc.attr("name", file);
    doc.attr("descr", n.kind == "diagram" ? "Mermaid diagram" : n.text);
    doc.end();
    doc.start("a:graphic");
    doc.start("a:graphicData");
    doc.attr("uri", pic);
    doc.start("pic:pic");
    doc.start("pic:nvPicPr");
    doc.start("pic:cNvPr");
    doc.attr("id", id);
    doc.attr("name", file);
    doc.end();
    doc.start("pic:cNvPicPr");
    doc.end();
    doc.end();
    doc.start("pic:blipFill");
    doc.start("a:blip");
    doc.attr("r:embed", relation("image", file));
    doc.end();
    doc.start("a:stretch");
    doc.start("a:fillRect");
    doc.end();
    doc.end();
    doc.end();
    doc.start("pic:spPr");
    doc.start("a:xfrm");
    doc.start("a:off");
    doc.attr("x", "0");
    doc.attr("y", "0");
    doc.end();
    extent("a:ext");
    doc.end();
    doc.start("a:prstGeom");
    doc.attr("prst", "rect");
    doc.start("a:avLst");
    doc.end();
    doc.end();  // a:prstGeom
    doc.end();  // pic:spPr
    doc.end();  // pic:pic
    doc.end();  // a:graphicData
    doc.end();  // a:graphic
    doc.end();  // wp:inline
    doc.end();  // w:drawing
    doc.end();  // w:r
  }
  void inlineNode(const Node& n, int flags = 0) {
    auto k = n.kind;
    if (k == "image" || k == "formula" || k == "diagram") {
      picture(n);
      return;
    }
    if (k == "text" || k == "code") {
      text(n.text, flags | (k == "code" ? 8 : 0));
      return;
    }
    if (k == "softbreak" || k == "linebreak") {
      text(k == "softbreak" ? " " : "\n", flags);
      return;
    }
    bool link = k == "link" && safeLink(n.url);
    if (link) {
      doc.start("w:hyperlink");
      doc.attr("r:id",
               relation("hyperlink", QUrl(n.url).toString(QUrl::FullyEncoded),
                        true));
    } else if (k == "link")
      loss(n, "LINK", "Unsupported target", "Kept label");
    else if (k == "strong")
      flags |= 1;
    else if (k == "emph")
      flags |= 2;
    else if (k == "strikethrough")
      flags |= 4;
    else if (k == "html_inline")
      loss(n, "UNSUPPORTED", "Inline HTML", "Skipped", true);
    for (auto& child : n.children) inlineNode(child, flags);
    if (link) doc.end();
  }
  void table(const Node& n) {
    if (n.children.empty()) return;
    doc.start("w:tbl");
    doc.start("w:tblPr");
    doc.start("w:tblBorders");
    for (QString side :
         {"top", "left", "bottom", "right", "insideH", "insideV"})
      doc.empty(side, "single");
    doc.end();
    doc.end();
    doc.start("w:tblGrid");
    int cols = n.children.first().children.size();
    for (int i = 0; i < cols; ++i) {
      doc.start("w:gridCol");
      doc.attr("w:w", QString::number(page.size.shrunkBy(page.margins).width() *
                                      20 / cols));
      doc.end();
    }
    doc.end();
    bool head = true;
    for (auto& row : n.children) {
      doc.start("w:tr");
      if (head) {
        doc.start("w:trPr");
        doc.empty("tblHeader");
        doc.end();
      }
      for (auto& cell : row.children) {
        doc.start("w:tc");
        paragraph({}, 0, 0, cell.level);
        inlineNode(cell, head);
        doc.end();
        doc.end();
      }
      doc.end();
      head = false;
    }
    doc.end();
    ++result.tables;
  }
  void block(const Node& n, int depth = 0, int num = 0, QString prefix = {}) {
    check(cancel);
    auto k = n.kind;
    if (k == "table") {
      table(n);
      return;
    }
    if (k == "block_quote") {
      auto old = style;
      auto previousAlert = alert;
      style = "Quote";
      if (!n.text.isEmpty()) {
        alert = true;
        paragraph();
        text(n.text, 1);
        doc.end();
        loss(n, "ALERT", "GitHub " + n.text,
             "Used Quote with title; type is lost on reimport");
      }
      for (auto& child : n.children) block(child, depth);
      style = old;
      alert = previousAlert;
      return;
    }
    if (k == "list") {
      int id = ++listId;
      numbers.start("w:num");
      numbers.attr("w:numId", QString::number(id));
      numbers.empty("abstractNumId", n.level ? "1" : "0");
      numbers.start("w:lvlOverride");
      numbers.attr("w:ilvl", QString::number(qMin(depth, 8)));
      numbers.empty("startOverride", QString::number(n.start));
      numbers.end();
      numbers.end();
      for (auto& item : n.children) {
        bool first = true;
        if (item.kind == "tasklist")
          loss(item, "TASK", "Task list", "Used text marker");
        for (auto& child : item.children) {
          block(child, depth + 1, first ? id : 0,
                first ? item.text : QString());
          first = false;
        }
      }
      return;
    }
    if (k == "heading")
      ++result.headings;
    else
      ++result.paragraphs;
    paragraph(k == "heading"      ? "Heading" + QString::number(n.level)
              : k == "code_block" ? "CodeBlock"
                                  : "",
              num, depth - 1);
    text(prefix);
    if (k == "paragraph" || k == "heading")
      inlineNode(n);
    else if (k == "code_block") {
      text(n.text.endsWith('\n') ? n.text.chopped(1) : n.text, 8);
      if (!n.url.isEmpty())
        loss(n, "CODE-LANG", n.url, "Kept code without language");
    } else if (k == "diagram")
      picture(n);
    else if (k == "html_block" && n.text.trimmed() == "<!-- pagebreak -->") {
      doc.start("w:r");
      doc.start("w:br");
      doc.attr("w:type", "page");
      doc.end();
      doc.end();
    } else
      loss(n, "UNSUPPORTED", k, "Skipped", true);
    doc.end();
  }
  void finish() {
    doc.start("w:sectPr");
    doc.start("w:pgSz");
    doc.attr("w:w", QString::number(page.size.width() * 20));
    doc.attr("w:h", QString::number(page.size.height() * 20));
    if (page.size.width() > page.size.height())
      doc.attr("w:orient", "landscape");
    doc.end();
    doc.start("w:pgMar");
    doc.attr("w:top", QString::number(page.margins.top() * 20));
    doc.attr("w:bottom", QString::number(page.margins.bottom() * 20));
    doc.attr("w:left", QString::number(page.margins.left() * 20));
    doc.attr("w:right", QString::number(page.margins.right() * 20));
    doc.attr("w:header", "360");
    doc.attr("w:footer", "360");
    doc.attr("w:gutter", "0");
    doc.end();
    doc.end();
    doc.end();
    parts["word/document.xml"] = doc.finish();
    if (listId) {
      parts["word/numbering.xml"] = numbers.finish();
      relation("numbering", "numbering.xml");
    }
    parts["word/_rels/document.xml.rels"] = links.finish();
    Xml root("Relationships", rel);
    root.start("Relationship");
    root.attr("Id", "rId1");
    root.attr("Target", "word/document.xml");
    root.attr("Type", r + "/officeDocument");
    root.end();
    parts["_rels/.rels"] = root.finish();
    Xml ct("Types", types);
    auto type = [&](QString ext, QString value) {
      ct.start("Default");
      ct.attr("Extension", ext);
      ct.attr("ContentType", value);
      ct.end();
    };
    type("rels", "application/vnd.openxmlformats-package.relationships+xml");
    type("xml", "application/xml");
    if (pictureId) type("png", "image/png");
    for (QString key : {"document", "styles", "numbering"}) {
      if (key == "numbering" && !listId) continue;
      ct.start("Override");
      ct.attr("PartName", "/word/" + key + ".xml");
      ct.attr("ContentType",
              mime + key + (key == "document" ? ".main+xml" : "+xml"));
      ct.end();
    }
    parts["[Content_Types].xml"] = ct.finish();
    result.archive = pack(parts, cancel);
    Package verified;
    verified.cancel = cancel;
    verified.read(result.archive);
    require(verified.parts == parts, "DOCX verification failed");
    for (auto& link : verified.links)
      require(link.external || parts.contains(link.target),
              "Missing relationship target");
  }
};
}  // namespace
Result Export(const Node& root, const Page& page, Cancel cancel) {
  try {
    Writer writer(page, cancel);
    writer.styles();
    writer.numbering();
    writer.doc.start("w:body");
    for (auto& child : root.children) writer.block(child);
    writer.finish();
    return writer.result;
  } catch (const QString& error) {
    Result result;
    result.error = error;
    return result;
  }
}
}  // namespace docx
