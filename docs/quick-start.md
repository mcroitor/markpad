# Quick start

## From Markdown to a printed page

Open a Markdown file with **Ctrl+O**. From the source view, press **Alt+3**
to see a page preview. Press **Alt+1** to edit directly on the page.
Choose **Edit → Settings → Page** to set the paper size (A4, A5, ISO B5
or Letter), orientation and margins, then
**File → Export → PDF** to save a copy for printing.

## Word documents

Choose **File → Import Word Document (.docx)…** to review the conversion.
Copy the report or cancel to keep editing your current document. You can
reopen the last report from **File**. Accepting creates an unsaved Markdown
document. **Ctrl+S** saves `name.md` and puts embedded pictures in
`name.assets/`. Keep that folder with the Markdown file.

Use a regular Transitional DOCX. Resolve tracked changes in Word first:
marked revisions, fields and Word equations are skipped. Tables with merged
cells, nested tables or multiple paragraphs per cell are skipped in full.
The first row of a simple table becomes the Markdown header.

**File → Export → Word Document (.docx)…** exports the current edits, including
unsaved ones. Word headings, text, lists and tables remain editable.
Alerts become titled quotes. Formulas and Mermaid diagrams become pictures
when rendering succeeds; otherwise the source is preserved. Keep the Markdown
original for further editing.

## Editing Markdown

Open a Markdown file with **Ctrl+O**. **File → Recent…** lists the last five
files you opened or saved, most recent first.

Use the toolbar or **View → Switch Mode** to toggle panes:

- **Alt+1** — edit Markdown source. Press **F9** to navigate headings, tables, images and links.
- **Alt+2** — continuous layout.
- **Alt+3** — page layout with print margins and page breaks.

Markdown keeps all markers visible. For example, in `[**Guide**](guide.md)`
the label is bold and underlined, and the address is colored. Reference
links update when you add or remove their definitions. Highlighting shows
the Markdown syntax; Markpad does not check whether a destination exists.
Disabling code highlighting leaves emphasis and links in prose visible.

From Markdown, press **Alt+3** to see pages on the right. Press **Alt+2**
to change that preview to continuous layout. Drag the divider to resize
the panes. In a pair, edit on the left. The right pane is read only:
you can scroll, select, copy and zoom there. Both panes share one history.

Press the active layout shortcut again to keep only Markdown. Press
**Alt+1** instead to hide Markdown and edit the formatted document.
Press **Alt+1** again to bring the source back. The last pane stays open.

**View → Synchronized scrolling** links the two panes by default.
Uncheck it to keep different passages in view while editing. Rechecking
aligns the preview with the source. Markpad remembers the layout, divider
position and scrolling preference when you close the window.

## GitHub alerts

Place the cursor in a paragraph or a top-level quote, or select complete
paragraphs. Choose **Format → Alert** and a type. On an empty line the
command starts a new block. Separate adjacent alerts with an empty line
without `>`. A line containing only `>` starts another paragraph inside
the same alert.

```markdown
> [!NOTE]
> The examples use UTF-8.

> [!TIP]
> Press **Alt+3** for a page preview.

> [!IMPORTANT]
> Check the page size before exporting.

> [!WARNING]
> Exporting can overwrite an existing PDF.

> [!CAUTION]
> Keep a backup before deleting the originals.
```

In a single formatted pane, edit the body directly. Press Enter to continue
the quote. Click the title and choose another type in **Format → Alert**.
Double-click the title to reach the marker in Markdown. For a marker with
no body, place the caret at the end of the title and start typing.

**Format → Alert → Convert to Blockquote** removes the marker line. The
remaining lines keep their original prefixes. If this would expose another
marker or change a block boundary, edit the source directly.

## Formatting and diagrams

Press **Ctrl+Alt+L** in any layout to format the whole document. In
**Settings → Markdown**, choose heading spacing, blank lines around
headings, removal of excess blank lines or table spacing. R4 adds one
space on each side of a separator pipe, as in `| --- | ---: |`, and
pads simple cells. In tables with links, code or empty cells, only the
separator row changes. Tables with extra cells are skipped.
An unclosed fence prevents formatting. Code inside fences stays unchanged.
**Format on save** is off by default. After saving, Undo restores the previous
text in the editor; save again to update the file.

Try this in Markdown and press **Alt+3**:

````markdown
```mermaid
flowchart LR
    A[Input] --> B[Output]
```
````

Double-click the diagram or choose **Edit Diagram Source**. Correct errors
in the selected block; **F8** shows the error location when available.
If the local renderer is missing, restore the application files and choose
**View → Retry Mermaid**. During export you can cancel or keep failed
diagrams as listings. Turn off **Show Mermaid diagrams** under Markdown
to use listings everywhere. HTML embeds PNG images for offline viewing.

## Markdown diagnostics

Press **F8** or choose **View → Diagnostics** in any view. The panel checks
the current text, including unsaved edits. Each row shows a source fragment,
its line and column (starting at 1), and a description. Click a row or
select it and press **Enter** to select the fragment in Markdown. If only
the formatted document was visible, Markdown opens beside it.

- **Warning:** a document with content needs exactly one H1 as its first
  block. Blank lines, standalone HTML comments and link definitions may
  precede it. An explicit page break counts as content.
- **Warning:** a code block has no closing fence, an explicit reference
  such as `[text][label]` or `[text][]` lacks a definition, or a table row
  contains more cells than its header. Extra cells are omitted from the
  formatted document. Escape a literal pipe in a table cell as `\|`.
- **Suggestion:** a subsection skips a level, for example H1 to H3.
  H2 → H2 and H4 → H2 are fine. Both `#` headings and underlined headings
  (Setext) count. Headings inside quotes, alerts and lists do not affect
  the document hierarchy.

After an edit the list is disabled briefly until the new results are ready.
Diagnostics never change your file or prevent saving. Press **F8** again
to close the panel and stop automatic checks.

## Find and replace

Press **Ctrl+F** to find text or **Ctrl+H** to replace it. From a formatted
editor, confirm opening Markdown alongside it. In a pair, search and replace
work directly on the left. Search includes unsaved edits and markup:
`[cat](cat.md)` contains two matches for `cat`. Select **Match case** to
distinguish `cat` from `Cat`. Queries and replacements are literal, single lines.

Use **Enter** or **Shift+Enter** in the search field to move forward or back.
**Esc** closes the panel. **F3** and **Shift+F3** repeat the search.
Leave the replacement field empty to delete matches. **Replace All** changes
the entire document. Return focus to the editor and press **Ctrl+Z** once
to undo the whole operation.

## Fonts and zoom

Open **Edit → Settings → WYSIWYG** to choose the body and heading fonts.
**Code block** sets the font and size for blocks delimited by triple backticks.
**Formula size** applies to both inline and display formulas. The Markdown source
font is under **Editor → Source font**.

**Code block padding** adds space around listings in both visual views,
PDF and print (default 8 pt, range 0–48 pt). The optional border, its color
and the gray background apply only on screen. The fill inverts in dark themes.

Use **View → Zoom** to change magnification without changing the printed size.
**Reset Zoom** returns to 100%.

## Formulas

Use **Format → Formula → Inline** (Ctrl+M) or **Display**. Single dollars
keep a formula inline, even on a line by itself. Both display forms below
center the same sum. `Before $$x$$ after` stays literal.

```markdown
The sum is $\sum_{i=1}^{n}a_i$.
$$ \sum_{i=1}^{n}a_i $$

$$
\sum_{i=1}^{n}a_i
$$
```

Double-click a formula to edit it. Apply or close to update an existing
formula; Cancel or Esc discards the edit. For a new formula, use Apply.
Adding a line to a compact block expands its delimiters in one undo step.
Use `\tag{A.2}` at either end for a manual caption. Invalid expressions
remain readable and editable.

**Edit → Settings → WYSIWYG → Formula font style** sets Normal, Bold, Italic
or Bold Italic for all formulas. Normal already italicizes Latin variables.
The style and size (6–120 pt) belong to your profile, not the Markdown file.

![The same sum in line and block layouts, in all four styles](formula-styles.png)

## Code highlighting

Choose **Edit → Settings → Code highlighting**. Select Classic (default),
Ink, Visual Studio or NetBeans, check the example and press OK.
The first word after a fence of backticks
or tildes selects the language. For example:

```cpp
int n = 42; // answer
return n;
```

Supported labels: `cpp`, `c++`, `cxx`, `cc`; `python`, `py`; `bash`, `sh`,
`shell`; `php`; `sql`; `json`; `javascript`, `js`; `yaml`, `yml`; `xml`;
`html`, `htm`.
Case is ignored. Unknown
labels give plain text. Inline and indented code keep their usual formatting.
The editor uses the palette for the background behind the code. PDF and
printing use the style's **print** colors on white or black text in
**Monochrome**. Borders and gray backgrounds appear only on screen.

**Open styles folder** opens `modules/highlights/styles` under the Qt user
configuration folder (normally `%LOCALAPPDATA%\Markpad\Markpad` on Windows,
`~/.config/Markpad/Markpad` on Linux). The installed examples are in
`modules/highlights` beside `markpad.exe` or under `share/markpad` on Linux.

1. Copy `styles/classic.json` into your styles folder as `course.json`.
   Change `id` to `course`, `name` to `Course`, and the `keyword` colors in
   `light`, `dark`, `print` to `#0047AB`, `#9CCAFF`, `#702020` respectively.
2. For another C++ label, create a sibling `languages` folder next to
   `styles`. Save this as `languages/course.json`:

```json
{"version":1,"id":"course-cpp","lexer":"cpp","aliases":["coursecpp"]}
```

3. Choose **Reload**, select Course and press OK. Use `coursecpp` as the
   language label. A profile with the same ID replaces the entire installed
profile. Use unique aliases and UTF-8 JSON up to 64 KiB per file.

### Add a programming language

In **Edit → Settings → Code highlighting**, choose **Open languages folder**.
Save the following as `pascal.json` there, click **Reload**, then **OK**.
Use `pascal` or `pas` as the language on a fenced code block. Reload after
changing the file to highlight existing blocks with the new rules.

```json
{
  "version": 2,
  "id": "pascal",
  "lexer": "generic",
  "aliases": ["pascal", "pas"],
  "caseSensitive": false,
  "keywords": ["begin", "end", "if", "then", "else", "var"],
  "types": ["integer", "real", "string"],
  "literals": ["true", "false", "nil"],
  "numbers": "standard",
  "lineComments": ["//"],
  "blockComments": [{"start": "(*", "end": "*)"}, {"start": "{", "end": "}"}],
  "strings": [{"start": "'", "end": "'", "escape": "double"}]
}
```

```pascal
var answer: Integer;
begin
  answer := 42; (* a block comment *)
  writeln('It''s ', answer);
end.
```

Version 2 requires `id`, `lexer` and `aliases`. Omitted lists are empty.
Words are case-sensitive by default. Use letters, digits and underscores,
starting with a letter or underscore. Each word can appear in only one
list. Named literals use the keyword color. `numbers` accepts `standard`
(default), `signed` (include a leading minus), `json` (decimal numbers with
an optional exponent, no leading zeros) or `off`.

Each comment or string list accepts up to 16 entries. Delimiters are
literal sequences of 1–16 printable ASCII characters without spaces.
Opening delimiters must be unique; the longest match wins. Block comments
end at the first closing delimiter. Strings support `escape` values
`backslash` (default), `double` (repeat the closing delimiter) or `none`.
Set `multiline` to `true` for strings spanning lines.

Use `generic` for a new language. The `cpp`, `php`, `bash` and `javascript`
scanners add special handling such as C++ raw strings or shell variables.
The `yaml` scanner distinguishes mapping keys, anchors, aliases and block
scalars. The `xml` scanner distinguishes element names, attributes, entity
references and processing instructions. These rules highlight code without
validating the document or resolving external references.
HTML uses the XML scanner for basic markup highlighting. Quote attribute
values for string highlighting. Inline JavaScript and CSS have no separate
highlighting inside HTML blocks.
To modify an existing language, copy its installed JSON into your languages
folder and keep its ID. Version 1 alias files still work.

If Reload reports a file error, the last valid version remains available.
Correct or remove the file and reload. If the selected style disappears,
Markpad uses Classic. Cancel discards changes made in the dialog.

## Save and export

Press **Ctrl+S** to save the Markdown source. To create a PDF, check the paper
size, orientation and margins under **Edit → Settings → Page**, then choose
**File → Export → PDF**.
