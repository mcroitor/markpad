#include "session.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStringDecoder>
#include <QUrl>
#include <QUuid>

#include "markdown.h"

namespace {
QString Read(const QString& path, QByteArray& out) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) return file.errorString();
  out = file.readAll();
  return file.error() == QFile::NoError ? QString() : file.errorString();
}
QString Decode(QByteArray data, Session& dest) {
  if (!data.isValidUtf8()) {
    int i = 0;
    while (i < data.size()) {
      unsigned char c = data.at(i);
      int n = c < 128 ? 1 : c < 224 ? 2 : c < 240 ? 3 : 4;
      if (i + n > data.size() ||
          !QByteArrayView(data).sliced(i, n).isValidUtf8())
        break;
      i += n;
    }
    return QCoreApplication::translate("Document", "Invalid UTF-8 at byte %1")
        .arg(i);
  }
  dest.bom = data.startsWith("\xef\xbb\xbf");
  if (dest.bom) data.remove(0, 3);
  // Decode with an explicit header policy so a second U+FEFF stays content.
  QStringDecoder decoder(QStringDecoder::Utf8,
                         QStringConverter::Flag::ConvertInitialBom);
  dest.text = Text::Parse(decoder.decode(data));
  return {};
}
}  // namespace

QByteArray Digest(const QByteArray& bytes) {
  return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
}
bool SameFile(const QString& a, const QString& b) {
  return !a.isEmpty() && !b.isEmpty() && QFileInfo(a) == QFileInfo(b);
}
QString AtomicWrite(const QString& path, const QByteArray& bytes) {
  QSaveFile file(path);
  file.setDirectWriteFallback(false);
  if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() ||
      !file.commit())
    return file.errorString();
  return {};
}
QString WriteWordCopy(const QString& path, const QByteArray& bytes,
                      const std::function<bool(int)>& proceed) {
  if (bytes.isEmpty()) return "Empty DOCX";
  QSaveFile target(path);
  target.setDirectWriteFallback(false);
  if (!target.open(QIODevice::WriteOnly)) return target.errorString();
  for (qsizetype at = 0; at < bytes.size();) {
    auto size = qMin<qsizetype>(1024 * 1024, bytes.size() - at);
    if (target.write(bytes.constData() + at, size) != size)
      return target.errorString();
    at += size;
    if (!proceed(at * 99 / bytes.size())) return "Cancelled";
  }
  if (!target.commit()) return target.errorString();
  return {};
}
QList<Selection> FindMatches(const QString& body, const QString& query,
                             Qt::CaseSensitivity sensitivity) {
  QList<Selection> result;
  if (query.isEmpty() || !query.isValidUtf16()) return result;
  qsizetype from = 0;
  while (true) {
    auto at = body.indexOf(query, from, sensitivity);
    if (at < 0) break;
    from = at + query.size();
    result.append(Selection{int(at), int(from)});
  }
  return result;
}

// Matches are ordered, disjoint ranges from FindMatches on this same snapshot.
Replacement ReplaceMatches(const QString& body, const QList<Selection>& matches,
                           const QString& replacement) {
  Replacement result;
  if (matches.isEmpty()) return result;
  result.range = {matches.first().a, matches.last().b};
  int from = result.range.a;
  const QStringView source(body);
  for (auto match : matches) {
    result.text += source.mid(from, match.a - from);
    result.text += replacement;
    if (source.mid(match.a, match.b - match.a) != replacement) ++result.count;
    from = match.b;
  }
  return result;
}

Text Text::Parse(QString raw) {
  Text t;
  static const QRegularExpression newline("\\r\\n|\\r|\\n");
  auto matches = newline.globalMatch(raw);
  while (matches.hasNext()) t.endings.append(matches.next().captured());
  t.body = raw.replace(newline, "\n");
  return t;
}
QByteArray Text::Encode(bool bom) const {
  QString result;
  if (bom) result += QChar(0xfeff);
  qsizetype p = 0;
  for (auto& line : endings) {
    auto end = body.indexOf('\n', p);
    result += QStringView(body).sliced(p, end - p);
    result += line;
    p = end + 1;
  }
  result += QStringView(body).sliced(p);
  return result.toUtf8();
}
QString Session::Load(const QString& file) {
  QByteArray data;
  if (auto err = Read(file, data); !err.isEmpty()) return err;
  Session fresh;
  if (auto err = Decode(data, fresh); !err.isEmpty()) return err;
  fresh.path = QFileInfo(file).absoluteFilePath();
  fresh.fingerprint = Digest(data);
  fresh.revision = revision + 1;
  *this = std::move(fresh);
  return {};
}
bool Session::ExternalChange() const {
  QByteArray data;
  return !path.isEmpty() &&
         (!Read(path, data).isEmpty() || Digest(data) != fingerprint);
}
QString Session::Save(const QString& file, bool with_bom) {
  if (file.isEmpty())
    return QCoreApplication::translate("Document", "Missing file name");
  return Commit(Snapshot(), file, with_bom);
}
void Session::Import(QString file, QString markdown,
                     QMap<QString, QByteArray> images) {
  Session fresh;
  fresh.importedFrom = QFileInfo(file).absoluteFilePath();
  fresh.text = Text::Parse(markdown);
  fresh.assets = std::move(images);
  fresh.saved = -1;
  fresh.revision = revision + 1;
  *this = std::move(fresh);
}
namespace {
// Only files opened with NewOnly belong to the current transaction.
struct AssetWrite {
  QString directory;
  QStringList created;
  QMap<QString, QByteArray> added;
  ~AssetWrite() {
    for (auto& path : created) QFile::remove(path);
    if (!directory.isEmpty()) QDir().rmdir(directory);
  }
  QString prepare(PreparedText& doc, const Session& session, QString file) {
    auto& body = doc.text.body;
    if (!body.contains("![")) return {};
    QFileInfo target(file);
    QString name = target.completeBaseName() + ".assets";
    QDir dir(target.dir().filePath(name));
    auto encoded = QString::fromLatin1(QUrl::toPercentEncoding(name)) + "/";
    QMap<QString, QString> mapped;
    int index = 0, shift = 0;
    for (auto& entry : DocumentOutline(body)) {
      auto key = entry.destination;
      if (entry.kind != OutlineEntry::Image) continue;
      auto data = session.assets.value(key);
      if (data.isEmpty() && !session.path.isEmpty() &&
          !SameFile(file, session.path)) {
        auto old = QFileInfo(session.path);
        auto relative = QUrl::fromPercentEncoding(key.toUtf8());
        static const QRegularExpression pattern(R"(^image-\d+\.(png|jpg)$)");
        if (relative.section('/', 0, 0) != old.completeBaseName() + ".assets" ||
            relative.count('/') != 1 ||
            !pattern.match(relative.section('/', 1)).hasMatch())
          continue;
        QFileInfo source(old.dir(), relative);
        if (!source.canonicalFilePath().startsWith(old.canonicalPath() + "/") ||
            source.size() > 256 * 1024 * 1024 ||
            !Read(source.filePath(), data).isEmpty())
          return "Cannot read managed image";
      }
      if (data.isEmpty()) continue;
      int at = entry.end + shift - 1 - key.size();
      if (at < 2 || body.mid(at - 2, key.size() + 3) != "](" + key + ")")
        return "Cannot safely update managed image reference";
      if (!mapped.contains(key)) {
        if (QFileInfo(dir.path()).isSymLink()) return "Unsafe image directory";
        if (!dir.exists()) {
          if (!target.dir().mkdir(name)) return "Cannot create image directory";
          directory = dir.path();
        }
        if (key.startsWith(encoded) && SameFile(file, session.path)) {
          auto existing = dir.filePath(key.mid(encoded.size()));
          QByteArray original;
          if (!Read(existing, original).isEmpty() || original != data)
            return "Managed image changed outside Markpad";
          mapped[key] = key;
        } else {
          QString leaf;
          do {
            leaf = QString("image-%1.").arg(++index, 3, 10, QChar('0')) +
                   key.section('.', -1);
          } while (QFileInfo::exists(dir.filePath(leaf)));
          QFile image(dir.filePath(leaf));
          if (!image.open(QIODevice::WriteOnly | QIODevice::NewOnly))
            return image.errorString();
          created << image.fileName();
          if (image.write(data) != data.size() || !image.flush())
            return image.errorString();
          image.close();
          QByteArray verify;
          if (!Read(image.fileName(), verify).isEmpty() || verify != data)
            return "Cannot verify saved image";
          mapped[key] = encoded + leaf;
          added[mapped[key]] = data;
        }
      }
      auto replacement = mapped.value(key);
      auto adjust = [&](int& pos) {
        if (pos >= at)
          pos = pos >= at + key.size() ? pos + replacement.size() - key.size()
                                       : at;
      };
      adjust(doc.pos.a);
      adjust(doc.pos.b);
      body.replace(at, key.size(), replacement);
      shift += replacement.size() - key.size();
    }
    return {};
  }
};
}  // namespace
QString Session::Commit(const PreparedText& snapshot, QString file,
                        bool with_bom) {
  auto prepared = snapshot;
  if (identity != prepared.session || revision != prepared.revision ||
      bom != prepared.bom || prepared.pos.start() < 0 ||
      prepared.pos.end() > prepared.text.body.size() ||
      prepared.text.body.count('\n') != prepared.text.endings.size())
    return QCoreApplication::translate(
        "Document", "Invalid or outdated document snapshot.");
  if (SameFile(file, recovery))
    return QCoreApplication::translate(
        "Document", "The recovery copy cannot be used as the document.");
  QByteArray data;
  if (!file.isEmpty()) {
    if (SameFile(file, importedFrom) ||
        file.endsWith(".docx", Qt::CaseInsensitive))
      return "Save Markdown as .md";
    AssetWrite transaction;
    if (!assets.isEmpty() || (!path.isEmpty() && !SameFile(file, path))) {
      auto error = transaction.prepare(prepared, *this, file);
      if (!error.isEmpty()) return error;
    }
    data = prepared.text.Encode(with_bom);
    if (auto err = AtomicWrite(file, data); !err.isEmpty()) return err;
    transaction.created.clear();
    transaction.directory.clear();
    assets.insert(transaction.added);
  }
  if (text.body != prepared.text.body ||
      text.endings != prepared.text.endings) {
    if (saved > step) saved = -1;
    history.resize(step);
    history.append({0, text, prepared.text, pos, prepared.pos});
    ++step;
    text = prepared.text;
    pos = prepared.pos;
    ++revision;
  }
  if (file.isEmpty()) return {};
  path = QFileInfo(file).absoluteFilePath();
  fingerprint = Digest(data);
  saved = step;
  bom = with_bom;
  DiscardBackup();
  return {};
}
void Session::Apply(int at, int length, const Text& replacement,
                    Selection next) {
  if (at == 0 && length == text.body.size()) {
    text = replacement;
    pos = next;
    ++revision;
    return;
  }
  auto prefix = QStringView(text.body).left(at).count('\n');
  auto removed = QStringView(text.body).sliced(at, length).count('\n');
  text.endings.remove(prefix, removed);
  for (auto& sep : replacement.endings) text.endings.insert(prefix++, sep);
  text.body.replace(at, length, replacement.body);
  pos = next;
  ++revision;
}
void Session::Edit(Selection range, QString replacement, Selection next,
                   bool prependLine) {
  int from = range.start(), length = range.end() - from;
  if (from < 0 || range.end() > text.body.size()) return;
  auto split = [this](int n) {
    return n > 0 && n < text.body.size() && text.body[n].isLowSurrogate() &&
           text.body[n - 1].isHighSurrogate();
  };
  if (split(from) || split(range.end()) || !replacement.isValidUtf16()) return;
  auto new_text = Text::Parse(replacement);
  auto old = text.body.mid(from, length);
  if (old == new_text.body) {
    pos = next;
    return;
  }
  int p = QStringView(text.body).left(from).count('\n');
  auto separators = text.endings.mid(p, old.count('\n'));
  auto local = text.endings.value(p, text.endings.value(p - 1, "\n"));
  for (int i = 0; i < new_text.endings.size(); ++i)
    new_text.endings[i] = separators.value(i - int(prependLine), local);
  if (saved > step) saved = -1;
  history.resize(step);
  history.append({from, {old, separators}, new_text, pos, next});
  step++;
  Apply(from, length, new_text, next);
}
void Session::Undo(bool redo) {
  if (redo && CanRedo()) {
    auto& e = history[step++];
    Apply(e.at, e.before.body.size(), e.after, e.new_pos);
  } else if (!redo && CanUndo()) {
    auto& e = history[--step];
    Apply(e.at, e.after.body.size(), e.before, e.old_pos);
  }
}
QString Session::Backup(const QString& directory, bool fallback) {
  if (!Dirty()) return {};
  if (id.isEmpty()) id = QUuid::createUuid().toString(QUuid::WithoutBraces);
  QString dir =
      path.isEmpty() || fallback ? directory : QFileInfo(path).absolutePath();
  QString target = QDir(dir).filePath(".markpad-" + id + ".recovery");
  if (!QDir().mkpath(dir))
    return QCoreApplication::translate("Document",
                                       "Cannot create recovery directory: %1")
        .arg(dir);
  QLockFile lock(target + ".lock");
  if (!lock.tryLock())
    return QCoreApplication::translate("Document", "Recovery copy is busy: %1")
        .arg(target);
  if (QFileInfo::exists(target)) {
    QByteArray current;
    if (target != recovery || !Read(target, current).isEmpty() ||
        Digest(current) != recovery_digest) {
      // Another process advanced the copy. Continue with our own generation.
      id = QUuid::createUuid().toString(QUuid::WithoutBraces);
      recovery.clear();
      recovery_digest.clear();
      lock.unlock();
      return Backup(directory, fallback);
    }
  }
  QJsonObject meta{{"path", path},
                   {"original", QString::fromLatin1(fingerprint)},
                   {"id", id},
                   {"revision", qint64(revision)},
                   {"data", QString::fromLatin1(text.Encode(bom).toBase64())}};
  meta["importedFrom"] = importedFrom;
  QJsonObject resources;
  for (auto it = assets.begin(); it != assets.end(); ++it)
    resources[it.key()] = QString::fromLatin1(it->toBase64());
  meta["assets"] = resources;
  auto body = QJsonDocument(meta).toJson(QJsonDocument::Compact);
  auto payload = Digest(body) + '\n' + body;
  auto err = AtomicWrite(target, payload);
  if (err.isEmpty()) {
    if (!recovery.isEmpty() && target != recovery) DiscardBackup();
    recovery = target;
    recovery_digest = Digest(payload);
  }
  return err;
}
QString Session::Restore(const QString& file) {
  QByteArray bytes;
  if (auto err = Read(file, bytes); !err.isEmpty()) return err;
  auto body = bytes.mid(65);
  auto meta = QJsonDocument::fromJson(body).object();
  Session fresh;
  fresh.id = meta["id"].toString();
  if (bytes.left(64) != Digest(body) || QUuid(fresh.id).isNull() ||
      QUuid(fresh.id).toString(QUuid::WithoutBraces) != fresh.id ||
      QFileInfo(file).fileName() != ".markpad-" + fresh.id + ".recovery")
    return QCoreApplication::translate("Document", "Corrupt recovery copy");
  if (auto err = Decode(
          QByteArray::fromBase64(meta["data"].toString().toLatin1()), fresh);
      !err.isEmpty())
    return err;
  fresh.saved = -1;
  fresh.importedFrom = meta["importedFrom"].toString();
  auto resources = meta["assets"].toObject();
  for (auto it = resources.begin(); it != resources.end(); ++it) {
    static const QRegularExpression valid(
        R"(^[^/\\]+\.assets/image-\d+\.(png|jpg)$)");
    if (!valid.match(it.key()).hasMatch()) return "Invalid recovery asset";
    fresh.assets[it.key()] =
        QByteArray::fromBase64(it.value().toString().toLatin1());
  }
  fresh.path = meta["path"].toString();
  fresh.fingerprint = meta["original"].toString().toLatin1();
  fresh.recovery = file;
  fresh.recovery_digest = Digest(bytes);
  fresh.revision =
      qMax(revision, quint64(qMax(qint64(0), meta["revision"].toInteger()))) +
      1;
  *this = std::move(fresh);
  return {};
}
void Session::DiscardBackup() {
  if (!recovery.isEmpty() &&
      QFileInfo(recovery).fileName() == ".markpad-" + id + ".recovery") {
    QLockFile lock(recovery + ".lock");
    QByteArray current;
    if (lock.tryLock() && Read(recovery, current).isEmpty() &&
        Digest(current) == recovery_digest)
      QFile::remove(recovery);
  }
  recovery.clear();
  recovery_digest.clear();
}
