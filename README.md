# Markpad

**Write in Markdown. Think in pages. Publish anywhere.**

Markpad is a desktop document preparation and publishing system based on Markdown.
Write in plain text or edit directly on the page. See where a table ends, how
a diagram fits and which paragraph starts the next page before you print or export a PDF.

**Windows · Linux · Works offline · No account required**

[Download](https://github.com/mcroitor/markpad/releases) · [Quick Start](docs/quick-start.md) · [Example Documents](#example-documents) · [Roadmap](roadmap.md)

![Markpad showing the Markdown source of Introduction to Graph Algorithms on the left and its first printed page on the right](images/gallery/split.png)

## Why Markpad?

Try editing a lesson that needs to fit on three pages. Keep the map and its
table together, start the derivation on page two and give the code listing a
page of its own. When you finish, the source is still a single `.md` file.

| Feature | What you can do |
| --- | --- |
| **Markdown first** | Open your files in other editors and review changes in Git. |
| **Visual editing** | Edit formatted text and tables directly, then switch to the source with the same undo history. |
| **Page-oriented layout** | See margins, page breaks and page numbers while you write. |
| **Technical writing** | Combine equations, diagrams, tables and highlighted code in one document. |
| **Publishing** | Print a handout, share a PDF or publish an HTML page. |
| **Local processing** | Write, render diagrams and export documents offline. |

## Who is Markpad for?

- **Teachers and educators** preparing lecture notes, textbooks, assignments and exams.
- **Students** writing lab reports and study guides.
- **Software developers** explaining an algorithm or documenting a system.
- **Researchers** working with mathematical notes and scientific manuscripts.
- **Technical writers** maintaining manuals, instructions and reference guides.

## Features

### Editing

- Edit Markdown source or work visually in continuous or paged WYSIWYG mode.
- Keep a read-only preview beside the source with synchronized scrolling.
- Navigate by heading, table, image or link. Check Markdown diagnostics and apply automatic formatting.

### Rich Content

- Write inline and display formulas, draw Mermaid diagrams and add images or tables.
- See bold, italic and underlined link labels in Markdown while keeping the original syntax visible.
- [Add a highlighting language](docs/quick-start.md#add-a-programming-language) by editing a JSON file and reloading it. Choose from ten built-in languages, including YAML, XML and HTML.
- Use GitHub Alerts for tips, warnings and other callouts.

### Document Layout

- Choose A4, A5, ISO B5 or Letter, set orientation and margins, and insert page breaks where a new section should begin.
- Choose fonts, line and paragraph spacing, headers, footers and page numbering.

### Export and Printing

- Export to PDF or HTML, or print through the system print dialog. Choose Classic, Ink, Visual Studio or NetBeans for code highlighting, with a monochrome option for PDF and print.
- [Import and export Word documents](docs/quick-start.md#word-documents) locally. Review conversion losses before importing. Export editable headings, paragraphs, lists and tables.

## Screenshots

Explore *Introduction to Graph Algorithms* in Markpad. Select a screenshot to see it at full size.

| Visual editing | Mathematical formulas |
| --- | --- |
| [![Station map and editable table in continuous view](images/gallery/visual.png)](images/gallery/visual.png) | [![Path lengths, sums and set notation](images/gallery/math.png)](images/gallery/math.png) |
| **Technical documentation** | **Page layout** |
| [![Mermaid diagram and highlighted C++ for breadth-first search](images/gallery/technical.png)](images/gallery/technical.png) | [![Page number, footer and the next page's header](images/gallery/pages.png)](images/gallery/pages.png) |

**Markdown diagnostics.** This draft has a skipped heading level, an undefined
reference and an extra table cell. Select a finding to jump to the source.

![Markdown source with the three findings listed in the diagnostics panel](images/gallery/diagnostics.png)

## Example Documents

Compare each Markdown file with its PDF rendered by Markpad. To try the graph
chapter locally, save [network.png](examples/network.png) beside the Markdown file.

| Document | Source | Output |
| --- | --- | --- |
| Introduction to Graph Algorithms | [Markdown](examples/graph-algorithms.md) | [PDF · 3 pages](examples/graph-algorithms.pdf) |
| Mathematics: Fitting a Line to Data | [Markdown](examples/mathematics.md) | [PDF · 1 page](examples/mathematics.pdf) |
| Software Architecture: A Reliable Print Queue | [Markdown](examples/software-architecture.md) | [PDF · 1 page](examples/software-architecture.pdf) |
| Laboratory Assignment: Measuring a Cooling Curve | [Markdown](examples/laboratory-assignment.md) | [PDF · 1 page](examples/laboratory-assignment.pdf) |

## Installation

Choose a package from [GitHub Releases](https://github.com/mcroitor/markpad/releases).
Check the [changelog](CHANGELOG.md) for features available in each version.

### Windows

Run the x64 `-setup.exe` installer or extract the entire ZIP and launch `markpad.exe`.
Keep the supplied DLLs and folders with the executable.

### Linux

On Ubuntu 26.04 (amd64), run these commands in the download directory:

```sh
sudo apt install ./markpad-*-ubuntu-26.04-amd64.deb
markpad
```

## Documentation

[Quick Start](docs/quick-start.md) · [Formulas](docs/quick-start.md#formulas) · [Diagrams](docs/quick-start.md#formatting-and-diagrams) · [Word documents](docs/quick-start.md#word-documents) · [Changelog](CHANGELOG.md)

## Design Philosophy

**Your documents belong to you.** Keep the Markdown and its images together.
You can read the source, edit it in another tool and track its history independently of Markpad.

- Use open, portable document formats.
- Process documents locally to protect privacy.
- Keep content separate from presentation settings.
- Make page layout and printing predictable.

## Roadmap

The long-term goal is to prepare a 200-page textbook in Markpad, from the
first draft through the print-ready PDF. See the [development roadmap](roadmap.md) (in Russian).

## Technology Stack

| Component | Technology |
| --- | --- |
| Language and interface | C++20 and Qt 6 |
| Markdown parser | [cmark-gfm](https://github.com/github/cmark-gfm) |
| Mathematical rendering | [TeXRender](https://github.com/mcroitor/TeXRender/blob/1.0.7/docs/formula.md) |
| Diagram rendering | Merman |
| DOCX module | [libzip](https://libzip.org/) and Qt 6 XML streams |
| Build system | CMake |

## Building from Source

See [Build and Tests](BUILD.md) for dependencies and platform instructions,
and [Editor Design](DESIGN.md) for the application architecture.

## Contributing

[Report an issue](https://github.com/mcroitor/markpad/issues) with your OS,
Markpad version, a minimal example and the expected result. For changes to
editing or layout, include a reproducible test. See the [manual test scenarios](technical.md).

## License

This repository currently specifies no license for Markpad itself.
Third-party components retain their own licenses.
