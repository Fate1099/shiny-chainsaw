#include "render.h"

#include <libsoup/soup.h>
#include <stdlib.h>

#ifdef HAVE_GRAPHVIZ
#include <cgraph.h>
#include <gvc.h>
#endif

#ifdef HAVE_PIKCHR
#include <cairo.h>
#include <librsvg/rsvg.h>
#include <pikchr.h>
#endif

typedef struct
{
    GtkTextBuffer* buffer;
    GtkTextView* view;
    SoupSession* session; /* borrowed; NULL disables remote image loading */
    const gchar* base_dir;
    guint max_width;
    GtkTextTag* heading[6];
    GtkTextTag* bold;
    GtkTextTag* italic;
    GtkTextTag* strikethrough;
    GtkTextTag* mono;
    GtkTextTag* codeblock;
    GtkTextTag* link;
    GtkTextTag* blockquote;
    GtkTextTag* item;
    gboolean tight;
    gint list_depth;                  /* nesting depth of the list being rendered */
    const gchar* continuation_prefix; /* hanging indent for wrapped list lines */
} RenderCtx;

/* Spaces added per list nesting level (top level = 0). */
#define MD_LIST_INDENT 4

/* ------------------------------------------------------------------ */
/* Tag setup                                                           */
/* ------------------------------------------------------------------ */

/* Named tags are reused across renders so re-opening files does not grow
 * the buffer's tag table with duplicates. */
static GtkTextTag* get_tag(GtkTextBuffer* buffer, const gchar* name)
{
    return gtk_text_tag_table_lookup(gtk_text_buffer_get_tag_table(buffer), name);
}

static void create_tags(RenderCtx* ctx)
{
    GtkTextBuffer* b = ctx->buffer;

    const double scales[6] = {2.0, 1.6, 1.35, 1.15, 1.0, 0.9};
    for (int i = 0; i < 6; i++)
    {
        gchar name[16];
        g_snprintf(name, sizeof(name), "md-heading%d", i + 1);
        ctx->heading[i] = get_tag(b, name);
        if (ctx->heading[i] == NULL)
            ctx->heading[i] = gtk_text_buffer_create_tag(b, name, "weight", PANGO_WEIGHT_BOLD,
                                                         "scale", scales[i], NULL);
    }

    ctx->bold = get_tag(b, "md-bold");
    if (ctx->bold == NULL)
        ctx->bold = gtk_text_buffer_create_tag(b, "md-bold", "weight", PANGO_WEIGHT_BOLD, NULL);

    ctx->italic = get_tag(b, "md-italic");
    if (ctx->italic == NULL)
        ctx->italic = gtk_text_buffer_create_tag(b, "md-italic", "style", PANGO_STYLE_ITALIC, NULL);

    ctx->strikethrough = get_tag(b, "md-strike");
    if (ctx->strikethrough == NULL)
        ctx->strikethrough =
            gtk_text_buffer_create_tag(b, "md-strike", "strikethrough", TRUE, NULL);

    ctx->mono = get_tag(b, "md-mono");
    if (ctx->mono == NULL)
        ctx->mono = gtk_text_buffer_create_tag(b, "md-mono", "family", "monospace", NULL);

    ctx->link = get_tag(b, "md-link");
    if (ctx->link == NULL)
        ctx->link = gtk_text_buffer_create_tag(b, "md-link", "underline", PANGO_UNDERLINE_SINGLE,
                                               "foreground", "#1a66cc", NULL);

    ctx->blockquote = get_tag(b, "md-blockquote");
    if (ctx->blockquote == NULL)
        ctx->blockquote =
            gtk_text_buffer_create_tag(b, "md-blockquote", "left-margin", 24, "right-margin", 24,
                                       "style", PANGO_STYLE_ITALIC, NULL);

    ctx->item = get_tag(b, "md-item");
    if (ctx->item == NULL)
        ctx->item = gtk_text_buffer_create_tag(b, "md-item", "left-margin", 20, NULL);

    ctx->codeblock = get_tag(b, "md-codeblock");
    if (ctx->codeblock == NULL)
        ctx->codeblock = gtk_text_buffer_create_tag(b, "md-codeblock", "family", "monospace", NULL);
}

/* ------------------------------------------------------------------ */
/* Insert helpers                                                      */
/* ------------------------------------------------------------------ */

static void insert_text(RenderCtx* ctx, const char* text, GtkTextTag* tag)
{
    gchar* indented = NULL;
    if (ctx->continuation_prefix != NULL && ctx->continuation_prefix[0] != '\0' &&
        strchr(text, '\n') != NULL)
    {
        GString* out = g_string_new(NULL);
        for (const char* p = text; *p != '\0'; p++)
        {
            g_string_append_c(out, *p);
            if (*p == '\n')
                g_string_append(out, ctx->continuation_prefix);
        }
        indented = g_string_free(out, FALSE);
        text = indented;
    }

    GtkTextIter end;
    gtk_text_buffer_get_end_iter(ctx->buffer, &end);
    if (tag != NULL)
        gtk_text_buffer_insert_with_tags(ctx->buffer, &end, text, -1, tag, NULL);
    else
        gtk_text_buffer_insert(ctx->buffer, &end, text, -1);
    g_free(indented);
}

/* Apply `tag` from a captured char offset to the current end. Offsets are
 * stable across inserts, unlike raw iterators. */
static void apply_tag_from(RenderCtx* ctx, GtkTextTag* tag, gint start_offset)
{
    GtkTextIter start, end;
    gtk_text_buffer_get_iter_at_offset(ctx->buffer, &start, start_offset);
    gtk_text_buffer_get_end_iter(ctx->buffer, &end);
    gtk_text_buffer_apply_tag(ctx->buffer, tag, &start, &end);
}

static void render_block(const MdNode* node, RenderCtx* ctx);
static void render_inline_children(const MdNode* node, RenderCtx* ctx);
static void render_table(const MdNode* node, RenderCtx* ctx);

/* Render inline children, then apply `tag` across the whole range. */
static void render_inline_tagged(const MdNode* node, GtkTextTag* tag, RenderCtx* ctx)
{
    gint start = gtk_text_buffer_get_char_count(ctx->buffer);
    render_inline_children(node, ctx);
    apply_tag_from(ctx, tag, start);
}

/* ------------------------------------------------------------------ */
/* Images                                                              */
/* ------------------------------------------------------------------ */

typedef struct
{
    GtkImage* image;      /* owned ref until the load settles */
    GtkWidget* widget;    /* owned ref: the child anchored in the view */
    GtkTextView* view;    /* owned ref: a re-render or window close must not
                           * leave this dangling while a load is in flight */
    SoupSession* session; /* borrowed */
    GCancellable* cancel; /* owned ref */
    GPtrArray* loads;     /* owned ref: the view's in-flight cancellables */
    guint max_width;
    gchar* base_dir; /* owned */
    gchar* src;      /* owned */
} MdImageLoad;

/* Per-view list of in-flight image loads, so a re-render can cancel them. */
static GPtrArray* view_loads(GtkTextView* view)
{
    gpointer p = g_object_get_data(G_OBJECT(view), "md-image-loads");
    if (p == NULL)
    {
        p = g_ptr_array_new_with_free_func(g_object_unref);
        g_object_set_data_full(G_OBJECT(view), "md-image-loads", p,
                               (GDestroyNotify)g_ptr_array_unref);
    }
    return p;
}

void md_render_cancel_loads(GtkTextView* view)
{
    GPtrArray* loads = g_object_get_data(G_OBJECT(view), "md-image-loads");
    if (loads != NULL)
    {
        for (guint i = 0; i < loads->len; i++)
            g_cancellable_cancel(g_ptr_array_index(loads, i));
        g_ptr_array_set_size(loads, 0);
    }
}

typedef struct
{
    gint start;
    gint end;
    gchar* uri;
} MdLinkSpan;

static void link_span_free(gpointer data)
{
    MdLinkSpan* span = data;
    g_free(span->uri);
    g_free(span);
}

static GPtrArray* view_links(GtkTextView* view)
{
    gpointer p = g_object_get_data(G_OBJECT(view), "md-link-spans");
    if (p == NULL)
    {
        p = g_ptr_array_new_with_free_func(link_span_free);
        g_object_set_data_full(G_OBJECT(view), "md-link-spans", p,
                               (GDestroyNotify)g_ptr_array_unref);
    }
    return p;
}

const gchar* md_render_link_at(GtkTextView* view, gint offset)
{
    g_return_val_if_fail(GTK_IS_TEXT_VIEW(view), NULL);
    GPtrArray* links = view_links(view);
    for (guint i = 0; i < links->len; i++)
    {
        MdLinkSpan* span = g_ptr_array_index(links, i);
        if (offset >= span->start && offset < span->end)
            return span->uri;
    }
    return NULL;
}

static void md_image_load_free(MdImageLoad* data)
{
    g_object_unref(data->image);
    g_object_unref(data->widget);
    g_object_unref(data->view);
    g_ptr_array_unref(data->loads);
    g_object_unref(data->cancel);
    g_free(data->base_dir);
    g_free(data->src);
    g_free(data);
}

static GdkPixbuf* decode_pixbuf(const guchar* bytes, gsize len)
{
    GdkPixbufLoader* loader = gdk_pixbuf_loader_new();
    GError* error = NULL;
    if (!gdk_pixbuf_loader_write(loader, bytes, len, &error))
    {
        g_clear_error(&error);
        g_object_unref(loader);
        return NULL;
    }
    if (!gdk_pixbuf_loader_close(loader, &error))
    {
        g_clear_error(&error);
        g_object_unref(loader);
        return NULL;
    }
    GdkPixbuf* pixbuf = gdk_pixbuf_loader_get_pixbuf(loader); /* borrowed */
    if (pixbuf != NULL)
        g_object_ref(pixbuf);
    g_object_unref(loader);
    return pixbuf;
}

/* Scale down (never up) to the cap, or to the viewport width when max_width
 * is 0. Queried at load time so it tracks the window as images arrive. */
static GdkPixbuf* scale_pixbuf_to_fit(GdkPixbuf* pixbuf, gint view_width, guint max_width)
{
    gint w = gdk_pixbuf_get_width(pixbuf);
    gint h = gdk_pixbuf_get_height(pixbuf);
    if (w <= 0 || h <= 0)
        return NULL;

    guint maxw = max_width;
    if (maxw == 0)
    {
        gint avail = view_width - 80;
        if (avail > 0)
            maxw = (guint)avail;
        else
            maxw = 800; /* view not laid out yet; avoid embedding a giant image */
    }
    if (w <= (gint)maxw)
        return NULL;
    gint nw = (gint)maxw;
    /* gint64 so h * nw cannot overflow for large images. */
    gint nh = (gint)(((gint64)h * nw) / w);
    if (nh < 1)
        nh = 1;
    return gdk_pixbuf_scale_simple(pixbuf, nw, nh, GDK_INTERP_BILINEAR);
}

#define MD_IMAGE_PIXBUF_KEY "md-original-pixbuf"
#define MD_IMAGE_MAXW_KEY "md-image-max-width"

static void image_apply_width(GtkImage* image, gint view_width, guint max_width)
{
    GdkPixbuf* original = g_object_get_data(G_OBJECT(image), MD_IMAGE_PIXBUF_KEY);
    if (original == NULL)
        return;

    GdkPixbuf* scaled = scale_pixbuf_to_fit(original, view_width, max_width);
    GdkPixbuf* chosen = scaled != NULL ? scaled : original;
    gtk_image_set_from_pixbuf(image, chosen);
    gtk_widget_set_size_request(GTK_WIDGET(image), gdk_pixbuf_get_width(chosen),
                                gdk_pixbuf_get_height(chosen));
    if (scaled != NULL)
        g_object_unref(scaled);
}

static void image_apply_size(GtkImage* image, GtkTextView* view, guint max_width)
{
    image_apply_width(image, gtk_widget_get_allocated_width(GTK_WIDGET(view)), max_width);
}

static void image_view_resized(GtkWidget* view, GtkAllocation* allocation, gpointer user_data)
{
    (void)view;
    GtkImage* image = GTK_IMAGE(user_data);
    guint max_width = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(image), MD_IMAGE_MAXW_KEY));
    image_apply_width(image, allocation->width, max_width);
}

static GtkWidget* adaptive_image_new(GdkPixbuf* pixbuf, GtkTextView* view, guint max_width)
{
    GtkWidget* image = gtk_image_new();
    g_object_set_data_full(G_OBJECT(image), MD_IMAGE_PIXBUF_KEY, g_object_ref(pixbuf),
                           g_object_unref);
    g_object_set_data(G_OBJECT(image), MD_IMAGE_MAXW_KEY, GUINT_TO_POINTER(max_width));
    image_apply_size(GTK_IMAGE(image), view, max_width);
    g_signal_connect_object(view, "size-allocate", G_CALLBACK(image_view_resized), image, 0);
    return image;
}

/* GtkTextView caches per-line display objects. Revalidating the layout
 * (queue_resize) moves the lines but leaves the stale cached displays in
 * place, so text keeps drawing over the grown image. Re-setting the wrap
 * mode to a different value forces a full layout invalidation; restoring it
 * then repaints with the correct positions. */
static void force_full_relayout(GtkTextView* view)
{
    GtkWrapMode mode = gtk_text_view_get_wrap_mode(view);
    gtk_text_view_set_wrap_mode(view, mode == GTK_WRAP_NONE ? GTK_WRAP_CHAR : GTK_WRAP_NONE);
    gtk_text_view_set_wrap_mode(view, mode);
    gtk_widget_queue_draw(GTK_WIDGET(view));
}

/* Anchor a block-level image at the current end of the buffer. */
static void insert_block_image(GdkPixbuf* pixbuf, RenderCtx* ctx)
{
    GtkWidget* image = adaptive_image_new(pixbuf, ctx->view, ctx->max_width);
    g_object_unref(pixbuf);
    gtk_widget_show(image);

    GtkTextIter end;
    gtk_text_buffer_get_end_iter(ctx->buffer, &end);
    GtkTextChildAnchor* anchor = gtk_text_buffer_create_child_anchor(ctx->buffer, &end);
    gtk_text_view_add_child_at_anchor(GTK_TEXT_VIEW(ctx->view), image, anchor);
    insert_text(ctx, "\n\n", NULL);

    gtk_widget_queue_resize(image);
    force_full_relayout(ctx->view);
}

#ifdef HAVE_GRAPHVIZ
static const char* graphviz_engine(const char* info)
{
    if (info == NULL)
        return NULL;
    if (g_ascii_strcasecmp(info, "dot") == 0 || g_ascii_strcasecmp(info, "graphviz") == 0)
        return "dot";

    static const char* ENGINES[] = {"neato", "fdp", "sfdp", "twopi", "circo", "osage", "patchwork"};
    for (size_t i = 0; i < G_N_ELEMENTS(ENGINES); i++)
    {
        if (g_ascii_strcasecmp(info, ENGINES[i]) == 0)
            return ENGINES[i];
    }
    return NULL;
}

static GBytes* graphviz_png(const char* source, const char* engine)
{
    GVC_t* gvc = gvContext();
    if (gvc == NULL)
        return NULL;

    Agraph_t* graph = agmemread(source);
    if (graph == NULL)
    {
        gvFreeContext(gvc);
        return NULL;
    }

    /* Rasterise at a higher DPI; GdkPixbuf always has a PNG loader, while SVG
     * support depends on an optional gdk-pixbuf loader. */
    agsafeset(graph, (char*)"dpi", (char*)"144", (char*)"");

    GBytes* result = NULL;
    if (gvLayout(gvc, graph, (char*)engine) == 0)
    {
        char* data = NULL;
        /* Graphviz 13 changed gvRenderData()'s length parameter from
         * unsigned int to size_t; the old agnew() macro was removed then. */
#ifdef agnew
        unsigned int len = 0;
#else
        size_t len = 0;
#endif
        if (gvRenderData(gvc, graph, (char*)"png", &data, &len) == 0 && data != NULL)
        {
            result = g_bytes_new(data, len);
            gvFreeRenderData(data);
        }
        gvFreeLayout(gvc, graph);
    }
    agclose(graph);
    gvFreeContext(gvc);
    return result;
}

/* Render a ```dot / ```graphviz / ```neato block as an image.
 * Returns FALSE when the fence is not Graphviz or rendering fails, so the
 * caller can fall back to showing the source as a code block. */
static gboolean render_graphviz_block(const MdNode* node, RenderCtx* ctx)
{
    const char* engine = graphviz_engine(node->info);
    if (engine == NULL)
        return FALSE;

    GBytes* png = graphviz_png(node->literal, engine);
    if (png == NULL)
        return FALSE;

    gsize png_len = 0;
    const guchar* png_data = g_bytes_get_data(png, &png_len);
    GdkPixbuf* pixbuf = decode_pixbuf(png_data, png_len);
    g_bytes_unref(png);
    if (pixbuf == NULL)
        return FALSE;

    insert_block_image(pixbuf, ctx);
    return TRUE;
}
#endif

#ifdef HAVE_PIKCHR
static GdkPixbuf* pikchr_pixbuf(const char* source)
{
    int width = 0;
    int height = 0;
    char* svg = pikchr(source, "pikchr", 0, &width, &height);
    if (svg == NULL || width <= 0 || height <= 0)
    {
        free(svg);
        return NULL;
    }

    GError* error = NULL;
    RsvgHandle* handle = rsvg_handle_new_from_data((const guint8*)svg, strlen(svg), &error);
    free(svg);
    if (handle == NULL)
    {
        g_clear_error(&error);
        return NULL;
    }

    /* Pikchr's SVG has a viewBox but no intrinsic pixel size, so use the
     * dimensions returned by pikchr() itself. */
    gdouble intrinsic_width = width;
    gdouble intrinsic_height = height;

    /* Render at 2x for scaling headroom, bounded so huge diagrams stay sane. */
    double scale = 2.0;
    const double max_pixels = 4096.0;
    if (intrinsic_width * scale > max_pixels)
        scale = max_pixels / intrinsic_width;
    if (intrinsic_height * scale > max_pixels)
        scale = MIN(scale, max_pixels / intrinsic_height);
    if (scale <= 0)
        scale = 1.0;

    int surface_width = (int)(intrinsic_width * scale);
    int surface_height = (int)(intrinsic_height * scale);
    if (surface_width < 1 || surface_height < 1)
    {
        g_object_unref(handle);
        return NULL;
    }

    cairo_surface_t* surface =
        cairo_image_surface_create(CAIRO_FORMAT_ARGB32, surface_width, surface_height);
    cairo_t* cr = cairo_create(surface);
    RsvgRectangle viewport = {0, 0, surface_width, surface_height};
    gboolean rendered = rsvg_handle_render_document(handle, cr, &viewport, &error);
    cairo_destroy(cr);
    g_clear_error(&error);
    g_object_unref(handle);

    GdkPixbuf* pixbuf = NULL;
    if (rendered)
    {
        cairo_surface_flush(surface);
        pixbuf = gdk_pixbuf_get_from_surface(surface, 0, 0, surface_width, surface_height);
    }
    cairo_surface_destroy(surface);
    return pixbuf;
}

static gboolean render_pikchr_block(const MdNode* node, RenderCtx* ctx)
{
    if (node->info == NULL || g_ascii_strcasecmp(node->info, "pikchr") != 0)
        return FALSE;

    GdkPixbuf* pixbuf = pikchr_pixbuf(node->literal);
    if (pixbuf == NULL)
        return FALSE;

    insert_block_image(pixbuf, ctx);
    return TRUE;
}
#endif

static void image_finished(MdImageLoad* data, GBytes* bytes)
{
    g_ptr_array_remove(data->loads, data->cancel);

    GdkPixbuf* pixbuf = NULL;
    if (bytes != NULL)
    {
        gsize len = 0;
        const guchar* ptr = g_bytes_get_data(bytes, &len);
        pixbuf = decode_pixbuf(ptr, len);
        g_bytes_unref(bytes);
    }

    if (pixbuf != NULL)
    {
        g_object_set_data_full(G_OBJECT(data->image), MD_IMAGE_PIXBUF_KEY, pixbuf, g_object_unref);
        image_apply_size(data->image, data->view, data->max_width);
    }
    else
    {
        gtk_image_set_from_icon_name(data->image, "image-missing", GTK_ICON_SIZE_DIALOG);
    }

    /* The anchor widget grew since it was inserted; drop all cached layout
     * and repaint so text and other images don't draw over it. */
    gtk_widget_queue_resize(data->widget);
    force_full_relayout(data->view);

    md_image_load_free(data);
}

static void soup_image_loaded(GObject* source, GAsyncResult* res, gpointer user_data)
{
    (void)source;
    MdImageLoad* data = user_data;
    if (g_cancellable_is_cancelled(data->cancel))
    {
        md_image_load_free(data);
        return;
    }
    GError* error = NULL;
    GBytes* bytes = soup_session_send_and_read_finish(data->session, res, &error);
    if (error != NULL)
        g_clear_error(&error);
    image_finished(data, bytes);
}

static void file_image_loaded(GObject* source, GAsyncResult* res, gpointer user_data)
{
    GFile* file = G_FILE(source);
    MdImageLoad* data = user_data;
    if (g_cancellable_is_cancelled(data->cancel))
    {
        g_object_unref(file);
        md_image_load_free(data);
        return;
    }
    gchar* contents = NULL;
    gsize len = 0;
    GError* error = NULL;
    GBytes* bytes = NULL;
    if (g_file_load_contents_finish(file, res, &contents, &len, NULL, &error))
        bytes = g_bytes_new_take(contents, len);
    else
        g_clear_error(&error);
    g_object_unref(file);
    image_finished(data, bytes);
}

static void start_image_load(MdImageLoad* data)
{
    const gchar* src = data->src;

    if (g_str_has_prefix(src, "http://") || g_str_has_prefix(src, "https://"))
    {
        if (data->session == NULL)
        {
            image_finished(data, NULL);
            return;
        }
        SoupMessage* msg = soup_message_new("GET", src);
        if (msg == NULL)
        {
            image_finished(data, NULL);
            return;
        }
        g_ptr_array_add(data->loads, g_object_ref(data->cancel));
        soup_session_send_and_read_async(data->session, msg, G_PRIORITY_DEFAULT, data->cancel,
                                         soup_image_loaded, data);
        g_object_unref(msg);
        return;
    }

    gchar* file_path = NULL;
    if (g_str_has_prefix(src, "file://"))
        file_path = g_filename_from_uri(src, NULL, NULL);
    else if (!g_path_is_absolute(src) && data->base_dir != NULL && *data->base_dir != '\0')
        file_path = g_build_filename(data->base_dir, src, NULL);
    else
        file_path = g_strdup(src);

    GFile* file = (file_path != NULL) ? g_file_new_for_path(file_path) : NULL;
    g_free(file_path);
    if (file == NULL)
    {
        image_finished(data, NULL);
        return;
    }
    g_ptr_array_add(data->loads, g_object_ref(data->cancel));
    g_file_load_contents_async(file, data->cancel, file_image_loaded, data);
    /* the GFile is unref'd by the callback */
}

/* ------------------------------------------------------------------ */
/* Inline                                                              */
/* ------------------------------------------------------------------ */

static void render_inline_children(const MdNode* node, RenderCtx* ctx)
{
    for (guint i = 0; i < node->children->len; i++)
    {
        const MdNode* child = g_ptr_array_index(node->children, i);
        switch (child->kind)
        {
        case MD_NODE_TEXT:
            insert_text(ctx, child->literal, NULL);
            break;
        case MD_NODE_HARD_BREAK:
            insert_text(ctx, "\n", NULL);
            break;
        case MD_NODE_EMPHASIS:
            render_inline_tagged(child, ctx->italic, ctx);
            break;
        case MD_NODE_STRONG:
            render_inline_tagged(child, ctx->bold, ctx);
            break;
        case MD_NODE_STRIKETHROUGH:
            render_inline_tagged(child, ctx->strikethrough, ctx);
            break;
        case MD_NODE_CODE_SPAN:
            insert_text(ctx, child->literal, ctx->mono);
            break;
        case MD_NODE_RAW_HTML:
            insert_text(ctx, child->literal, NULL);
            break;
        case MD_NODE_LINK:
        {
            gint start = gtk_text_buffer_get_char_count(ctx->buffer);
            render_inline_tagged(child, ctx->link, ctx);
            gint end = gtk_text_buffer_get_char_count(ctx->buffer);
            if (child->literal != NULL && end > start)
            {
                MdLinkSpan* span = g_new0(MdLinkSpan, 1);
                span->start = start;
                span->end = end;
                span->uri = g_strdup(child->literal);
                g_ptr_array_add(view_links(ctx->view), span);
            }
            break;
        }
        case MD_NODE_FOOTNOTE_REF:
        {
            gchar* label = g_strdup_printf("[%d]", child->footnote_number);
            insert_text(ctx, label, ctx->link);
            g_free(label);
            break;
        }
        case MD_NODE_ABBREVIATION:
            insert_text(ctx, child->literal, NULL);
            break;
        case MD_NODE_IMAGE:
        {
            GString* alt = g_string_new(NULL);
            for (guint j = 0; j < child->children->len; j++)
            {
                const MdNode* c2 = g_ptr_array_index(child->children, j);
                if (c2->kind == MD_NODE_TEXT)
                    g_string_append(alt, c2->literal);
            }

            GtkWidget* image = gtk_image_new();
            g_object_set_data(G_OBJECT(image), MD_IMAGE_MAXW_KEY, GUINT_TO_POINTER(ctx->max_width));
            g_signal_connect_object(ctx->view, "size-allocate", G_CALLBACK(image_view_resized),
                                    image, 0);
            gtk_widget_set_tooltip_text(image, alt->str);

            /* Alt text is shown as a caption under the image. */
            GtkWidget* image_widget = image;
            if (alt->len > 0)
            {
                GtkWidget* caption = gtk_label_new(alt->str);
                gtk_label_set_justify(GTK_LABEL(caption), GTK_JUSTIFY_CENTER);
                gtk_label_set_line_wrap(GTK_LABEL(caption), TRUE);
                gtk_label_set_xalign(GTK_LABEL(caption), (gfloat)0.5);
                PangoAttrList* attrs = pango_attr_list_new();
                pango_attr_list_insert(attrs, pango_attr_style_new(PANGO_STYLE_ITALIC));
                pango_attr_list_insert(attrs, pango_attr_size_new(9 * PANGO_SCALE));
                gtk_label_set_attributes(GTK_LABEL(caption), attrs);
                pango_attr_list_unref(attrs);

                image_widget = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
                gtk_box_pack_start(GTK_BOX(image_widget), image, FALSE, FALSE, 0);
                gtk_box_pack_start(GTK_BOX(image_widget), caption, FALSE, FALSE, 0);
                gtk_widget_show(caption);
            }
            gtk_widget_show(image);
            gtk_widget_show(image_widget);

            GtkTextIter end;
            gtk_text_buffer_get_end_iter(ctx->buffer, &end);
            GtkTextChildAnchor* anchor = gtk_text_buffer_create_child_anchor(ctx->buffer, &end);
            gtk_text_view_add_child_at_anchor(GTK_TEXT_VIEW(ctx->view), image_widget, anchor);

            MdImageLoad* data = g_new0(MdImageLoad, 1);
            data->image = GTK_IMAGE(g_object_ref(image));
            data->widget = g_object_ref(image_widget);
            data->view = GTK_TEXT_VIEW(g_object_ref(ctx->view));
            data->session = ctx->session;
            data->cancel = g_cancellable_new();
            data->loads = g_ptr_array_ref(view_loads(GTK_TEXT_VIEW(ctx->view)));
            data->max_width = ctx->max_width;
            data->base_dir = g_strdup(ctx->base_dir);
            data->src = g_strdup(child->literal);
            start_image_load(data);

            g_string_free(alt, TRUE);
            break;
        }
        default:
            break;
        }
    }
}

/* ------------------------------------------------------------------ */
/* Blocks                                                              */
/* ------------------------------------------------------------------ */

static void render_paragraph_inline(const MdNode* para, RenderCtx* ctx, const gchar* prefix)
{
    const gchar* saved = ctx->continuation_prefix;
    ctx->continuation_prefix = prefix;
    render_inline_children(para, ctx);
    ctx->continuation_prefix = saved;
}

static void render_list_item(const MdNode* item, const char* marker, RenderCtx* ctx)
{
    gboolean prev_tight = ctx->tight;

    gchar* pad = g_strnfill((gsize)ctx->list_depth * MD_LIST_INDENT, ' ');
    gint start = gtk_text_buffer_get_char_count(ctx->buffer);
    insert_text(ctx, pad, NULL);
    g_free(pad);
    if (item->task)
    {
        if (item->parent != NULL && item->parent->list_type == MD_LIST_ORDERED)
            insert_text(ctx, marker, NULL);
        insert_text(ctx, item->task_checked ? "☑ " : "☐ ", NULL);
    }
    else
    {
        insert_text(ctx, marker, NULL);
    }

    gint content_column = gtk_text_buffer_get_char_count(ctx->buffer) - start;
    gchar* prefix = g_strnfill((gsize)content_column, ' ');

    /* A single tight paragraph renders inline; otherwise render blocks. */
    if (item->children->len == 1 &&
        ((const MdNode*)g_ptr_array_index(item->children, 0))->kind == MD_NODE_PARAGRAPH &&
        prev_tight)
    {
        const MdNode* para = g_ptr_array_index(item->children, 0);
        gint item_start = gtk_text_buffer_get_char_count(ctx->buffer);
        render_paragraph_inline(para, ctx, prefix);
        apply_tag_from(ctx, ctx->item, item_start);
        insert_text(ctx, "\n", NULL);
        g_free(prefix);
        return;
    }

    for (guint i = 0; i < item->children->len; i++)
    {
        const MdNode* child = g_ptr_array_index(item->children, i);
        if (child->kind == MD_NODE_PARAGRAPH)
        {
            render_paragraph_inline(child, ctx, prefix);
            insert_text(ctx, "\n\n", NULL);
        }
        else
        {
            render_block(child, ctx);
        }
    }
    g_free(prefix);

    apply_tag_from(ctx, ctx->item, start);
}

/* Tables are anchored widgets, not monospace text. Cells wrap to the available
 * width and keep their inline formatting. */
static void append_pango_markup(const MdNode* node, GString* out)
{
    switch (node->kind)
    {
    case MD_NODE_TEXT:
    case MD_NODE_ABBREVIATION:
    {
        gchar* escaped = g_markup_escape_text(node->literal != NULL ? node->literal : "", -1);
        g_string_append(out, escaped);
        g_free(escaped);
        break;
    }
    case MD_NODE_CODE_SPAN:
    {
        gchar* escaped = g_markup_escape_text(node->literal, -1);
        g_string_append_printf(out, "<tt>%s</tt>", escaped);
        g_free(escaped);
        break;
    }
    case MD_NODE_EMPHASIS:
        g_string_append(out, "<i>");
        for (guint i = 0; i < node->children->len; i++)
            append_pango_markup(g_ptr_array_index(node->children, i), out);
        g_string_append(out, "</i>");
        break;
    case MD_NODE_STRONG:
        g_string_append(out, "<b>");
        for (guint i = 0; i < node->children->len; i++)
            append_pango_markup(g_ptr_array_index(node->children, i), out);
        g_string_append(out, "</b>");
        break;
    case MD_NODE_STRIKETHROUGH:
        g_string_append(out, "<s>");
        for (guint i = 0; i < node->children->len; i++)
            append_pango_markup(g_ptr_array_index(node->children, i), out);
        g_string_append(out, "</s>");
        break;
    case MD_NODE_LINK:
    {
        gchar* href = g_markup_escape_text(node->literal, -1);
        g_string_append_printf(out, "<a href=\"%s\">", href);
        g_free(href);
        for (guint i = 0; i < node->children->len; i++)
            append_pango_markup(g_ptr_array_index(node->children, i), out);
        g_string_append(out, "</a>");
        break;
    }
    case MD_NODE_HARD_BREAK:
        g_string_append_c(out, '\n');
        break;
    case MD_NODE_RAW_HTML:
    {
        gchar* escaped = g_markup_escape_text(node->literal, -1);
        g_string_append(out, escaped);
        g_free(escaped);
        break;
    }
    case MD_NODE_FOOTNOTE_REF:
        g_string_append_printf(out, "<sup>%d</sup>", node->footnote_number);
        break;
    default:
        if (node->children != NULL)
            for (guint i = 0; i < node->children->len; i++)
                append_pango_markup(g_ptr_array_index(node->children, i), out);
        break;
    }
}

static void ensure_table_css(void)
{
    static GtkCssProvider* provider = NULL;
    if (provider != NULL)
        return;

    provider = gtk_css_provider_new();
    gtk_css_provider_load_from_data(provider,
                                    ".md-table-cell {"
                                    "  padding: 4px 6px;"
                                    "  border-radius: 3px;"
                                    "}"
                                    ".md-table-header {"
                                    "  background-color: alpha(@theme_fg_color, 0.12);"
                                    "}"
                                    ".md-table-stripe {"
                                    "  background-color: alpha(@theme_fg_color, 0.07);"
                                    "}",
                                    -1, NULL);
    gtk_style_context_add_provider_for_screen(gdk_screen_get_default(),
                                              GTK_STYLE_PROVIDER(provider),
                                              GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
}

static gboolean table_link_activated(GtkLabel* label, const gchar* uri, gpointer user_data)
{
    (void)user_data;
    GtkWidget* toplevel = gtk_widget_get_toplevel(GTK_WIDGET(label));
    GError* error = NULL;
    gtk_show_uri_on_window(GTK_IS_WINDOW(toplevel) ? GTK_WINDOW(toplevel) : NULL, uri,
                           GDK_CURRENT_TIME, &error);
    g_clear_error(&error);
    return TRUE;
}

static GtkWidget* table_cell_label(const MdNode* cell, gboolean header)
{
    if (cell == NULL)
    {
        GtkWidget* empty = gtk_label_new("");
        gtk_widget_set_hexpand(empty, TRUE);
        return empty;
    }

    GString* markup = g_string_new(NULL);
    if (header)
        g_string_append(markup, "<b>");
    append_pango_markup(cell, markup);
    if (header)
        g_string_append(markup, "</b>");

    GtkWidget* label = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(label), markup->str);
    gtk_label_set_line_wrap(GTK_LABEL(label), TRUE);
    gtk_label_set_line_wrap_mode(GTK_LABEL(label), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_selectable(GTK_LABEL(label), TRUE);
    gtk_widget_set_hexpand(label, TRUE);
    gtk_widget_set_halign(label, GTK_ALIGN_FILL);
    gtk_widget_set_valign(label, GTK_ALIGN_START);
    gtk_widget_set_margin_start(label, 4);
    gtk_widget_set_margin_end(label, 4);
    gtk_widget_set_margin_top(label, 2);
    gtk_widget_set_margin_bottom(label, 2);

    switch (cell->align)
    {
    case MD_ALIGN_CENTER:
        gtk_label_set_xalign(GTK_LABEL(label), 0.5f);
        gtk_label_set_justify(GTK_LABEL(label), GTK_JUSTIFY_CENTER);
        break;
    case MD_ALIGN_RIGHT:
        gtk_label_set_xalign(GTK_LABEL(label), 1.0f);
        gtk_label_set_justify(GTK_LABEL(label), GTK_JUSTIFY_RIGHT);
        break;
    default:
        gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
        gtk_label_set_justify(GTK_LABEL(label), GTK_JUSTIFY_LEFT);
        break;
    }

    g_signal_connect(label, "activate-link", G_CALLBACK(table_link_activated), NULL);
    g_string_free(markup, TRUE);
    return label;
}

static void table_view_resized(GtkWidget* view, GtkAllocation* allocation, gpointer user_data)
{
    GtkWidget* frame = GTK_WIDGET(user_data);
    gint width = allocation != NULL ? allocation->width : gtk_widget_get_allocated_width(view);
    gint available = width - 80;
    if (available < 240)
        available = 240;
    gtk_widget_set_size_request(frame, available, -1);
}

static void render_table(const MdNode* node, RenderCtx* ctx)
{
    if (node->children->len == 0)
        return;
    const MdNode* first_row = g_ptr_array_index(node->children, 0);
    guint ncols = first_row->children != NULL ? first_row->children->len : 0;
    if (ncols == 0)
        return;

    ensure_table_css();
    GtkWidget* frame = gtk_frame_new(NULL);
    gtk_frame_set_shadow_type(GTK_FRAME(frame), GTK_SHADOW_IN);
    gtk_widget_set_margin_top(frame, 6);
    gtk_widget_set_margin_bottom(frame, 6);

    GtkWidget* grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 4);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 12);
    gtk_container_set_border_width(GTK_CONTAINER(grid), 8);
    gtk_container_add(GTK_CONTAINER(frame), grid);

    for (guint r = 0; r < node->children->len; r++)
    {
        const MdNode* row = g_ptr_array_index(node->children, r);
        for (guint c = 0; c < ncols; c++)
        {
            const MdNode* cell =
                c < row->children->len ? g_ptr_array_index(row->children, c) : NULL;
            GtkWidget* label = table_cell_label(cell, row->header);
            GtkWidget* cell_box = gtk_event_box_new();
            gtk_event_box_set_visible_window(GTK_EVENT_BOX(cell_box), TRUE);
            gtk_event_box_set_above_child(GTK_EVENT_BOX(cell_box), FALSE);
            gtk_widget_set_hexpand(cell_box, TRUE);
            gtk_container_add(GTK_CONTAINER(cell_box), label);

            GtkStyleContext* style = gtk_widget_get_style_context(cell_box);
            gtk_style_context_add_class(style, "md-table-cell");
            if (row->header)
                gtk_style_context_add_class(style, "md-table-header");
            else if (r % 2 == 0)
                gtk_style_context_add_class(style, "md-table-stripe");

            gtk_grid_attach(GTK_GRID(grid), cell_box, (gint)c, (gint)r, 1, 1);
        }
    }

    gtk_widget_show_all(frame);
    g_signal_connect_object(ctx->view, "size-allocate", G_CALLBACK(table_view_resized), frame, 0);
    table_view_resized(GTK_WIDGET(ctx->view), NULL, frame);

    GtkTextIter end;
    gtk_text_buffer_get_end_iter(ctx->buffer, &end);
    GtkTextChildAnchor* anchor = gtk_text_buffer_create_child_anchor(ctx->buffer, &end);
    gtk_text_view_add_child_at_anchor(GTK_TEXT_VIEW(ctx->view), frame, anchor);
    insert_text(ctx, "\n", NULL);

    gtk_widget_queue_resize(frame);
    force_full_relayout(ctx->view);
}

static void render_list(const MdNode* node, RenderCtx* ctx)
{
    gboolean prev_tight = ctx->tight;
    gint prev_depth = ctx->list_depth;
    ctx->tight = node->tight;
    ctx->list_depth++;

    gboolean ordered = node->list_type == MD_LIST_ORDERED;

    for (guint i = 0; i < node->children->len; i++)
    {
        const MdNode* item = g_ptr_array_index(node->children, i);
        gchar* marker = NULL;
        if (ordered)
            marker = g_strdup_printf("%d. ", node->start + (int)i);
        else
            marker = g_strdup("- ");
        render_list_item(item, marker, ctx);
        g_free(marker);
    }
    if (node->tight)
        insert_text(ctx, "\n", NULL); /* complete the blank line after a tight list */
    ctx->tight = prev_tight;
    ctx->list_depth = prev_depth;
}

static void render_block(const MdNode* node, RenderCtx* ctx)
{
    switch (node->kind)
    {
    case MD_NODE_HEADING:
        render_inline_tagged(node, ctx->heading[node->level - 1], ctx);
        insert_text(ctx, "\n\n", NULL);
        break;

    case MD_NODE_PARAGRAPH:
        render_inline_children(node, ctx);
        insert_text(ctx, "\n\n", NULL);
        break;

    case MD_NODE_BLOCKQUOTE:
    {
        gint start = gtk_text_buffer_get_char_count(ctx->buffer);
        for (guint i = 0; i < node->children->len; i++)
            render_block(g_ptr_array_index(node->children, i), ctx);
        apply_tag_from(ctx, ctx->blockquote, start);
        break;
    }

    case MD_NODE_LIST:
        render_list(node, ctx);
        break;

    case MD_NODE_TABLE:
        render_table(node, ctx);
        insert_text(ctx, "\n", NULL);
        break;

    case MD_NODE_DEFINITION_LIST:
        for (guint i = 0; i < node->children->len; i++)
            render_block(g_ptr_array_index(node->children, i), ctx);
        insert_text(ctx, "\n", NULL);
        break;

    case MD_NODE_DEFINITION_TERM:
        render_inline_tagged(node, ctx->bold, ctx);
        insert_text(ctx, "\n", NULL);
        break;

    case MD_NODE_DEFINITION:
    {
        gint start = gtk_text_buffer_get_char_count(ctx->buffer);
        insert_text(ctx, "  ", NULL);
        if (node->tight)
        {
            for (guint i = 0; i < node->children->len; i++)
            {
                const MdNode* child = g_ptr_array_index(node->children, i);
                if (child->kind == MD_NODE_PARAGRAPH)
                {
                    render_inline_children(child, ctx);
                    insert_text(ctx, "\n", NULL);
                }
                else
                {
                    render_block(child, ctx);
                }
            }
        }
        else
        {
            for (guint i = 0; i < node->children->len; i++)
                render_block(g_ptr_array_index(node->children, i), ctx);
        }
        apply_tag_from(ctx, ctx->item, start);
        break;
    }

    case MD_NODE_FOOTNOTE_SECTION:
        insert_text(ctx, "\n", NULL);
        for (guint i = 0; i < node->children->len; i++)
            render_block(g_ptr_array_index(node->children, i), ctx);
        break;

    case MD_NODE_FOOTNOTE_DEF:
    {
        gchar* label = g_strdup_printf("[%s] ", node->literal);
        insert_text(ctx, label, ctx->link);
        g_free(label);
        for (guint i = 0; i < node->children->len; i++)
            render_block(g_ptr_array_index(node->children, i), ctx);
        insert_text(ctx, "\n", NULL);
        break;
    }

    case MD_NODE_CODE_BLOCK:
#ifdef HAVE_PIKCHR
        if (render_pikchr_block(node, ctx))
            break;
#endif
#ifdef HAVE_GRAPHVIZ
        if (render_graphviz_block(node, ctx))
            break;
#endif
        insert_text(ctx, node->literal, ctx->codeblock);
        insert_text(ctx, "\n\n", NULL);
        break;

    case MD_NODE_HTML_BLOCK:
        insert_text(ctx, node->literal, NULL);
        insert_text(ctx, "\n", NULL);
        break;

    case MD_NODE_THEMATIC_BREAK:
        insert_text(ctx, "────────────────────────────", NULL);
        insert_text(ctx, "\n\n", NULL);
        break;

    default:
        break;
    }
}

/* ------------------------------------------------------------------ */
/* Public API                                                          */
/* ------------------------------------------------------------------ */

void md_render_to_buffer(const MdNode* doc, const MdRenderOptions* options)
{
    g_return_if_fail(doc != NULL);
    g_return_if_fail(options != NULL);
    g_return_if_fail(GTK_IS_TEXT_VIEW(options->view));

    GtkTextBuffer* buffer = gtk_text_view_get_buffer(options->view);
    md_render_cancel_loads(options->view);
    g_ptr_array_set_size(view_links(options->view), 0);

    RenderCtx ctx = {0};
    ctx.buffer = buffer;
    ctx.view = options->view;
    ctx.session = options->session;
    ctx.base_dir = options->base_dir;
    ctx.max_width = options->max_width;
    ctx.tight = FALSE;
    create_tags(&ctx);

    gtk_text_buffer_set_text(buffer, "", -1);
    for (guint i = 0; i < doc->children->len; i++)
        render_block(g_ptr_array_index(doc->children, i), &ctx);

    /* Drop trailing blank lines left by the last block. */
    GtkTextIter buf_end;
    gtk_text_buffer_get_end_iter(buffer, &buf_end);
    GtkTextIter end = buf_end;
    GtkTextIter cur = buf_end;
    while (gtk_text_iter_backward_char(&cur))
    {
        gunichar c = gtk_text_iter_get_char(&cur);
        if (c == '\n' || c == ' ' || c == '\t')
            end = cur;
        else
            break;
    }
    if (!gtk_text_iter_equal(&end, &buf_end))
        gtk_text_buffer_delete(buffer, &end, &buf_end);
}