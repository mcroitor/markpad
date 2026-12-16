#include "toolbar_icons.h"

#include <QApplication>
#include <QIconEngine>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>

namespace {
// Draw in a 24-unit grid so icons follow both the desktop palette and DPI.
class ToolbarEngine final : public QIconEngine {
 public:
  explicit ToolbarEngine(QString command) : id(std::move(command)) {}
  QIconEngine* clone() const override { return new ToolbarEngine(id); }
  QPixmap pixmap(const QSize& size, QIcon::Mode mode,
                 QIcon::State state) override {
    QPixmap image(size);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    paint(&painter, image.rect(), mode, state);
    return image;
  }
  void paint(QPainter* p, const QRect& rect, QIcon::Mode mode,
             QIcon::State state) override {
    p->save();
    p->setRenderHint(QPainter::Antialiasing);
    p->translate(rect.x(), rect.y());
    p->scale(rect.width() / 24., rect.height() / 24.);
    const auto palette = QApplication::palette();
    auto color = palette.color(
        mode == QIcon::Disabled ? QPalette::Disabled : QPalette::Active,
        QPalette::ButtonText);
    if (state == QIcon::On && mode != QIcon::Disabled)
      color = palette.color(QPalette::HighlightedText);
    p->setPen(QPen(color, 1.85, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p->setBrush(Qt::NoBrush);
    auto stroke = [&](std::initializer_list<QPointF> points) {
      p->drawPolyline(points.begin(), int(points.size()));
    };
    auto box = [&](double x, double y, double w, double h) {
      p->drawRoundedRect(QRectF(x, y, w, h), 1.6, 1.6);
    };
    auto line = [&](int x, int y, int x2, int y2) {
      p->drawLine(x, y, x2, y2);
    };
    if (id == "new" || id == "mode2") {
      stroke({{5, 21}, {5, 3}, {14, 3}, {19, 8}, {19, 21}, {5, 21}});
      stroke({{14, 3}, {14, 8}, {19, 8}});
      if (id == "new") {
        line(9, 14, 15, 14);
        line(12, 11, 12, 17);
      } else {
        line(8, 12, 16, 12);
        line(8, 16, 14, 16);
      }
    } else if (id == "open") {
      stroke({{3, 19}, {3, 5}, {9, 5}, {11, 7}, {19, 7}, {19, 10}});
      stroke({{3, 19}, {6, 10}, {22, 10}, {19, 19}, {3, 19}});
    } else if (id == "save") {
      stroke({{4, 20}, {4, 4}, {16, 4}, {20, 8}, {20, 20}, {4, 20}});
      stroke({{8, 4}, {8, 10}, {15, 10}, {15, 4}});
      stroke({{8, 20}, {8, 14}, {16, 14}, {16, 20}});
    } else if (id == "undo" || id == "redo") {
      if (id == "redo") {
        p->translate(24, 0);
        p->scale(-1, 1);
      }
      stroke({{9, 4}, {4, 9}, {9, 14}});
      QPainterPath path;
      path.moveTo(4, 9);
      path.lineTo(13, 9);
      path.cubicTo(19, 9, 20, 13, 20, 19);
      p->drawPath(path);
    } else if (id == "settings") {
      p->translate(12, 12);
      p->drawEllipse(QPointF(), 7, 7);
      p->drawEllipse(QPointF(), 2.5, 2.5);
      for (int i = 0; i < 8; ++i) {
        line(0, 7, 0, 9);
        p->rotate(45);
      }
    } else if (id == "heading") {
      line(5, 5, 5, 19);
      line(18, 5, 18, 19);
      line(5, 12, 18, 12);
    } else if (id == "bold") {
      p->setPen(QPen(color, 3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
      QPainterPath path;
      path.moveTo(7, 12);
      path.lineTo(14, 12);
      path.cubicTo(20, 12, 20, 19, 14, 19);
      path.lineTo(7, 19);
      path.lineTo(7, 5);
      path.lineTo(13, 5);
      path.cubicTo(19, 5, 19, 12, 13, 12);
      p->drawPath(path);
    } else if (id == "italic") {
      line(11, 5, 19, 5);
      line(5, 19, 13, 19);
      line(15, 5, 9, 19);
    } else if (id == "strike") {
      QPainterPath path;
      path.moveTo(17, 6);
      path.cubicTo(10, 1, 3, 8, 10, 11);
      path.moveTo(14, 13);
      path.cubicTo(21, 16, 14, 23, 7, 18);
      p->drawPath(path);
      line(3, 12, 21, 12);
    } else if (id == "quote") {
      for (int x : {4, 14}) {
        box(x, 6, 6, 6);
        stroke({{x + 6., 11}, {x + 6., 15}, {x + 2., 19}});
      }
    } else if (id == "code" || id == "fence") {
      if (id == "fence") {
        box(2, 4, 20, 16);
        p->translate(5, 5);
        p->scale(.58, .58);
      }
      stroke({{7, 6}, {2, 12}, {7, 18}});
      stroke({{17, 6}, {22, 12}, {17, 18}});
      line(14, 4, 10, 20);
    } else if (id == "rule") {
      line(3, 12, 21, 12);
    } else if (id == "link") {
      p->translate(12, 12);
      p->rotate(-45);
      for (int i = 0; i < 2; ++i) {
        QPainterPath path;
        path.moveTo(-2, -4);
        path.lineTo(-7, -4);
        path.cubicTo(-12, -4, -12, 4, -7, 4);
        path.lineTo(-2, 4);
        p->drawPath(path);
        p->rotate(180);
      }
      line(-5, 0, 5, 0);
    } else if (id == "image") {
      box(3, 4, 18, 16);
      p->drawEllipse(QPointF(8, 9), 1.5, 1.5);
      stroke({{4, 18}, {9, 13}, {12, 16}, {17, 10}, {21, 14}});
    } else if (id == "tableMenu") {
      box(3, 4, 18, 16);
      line(3, 9, 21, 9);
      line(3, 14, 21, 14);
      line(9, 9, 9, 20);
      line(15, 9, 15, 20);
    } else if (id == "list") {
      for (int y : {6, 12, 18}) {
        line(4, y, 5, y);
        line(9, y, 20, y);
      }
    } else if (id == "math") {
      stroke({{19, 7}, {19, 4}, {5, 4}, {12, 12}, {5, 20}, {19, 20}, {19, 17}});
    } else if (id == "break") {
      stroke({{5, 8}, {5, 3}, {19, 3}, {19, 8}});
      stroke({{5, 16}, {5, 21}, {19, 21}, {19, 16}});
      for (int x : {2, 10, 18}) line(x, 12, x + 4, 12);
    } else if (id == "outline") {
      box(2, 4, 20, 16);
      line(14, 4, 14, 20);
      line(17, 8, 19, 8);
      line(17, 12, 19, 12);
      line(17, 16, 19, 16);
    } else if (id == "mode0") {
      box(2, 5, 20, 14);
      stroke({{5, 15}, {5, 9}, {8, 12}, {11, 9}, {11, 15}});
      line(16, 9, 16, 15);
      stroke({{14, 13}, {16, 15}, {18, 13}});
    } else if (id == "mode1") {
      for (int y : {4, 8, 12, 16, 20})
        line(4, y, y == 12 || y == 20 ? 14 : 20, y);
    }
    p->restore();
  }

 private:
  const QString id;
};
}  // namespace

QIcon ToolbarIcon(const QString& command) {
  return QIcon(new ToolbarEngine(command));
}
