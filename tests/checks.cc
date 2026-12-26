#include <texrender/render.h>

#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPainter>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBlock>
#include <QThread>

#include "format.h"
#include "markdown.h"

namespace {
QByteArray Read(QString file) {
  QFile f(file);
  if (!f.open(QIODevice::ReadOnly)) qFatal("cannot read %s", qPrintable(file));
  return f.readAll();
}
void Check(bool ok, QString name) {
  if (!ok) {
    qCritical() << "FAIL" << name;
    std::exit(1);
  }
  qInfo() << "PASS" << name;
}
void AlertChecks(QDir dir) {
  auto cases =
      QJsonDocument::fromJson(Read(dir.filePath("manifest.json")))["cases"]
          .toArray();
  Check(cases.size() == 35, "alert fixtures");
  for (QJsonValue item : cases) {
    auto name = item["file"].toString();
    Session session;
    Check(session.Load(dir.filePath(name)).isEmpty(), name + " load");
    auto source = session.text.body;
    const auto expected = item["alerts"].toArray();
    auto alerts = MarkdownAlerts(source);
    Check(alerts.size() == expected.size(), name);
    Input input;
    input.source = source;
    input.export_html = true;
    auto out = Render(input);
    Check(out.alerts.size() == alerts.size() &&
              out.html.count("<div class=\"markdown-alert ") == alerts.size() &&
              out.html.count("<p class=\"markdown-alert-title\">") ==
                  alerts.size() &&
              !out.html.contains("<p></p>"),
          name + " HTML");
    if (name == "note.md")
      Check(out.html.contains("См. <strong>раздел 2</strong>."), name);
    if (name == "body.md")
      Check(out.html.contains("<table>") && out.html.contains("<ul>") &&
                out.formulas.size() == 1 && DocumentOutline(source).size() == 1,
            "alert children");
    if (name == "diagram.md") {
      input.export_html = false;
      auto plain = Render(input);
      Check(plain.codeBlocks.size() == 2 && plain.codeBlocks.last().colored,
            "quoted listings without Mermaid");
      input.mermaid = true;
      auto pending = Render(input);
      Check(
          pending.pendingDiagrams.size() == 1 &&
              pending.pendingDiagrams.first().startsWith("flowchart LR\n    A"),
          "unquoted Mermaid literal");
      auto literal = pending.pendingDiagrams.first();
      Diagram bad;
      bad.error = "fixture";
      bad.offset = literal.indexOf("Output");
      input.diagrams.insert(literal, bad);
      auto failure = Render(input);
      Check(failure.diagramIssues.size() == 1 &&
                failure.diagramIssues.first().source.a ==
                    source.indexOf("Output"),
            "Mermaid source offset");
    }
    if (name == "repeated.md")
      Check(out.html.count("[!TIP]") == 1 && !out.html.contains("[!NOTE]"),
            "keep second marker");
    if (name == "mixed-eol.md" || name == "diagram.md") {
      auto snap = session.Snapshot();
      snap.text = Text::Parse("#    Heading\r\n\r\n" +
                              QString::fromUtf8(snap.text.Encode(false)));
      auto formatted = FormatMarkdown(snap);
      Check(formatted.candidate.text.Encode(false) ==
                    "# Heading\r\n\r\n" + session.text.Encode(false) &&
                FormatMarkdown(formatted.candidate).edits.isEmpty(),
            name + " format preservation");
    }
    if (name == "lazy.md" || name == "spelling.md" || name == "mixed-eol.md")
      for (const auto& span : out.spans)
        if (span.kind == "text") {
          Check(span.direct, name + " direct");
        }
    for (int i = 0; i < alerts.size(); ++i) {
      const auto& a = alerts[i];
      Check(out.ToSource(out.ToView(a.token.a)) == a.token.a &&
                !out.Editable({out.ToView(a.token.a), out.ToView(a.token.a)}),
            name + " title");
      auto line = [&](int pos) {
        return 1 + QStringView(source).left(pos).count('\n');
      };
      Check(AlertTitle(a.kind).toUpper() == expected[i]["kind"].toString() &&
                line(a.source.a) == expected[i]["line"].toInt() &&
                line(a.source.b) == expected[i]["end"].toInt(),
            name + " source");
    }
  }
  Input ref;
  ref.source = "> [!NOTE]\n> [text][id]\n\n[id]: https://example.org";
  Check(Render(ref).html.contains("href=\"https://example.org\""),
        "external definition");
  ref.source = "> [!NOTE]\n> A 🌿 phrase  \nследующая строка";
  auto mapped = Render(ref);
  for (auto& span : mapped.spans) {
    if (span.kind != "text") continue;
    Check(span.direct, "UTF-16 body span");
    for (int p = span.source.a; p <= span.source.b; ++p)
      if (mapped.ToSource(mapped.ToView(p)) != p) qFatal("alert offset %d", p);
  }
  for (QString invalid :
       {">\t[!TIP]", ">     [!TIP]", "    > [!NOTE]", "> [!NОTE]"})
    Check(MarkdownAlerts(invalid).isEmpty(), "ambiguous marker");
  Session s;
  s.text = Text::Parse("One\r\nTwo\n\nThree");
  s.pos = {int(s.text.body.size()), 0};
  Check(ChangeAlert(s, AlertKind::Tip) &&
            s.text.Encode(false) == "> [!TIP]\r\n> One\r\n> Two\n>\n> Three",
        "multiple paragraphs with mixed separators");
  s.Undo();
  s.pos = {1, 2};
  Check(!ChangeAlert(s, AlertKind::Tip) && !s.Dirty(), "partial paragraph");
  for (QString unsafe : {"> [!NOTE]\n> [!TIP]\n> text", "> [!NOTE]\nlazy"}) {
    Session quote;
    quote.text = Text::Parse(unsafe);
    Check(!ChangeAlert(quote, AlertKind::None) && !quote.CanUndo(),
          "unsafe demotion");
  }
}
#ifdef MARKPAD_MERMAN
void DiagramChecks(QDir dir) {
  Check(MermanStatus().contains("0.13.1"), "native SDK: " + MermanStatus());
  auto cases =
      QJsonDocument::fromJson(Read(dir.filePath("cases.json"))).array();
  Check(cases.size() == 12, "diagram documents");
  for (auto value : cases) {
    auto item = value.toObject();
    auto name = item["file"].toString();
    Input input;
    input.source =
        Text::Parse(QString::fromUtf8(Read(dir.filePath(name)))).body;
    input.mermaid = true;
    input.style.highlights.enabled = false;
    input.export_html = true;
    auto output = RenderOutput(input);
    QStringList expected, actual;
    for (auto kind : item["expected"].toArray()) expected << kind.toString();
    for (const auto& span : output.spans) {
      if (span.kind == "diagram") actual << "diagram";
      if (span.kind == "code_block") {
        bool bad = false;
        for (const auto& issue : output.diagramIssues)
          if (!issue.suggestion &&
              input.source.indexOf('\n', issue.source.a) + 1 == span.source.a)
            bad = true;
        actual << (bad ? "error" : "code");
      }
    }
    if (actual != expected) {
      qWarning() << name << expected << actual;
      for (const auto& issue : output.diagramIssues)
        qWarning() << issue.message;
    }
    Check(output.error.isEmpty() && output.pendingDiagrams.isEmpty() &&
              actual == expected &&
              output.html.count("alt=\"Mermaid diagram\"") ==
                  expected.count("diagram"),
          name + " real Merman");
    input.mermaid = false;
    Check(RenderOutput(input).codeBlocks.size() == expected.size(),
          name + " disabled");
  }
  auto missing =
      BuildDiagrams({"flowchart TD\nA-->B"}, false, {}, dir.filePath("absent"));
  Check(missing.cbegin()->unavailable, "missing SDK fallback");
  auto tooLarge = BuildDiagrams({QString(262145, 'a')}, false);
  Check(!tooLarge.cbegin()->error.isEmpty(), "Mermaid size limit");
  Input bad;
  bad.mermaid = true;
  bad.source = "> ```mermaid\n> flowchart TD\n> A[яя]\n> 🦊[bad\n> ```\n";
  auto issues = RenderOutput(bad).diagramIssues;
  Check(issues.size() == 1 &&
            bad.source.mid(issues.first().source.a,
                           issues.first().source.b - issues.first().source.a) ==
                "🦊",
        "UTF-8 byte offset in quoted Mermaid");
  for (auto test : {"abi", "exit", "size", "timeout"}) {
    qputenv("MARKPAD_FAKE_SDK", test);
    auto fault = BuildDiagrams({"flowchart TD\nA-->B\n"}, false, {},
                               QCoreApplication::applicationFilePath());
    qunsetenv("MARKPAD_FAKE_SDK");
    Check(!fault.cbegin()->error.isEmpty(), QString("renderer fault: ") + test);
  }
  Check(
      !BuildDiagrams({"flowchart TD\nA-->B\n"}, false).cbegin()->image.isNull(),
      "next renderer job recovers");
}
#endif
void InlineChecks(QDir dir) {
  const auto cases =
      QJsonDocument::fromJson(Read(dir.filePath("inline.json"))).array();
  listing::Config config;
  config.enabled = false;
  int count = 0;
  for (QJsonValue item : cases) {
    auto text = item["markdown"].toString();
    auto result = AnalyzeSource(text, config);
    int last = 0;
    for (const auto& run : std::as_const(result.runs)) {
      Check(run.begin >= last && run.begin < run.end && run.end <= text.size(),
            item["id"].toString() + " ordered source runs");
      last = run.end;
    }
    for (QJsonValue probe : item["checks"].toArray()) {
      const auto flags = probe["flags"].toArray();
      for (int p = probe["begin"].toInt(); p < probe["end"].toInt(); ++p) {
        SourceRun style{};
        for (auto run : std::as_const(result.runs))
          if (p >= run.begin && p < run.end) style = run;
        if (style.bold != flags.contains("b") ||
            style.italic != flags.contains("i") ||
            style.link != flags.contains("link") ||
            style.url != flags.contains("url"))
          qFatal("Wrong inline properties: %s at %d",
                 qPrintable(item["id"].toString()), p);
      }
      ++count;
    }
  }
  Check(cases.size() == 25 && count == 48, "all inline fixtures");
  auto nested = AnalyzeSource("***one*** **two *three***", config).runs;
  Check(nested.size() == 3 && nested[0].begin == 3 && nested[0].end == 6 &&
            nested[1].begin == 12 && nested[1].end == 16 &&
            nested[2].begin == 17 && nested[2].end == 22,
        "nested markers remain unstyled");
  Check(AnalyzeSource("**a $x*y*z$ b**", config).runs.size() == 2,
        "math splits emphasized prose");
  const QString repeated =
      "`a@b.org` ![a@b.org](a@b.org) <i title=\"a@b.org\"> "
      "a@b.org, a@b.org. https://x.org https://x.org.";
  auto links = AnalyzeSource(repeated, config).runs;
  Check(links.size() == 4 && links.first().begin == repeated.indexOf("a@b.org,"),
        "skip code, image and HTML before email autolinks");
  for (int i = 0; i < links.size(); ++i) {
    const auto run = links[i];
    Check(run.link && (i == 0 || run.begin > links[i - 1].end) &&
              repeated.mid(run.begin, run.end - run.begin) ==
                  (i < 2 ? "a@b.org" : "https://x.org"),
          "ordered autolinks exclude punctuation");
  }
  const QString multiline = "[one\n  two](<docs/a b> \"title\")";
  auto parts = AnalyzeSource(multiline, config).runs;
  Check(parts.size() == 3 && parts[0].link && parts[1].link && parts[2].url &&
            parts[1].begin == multiline.indexOf("two") &&
            multiline.mid(parts[2].begin, parts[2].end - parts[2].begin) ==
                "docs/a b",
        "multiline label and angle destination");
  const QString quoted = "> *one\n>   two\nthree*";
  auto quote = AnalyzeSource(quoted, config).runs;
  Check(quote.size() == 3 && quote[1].begin == quoted.indexOf("two") &&
            quote[2].begin == quoted.indexOf("three") &&
            quote[2].end == quoted.size() - 1,
        "variable quote prefixes and lazy continuation");
  const QString definition = "[ref]: https://example.org\n[ref]";
  auto resolved = AnalyzeSource(definition, config).runs;
  Check(resolved.size() == 1 && resolved.first().link &&
            resolved.first().begin == definition.lastIndexOf("ref"),
        "definition sharing a paragraph with its shortcut");
  Check(AnalyzeSource("```mermaid\n**x** [x](#y)\n```\n\n"
                      "<div title=\"**x** [link](#x)\">\n</div>",
                      config).runs.isEmpty(),
        "Mermaid and HTML protected with lexing disabled");
  for (bool mono : {false, true}) {
    Input input;
    input.source = "[**bold** *italic*](https://example.org) "
                   "[local](docs/a.md) [bad](javascript:bad)";
    input.paper = true;
    input.style.highlights.mono = mono;
    auto model = Render(input);
    auto bold = model.doc->find("bold").charFormat();
    auto italic = model.doc->find("italic").charFormat();
    Check(bold.fontWeight() == QFont::Bold && italic.fontItalic() &&
              bold.fontUnderline() && italic.fontUnderline() &&
              (!mono || bold.foreground().color() == Qt::black) &&
              !model.doc->find("local").charFormat().fontUnderline() &&
              !model.doc->find("bad").charFormat().fontUnderline() &&
              !model.html.contains("javascript:") &&
              !model.html.contains("docs/a.md"),
          "formatted links retain URL policy and print styles");
  }
}

void TableChecks(QDir dir) {
  const auto cases =
      QJsonDocument::fromJson(Read(dir.filePath("tables.json"))).array();
  Check(cases.size() == 19, "R4 fixtures");
  QTemporaryDir temp;
  QDir results(qEnvironmentVariable("MARKPAD_TABLE_RESULTS", temp.path()));
  Check(temp.isValid() && results.mkpath("."), "R4 output folder");
  for (auto value : cases) {
    const auto item = value.toObject();
    const auto id = item["id"].toString();
    const auto base = dir.filePath("tables/" + id);
    Session s;
    Check(s.Load(base + ".in.md").isEmpty(), id);
    s.pos = {int(s.text.body.size()), 0};
    const FormatRules rules{false, false, false, item["r4"].toBool()};
    const auto plan = FormatMarkdown(s.Snapshot(), rules);
    const auto output = results.filePath(id + ".out.md");
    Check(plan.reason.isEmpty() &&
              !plan.edits.isEmpty() == item["change"].toBool() &&
              s.Commit(plan.candidate, output, s.bom).isEmpty() &&
              Read(output) == Read(base + ".out.md") &&
              s.pos.a == s.text.body.size() && s.pos.b == 0 &&
              FormatMarkdown(s.Snapshot(), rules).edits.isEmpty(),
          id + " R4 bytes and idempotence: " + plan.reason);
    if (item["change"].toBool()) {
      s.Undo();
      Check(!s.CanUndo() && s.text.Encode(s.bom) == Read(base + ".in.md") &&
                s.pos.a == s.text.body.size() && s.pos.b == 0,
            id + " R4 undo");
    }
  }
}

void FormattingChecks(QDir dir) {
  Check(formatting::Analyze("- first\n- second").semantic !=
            formatting::Analyze("- first\n\n- second").semantic,
        "list tightness guard");
  Check(formatting::Analyze("|a|b|\n|:-|-:|").semantic !=
            formatting::Analyze("|a|b|\n|-:|-:|").semantic,
        "table alignment guard");
  auto cases =
      QJsonDocument::fromJson(Read(dir.filePath("cases.json"))).array();
  Check(cases.size() == 22, "formatting fixtures");
  QTemporaryDir temp;
  for (auto value : cases) {
    auto item = value.toObject();
    auto name = item["input"].toString();
    auto file = dir.filePath(name);
    Session s;
    Check(s.Load(file).isEmpty(), name);
    auto expected = Read(dir.filePath(item["expected"].toString()));
    s.pos = {int(s.text.body.size()), 0};
    auto plan = FormatMarkdown(s.Snapshot());
    Check(plan.candidate.text.Encode(s.bom) == expected,
          name + " bytes " + plan.reason);
    Check(
        s.Commit(plan.candidate, temp.path() + "/missing/file", s.bom).size() >
                0 &&
            !s.Dirty() && !s.CanUndo(),
        name + " failed save");
    auto copy = temp.filePath(name);
    Check(s.Commit(plan.candidate, copy, s.bom).isEmpty() &&
              Read(copy) == expected && !s.Dirty() &&
              s.CanUndo() == item["changed"].toBool() &&
              s.pos.a == s.text.body.size() && s.pos.b == 0 &&
              FormatMarkdown(s.Snapshot()).edits.isEmpty(),
          name + " history and idempotence");
    if (s.CanUndo()) {
      Check(!s.Commit(plan.candidate).isEmpty(), name + " stale");
      s.Undo();
      Check(s.Dirty() && !s.CanUndo() && s.text.Encode(s.bom) == Read(file),
            name + " undo");
      s.Undo(true);
      Check(!s.Dirty() && s.text.Encode(s.bom) == expected, name + " redo");
    }
  }
  int i = 0;
  for (QString text : {"#   x", "# a\nb", "a\n\n\nb", "|a|b|\n|-|-|"}) {
    Session s;
    s.text = Text::Parse(text);
    FormatRules rules{true, true, true, true};
    rules[i++] = false;
    Check(!FormatMarkdown(s.Snapshot()).edits.isEmpty() &&
              FormatMarkdown(s.Snapshot(), rules).edits.isEmpty(),
          "individual formatting switch");
  }
}
void MermaidChecks(QDir dir) {
  using namespace listing;
  auto cases =
      QJsonDocument::fromJson(Read(dir.filePath("cases.json"))).array();
  Check(cases.size() == 14, "Mermaid fixtures");
  Input input;
  auto& config = input.style.highlights;
  for (bool enabled : {true, false}) {
    config.enabled = enabled;
    if (!enabled) config.aliases.clear();
    for (const auto& value : cases) {
      auto item = value.toObject();
      auto name = item["file"].toString();
      input.source =
          Text::Parse(QString::fromUtf8(Read(dir.filePath(name)))).body;
      QList<Formula> formulas;
      auto fences = CodeFences(input.source, config, formulas);
      if (item["kind"].isNull()) {
        Check(fences.isEmpty(), name);
        continue;
      }
      Check(fences.size() == 1 && formulas.isEmpty(), name);
      const auto& f = fences.first();
      bool eligible = item["eligible"].toBool();
      Check(
          (Classify(f) == FenceKind::Mermaid) == (item["kind"] == "mermaid") &&
              f.language == item["language"].toString() &&
              f.closed == item["closed"].toBool() &&
              f.literal == item["literal"].toString() &&
              EligibleForDiagram(f) == eligible &&
              ChoosePresentation(f, false) == Presentation::Listing &&
              (ChoosePresentation(f, true) == Presentation::Diagram) ==
                  eligible,
          name + " classification");
      Check(f.lines.size() == f.literal.count('\n') &&
                QString("`~").contains(input.source.at(f.opening.a)) &&
                (!f.closed || (f.closing.a > f.opening.b &&
                               input.source.at(f.closing.a) ==
                                   input.source.at(f.opening.a))),
            name + " fences");
      for (auto line : f.lines)
        Check(input.source.mid(line.source, line.length) ==
                  f.literal.mid(line.literal, line.length),
              name + " source map");
      auto rendered = Render(input);
      Check(rendered.codeBlocks.size() == 1 &&
                rendered.codeBlocks.first().kind == Classify(f) &&
                rendered.codeBlocks.first().presentation ==
                    Presentation::Listing &&
                MarkdownDiagnostics("# Title\n\n" + input.source).size() ==
                    int(!f.closed),
            name + " literal listing");
    }
  }
  Session s;
  s.Edit({}, "- ```cpp\n  A\n  ```", {});
  auto check = [&](FenceKind kind, bool closed) {
    QList<Formula> formulas;
    auto fences = CodeFences(s.text.body, config, formulas);
    Check(
        fences.size() == 1 && Classify(fences.first()) == kind &&
            fences.first().closed == closed &&
            fences.first().literal == "A\n" &&
            fences.first().lines.first().source == s.text.body.lastIndexOf('A'),
        "list fence after edit");
  };
  check(FenceKind::Code, true);
  s.Edit({5, 8}, "MeRmAiD", {});
  check(FenceKind::Mermaid, true);
  int end = s.text.body.size();
  s.Edit({end - 5, end}, {}, {});
  check(FenceKind::Mermaid, false);
  s.Undo();
  check(FenceKind::Mermaid, true);
  s.Undo();
  check(FenceKind::Code, true);
  s.Undo(true);
  check(FenceKind::Mermaid, true);
}
void ListingChecks(QDir fixtures) {
  using namespace listing;
  QTemporaryDir profile;
  Check(profile.isValid(), "highlight profile");
  qputenv("MARKPAD_PROFILE", profile.path().toUtf8());
  Config config;
  Check(config.aliases.value("c++") == "cpp" &&
            config.Colors(true, false)[Keyword] == QColor("#46236C"),
        "embedded defaults");
  config.Reload();
  Check(config.error.isEmpty() && config.styles.contains("ink") &&
            config.styles.contains("classic"),
        "external profiles: " + config.error);
  for (QString id : {"netbeans", "visual-studio"}) {
    config.id = id;
    const auto theme = config.styles.value(id);
    Check(theme.name == (id == "netbeans" ? "NetBeans" : "Visual Studio") &&
              config.Colors(false, false) == theme.light &&
              config.Colors(false, true) == theme.dark &&
              config.Colors(true, true) == theme.paper,
          id + " installed palettes");
    config.mono = true;
    for (auto color : config.Colors(true, false))
      Check(color == Qt::black, id + " monochrome output");
    config.mono = false;
  }
  config.id = "classic";
  QList<Formula> formulas;
  const auto cases =
      QJsonDocument::fromJson(Read(fixtures.filePath("cases.json"))).array();
  auto probe = [&](QString label, QString text, QString fragment, Role role) {
    auto blocks =
        CodeFences("```" + label + "\n" + text + "\n```\n", config, formulas);
    const auto& block = blocks.first();
    bool found = false;
    for (auto t : block.tokens)
      if (t.role == role &&
          block.literal.mid(t.start, t.end - t.start).trimmed() == fragment)
        found = true;
    Check(found, label + ": " + fragment);
  };
  const QString yaml =
      "build-job: &job\n  enabled: true # flag\n  url: https://host/#ref\n  "
      "text: |\n    # literal\n  count: -42";
  probe("YML", yaml, "build-job", Type);
  probe("yaml", yaml, "&job", Directive);
  probe("yaml", yaml, "true", Keyword);
  probe("yaml", yaml, "# flag", Comment);
  probe("yaml", yaml, "https://host/#ref", String);
  probe("yaml", yaml, "|\n    # literal", String);
  probe("yml", yaml, "-42", Number);
  const QString xml =
      "<?xml version=\"1.0\"?>\n<ns:item data-id='42'>It's &amp; "
      "<![CDATA[<x>]]><!-- ok --></ns:item>";
  probe("xml", xml, "ns:item", Keyword);
  probe("xml", xml, "data-id", Type);
  probe("xml", xml, "'42'", String);
  probe("xml", xml, "&amp;", Directive);
  probe("xml", xml, "<![CDATA[<x>]]>", String);
  probe("xml", xml, "<!-- ok -->", Comment);
  const QString html =
      "<!DOCTYPE html>\n<!-- form --><INPUT type=\"text\" disabled>"
      "<p class='note'>A &amp; B</p>";
  probe("HTML", html, "INPUT", Keyword);
  probe("htm", html, "disabled", Type);
  probe("html", html, "\"text\"", String);
  probe("html", html, "'note'", String);
  probe("html", html, "<!-- form -->", Comment);
  probe("html", html, "<!DOCTYPE html>", Directive);
  probe("html", html, "&amp;", Directive);
  probe("JSON", R"({"x":-1.2e+5})", "-1.2e+5", Number);
  probe("json", "[true,false,null]", "null", Keyword);
  probe("json", "[01]", "01", Plain);
  Check(cases.size() == 18, "all listing fixtures");
  for (const auto& value : cases) {
    const auto item = value.toObject();
    auto name = item["file"].toString();
    auto source =
        Text::Parse(QString::fromUtf8(Read(fixtures.filePath(name)))).body;
    const auto fences = CodeFences(source, config, formulas);
    for (QString id : {"netbeans", "visual-studio"}) {
      config.id = id;
      const auto styled = CodeFences(source, config, formulas);
      Check(styled.size() == fences.size(), name + " fence count");
      for (int i = 0; i < fences.size(); ++i)
        Check(styled[i].tokens == fences[i].tokens, name + " tokens " + id);
    }
    config.id = "classic";
    Check(!fences.empty() && fences.first().lexer == item["lexer"].toString(),
          name);
    QList<QString> roles(source.size());
    for (const auto& f : fences) {
      int last = 0;
      for (auto t : f.tokens) {
        if (t.start != last || t.end <= t.start || t.end > f.literal.size() ||
            f.literal[t.start].isLowSurrogate())
          qFatal("invalid UTF-16 range");
        last = t.end;
        for (auto l : f.lines)
          for (int i = qMax(l.literal, t.start);
               i < qMin(l.literal + l.length, t.end); ++i)
            roles[l.source + i - l.literal] = names[t.role];
      }
      Check(last == f.literal.size(), name + " complete coverage");
    }
    for (auto entry : item["probes"].toArray()) {
      const auto probe = entry.toObject();
      int pos = 0;
      for (int i = 1; i < probe["line"].toInt(); ++i)
        pos = source.indexOf('\n', pos) + 1;
      auto fragment = probe["fragment"].toString();
      int start = source.indexOf(fragment, pos);
      Check(start >= pos && !source.mid(pos, start - pos).contains('\n') &&
                std::all_of(roles.cbegin() + start,
                            roles.cbegin() + start + fragment.size(),
                            [&](const QString& r) {
                              return r == probe["role"].toString();
                            }),
            name + ": " + fragment);
    }
  }
  config.enabled = false;
  auto map =
      CodeFences("> ```cpp\n> \tint x;\n>\n> ```\n\n~~~py\n", config, formulas);
  Check(map.size() == 2 && map[0].closed && !map[1].closed &&
            map[0].lines.size() == 2 && map[0].tokens.isEmpty(),
        "independent map, tab and blank line");
  config.enabled = true;
  auto broken = config;
  broken.aliases["missing"] = "unavailable";
  const auto isolated = CodeFences(
      "```missing\nreturn;\n```\n```cpp\nreturn;\n```", broken, formulas);
  Check(isolated.size() == 2 && !isolated[0].error.isEmpty() &&
            isolated[0].tokens.first().role == Plain &&
            isolated[1].tokens.first().role == Keyword,
        "lexer failure is limited to one block");
  const auto root = Config::Folder();
  auto write = [&](QString path, QByteArray data) {
    QFile f(root + path);
    if (!QDir().mkpath(QFileInfo(f).absolutePath()) ||
        !f.open(QFile::WriteOnly) || f.write(data) != data.size())
      qFatal("test file");
  };
  const QString style = "/styles/custom.json";
  auto data = Read(":/modules/highlights/styles/classic.json");
  data.replace("classic", "course").replace("#46236C", "#702020");
  write(style, data);
  config.id = "course";
  config.Reload();
  Check(config.id == "course" &&
            config.Colors(true, false)[Keyword] == QColor("#702020") &&
            config.Colors(false, true)[Keyword] == QColor("#DCB6FF"),
        "print override");
  auto snapshot = config;
  write(style, data.replace("#702020", "invalid"));
  config.Reload();
  Check(config.error.contains("custom.json") &&
            config.Colors(true, false)[Keyword] == QColor("#702020"),
        "last good style");
  QFile::remove(root + style);
  config.Reload();
  Check(config.id == "classic" && !config.error.isEmpty() &&
            snapshot.id == "course",
        "deleted style and immutable snapshot");
  Input paper;
  paper.paper = true;
  paper.source = "```cpp\nreturn 42;\n```";
  paper.style.highlights = snapshot;
  auto colored = Render(paper);
  auto firstInk = [](const Rendered& result) {
    const auto formats = result.doc->begin().layout()->formats();
    return formats.isEmpty() ? QColor()
                             : formats.first().format.foreground().color();
  };
  Check(firstInk(colored) == QColor("#702020") && colored.spans.size() == 1 &&
            colored.spans.first().fenced && colored.spans.first().direct,
        "paper snapshot and single editing span");
  paper.style.highlights.mono = true;
  Check(firstInk(Render(paper)) == Qt::black, "monochrome paper");
  paper.style.highlights.enabled = false;
  auto disabled = Render(paper);
  Check(!firstInk(disabled).isValid() && disabled.html == colored.html,
        "disabled highlighting and stable HTML");
  QByteArray lang =
      R"({"version":1,"id":"extra","lexer":"cpp","aliases":["example"]})";
  write("/languages/a.json", lang);
  config.Reload();
  Check(config.aliases.value("example") == "cpp", "user alias");
  write("/languages/b.json", QByteArray(lang).replace("extra", "another"));
  config.Reload();
  Check(!config.error.isEmpty() && config.aliases.value("example") == "cpp",
        "retain good alias on conflict");
  Config fresh;
  fresh.Reload();
  Check(!fresh.aliases.contains("example"),
        "reject both conflicting profiles on startup");
  write("/languages/b.json", lang.replace(":1", ":3"));
  fresh.Reload();
  Check(fresh.error.contains("version") && fresh.aliases.contains("example"),
        "unknown version");
  write("/languages/b.json", QByteArray(65537, ' '));
  fresh.Reload();
  Check(fresh.error.contains("64 KiB"), "reject oversized file");
  write("/languages/b.json", QByteArray(1, char(0xff)));
  fresh.Reload();
  Check(fresh.error.contains("UTF-8"), "reject invalid encoding");
  QByteArray pascal = R"json({
    "version":2,"id":"pascal","lexer":"generic","aliases":["pas"],
    "caseSensitive":false,"keywords":["begin"],"types":["Integer"],
    "literals":["nil"],"lineComments":["//"],
    "blockComments":[{"start":"(*","end":"*)"}],
    "strings":[{"start":"'","end":"'","escape":"double"}]
  })json";
  write("/languages/b.json", pascal);
  config.Reload();
  const QString sample =
      "```PAS\nBEGIN integer nil 'it''s // ok' (* x\ny *) // end\n```\n";
  auto tokens = [&](const Config& c) {
    return CodeFences(sample, c, formulas).first().tokens;
  };
  auto initial = tokens(config);
  Check(config.error.isEmpty() && initial.size() == 11 &&
            initial[0].role == Keyword && initial[2].role == Type &&
            initial[4].role == Keyword && initial[6].role == String &&
            initial[8].role == Comment && initial[10].role == Comment,
        "user grammar");
  auto old = config;
  write("/languages/b.json", pascal.replace("begin", "repeat"));
  config.Reload();
  Check(tokens(config).first().role == Identifier && tokens(old) == initial,
        "reload invalidates tokens and preserves worker snapshot");
  write("/languages/b.json", pascal.replace("*)", ""));
  config.Reload();
  Check(
      config.error.contains("end") && tokens(config).first().role == Identifier,
      "invalid delimiter retains last good grammar");
  QFile::remove(Config::Folder() + "/languages/b.json");
  config.Reload();
  Check(config.error.isEmpty() && tokens(config).first().role == Plain,
        "removed grammar falls back to plain text");
}
void HeadingChecks() {
  using D = Diagnostic;
  auto expect = [](QString source, QList<D::Rule> rules) {
    auto issues = MarkdownDiagnostics(source);
    QList<D::Rule> actual;
    for (const auto& d : std::as_const(issues)) {
      actual.append(d.rule);
      const auto severity = d.rule == D::HeadingJump ? D::Suggestion : D::Warning;
      Check(d.severity == severity && !d.message.isEmpty(),
            "heading severity and message");
    }
    Check(actual == rules, "heading sequence: " + source.simplified());
    return issues;
  };
  for (QString clean : {
           "", "   \n\t\n", "<!-- comment -->", "<!-- multi\nline -->\n",
           "[ref]: /url", "\n# Title\n\ntext", "# Title\n## A\n## B\n### C\n## D",
           "# A\n## B\n### C\n#### D\n##### E\n###### F\n## G",
           "Title\n=====\n## Section\n\nNext\n----",
           "[ref]: /url\n<!-- comment -->\n# Title",
           "# Name\n\n```md\n# Code\n```\n\n> #### Quote\n\n## Next",
           "# Name\n\n- # Item\n\n> [!NOTE]\n> ##### Alert\n\n## Next",
           "# Name\n\n$$\n# formula\n$$\n\n<div>\n# HTML\n</div>\n\n## Next"})
    expect(clean, {});
  auto missing = expect("\n[ref]: /url\nText\nmore", {D::MissingH1});
  Check(missing[0].line == 3 && missing[0].column == 1 &&
            missing[0].source.b - missing[0].source.a == 4,
        "missing H1 selects first visible line after definitions");
  expect("## Section\n### Part", {D::MissingH1});
  Check(expect("[ref]: /url\nSection\n---", {D::MissingH1}).first().line == 2,
        "missing H1 skips definitions before a Setext section");
  expect("> # Quoted title\n\nText", {D::MissingH1});
  expect("Intro\n\n# Title\n## Part", {D::MisplacedH1});
  expect("<!-- pagebreak -->\n# Title", {D::MisplacedH1});
  expect("<!-- note --> text\n# Title", {D::MisplacedH1});
  expect("# A\n## B\n# C\n# D", {D::DuplicateH1, D::DuplicateH1});
  expect("# A\n\nText\n\n### B", {D::HeadingJump});
  expect("# A\n## B\n#### C\n##### D\n## E\n#### F",
         {D::HeadingJump, D::HeadingJump});
  expect("## A\n#### B\n# C\n# D",
         {D::HeadingJump, D::MisplacedH1, D::DuplicateH1});
  const QString setext = "<!-- note -->\n\n# 🌿 Название\n\nВторое\n===\n## Далее";
  auto duplicates = expect(setext, {D::DuplicateH1});
  const auto& duplicate = duplicates.first();
  Check(duplicate.line == 5 && duplicate.column == 1 &&
            duplicate.message.contains('3') &&
            setext.mid(duplicate.source.a, duplicate.source.b - duplicate.source.a)
                == "Второе\n===",
        "Setext selection excludes next heading and names original line");
  const QString intro = "Intro\n\n  # Late\n";
  auto late = expect(intro, {D::MisplacedH1});
  Check(late.first().column == 3 && late.first().source.b == intro.size() - 1,
        "ATX selection includes markers but excludes indentation and newline");
}

void DiagnosticChecks(QDir dir) {
  HeadingChecks();
  auto read = [&](QString file) {
    return Text::Parse(QString::fromUtf8(Read(dir.filePath(file)))).body;
  };
  auto source = read("diagnostics.md");
  auto issues = MarkdownDiagnostics(source);
  Check(issues.size() == 4, "four diagnostics in document order");
  auto expect = [&](int i, Diagnostic::Rule rule, QString fragment, int line,
                    int column) {
    const auto& d = issues[i];
    Check(d.rule == rule && !d.message.isEmpty() && d.line == line &&
              d.column == column && d.source.a == source.indexOf(fragment) &&
              d.source.b == d.source.a + fragment.size() &&
              d.severity == (i ? Diagnostic::Warning : Diagnostic::Suggestion),
          "diagnostic range: " + fragment);
  };
  expect(0, Diagnostic::HeadingJump, "### Пример", 3, 1);
  expect(1, Diagnostic::MissingReference, "[описание][missing]", 5, 7);
  expect(2, Diagnostic::ExtraCells, "лишняя ячейка", 9, 15);
  expect(3, Diagnostic::UnclosedFence, "```cpp", 11, 1);
  Check(MarkdownDiagnostics(read("clean.md")).isEmpty(), "fixed document");
  for (QString clean :
       {"## Section\n## Back\n### Subsection",
        "`[x][id]` and $[x][y]$ and \\[x][id] and [prose]",
        "    [text][id]\n    ```", "<!-- [x][id] -->\n\n<div>\n[x][id]\n</div>",
        "[text][A  B] ![alt][a b]\n\n[a b]: /ok", "> ~~~~\n> ~~~\n> ~~~~~\n",
        "a | b\n---|---\nx | y |\nx\n", "a | b\n---|---\n`a\\|b` | c\n",
        "a | b\n---|---\n$a|b$ | c\n", "[one\n\nwhich ends here][missing]",
        "```md\n# Title\n### Example\n[a][b]\na|b\n---|---\nx|y|z\n```"}) {
    Check(MarkdownDiagnostics("# Title\n\n" + clean).isEmpty(),
          "no false warning: " + clean);
  }
  for (QString sample : {"```", "~~~~\nx\n~~~", "> ```\n> code\noutside",
                         "- ```python\n  pass\n\noutside"}) {
    auto result = MarkdownDiagnostics("# Title\n\n" + sample);
    Check(
        result.size() == 1 && result.first().rule == Diagnostic::UnclosedFence,
        "opening fence: " + sample);
  }
  for (QString sample : {"[имя][]", "![alt][id]", "[**bold**][missing]",
                         "[two\nlines][id]", "[name][two\nlines]"}) {
    auto result = MarkdownDiagnostics(sample);
    Check(result.size() == 2 && result.first().rule == Diagnostic::MissingH1 &&
              result.last().rule == Diagnostic::MissingReference &&
              result.last().source.a == 0 &&
              result.last().source.b == sample.size(),
          "explicit reference: " + sample);
  }
  auto table = MarkdownDiagnostics("> A|B\n> -|-\n> a|b|c|d\n");
  Check(table.size() == 2 && table.first().rule == Diagnostic::MissingH1 &&
            table.last().rule == Diagnostic::ExtraCells &&
            table.last().line == 3 && table.last().column == 7,
        "multiple discarded cells inside quote");
  auto indented = MarkdownDiagnostics("  A|B\n  -|-\na|b|c\n");
  Check(indented.size() == 2 && indented.last().column == 5,
        "row indentation independent of table header");
}
void BlockSpacingChecks() {
  for (int width : {0, 480}) {
    for (int leading : {100, 115, 150}) {
      Input in;
      in.width = width;
      in.style.leading = leading;
      in.style.spacing = 18;
      in.source = "Line  \nLine\n\n- Line\n  - Line\n  - Line\n- Line\n\nAfter";
      auto view = Render(in);
      auto* layout = view.doc->documentLayout();
      auto para = view.doc->begin();
      auto top = [&](QTextBlock b) {
        return layout->blockBoundingRect(b).top() + b.layout()->lineAt(0).y();
      };
      const auto first = top(para);
      const auto step = para.layout()->lineAt(1).y() - para.layout()->lineAt(0).y();
      auto block = para.next();
      Check(qAbs(top(block) - first - 2 * step - in.style.spacing) < 1,
            "paragraph spacing before list");
      for (int i = 0; i < 4; ++i) {
        const auto gap = top(block.next()) - top(block);
        Check(qAbs(gap - step - (i == 3 ? in.style.spacing : 0)) < 1,
              "nested list follows line spacing; final margin retained");
        block = block.next();
      }
      for (QString text : {"1. One\n2. Two", "- [ ] One\n- [x] Two",
                           "- One\n\n- Two"}) {
        in.source = text;
        auto list = Render(in);
        auto one = list.doc->begin();
        Check(one.blockFormat().bottomMargin() == 0 &&
                  one.blockFormat().lineHeight() == leading &&
                  one.next().blockFormat().bottomMargin() == in.style.spacing,
              "ordered, task and loose list margins");
      }
      in.style.fonts[0] = in.style.codeBlock;
      for (QString text : {"```cpp\nLine\nLine\n\nLine\n```",
                           "    Line\n    Line\n\n    Line"}) {
        in.source = "Line  \nLine\n\n" + text + "\n\nAfter";
        for (int pad : {0, 8}) {
          in.style.codePadding = pad;
          auto code = Render(in);
          auto* doc = code.doc.get();
          auto* layout = doc->documentLayout();
          layout->documentSize();
          auto* lines = doc->begin().layout();
          auto step = lines->lineAt(1).y() - lines->lineAt(0).y();
          auto b = code.codeBlocks.first().first;
          for (int i = 0; i < 3; ++i, b = b.next()) {
            auto gap = layout->blockBoundingRect(b.next()).top() -
                       layout->blockBoundingRect(b).top();
            Check(qAbs(gap - step) < 1 && b.blockFormat().bottomMargin() == 0,
                  "code lines and blank lines follow paragraph leading");
          }
          Check(b == code.codeBlocks.first().last &&
                    b.blockFormat().bottomMargin() == in.style.spacing + pad,
                "spacing and padding after code");
        }
      }
    }
  }
}
void FormulaChecks() {
  Input in;
  in.export_html = true;
  in.style.indent = 17;
  in.source =
      "До\n   $$  x_1  $$ \t\n$$\nx_1\n$$\nПосле\n\nДо $$x$$ после "
      "$$$$ $$  $$ $$unclosed $y$";
  auto out = Render(in);
  Check(out.formulas.size() == 3 && out.formulas[0].compact &&
            out.formulas[0].body.a == in.source.indexOf("x_1") &&
            out.formulas[1].display && !out.formulas[1].compact &&
            !out.formulas[2].display && out.fallback == 0 &&
            out.html.count("<div style=\"text-align:center\">") == 2 &&
            !out.html.contains("<p><div") &&
            out.html.contains("До $$x$$ после") &&
            out.html.contains("vertical-align:-") &&
            out.html.contains("alt=\"   $$  x_1  $$"),
        "V105-02/07 independent blocks, literal pairs and HTML metrics");
  for (const auto& f : out.formulas) {
    int pos = out.ToView(f.source.a);
    auto range = out.Range({pos, pos + 1});
    Check(range.a == f.source.a && range.b == f.source.b &&
              (!f.display ||
               out.doc->findBlock(pos).blockFormat().textIndent() == 0),
          "V105-02 exact selection");
  }
  in.source =
      "    $$a$$\n\n`$$b$$` $5 and $10 \\$x\\$ [a](u$x$) ![$y$](a)\n\n"
      "<div>\n$$html$$\n</div>\n\n```\n$$code$$\n```\n\n$z$";
  Check(FormulaRanges(in.source).size() == 1, "V105-02 excluded regions");
  in.source = "Before $$a*b*c\\!$$ and $$x_1$$ then $z$";
  auto literal = Render(in);
  Check(literal.formulas.size() == 1 &&
            literal.doc->toPlainText().startsWith(
                "Before $$a*b*c\\!$$ and $$x_1$$ then "),
        "V105-02 literal double dollars preserve punctuation");
  const QString sum = "\\sum_{i=1}^{n}a_i";
  if (qEnvironmentVariableIsSet("MARKPAD_SHOTS")) {
    QImage sheet(820, 610, QImage::Format_RGB32);
    sheet.fill(Qt::white);
    QPainter painter(&sheet);
    auto label = QApplication::font();
    label.setPixelSize(22);
    painter.setFont(label);
    painter.drawText(230, 35, "Line");
    painter.drawText(540, 35, "Block");
    QStringList names{"Normal", "Bold", "Italic", "Bold Italic"};
    for (int i = 0; i < 4; ++i) {
      int y = 115 + i * 140;
      painter.drawText(25, y, names[i]);
      for (bool block : {false, true}) {
        auto result = Math(sum + "+\\alpha_2", block, FormulaFont(i));
        painter.drawImage(block ? 540 : 230, y - result.baseline, result.image);
      }
    }
    painter.end();
    Check(sheet.save(qEnvironmentVariable("MARKPAD_SHOTS") +
                     "/formula-styles.png"),
          "V105-08 comparison");
  }
  using Font = texrender::FontStyle;
  const Font fonts[]{Font::kNormal, Font::kBold, Font::kItalic,
                     Font::kBoldItalic};
  for (int style = 0; style < 4; ++style) {
    in.style.formulaFont = FormulaFont(style);
    for (bool firstBlock : {false, true}) {
      auto line = "***$" + sum + "$***", block = "$$" + sum + "$$";
      in.source = firstBlock ? block + "\n" + line + "\n" + block
                             : line + "\n" + block + "\n" + line;
      auto doc = Render(in);
      Check(doc.formulas.size() == 3 && doc.fallback == 0,
            "V105-04 cache order");
      int index = 0;
      for (const auto& span : doc.spans) {
        if (span.kind != "formula") continue;
        bool display = (index++ % 2 == 0) == firstBlock;
        texrender::Options options;
        options.font_style = fonts[style];
        options.formula_style = display ? texrender::FormulaStyle::kBlock
                                        : texrender::FormulaStyle::kLine;
        auto expected = std::get<texrender::Image>(texrender::Render(
            sum.toStdString(), texrender::Format::kPng, options));
        QTextCursor cursor(doc.doc.get());
        cursor.setPosition(span.visual.b);
        auto fmt = cursor.charFormat();
        auto image =
            doc.doc
                ->resource(QTextDocument::ImageResource,
                           QUrl(fmt.stringProperty(QTextFormat::ImageName)))
                .value<QImage>();
        auto metrics = Math(sum, display, in.style.formulaFont);
        Check(image == QImage::fromData(expected.bytes.data(),
                                        expected.bytes.size()) &&
                  metrics.width == expected.width &&
                  metrics.height == expected.height &&
                  metrics.baseline == expected.baseline &&
                  fmt.doubleProperty(QTextFormat::ImageWidth) ==
                      expected.width * in.style.formulaSize / 32. &&
                  fmt.doubleProperty(QTextFormat::ImageHeight) ==
                      expected.height * in.style.formulaSize / 32.,
              "V105-04 direct API comparison");
      }
      Check(index == 3, "V105-04 three occurrences");
    }
  }
  for (QString expression :
       {R"(\lim_{x\to 0}\frac{\sin x}{x})", R"(\int_0^1 x^2\,dx)",
        R"(\frac{1}{\sqrt[3]{x^2+1}}\tag{A.2})",
        R"(\sqrt{x}+\sqrt[2]{x}+\sqrt[\sqrt[3]{n}]{x})", R"(\tag{1}E=mc^2)",
        R"(E=mc^2\tag{1})",
        R"(\ldots\cdots\vdots\ddots\iddots\dotsc\dotso\dotsb\dotsm\dotsi...)",
        R"(\bigoplus_{i=1}^{n}V_i)", R"(A\longmapsto B\therefore A\neq B)",
        R"(\mathbf{x}\mathrm{kg}\mathbb{R})"}) {
    in.source = "$" + expression + "$\n$$" + expression + "$$";
    auto r = Render(in);
    Check(r.formulas.size() == 2 && !r.fallback, "V105-06 " + expression);
  }
  for (int extra : {0, 1}) {
    in.source = "$a" + QString(4094 + extra, ' ') + "b$ $" +
                QString(32 + extra, '{') + "x" + QString(32 + extra, '}') + "$";
    auto r = Render(in);
    Check(r.formulas.size() == 2 && r.fallback == extra * 2, "V105-06 limits");
  }
  in.source = "😀 $a^$ $a^$ $\\sqrt[$ $x\\tag{}$ $\\tag{1}x\\tag{2}$ $x<y$";
  auto errors = Render(in);
  Check(errors.fallback == 5 && errors.html.contains("alt=\"$x&lt;y$\"") &&
            errors.formulas[0].errorPosition == errors.formulas[0].body.b &&
            errors.formulas[1].errorPosition == errors.formulas[1].body.b,
        "V105-06 repeated errors, positions and recovery");
  in.source = "Before\n$$\\frac{1}{\\frac{1}{x}}\\tag{1}$$\nAfter";
  in.style.formulaSize = 120;
  in.style.page = QPageLayout(QPageSize(QSizeF(400, 150), QPageSize::Point),
                              QPageLayout::Portrait, {}, QPageLayout::Point);
  auto pages = Render(in);
  auto block = pages.doc->begin().next();
  // Qt leaves the block origin before the page break and moves the line.
  auto origin = pages.doc->documentLayout()->blockBoundingRect(block).topLeft();
  auto rect = block.layout()->lineAt(0).rect().translated(origin);
  auto pageHeight = pages.doc->pageSize().height();
  Check(pages.fallback == 0 && pages.formulas.size() == 1 &&
            rect.top() >= pageHeight && rect.height() <= pageHeight + 0.1 &&
            int(rect.top() / pageHeight) ==
                int((rect.bottom() - 0.1) / pageHeight),
        "V105-07 oversized block moves and fits a single page");
}
}  // namespace
int main(int argc, char** argv) {
  if (argc == 1 && qEnvironmentVariableIsSet("MARKPAD_FAKE_SDK")) {
    auto mode = qEnvironmentVariable("MARKPAD_FAKE_SDK");
    if (mode == "timeout") QThread::sleep(7);
    if (mode == "exit") return 7;
    if (mode == "size") {
      QByteArray chunk(65536, 'x');
      for (int n = 0; n < 725; ++n)
        fwrite(chunk.constData(), 1, chunk.size(), stdout);
    } else
      fputs("{\"abi\":0}", stdout);
    return 0;
  }
  QApplication app(argc, argv);
  AlertChecks(QDir(QString::fromLocal8Bit(argv[1]) + "/1.0.8"));
  FormulaChecks();
  BlockSpacingChecks();
  {
    Session s;
    s.text = Text::Parse("Кот 🐈\r\nкот\nкот");
    s.bom = true;
    const auto original = s.text.Encode(s.bom);
    auto hits = FindMatches(s.text.body, "кот", Qt::CaseInsensitive);
    Check(hits.size() == 3 && hits[1].a == 7 &&
              FindMatches(s.text.body, "кот", Qt::CaseSensitive).size() == 2 &&
              FindMatches(s.text.body, "", Qt::CaseSensitive).isEmpty(),
          "literal search uses UTF-16 offsets and respects case");
    auto change = ReplaceMatches(s.text.body, hits, "кот");
    Check(change.count == 1, "count only changed matches");
    s.pos = {3, 0};
    s.Edit(change.range, change.text, {0, 0});
    auto edited = s.text.Encode(s.bom);
    Check(edited == QByteArray("\xef\xbb\xbfкот 🐈\r\nкот\nкот"),
          "replace all preserves BOM and mixed line endings");
    s.Undo();
    Check(!s.CanUndo() && s.pos.a == 3 && s.pos.b == 0 &&
              s.text.Encode(s.bom) == original && !s.Dirty(),
          "undo all replacements and restore selection");
    s.Undo(true);
    Check(s.text.Encode(s.bom) == edited, "redo all replacements");
    change = ReplaceMatches("aaa", FindMatches("aaa", "aa", Qt::CaseSensitive),
                            "aaaa");
    Check(change.range.b == 2 && change.text == "aaaa" && change.count == 1,
          "exclude overlapping and newly inserted matches");
  }
  QTemporaryDir tmp;
  Check(tmp.isValid(), "temporary profile");
  QDir dir(argv[1]);
  ListingChecks(dir.filePath("1.0.5"));
  MermaidChecks(dir.filePath("mermaid"));
  MermaidChecks(dir.filePath("1.0.7/classification"));
  FormattingChecks(dir.filePath("1.0.7/format"));
  TableChecks(dir.filePath("1.0.11"));
  InlineChecks(dir.filePath("1.0.11"));
#ifdef MARKPAD_MERMAN
  DiagramChecks(dir.filePath("1.0.7/diagrams"));
#endif
  DiagnosticChecks(dir.filePath("1.0.6"));
  for (auto file : dir.entryList({"*.md", "*.svg"}, QDir::Files))
    Check(QFile::copy(dir.filePath(file), tmp.filePath(file)), file);
  QDir::setCurrent(tmp.path());
  Session session;
  Input in;
  for (QString version : {"lf.md", "crlf-bom.md"}) {
    QString name = "preserve-" + version;
    Check(session.Load(name).isEmpty() &&
              session.text.Encode(session.bom) == Read(name),
          "V01 round trip");
    in.source = session.text.body;
    for (auto width : {0, 530}) {
      in.width = width;
      auto out = Render(in);
      int start = out.doc->toPlainText().indexOf("MARKER");
      auto sel = out.Range({start, start + 6});
      session.Edit(sel, "REVISED", {});
      Check(session.text.Encode(session.bom) == Read("expected-" + version),
            "V01 visual range");
      session.Undo();
      Check(!session.Dirty() && session.text.Encode(session.bom) == Read(name),
            "V03 undo");
    }
    Check(!session.Load("bad-utf8.md").isEmpty() &&
              session.text.Encode(session.bom) == Read(name),
          "V04 invalid UTF-8");
  }
  session = Session();
  session.Edit({}, "A", {1, 1});
  Check(session.Save("work.md", false).isEmpty(), "V04 save");
  session.Edit({0, 1}, "B", {});
  Check(session.Backup(tmp.path()).isEmpty() && session.Dirty(),
        "V05 separate copy");
  Session recovered;
  Check(recovered.Restore(session.recovery).isEmpty() && recovered.Dirty() &&
            recovered.text.body == "B" && Read("work.md") == "A",
        "V05 restore");
  recovered.Edit({0, 1}, "newer", {});
  Check(recovered.Backup(tmp.path()).isEmpty(), "R-01 newer generation");
  auto latest = Read(recovered.recovery);
  session.Edit({0, 1}, "C", {});
  Check(session.Save("work.md", false).isEmpty() && Read("work.md") == "C",
        "V05 save C");
  Check(Read(recovered.recovery) == latest,
        "R-01 stale save retains newer copy");
  Session competing;
  Check(competing.Restore(recovered.recovery).isEmpty() &&
            competing.text.body == "newer",
        "R-01 newer backup restorable");
  recovered.Edit({0, 5}, "changed", {});
  Check(recovered.Backup(tmp.path()).isEmpty() &&
            competing.Backup(tmp.path()).isEmpty() &&
            recovered.recovery != competing.recovery,
        "R-01 stale backup branches");
  session.Undo();
  session.Edit({0, 1}, "D", {});
  Check(!session.CanRedo() && session.Dirty(), "V03 branch");
  Check(
      AtomicWrite("work.md", "external").isEmpty() && session.ExternalChange(),
      "V04 external change");
  Check(!session.Save(tmp.filePath("absent/failure.md"), false).isEmpty() &&
            session.Dirty() && session.text.body == "D" &&
            Read("work.md") == "external",
        "V04 failed save");
  Check(AtomicWrite("mixed.md", "a\r\nb\nc\rd").isEmpty() &&
            session.Load("mixed.md").isEmpty(),
        "V04 mixed endings");
  session.Edit({1, 1}, "\nx", {3, 3});
  Check(session.text.Encode(false) == "a\r\nx\r\nb\nc\rd",
        "V04 local separator");
  session.Undo();
  Check(session.text.Encode(false) == "a\r\nb\nc\rd", "V04 exact mixed undo");
  Session untitled;
  untitled.Edit({}, "new text", {});
  Check(untitled.Backup(tmp.path()).isEmpty() &&
            recovered.Restore(untitled.recovery).isEmpty() &&
            recovered.path.isEmpty() && recovered.Dirty(),
        "V05 untitled recovery");
  Check(AtomicWrite(untitled.recovery, "not recovery data").isEmpty() &&
            !recovered.Restore(untitled.recovery).isEmpty() &&
            recovered.text.body == "new text",
        "V05 damaged copy");
  in.width = 0;
  in.export_html = true;
  in.source = "```cpp\ncpp\n```";
  auto code = Render(in);
  auto body = code.Range({0, 3});
  Check(body.start() == 7 && body.end() == 10, "R-02 code maps to body");
  Check(code.LiteralPaste({8, 8}, "a*b &amp;") == "a*b &amp;",
        "R-08 paste in code is literal");
  for (QString fence : {"```", "~~~~"}) {
    QString partial = fence.chopped(1);
    in.source = fence + "text\n" + partial + "\nbody\n" + fence;
    auto fenced = Render(in);
    const auto& span = fenced.spans.first();
    int pos = span.source.a + partial.size();
    auto inserted = fenced.LiteralPaste({pos, pos}, fence.right(1));
    Check(
        span.WouldCloseFence(in.source, {pos, pos}, inserted) &&
            span.WouldCloseFence(in.source, {pos - 1, pos - 1}, inserted) &&
            span.WouldCloseFence(in.source, {pos, pos}, inserted + " \r\nrest"),
        "R-08 fence formed across paste boundary");
    Check(!span.WouldCloseFence(in.source, {pos, pos}, " suffix") &&
              !span.WouldCloseFence(in.source, {pos, pos},
                                    "\n" + partial + "\n") &&
              !span.WouldCloseFence(
                  in.source, {pos, pos},
                  "\n" + (fence.startsWith('`') ? QString("~~~")
                                                : QString("```"))),
          "R-08 valid literal code remains editable");
    for (const auto& indent :
         QStringList{"", " ", "  ", "   ", "    ", "\t", " \t"}) {
      auto insertion = "\n" + indent + fence + fence.front() + " \t";
      bool closes = indent.size() <= 3 && !indent.contains('\t');
      Check(span.WouldCloseFence(in.source, {pos, pos}, insertion) == closes,
            "R-16 GFM leading indentation and trailing whitespace");
      auto probe = in;
      probe.source.insert(pos, insertion);
      auto parsed = Render(probe);
      Check(parsed.spans.first().kind == "code_block" &&
                (parsed.spans.first().source.b <
                 probe.source.indexOf("body")) == closes,
            "R-16 guard agrees with cmark-gfm");
    }
    Check(!span.WouldCloseFence(in.source, {pos, pos},
                                "\n" + fence + QChar(0xa0)),
          "R-16 nonbreaking space is not fence padding");
  }
  for (const auto& container : QStringList{"- ", "12. ", "> ", "> - "}) {
    const QString prefix =
        container.startsWith('>')
            ? QString("> ") + QString(container.size() - 2, ' ')
            : QString(container.size(), ' ');
    in.source = container + "~~~\n" + prefix + "abc\n" + prefix + "~~~\n";
    auto nested = Render(in);
    const auto& span = nested.spans.first();
    int at = in.source.indexOf('\n') + 1;
    Check(span.source.a == at && span.source.b == in.source.indexOf("abc") + 3,
          "R-17 nested body range");
    Check(span.WouldCloseFence(in.source, {at, at}, prefix + "  ~~~\r\n") &&
              span.WouldCloseFence(in.source, {at, at}, prefix + "   ~~~~\n") &&
              !span.WouldCloseFence(in.source, {at, at}, prefix + "    ~~~\n"),
          "R-17 relative container indentation");
    Check(span.WouldCloseFence(in.source, {span.source.b, span.source.b},
                               "\n" + prefix + "~~~"),
          "R-17 delimiter on last line");
  }
  in.source = "$$\n~~~\n$$\n\n~~~\nabc\n~~~";
  auto after_formula = Render(in);
  int position = in.source.indexOf("abc") + 1;
  const auto& actual_code = after_formula.spans.last();
  Check(
      actual_code.fenced && actual_code.direct &&
          !actual_code.WouldCloseFence(in.source, {position, position}, "z") &&
          actual_code.WouldCloseFence(in.source, {position, position},
                                      "\n~~~\n"),
      "R-18 formula masking is consistent for safe edits and closing fences");
  in.source = "A &amp; $x$ \\* &lt; $x_1^2$";
  auto entities = Render(in);
  Check(entities.doc->toPlainText().startsWith("A & ") &&
            entities.html.contains("A &amp; <img") &&
            entities.html.contains(" * &lt; <img") &&
            !entities.html.contains("&amp;amp;"),
        "R-05 entity next to formula");
  in.source = EscapeMarkdown("&amp;");
  Check(Render(in).doc->toPlainText() == "&amp;", "R-08 literal entity");
  in.source = Rendered().LiteralPaste({}, "Title\n===");
  auto pasted = Render(in);
  Check(!pasted.html.contains("<h1>") &&
            pasted.doc->toPlainText().contains("==="),
        "R-08 literal Setext underline");
  in.source = QString::fromUtf8(Read("math.md"));
  auto math = Render(in);
  qInfo() << math.formulas.size() << math.fallback;
  Check(math.formulas.size() == 9 && math.fallback == 3 &&
            math.html.count("<img") == 6,
        "V06 math");
  in.source = "$\\sin{x}$ and $a/b$";
  auto functions = Render(in);
  Check(functions.fallback == 0 && functions.html.count("<img") == 2,
        "V06 TeXRender functions and division");
  in.source = QString::fromUtf8(Read("math-limit.md"));
  auto limit = Render(in);
  Check(limit.formulas.size() == 2 && limit.fallback == 1 &&
            limit.html.count("<img") == 1,
        "V06 limit");
  session.Load("insert-break.md");
  session.Edit({6, 6}, PageBreakEdit(session.text.body, {6, 6}), {});
  Check(session.text.Encode(false) == Read("expected-break.md"), "V07 insert");
  in.source = QString::fromUtf8(Read("breaks.md"));
  auto breaks = Render(in);
  Check(breaks.doc->pageCount() == 2, "V07 edges");
  in.source =
      QString::fromUtf8(Read("content.md")).replace("Unsaved token", "CURRENT");
  auto html = Render(in);
  Check(html.html.contains("CURRENT") && !html.html.contains("custom:") &&
            !html.html.contains("example.invalid") &&
            html.html.contains("&lt;div") && html.warnings.size() == 2,
        "V10 HTML");
  QImage sample(24, 12, QImage::Format_RGB32);
  sample.fill(Qt::blue);
  Check(sample.save("sample.png") && sample.save("sample.jpg"),
        "V10 real image files");
  in.path = tmp.filePath("content.md");
  in.source =
      "![one](sample.png) ![two](sample.jpg) [bad](javascript:alert) "
      "<script>x</script>";
  auto raster = Render(in);
  Check(raster.html.count("src=\"data:image/png;base64,") == 2 &&
            !raster.html.contains("<script>") &&
            !raster.html.contains("javascript:"),
        "V10 embedded images and literal HTML");
  in.path = tmp.filePath("casa.ru.md");
  in.source = Text::Parse(QString::fromUtf8(Read(in.path))).body;
  for (int width : {0, 540}) {
    in.width = width;
    auto casa = Render(in);
    int figures = 0;
    for (const auto& span : casa.spans) {
      if (span.kind != "image") continue;
      QTextCursor c(casa.doc.get());
      c.setPosition(span.visual.b);
      auto fmt = c.charFormat().toImageFormat();
      auto pixels =
          casa.doc->resource(QTextDocument::ImageResource, QUrl(fmt.name()))
              .value<QImage>();
      Check(
          !pixels.isNull() && fmt.width() == fmt.height() && fmt.width() > 200,
          "V10 casa illustration dimensions");
      ++figures;
    }
    Check(figures == 3 && !casa.html.contains("<svg") && casa.error.isEmpty(),
          "V10 all three SVG drawings rendered");
  }
  in.width = 0;
  Check(
      AtomicWrite(
          "external.svg",
          R"(<svg xmlns="http://www.w3.org/2000/svg" width="16" height="16"><image href="https://example.invalid/a.png"/></svg>)")
          .isEmpty(),
      "V10 external SVG fixture");
  in.source = "![unavailable](external.svg)";
  auto blocked = Render(in);
  Check(blocked.html.contains("unavailable") &&
            !blocked.html.contains("<img") && !blocked.warnings.isEmpty(),
        "V10 SVG external content fallback");
  const QString links =
      "Заголовок\n===\n\n📝 [один][ref] [два][ref] "
      "<https://example.org>\n\n[ref]: page.md\n\n```\n# "
      "ignored\n![skip](x.png)\n```";
  auto nodes = DocumentOutline(links);
  Check(nodes.size() == 4 && nodes[0].end == links.indexOf("\n\n") &&
            nodes[1].end == links.indexOf(" [два]") &&
            nodes[2].end == links.indexOf(" <https") &&
            nodes[3].end == links.indexOf('>') + 1,
        "V11 UTF-16 references use occurrence, not definition");
  in.style.contents = true;
  in.source = "# Energy $x$\n\nText";
  auto contents = Render(in);
  Check(contents.doc->firstBlock().text().contains("Energy $x$") &&
            !contents.doc->toPlainText().contains(QChar(1)),
        "R-12 formula in contents");
  in.source = "$$\n# Fake\n$$\n\n# Real\n\n## **Next** $x$ and $y$";
  auto index = Render(in);
  Check(index.error.isEmpty() && index.doc->firstBlock().text() == "Real   2" &&
            index.doc->firstBlock().next().text() == "Next $x$ and $y$   2" &&
            !index.doc->toPlainText().contains(QChar(1)),
        "R-12 ignore headings in display math");
  in.source = QString::fromUtf8(Read("pages.md"));
  auto pages = Render(in);
  Check(pages.error.isEmpty() && pages.doc->pageCount() > 2 &&
            pages.doc->toPlainText().contains("L100"),
        "V09 pages");
  for (auto b = pages.doc->begin(); b.isValid(); b = b.next()) {
    if (!b.text().isEmpty() && b.layout()->lineCount() == 0) {
      qCritical() << b.text().left(30)
                  << pages.doc->documentLayout()->blockBoundingRect(b);
      Check(false, "V09 missing block layout");
    }
  }
  Check(EscapeMarkdown("**literal**") == "\\*\\*literal\\*\\*",
        "V03 literal paste");
  QDir::setCurrent(dir.absolutePath());
}
