#pragma once

#include <QApplication>
#include <QElapsedTimer>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBlock>
#include <algorithm>

#include "editor.h"

// Run in a fresh profile, before opening any other windows.
inline int SourceBenchmark(QTemporaryDir& dir) {
  const QString paragraph =
      "Материалы семинара: **задача** и [решение](https://example.org).\n\n";
  auto path = dir.filePath("source-bench.md");
  if (!AtomicWrite(path, paragraph.repeated(2000).toUtf8()).isEmpty()) return 1;
  Window window;
  window.show();
  window.Start(path);
  if (!QTest::qWaitForWindowExposed(&window)) return 2;
  auto* source = window.findChild<QPlainTextEdit*>("source");
  auto cursor = source->textCursor();
  cursor.setPosition(1000 * paragraph.size() + 4);
  source->setTextCursor(cursor);
  source->centerCursor();
  QApplication::processEvents();
  QList<double> times;
  for (int i = 0; i < 100; ++i) {
    QElapsedTimer timer;
    timer.start();
    QTest::keyClick(source, Qt::Key_X);
    source->viewport()->repaint();
    times.append(timer.nsecsElapsed() / 1e6);
    QApplication::processEvents();
  }
  if (!source->toPlainText().contains(QString(100, 'x'))) return 3;
  std::sort(times.begin(), times.end());
  qInfo() << "source median/p95 ms:" << (times[49] + times[50]) / 2 << times[94];
  return 0;
}
