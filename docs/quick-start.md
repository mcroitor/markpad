# Quick start

Open a Markdown file with **Ctrl+O**. **File → Recent…** lists the last five
files you opened or saved, most recent first.

Switch views while editing the same document:

- **Alt+1** — edit Markdown source. Press **F9** to navigate headings, tables, images and links.
- **Alt+2** — edit formatted text in a continuous view.
- **Alt+3** — check page breaks and margins before printing.

## Find and replace

Press **Ctrl+F** to find text or **Ctrl+H** to replace it. From a formatted
view, confirm the switch to Markdown. Search includes unsaved edits and markup:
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

## Save and export

Press **Ctrl+S** to save the Markdown source. To create a PDF, check the paper
size, orientation and margins under **Edit → Settings → Page**, then choose
**File → Export → PDF**.
