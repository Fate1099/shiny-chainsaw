/* Broader GTK renderer coverage for the adaptive widgets and diagram backends.
 *
 * Requires a display; prints "skipped" and exits 0 when none is available. */
#include "parser.h"
#include "render.h"

#include <assert.h>
#include <glib/gstdio.h>
#include <stdio.h>
#include <string.h>

static gchar* buffer_text(GtkTextBuffer* buffer)
{
    GtkTextIter start, end;
    gtk_text_buffer_get_start_iter(buffer, &start);
    gtk_text_buffer_get_end_iter(buffer, &end);
    return gtk_text_buffer_get_text(buffer, &start, &end, FALSE);
}

static gboolean buffer_contains(GtkTextBuffer* buffer, const gchar* needle)
{
    gchar* text = buffer_text(buffer);
    gboolean found = strstr(text, needle) != NULL;
    g_free(text);
    return found;
}

static gboolean tag_at(GtkTextBuffer* buffer, const gchar* tag_name, gint offset)
{
    GtkTextTag* tag = gtk_text_tag_table_lookup(gtk_text_buffer_get_tag_table(buffer), tag_name);
    if (tag == NULL)
        return FALSE;
    GtkTextIter iter;
    gtk_text_buffer_get_iter_at_offset(buffer, &iter, offset);
    GSList* tags = gtk_text_iter_get_tags(&iter);
    gboolean found = FALSE;
    for (GSList* l = tags; l != NULL; l = l->next)
    {
        if (l->data == tag)
        {
            found = TRUE;
            break;
        }
    }
    g_slist_free(tags);
    return found;
}

static gboolean buffer_offset_of(GtkTextBuffer* buffer, const gchar* needle, gint* offset)
{
    GtkTextIter start, match_start, match_end;
    gtk_text_buffer_get_start_iter(buffer, &start);
    if (!gtk_text_iter_forward_search(&start, needle, GTK_TEXT_SEARCH_TEXT_ONLY, &match_start,
                                      &match_end, NULL))
        return FALSE;
    *offset = gtk_text_iter_get_offset(&match_start);
    return TRUE;
}

static void collect_widgets(GtkWidget* widget, GType type, GPtrArray* out)
{
    if (G_TYPE_CHECK_INSTANCE_TYPE(widget, type))
        g_ptr_array_add(out, widget);
    if (GTK_IS_CONTAINER(widget))
    {
        GList* children = gtk_container_get_children(GTK_CONTAINER(widget));
        for (GList* l = children; l != NULL; l = l->next)
            collect_widgets(GTK_WIDGET(l->data), type, out);
        g_list_free(children);
    }
}

static gboolean any_label_contains(GPtrArray* labels, const gchar* needle)
{
    for (guint i = 0; i < labels->len; i++)
    {
        if (strstr(gtk_label_get_text(GTK_LABEL(g_ptr_array_index(labels, i))), needle) != NULL)
            return TRUE;
    }
    return FALSE;
}

static GtkLabel* label_containing(GPtrArray* labels, const gchar* needle)
{
    for (guint i = 0; i < labels->len; i++)
    {
        GtkLabel* label = g_ptr_array_index(labels, i);
        if (strstr(gtk_label_get_text(label), needle) != NULL)
            return label;
    }
    return NULL;
}

static gboolean any_widget_has_class(GPtrArray* widgets, const gchar* class_name)
{
    for (guint i = 0; i < widgets->len; i++)
    {
        GtkWidget* widget = g_ptr_array_index(widgets, i);
        if (gtk_style_context_has_class(gtk_widget_get_style_context(widget), class_name))
            return TRUE;
    }
    return FALSE;
}

static GdkPixbuf* image_original(GtkWidget* image)
{
    return g_object_get_data(G_OBJECT(image), "md-original-pixbuf");
}

static GtkWidget* wide_image(GPtrArray* images, gint min_width)
{
    for (guint i = 0; i < images->len; i++)
    {
        GtkWidget* image = g_ptr_array_index(images, i);
        GdkPixbuf* original = image_original(image);
        if (original != NULL && gdk_pixbuf_get_width(original) >= min_width)
            return image;
    }
    return NULL;
}

static void pump_for(guint milliseconds)
{
    gint64 deadline = g_get_monotonic_time() + (gint64)milliseconds * 1000;
    while (g_get_monotonic_time() < deadline)
    {
        g_main_context_iteration(NULL, FALSE);
        g_usleep(10000);
    }
}

static gint widget_width_request(GtkWidget* widget)
{
    gint width = -1;
    gint height = -1;
    gtk_widget_get_size_request(widget, &width, &height);
    return width;
}

static void pump_until_width_changes(GtkWidget* widget, gint before, guint timeout_ms)
{
    gint64 deadline = g_get_monotonic_time() + (gint64)timeout_ms * 1000;
    while (g_get_monotonic_time() < deadline && widget_width_request(widget) == before)
    {
        g_main_context_iteration(NULL, FALSE);
        g_usleep(10000);
    }
}

static MdNode* parse_all(const gchar* markdown)
{
    MdOptions opts = md_options_default();
    md_options_set(&opts, MD_FEATURE_GFM_TABLES, TRUE);
    md_options_set(&opts, MD_FEATURE_GFM_STRIKETHROUGH, TRUE);
    md_options_set(&opts, MD_FEATURE_GFM_TASKLISTS, TRUE);
    md_options_set(&opts, MD_FEATURE_GFM_AUTOLINKS, TRUE);
    md_options_set(&opts, MD_FEATURE_GFM_RAW_HTML, TRUE);
    md_options_set(&opts, MD_FEATURE_EXTRA_TABLES, TRUE);
    md_options_set(&opts, MD_FEATURE_EXTRA_DEFINITION_LISTS, TRUE);
    md_options_set(&opts, MD_FEATURE_EXTRA_FOOTNOTES, TRUE);
    md_options_set(&opts, MD_FEATURE_EXTRA_ABBREVIATIONS, TRUE);
    md_options_set(&opts, MD_FEATURE_EXTRA_ATTRIBUTES, TRUE);
    return md_parse(markdown, &opts, NULL);
}

int main(void)
{
    if (!gtk_init_check(NULL, NULL))
    {
        printf("test_render_features: skipped (no display connection)\n");
        return 0;
    }

    guint stamp = g_random_int();
    gchar* dir = g_strdup_printf("%s/shiny-chainsaw-render-%u", g_get_tmp_dir(), stamp);
    g_mkdir_with_parents(dir, 0700);
    gchar* image_path = g_build_filename(dir, "picture.png", NULL);

    GdkPixbuf* generated = gdk_pixbuf_new(GDK_COLORSPACE_RGB, FALSE, 8, 1200, 600);
    assert(generated != NULL);
    gdk_pixbuf_fill(generated, 0x336699ff);
    assert(gdk_pixbuf_save(generated, image_path, "png", NULL, NULL));
    g_object_unref(generated);

    GtkWidget* window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_default_size(GTK_WINDOW(window), 900, 700);
    GtkWidget* scrolled = gtk_scrolled_window_new(NULL, NULL);
    GtkWidget* view_widget = gtk_text_view_new();
    GtkTextView* view = GTK_TEXT_VIEW(view_widget);
    gtk_text_view_set_wrap_mode(view, GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_left_margin(view, 40);
    gtk_text_view_set_right_margin(view, 40);
    gtk_container_add(GTK_CONTAINER(scrolled), view_widget);
    gtk_container_add(GTK_CONTAINER(window), scrolled);
    gtk_widget_show_all(window);
    pump_for(150);

    const gchar* markdown =
        "# Renderer features\n\n"
        "A paragraph with a [link](https://example.com), **bold**, *italic*,\n"
        "~~struck~~, `inline code`, and a footnote.[^1]\n\n"
        "| Name | Description |\n"
        "|:-----|------------:|\n"
        "| **Alpha** | A deliberately long description that has to wrap when the window gets "
        "narrow. |\n"
        "| Beta | Second row with a [link](https://example.com/path). |\n"
        "| Gamma | `code` in a table cell. |\n\n"
        "<div class=\"raw\">literal proportional HTML</div>\n\n"
        "![A wide picture](picture.png)\n\n"
        "```c\nint answer = 42;\n```\n\n"
#ifdef HAVE_GRAPHVIZ
        "```dot\ndigraph { A -> B -> C; }\n```\n\n"
#endif
#ifdef HAVE_PIKCHR
        "```pikchr\nbox \"A\"\narrow\nbox \"B\"\n```\n\n"
#endif
        "Term\n: A definition with **markup**.\n\n"
        "HTML is an abbreviation.\n\n"
        "*[HTML]: Hyper Text Markup Language\n\n"
        "[^1]: Footnote with a second paragraph.\n\n"
        "    And the second paragraph.\n";

    MdNode* doc = parse_all(markdown);
    assert(doc != NULL);

    MdRenderOptions options = {view, NULL, dir, 0};
    md_render_to_buffer(doc, &options);
    pump_for(250);

    GtkTextBuffer* buffer = gtk_text_view_get_buffer(view);
    assert(buffer != NULL);

    /* Prose and headings are in the text buffer. */
    assert(buffer_contains(buffer, "Renderer features"));
    assert(buffer_contains(buffer, "A paragraph with a link"));
    assert(buffer_contains(buffer, "literal proportional HTML"));

    /* Tables are widgets, not pipe-aligned text. */
    assert(!buffer_contains(buffer, "| Name |"));
    assert(!buffer_contains(buffer, "| Alpha |"));

    GPtrArray* labels = g_ptr_array_new();
    collect_widgets(view_widget, GTK_TYPE_LABEL, labels);
    assert(labels->len >= 6);
    assert(any_label_contains(labels, "Name"));
    assert(any_label_contains(labels, "Description"));
    assert(any_label_contains(labels, "Alpha"));
    assert(any_label_contains(labels, "A deliberately long description"));
    assert(any_label_contains(labels, "Second row with a link."));
    assert(any_label_contains(labels, "code"));

    GPtrArray* cells = g_ptr_array_new();
    collect_widgets(view_widget, GTK_TYPE_WIDGET, cells);
    assert(cells->len >= labels->len);
    assert(any_widget_has_class(cells, "md-table-cell"));
    assert(any_widget_has_class(cells, "md-table-header"));
    assert(any_widget_has_class(cells, "md-table-stripe"));

    GtkLabel* long_cell = label_containing(labels, "A deliberately long description");
    assert(long_cell != NULL);
    assert(gtk_label_get_line_wrap(GTK_LABEL(long_cell)));

    GtkLabel* left_cell = label_containing(labels, "Alpha");
    assert(left_cell != NULL);
    assert(gtk_label_get_xalign(GTK_LABEL(left_cell)) <= 0.01f);

    GtkLabel* right_cell = label_containing(labels, "Description");
    assert(right_cell != NULL);
    assert(gtk_label_get_xalign(GTK_LABEL(right_cell)) >= 0.99f);

    /* Raw HTML is proportional; fenced code is still monospace. */
    gint offset = 0;
    assert(buffer_offset_of(buffer, "<div class=\"raw\">", &offset));
    assert(!tag_at(buffer, "md-mono", offset));
    assert(!tag_at(buffer, "md-codeblock", offset));
    assert(buffer_offset_of(buffer, "int answer = 42;", &offset));
    assert(tag_at(buffer, "md-codeblock", offset));

    /* Extra structures reach the buffer. */
    assert(buffer_contains(buffer, "A definition with markup"));
    assert(buffer_contains(buffer, "Hyper Text Markup Language") == FALSE);
    assert(buffer_contains(buffer, "HTML"));
    assert(buffer_contains(buffer, "[1]"));
    assert(buffer_contains(buffer, "Footnote with a second paragraph."));

    /* The wide picture loads asynchronously and is wrapped in an image widget. */
    GPtrArray* images = g_ptr_array_new();
    gint64 deadline = g_get_monotonic_time() + 5 * G_TIME_SPAN_SECOND;
    GtkWidget* picture = NULL;
    while (g_get_monotonic_time() < deadline && picture == NULL)
    {
        g_ptr_array_set_size(images, 0);
        collect_widgets(view_widget, GTK_TYPE_IMAGE, images);
        picture = wide_image(images, 1000);
        if (picture == NULL)
        {
            g_main_context_iteration(NULL, FALSE);
            g_usleep(20000);
        }
    }
    assert(picture != NULL);

    gint image_before = widget_width_request(picture);
    assert(image_before > 0);
    assert(image_before <= 1200);

    GPtrArray* grids = g_ptr_array_new();
    collect_widgets(view_widget, GTK_TYPE_GRID, grids);
    assert(grids->len == 1);
    GtkWidget* grid = g_ptr_array_index(grids, 0);
    GtkWidget* table_parent = gtk_widget_get_parent(grid);
    assert(table_parent != NULL);
    gint table_before = widget_width_request(table_parent);
    assert(table_before > 0);

    /* Shrinking the view must rescale the picture and narrow the table. */
    GtkAllocation narrow = {0, 0, 400, 600};
    g_signal_emit_by_name(view_widget, "size-allocate", &narrow);
    pump_until_width_changes(picture, image_before, 2000);
    gint image_after = widget_width_request(picture);
    assert(image_after < image_before);

    gint64 table_deadline = g_get_monotonic_time() + 2 * G_TIME_SPAN_SECOND;
    while (g_get_monotonic_time() < table_deadline &&
           widget_width_request(table_parent) == table_before)
    {
        g_main_context_iteration(NULL, FALSE);
        g_usleep(10000);
    }
    gint table_after = widget_width_request(table_parent);
    assert(table_after < table_before);

    /* Diagram fences become widget images when their backend is compiled in. */
#ifdef HAVE_GRAPHVIZ
    assert(!buffer_contains(buffer, "digraph"));
#endif
#ifdef HAVE_PIKCHR
    assert(!buffer_contains(buffer, "box \"A\""));
#endif
    g_ptr_array_set_size(images, 0);
    collect_widgets(view_widget, GTK_TYPE_IMAGE, images);
    guint expected_images = 1;
#ifdef HAVE_GRAPHVIZ
    expected_images++;
#endif
#ifdef HAVE_PIKCHR
    expected_images++;
#endif
    assert(images->len >= expected_images);

    /* Text-view links expose their target for cursor/click handling. */
    gint link_offset = 0;
    assert(buffer_offset_of(buffer, "link", &link_offset));
    assert(g_strcmp0(md_render_link_at(view, link_offset), "https://example.com") == 0);

    /* Wrapped/continued list lines keep the hanging indent of the item. */
    MdNode* lists = parse_all("- first line\n"
                              "  continued line\n"
                              "- hard break here  \n"
                              "  after the break\n"
                              "- outer\n"
                              "  - nested line\n"
                              "    nested continuation\n");
    md_render_to_buffer(lists, &options);
    gchar* list_text = buffer_text(buffer);
    assert(strstr(list_text, "\n      continued line") != NULL);
    assert(strstr(list_text, "\n      after the break") != NULL);
    assert(strstr(list_text, "\n          nested continuation") != NULL);
    g_free(list_text);
    md_node_free(lists);

    g_ptr_array_free(images, TRUE);
    g_ptr_array_free(grids, TRUE);
    g_ptr_array_free(cells, TRUE);
    g_ptr_array_free(labels, TRUE);
    md_node_free(doc);
    gtk_widget_destroy(window);

    g_remove(image_path);
    g_rmdir(dir);
    g_free(image_path);
    g_free(dir);

    printf("test_render_features: adaptive widgets, diagrams and markdown features passed\n");
    return 0;
}
