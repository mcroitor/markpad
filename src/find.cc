#include <QCheckBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QRegularExpressionValidator>
#include <QShortcut>
#include <QSignalBlocker>
#include <algorithm>
#include <limits>

#include "editor.h"

void Window::SetupFind(QMenu* menu) {
  menu->addSeparator();
  Add(menu, "find", tr("Find…"), QKeySequence("Ctrl+F"),
      [this] { OpenFind(false); });
  Add(menu, "replace", tr("Replace…"), QKeySequence("Ctrl+H"),
      [this] { OpenFind(true); });
  Add(menu, "findNext", tr("Find Next"), QKeySequence("F3"),
      [this] { Navigate(1); });
  Add(menu, "findPrevious", tr("Find Previous"), QKeySequence("Shift+F3"),
      [this] { Navigate(-1); });
  menu->addSeparator();

  find_bar = new QWidget;
  find_bar->hide();
  centralWidget()->layout()->addWidget(find_bar);
  auto* rows = new QVBoxLayout(find_bar);
  auto* first = new QHBoxLayout;
  rows->addLayout(first);
  replace_row = new QWidget;
  rows->addWidget(replace_row);
  auto* second = new QHBoxLayout(replace_row);
  second->setContentsMargins(0, 0, 0, 0);
  auto field = [](QHBoxLayout* row, QString name, QString title) {
    auto* label = new QLabel(title);
    auto* input = new QLineEdit;
    input->setObjectName(name);
    input->setAccessibleName(title);
    input->setValidator(new QRegularExpressionValidator(
        QRegularExpression("[^\\r\\n\\x{2028}\\x{2029}]*"), input));
    label->setBuddy(input);
    row->addWidget(label);
    row->addWidget(input, 1);
    return input;
  };
  query = field(first, "findText", tr("Find in Markdown"));
  match_count = new QLabel;
  match_count->setObjectName("matchCount");
  first->addWidget(match_count);
  match_case = new QCheckBox(tr("Match case"));
  match_case->setObjectName("matchCase");
  first->addWidget(match_case);
  previous_match = new QPushButton(tr("Previous"));
  next_match = new QPushButton(tr("Next"));
  auto* close = new QPushButton(tr("Close"));
  first->addWidget(previous_match);
  first->addWidget(next_match);
  first->addWidget(close);
  replacement = field(second, "replaceText", tr("Replace with"));
  replace_one = new QPushButton(tr("Replace"));
  replace_one->setObjectName("replaceOne");
  replace_all = new QPushButton(tr("Replace All"));
  replace_all->setObjectName("replaceAll");
  second->addWidget(replace_one);
  second->addWidget(replace_all);

  auto dismiss = [this] {
    find_bar->hide();
    code->setFocus();
  };
  connect(close, &QPushButton::clicked, this, dismiss);
  new QShortcut(Qt::Key_Escape, find_bar, dismiss, Qt::WindowShortcut);
  auto next = [this] { Navigate(1); };
  auto previous = [this] { Navigate(-1); };
  connect(previous_match, &QPushButton::clicked, this, previous);
  connect(next_match, &QPushButton::clicked, this, next);
  query->installEventFilter(this);
  replacement->installEventFilter(this);
  auto restart = [this] {
    match_revision = ~quint64(0);
    Navigate(0);
  };
  connect(query, &QLineEdit::textChanged, this, restart);
  connect(match_case, &QCheckBox::toggled, this, restart);
  connect(replace_one, &QPushButton::clicked, this, [this] { Replace(false); });
  connect(replacement, &QLineEdit::returnPressed, this,
          [this] { Replace(false); });
  connect(replace_all, &QPushButton::clicked, this, [this] { Replace(true); });
}

void Window::ResetFind() {
  find_bar->hide();
  QSignalBlocker block(query);
  query->setText({});
  replacement->setText({});
  matches.clear();
  current_match = -1;
  match_revision = ~quint64(0);
}

void Window::OpenFind(bool replace) {
  if (!SourceVisible(layoutState)) {
    if (!Confirm(tr("Search the Markdown source, including markup and link "
                    "addresses? This opens Markdown beside the preview.")))
      return;
    SetLayout(EnsureMarkdown(layoutState));
  }
  search_start = session.pos.start();
  const int length = session.pos.end() - search_start;
  if (length && length <= query->maxLength()) {
    const auto selected = session.text.body.mid(search_start, length);
    if (!selected.contains('\n')) {
      QSignalBlocker block(query);
      query->setText(selected);
    }
  }
  replace_row->setVisible(replace);
  find_bar->show();
  query->setFocus();
  query->selectAll();
  match_revision = ~quint64(0);
  Navigate(0);
}

void Window::UpdateMatches() {
  if (match_revision != session.revision) {
    if (match_revision != ~quint64(0)) search_start = session.pos.start();
    const auto sensitivity =
        match_case->isChecked() ? Qt::CaseSensitive : Qt::CaseInsensitive;
    matches = FindMatches(session.text.body, query->text(), sensitivity);
    match_revision = session.revision;
    current_match = -1;
  }
  if (current_match >= 0) {
    const auto match = matches.at(current_match);
    if (match.a != session.pos.start() || match.b != session.pos.end())
      current_match = -1;
  }
  match_count->setText(tr("%1/%2").arg(current_match + 1).arg(matches.size()));
  for (auto* button : {previous_match, next_match, replace_one, replace_all})
    button->setEnabled(!matches.isEmpty());
}

void Window::Navigate(int direction) {
  if (direction && query->text().isEmpty()) return OpenFind(false);
  if (!SourceVisible(layoutState)) {
    if (!Confirm(tr("Open Markdown beside the preview to continue searching?")))
      return;
    SetLayout(EnsureMarkdown(layoutState));
  }
  UpdateMatches();
  if (matches.isEmpty()) return;
  const int count = matches.size();
  if (direction && current_match >= 0) {
    current_match = (qsizetype(current_match) + direction + count) % count;
  } else {
    int start = direction ? session.pos.start() : search_start;
    auto it = std::lower_bound(matches.cbegin(), matches.cend(), start,
                               [](Selection m, int pos) { return m.a < pos; });
    auto index = it - matches.cbegin();
    current_match = (index + (direction < 0 ? count - 1 : 0)) % count;
  }
  session.pos = matches.at(current_match);
  Select();
  UpdateMatches();
}

void Window::Replace(bool all) {
  if (!SourceVisible(layoutState) || find_bar->isHidden()) return;
  UpdateMatches();
  if (matches.isEmpty()) return;
  if (!all && current_match < 0) return Navigate(1);
  // Session and QTextCursor use signed int offsets.
  const qint64 growth = replacement->text().size() - query->text().size();
  const auto size =
      session.text.body.size() + growth * (all ? matches.size() : 1);
  if (size >= std::numeric_limits<int>::max())
    return Error(tr("The replacement would exceed the editor's size limit."));
  if (all) {
    auto change =
        ReplaceMatches(session.text.body, matches, replacement->text());
    if (change.count) Edit(change.range, change.text);
    status->setText(tr("Replaced: %1").arg(change.count));
  } else {
    auto range = matches.at(current_match);
    Edit(range, replacement->text());
    Navigate(1);
  }
}
