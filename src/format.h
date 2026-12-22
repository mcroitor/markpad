#pragma once
#include <array>

#include "session.h"

using FormatRules = std::array<bool, 4>;
struct FormatPlan {
  PreparedText candidate;
  QList<Replacement> edits;
  QString reason;
  int Map(int at) const;
};
FormatPlan FormatMarkdown(PreparedText input,
                          FormatRules rules = {true, true, true, true});

namespace formatting {
struct Block {
  int first, last, heading, columns;
  bool plain;
};
struct Structure {
  QList<Block> blocks;
  QByteArray semantic;
  bool unsafe = false;
};
Structure Analyze(const QString& source);
}  // namespace formatting
