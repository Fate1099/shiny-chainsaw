# AGENTS.md

Guidance for AI agents and contributors working in this repository.

## Project

Shiny Chainsaw is a C11 + GTK3 Markdown viewer built with Meson. The Markdown
parser is in-repo; there is no external renderer. CI is GitHub Actions
(`.github/workflows/ci.yml`): configure, build, every test suite under `xvfb`,
lint, and valgrind on the headless suites.

## Build & run

```sh
meson setup build
ninja -C build
./build/src/shiny-chainsaw -f path/to/file.md   # or no arg -> file picker
```

- Re-run `meson setup --reconfigure build` after adding or removing sources;
  Meson does not pick up new files otherwise.
- Dependencies beyond GTK3: `libsoup-3.0` (remote image loading), optional
  `libgvc`/`libcgraph` (Graphviz diagrams), and optional `librsvg-2.0` (Pikchr
  SVG rasterisation) — see `src/meson.build`. Without a backend, diagram
  fences render as code blocks.

## Testing

```sh
meson test -C build                              # all suites, currently green
xvfb-run -a meson test -C build --print-errorlogs # CI form; display suites run
meson test -C build test_parser                  # single test/suite
```

- Suites: `unit` (`test_parser`, `test_extra`, `test_recent`), `conformance`
  (`commonmark-spec`, `gfm-spec`), `robustness` (`test_robustness`), `render`
  (`render`, `render-features`, `live-reload`).
- Conformance feeds the vendored `tests/spec/` files through `md_parse` +
  `md_render_html` and diffs HTML line-accurately, so blank-line and indentation
  details count. Current result: 652/652 CommonMark and 677/677 GFM. Report
  pass percentage when changing the parser.
- In `tests/spec/gfm.txt`, each example fence carries the extension flag from
  the spec (`example autolink`, `table`, `strikethrough`, `tasklist`,
  `tagfilter`); the harness enables only those features for that example. GFM
  core (raw-HTML grammar) is always on in `gfm` mode.
- Do not hand-edit the spec fixtures. Regenerate `gfm.txt` with
  `python3 scripts/gen-gfm-spec.py`, and `commonmark.txt` with
  `python3 scripts/gen-commonmark-spec.py` (defaults to 0.31.2; use
  `--version` to change it).
- Parser, conformance, and robustness binaries compile `src/parser.c` directly.
  `test_recent` compiles only `src/recent.c`; the render/live-reload binaries
  also link GTK and libsoup. Parser tests are table-driven plain asserts: raw
  Markdown in, expected HTML out.
- The `robustness` suite feeds truncated, deeply nested, and invalid-UTF-8 input
  through the parser and asserts no crash or leak. Add bounds regressions there
  (e.g. a line shorter than the container indent, a task marker cut off at EOL).
- `test_render` drives `md_render_to_buffer` against a `GtkTextView`.
  `test_live_reload` drives the real `GtkApplication` using a test-only
  application id and a temporary `XDG_CONFIG_HOME`, then asserts the file monitor
  re-renders, the recent list is written, and the `open-recent` action and
  `md_app_reload` work. Both need a display and print `skipped` (exit 0) when
  `gtk_init_check()` fails, so headless runs do not fail.
- CI runs valgrind only on headless binaries: `test_parser`, both `spec_tests`
  invocations, `test_robustness`, and `test_recent`. GTK suites are excluded
  because thread pools show up as "possibly lost".

## Lint

```sh
meson compile -C build lint
```

- `clang-format` runs `--dry-run --Werror` only; it never auto-fixes. Fix with
  `clang-format -i <files>`.
- `clang-tidy` uses the ninja compile database at `-p build`, so `build/` must
  already exist (run `meson setup build` first).
- Missing tools are skipped, not fatal.
- `src/pikchr.c`/`pikchr.h` are vendored generated C89 and deliberately excluded
  from clang-format/clang-tidy; do not reformat them.
- Style is not LLVM-default: `.clang-format` sets `BreakBeforeBraces: Allman`,
  `IndentWidth: 4`, `ColumnLimit: 100`, `PointerAlignment: Left`.

## Architecture

- `src/main.c` — translates `-f`/`--file` into a positional argument so
  GApplication's `open` signal handles it (works for a fresh launch and for a
  handoff to an already-running instance).
- `src/app.c` — `GtkApplication`
  (`io.github.Fate1099.shiny-chainsaw`, `G_APPLICATION_HANDLES_OPEN`), window,
  read-only `GtkTextView`, sidebar, search, zoom, recent menu. It enables all
  GFM flags and all Markdown Extra flags.
- `src/parser.c` — pure Markdown -> AST (`MdNode`) plus `md_render_html()`; GLib
  only.
- `src/render.c` — AST -> `GtkTextBuffer` with named `GtkTextTag`s, adaptive
  anchored widgets for tables and images, image loading via libsoup, optional
  Graphviz rendering for `dot`/`graphviz` fences, and Pikchr rendering through
  the vendored C library.
- `src/recent.c` — recently opened files: read/add/write of one absolute path
  per line in `<XDG config dir>/shiny-chainsaw/recent.txt`, most recent first,
  capped at `MD_RECENT_MAX` (10). GLib only, so it is testable headlessly.
- `src/shortcuts.c` — one `SHORTCUTS[]` table registers every app action and
  accel; add shortcuts there, not ad hoc. Rows can carry an argument type (e.g.
  `open-recent` takes a path) so menu items can pass a target to their action.
- `data/manual.md` is the bundled default document, compiled in via
  `data/shiny-chainsaw.gresource.xml`.

**Pure core**: `parser.c`/`parser.h` must never include GTK headers. Parsing is
GLib-only; GTK touches only `app.c`/`render.c`. Breaking this breaks the headless
tests.

**One parser, feature flags**: CommonMark is the core; GFM and Markdown Extra are
`MdFeature` bit flags in `MdOptions`, not separate parsers. Extra support covers
tables, definition lists, footnotes, abbreviations, and special attributes; the
official Markdown Extra docs are the source of truth (there is no spec suite).

## Environment quirks

- The GSettings schema
  (`data/io.github.Fate1099.shiny-chainsaw.gschema.xml`) is only usable after
  install. Running from `build/` without installing makes `image-max-width`
  silently fall back to `0` (auto-fit images) rather than erroring.
- `build/`, `build-rpm/`, `dist/`, `meson-dist/` are generated and gitignored.

## Packaging

### RPM

```sh
./packaging/build-rpm.sh            # RPMs into dist/rpmbuild/
./packaging/build-rpm.sh install    # build + sudo dnf install
```

Requires `rpmbuild` and the `%meson` macros (`redhat-rpm-config`). The script
fails if `Version:` in `packaging/shiny-chainsaw.spec` does not match `version:`
in `meson.build` — bump both together. It builds a separate release build in
`build-rpm/` and runs every suite, conformance included; the render and
live-reload suites skip themselves in the headless build environment.

### Debian

```sh
dpkg-buildpackage -b -uc -us       # .deb beside the source tree
```

`debian/rules` uses debhelper's Meson buildsystem (debhelper >= 12, so Debian 12
and 13 both work). Keep `debian/changelog`'s version in sync with `meson.build`
and the RPM spec when releasing.

### Releases

Pushing a `v*` tag runs `.github/workflows/release.yml`: it checks the tag against
`version:` in `meson.build`, builds a source tarball with `meson dist`, feeds
that archive to `rpmbuild` in a `fedora:44` container (the spec's `%check` runs
every suite), builds `.deb`s in `debian:12` and `debian:13` containers, and
attaches everything to a GitHub Release. `ci.yml` only runs on pushes to `main`
and pull requests. The `release` job has no checkout, so its `gh` commands rely
on the job-level `GH_TOKEN`/`GH_REPO` env; do not remove them. Release asset
names must be unique (the Debian matrix renames its `.deb` with the suite),
and keep the single publisher job plus its concurrency group: `gh release
create` can delete the whole release when any asset upload fails.

## Conventions

- **Ownership**: GLib conventions; functions returning new references use `_new`
  and are documented `(transfer full)`.
- **Errors**: propagate via `GError **` out-params; never swallow.
- **Naming**: `md_scope_verb` (e.g. `md_parse`, `md_app_open_file`).
- **Comments**: only *why*, not *what*.
- **Memory**: pair every `g_` allocation with `g_free`/`g_object_unref`; valgrind
  any change that touches memory before merging.
- **Security**: escape user content before it reaches a markup/rendering layer;
  no fixed-size buffers.
- **Rendering**: monospace is for code spans and code blocks only. Do not add
  monospace-only layouts for prose, raw HTML, tables, or diagram fallbacks;
  those must use proportional, adaptive widgets that wrap with the window.

## Status

CommonMark block/inline parsing and the AST satisfy the vendored spec suites
(652/652 CommonMark, 677/677 GFM). Implemented: headings, paragraphs, lists
(incl. nesting), blockquotes, code, links/images, emphasis, GFM tables
(glyph-width aligned), strikethrough, task lists, autolinks (bare `www.`,
`http://`, `ftp://`, e-mail, `mailto:`/`xmpp:`), GFM raw-HTML grammar and the
disallowed-raw-HTML filter, Markdown Extra tables, definition lists, footnotes,
abbreviations and special attributes, local Graphviz and Pikchr diagram
fences, adaptive table/image rendering, proportional raw HTML, file
open/search/zoom/shortcuts, live reload of the open file, and a recent-files
list persisted in the user config dir. GNOME integration follows the dark
colour scheme and focuses the existing window when another file is opened.

Details: `docs/roadmap.md`, `docs/design-notes.md`, `CHANGELOG.md`.
