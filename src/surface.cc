#include <QAbstractTextDocumentLayout>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QPainter>
#include <QScopedValueRollback>
#include <QScrollBar>
#include <QTextBlock>
#include <QTextDocumentFragment>
#include <QToolTip>
#include <algorithm>
#include <limits>

#include "editor.h"

namespace {
constexpr int gap = 18;
// Screen pixels only: the print layout is always measured in document points.
constexpr int padding = 8;
constexpr int inset = gap + padding;
}  // namespace
Surface::Surface() {
  setFocusPolicy(Qt::StrongFocus);
  setAttribute(Qt::WA_InputMethodEnabled);
  setAccessibleName(tr("Formatted document"));
  setFrameShape(QFrame::NoFrame);
  setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
  viewport()->setAttribute(Qt::WA_OpaquePaintEvent);
}
Selection Surface::Selected() const {
  return {cursor.anchor(), cursor.position()};
}
void Surface::Set(Rendered data, Selection pos) {
  cursor = QTextCursor();
  model = std::move(data);
  if (!model.doc) {
    viewport()->update();
    return;
  }
  cursor = QTextCursor(model.doc.get());
  ResizeScroll();
  if (!readOnly) Select(pos);
}
void Surface::Select(Selection pos) {
  if (!model.doc) return;
  cursor.setPosition(model.ToView(pos.a));
  cursor.setPosition(model.ToView(pos.b), QTextCursor::KeepAnchor);
  Reveal();
}
int Surface::ContinuousWidth() const {
  return qMax(120, int((viewport()->width() - 2 * inset) / zoom));
}
int Surface::PageStride() const {
  return qCeil(prefs.style.page.fullRectPoints().height() * zoom) +
         2 * padding + gap;
}
void Surface::ResizeScroll() {
  if (!model.doc) return;
  auto size = paged ? QSizeF(prefs.style.page.fullRectPoints().size())
                    : model.doc->size();
  int height = paged ? PageStride() * model.doc->pageCount() + gap
                     : qCeil(size.height() * zoom) + 2 * inset;
  verticalScrollBar()->setRange(0, qMax(0, height - viewport()->height()));
  verticalScrollBar()->setPageStep(viewport()->height());
  horizontalScrollBar()->setRange(
      0, qMax(0, qCeil(size.width() * zoom) + 2 * inset - viewport()->width()));
  horizontalScrollBar()->setPageStep(viewport()->width());
  viewport()->update();
}
QPointF Surface::Origin(int page) const {
  double width = paged ? prefs.style.page.fullRectPoints().width()
                       : model.doc->size().width();
  double x = qMax(double(inset), (viewport()->width() - width * zoom) / 2) -
             horizontalScrollBar()->value();
  double y = inset - verticalScrollBar()->value();
  if (paged) {
    y += page * PageStride();
    auto margin = prefs.style.page.paintRectPoints().topLeft();
    x += margin.x() * zoom;
    y += (margin.y() - page * model.doc->pageSize().height()) * zoom;
  }
  return {x, y};
}
void Surface::paintEvent(QPaintEvent*) {
  QPainter p(viewport());
  if (!preview.isNull()) {
    p.drawImage(preview_origin, preview);
    return;
  }
  p.fillRect(viewport()->rect(), palette().color(QPalette::Mid));
  if (!model.doc) return;
  auto* doc = model.doc.get();
  const auto& style = prefs.style;
  const bool dark =
      style.codeBackground &&
      (prefs.theme == 2 ||
       (prefs.theme == 0 && palette().color(QPalette::Base).lightness() < 128));
  if (model.darkCode != dark) {
    model.darkCode = dark;
    const auto colors = style.highlights.Colors(false, dark);
    for (const auto& code : std::as_const(model.codeBlocks)) {
      if (!code.colored) continue;
      for (auto block = code.first; block.isValid(); block = block.next()) {
        auto formats = block.layout()->formats();
        for (auto& range : formats)
          range.format.setForeground(
              colors.at(range.format.intProperty(QTextFormat::UserProperty)));
        block.layout()->setFormats(formats);
        if (block == code.last) break;
      }
    }
    doc->markContentsDirty(0, doc->characterCount());
  }
  auto* layout = doc->documentLayout();
  auto pageSize = doc->pageSize();
  const int pages = paged ? doc->pageCount() : 1;
  const int start = paged ? verticalScrollBar()->value() / PageStride() : 0;
  for (int page = start; page < pages; ++page) {
    auto top = Origin(page);
    double y = paged ? page * pageSize.height() : 0;
    auto content = QRectF(0, y, pageSize.width(),
                          paged ? pageSize.height() : doc->size().height());
    auto sheet = content;
    if (paged) {
      sheet.setSize(prefs.style.page.fullRectPoints().size());
      sheet.translate(-prefs.style.page.paintRectPoints().topLeft());
    }
    const double border = padding / zoom;
    sheet.adjust(-border, -border, border, border);
    if (top.y() + sheet.bottom() * zoom < 0) continue;
    if (top.y() + sheet.top() * zoom > viewport()->height()) break;
    p.save();
    p.translate(top);
    p.scale(zoom, zoom);
    p.fillRect(sheet, Qt::white);
    p.setPen(Qt::black);
    if (paged) DrawPageFurniture(p, prefs.style, content, page);
    p.setClipRect(content);
    QAbstractTextDocumentLayout::PaintContext ctx;
    ctx.palette.setColor(QPalette::Text, Qt::black);
    ctx.clip = content.intersected(
        p.transform().inverted().mapRect(QRectF(viewport()->rect())));
    if (style.codeBackground || style.codeBorder) {
      const int gray = dark ? 255 - 235 : 235;
      const int pad = style.codePadding;
      for (const auto& code : model.codeBlocks) {
        // Qt subtracts margins from block width but places the inset on the line.
        auto box = layout->blockBoundingRect(code.first)
                       .united(layout->blockBoundingRect(code.last))
                       .translated(code.first.blockFormat().leftMargin(), 0)
                       .adjusted(-pad, -pad, pad, pad)
                       .intersected(content);
        if (!box.intersects(ctx.clip)) continue;
        if (style.codeBackground) p.fillRect(box, QColor(gray, gray, gray));
        const int end = code.last.position() + code.last.length() - 1;
        if (dark && !code.colored && end > code.first.position()) {
          QAbstractTextDocumentLayout::Selection ink;
          ink.cursor = QTextCursor(code.first);
          ink.cursor.setPosition(end, QTextCursor::KeepAnchor);
          ink.format.setForeground(Qt::white);
          ctx.selections.append(ink);
        }
        if (style.codeBorder) {
          p.save();
          p.setPen(style.codeBorderColor);
          p.drawRect(box.adjusted(.5, .5, -.5, -.5));
          p.restore();
        }
      }
    }
    if (cursor.hasSelection()) {
      QAbstractTextDocumentLayout::Selection sel;
      sel.cursor = cursor;
      sel.format.setBackground(QColor("#a7cdf9"));
      sel.format.setForeground(Qt::black);
      ctx.selections.append(sel);
    } else if (hasFocus() && !readOnly)
      ctx.cursorPosition = cursor.position();
    DrawAlerts(p, *doc, ctx.clip);
    layout->draw(&p, ctx);
    if (std::any_of(prefs.marks.begin(), prefs.marks.end(),
                    [](bool v) { return v; })) {
      p.setPen(QColor("#6994ac"));
      p.setFont(doc->defaultFont());
      for (auto block = doc->begin(); block.isValid(); block = block.next()) {
        auto rect = layout->blockBoundingRect(block);
        if (!rect.intersects(ctx.clip)) continue;
        auto str = block.text();
        for (int i = 0; i <= str.size(); ++i) {
          QString symbol;
          if (i == str.size()) {
            if (prefs.marks[3]) symbol = "¶";
          } else if (str[i] == ' ' && prefs.marks[0])
            symbol = "·";
          else if (str[i] == '\t' && prefs.marks[1])
            symbol = "→";
          else if (str[i] == QChar::LineSeparator && prefs.marks[2])
            symbol = "↵";
          if (symbol.isEmpty()) continue;
          auto line = block.layout()->lineForTextPosition(i);
          if (line.isValid())
            p.drawText(rect.topLeft() +
                           QPointF(line.cursorToX(i), line.y() + line.ascent()),
                       symbol);
        }
      }
    }
    p.restore();
  }
}
// Give immediate feedback while Qt repaginates the rest of a long document
// on the next event turn. Only invalidate the visible part of this paragraph.
void Surface::PreviewInsertion(QString text) {
  auto* doc = model.doc.get();
  auto block = cursor.block();
  auto rect = doc->documentLayout()->blockBoundingRect(block);
  auto height = doc->pageSize().height();
  int page = int((Caret().top() - Origin(0).y()) / PageStride());
  auto bounds = QRectF(0, page * height, doc->pageSize().width(), height);
  QTextCursor range(block);
  range.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
  QTextDocument copy;
  copy.setUseDesignMetrics(true);
  copy.setDocumentMargin(0);
  copy.setDefaultFont(doc->defaultFont());
  copy.setTextWidth(rect.width());
  copy.setResourceProvider([doc](const QUrl& url) {
    return doc->resource(QTextDocument::ImageResource, url);
  });
  QTextCursor local(&copy);
  local.insertFragment(range.selection());
  auto format = block.blockFormat();
  format.setPageBreakPolicy(QTextFormat::PageBreak_Auto);
  local.setBlockFormat(format);
  local.setPosition(cursor.positionInBlock());
  local.insertText(text, cursor.charFormat());
  auto clip = rect.intersected(bounds);
  if (clip.isEmpty()) return;
  auto screen = Origin(page) + clip.topLeft() * zoom;
  auto target = QRectF(screen, clip.size() * zoom)
                    .intersected(viewport()->rect())
                    .toAlignedRect();
  if (target.isEmpty()) return;
  preview_origin = target.topLeft();
  preview = QImage(target.size(), QImage::Format_RGB32);
  preview.fill(Qt::white);
  QPainter p(&preview);
  p.translate(Origin(page) + rect.topLeft() * zoom - preview_origin);
  p.scale(zoom, zoom);
  QAbstractTextDocumentLayout::PaintContext context;
  context.cursorPosition = local.position();
  context.palette.setColor(QPalette::Text, Qt::black);
  copy.documentLayout()->draw(&p, context);
  p.end();
  viewport()->repaint(target);
}
void Surface::EndPreview() { preview = QImage(); }
int Surface::Hit(QPointF point, Qt::HitTestAccuracy accuracy) const {
  if (!model.doc) return accuracy == Qt::ExactHit ? -1 : 0;
  int page = 0;
  if (paged)
    page = qBound(
        0, int((point.y() + verticalScrollBar()->value() - gap) / PageStride()),
        model.doc->pageCount() - 1);
  auto local = (point - Origin(page)) / zoom;
  auto* layout = model.doc->documentLayout();
  auto size = paged ? model.doc->pageSize() : model.doc->size();
  const double top = page * size.height();
  const double bottom = top + size.height();
  if (accuracy == Qt::ExactHit) {
    if (local.x() < 0 || local.x() >= size.width() || local.y() < top ||
        local.y() >= bottom)
      return -1;
    return layout->hitTest(local, Qt::ExactHit);
  }
  // Qt stores layout coordinates in 1/64 point units. Keep the right and
  // bottom edges inside this page even when the pointer is in its padding.
  constexpr double unit = 1. / 64;
  local.setX(qBound(0., local.x(), qMax(0., size.width() - unit)));
  local.setY(qBound(top, local.y(), qMax(top, bottom - unit)));
  int hit = qBound(0, layout->hitTest(local, Qt::FuzzyHit),
                   model.doc->characterCount() - 1);
  if (!paged) return hit;

  // FuzzyHit can select a nearby block across an explicit break when there
  // is unused space on a sheet. Prefer the nearest line on this sheet.
  auto block = model.doc->findBlock(hit);
  const auto line = block.layout()->lineForTextPosition(hit - block.position());
  if (line.isValid()) {
    double y = layout->blockBoundingRect(block).top() + line.y();
    if (y >= top && y < bottom) return hit;
  }
  double best = std::numeric_limits<double>::infinity();
  for (auto b = model.doc->begin(); b.isValid(); b = b.next()) {
    auto bounds = layout->blockBoundingRect(b);
    if (bounds.bottom() < top || bounds.top() >= bottom) continue;
    for (int i = 0; i < b.layout()->lineCount(); ++i) {
      auto candidate = b.layout()->lineAt(i);
      double y = bounds.top() + candidate.y();
      if (y < top || y >= bottom) continue;
      const double distance = qAbs(local.y() - (y + candidate.height() / 2));
      if (distance >= best) continue;
      best = distance;
      hit = b.position() + candidate.xToCursor(local.x() - bounds.left());
      // A wrapped line's end offset may be the next page's first character.
      if (i + 1 < b.layout()->lineCount() &&
          hit == b.position() + b.layout()->lineAt(i + 1).textStart())
        hit = b.position() +
              b.layout()->previousCursorPosition(hit - b.position());
    }
  }
  return hit;
}
int Surface::TopSource() const {
  if (!model.doc || !verticalScrollBar()->value()) return 0;
  int hit = Hit({0, 0});
  auto block = model.doc->findBlock(hit);
  // FuzzyHit in a page gap or below a forced break can choose the last
  // line on the preceding sheet. Advance to the first visible line.
  while (block.isValid()) {
    auto rect = model.doc->documentLayout()->blockBoundingRect(block);
    auto* layout = block.layout();
    for (int i = 0; i < layout->lineCount(); ++i) {
      auto line = layout->lineAt(i);
      double y = rect.y() + line.y();
      int page = paged ? int(y / model.doc->pageSize().height()) : 0;
      if (Origin(page).y() + (y + line.height()) * zoom <= 0) continue;
      int at = block.position() + line.textStart();
      for (const auto& code : model.codeBlocks) {
        if (code.sourceLines.isEmpty() || at < code.first.position() ||
            at > code.last.position() + code.last.length() - 1)
          continue;
        for (const auto& map : code.sourceLines) {
          int offset = at - code.first.position() - map.literal;
          if (offset <= map.length) return map.source + qMax(0, offset);
        }
      }
      return model.ToSource(at);
    }
    block = block.next();
  }
  return model.ToSource(hit);
}
void Surface::ScrollToSource(int position) {
  if (!model.doc) return;
  auto* bar = verticalScrollBar();
  if (position <= 0) return bar->setValue(0);
  int at = model.ToView(position);
  // Container prefixes make the whole span non-direct. Its literal still
  // has exact per-line coordinates for navigation, independent of editing.
  for (const auto& code : model.codeBlocks) {
    if (code.sourceLines.isEmpty()) continue;
    auto line = std::lower_bound(
        code.sourceLines.cbegin(), code.sourceLines.cend(), position,
        [](const listing::Line& l, int p) { return l.source + l.length < p; });
    if (line != code.sourceLines.cend() &&
        (line != code.sourceLines.cbegin() || position >= line->source)) {
      at = code.first.position() + line->literal +
           qMax(0, position - line->source);
      break;
    }
  }
  auto block = model.doc->findBlock(at);
  if (!block.isValid()) return;
  auto rect = model.doc->documentLayout()->blockBoundingRect(block);
  auto line = block.layout()->lineForTextPosition(at - block.position());
  if (!line.isValid()) return;
  double y = rect.y() + line.y();
  int page = paged ? int(y / model.doc->pageSize().height()) : 0;
  bar->setValue(bar->value() + qCeil(Origin(page).y() + y * zoom));
}
QRectF Surface::Caret() const {
  if (cursor.isNull()) return {};
  auto block = cursor.block();
  auto rect = model.doc->documentLayout()->blockBoundingRect(block);
  auto line = block.layout()->lineForTextPosition(cursor.positionInBlock());
  if (!line.isValid()) return {};
  QPointF pt = rect.topLeft() +
               QPointF(line.cursorToX(cursor.positionInBlock()), line.y());
  int page = paged ? int(pt.y() / model.doc->pageSize().height()) : 0;
  return {Origin(page) + pt * zoom, QSizeF(2, line.height() * zoom)};
}
void Surface::Reveal() {
  auto rect = Caret();
  auto adjust = [](QScrollBar* bar, double start, double end, int size) {
    if (start < 0)
      bar->setValue(bar->value() + int(start) - gap);
    else if (end > size)
      bar->setValue(bar->value() + int(end) - size + gap);
  };
  adjust(verticalScrollBar(), rect.top(), rect.bottom(), viewport()->height());
  adjust(horizontalScrollBar(), rect.left(), rect.right(), viewport()->width());
  viewport()->update();
}
void Surface::resizeEvent(QResizeEvent* e) {
  QAbstractScrollArea::resizeEvent(e);
  // Clamping to a new scrollbar range is not a user scroll.
  QScopedValueRollback guard(resizing, true);
  ResizeScroll();
  if (!paged && reflow) reflow();
}
void Surface::mousePressEvent(QMouseEvent* e) {
  if (!model.doc || e->button() != Qt::LeftButton) return;
  cursor.setPosition(Hit(e->position()), e->modifiers() & Qt::ShiftModifier
                                             ? QTextCursor::KeepAnchor
                                             : QTextCursor::MoveAnchor);
  moved();
  Reveal();
}
void Surface::mouseMoveEvent(QMouseEvent* e) {
  if (model.doc && e->buttons() & Qt::LeftButton) {
    cursor.setPosition(Hit(e->position()), QTextCursor::KeepAnchor);
    moved();
    Reveal();
  }
}
void Surface::mouseDoubleClickEvent(QMouseEvent* e) {
  if (e->button() != Qt::LeftButton || !model.doc) return;
  // The nearest caret on the right half of an image belongs to the next
  // character. Ask for the character under the pointer instead.
  int at = Hit(e->position(), Qt::ExactHit);
  for (const auto& a : model.alerts) {
    int hit = at < 0 ? Hit(e->position()) : at;
    if (hit >= a.first.position() &&
        hit < a.first.position() + a.first.length() && editAlert) {
      editAlert(a.token.a);
      return;
    }
  }
  for (const auto& span : model.spans) {
    if (span.kind == "diagram" && at >= span.visual.a && at < span.visual.b &&
        editDiagram) {
      editDiagram(span.source);
      return;
    }
    if (span.kind != "formula" || at < span.visual.a || at >= span.visual.b)
      continue;
    const int source = span.source.a;
    cursor.setPosition(span.visual.a);
    moved();
    if (!readOnly) activate(source);
    return;
  }
  cursor.setPosition(at < 0 ? Hit(e->position()) : at);
  cursor.select(QTextCursor::WordUnderCursor);
  moved();
  Reveal();
}
void Surface::keyPressEvent(QKeyEvent* e) {
  if (!model.doc) return;
  if (readOnly &&
      !(e->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier)) &&
      (e->key() == Qt::Key_Up || e->key() == Qt::Key_Down)) {
    auto* bar = verticalScrollBar();
    int direction = e->key() == Qt::Key_Up ? -1 : 1;
    bar->setValue(bar->value() + direction * fontMetrics().lineSpacing());
    return;
  }
  if (readOnly && e->matches(QKeySequence::SelectAll)) {
    cursor.select(QTextCursor::Document);
    moved();
    viewport()->update();
    return;
  }
  auto keep = e->modifiers() & Qt::ShiftModifier ? QTextCursor::KeepAnchor
                                                 : QTextCursor::MoveAnchor;
  bool ctrl = e->modifiers() & Qt::ControlModifier;
  QTextCursor::MoveOperation op = QTextCursor::NoMove;
  switch (e->key()) {
    case Qt::Key_Left:
      op = ctrl ? QTextCursor::WordLeft : QTextCursor::Left;
      break;
    case Qt::Key_Right:
      op = ctrl ? QTextCursor::WordRight : QTextCursor::Right;
      break;
    case Qt::Key_Up:
      op = QTextCursor::Up;
      break;
    case Qt::Key_Down:
      op = QTextCursor::Down;
      break;
    case Qt::Key_Home:
      op = ctrl ? QTextCursor::Start : QTextCursor::StartOfLine;
      break;
    case Qt::Key_End:
      op = ctrl ? QTextCursor::End : QTextCursor::EndOfLine;
      break;
    case Qt::Key_PageDown:
    case Qt::Key_PageUp: {
      if (readOnly && keep == QTextCursor::MoveAnchor) {
        verticalScrollBar()->triggerAction(
            e->key() == Qt::Key_PageUp ? QAbstractSlider::SliderPageStepSub
                                       : QAbstractSlider::SliderPageStepAdd);
        return;
      }
      auto point =
          Caret().center() + QPointF(0, (e->key() == Qt::Key_PageUp ? -1 : 1) *
                                            viewport()->height());
      cursor.setPosition(Hit(point), keep);
      break;
    }
    case Qt::Key_Backspace:
    case Qt::Key_Delete:
      if (readOnly) return;
      if (!cursor.hasSelection()) {
        for (const auto& a : model.alerts) {
          int pos = cursor.position();
          if (pos >= a.Visual().a &&
              pos < a.first.position() + a.first.length())
            return;
          if (e->key() == Qt::Key_Backspace &&
              (pos == a.first.position() + a.first.length() ||
               pos == a.Visual().b + 1))
            return;
          if (e->key() == Qt::Key_Delete &&
              (pos == a.Visual().b || pos + 1 == a.Visual().a))
            return;
        }
      }
      if (!cursor.hasSelection() &&
          !cursor.movePosition(e->key() == Qt::Key_Delete
                                   ? QTextCursor::NextCharacter
                                   : QTextCursor::PreviousCharacter,
                               QTextCursor::KeepAnchor))
        return;
      moved();
      insert({});
      return;
    case Qt::Key_Return:
    case Qt::Key_Enter:
      if (!readOnly) activate(model.ToSource(cursor.position()));
      return;
    default:
      if (e->matches(QKeySequence::SelectAll))
        cursor.select(QTextCursor::Document);
      else if (!e->text().isEmpty() && e->text()[0].isPrint()) {
        if (!readOnly) insert(e->text());
        return;
      } else {
        QAbstractScrollArea::keyPressEvent(e);
        return;
      }
  }
  if (op != QTextCursor::NoMove) cursor.movePosition(op, keep);
  moved();
  Reveal();
}
void Surface::inputMethodEvent(QInputMethodEvent* e) {
  if (!readOnly && !e->commitString().isEmpty()) insert(e->commitString());
  e->accept();
}
QVariant Surface::inputMethodQuery(Qt::InputMethodQuery q) const {
  if (q == Qt::ImCursorRectangle) return Caret();
  if (q == Qt::ImCursorPosition) return cursor.positionInBlock();
  if (q == Qt::ImSurroundingText) return cursor.block().text();
  if (q == Qt::ImCurrentSelection) return cursor.selectedText();
  return QAbstractScrollArea::inputMethodQuery(q);
}
bool Surface::viewportEvent(QEvent* e) {
  if (e->type() == QEvent::ToolTip && model.doc) {
    auto* help = static_cast<QHelpEvent*>(e);
    QTextCursor c(model.doc.get());
    c.setPosition(Hit(help->pos()));
    c.movePosition(QTextCursor::NextCharacter, QTextCursor::KeepAnchor);
    QToolTip::showText(help->globalPos(),
                       c.charFormat().toolTip().toHtmlEscaped(), viewport());
    return true;
  }
  return QAbstractScrollArea::viewportEvent(e);
}
