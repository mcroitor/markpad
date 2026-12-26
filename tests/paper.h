#pragma once

#include "markdown.h"

template <typename Check>
void CheckPaperSizes(const QString& path, Check check) {
  struct Paper {
    QPageSize::PageSizeId id;
    QSizeF mm;
  };
  const Paper papers[] = {{QPageSize::A4, {210, 297}},
                          {QPageSize::A5, {148, 210}},
                          {QPageSize::B5, {176, 250}},
                          {QPageSize::Letter, {215.9, 279.4}}};
  Session session;
  if (!session.Load(path).isEmpty()) qFatal("Cannot load showcase");
  Input input;
  input.source = session.text.body;
  input.paper = true;
  for (auto paper : papers) {
    input.style.page.setPageSize(QPageSize(paper.id));
    for (auto orientation : {QPageLayout::Portrait, QPageLayout::Landscape}) {
      input.style.page.setOrientation(orientation);
      auto expected = paper.mm * (72.0 / 25.4);
      if (orientation == QPageLayout::Landscape) expected.transpose();
      check(input, expected);
    }
  }
}
