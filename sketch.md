# Markpad UI Sketch

Markpad uses three editable modes for the same Markdown document:

- **Markdown** — edit the Markdown source directly.
- **WYSIWYG (continuous layout)** — edit the formatted document without visible page boundaries.
- **WYSIWYG (page layout)** — edit the formatted document with page boundaries and pagination.

```text
+---------------------------------------------------------------------------------------+
| File | Edit | Format | View | Help                                                    |
+---------------------------------------------------------------------------------------+
| <Tool Bar>                                                            | <Mode Switch> |
+---------------------------------------------------------------------------------------+
| <Editable Workspace: mode-dependent editor>                                           |
|                                                                                       |
|                                                                                       |
|                                                                                       |
|                                                                                       |
|                                                                                       |
|                                                                                       |
|                                                                                       |
|                                                                                       |
|                                                                                       |
|                                                                                       |
|                                                                                       |
|                                                                                       |
|                                                                                       |
|                                                                                       |
|                                                                                       |
|                                                                                       |
+---------------------------------------------------------------------------------------+
| <Status Bar>                                                                          |
+---------------------------------------------------------------------------------------+
```

## Elements

- Menu Bar
  - File
    - New
    - Open
    - Save
    - Save As
    - <SEPARATOR>
    - Export
      - PDF
      - HTML
    - Print
    - <SEPARATOR>
    - Exit
  - Edit
    - Undo
    - Redo
    - Cut
    - Copy
    - Paste
    - <SEPARATOR>
    - Settings
  - Format
    - Heading
      - H1
      - H2
      - H3
      - H4
      - H5
      - H6
    - Bold
    - Italic
    - Strikethrough
    - Blockquote
    - Code
    - Horizontal Line
    - Link
    - Image
    - Table
    - List
      - Ordered
      - Unordered
  - View
    - Full Screen
    - Zoom In
    - Zoom Out
    - Reset Zoom
    - <SEPARATOR>
    - Switch Mode
      - Markdown
      - WYSIWYG (Continuous layout)
      - WYSIWYG (Page layout)
  - Help
- Tool Bar
  - File.New
  - File.Open
  - File.Save
  - <SEPARATOR>
  - Edit.Undo
  - Edit.Redo
  - Edit.Settings
  - <SEPARATOR>
  - Format.Heading
  - Format.Bold
  - Format.Italic
  - Format.Strikethrough
  - Format.Blockquote
  - Format.Code
  - Format.Horizontal Line
  - Format.Link
  - Format.Image
  - Format.Table
  - Format.List
  - Format.List.Ordered
  - Format.List.Unordered
  - <SEPARATOR>
  - View.Switch Mode.Markdown
  - View.Switch Mode.WYSIWYG (Continuous layout)
  - View.Switch Mode.WYSIWYG (Page layout)
- Editable Workspace
  - Markdown mode: Markdown source editor with syntax highlighting
  - WYSIWYG (Continuous layout): editable formatted document without page boundaries
  - WYSIWYG (Page layout): editable formatted document with page boundaries
  - All modes edit the same document; switching modes preserves unsaved changes
- Status Bar
  - Number of characters / Number of words / Number of lines
  - Number of pages (in paginated WYSIWYG mode)
  - UTF-8 encoding and BOM state

## Settings

- General
  - Language
  - Theme
  - Auto Save
    - Enabled
    - Interval: 60 seconds
    - Recovery file location: next to the working document
    - Recovery prompt after an abnormal shutdown
  - Default File Location
    - Folder of the last opened or saved document
- Editor
  - Font Size
  - Font Family
  - Line Numbers
  - Word Wrap
- WYSIWYG
  - Heading font and size
    - H1
    - H2
    - H3
    - H4
    - H5
    - H6
  - Body font and size
  - Paragraph alignment
  - Line spacing
  - Paragraph spacing
  - Indentation
  - Control symbols
    - Spaces
    - Tabs
    - Line breaks
    - Paragraph ends
- Page
  - Page Size
  - Orientation
  - Margins
  - Show Page Numbers
  - Include Table of Contents
- Shortcuts
  - Customize Shortcuts

## Document lifecycle

- Changing a document marks it as modified.
- Auto Save writes a recovery copy next to the working document every 60 seconds.
- An explicitly open or saved document is not replaced silently by Auto Save.
- Closing or abandoning a document with unsaved changes offers Save, Discard, and Cancel.
- Save writes the recovery state and the selected UTF-8/BOM state to the working file.
- After an abnormal shutdown, the application detects the recovery copy and offers to restore it.
