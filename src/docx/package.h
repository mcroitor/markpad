#pragma once
#include <QXmlStreamReader>

#include "docx.h"

namespace docx {
inline const QString
    w = "http://schemas.openxmlformats.org/wordprocessingml/2006/main",
    r = "http://schemas.openxmlformats.org/officeDocument/2006/relationships",
    rel = "http://schemas.openxmlformats.org/package/2006/relationships",
    types = "http://schemas.openxmlformats.org/package/2006/content-types",
    mime = "application/vnd.openxmlformats-officedocument.wordprocessingml.",
    drawing = "http://schemas.openxmlformats.org/drawingml/2006/",
    wp = drawing + "wordprocessingDrawing", pic = drawing + "picture",
    a = drawing + "main";
inline void require(bool ok, QString message = "Invalid DOCX package") {
  if (!ok) throw message;
}
inline void check(Cancel c) { require(!c || !c->load(), "Cancelled"); }
struct Element {
  QString tag, text;
  QXmlStreamAttributes attrs;
  QList<Element> children;
  QString attr(QString name, QString ns = w) const {
    return attrs.value(ns, name).toString();
  }
  QString val() const { return attr("val"); }
  const Element& get(QString name) const {
    for (auto& child : children)
      if (child.tag == name) return child;
    static const Element empty;
    return empty;
  }
  bool has(QString name) const { return !get(name).tag.isEmpty(); }
};
struct Link {
  QString type, target;
  bool external;
};
struct Package {
  Parts parts;
  QString main;
  QMap<QString, Link> links;
  Cancel cancel;
  Element xml(QString path) const;
  QMap<QString, Link> relationships(QString path) const;
  void read(const QByteArray& data);
};
QByteArray pack(const Parts& parts, Cancel cancel);
bool safeLink(QString url);
}  // namespace docx
