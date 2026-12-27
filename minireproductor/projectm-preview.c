#include "projectm-preview.h"
#include <libsoup/soup.h>

struct ProjectMPreview {
    GtkWidget *image;
    gchar *url;
    GCancellable *active;
};

typedef struct {
    GtkImage *image;
    GCancellable *cancel;
    SoupSession *session;
    SoupMessage *message;
    SoupMultipartInputStream *parts;
} FrameRequest;

static void next_frame(FrameRequest *request);

static void clear_frame(GtkImage *image)
{
    gtk_image_set_from_icon_name(image, "audio-x-generic-symbolic", GTK_ICON_SIZE_DIALOG);
}

static void end_request(FrameRequest *request)
{
    if (!g_cancellable_is_cancelled(request->cancel))
        clear_frame(request->image);
    g_clear_object(&request->parts);
    g_object_unref(request->message);
    g_object_unref(request->session);
    g_object_unref(request->cancel);
    g_object_unref(request->image);
    g_free(request);
}

static void frame_decoded(GObject *source, GAsyncResult *result, gpointer data)
{
    (void)source;
    FrameRequest *request = data;
    GdkPixbuf *pixbuf = gdk_pixbuf_new_from_stream_finish(result, NULL);
    gboolean alive = pixbuf && !g_cancellable_is_cancelled(request->cancel);
    if (alive)
        gtk_image_set_from_pixbuf(request->image, pixbuf);
    g_clear_object(&pixbuf);
    if (alive)
        next_frame(request);
    else
        end_request(request);
}

static void part_ready(GObject *source, GAsyncResult *result, gpointer data)
{
    FrameRequest *request = data;
    GInputStream *part = soup_multipart_input_stream_next_part_finish(
        SOUP_MULTIPART_INPUT_STREAM(source), result, NULL);
    if (!part) {
        end_request(request);
        return;
    }
    gdk_pixbuf_new_from_stream_at_scale_async(part, 240, 135, TRUE, request->cancel,
        frame_decoded, request);
    g_object_unref(part);
}

static void next_frame(FrameRequest *request)
{
    soup_multipart_input_stream_next_part_async(request->parts, G_PRIORITY_DEFAULT,
        request->cancel, part_ready, request);
}

static void stream_ready(GObject *source, GAsyncResult *result, gpointer data)
{
    FrameRequest *request = data;
    GInputStream *stream = soup_session_send_finish(SOUP_SESSION(source), result, NULL);
    if (!stream || soup_message_get_status(request->message) != SOUP_STATUS_OK) {
        g_clear_object(&stream);
        end_request(request);
        return;
    }
    request->parts = soup_multipart_input_stream_new(request->message, stream);
    g_object_unref(stream);
    next_frame(request);
}

ProjectMPreview *projectm_preview_new(void)
{
    gchar *path = g_build_filename(g_get_user_data_dir(), "nuclear-projectm-local", "viewer.ini", NULL);
    GKeyFile *config = g_key_file_new();
    gchar *url = NULL;
    if (g_key_file_load_from_file(config, path, G_KEY_FILE_NONE, NULL))
        url = g_key_file_get_string(config, "Visualizer", "Url", NULL);
    g_key_file_unref(config);
    g_free(path);

    GUri *uri = url ? g_uri_parse(url, G_URI_FLAGS_NONE, NULL) : NULL;
    gboolean local = uri && g_strcmp0(g_uri_get_scheme(uri), "http") == 0
        && g_strcmp0(g_uri_get_host(uri), "127.0.0.1") == 0 && g_uri_get_port(uri) > 0;
    g_clear_pointer(&uri, g_uri_unref);
    if (!local) {
        g_free(url);
        return NULL;
    }
    ProjectMPreview *preview = g_new0(ProjectMPreview, 1);
    preview->url = url;
    preview->image = gtk_image_new();
    gtk_widget_set_size_request(preview->image, 240, 135);
    clear_frame(GTK_IMAGE(preview->image));
    return preview;
}

GtkWidget *projectm_preview_widget(ProjectMPreview *preview)
{
    return preview->image;
}

void projectm_preview_set_active(ProjectMPreview *preview, gboolean active)
{
    if (!preview || active == (preview->active != NULL))
        return;
    if (!active) {
        g_cancellable_cancel(preview->active);
        g_clear_object(&preview->active);
        return;
    }

    clear_frame(GTK_IMAGE(preview->image));
    FrameRequest *request = g_new0(FrameRequest, 1);
    request->image = GTK_IMAGE(g_object_ref(preview->image));
    preview->active = g_cancellable_new();
    request->cancel = g_object_ref(preview->active);
    request->session = soup_session_new_with_options("timeout", 5, NULL);
    GProxyResolver *resolver = G_PROXY_RESOLVER(g_simple_proxy_resolver_new(NULL, NULL));
    soup_session_set_proxy_resolver(request->session, resolver);
    g_object_unref(resolver);
    request->message = soup_message_new("GET", preview->url);
    soup_message_add_flags(request->message, SOUP_MESSAGE_NO_REDIRECT);
    soup_session_send_async(request->session, request->message, G_PRIORITY_DEFAULT,
        request->cancel, stream_ready, request);
}

void projectm_preview_free(ProjectMPreview *preview)
{
    if (!preview)
        return;
    projectm_preview_set_active(preview, FALSE);
    g_free(preview->url);
    g_free(preview);
}
