# Renderer Capability Tour

Open this file in Shiny Chainsaw. It is intentionally one document that
exercises the renderer, Markdown Extra, the adaptive widgets, and both local
diagram backends.

## Graphviz diagram

This fence should become a rendered graph, not a code block:

```dot
digraph G {
    rankdir=LR;
    Start [shape=box];
    Parse [shape=box];
    Render [shape=box];
    Diagram [shape=box];

    Start -> Parse -> Render;
    Render -> Diagram [label="dot / pikchr fence"];
    Render -> Table [label="adaptive widget"];
}
```

Other Graphviz layout names work too: `neato`, `fdp`, `sfdp`, `twopi`,
`circo`, `osage`, and `patchwork`.

## Pikchr diagram

This fence should become a Pikchr drawing:

```pikchr
arrow right 200% "Markdown" "Source"
box rad 10px "Markdown" "Renderer" fit
arrow right 200% "Adaptive" "Widgets"
box same "GtkTextView" "View" fit
```

## Adaptive table

Resize the window while this table is visible. Cells wrap, the table narrows
with the window, and alternate rows use the theme-aware zebra tint.

| Feature | What should happen | Status |
|:--------|:-------------------|:------:|
| Long cell wrapping | This deliberately long description should wrap inside the cell instead of forcing the table wider than the window. | Works |
| Alignment | Left, centered, and right-aligned columns keep their alignment. | Works |
| Inline formatting | **Bold**, *italic*, `code`, and [links](https://example.com) all render inside cells. | Works |
| Zebra rows | Alternate body rows are tinted using the current theme foreground colour. | Works |

## Raw HTML and code

Raw HTML stays visible as proportional text rather than a monospace block:

<div class="note">
  This is literal HTML, not executed page markup.
</div>

Code still uses monospace:

```c
static void render_document(MdNode *doc);
```

Inline code such as `md_render_to_buffer()` is monospace too.

## Markdown Extra

Term
: A definition list item with **formatting** and a [link](https://example.com).

HTML is an abbreviation.

*[HTML]: Hyper Text Markup Language

A footnote reference appears here.[^details]

[^details]: Footnotes can contain multiple paragraphs.

    This is the second paragraph of the footnote.

## GFM

- [x] Task list item
- [ ] Open task
- ~~Strikethrough~~
- Autolink: https://example.com

> A blockquote with **bold** text.

---

If the graph sections show code instead of drawings, the build is missing the
Graphviz or librsvg optional dependency.
