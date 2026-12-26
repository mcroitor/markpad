#include <QApplication>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QFontComboBox>
#include <QFormLayout>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QStyleHints>
#include <QTabWidget>
#include <QTextEdit>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include "editor.h"

namespace {
constexpr QPageSize::PageSizeId paperSizes[] = {
    QPageSize::A4, QPageSize::A5, QPageSize::B5, QPageSize::Letter};

QString PaperKey(QPageSize::PageSizeId id) {
  // Qt's PPD key for ISO B5 differs from the profile identifier.
  return id == QPageSize::B5 ? QStringLiteral("B5") : QPageSize::key(id);
}

QPageSize Paper(const QString& key) {
  for (auto id : paperSizes)
    if (PaperKey(id) == key) return QPageSize(id);
  return QPageSize(QPageSize::A4);
}

const QStringList formulaFonts{"normal", "bold", "italic", "bold-italic"};
// These commands are handled directly by the editors rather than QActions.
bool EditorShortcut(const QKeySequence& key) {
  if (key.isEmpty()) return false;
  if (QKeySequence::keyBindings(QKeySequence::SelectAll).contains(key))
    return true;
  const auto chord = key[0];
  switch (chord.key()) {
    case Qt::Key_Escape:
      return chord.keyboardModifiers() == Qt::NoModifier;
    case Qt::Key_Left:
    case Qt::Key_Right:
    case Qt::Key_Up:
    case Qt::Key_Down:
    case Qt::Key_Home:
    case Qt::Key_End:
    case Qt::Key_PageUp:
    case Qt::Key_PageDown:
    case Qt::Key_Backspace:
    case Qt::Key_Delete:
    case Qt::Key_Tab:
    case Qt::Key_Backtab:
      return true;
    case Qt::Key_Return:
    case Qt::Key_Enter:
      return !(chord.keyboardModifiers() &
               (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier));
    default:
      return chord.key() >= Qt::Key_Space && chord.key() < Qt::Key_Escape &&
             !(chord.keyboardModifiers() &
               (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier));
  }
}
}  // namespace

void Preferences::Load() {
  QSettings s;
  style.highlights.enabled = s.value("highlight/enabled", true).toBool();
  style.highlights.id = s.value("highlight/style", "classic").toString();
  style.highlights.mono = s.value("highlight/mono", false).toBool();
  style.highlights.Reload();
  recovery = s.value("recovery", true).toBool();
  wrap = s.value("wrap", true).toBool();
  formatOnSave = s.value("format/onSave", false).toBool();
  mermaid = s.value("mermaid/enabled", true).toBool();
  for (int i = 0; i < 4; ++i)
    formatRules[i] =
        s.value("format/r" + QString::number(i + 1), true).toBool();
  lines = s.value("lines", true).toBool();
  interval = qBound(1, s.value("interval", 60).toInt(), 86400);
  theme = s.value("theme", 0).toInt();
  for (int i = 0; i < 4; ++i)
    marks[i] = s.value("mark" + QString::number(i), false).toBool();
  for (int i = 0; i < 7; ++i)
    style.fonts[i] =
        s.value("font" + QString::number(i), style.fonts[i]).value<QFont>();
  style.code = s.value("code", style.code).value<QFont>();
  style.codeBlock = s.value("codeBlock", style.code).value<QFont>();
  style.codeBorder = s.value("codeBorder", false).toBool();
  style.codeBackground = s.value("codeBackground", false).toBool();
  style.codePadding = qBound(0, s.value("codePadding", 8).toInt(), 48);
  const QColor border(s.value("codeBorderColor").toString());
  if (border.isValid()) style.codeBorderColor = border;
  style.formulaSize = qBound(
      6, s.value("formulaSize", style.fonts[0].pointSize()).toInt(), 120);
  style.formulaFont = FormulaFont(qMax(
      0, int(formulaFonts.indexOf(s.value("formulaFontStyle").toString()))));
  style.numbers = s.value("numbers", false).toBool();
  style.header = {s.value("headerEnabled", false).toBool(),
                  s.value("headerText").toString()};
  style.footer = {s.value("footerEnabled", false).toBool(),
                  s.value("footerText").toString()};
  style.contents = s.value("contents", false).toBool();
  style.spacing = s.value("spacing", 6).toInt();
  style.indent = s.value("indent", 0).toInt();
  style.leading = s.value("leading", 115).toInt();
  style.alignment =
      Qt::Alignment(s.value("alignment", int(Qt::AlignLeft)).toInt());
  const auto key = s.contains("paperSize")
                       ? s.value("paperSize").toString()
                       : s.value("letter", false).toBool() ? "Letter" : "A4";
  style.page.setPageSize(Paper(key));
  style.page.setOrientation(s.value("landscape", false).toBool()
                                ? QPageLayout::Landscape
                                : QPageLayout::Portrait);
  auto m = s.value("margins").toList();
  if (m.size() == 4)
    style.page.setMargins(
        {m[0].toDouble(), m[1].toDouble(), m[2].toDouble(), m[3].toDouble()});
  keys.clear();
  s.beginGroup("shortcuts");
  for (auto& name : s.childKeys()) {
    auto key = QKeySequence::fromString(s.value(name).toString(),
                                        QKeySequence::PortableText);
    if (key.count() <= 1 && !EditorShortcut(key)) keys[name] = key;
  }
}
QStringList Preferences::ResolveShortcuts(
    const QMap<QString, QKeySequence>& defaults) {
  // Keep explicit user assignments (including an intentionally empty one)
  // ahead of defaults restored after filtering a legacy profile.
  QSet<QKeySequence> used;
  QMap<QString, QKeySequence> resolved;
  QStringList conflicts;
  for (bool saved : {true, false}) {
    for (auto it = defaults.cbegin(); it != defaults.cend(); ++it) {
      if (keys.contains(it.key()) != saved) continue;
      auto key = keys.value(it.key(), it.value());
      if (!key.isEmpty() && used.contains(key)) {
        conflicts.append(it.key());
        key = {};
      }
      if (!key.isEmpty()) used.insert(key);
      resolved.insert(it.key(), key);
    }
  }
  keys = std::move(resolved);
  return conflicts;
}
void Preferences::Store() const {
  QSettings s;
  s.setValue("highlight/enabled", style.highlights.enabled);
  s.setValue("highlight/style", style.highlights.id);
  s.setValue("highlight/mono", style.highlights.mono);
  s.setValue("recovery", recovery);
  s.setValue("interval", interval);
  s.setValue("theme", theme);
  s.setValue("wrap", wrap);
  s.setValue("format/onSave", formatOnSave);
  s.setValue("mermaid/enabled", mermaid);
  for (int i = 0; i < 4; ++i)
    s.setValue("format/r" + QString::number(i + 1), formatRules[i]);
  s.setValue("lines", lines);
  for (int i = 0; i < 4; ++i) s.setValue("mark" + QString::number(i), marks[i]);
  for (int i = 0; i < 7; ++i)
    s.setValue("font" + QString::number(i), style.fonts[i]);
  s.setValue("code", style.code);
  s.setValue("codeBlock", style.codeBlock);
  s.setValue("codeBorder", style.codeBorder);
  s.setValue("codeBackground", style.codeBackground);
  s.setValue("codePadding", style.codePadding);
  s.setValue("codeBorderColor", style.codeBorderColor.name());
  s.setValue("formulaSize", style.formulaSize);
  s.setValue("formulaFontStyle", formulaFonts.at(int(style.formulaFont)));
  s.setValue("numbers", style.numbers);
  s.setValue("headerEnabled", style.header.enabled);
  s.setValue("headerText", style.header.text);
  s.setValue("footerEnabled", style.footer.enabled);
  s.setValue("footerText", style.footer.text);
  s.setValue("contents", style.contents);
  s.setValue("spacing", style.spacing);
  s.setValue("leading", style.leading);
  s.setValue("indent", style.indent);
  s.setValue("alignment", int(style.alignment));
  s.setValue("paperSize", PaperKey(style.page.pageSize().id()));
  s.setValue("landscape", style.page.orientation() == QPageLayout::Landscape);
  auto m = style.page.margins();
  s.setValue("margins", QVariantList{m.left(), m.top(), m.right(), m.bottom()});
  s.beginGroup("shortcuts");
  for (auto it = keys.begin(); it != keys.end(); ++it)
    s.setValue(it.key(), it.value().toString(QKeySequence::PortableText));
}
void Window::Settings() {
  Preferences next = prefs;
  QDialog dlg(this);
  dlg.setWindowTitle(tr("Settings"));
  dlg.resize(610, 600);
  auto* outer = new QVBoxLayout(&dlg);
  auto* tabs = new QTabWidget;
  outer->addWidget(tabs);
  auto tab = [&](QString name) {
    auto* area = new QScrollArea;
    auto* page = new QWidget;
    area->setWidget(page);
    area->setWidgetResizable(true);
    tabs->addTab(area, name);
    return new QFormLayout(page);
  };
  auto* general = tab(tr("General"));
  auto* editor = tab(tr("Editor"));
  auto* formatted = tab(tr("WYSIWYG"));
  const int pageIndex = tabs->count();
  auto* page = tab(tr("Page"));
  auto* shortcuts = tab(tr("Shortcuts"));
  auto number = [](int value, int low, int high) {
    auto* field = new QSpinBox;
    field->setRange(low, high);
    field->setValue(value);
    return field;
  };
  auto toggle = [&](QFormLayout* layout, QString name, bool& value) {
    auto* box = new QCheckBox(name);
    box->setChecked(value);
    layout->addRow(box);
    connect(box, &QCheckBox::toggled, &dlg, [&value](bool v) { value = v; });
    return box;
  };
  auto choice = [](QFormLayout* form, QString title, QStringList values,
                   int index) {
    auto* field = new QComboBox;
    field->addItems(values);
    field->setCurrentIndex(index);
    form->addRow(title, field);
    return field;
  };
  choice(general, tr("Language"), {tr("English")}, 0);
  auto* theme = choice(general, tr("Theme"),
                       {tr("System"), tr("Light"), tr("Dark")}, next.theme);
  auto* highlighting = tab(tr("Code highlighting"));
  auto* markdown = tab(tr("Markdown"));
  toggle(markdown, tr("Format on save"), next.formatOnSave)
      ->setObjectName("formatOnSave");
  toggle(markdown, tr("R1: Normalize ATX heading spaces"), next.formatRules[0]);
  toggle(markdown, tr("R2: Separate headings with blank lines"),
         next.formatRules[1]);
  toggle(markdown, tr("R3: Collapse extra blank lines"), next.formatRules[2]);
  toggle(markdown, tr("R4: Space table separators and simple cells"),
         next.formatRules[3]);
  auto* showDiagrams =
      toggle(markdown, tr("Show Mermaid diagrams"), next.mermaid);
  showDiagrams->setObjectName("showMermaid");
  auto* sdk = new QLabel;
  sdk->setTextFormat(Qt::PlainText);
  sdk->setWordWrap(true);
  markdown->addRow(sdk);
  auto* probe = new QFutureWatcher<QString>(&dlg);
  connect(probe, &QFutureWatcherBase::finished, sdk,
          [sdk, probe, showDiagrams] {
            if (showDiagrams->isChecked()) sdk->setText(probe->result());
          });
  auto checkEngine = [sdk, probe](bool enabled) {
    sdk->setText(enabled ? tr("Checking Merman…") : tr("Disabled"));
    if (enabled && !probe->isRunning())
      probe->setFuture(QtConcurrent::run(MermanStatus));
  };
  connect(showDiagrams, &QCheckBox::toggled, &dlg, checkEngine);
  checkEngine(next.mermaid);
  auto& config = next.style.highlights;
  auto* enabled =
      toggle(highlighting, tr("Highlight fenced code"), config.enabled);
  auto* styles = new QComboBox;
  styles->setObjectName("highlightStyle");
  highlighting->addRow(tr("Style"), styles);
  auto* output = choice(highlighting, tr("PDF and print"),
                        {tr("Color"), tr("Monochrome")}, config.mono);
  output->setObjectName("highlightOutput");
  auto* sample = new QTextEdit;
  sample->setReadOnly(true);
  sample->setAccessibleName(tr("C++ example"));
  sample->setFont(next.style.codeBlock);
  highlighting->addRow(sample);
  auto* styleFolder = new QPushButton(tr("Open styles folder"));
  auto* reload = new QPushButton(tr("Reload"));
  reload->setObjectName("reloadStyles");
  highlighting->addRow(styleFolder, reload);
  auto* error = new QLabel;
  error->setWordWrap(true);
  error->setTextFormat(Qt::PlainText);
  error->setTextInteractionFlags(Qt::TextSelectableByMouse |
                                 Qt::TextSelectableByKeyboard);
  highlighting->addRow(error);
  auto preview = [&] {
    config.id = styles->currentData().toString();
    sample->clear();
    auto colors = config.Colors(
        false, sample->palette().color(QPalette::Base).lightness() < 128);
    const QString text = "int n = 42; // example\nreturn n;";
    QTextCursor cursor(sample->document());
    for (auto t : listing::Lex(config, "cpp", text)) {
      QTextCharFormat fmt;
      if (enabled->isChecked()) fmt.setForeground(colors[t.role]);
      cursor.insertText(text.mid(t.start, t.end - t.start), fmt);
    }
  };
  auto populate = [&] {
    QSignalBlocker block(styles);
    styles->clear();
    for (auto [id, style] : config.styles.asKeyValueRange())
      styles->addItem(style.name, id);
    styles->setCurrentIndex(styles->findData(config.id));
    const auto lexerError = VisualEditable(layoutState)
                                ? visual->model.listingError
                                : code->property("listingError").toString();
    if (config.error.isEmpty() && !lexerError.isEmpty()) {
      const auto name = session.path.isEmpty()
                            ? tr("Untitled")
                            : QFileInfo(session.path).fileName();
      error->setText(name + ": " + lexerError);
    } else {
      error->setText(config.error);
    }
    preview();
  };
  populate();
  connect(styles, &QComboBox::currentIndexChanged, &dlg, preview);
  connect(enabled, &QCheckBox::toggled, &dlg, preview);
  connect(reload, &QPushButton::clicked, &dlg, [&] {
    config.Reload();
    populate();
  });
  auto* languageFolder = new QPushButton(tr("Open languages folder"));
  highlighting->addRow(languageFolder);
  auto openFolder = [error, this](QString subdir) {
    auto path = listing::Config::Folder() + subdir;
    if (!QDir().mkpath(path) ||
        !QDesktopServices::openUrl(QUrl::fromLocalFile(path)))
      error->setText(tr("Cannot open %1").arg(path));
  };
  connect(styleFolder, &QPushButton::clicked, &dlg,
          [openFolder] { openFolder("/styles"); });
  connect(languageFolder, &QPushButton::clicked, &dlg,
          [openFolder] { openFolder("/languages"); });
  toggle(general, tr("Save recovery copies"), next.recovery);
  auto* interval = number(next.interval, 1, 86400);
  general->addRow(tr("Interval (seconds)"), interval);
  auto* folder = new QLineEdit(store.value("folder").toString());
  folder->setReadOnly(true);
  general->addRow(tr("Last folder"), folder);
  auto fontSize = [&](int points) {
    auto* field = number(points, 6, 120);
    field->setSuffix(tr(" pt"));
    return field;
  };
  auto font = [&](QFormLayout* layout, QString name, QFont& f) {
    auto* row = new QHBoxLayout;
    auto* family = new QFontComboBox;
    family->setCurrentFont(f);
    auto* size = fontSize(f.pointSize());
    row->addWidget(family, 1);
    row->addWidget(size);
    layout->addRow(name, row);
    connect(family, &QFontComboBox::currentFontChanged, &dlg,
            [&f](QFont v) { f.setFamilies(v.families()); });
    connect(size, &QSpinBox::valueChanged, &dlg,
            [&f](int size) { f.setPointSize(size); });
  };
  font(editor, tr("Source font"), next.style.code);
  toggle(editor, tr("Line numbers"), next.lines);
  toggle(editor, tr("Word wrap"), next.wrap);
  font(formatted, tr("Body"), next.style.fonts[0]);
  font(formatted, tr("Code block"), next.style.codeBlock);
  auto* codePadding = number(next.style.codePadding, 0, 48);
  codePadding->setSuffix(tr(" pt"));
  formatted->addRow(tr("Code block padding"), codePadding);
  auto* border = toggle(formatted, tr("Code block border"), next.style.codeBorder);
  auto* color = new QPushButton;
  color->setEnabled(next.style.codeBorder);
  connect(border, &QCheckBox::toggled, color, &QWidget::setEnabled);
  formatted->addRow(tr("Border color"), color);
  auto updateColor = [&] {
    QPixmap sample(20, 16);
    sample.fill(next.style.codeBorderColor);
    color->setIcon(QIcon(sample));
    color->setText(next.style.codeBorderColor.name());
  };
  updateColor();
  connect(color, &QPushButton::clicked, &dlg, [&] {
    auto chosen = QColorDialog::getColor(next.style.codeBorderColor, &dlg,
                                        tr("Code block border color"));
    if (chosen.isValid()) {
      next.style.codeBorderColor = chosen;
      updateColor();
    }
  });
  toggle(formatted, tr("Gray code block background"), next.style.codeBackground);
  auto* formulaSize = fontSize(next.style.formulaSize);
  formatted->addRow(tr("Formula size"), formulaSize);
  auto* formulaFont = new QComboBox;
  formulaFont->setObjectName("formulaFontStyle");
  formulaFont->addItems(
      {tr("Normal"), tr("Bold"), tr("Italic"), tr("Bold Italic")});
  formulaFont->setCurrentIndex(int(next.style.formulaFont));
  formatted->addRow(tr("Formula font style"), formulaFont);
  for (int i = 1; i < 7; ++i)
    font(formatted, tr("H%1").arg(i), next.style.fonts[i]);
  QList<Qt::Alignment> alignments{Qt::AlignLeft, Qt::AlignHCenter,
                                  Qt::AlignRight, Qt::AlignJustify};
  auto* align = choice(formatted, tr("Alignment"),
                       {tr("Left"), tr("Center"), tr("Right"), tr("Justify")},
                       alignments.indexOf(next.style.alignment));
  auto* leading = number(next.style.leading, 100, 300);
  formatted->addRow(tr("Line spacing (%)"), leading);
  auto* spacing = number(next.style.spacing, 0, 100);
  formatted->addRow(tr("Paragraph spacing (pt)"), spacing);
  auto* indent = number(next.style.indent, 0, 100);
  formatted->addRow(tr("Indent (pt)"), indent);
  QStringList labels{tr("Show spaces"), tr("Show tabs"),
                     tr("Show explicit line breaks"),
                     tr("Show paragraph ends")};
  for (int i = 0; i < 4; ++i) toggle(formatted, labels[i], next.marks[i]);
  auto* size = new QComboBox;
  size->setObjectName("paperSize");
  for (auto id : paperSizes) {
    const auto key = PaperKey(id);
    size->addItem(id == QPageSize::Letter ? tr("Letter")
                  : id == QPageSize::B5   ? tr("B5 (ISO)")
                                          : key,
                  key);
  }
  size->setCurrentIndex(size->findData(PaperKey(next.style.page.pageSize().id())));
  page->addRow(tr("Paper"), size);
  auto* orientation =
      choice(page, tr("Orientation"), {tr("Portrait"), tr("Landscape")},
             next.style.page.orientation() == QPageLayout::Landscape);
  auto m = next.style.page.margins();
  auto* left = number(m.left(), 0, 300);
  auto* right = number(m.right(), 0, 300);
  auto* top = number(m.top(), 0, 300);
  auto* bottom = number(m.bottom(), 0, 300);
  page->addRow(tr("Left (mm)"), left);
  page->addRow(tr("Right (mm)"), right);
  page->addRow(tr("Top (mm)"), top);
  page->addRow(tr("Bottom (mm)"), bottom);
  toggle(page, tr("Show page numbers"), next.style.numbers);
  toggle(page, tr("Include table of contents"), next.style.contents);
  auto marginField = [&](QString id, QString label, Style::MarginText& block) {
    auto* box = new QCheckBox(label);
    box->setObjectName(id + "Enabled");
    box->setChecked(block.enabled);
    auto* field = new QPlainTextEdit(block.text);
    field->setObjectName(id + "Text");
    field->setAccessibleName(label);
    field->setTabChangesFocus(true);
    field->setFixedHeight(3 * field->fontMetrics().lineSpacing() + 14);
    field->setEnabled(block.enabled);
    connect(box, &QCheckBox::toggled, &dlg,
            [&block](bool enabled) { block.enabled = enabled; });
    connect(box, &QCheckBox::toggled, field, &QWidget::setEnabled);
    page->addRow(box);
    page->addRow(field);
    return field;
  };
  auto* header = marginField("header", tr("Show header"), next.style.header);
  auto* footer = marginField("footer", tr("Show footer"), next.style.footer);
  auto* reset = new QPushButton(tr("Restore defaults"));
  shortcuts->addRow(reset);
  QMap<QString, QKeySequenceEdit*> fields;
  for (auto i = actions.begin(); i != actions.end(); ++i) {
    auto* edit = new QKeySequenceEdit(i.value()->shortcut());
    edit->setObjectName("shortcut-" + i.key());
    edit->setMaximumSequenceLength(1);
    edit->setClearButtonEnabled(true);
    fields[i.key()] = edit;
    shortcuts->addRow(i.value()->text(), edit);
  }
  connect(reset, &QPushButton::clicked, &dlg, [&] {
    for (auto i = fields.begin(); i != fields.end(); ++i)
      i.value()->setKeySequence(defaults[i.key()]);
  });
  auto* buttons =
      new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
  outer->addWidget(buttons);
  connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
  connect(buttons, &QDialogButtonBox::accepted, &dlg, [&] {
    QMap<QKeySequence, QString> used;
    for (auto it = fields.begin(); it != fields.end(); ++it) {
      auto key = it.value()->keySequence();
      if (EditorShortcut(key)) {
        Error(tr("%1 is reserved for editing or navigation.")
                  .arg(key.toString(QKeySequence::NativeText)));
        return;
      }
      if (!key.isEmpty() && used.contains(key)) {
        Error(tr("Shortcut conflict: %1 and %2")
                  .arg(used[key], actions[it.key()]->text()));
        return;
      }
      used[key] = actions[it.key()]->text();
      next.keys[it.key()] = key;
    }
    next.theme = theme->currentIndex();
    config.mono = output->currentIndex() == 1;
    next.interval = interval->value();
    auto& st = next.style;
    st.codePadding = codePadding->value();
    st.formulaSize = formulaSize->value();
    st.formulaFont = FormulaFont(formulaFont->currentIndex());
    st.leading = leading->value();
    st.spacing = spacing->value();
    st.indent = indent->value();
    st.alignment = alignments.value(align->currentIndex(), Qt::AlignLeft);
    st.page = QPageLayout(
        Paper(size->currentData().toString()),
        orientation->currentIndex() ? QPageLayout::Landscape
                                    : QPageLayout::Portrait,
        {}, QPageLayout::Millimeter);
    if (!st.page.setMargins({double(left->value()), double(top->value()),
                             double(right->value()),
                             double(bottom->value())}) ||
        st.page.paintRectPoints().width() < 36 ||
        st.page.paintRectPoints().height() < 36) {
      tabs->setCurrentIndex(pageIndex);
      Error(tr("These margins leave too little space for the document."));
      return;
    }
    st.header.text = header->toPlainText();
    st.footer.text = footer->toPlainText();
    for (bool upper : {true, false}) {
      if (!st.MarginFits(upper)) {
        Error(upper ? tr("Shorten the header or increase the top margin.")
                    : tr("Increase the bottom margin to fit the footer or page "
                         "number."));
        tabs->setCurrentIndex(pageIndex);
        (upper ? header : footer)->setFocus();
        return;
      }
    }
    dlg.accept();
  });
  if (dlg.exec()) {
    prefs = next;
    prefs.Store();
    Apply();
    Show();
  }
  FocusEditor();
}
