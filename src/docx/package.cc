#include "package.h"

#include <zip.h>

#include <QCryptographicHash>
#include <QFile>
#include <QSet>
#include <QUrl>

namespace docx {
namespace {
constexpr int MiB = 1024 * 1024;
using Archive = std::unique_ptr<zip_t, decltype(&zip_discard)>;
using Source = std::unique_ptr<zip_source_t, decltype(&zip_source_free)>;
QString normalize(QString path) {
  path = QUrl::fromPercentEncoding(path.toUtf8())
             .normalized(QString::NormalizationForm_C);
  require(!path.contains('\\') && !path.contains(':') &&
              !path.contains(QChar::Null) && !path.startsWith('/'),
          "Unsafe package path");
  QStringList names;
  for (auto n : path.split('/')) {
    if (n.isEmpty() || n == ".") continue;
    if (n == "..") {
      require(!names.empty(), "Path outside package");
      names.removeLast();
    } else
      names << n;
  }
  return names.join('/');
}
QString tag(const QXmlStreamReader& reader) {
  auto ns = reader.namespaceUri();
  QString name = reader.name().toString();
  if (ns == w) return name;
  if (ns == r || ns == rel || ns == types || ns == wp || ns == pic || ns == a)
    return ns.toString() + "#" + name;
  if (ns == u"http://schemas.openxmlformats.org/officeDocument/2006/math")
    return "math";
  return "?" + name;
}
}  // namespace
bool safeLink(QString url) {
  QUrl u(url, QUrl::StrictMode);
  return u.isValid() && ((u.scheme() == "mailto" && !u.path().isEmpty()) ||
                         ((u.scheme() == "http" || u.scheme() == "https") &&
                          !u.host().isEmpty()));
}
static QByteArray input(QString path) {
  QFile file(path);
  require(file.open(QIODevice::ReadOnly), "Cannot open DOCX");
  auto data = file.read(100 * MiB + 1);
  require(data.size() <= 100 * MiB && file.atEnd() &&
              file.error() == QFile::NoError,
          "DOCX read error or size above 100 MiB");
  return data;
}
QByteArray Fingerprint(QString path) {
  try {
    return QCryptographicHash::hash(input(path), QCryptographicHash::Sha256);
  } catch (const QString&) {
    return {};
  }
}
Element Package::xml(QString path) const {
  auto bytes = parts.value(path);
  require(!bytes.isEmpty() && bytes.size() <= 32 * MiB,
          "Missing or oversized XML: " + path);
  QXmlStreamReader reader(bytes);
  Element root;
  QList<Element*> stack{&root};
  int nodes = 0;
  while (!reader.atEnd()) {
    check(cancel);
    auto token = reader.readNext();
    require(token != QXmlStreamReader::DTD &&
                token != QXmlStreamReader::EntityReference,
            "Forbidden XML entity or DTD");
    if (reader.isStartElement()) {
      require(stack.size() <= 128 && ++nodes <= 500000, "XML complexity limit");
      auto& item = stack.last()->children.emplaceBack();
      item.tag = tag(reader);
      item.attrs = reader.attributes();
      stack.append(&item);
    } else if (reader.isEndElement())
      stack.removeLast();
    else if (reader.isCharacters() && stack.last()->tag == "t")
      stack.last()->text += reader.text();
  }
  require(!reader.hasError() && root.children.size() == 1,
          "Invalid XML: " + path);
  return root.children.first();
}
QMap<QString, Link> Package::relationships(QString path) const {
  int n = path.lastIndexOf('/') + 1;
  auto dir = path.left(n);
  auto file = dir + "_rels/" + path.mid(n) + ".rels";
  if (!path.isEmpty() && !parts.contains(file)) return {};
  auto root = xml(file);
  require(root.tag == rel + "#Relationships");
  QMap<QString, Link> out;
  for (auto& entry : root.children) {
    auto id = entry.attr("Id", {}), target = entry.attr("Target", {}),
         type = entry.attr("Type", {});
    require(entry.tag == rel + "#Relationship" && !id.isEmpty() &&
                !out.contains(id) && !target.isEmpty() && !type.isEmpty(),
            "Invalid relationship");
    bool external = entry.attr("TargetMode", {}) == "External";
    if (!external)
      target = normalize(target.startsWith('/') ? target.mid(1) : dir + target);
    out.insert(id, {type, target, external});
  }
  return out;
}
void Package::read(const QByteArray& data) {
  Source src(zip_source_buffer_create(data.data(), data.size(), 0, nullptr),
             zip_source_free);
  require(bool(src));
  Archive zip(
      zip_open_from_source(src.get(), ZIP_RDONLY | ZIP_CHECKCONS, nullptr),
      zip_discard);
  require(bool(zip), "Invalid, encrypted or damaged ZIP");
  src.release();
  auto count = zip_get_num_entries(zip.get(), 0);
  require(count > 0 && count <= 4096, "Invalid ZIP part count");
  QSet<QString> names;
  qint64 total = 0;
  for (int i = 0; i < count; ++i) {
    zip_stat_t s;
    require(zip_stat_index(zip.get(), i, 0, &s) == 0 && !s.encryption_method,
            "Invalid or encrypted ZIP entry");
    auto name = normalize(QString::fromUtf8(s.name));
    auto key = name.toCaseFolded();
    require(!key.isEmpty() && !names.contains(key) &&
                !key.endsWith("vbaproject.bin"),
            "Duplicate, unsafe or macro part");
    names.insert(key);
    bool isXml = key.endsWith(".xml") || key.endsWith(".rels");
    std::unique_ptr<zip_file_t, decltype(&zip_fclose)> file(
        zip_fopen_index(zip.get(), i, 0), zip_fclose);
    require(bool(file), "Cannot open ZIP entry");
    QByteArray bytes;
    char buf[32768];
    for (;;) {
      check(cancel);
      auto len = zip_fread(file.get(), buf, sizeof buf);
      require(len >= 0, "Corrupt ZIP entry");
      if (!len) break;
      total += len;
      require(total <= 256 * MiB && (!isXml || bytes.size() + len <= 32 * MiB),
              "Decompression limit exceeded");
      bytes.append(buf, len);
    }
    require(
        zip_uint64_t(bytes.size()) == s.size && zip_fclose(file.release()) == 0,
        "Invalid ZIP length or CRC");
    parts.insert(name, bytes);
    if (isXml) xml(name);
  }
  auto ct = xml("[Content_Types].xml");
  require(ct.tag == types + "#Types");
  for (auto l : relationships({}))
    if (l.type == r + "/officeDocument") {
      require(!l.external && main.isEmpty());
      main = l.target;
    }
  require(!main.isEmpty() && parts.contains(main),
          "Missing Transitional Word document");
  bool found = false;
  for (auto& item : ct.children) {
    auto type = item.attr("ContentType", {}).toLower();
    require(!type.contains("macro") && !type.contains("vba"),
            "Macros are not supported");
    if (item.tag == types + "#Override" &&
        item.attr("PartName", {}) == "/" + main) {
      require(!found && type == mime + "document.main+xml",
              "Unsupported document type");
      found = true;
    }
  }
  require(found, "Missing main content type");
  links = relationships(main);
}
Result convert(const Package& package, QString name);
Result Import(QString path, Cancel cancel) {
  Result result;
  try {
    require(path.endsWith(".docx", Qt::CaseInsensitive),
            "Select a .docx document");
    auto data = input(path);
    Package package;
    package.cancel = cancel;
    package.read(data);
    result = convert(package, path);
    result.fingerprint =
        QCryptographicHash::hash(data, QCryptographicHash::Sha256);
  } catch (const QString& error) {
    result.error = error;
  }
  return result;
}
QByteArray pack(const Parts& parts, Cancel cancel) {
  Source src(zip_source_buffer_create(nullptr, 0, 0, nullptr), zip_source_free);
  require(bool(src));
  Archive zip(
      zip_open_from_source(src.get(), ZIP_CREATE | ZIP_TRUNCATE, nullptr),
      zip_discard);
  require(bool(zip));
  zip_source_keep(src.get());
  for (auto it = parts.begin(); it != parts.end(); ++it) {
    check(cancel);
    Source part(zip_source_buffer(zip.get(), it->data(), it->size(), 0),
                zip_source_free);
    require(part && zip_file_add(zip.get(), it.key().toUtf8(), part.get(),
                                 ZIP_FL_ENC_UTF_8) >= 0,
            "Cannot add DOCX part");
    part.release();
  }
  require(zip_close(zip.get()) == 0, "Cannot finish DOCX");
  zip.release();
  require(zip_source_open(src.get()) == 0);
  QByteArray data;
  char buf[32768];
  for (;;) {
    check(cancel);
    auto n = zip_source_read(src.get(), buf, sizeof buf);
    require(n >= 0);
    if (!n) break;
    data.append(buf, n);
  }
  zip_source_close(src.get());
  return data;
}
}  // namespace docx
