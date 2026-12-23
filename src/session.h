#pragma once

#include <QByteArray>
#include <QList>
#include <QMap>
#include <QString>
#include <QUuid>
#include <functional>

struct Selection {
  int a = 0, b = 0;
  int start() const { return qMin(a, b); }
  int end() const { return qMax(a, b); }
};

struct Replacement {
  Selection range;
  QString text;
  int count = 0;
};

QList<Selection> FindMatches(const QString& body, const QString& query,
                             Qt::CaseSensitivity sensitivity);
Replacement ReplaceMatches(const QString& body, const QList<Selection>& matches,
                           const QString& replacement);

// Normalized UTF-16 coordinates in the UI; keep each original separator for
// I/O.
struct Text {
  QString body;
  QList<QString> endings;
  static Text Parse(QString raw);
  QByteArray Encode(bool bom) const;
};

struct Change {
  int at;
  Text before, after;
  Selection old_pos, new_pos;
};

struct PreparedText {
  QUuid session;
  quint64 revision;
  Text text;
  Selection pos;
  bool bom;
};

QString AtomicWrite(const QString& path, const QByteArray& bytes);
QString WriteWordCopy(const QString& path, const QByteArray& bytes,
                      const std::function<bool(int)>& proceed);
QByteArray Digest(const QByteArray& bytes);
bool SameFile(const QString& a, const QString& b);

class Session {
 public:
  Text text;
  QString path, recovery;
  QString importedFrom;
  QMap<QString, QByteArray> assets;
  void Import(QString file, QString markdown, QMap<QString, QByteArray> images);
  QByteArray fingerprint;
  bool bom = false;
  Selection pos;
  quint64 revision = 0;
  bool Dirty() const { return step != saved; }
  bool CanUndo() const { return step > 0; }
  bool CanRedo() const { return step < history.size(); }
  QString Load(const QString& file);
  bool ExternalChange() const;
  QString Save(const QString& file, bool with_bom);
  PreparedText Snapshot() const { return {identity, revision, text, pos, bom}; }
  QString Commit(const PreparedText& prepared, QString file = {},
                 bool withBom = false);
  void Edit(Selection range, QString replacement, Selection next,
            bool prependLine = false);
  void Undo(bool redo = false);
  QString Backup(const QString& directory, bool fallback = false);
  QString Restore(const QString& file);
  void DiscardBackup();

 private:
  QUuid identity = QUuid::createUuid();
  void Apply(int at, int length, const Text& replacement, Selection next);
  QList<Change> history;
  int step = 0, saved = 0;
  QString id;
  QByteArray recovery_digest;
};
