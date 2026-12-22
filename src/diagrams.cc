#include "diagrams.h"

#include <QBuffer>
#include <QCache>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QUuid>
#include <cmath>
#include <mutex>

QString MermanPath() {
  auto path = QCoreApplication::applicationDirPath() + "/markpad-merman";
#ifdef Q_OS_WIN
  path += ".exe";
#endif
  return path;
}
namespace {
constexpr int MiB = 1024 * 1024;
std::atomic<quint64> requests{0};
struct Failure {
  QString text;
  bool unavailable = false;
  int offset = -1;
};
bool Cancelled(const Cancellation& cancel) { return cancel && cancel->load(); }
QJsonObject Request(const QString& program, const QString& literal,
                    QString format, double scale, bool paper,
                    const Cancellation& cancel, int timeout = 5000) {
  if (Cancelled(cancel) || timeout <= 0)
    throw Failure{"Merman timed out or cancelled"};
  QProcess process;
  ++requests;
  process.setStandardErrorFile(QProcess::nullDevice());
  process.start(program, QStringList{});
  if (!process.waitForStarted(2000))
    throw Failure{"Merman unavailable. Check installation and retry.", true};
  QString id = QUuid::createUuid().toString();
  QJsonObject request{
      {"protocol", 1},     {"id", id},
      {"source", literal}, {"profile", paper ? "paper" : "screen"},
      {"font", "Cousine"}, {"scale", scale},
      {"format", format}};
  process.write(QJsonDocument(request).toJson(QJsonDocument::Compact));
  process.closeWriteChannel();
  QElapsedTimer timer;
  timer.start();
  QByteArray bytes;
  while (process.state() != QProcess::NotRunning) {
    process.waitForReadyRead(40);
    bytes += process.readAllStandardOutput();
    bool large = bytes.size() > 44 * MiB;
    if (large || timer.elapsed() > timeout || Cancelled(cancel)) {
      process.kill();
      process.waitForFinished(1000);
      throw Failure{large ? "Merman response too large"
                          : "Merman timed out or cancelled"};
    }
  }
  bytes += process.readAllStandardOutput();
  if (bytes.size() > 44 * MiB) throw Failure{"Merman response too large"};
  if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0)
    throw Failure{
        "Merman process failed. Check installation and retry.",
        process.exitCode() == int(0xc0000135) || process.exitCode() == 127};
  auto response = QJsonDocument::fromJson(bytes).object();
  if (response["id"] != id || response["protocol"] != 1 ||
      response["abi"] != 4 || response["version"] != "0.13.1" ||
      response["format"] != format || response["unit"] != "px")
    throw Failure{"Invalid Merman response", true};
  if (response.contains("error"))
    throw Failure{response["error"].toString().left(400),
                  response["category"] == "engine",
                  response["utf8Offset"].toInt(-1)};
  return response;
}
Diagram Compute(const QString& program, const QString& literal, bool paper,
                const Cancellation& cancel) {
  Diagram result;
  try {
    if (literal.toUtf8().size() > 256 * 1024)
      throw Failure{"Mermaid source exceeds 256 KiB"};
    // SVG supplies the natural CSS viewport. Qt SVG cannot reliably reproduce
    // Mermaid markers and embedded styles, so use Merman's own rasterization.
    QElapsedTimer elapsed;
    elapsed.start();
    auto svg = Request(program, literal, "svg", 1, paper, cancel);
    double w = svg["width"].toDouble(), h = svg["height"].toDouble();
    if (!(w > 0 && h > 0 && w < 100000 && h < 100000))
      throw Failure{"Invalid Mermaid viewport"};
    result.points = QSizeF(w * .75, h * .75);
    double target = paper ? 300. / 96 : 2.;
    double scale = qMin(target, std::sqrt(8000000. / (w * h)));
    result.reduced = scale < target;
    auto png = Request(program, literal, "png", scale, paper, cancel,
                       5000 - elapsed.elapsed());
    auto data = QByteArray::fromBase64(png["bytes"].toString().toLatin1(),
                                       QByteArray::AbortOnBase64DecodingErrors);
    if (data.isEmpty() || data.size() > 32 * MiB)
      throw Failure{"Invalid Mermaid image size"};
    QBuffer buffer(&data);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer, "png");
    auto size = reader.size();
    if (size.isEmpty() || qint64(size.width()) * size.height() > 8388608 ||
        size.width() != png["width"].toInt() ||
        size.height() != png["height"].toInt())
      throw Failure{"Invalid Mermaid raster dimensions"};
    result.reduced |= size.width() + 1 < w * target || size.height() + 1 < h * target;
    auto image = reader.read();
    if (image.isNull() || image.size() != size ||
        image.sizeInBytes() > 32 * MiB)
      throw Failure{"Could not decode Mermaid PNG"};
    result.image = image;
  } catch (const Failure& error) {
    result.error = error.text;
    result.unavailable = error.unavailable;
    if (error.offset >= 0) {
      auto bytes = literal.toUtf8();
      if (error.offset < bytes.size() &&
          QByteArrayView(bytes).left(error.offset).isValidUtf8())
        result.offset = QString::fromUtf8(bytes.left(error.offset)).size();
    }
  }
  return result;
}
}  // namespace

QString MermanStatus() {
  try {
    Request(MermanPath(), {}, "probe", 1, false, {});
    return "Merman 0.13.1 · ABI 4 · SVG / PNG";
  } catch (const Failure& e) {
    return e.text;
  }
}
quint64 DiagramRequestCount() { return requests.load(); }
Diagrams BuildDiagrams(const QStringList& literals, bool paper,
                       Cancellation cancel, QString program) {
  static std::mutex lock;
  static QCache<QString, Diagram> cache(64 * MiB);
  if (program.isEmpty()) program = MermanPath();
  Diagrams results;
  qint64 total = 0;
  for (const auto& literal : literals) {
    if (Cancelled(cancel)) return {};
    if (results.contains(literal)) continue;
    if (literal.size() > 262144) {
      results.insert(literal,
                     Diagram{{}, {}, "Mermaid source exceeds 256 KiB"});
      continue;
    }
    auto key =
        program +
        (paper ? "|0.13.1|Cousine|paper300|" : "|0.13.1|Cousine|screen192|") +
        literal;
    Diagram d;
    {
      std::lock_guard guard(lock);
      if (auto* cached = cache.object(key)) d = *cached;
    }
    if (results.size() >= 256 || total >= 128 * MiB)
      d = {{}, {}, "Diagram document limit exceeded"};
    else if (d.image.isNull()) {
      d = Compute(program, literal, paper, cancel);
      if (Cancelled(cancel)) return {};
      if (!d.image.isNull()) {
        std::lock_guard guard(lock);
        cache.insert(key, new Diagram(d),
                     int(d.image.sizeInBytes() + key.size() * 2 + 256));
      }
    }
    if (total + d.image.sizeInBytes() > 128 * MiB)
      d = {{}, {}, "Diagram document limit exceeded"};
    total += d.image.sizeInBytes();
    results.insert(literal, d);
    if (d.unavailable) {
      for (const auto& rest : literals)
        if (!results.contains(rest)) results.insert(rest, d);
      break;
    }
  }
  return results;
}
