#include <QCache>
#include <QRegularExpression>

#include "highlights.h"

namespace listing {
namespace {
// Rules are ordered by decreasing opener length (e.g. Python triple quotes).
const Region* Match(const Grammar& grammar, QStringView s, int start) {
  for (const auto& region : grammar.regions) {
    if (region.start.front() != s[start] ||
        !s.sliced(start).startsWith(region.start))
      continue;
    if (grammar.lexer == "bash" && region.start == "#" && start &&
        !s[start - 1].isSpace() &&
        !QStringView(u";|&()").contains(s[start - 1]))
      continue;
    return &region;
  }
  return nullptr;
}

int StringEnd(QStringView s, int i, const Region& region) {
  while (i < s.size()) {
    if (s.sliced(i).startsWith(region.end)) {
      i += region.end.size();
      if (region.escape != Region::Double ||
          !s.sliced(i).startsWith(region.end))
        break;
      i += region.end.size();
    } else {
      auto c = s[i++];
      if (c == '\n' && !region.multiline) break;
      if (c == '\\' && region.escape == Region::Backslash && i < s.size()) ++i;
    }
  }
  return i;
}

bool MappingColon(QStringView s, int i) {
  return i < s.size() && s[i] == ':' &&
         (i + 1 == s.size() || s[i + 1].isSpace() ||
          QStringView(u"[]{},").contains(s[i + 1]));
}

// A block scalar continues through blank lines and more deeply indented lines.
int BlockEnd(const QString& s, int start) {
  int line = start;
  while (line && s[line - 1] != '\n') --line;
  int indent = 0;
  while (s[line + indent] == ' ') ++indent;
  int i = s.indexOf('\n', start);
  if (i < 0) return s.size();
  while (++i < s.size()) {
    int j = i;
    while (j < s.size() && s[j] == ' ') ++j;
    if (j == s.size()) return j;
    if (s[j] != '\n' && j - i <= indent) break;
    i = s.indexOf('\n', j);
    if (i < 0) return s.size();
  }
  return i;
}

QList<Token> Scan(const Grammar& grammar, const QString& s) {
  static const QRegularExpression number(
      R"((?:0[xX][\da-fA-F]+|0[bB][01]+|(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?)[uUlLfF]*)");
  static const QRegularExpression jsonNumber(
      R"(\A-?(?:0|[1-9][0-9]*)(?:\.[0-9]+)?(?:[eE][+-]?[0-9]+)?\z)");
  static const QRegularExpression yamlNumber(
      R"(\A(?:0x[0-9a-fA-F]+|0o[0-7]+|[-+]?(?:[0-9]+\.?[0-9]*|\.[0-9]+)(?:[eE][+-]?[0-9]+)?)\z)");
  const bool xml = grammar.lexer == "xml", yaml = grammar.lexer == "yaml";
  bool tag = false, elementName = false;
  const bool cpp = grammar.lexer == "cpp", sh = grammar.lexer == "bash",
             php = grammar.lexer == "php", js = grammar.lexer == "javascript";
  QList<Token> tokens;
  const int n = s.size();
  int i = 0;
  auto at = [&](int p) { return p < n ? s[p] : QChar(); };
  auto until = [&](QStringView end) {
    int pos = s.indexOf(end, i);
    i = pos < 0 ? n : pos + end.size();
  };
  while (i < n) {
    const int start = i;
    QChar c = s[i++], next = at(i);
    Role role = Plain;
    if (c.isSpace()) {
      while (at(i).isSpace()) ++i;
    } else if (xml && !tag && c != '<') {
      if (c == '&') {
        while (at(i).isLetterOrNumber() || at(i) == '#' || at(i) == '_') ++i;
        if (at(i) == ';') {
          ++i;
          role = Directive;
        }
      } else {
        while (i < n && s[i] != '<' && s[i] != '&') ++i;
      }
    } else if (auto* region = Match(grammar, s, start)) {
      i = start + region->start.size();
      role = region->role;
      if (role == String) {
        i = StringEnd(s, i, *region);
        if (yaml && at(i) == ':') role = Type;
      } else if (region->end.isEmpty())
        until(u"\n");
      else
        until(region->end);
    } else if (xml) {
      role = Operator;
      if (c == '<' && (next == '?' || next == '!')) {
        role = Directive;
        until(next == '?' ? u"?>" : u">");
      } else if (c == '<') {
        tag = elementName = true;
      } else if (c == '>') {
        tag = false;
      } else if (c.isLetter() || c == '_' || c == ':') {
        while (at(i).isLetterOrNumber() || QStringView(u"_-.:").contains(at(i)))
          ++i;
        role = elementName ? Keyword : Type;
        elementName = false;
      }
    } else if (yaml) {
      const QStringView flow = u"[]{},";
      if (flow.contains(c) || MappingColon(s, start) ||
          ((c == '-' || c == '?') && next.isSpace())) {
        role = Operator;
      } else if (c == '|' || c == '>') {
        i = BlockEnd(s, start);
        role = String;
      } else if (c == '&' || c == '*' || c == '!' || c == '%') {
        while (i < n && !s[i].isSpace() && !flow.contains(s[i])) ++i;
        role = Directive;
      } else {
        while (i < n && s[i] != '\n' && !flow.contains(s[i]) &&
               !MappingColon(s, i) &&
               !(s[i - 1].isSpace() && Match(grammar, s, i)))
          ++i;
        auto value = s.mid(start, i - start).trimmed();
        if (MappingColon(s, i))
          role = Type;
        else if (value == "---" || value == "...")
          role = Directive;
        else if (value == "~")
          role = Keyword;
        else if (grammar.numbers != Grammar::Off &&
                 yamlNumber.match(value).hasMatch())
          role = Number;
        else
          role = grammar.words.value(
              grammar.caseSensitive ? value : value.toCaseFolded(), String);
      }
    } else if (cpp && c == '#') {
      role = Directive;
      while (at(i) == ' ' || at(i) == '\t') ++i;
      while (at(i).isLetter()) ++i;
    } else if (cpp && c == 'R' && next == '"' &&
               QStringView(s).mid(i, 18).contains('(')) {
      int open = s.indexOf('(', i);
      QString close = ")" + s.mid(i + 1, open - i - 1) + "\"";
      i = open + 1;
      until(close);
      role = String;
    } else if (php && c == '<' && QStringView(s).mid(i, 4) == u"?php") {
      role = Directive;
      i += 4;
    } else if (grammar.numbers == Grammar::Json && (c.isDigit() || c == '-')) {
      while (i < n && !at(i).isSpace() && !QStringView(u",]}").contains(at(i)))
        ++i;
      if (jsonNumber.match(s.mid(start, i - start)).hasMatch()) role = Number;
    } else if (grammar.numbers != Grammar::Off &&
               grammar.numbers != Grammar::Json &&
               (c.isDigit() || (c == '.' && next.isDigit()) ||
                (grammar.numbers == Grammar::Signed && c == '-' &&
                 next.isDigit()))) {
      // cmark already validated the listing's UTF-8.
      auto m = number.match(
          s, start + (c == '-'), QRegularExpression::NormalMatch,
          QRegularExpression::AnchorAtOffsetMatchOption |
              QRegularExpression::DontCheckSubjectStringMatchOption);
      if (!m.isValid()) return {};
      if (m.hasMatch()) i = m.capturedEnd();
      role = Number;
    } else if ((sh || php || js) && c == '$') {
      role = Identifier;
      if (sh && next == '{')
        until(u"}");
      else if (sh && !next.isNull() && QStringView(u"?#@*$!-").contains(next))
        ++i;
      else
        while (at(i).isLetterOrNumber() || at(i) == '_') ++i;
    } else if (c.isLetter() || c == '_') {
      while (at(i).isLetterOrNumber() || at(i) == '_' || (js && at(i) == '$'))
        ++i;
      QString word = s.mid(start, i - start);
      if (!grammar.caseSensitive) word = word.toCaseFolded();
      role = grammar.words.value(word, Identifier);
    } else if (QStringView(u"+-*/%=<>!&|^~?:;,.()[]{}").contains(c)) {
      role = Operator;
    } else if (c.isHighSurrogate() && next.isLowSurrogate()) {
      ++i;
    }
    tokens.append({start, i, role});
  }
  return tokens;
}
}  // namespace

QList<Token> Lex(const Config& config, const QString& lexer,
                 const QString& text) {
  if (text.isEmpty()) return {};
  if (lexer.isEmpty()) return {{0, int(text.size()), Plain}};
  auto grammar = config.grammars.constFind(lexer);
  if (grammar == config.grammars.cend()) return {};
  static thread_local QCache<QString, QList<Token>> cache(16 * 1024 * 1024);
  const auto key = QString::number(config.revision) + ':' + lexer + '\n' + text;
  if (auto* hit = cache.object(key)) return *hit;
  auto tokens = Scan(grammar.value(), text);
  cache.insert(key, new QList<Token>(tokens),
               128 + key.size() * 2 + tokens.size() * qsizetype(sizeof(Token)));
  return tokens;
}
}  // namespace listing
