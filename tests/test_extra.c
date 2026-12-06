#include "parser.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef struct
{
    const char* name;
    const char* input;
    const char* expected;
} Case;

/* Extra tables, definition lists, footnotes, abbreviations and attributes. */
static const Case EXTRA_CASES[] = {
    {"extra table without outer pipes", "| a | b |\n|---|---|\n| 1 | 2 |",
     "<table>\n<thead>\n<tr>\n<th>a</th>\n<th>b</th>\n</tr>\n</thead>\n<tbody>\n<tr>\n<td>1</"
     "td>\n<td>2</td>\n</tr>\n</tbody>\n</table>\n"},
    {"definition list simple", "Apple\n:   Pomaceous fruit.\n\nOrange\n:   Citrus.\n",
     "<dl>\n<dt>Apple</dt>\n<dd>Pomaceous fruit.</dd>\n<dt>Orange</dt>\n<dd>Citrus.</dd>\n</dl>\n"},
    {"definition list loose", "Apple\n\n:   Pomaceous fruit.\n",
     "<dl>\n<dt>Apple</dt>\n<dd>\n<p>Pomaceous fruit.</p>\n</dd>\n</dl>\n"},
    {"definition list multiple terms and definitions",
     "Term 1\nTerm 2\n:   Definition a\n\nTerm 3\n:   Definition b\n",
     "<dl>\n<dt>Term 1</dt>\n<dt>Term 2</dt>\n<dd>Definition a</dd>\n<dt>Term 3</dt>\n<dd>"
     "Definition b</dd>\n</dl>\n"},
    {"definition list multiple definitions", "Term\n: def\n: second\n",
     "<dl>\n<dt>Term</dt>\n<dd>def</dd>\n<dd>second</dd>\n</dl>\n"},
    {"definition list block content", "Term\n: para\n\n    > quote\n",
     "<dl>\n<dt>Term</dt>\n<dd>\n<p>para</p>\n<blockquote>\n<p>quote</p>\n</blockquote>\n</dd>\n"
     "</dl>\n"},
    {"definition list lazy continuation", "Apple\n: def with\n  lazy continuation\n",
     "<dl>\n<dt>Apple</dt>\n<dd>def with\nlazy continuation</dd>\n</dl>\n"},
    {"heading attributes", "## Header {#h .main lang=fr}\n",
     "<h2 id=\"h\" class=\"main\" lang=\"fr\">Header</h2>\n"},
    {"heading attributes after closing hashes", "## H ## {#id}\n", "<h2 id=\"id\">H</h2>\n"},
    {"heading attributes before closing hashes", "## H {#id} ##\n", "<h2 id=\"id\">H</h2>\n"},
    {"setext heading attributes", "Header {#h1}\n========\n", "<h1 id=\"h1\">Header</h1>\n"},
    {"setext heading attributes with emphasis", "foo *bar* {#id}\n===\n",
     "<h1 id=\"id\">foo <em>bar</em></h1>\n"},
    {"inline link attributes", "[link](url){#id .class}\n",
     "<p><a href=\"url\" id=\"id\" class=\"class\">link</a></p>\n"},
    {"reference link attributes", "[link][id]\n\n[id]: url \"title\" {#x .y}\n",
     "<p><a href=\"url\" title=\"title\" id=\"x\" class=\"y\">link</a></p>\n"},
    {"image attributes", "![img](url){#id .class}\n",
     "<p><img src=\"url\" alt=\"img\" id=\"id\" class=\"class\" /></p>\n"},
    {"reference image attributes", "![alt][id]\n\n[id]: /img {#pic .wide}\n",
     "<p><img src=\"/img\" alt=\"alt\" id=\"pic\" class=\"wide\" /></p>\n"},
    {"fenced code attributes", "~~~{.html #ex}\ncode\n~~~\n",
     "<pre><code id=\"ex\" class=\"html\">code\n</code></pre>\n"},
    {"footnote basic", "That's text.[^1]\n\n[^1]: And that's the footnote.\n",
     "<p>That's text.<sup id=\"fnref:1\"><a href=\"#fn:1\" class=\"footnote-ref\" "
     "role=\"doc-noteref\">1</a></sup></p>\n<div class=\"footnotes\" "
     "role=\"doc-endnotes\">\n<hr />\n<ol>\n<li id=\"fn:1\" role=\"doc-endnote\">\n<p>And that's "
     "the footnote. <a href=\"#fnref:1\" class=\"footnote-backref\" "
     "role=\"doc-backlink\">\xE2\x86\xA9\xEF\xB8\x8E</a></p>\n</li>\n</ol>\n</div>\n"},
    {"footnote repeated reference", "a[^1] b[^1]\n\n[^1]: note\n",
     "<p>a<sup id=\"fnref:1\"><a href=\"#fn:1\" class=\"footnote-ref\" "
     "role=\"doc-noteref\">1</a></sup> b<sup id=\"fnref2:1\"><a href=\"#fn:1\" "
     "class=\"footnote-ref\" role=\"doc-noteref\">1</a></sup></p>\n<div class=\"footnotes\" "
     "role=\"doc-endnotes\">\n<hr />\n<ol>\n<li id=\"fn:1\" role=\"doc-endnote\">\n<p>note <a "
     "href=\"#fnref:1\" class=\"footnote-backref\" "
     "role=\"doc-backlink\">\xE2\x86\xA9\xEF\xB8\x8E</a> <a href=\"#fnref2:1\" "
     "class=\"footnote-backref\" role=\"doc-backlink\">\xE2\x86\xA9\xEF\xB8\x8E</a></p>\n</li>\n"
     "</ol>\n</div>\n"},
    {"footnote multiple paragraphs", "Text[^a]\n\n[^a]: one\n\n    two\n",
     "<p>Text<sup id=\"fnref:a\"><a href=\"#fn:a\" class=\"footnote-ref\" "
     "role=\"doc-noteref\">1</a></sup></p>\n<div class=\"footnotes\" "
     "role=\"doc-endnotes\">\n<hr />\n<ol>\n<li id=\"fn:a\" role=\"doc-endnote\">\n<p>one</p>\n"
     "<p>two <a href=\"#fnref:a\" class=\"footnote-backref\" "
     "role=\"doc-backlink\">\xE2\x86\xA9\xEF\xB8\x8E</a></p>\n</li>\n</ol>\n</div>\n"},
    {"footnote reference inside footnote", "Text[^a]\n\n[^a]: first [^b]\n\n[^b]: second\n",
     "<p>Text<sup id=\"fnref:a\"><a href=\"#fn:a\" class=\"footnote-ref\" "
     "role=\"doc-noteref\">1</a></sup></p>\n<div class=\"footnotes\" "
     "role=\"doc-endnotes\">\n<hr />\n<ol>\n<li id=\"fn:a\" role=\"doc-endnote\">\n<p>first <sup "
     "id=\"fnref:b\"><a href=\"#fn:b\" class=\"footnote-ref\" role=\"doc-noteref\">2</a></sup> "
     "<a href=\"#fnref:a\" class=\"footnote-backref\" "
     "role=\"doc-backlink\">\xE2\x86\xA9\xEF\xB8\x8E</a></p>\n</li>\n<li id=\"fn:b\" "
     "role=\"doc-endnote\">\n<p>second <a href=\"#fnref:b\" class=\"footnote-backref\" "
     "role=\"doc-backlink\">\xE2\x86\xA9\xEF\xB8\x8E</a></p>\n</li>\n</ol>\n</div>\n"},
    {"undefined footnote is literal", "Text[^missing]\n", "<p>Text[^missing]</p>\n"},
    {"abbreviation",
     "HTML and W3C.\n\n*[HTML]: Hyper Text Markup Language\n"
     "*[W3C]:  World Wide Web Consortium\n",
     "<p><abbr title=\"Hyper Text Markup Language\">HTML</abbr> and <abbr title=\"World Wide "
     "Web Consortium\">W3C</abbr>.</p>\n"},
    {"abbreviation empty definition", "HTML and text.\n\n*[HTML]:\n",
     "<p><abbr>HTML</abbr> and text.</p>\n"},
    {"abbreviation word boundaries", "HTML5 and HTML.\n\n*[HTML]: Hyper Text Markup Language\n",
     "<p>HTML5 and <abbr title=\"Hyper Text Markup Language\">HTML</abbr>.</p>\n"},
    {"abbreviation multiple words",
     "Operation Tigra Genesis is going well.\n\n"
     "*[Tigra Genesis]:\n",
     "<p>Operation <abbr>Tigra Genesis</abbr> is going well.</p>\n"},
    {"abbreviation in image alt text", "![HTML](img)\n\n*[HTML]: Hyper Text Markup Language\n",
     "<p><img src=\"img\" alt=\"HTML\" /></p>\n"},
    {"definition list ends before paragraph", "Term\n: def\n\nNext paragraph.\n",
     "<dl>\n<dt>Term</dt>\n<dd>def</dd>\n</dl>\n<p>Next paragraph.</p>\n"},
};

static const Case DISABLED_CASES[] = {
    {"definition list disabled", "Apple\n:   Pomaceous fruit.\n",
     "<p>Apple\n:   Pomaceous fruit.</p>\n"},
    {"abbreviation disabled", "HTML\n\n*[HTML]: Hyper Text Markup Language\n",
     "<p>HTML</p>\n<p>*[HTML]: Hyper Text Markup Language</p>\n"},
};

static void run_case(const Case* c, const MdOptions* options)
{
    GError* error = NULL;
    gchar* html = md_parser_parse(c->input, options, &error);
    assert(error == NULL);
    assert(html != NULL);
    if (strcmp(html, c->expected) != 0)
    {
        fprintf(stderr, "FAIL: %s\n  input:    %s\n  expected: %s\n  got:      %s\n", c->name,
                c->input, c->expected, html);
        assert(!"case mismatch");
    }
    g_free(html);
}

int main(void)
{
    MdOptions opts = md_options_default();
    md_options_set(&opts, MD_FEATURE_EXTRA_TABLES, TRUE);
    md_options_set(&opts, MD_FEATURE_EXTRA_DEFINITION_LISTS, TRUE);
    md_options_set(&opts, MD_FEATURE_EXTRA_FOOTNOTES, TRUE);
    md_options_set(&opts, MD_FEATURE_EXTRA_ABBREVIATIONS, TRUE);
    md_options_set(&opts, MD_FEATURE_EXTRA_ATTRIBUTES, TRUE);
    for (guint i = 0; i < G_N_ELEMENTS(EXTRA_CASES); i++)
        run_case(&EXTRA_CASES[i], &opts);

    for (guint i = 0; i < G_N_ELEMENTS(DISABLED_CASES); i++)
        run_case(&DISABLED_CASES[i], NULL);

    printf("test_extra: %u cases passed\n",
           (guint)(G_N_ELEMENTS(EXTRA_CASES) + G_N_ELEMENTS(DISABLED_CASES)));
    return 0;
}
