#pragma once

#include <QColor>
#include <QHash>
#include <QJsonObject>
#include <QMap>
#include <QSet>
#include <array>

#include "session.h"

namespace listing {
enum Role {
  Plain,
  Keyword,
  Type,
  String,
  Number,
  Comment,
  Directive,
  Operator,
  Identifier,
  Count
};
inline constexpr const char* names[] = {"plain",     "keyword",  "type",
                                        "string",    "number",   "comment",
                                        "directive", "operator", "identifier"};
using Palette = std::array<QColor, Count>;
struct Theme {
  QString name;
  Palette light, dark, paper;
};
struct Region {
  QString start, end;
  Role role;
  enum Escape { None, Backslash, Double } escape = None;
  bool multiline = false;
};
struct Grammar {
  QString lexer;
  QHash<QString, Role> words;
  QList<Region> regions;
  bool caseSensitive = true;
  enum Numbers { Standard, Signed, Json, Off } numbers = Standard;
};
struct Config {
  Config();
  bool enabled = true, mono = false;
  QString id = "classic";
  QMap<QString, Theme> styles;
  QHash<QString, QString> aliases;
  QHash<QString, Grammar> grammars;
  quint64 revision = 0;
  QString error;
  void Reload();
  static QString Folder();
  Palette Colors(bool paper, bool dark) const;

 private:
  QMap<QString, QJsonObject> previous;
};

struct Token {
  int start, end;  // UTF-16, exclusive end
  Role role;
  bool operator==(const Token&) const = default;
};
QList<Token> Lex(const Config& config, const QString& lexer,
                 const QString& text);
struct Line {
  int literal, source, length;
};
struct Fence {
  Selection opening, closing;
  bool closed = false;
  QString language, lexer, literal, error;
  QList<Line> lines;
  QList<Token> tokens;
};
enum class FenceKind { Code, Mermaid };
enum class Presentation { Listing, Diagram };
inline FenceKind Classify(const Fence& fence) {
  return fence.language == "mermaid" ? FenceKind::Mermaid : FenceKind::Code;
}
inline bool EligibleForDiagram(const Fence& fence) {
  return Classify(fence) == FenceKind::Mermaid && fence.closed &&
         !QStringView(fence.literal).trimmed().isEmpty();
}
inline Presentation ChoosePresentation(const Fence& fence, bool available) {
  return available && EligibleForDiagram(fence) ? Presentation::Diagram
                                                : Presentation::Listing;
}
}  // namespace listing
