#pragma once
#include <QHash>
#include <QImage>
#include <atomic>
#include <memory>

struct Diagram {
  QImage image;
  QSizeF points;
  QString error;
  bool unavailable = false;
  bool reduced = false;
  int offset = -1;
};
using Diagrams = QHash<QString, Diagram>;
using Cancellation = std::shared_ptr<std::atomic_bool>;
QString MermanPath();
QString MermanStatus();
quint64 DiagramRequestCount();
Diagrams BuildDiagrams(const QStringList& literals, bool paper,
                       Cancellation cancel = {}, QString program = {});
