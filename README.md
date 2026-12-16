# Markpad input package

**Working project:** [Build and run](BUILD.md) · [Requirements](TASK.md) · [Design](DESIGN.md) · [Plan and verification matrix](PLAN.md) · [Qt prototype results](prototype/RESULTS.md).

Start with [Markpad-task.md](Markpad-task.md). It includes a launch prompt, the confirmed scope, proposed acceptance criteria and decisions for Stage 1. [sketch.md](sketch.md) is the unchanged UI sketch. Where the sketch mentions saving recovery state, AC-04 and AC-05 clarify the intended behavior for approval.

Use disposable copies of the [fixtures](fixtures/). Some contain significant trailing spaces, a missing final newline, a BOM or CRLF. One deliberately contains invalid bytes. Avoid automatic newline conversion, whitespace cleanup and Unicode normalization. Verify from the fixture directory with `sha256sum -c SHA256SUMS` before testing.

## Candidate checks

| Check | Inputs | Action and expected result |
|---|---|---|
| EX-01 · AC-01, AC-04 | `preserve-lf.md`, `preserve-crlf-bom.md` | Cycle through all views, then Save As with unchanged BOM choice. Compare every byte with the input. |
| EX-02 · AC-01, AC-02, AC-03 | Both `preserve-*` files | In each visual mode separately select only MARKER and type REVISED. Save and compare with the corresponding `expected-*` file. Undo to the initial content and verify exact restoration. |
| EX-03 · AC-04 | `bad-utf8.md` | Try opening the malformed file from a document that has been saved. Expect a diagnostic. Keep the previous document usable. |
| EX-04 · AC-03, AC-06 | `clipboard.md` | Copy the first paragraph to the end in a different visual mode. Inspect source, emphasis, link and formula. Cut, switch, undo and redo. |
| EX-05 · AC-06 | `math.md` | Expect six successful expression occurrences in total, including the last repeated formula. Expect three local diagnostics. The ordinary text and code section contains no formulas. Edit an invalid expression, apply, undo, cancel and export. |
| EX-06 · AC-06 | `math-limit.md` | The 4,097-byte body remains editable. Render the following expression normally. |
| EX-07 · AC-07 | `insert-break.md` | Place the caret between Before and After. Invoke Format → Page Break. Compare with `expected-break.md`. Undo and compare with the input. |
| EX-08 · AC-07, AC-08 | `breaks.md` | With A4, 20 mm margins, 11 pt body, 18 pt H1 and contents off, expect two pages under the proposed edge policy. Leading, repeated and trailing markers add no empty page. The inline and fenced examples stay literal. |
| EX-09 · AC-08, AC-09, AC-11, AC-12 | `pages.md` | Check first and last A markers, R001–R090 in the table and L001–L100 in code. Each body item occurs exactly once. Verify the end marker. Compare page maps across zoom levels and outputs. Repeat with contents and numbering on. |
| EX-10 · AC-10 | `content.md` | Replace Unsaved token with CURRENT without saving. Export HTML. Verify current content, escaped markup, inactive custom scheme, blocked and missing images, readable alt text and zero automatic network requests. |
| EX-11 · AC-05 | A writable copy of `clipboard.md` | Use three successive revisions as described in AC-05. Repeat with an untitled file and a separate test profile. Do not terminate a session containing personal data. |
| EX-12 · AC-13, AC-14 | Entire set | Run in an isolated user profile on both target platforms. Record the actual build, graphics, font and print environments. Exercise keyboard navigation and display scaling. |

These examples do not exhaust the acceptance criteria. Derive the remaining checks in Stage 3, including unavailable storage, font changes, large elements, shortcut conflicts, real image embedding and cancelled operations. The [TeXRender probe notes](TeXRender-check.md) describe a separate dependency check.
