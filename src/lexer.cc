#include <QCache>
#include <QRegularExpression>
#include <QSet>

#include "highlights.h"

namespace listing {
namespace {
QSet<QString> Words(const QString& list) {
  const auto words = list.split(' ');
  return {words.cbegin(), words.cend()};
}

QList<Token> Scan(const QString& lexer, const QString& s) {
  if (s.isEmpty()) return {};
  if (lexer.isEmpty()) return {{0, int(s.size()), Plain}};
  static const QHash<QString, QSet<QString>> keywords{
      {"python", Words("False None True and as assert async await break case "
                       "class continue def del elif else except finally for "
                       "from global if import in is lambda match nonlocal not "
                       "or pass raise return try while with yield")},
      {"bash",
       Words("if then elif else fi for in do done while until case esac select "
             "function time coproc echo export local read set source return "
             "break continue exit declare unset printf")},
      {"php",
       Words("abstract and array as break callable case catch class clone "
             "const continue declare default die do echo else elseif empty "
             "endfor endforeach endif endswitch endwhile enum eval exit "
             "extends false final finally fn for foreach function global if "
             "implements include include_once instanceof interface isset match "
             "namespace new null or print private protected public readonly "
             "require require_once return static switch throw trait true try "
             "unset use var while xor yield")},
      {"javascript",
       Words(
           "async await break case catch class const continue debugger default "
           "delete do else export extends false finally for from function if "
           "import in instanceof let new null of return static super switch "
           "this throw true try typeof undefined var void while with yield")},
      {"sql",
       Words(
           "add all alter and any as asc begin between by case cast check "
           "column commit constraint create cross database default delete desc "
           "distinct drop else end except exists false fetch foreign from full "
           "grant group having in index inner insert into is join key left "
           "like limit not null offset on or order outer primary procedure "
           "references return returning right rollback select set table then "
           "top true union unique update using values view when where with")},
      {"json", Words("true false null")},
      {"cpp",
       Words("alignas alignof and asm auto break case catch class concept "
             "const consteval constexpr constinit const_cast continue co_await "
             "co_return co_yield decltype default delete do dynamic_cast else "
             "enum explicit export extern false for friend goto if inline "
             "mutable namespace new noexcept not nullptr operator or private "
             "protected public register reinterpret_cast requires return "
             "sizeof static static_assert static_cast struct switch template "
             "this thread_local throw true try typedef typeid typename union "
             "using virtual volatile while xor")}};
  static const auto types = Words(
      "bool char char8_t char16_t char32_t double float int long short signed "
      "unsigned void wchar_t size_t string");
  static const QRegularExpression number(
      R"((?:0[xX][\da-fA-F]+|0[bB][01]+|(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?)[uUlLfF]*)");
  const bool cpp = lexer == "cpp";
  const bool py = lexer == "python", sh = lexer == "bash", php = lexer == "php";
  const bool sql = lexer == "sql", js = lexer == "javascript",
             json = lexer == "json";
  const bool slash = cpp || js || php;
  static const auto sqlTypes = Words(
      "int integer varchar char float decimal numeric boolean date timestamp "
      "text bigint smallint real double");
  const auto keys = keywords.value(lexer);
  if (keys.empty()) return {};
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
    } else if ((slash && c == '/' && next == '/') ||
               (sql && c == '-' && next == '-') ||
               (c == '#' &&
                (py || php ||
                 (sh && (!start || s[start - 1].isSpace() ||
                         QStringView(u";|&()").contains(s[start - 1])))))) {
      role = Comment;
      until(u"\n");
    } else if ((slash || sql) && c == '/' && next == '*') {
      role = Comment;
      ++i;
      until(u"*/");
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
    } else if (c == '"' || (!json && c == '\'') ||
               ((js || sh || php) && c == '`')) {
      role = String;
      bool triple = py && next == c && at(i + 1) == c;
      if (triple) i += 2;
      while (i < n) {
        QChar x = s[i++];
        if (x == '\\' && !sql && !(sh && c == '\'') && i < n)
          ++i;
        else if (x == c) {
          if (triple) {
            if (at(i) == c && at(i + 1) == c) {
              i += 2;
              break;
            }
          } else if (sql && at(i) == c)
            ++i;
          else
            break;
        } else if (x == '\n' && !triple && !sql && !sh && !php && c != '`')
          break;
      }
    } else if (c.isDigit() || (c == '.' && next.isDigit()) ||
               (json && c == '-' && next.isDigit())) {
      // The literal comes from cmark's UTF-8. Avoid validating the entire
      // listing again for each number.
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
      if (sql || php) word = word.toLower();
      role =
          keys.contains(word) ? Keyword
          : ((cpp && types.contains(word)) || (sql && sqlTypes.contains(word)))
              ? Type
              : Identifier;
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

QList<Token> Lex(const QString& lexer, const QString& text) {
  // A worker never shares mutable state with the UI. Palette changes and
  // edits elsewhere in the document keep the same literal/grammar key.
  static thread_local QCache<QString, QList<Token>> cache(16 * 1024 * 1024);
  const auto key = lexer + '\n' + text;
  if (auto* hit = cache.object(key)) return *hit;
  auto tokens = Scan(lexer, text);
  cache.insert(key, new QList<Token>(tokens),
               128 + key.size() * 2 + tokens.size() * qsizetype(sizeof(Token)));
  return tokens;
}
}  // namespace listing
