#pragma once
#include <QImage>
#include <QMap>
#include <QStringList>
#include <atomic>
#include <memory>

#ifdef DOCX_BUILD
#define DOCX_API Q_DECL_EXPORT
#else
#define DOCX_API Q_DECL_IMPORT
#endif

namespace docx {
using Cancel = std::shared_ptr<std::atomic_bool>;
using Parts = QMap<QString, QByteArray>;
struct Issue {
  QString code, location, reason, action;
  bool skipped;
  int count = 1;
};
struct Result {
  QString error, markdown;
  QByteArray archive, fingerprint;
  Parts images;
  QStringList links;
  int breaks = 0;
  QList<Issue> issues;
  int paragraphs = 0, headings = 0, tables = 0, pictures = 0;
};
// Content supplied by the Markdown parser, without GUI or cmark ownership.
struct Node {
  QString kind, text, url;
  int line = 0, level = 0, start = 1;
  QList<Node> children;
  QImage image;
};
struct Page {
  QSize size;
  QMargins margins;
  QString font;
  double points = 12;
};
DOCX_API Result Import(QString path, Cancel cancel = {});
DOCX_API Result Export(const Node& root, const Page& page, Cancel cancel = {});
DOCX_API QByteArray Fingerprint(QString path);
}  // namespace docx
