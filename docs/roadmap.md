# Roadmap

Tracked against the checklist in `AGENTS.md`.

## Scope

Shiny Chainsaw targets a **single superset spec with feature flags**, not three
separate parsers. The core is **CommonMark**; **GFM** and **Markdown Extra**
are layered on as extension flags. One AST + one renderer serves all flavors —
differences live only in what the parser produces.

Flavors:

- **CommonMark** — the full base spec (blocks + inlines).
- **GFM** — CommonMark + tables, task lists, strikethrough, autolinks,
  fenced-code lang, raw-HTML filtering.
- **Markdown Extra** — tables (looser syntax), definition lists, footnotes,
  abbreviations, attribute IDs/classes.

> Note: Extra is derived from the 2004 Markdown.pl, not CommonMark, so tables
> and footnotes overlap semantically with GFM. Reuse the GFM table node for
> Extra's looser table syntax rather than duplicating it.

## Milestone 1 — Project scaffolding (done)

- [x] Meson + Ninja build for GTK3
- [x] `MdApp` GTK application with a scrolling `GtkTextView`
- [x] Pure-C parser skeleton with escaping + `<p>` wrapper
- [x] Assert-based parser unit tests wired into `meson test`

## Milestone 2 — CommonMark: block parsing

- [x] AST scaffold: `MdNode { kind, ... }`, `MdOptions` flags struct
- [x] Headings (`#`–`######`)
- [x] Paragraphs and hard line breaks
- [x] Unordered / ordered lists (incl. nesting)
- [x] Fenced and indented code blocks
- [x] Blockquotes
- [x] Thematic breaks (`---`, `***`)
- [x] HTML escaping and raw HTML passthrough policy
- [x] CommonMark `spec.txt` conformance harness wired into `meson test`

## Milestone 3 — CommonMark: inline parsing

- [x] Bold / italic / code spans
- [x] Links and images
- [x] Entity refs and character escapes
- [x] CommonMark conformance green on the inline sections

## Milestone 4 — GFM extensions

- [x] Strikethrough
- [x] Fenced-code language tags
- [x] Autolinks (www, email)
- [x] Tables
- [x] Task lists
- [x] Raw-HTML filtering policy
- [x] GFM `spec.txt` conformance harness

## Milestone 5 — Markdown Extra extensions

- [x] Tables (reuses the GFM table node)
- [x] Definition lists
- [x] Footnotes
- [x] Abbreviations
- [x] Attribute IDs / classes (`{:#id}`)
- [x] Table-driven Extra tests (no official suite; written from the docs)

## Milestone 6 — Rendering

- [x] Renderer walks the AST block by block / inline by inline
- [x] `md_render_html` emits HTML for the conformance harness
- [x] Styling through named `GtkTextTag`s (`md-heading1`, `md-bold`, `md-mono`,
      …) rather than markup strings, so user content never needs escaping
- [x] Syntax-aware styling for code blocks
- [x] Zoom styling via a `GtkCssProvider`
- [x] Reserve monospace for code spans and code blocks only
- [x] Replace the monospace table block with an adaptive, wrapping table widget
- [x] Render literal raw HTML proportionally instead of as a monospace block
- [x] Scale images and diagrams with the window instead of once at load time
- [x] Render `dot`/Graphviz fenced blocks locally through `libgvc`
- [x] Render `pikchr` fenced blocks through the vendored C library
- [ ] Add a lightweight local Mermaid backend without a browser or service
- [ ] CSS theme file in `data/`

## Milestone 7 — UX

- [x] File open dialog + CLI arg
- [x] Recent files (menu submenu, persisted in the user config dir)
- [x] Keyboard shortcuts (open, search, sidebar, zoom, quit)
- [x] Live reload on file change

## Milestone 8 — Release engineering

- [x] Conformance suites run in the RPM build (they are green, so they no
      longer need to be skipped)
- [x] CI: build, every test suite, lint, valgrind; render suite under `xvfb`
- [x] Robustness suite: truncated, deeply nested, and malformed input under
      valgrind
- [x] Generated CommonMark fixture (`scripts/gen-commonmark-spec.py`) instead of
      a hand-copied one
- [x] Debian packaging in `debian/` (debhelper's Meson buildsystem), built for
      Debian 12 and Debian 13
- [x] Tagged releases: a `v*` tag runs `.github/workflows/release.yml`, which
      builds the source tarball, the RPMs and the `.deb`s and attaches them to a
      GitHub Release
- [ ] Flatpak manifest for Flathub; the reverse-DNS application id is in place,
      the manifest, MetaInfo and screenshots are not

## Design notes

- Keep `parser.c` free of GTK includes; test it headlessly.
- Add `MdOptions` and the AST `kind` enum **now** — retrofitting an AST is far
  harder than growing one.
- Return `GError *` from any fallible operation; never swallow errors.
- Favor `GString` over manual buffers while building HTML.
- Use CommonMark + GFM `spec.txt` as table-driven vectors; report % passing.