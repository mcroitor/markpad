#include <QCloseEvent>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QInputDialog>
#include <QLabel>
#include <QMimeDatabase>
#include <QPushButton>
#include <QRegularExpression>
#include <QVBoxLayout>

#include "editor.h"

namespace {
class FormulaDialog final : public QDialog {
 public:
  using QDialog::QDialog;
  bool apply_on_close = false;
  bool valid = false;

 protected:
  void closeEvent(QCloseEvent* event) override {
    if (!apply_on_close) {
      QDialog::closeEvent(event);
    } else if (valid) {
      event->accept();
      accept();
    } else {
      event->ignore();
    }
  }
};

Selection Line(const QString& s, Selection sel) {
  int a = sel.start() == 0 ? 0 : s.lastIndexOf('\n', sel.start() - 1) + 1;
  int b = s.indexOf('\n', sel.end());
  return {a, b < 0 ? int(s.size()) : b};
}
QStringList Cells(QString line) {
  line = line.trimmed();
  if (line.startsWith('|')) line.remove(0, 1);
  if (line.endsWith('|') && !line.endsWith("\\|")) line.chop(1);
  return line.split(QRegularExpression(R"((?<!\\)\|)"));
}
}  // namespace
void Window::Activate(int pos) {
  for (auto& f : visual->model.formulas)
    if (pos >= f.source.a && pos < f.source.b) {
      Equation(pos);
      return;
    }
  if (visual->cursor.hasSelection()) return;
  for (const auto& span : visual->model.spans) {
    if ((span.kind == "code_block" || span.kind == "code") &&
        session.pos.b >= span.source.a && session.pos.b <= span.source.b) {
      Insert("\n");
      return;
    }
  }
  auto r = Line(session.text.body, session.pos);
  auto line = session.text.body.mid(r.a, r.b - r.a);
  auto list =
      QRegularExpression(R"(^(\s*)([-+*]|[0-9]{1,9}\.)( +)(\[[xX ]\] )?)")
          .match(line);
  if (list.hasMatch()) {
    auto marker = list.captured(2);
    if (marker.endsWith('.')) {
      auto number = marker.chopped(1).toUInt();
      marker = QString::number(number == 999999999 ? 1 : number + 1) + ".";
    }
    Edit(session.pos, "\n" + list.captured(1) + marker + " " +
                          (list.captured(4).isEmpty() ? "" : "[ ] "));
  } else
    Insert("\n");
}
void Window::Equation(int pos, bool display) {
  auto data = VisualEditable(layoutState) ? Rendered() : Render(Snapshot());
  auto& view = VisualEditable(layoutState) ? visual->model : data;
  Selection range = session.pos;
  bool existing = false;
  Selection compactSource{};
  for (auto& f : view.formulas)
    if (pos >= f.source.a && pos < f.source.b) {
      range = f.body;
      display = f.display;
      if (f.compact) compactSource = f.source;
      existing = true;
      break;
    }
  FormulaDialog dialog(this);
  dialog.apply_on_close = existing;
  dialog.setWindowTitle(display ? tr("Display formula — LaTeX")
                                : tr("Inline formula — LaTeX"));
  dialog.resize(510, display ? 360 : 290);
  auto* layout = new QVBoxLayout(&dialog);
  const auto original =
      session.text.body.mid(range.start(), range.end() - range.start());
  auto* field = new QPlainTextEdit(original);
  const auto initial = field->toPlainText();
  auto* label = new QLabel(tr("&LaTeX source (without $ delimiters)"));
  label->setBuddy(field);
  field->setAccessibleName(tr("LaTeX source"));
  field->setTabChangesFocus(true);
  field->setPlaceholderText(QStringLiteral("\\frac{1}{\\sqrt{x^2+1}}"));
  field->setFont(prefs.style.code);
  auto* preview = new QLabel;
  preview->setAccessibleName(tr("Formula preview"));
  preview->setStyleSheet(
      "background: white; color: #852321; border: 1px solid #b6bac0; "
      "border-radius: 4px; padding: 4px;");
  preview->setWordWrap(true);
  preview->setAlignment(Qt::AlignCenter);
  preview->setMinimumSize(380, 90);
  preview->setTextFormat(Qt::PlainText);
  auto* buttons =
      new QDialogButtonBox(QDialogButtonBox::Apply | QDialogButtonBox::Cancel);
  layout->addWidget(label);
  layout->addWidget(field);
  layout->addWidget(new QLabel(tr("Preview")));
  layout->addWidget(preview);
  if (existing)
    layout->addWidget(
        new QLabel(tr("Closing applies changes. Press Esc to cancel.")));
  layout->addWidget(buttons);
  auto update = [=, &dialog, font = prefs.style.formulaFont] {
    auto text = field->toPlainText();
    dialog.valid =
        !text.trimmed().isEmpty() &&
        (display || (!text.contains('\n') && text == text.trimmed()));
    buttons->button(QDialogButtonBox::Apply)->setEnabled(dialog.valid);
    if (!dialog.valid) {
      preview->setText(text.trimmed().isEmpty()
                           ? tr("Enter a formula or choose Cancel.")
                           : tr("Inline formulas need one line with no leading "
                                "or trailing spaces."));
      return;
    }
    auto result = Math(text, display, font);
    auto& image = result.image;
    if (image.isNull())
      preview->setText(result.Diagnostic());
    else
      preview->setPixmap(
          QPixmap::fromImage(image.width() > 450 || image.height() > 150
                                 ? image.scaled(450, 150, Qt::KeepAspectRatio,
                                                Qt::SmoothTransformation)
                                 : image));
  };
  connect(field, &QPlainTextEdit::textChanged, &dialog, update);
  update();
  connect(buttons->button(QDialogButtonBox::Apply), &QPushButton::clicked,
          &dialog, &QDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  field->setFocus();
  if (dialog.exec() == QDialog::Accepted &&
      (!existing || field->toPlainText() != initial)) {
    QString body = field->toPlainText();
    if (!existing)
      body = display ? "\n\n$$\n" + body + "\n$$\n\n" : "$" + body + "$";
    else if (compactSource.b && body.contains('\n')) {
      auto raw = session.text.body.mid(compactSource.a,
                                       compactSource.b - compactSource.a);
      int open = raw.indexOf("$$");
      raw.replace(range.a - compactSource.a, range.b - range.a, body);
      raw.insert(raw.lastIndexOf("$$"), "\n" + raw.left(open));
      raw.insert(open + 2, "\n");
      range = compactSource;
      body = raw;
    }
    Edit(range, body);
  }
  FocusEditor();
}
void Window::Table(QString cmd) {
  if (cmd == "table") {
    bool ok = false;
    int cols = QInputDialog::getInt(this, tr("Table"), tr("Columns"), 2, 1, 64,
                                    1, &ok);
    if (!ok) return;
    auto row = [&](QString cell) { return "|" + cell.repeated(cols) + "\n"; };
    Edit(session.pos,
         "\n\n" + row(" Header |") + row(" --- |") + row(" Cell |") + "\n");
    return;
  }
  auto& s = session.text.body;
  auto line = Line(s, session.pos);
  int row = s.left(line.a).count('\n');
  auto lines = s.split('\n');
  auto parsed = Render(Snapshot());
  int a = -1, b = -1;
  for (auto& element : parsed.elements) {
    auto r = element.source;
    if ((element.kind == "block_quote" || element.kind == "list") &&
        r.a <= session.pos.start() && session.pos.start() <= r.b) {
      Error(
          tr("Edit tables inside block quotes or lists in Markdown to preserve "
             "their prefixes."));
      return;
    }
    if (element.kind == "table" && session.pos.start() >= r.a &&
        session.pos.end() <= r.b) {
      a = s.left(r.a).count('\n');
      b = s.left(r.b).count('\n');
      break;
    }
  }
  if (a < 0 || a >= b || row < a || row > b || !lines[row].contains('|') ||
      session.pos.end() > line.a + lines[row].size()) {
    Error(tr("Place the cursor inside a GFM table."));
    return;
  }
  int col = Cells(s.mid(line.a, session.pos.start() - line.a) + "x").size() - 1;
  int count = Cells(lines[a]).size();
  QStringList region = lines.mid(a, b - a + 1);
  if (cmd == "row+")
    region.insert(qMax(2, row - a + 1), "|" + QString("   |").repeated(count));
  else if (cmd == "row-") {
    if (row <= a + 1) {
      Error(tr("The header and separator are required."));
      return;
    }
    region.removeAt(row - a);
  } else {
    if (cmd == "col-" && count == 1) {
      Error(tr("A table needs at least one column."));
      return;
    }
    for (int i = 0; i < region.size(); ++i) {
      auto cells = Cells(region[i]);
      if (cells.size() != count || col < 0 || col >= count) {
        Error(tr("Edit this irregular table in Markdown."));
        return;
      }
      if (cmd == "col+")
        cells.insert(col + 1, i == 1 ? " --- " : "   ");
      else
        cells.removeAt(col);
      region[i] = "|" + cells.join('|') + "|";
    }
  }
  int start = 0;
  for (int i = 0; i < a; ++i) start += lines[i].size() + 1;
  Edit({start, start + int(lines.mid(a, b - a + 1).join('\n').size())},
       region.join('\n'));
}
void Window::Format(QString cmd) {
  auto& source = session.text.body;
  if (cmd.startsWith("alert")) {
    auto revision = session.revision;
    if (!ChangeAlert(session, AlertKind(cmd.mid(5).toInt())))
      Error(
          tr("Select complete paragraphs or a single top-level quote. "
             "Edit protected content or ambiguous boundaries in Markdown."));
    else if (session.revision != revision)
      Show();
    return;
  }
  if (VisualEditable(layoutState) &&
      !visual->model.Editable(visual->Selected()) && cmd != "toggle") {
    if (Confirm(tr(
            "This change would modify protected markup. Edit it in Markdown?")))
      SetLayout(EnsureMarkdown(layoutState));
    return;
  }
  int a = session.pos.start(), b = session.pos.end();
  QString text = source.mid(a, b - a);
  auto line = Line(source, {a, b});
  if (cmd == "break") {
    auto data = Render(Snapshot());
    for (auto& f : data.formulas)
      if (a > f.source.a && a < f.source.b) {
        Error(tr("Cannot split a formula."));
        return;
      }
    for (auto& x : data.elements)
      if (a >= x.source.a && a <= x.source.b &&
          (x.kind == "table" || x.kind == "code" || x.kind == "code_block" ||
           x.kind == "html_block" || x.kind == "list" || x.kind == "strong" ||
           x.kind == "emph" || x.kind == "strikethrough" ||
           x.kind == "html_inline" || x.kind == "block_quote" ||
           x.kind == "link" || x.kind == "image")) {
        Error(tr("A page break requires a top-level paragraph boundary."));
        return;
      }
    Edit({a, a}, PageBreakEdit(source, {a, a}));
    return;
  }
  if (cmd == "table" || cmd.startsWith("row") || cmd.startsWith("col")) {
    Table(cmd);
    return;
  }
  if (cmd == "rule") {
    Edit(session.pos, "\n\n---\n\n");
    return;
  }
  if (cmd == "fence") {
    bool ok = false;
    QString language = QInputDialog::getText(
        this, tr("Code Block"), tr("Language"), QLineEdit::Normal, {}, &ok);
    if (ok) Edit(session.pos, "\n\n```" + language + "\n" + text + "\n```\n\n");
    return;
  }
  if (cmd == "link" || cmd == "image") {
    bool img = cmd == "image", ok = false;
    QString destination;
    auto parsed = Render(Snapshot());
    for (auto& x : parsed.elements)
      if (x.kind == cmd && x.source.a <= a && x.source.b >= b) {
        a = x.source.a;
        b = x.source.b;
        auto m = QRegularExpression(R"(^!?\[(.*?)\]\((.*)\)$)")
                     .match(source.mid(a, b - a));
        auto raw = source.mid(a, b - a);
        if (m.hasMatch()) {
          text = m.captured(1);
          destination = m.captured(2);
        } else if (!img && !raw.startsWith('[')) {
          text = raw;
          if (text.startsWith('<') && text.endsWith('>'))
            text = text.mid(1, text.size() - 2);
          destination = text;
          if (text.startsWith("www."))
            destination.prepend("https://");
          else if (text.contains('@') && !text.contains(':'))
            destination.prepend("mailto:");
        } else {
          SetLayout(EnsureMarkdown(layoutState));
          Error(tr("Edit the reference definition in Markdown."));
          return;
        }
        break;
      }
    auto label =
        QInputDialog::getText(this, img ? tr("Image") : tr("Link"),
                              img ? tr("Alternative text") : tr("Label"),
                              QLineEdit::Normal, text, &ok);
    if (!ok) return;
    if (img && destination.isEmpty()) {
      auto path = QFileDialog::getOpenFileName(
          this, tr("Image"), QFileInfo(session.path).absolutePath(),
          tr("Images (*.png *.jpg *.jpeg *.svg)"));
      if (path.isEmpty()) return;
      destination = session.path.isEmpty()
                        ? path
                        : QFileInfo(session.path).dir().relativeFilePath(path);
    }
    destination = QInputDialog::getText(this, tr("Destination"),
                                        img ? tr("Local path") : tr("URL"),
                                        QLineEdit::Normal, destination, &ok);
    if (!ok) return;
    if (img) {
      auto base = QFileInfo(session.path).dir();
      QString resolved = QFileInfo(base, destination).canonicalFilePath();
      if (!resolved.isEmpty() &&
          (session.path.isEmpty() ||
           !resolved.startsWith(base.canonicalPath() + "/"))) {
        if (!Confirm(tr("Allow this image outside the document folder for this "
                        "session?\n%1")
                         .arg(resolved)))
          return;
        allowed.insert(resolved);
      }
      destination.replace(" ", "%20");
    }
    Edit({a, b}, (img ? QString("!") : QString()) + "[" + label + "](" +
                     destination + ")");
    return;
  }
  QMap<QString, QString> marks{
      {"bold", "**"}, {"italic", "*"}, {"strike", "~~"}, {"code", "`"}};
  if (marks.contains(cmd)) {
    auto delim = marks[cmd];
    int n = delim.size();
    if (a >= n && source.mid(a - n, n) == delim && source.mid(b, n) == delim)
      Edit({a - n, b + n}, text, {a - n, b - n});
    else if (text.size() >= 2 * n && text.startsWith(delim) &&
             text.endsWith(delim))
      Edit({a, b}, text.mid(n, text.size() - 2 * n), {a, b - 2 * n});
    else
      Edit({a, b}, delim + text + delim, {a + n, b + n});
    return;
  }
  auto lines = source.mid(line.a, line.b - line.a).split('\n');
  for (auto& item : lines) {
    if (cmd.startsWith('h')) {
      int level = cmd.mid(1).toInt();
      item.remove(QRegularExpression("^#{1,6} +"));
      if (level) item.prepend(QString(level, '#') + " ");
    } else if (cmd == "indent")
      item.prepend("    ");
    else if (cmd == "outdent")
      item.remove(QRegularExpression("^ {1,4}"));
    else if (cmd == "toggle") {
      auto check = QRegularExpression(R"(^\s*[-+*] +\[([ xX])\])").match(item);
      if (check.hasMatch())
        item[check.capturedStart(1)] = check.captured(1) == " " ? 'x' : ' ';
    } else {
      QString marker = cmd == "ol"     ? "1. "
                       : cmd == "ul"   ? "- "
                       : cmd == "task" ? "- [ ] "
                                       : "> ";
      if (item.startsWith(marker))
        item.remove(0, marker.size());
      else
        item.prepend(marker);
    }
  }
  Edit(line, lines.join('\n'));
}
