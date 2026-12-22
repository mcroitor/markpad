// Merman 0.13.1 native SDK, based on its examples/render.cpp (MIT).
#include <merman.h>

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <cmath>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#else
#include <sys/resource.h>
#endif

namespace {
constexpr int limit = 32 * 1024 * 1024;
MermanNativeSlice Slice(QByteArrayView bytes) {
  MermanNativeSlice s{};
  s.struct_size = sizeof(s);
  s.data = reinterpret_cast<const uint8_t*>(bytes.data());
  s.len = bytes.size();
  return s;
}
QByteArray Bytes(const MermanNativeBuffer& b) {
  if (!b.data || b.len > limit) throw QStringLiteral("Invalid result size");
  return QByteArray(reinterpret_cast<const char*>(b.data), b.len);
}
struct Result {
  const MermanNativeApi& api;
  MermanNativeResult value = MERMAN_NATIVE_RESULT_INIT;
  ~Result() { api.result_free(&value); }
  QJsonObject Check(MermanNativeStatus status) {
    auto raw = Bytes(value.metadata_or_error_json);
    auto meta = QJsonDocument::fromJson(raw).object();
    if (status != MERMAN_NATIVE_STATUS_OK ||
        value.status != MERMAN_NATIVE_STATUS_OK)
      throw meta.value("message").toString(QString::fromUtf8(raw.left(400)));
    return meta;
  }
};
struct Engine {
  MermanNativeApi api{};
  MermanNativeEngineToken token = 0;
  ~Engine() {
    if (token) api.engine_try_close(token);
  }
  void Open() {
    MermanNativeApiRequest request{};
    request.struct_size = sizeof(request);
    request.expected_abi_version = MERMAN_NATIVE_ABI_VERSION;
    request.expected_minimum_prefix_layout_digest =
        Slice(MERMAN_NATIVE_ABI_MINIMUM_PREFIX_LAYOUT_DIGEST);
    api.struct_size = sizeof(api);
    if (merman_get_native_api(&request, &api) != MERMAN_NATIVE_STATUS_OK ||
        api.abi_version != 4 ||
        api.struct_size < MERMAN_NATIVE_API_ENGINE_NEW_WITH_FONTS_PREFIX_SIZE ||
        !api.engine_new_with_fonts || !api.engine_try_close ||
        !api.runtime_catalog || !api.execute_collect || !api.result_free)
      throw QStringLiteral("Incompatible Merman ABI");
    Result catalog{api};
    auto info = catalog.Check(api.runtime_catalog(&catalog.value));
    bool svg = false, png = false;
    for (auto entry : info["output_contracts"].toArray()) {
      auto output = entry.toObject();
      if (output["id"] == "svg") svg = true;
      if (output["id"] == "png") {
        auto images = output["embedded_images"].toObject();
        png = !images["network_access"].toBool(true) &&
              !images["filesystem_access"].toBool(true);
      }
    }
    if (!svg || !png || info["package_version"] != "0.13.1" ||
        !info["options_schema_versions"].toArray().contains(4))
      throw QStringLiteral("Incompatible Merman catalog");
    MermanNativeFontEngineConfig config{};
    config.struct_size = sizeof(config);
    config.options_json = Slice(R"({"resources":{"profile":"interactive"}})");
    config.use_bundled_fonts = 1;
    Result created{api};
    created.Check(api.engine_new_with_fonts(&config, &token, &created.value));
  }
  QJsonObject Render(const QByteArray& source, bool png, double scale) {
    MermanNativeOperationRequest request{};
    request.struct_size = sizeof(request);
    request.operation =
        png ? MERMAN_NATIVE_OPERATION_PNG : MERMAN_NATIVE_OPERATION_SVG;
    request.uri = Slice({});
    request.source = Slice(source);
    QJsonObject options{{"svg", QJsonObject{{"pipeline", "resvg-safe"},
                                            {"diagram_id", "markpad"}}}};
    if (png)
      options.insert("raster",
                     QJsonObject{{"scale", scale}, {"matte", "#ffffff"}});
    auto json = QJsonDocument(options).toJson(QJsonDocument::Compact);
    request.options_json = Slice(json);
    Result rendered{api};
    auto meta =
        rendered.Check(api.execute_collect(token, &request, &rendered.value));
    auto size = meta[png ? "output_plan" : "svg_viewport"].toObject();
    double w = size[png ? "width_px" : "width"].toDouble(),
           h = size[png ? "height_px" : "height"].toDouble();
    if (!(w > 0 && h > 0) || (png && w * h > 8388608))
      throw QStringLiteral("Diagram exceeds raster limit");
    return {
        {"bytes", QString::fromLatin1(Bytes(rendered.value.data).toBase64())},
        {"width", w},
        {"height", h},
        {"scale", size["effective_scale"].toDouble(1)},
        {"warnings", QJsonArray{}}};
  }
};
bool LimitMemory() {
#ifdef _WIN32
  _setmode(_fileno(stdin), _O_BINARY);
  _setmode(_fileno(stdout), _O_BINARY);
  auto job = CreateJobObjectW(nullptr, nullptr);
  JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
  limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_PROCESS_MEMORY;
  limits.ProcessMemoryLimit = 768 * 1024 * 1024;
  return job &&
         SetInformationJobObject(job, JobObjectExtendedLimitInformation,
                                 &limits, sizeof(limits)) &&
         AssignProcessToJobObject(job, GetCurrentProcess());
#else
#ifndef __SANITIZE_ADDRESS__
  rlimit limits{768 * 1024 * 1024, 768 * 1024 * 1024};
  return setrlimit(RLIMIT_AS, &limits) == 0;
#else
  return true;
#endif
#endif
}
}  // namespace
int main() {
  if (!LimitMemory()) return 2;
  QFile in, out;
  if (!in.open(stdin, QIODevice::ReadOnly) ||
      !out.open(stdout, QIODevice::WriteOnly))
    return 4;
  auto input = QJsonDocument::fromJson(in.read(2 * 1024 * 1024)).object();
  auto source = input["source"].toString().toUtf8();
  auto format = input["format"].toString();
  double scale = input["scale"].toDouble();
  if (input["protocol"] != 1 || source.size() > 262144 || scale <= 0 ||
      scale > 4 || (format != "png" && format != "svg" && format != "probe"))
    return 3;
  QJsonObject reply;
  QString category = "engine";
  try {
    Engine engine;
    engine.Open();
    category = "diagram";
    if (format != "probe")
      reply = engine.Render(source, format == "png", scale);
  } catch (const QString& error) {
    reply = {{"error", error.simplified().left(400)}, {"category", category}};
    // These parsers report a zero-based byte position in the UTF-8 literal.
    auto match =
        QRegularExpression(
            R"(^Diagram parse error \((?:flowchart-v2|classDiagram)\): Unexpected character at (\d+)$)")
            .match(error);
    if (match.hasMatch()) reply.insert("utf8Offset", match.captured(1).toInt());
  }
  reply.insert("protocol", 1);
  reply.insert("version", "0.13.1");
  reply.insert("abi", 4);
  reply.insert("id", input["id"]);
  reply.insert("format", format);
  reply.insert("unit", "px");
  out.write(QJsonDocument(reply).toJson(QJsonDocument::Compact));
  return out.flush() ? 0 : 4;
}
