# Markpad

Markpad is a desktop Markdown editor for Windows and Linux. It is written to work with Markdown files as regular text files, allowing you to edit them directly and prepare PDFs for printing. The main and original feature of Markpad is its ability to work with Markdown files in paged mode, showing how the content will appear on printed pages.

[Quick start](docs/quick-start.md)

## Editing and preview

Markpad 1.0.8 supports [GitHub alerts](docs/quick-start.md#github-alerts).
Choose **Format → Alert** to create a Note, Tip, Important, Warning or
Caution block. The Markdown stays portable. Previews, HTML, PDF and print
include a title and a distinct vector icon for each type.

In all modes, you edit a single document. You can modify a table in the visual mode, switch to the source text, and undo the changes there.

From Markdown, press **Alt+3** for a read-only page preview beside the
source, or **Alt+2** for continuous layout. Switch between them while
typing. Press the active preview shortcut again to hide it, or **Alt+1**
to hide the source and edit visually. Turn off **View → Synchronized
scrolling** to browse the panes independently.

**Format Document** (`Ctrl+Alt+L`) cleans up heading spacing, extra blank
lines and simple table padding in one undoable edit. Choose the rules in
**Settings → Markdown**. Formatting on save is off by default.

Closed `mermaid` blocks render locally with Merman 0.13.1. Double-click a
diagram to edit its source. If rendering fails, the code remains visible;
press **F8** for details or use **View → Retry Mermaid** after restoring
the renderer. Disable **Show Mermaid diagrams** to export listings instead.

### Markdown

![text view](images/textview.png)

Hotkey `Alt+1`. Edit the source markup. Press `F9` to open the tree of headings, tables, images, and links.

In any view press `F8` for [Markdown diagnostics](docs/quick-start.md#markdown-diagnostics).
Select a warning or suggestion to jump to its source.

### Continuous

![WYSIWYG view](images/wysiwygview.png)

Hotkey `Alt+2`. Work with formatted text without page boundaries.

### Paged

![paged view](images/pagedview.png)

Hotkey `Alt+3`. Check how text and illustrations will appear on paper and insert page breaks.

In **Edit → Settings → WYSIWYG**, adjust code block padding (default 8 pt, range 0–48 pt) for both views, PDF and print. You can also enable a border, choose its color and toggle a gray background. The border and background appear only on screen. The gray fill inverts in dark themes.

**Edit → Settings → Code highlighting** controls fenced C++, Python, Bash,
PHP, SQL, JSON and JavaScript listings in all three views. Choose Classic or
Ink, load a [custom style or language alias](docs/quick-start.md#code-highlighting),
and select color or monochrome output for PDF and printing.

## Installation

Choose a package on the [releases page](https://github.com/mcroitor/markpad/releases).

- **Windows x64:** run the `-setup.exe` installer or extract the ZIP entirely and run `markpad.exe`. Keep `libTeXRender.dll` next to the executable.
- **Ubuntu 26.04 amd64:** open a terminal in the folder with the downloaded package and run `sudo apt install ./markpad-*-ubuntu-26.04-amd64.deb`. Start the editor with the command `markpad`.

## For Developers

Markpad is written in C++20 and Qt 6. Markdown is parsed by [cmark-gfm](https://github.com/github/cmark-gfm), and formulas are rendered by [TeXRender 1.0.7](https://github.com/mcroitor/TeXRender/blob/1.0.7/docs/formula.md).
Use `$x$` inline or `$$x$$` on its own line for a centered block. Separate
`$$` lines also work. See [formula examples and font styles](docs/quick-start.md#formulas).

[Build and Tests](BUILD.md) · [Editor Design](DESIGN.md) · [Manual Test Scenarios](technical.md)
