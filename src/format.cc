#include "format.h"

#include <QCoreApplication>
#include <QRegularExpression>
#include <QTextBoundaryFinder>
#include <algorithm>
#include <limits>

namespace {
using Edits = QList<Replacement>;
void Spaces(Edits& changes, int a, int b) {
  if (a == b) changes.append({{a, a}, " "});
  if (b > a + 1) changes.append(Replacement{{a + 1, b}, {}});
}

Edits SimpleRows(const QList<QStringView>& lines, const QList<int>& offsets,
                 formatting::Block block) {
  Edits edits;
  static const QRegularExpression unsafe(R"([\\`$<>\[\]*_~!\t&]|://|www\.|@)");
  for (int i = block.first; i <= block.last; ++i) {
    if (i == block.first + 1) continue;
    auto row = lines[i];
    if (!row.startsWith('|') || !row.endsWith('|') ||
        row.count('|') != block.columns + 1 || unsafe.matchView(row).hasMatch())
      return {};
    int start = 1;
    while (start < row.size()) {
      int end = row.indexOf('|', start), a = start, b = end;
      while (a < b && row[a] == ' ') ++a;
      while (b > a && row[b - 1] == ' ') --b;
      if (a == b || row[a].isSpace() || row[b - 1].isSpace()) return {};
      Spaces(edits, offsets[i] + start, offsets[i] + a);
      Spaces(edits, offsets[i] + b, offsets[i] + end);
      start = end + 1;
    }
  }
  return edits;
}

Edits Table(const QList<QStringView>& lines, const QList<int>& offsets,
            formatting::Block block) {
  const int index = block.first + 1;
  if (index > block.last) return {};
  const auto row = lines[index];
  const int offset = offsets[index];
  Edits edits;
  auto pad = [&](int a, int b) {
    if (row.sliced(a, b - a).contains('\t'))
      edits.append({{offset + a, offset + b}, " "});
    else
      Spaces(edits, offset + a, offset + b);
  };
  static const QRegularExpression cell(R"(^[ \t]*(:?-+:?)[ \t]*$)");
  int start = 0, columns = 0;
  for (auto part : row.split('|')) {
    const int end = start + part.size();
    const auto match = cell.matchView(part);
    if (match.hasMatch()) {
      ++columns;
      if (start > 0) pad(start, start + match.capturedStart(1));
      if (end < row.size()) pad(start + match.capturedEnd(1), end);
    } else if ((start && end < row.size()) || !part.trimmed().isEmpty()) {
      return {};
    }
    start = end + 1;
  }
  if (columns != block.columns) return {};
  auto rows = SimpleRows(lines, offsets, block);
  const auto split = rows.size();
  rows += edits;
  std::inplace_merge(rows.begin(), rows.begin() + split, rows.end(),
                     [](const Replacement& a, const Replacement& b) {
                       return a.range.a < b.range.a;
                     });
  return rows;
}

Edits Plan(const QString& text, const formatting::Structure& tree,
           FormatRules rules, QString& reason) {
  auto tr = [](const char* s) {
    return QCoreApplication::translate("Format", s);
  };
  if (tree.unsafe) {
    reason = tr("Formatting skipped: check unclosed fences.");
    return {};
  }
  const auto lines = QStringView(text).split('\n');
  QList<int> offsets;
  int pos = 0;
  for (auto line : lines) {
    offsets.append(pos);
    pos += line.size() + 1;
  }
  int metadata = -1;
  if (lines.first() == u"---") {
    metadata = lines.indexOf(u"---", 1);
    if (metadata < 0) {
      reason = tr("Formatting skipped: ambiguous metadata.");
      return {};
    }
  }
  Edits edits;
  int last = -1;
  bool previousHeading = false;
  static const QRegularExpression atx(R"(^ {0,3}(#{1,6})( +)([^\s].*)$)");
  static const QRegularExpression special(R"([`$<>\[\]\\\t]| {2}$)");
  for (auto block : tree.blocks) {
    int i = block.first;
    if (i <= metadata || block.last < i || block.last >= lines.size()) {
      last = -1;
      continue;
    }
    auto heading = atx.matchView(lines[i]);
    bool valid = block.heading && heading.hasMatch() && block.last == i &&
                 heading.capturedLength(1) == block.heading;
    if (valid && heading.capturedView(3).trimmed().count('#') ==
                     heading.capturedView(3).trimmed().size())
      valid = false;
    bool simple = block.plain && (!block.heading || valid);
    for (int n = i; simple && n <= block.last; ++n)
      simple = !special.matchView(lines[n]).hasMatch();
    if (simple && last >= 0) {
      if (rules[1] && i == last + 1 && (valid || previousHeading))
        edits.append({{offsets[i], offsets[i]}, "\n"});
      if (rules[2] && i > last + 2) {
        bool empty = true;
        for (int n = last + 1; n < i; ++n) empty &= lines[n].isEmpty();
        if (empty)
          edits.append(Replacement{{offsets[last + 2], offsets[i]}, {}});
      }
    }
    if (valid && rules[0])
      Spaces(edits, offsets[i] + heading.capturedStart(2),
             offsets[i] + heading.capturedEnd(2));
    if (block.columns && rules[3]) edits += Table(lines, offsets, block);
    last = simple ? block.last : -1;
    previousHeading = valid;
  }
  return edits;
}
}  // namespace

int FormatPlan::Map(int at) const {
  int shift = 0;
  for (const auto& e : edits) {
    if (at < e.range.a) break;
    if (at < e.range.b) return e.range.a + shift;
    shift += e.text.size() - (e.range.b - e.range.a);
  }
  return at + shift;
}

FormatPlan FormatMarkdown(PreparedText input, FormatRules rules) {
  FormatPlan result{input, {}, {}};
  if (input.text.body.size() >= std::numeric_limits<int>::max() ||
      input.text.body.count('\n') != input.text.endings.size() ||
      !input.text.body.isValidUtf16()) {
    result.reason =
        QCoreApplication::translate("Format", "Invalid document snapshot.");
    return result;
  }
  auto tree = formatting::Analyze(input.text.body);
  auto edits = Plan(input.text.body, tree, rules, result.reason);
  if (edits.isEmpty()) return result;
  result.reason = QCoreApplication::translate(
      "Format", "Formatting skipped: unsafe change.");
  QTextBoundaryFinder boundary(QTextBoundaryFinder::Grapheme, input.text.body);
  Text out;
  int pos = 0, line = 0;
  auto copy = [&](int end) {
    auto part = QStringView(input.text.body).sliced(pos, end - pos);
    out.body += part;
    for (int i = part.count('\n'); i > 0; --i)
      out.endings.append(input.text.endings.at(line++));
    pos = end;
  };
  for (const auto& e : edits) {
    if (e.range.a < pos || e.range.b > input.text.body.size()) return result;
    for (int p : {e.range.a, e.range.b}) {
      boundary.setPosition(p);
      if (!boundary.isAtBoundary()) return result;
    }
    copy(e.range.a);
    // Tabs may only be replaced by a space in table separator padding.
    auto removed = QStringView(input.text.body).sliced(pos, e.range.b - pos);
    for (auto c : removed)
      if (c != ' ' && c != '\n' && !(c == '\t' && e.text == " ")) return result;
    line += removed.count('\n');
    pos = e.range.b;
    out.body += e.text;
    if (e.text == "\n") out.endings.append(input.text.endings.at(line - 1));
  }
  copy(input.text.body.size());
  if (out.body.size() >= std::numeric_limits<int>::max()) return result;
  // Verify all untouched bytes, including invisible reference definitions,
  // delimiters and mixed line endings that aren't represented in GFM XML.
  const auto original = input.text.Encode(false);
  const auto candidate = out.Encode(false);
  int oldAt = 0, newAt = 0, oldLine = 0;
  qsizetype oldByte = 0, newByte = 0;
  auto unchanged = [&](int end) {
    auto part = QStringView(input.text.body).sliced(oldAt, end - oldAt);
    qsizetype count = part.toUtf8().size();
    for (int i = part.count('\n'); i > 0; --i)
      count += input.text.endings.at(oldLine++).size() - 1;
    if (count > candidate.size() - newByte ||
        QByteArrayView(original).sliced(oldByte, count) !=
            QByteArrayView(candidate).sliced(newByte, count))
      return false;
    oldByte += count;
    newByte += count;
    newAt += end - oldAt;
    return true;
  };
  for (const auto& e : edits) {
    if (!unchanged(e.range.a)) return result;
    for (int p = e.range.a; p < e.range.b; ++p)
      oldByte += input.text.body[p] == '\n'
                     ? input.text.endings.at(oldLine++).size()
                     : 1;
    oldAt = e.range.b;
    if (e.text == "\n")
      newByte += input.text.endings.at(oldLine - 1).size();
    else
      newByte += e.text.size();
    newAt += e.text.size();
  }
  if (!unchanged(input.text.body.size()) || newAt != out.body.size() ||
      newByte != candidate.size())
    return result;
  auto check = formatting::Analyze(out.body);
  QString reason;
  if (check.unsafe || tree.semantic != check.semantic ||
      !Plan(out.body, check, rules, reason).isEmpty() || !reason.isEmpty())
    return result;
  result.reason.clear();
  result.edits = std::move(edits);
  result.candidate.text = std::move(out);
  result.candidate.pos = {result.Map(input.pos.a), result.Map(input.pos.b)};
  return result;
}
