#include "docx/docx.h"

#include <zip.h>
#ifdef Q_OS_LINUX
#include <sys/resource.h>

#include <csignal>
#endif

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QXmlStreamReader>

#include "markdown.h"
#include "paper.h"

void expect(bool condition, const char* message) {
  if (!condition) qFatal("DOCX: %s", message);
}

QByteArray bytes(QString path) {
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly)) qFatal("Cannot read %s", qPrintable(path));
  return f.readAll();
}
int main(int argc, char** argv) {
  QApplication app(argc, argv);
  if (argc == 3 && QString(argv[1]) == "--inspect") {
    auto result = ImportWord(QString::fromLocal8Bit(argv[2]));
    qInfo() << result.error << result.markdown.left(1200);
    for (auto& i : result.issues) qInfo() << i.code << i.location << i.reason;
    return !result.error.isEmpty();
  }
  QDir d(argv[1]);
  CheckPaperSizes(d.filePath("../1.0.11/showcase.md"),
                  [](const Input& input, QSizeF expected) {
    const auto result = ExportWord(input);
    expect(result.error.isEmpty(), "showcase export");
    auto* data = zip_source_buffer_create(result.archive.constData(),
                                          result.archive.size(), 0, nullptr);
    expect(data, "archive source");
    auto* zip = zip_open_from_source(data, ZIP_RDONLY, nullptr);
    expect(zip, "archive");
    zip_stat_t stat;
    const char* name = "word/document.xml";
    expect(zip_stat(zip, name, 0, &stat) == 0, "document size");
    QByteArray xml(stat.size, Qt::Uninitialized);
    auto* part = zip_fopen(zip, name, 0);
    expect(part && zip_fread(part, xml.data(), stat.size) == xml.size(),
           "read document");
    zip_fclose(part);
    zip_discard(zip);
    QXmlStreamReader reader(xml);
    while (!reader.atEnd()) {
      reader.readNext();
      if (!reader.isStartElement() || reader.name() != u"pgSz") continue;
      const auto attrs = reader.attributes();
      expect(qAbs(attrs.value("w:w").toInt() - expected.width() * 20) <= 20 &&
                 qAbs(attrs.value("w:h").toInt() - expected.height() * 20) <= 20 &&
                 (attrs.value("w:orient") == u"landscape") ==
                     (expected.width() > expected.height()),
             "page dimensions and orientation");
      return;
    }
    qFatal("Missing w:pgSz");
  });
  bool ok = true;
  QDir samples(d.filePath("../../docs/1.0.9"));
  auto word = ImportWord(samples.filePath("word.docx"));
  expect(
      word.markdown == "Before  After\n\nText  visible\n\nLast paragraph\n" &&
          word.issues.size() == 5,
      "Word revisions, OMML, field, header and footnote");
  auto writer = ImportWord(samples.filePath("writer.docx"));
  expect(
      writer.markdown ==
          Text::Parse(QString::fromUtf8(bytes(d.filePath("basic.expected.md"))))
              .body,
      "Writer heading, inline styles and table");
  for (auto item :
       QJsonDocument::fromJson(bytes(d.filePath("manifest.json"))).array()) {
    auto obj = item.toObject();
    auto name = obj["name"].toString();
    auto result = ImportWord(d.filePath(name + ".docx"));
    QStringList codes;
    for (auto& i : result.issues) codes << i.code;
    auto expected =
        obj["status"] == "empty"
            ? QByteArray()
            : bytes(d.filePath(name + ".expected.md")).replace("\r\n", "\n");
    if (!result.error.isEmpty() || result.markdown.toUtf8() != expected ||
        QJsonArray::fromStringList(codes) != obj["codes"].toArray() ||
        (name == "image" && result.images.value("image.assets/image-001.png") !=
                                bytes(d.filePath("diagram.png")))) {
      qWarning() << name << result.error << result.markdown << codes;
      ok = false;
    }
  }
  for (QString name : {"basic.expected", "export"}) {
    auto path = d.filePath(name + ".md");
    Input in{QString::fromUtf8(bytes(path)), path, {}, {}};
    in.mermaid = true;
    auto result = ExportWord(in);
    QString file = name + ".docx";
    for (auto& issue : result.issues)
      qInfo() << issue.code << issue.location << issue.reason;
    if (!result.error.isEmpty() || result.archive.isEmpty() ||
        !AtomicWrite(file, result.archive).isEmpty()) {
      qWarning() << result.error;
      ok = false;
      continue;
    }
    auto again = ImportWord(file);
    if (name == "export") {
      expect(again.links == QStringList{"https://example.org/"} &&
                 again.markdown.contains("- Первый\n- Второй") &&
                 again.markdown.contains("Warning") && again.pictures >= 2,
             "editable export structure");
      auto fallback = in;
      fallback.mermaid = false;
      auto plain = ExportWord(fallback);
      expect(
          plain.error.isEmpty() && plain.pictures == 2 &&
              std::any_of(plain.issues.begin(), plain.issues.end(),
                          [](auto& issue) { return issue.code == "E-SOURCE"; }),
          "disabled Mermaid keeps source");
    }
    if (!again.error.isEmpty() || again.tables != 1 || again.headings != 1 ||
        (name == "basic.expected" &&
         again.markdown != Text::Parse(in.source).body)) {
      qWarning() << again.error << again.markdown;
      ok = false;
    }
  }
  QTemporaryDir temp;
  expect(temp.isValid(), "temporary directory");
  auto target = temp.filePath("previous.docx");
  expect(AtomicWrite(target, "existing").isEmpty(), "existing output");
  auto data = bytes("export.docx");
  expect(
      WriteWordCopy(target, data, [](int) { return false; }) == "Cancelled" &&
          bytes(target) == "existing",
      "cancel before replacement");
#ifdef Q_OS_LINUX
  rlimit previous{};
  expect(getrlimit(RLIMIT_FSIZE, &previous) == 0, "read size limit");
  auto limited = previous;
  limited.rlim_cur = 256;
  auto handler = std::signal(SIGXFSZ, SIG_IGN);
  expect(setrlimit(RLIMIT_FSIZE, &limited) == 0, "set size limit");
  auto failure = WriteWordCopy(target, data, [](int) { return true; });
  expect(setrlimit(RLIMIT_FSIZE, &previous) == 0, "restore size limit");
  std::signal(SIGXFSZ, handler);
  expect(!failure.isEmpty() && bytes(target) == "existing",
         "short write preserves destination");
#endif
  auto path = d.filePath("image.docx");
  auto plan = docx::Import(path);
  Session s;
  s.Import(path, plan.markdown, plan.images);
  expect(s.Backup(temp.path()).isEmpty(), "recovery");
  Session restored;
  expect(restored.Restore(s.recovery).isEmpty() &&
             restored.assets == s.assets && restored.Dirty(),
         "restore images");
  auto saved = temp.filePath("image.md");
  auto folder = temp.filePath("image.assets");
  expect(QDir().mkdir(folder), "assets folder");
  auto original = folder + "/image-001.png";
  expect(AtomicWrite(original, "other").isEmpty(), "collision");
  expect(
      s.Save(saved, false).isEmpty() && bytes(original) == "other" &&
          bytes(saved).contains("image-002.png") &&
          bytes(folder + "/image-002.png") == bytes(d.filePath("diagram.png")),
      "collision-safe resources");
  auto second = temp.filePath("copy.md");
  expect(s.Save(second, false).isEmpty() &&
             bytes(second).contains("copy.assets/image-001.png"),
         "save as");
  Session reopened;
  expect(reopened.Load(second).isEmpty() &&
             reopened.Save(temp.filePath("third.md"), false).isEmpty() &&
             bytes(temp.filePath("third.assets/image-001.png")) ==
                 bytes(d.filePath("diagram.png")),
         "save as after reopening");
  auto failed = temp.filePath("bad.md");
  expect(QDir().mkdir(failed) && !s.Save(failed, false).isEmpty() &&
             !QDir(temp.filePath("bad.assets")).exists() && s.path == second,
         "rollback");
  auto modify = [&](QByteArray name, QByteArray data) {
    auto file = temp.filePath("altered.docx");
    expect(AtomicWrite(file, bytes("basic.expected.docx")).isEmpty(), "copy");
    auto zip = zip_open(QFile::encodeName(file), 0, nullptr);
    expect(zip, "zip");
    auto source = zip_source_buffer(zip, data.constData(), data.size(), 0);
    expect(source &&
               zip_file_add(zip, name.constData(), source, ZIP_FL_OVERWRITE) >=
                   0 &&
               zip_close(zip) == 0,
           "alter test package");
    return ImportWord(file);
  };
  QByteArray prefix =
      "<w:document "
      "xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/"
      "main\"><w:body>";
  QByteArray suffix = "</w:body></w:document>";
  auto malicious = [&](QByteArray name, QByteArray data) {
    auto r = modify(name, data);
    expect(!r.error.isEmpty() && r.markdown.isEmpty() && r.images.isEmpty(),
           "invalid input rejected");
  };
  malicious("word/document.xml", prefix);
  malicious("word/document.xml", "<!DOCTYPE w:document>" + prefix + suffix);
  malicious("word/document.xml", prefix + QByteArray("<w:p>").repeated(127) +
                                     QByteArray("</w:p>").repeated(127) +
                                     suffix);
  malicious("word/document.xml",
            prefix +
                "<w:p><w:r><w:fldChar w:fldCharType=\"begin\"/></w:r></w:p>" +
                suffix);
  malicious("../outside", "x");
  malicious("word/./document.xml", prefix + suffix);
  malicious("word/vbaProject.bin", "x");
  auto inlineText = modify(
      "word/document.xml",
      prefix +
          R"(<w:p><w:r><w:t>A</w:t><w:br/><w:t>B</w:t></w:r></w:p><w:p><w:r><w:br w:type="page"/></w:r></w:p><w:p><w:r><w:t>$x$ &lt;!-- pagebreak --&gt;</w:t></w:r></w:p>)" +
          suffix);
  expect(
      inlineText.error.isEmpty() && inlineText.breaks == 1 &&
          inlineText.markdown.startsWith("A  \nB\n\n<!-- pagebreak -->\n\n") &&
          FormulaRanges(inlineText.markdown).empty(),
      "literal math and explicit breaks");
  Input mixed{
      "3. outer\n   - inner\n4. next\n\n> "
      "quote\n\n[mail](mailto:test@example.org)\n\n<!-- pagebreak -->\n\nend",
      {},
      {},
      {}};
  auto exchange = ExportWord(mixed);
  auto mixedPath = temp.filePath("mixed.docx");
  expect(exchange.error.isEmpty() &&
             AtomicWrite(mixedPath, exchange.archive).isEmpty(),
         "mixed export");
  auto imported = ImportWord(mixedPath);
  expect(imported.markdown == mixed.source + "\n",
         "nested lists, link, quote and page break");
  auto partial = modify(
      "word/document.xml",
      prefix +
          R"(<w:p><w:r><w:t>Before</w:t></w:r><w:ins><w:r><w:t>secret</w:t></w:r></w:ins><w:r><w:fldChar w:fldCharType="begin"/><w:instrText>ignored</w:instrText><w:fldChar w:fldCharType="separate"/><w:t>cached</w:t><w:fldChar w:fldCharType="end"/><w:t>After</w:t></w:r></w:p>)" +
          suffix);
  expect(partial.markdown == "BeforeAfter\n" && partial.issues.size() == 2,
         "field and revision boundaries");
  expect(!docx::Import(path, std::make_shared<std::atomic_bool>(true))
              .error.isEmpty(),
         "cancel");
  return !ok;
}
