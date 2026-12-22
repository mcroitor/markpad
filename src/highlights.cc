#include "highlights.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>

namespace listing {
namespace {
using Profiles = QMap<QString, QJsonObject>;
const QStringList grammars{"cpp",  "python", "php", "javascript",
                           "json", "sql",    "bash"};

QString Check(const QJsonObject& o, bool language) {
  static const QRegularExpression id(R"(\A[a-z][a-z0-9-]{0,47}\z)");
  static const QRegularExpression alias(R"(\A[a-z0-9][a-z0-9+._#-]{0,31}\z)");
  static const QRegularExpression color(R"(\A#[a-fA-F0-9]{6}\z)");
  if (o["version"].toDouble() != 1) return "expected version 1";
  if (!id.match(o["id"].toString()).hasMatch()) return "invalid id";
  if (language) {
    if (!grammars.contains(o["lexer"].toString())) return "unknown lexer";
    auto values = o["aliases"].toArray();
    if (values.isEmpty() || values.size() > 32) return "expected 1–32 aliases";
    QSet<QString> seen;
    for (const auto& v : values) {
      auto key = v.toString();
      if (!alias.match(key).hasMatch() || seen.contains(key))
        return "invalid or duplicate alias";
      seen.insert(key);
    }
  } else {
    auto size = o["name"].toString().toUcs4().size();
    if (!size || size > 80) return "invalid name";
    for (auto group : {"light", "dark", "print"}) {
      auto palette = o[group].toObject();
      for (auto name : names)
        if (!color.match(palette[name].toString()).hasMatch())
          return QString("expected #RRGGBB for %1.%2").arg(group, name);
      if (palette.size() != Count) return "unexpected palette field";
    }
  }
  return o.size() == (language ? 4 : 6) ? QString() : "unexpected field";
}

QJsonObject Read(const QFileInfo& info, bool language, QString& problem) {
  QFile file(info.filePath());
  if (info.isSymLink() || !info.isFile())
    problem = "expected regular file";
  else if (!file.open(QIODevice::ReadOnly))
    problem = file.errorString();
  else {
    auto data = file.read(65537);
    if (file.error() != QFile::NoError)
      problem = file.errorString();
    else if (data.size() > 65536)
      problem = "file exceeds 64 KiB";
    else if (!data.isValidUtf8())
      problem = "invalid UTF-8";
    else {
      QJsonParseError parse;
      auto o = QJsonDocument::fromJson(data, &parse).object();
      problem = parse.error ? parse.errorString() : Check(o, language);
      if (problem.isEmpty()) return o;
    }
  }
  return {};
}

Theme Decode(const QJsonObject& o) {
  auto palette = [&](QString key) {
    Palette result;
    const auto colors = o[key].toObject();
    for (int i = 0; i < Count; ++i)
      result[i] = QColor(colors[names[i]].toString());
    return result;
  };
  return {o["name"].toString(), palette("light"), palette("dark"),
          palette("print")};
}

Profiles Builtins(bool language) {
  Profiles profiles;
  const QString prefix = language ? ":/modules/highlights/languages/"
                                  : ":/modules/highlights/styles/";
  for (auto name : language ? grammars : QStringList{"classic"}) {
    QFile file(prefix + name + ".json");
    if (file.open(QIODevice::ReadOnly))
      profiles[name] = QJsonDocument::fromJson(file.readAll()).object();
  }
  return profiles;
}

void Resolve(Config& config, const Profiles& languages) {
  config.aliases.clear();
  for (const auto& language : languages)
    for (const auto& alias : language["aliases"].toArray())
      config.aliases.insert(alias.toString(), language["lexer"].toString());
}
}  // namespace

Config::Config() {
  static const Theme classic = Decode(Builtins(false).value("classic"));
  static const auto languages = Builtins(true);
  styles.insert("classic", classic);
  Resolve(*this, languages);
}
QString Config::Folder() {
  auto root = qEnvironmentVariable("MARKPAD_PROFILE");
  if (root.isEmpty())
    root = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
  return root + "/modules/highlights";
}
Palette Config::Colors(bool paper, bool dark) const {
  const auto theme = styles.value(id, styles.value("classic"));
  if (!paper) return dark ? theme.dark : theme.light;
  auto colors = theme.paper;
  if (mono) colors.fill(Qt::black);
  return colors;
}

void Config::Reload() {
  Config next;
  next.id = id;
  next.enabled = enabled;
  next.mono = mono;
  auto distribution =
      QCoreApplication::applicationDirPath() + "/modules/highlights";
#ifdef Q_OS_LINUX
  if (!QDir(distribution).exists())
    distribution = QCoreApplication::applicationDirPath() +
                   "/../share/markpad/modules/highlights";
#endif
  auto languages = Builtins(true);
  auto report = [&](QString path, QString reason) {
    if (next.error.isEmpty())
      next.error = QFileInfo(path).fileName() + ": " + reason;
  };
  for (const auto& root : {distribution, Folder()}) {
    for (bool language : {false, true}) {
      QDir dir(root + (language ? "/languages" : "/styles"));
      Profiles files;
      QSet<QString> rejected;
      for (const auto& info : dir.entryInfoList(
               {"*.json"}, QDir::Files | QDir::Hidden | QDir::System)) {
        QString issue;
        auto o = Read(info, language, issue);
        auto path = info.filePath();
        if (!issue.isEmpty()) {
          report(path, issue);
          o = previous.value(path);
          rejected.insert(path);
        }
        if (!o.isEmpty()) files.insert(path, o);
      }
      // Re-evaluate after restoring last good entries: a rejected replacement
      // can make an older alias active again.
      while (true) {
        QHash<QString, QStringList> owners;
        QSet<QString> replaced;
        for (auto [path, o] : files.asKeyValueRange()) {
          const auto key = o["id"].toString();
          replaced.insert(key);
          owners["id " + key].append(path);
          for (const auto& a : o["aliases"].toArray())
            owners["alias " + a.toString()].append(path);
        }
        if (language) {
          for (auto [key, o] : languages.asKeyValueRange())
            if (!replaced.contains(key))
              for (const auto& a : o["aliases"].toArray())
                owners["alias " + a.toString()].append(QString());
        }
        QSet<QString> conflicts;
        for (const auto& paths : owners)
          if (paths.size() > 1)
            for (auto path : paths)
              if (!path.isEmpty() && !rejected.contains(path))
                conflicts.insert(path);
        if (conflicts.isEmpty()) break;
        for (auto path : conflicts) {
          report(path, "conflicting id or alias");
          rejected.insert(path);
          if (previous.contains(path))
            files[path] = previous.value(path);
          else
            files.remove(path);
        }
      }
      for (auto [path, o] : files.asKeyValueRange()) {
        next.previous[path] = o;
        auto key = o["id"].toString();
        if (language)
          languages[key] = o;
        else
          next.styles[key] = Decode(o);
      }
    }
  }
  Resolve(next, languages);
  if (!next.styles.contains(id)) {
    next.error += (next.error.isEmpty() ? "" : "\n") + id +
                  ": style unavailable; using Classic";
    next.id = "classic";
  }
  *this = std::move(next);
}
}  // namespace listing
