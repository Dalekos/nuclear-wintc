#include <gtk/gtk.h>
#include <gdk/gdkx.h>
#include <gmodule.h>
#include <glib/gstdio.h>
#define WNCK_I_KNOW_THIS_IS_UNSTABLE
#include <libwnck/libwnck.h>
#include "projectm-preview.h"

#define NUCLEAR_BUS "org.mpris.MediaPlayer2.com.nuclearplayer.Nuclear"
#define MPRIS_PATH "/org/mpris/MediaPlayer2"
#define PLAYER_IFACE "org.mpris.MediaPlayer2.Player"

typedef struct {
    GtkWidget *bar, *transport, *stop, *previous, *play, *next;
    GtkWidget *volume_button, *volume, *volume_popup;
    GtkWidget *preview, *view, *view_menu, *title, *artist, *album, *progress, *cover;
    GDBusProxy *player;
    WnckHandle *wm;
    WnckScreen *screen;
    ProjectMPreview *projectm;
    GCancellable *art_request;
    gchar *art_uri, *track_key, *tasklist_state;
    guint desktop_timer, progress_timer, volume_timer;
    guint timeline_generation, track_generation, seek_track;
    gulong hidden_window;
    gint64 duration, enter_time, leave_time, position, position_stamp, last_reported_position;
    gint64 restore_deadline, seek_position;
    gboolean syncing_volume, position_pending, closing, playing, scrubbing, seek_dirty;
} Toolbar;

static void update_preview(Toolbar *ui);

static gint64 estimated_position(Toolbar *ui)
{
    return ui->position + (ui->playing && ui->position_stamp
        ? g_get_monotonic_time() - ui->position_stamp : 0);
}

static void reset_position(Toolbar *ui, gint64 position)
{
    ui->position = MAX(0, position);
    ui->last_reported_position = ui->position;
    ui->position_stamp = g_get_monotonic_time();
    ui->timeline_generation++;
}

static void update_timeline(Toolbar *ui, gboolean present, gboolean playing, gboolean stopped)
{
    GVariant *metadata = present ? g_dbus_proxy_get_cached_property(ui->player, "Metadata") : NULL;
    const gchar *id = "", *title = "";
    gint64 duration = 0;
    if (metadata && g_variant_is_of_type(metadata, G_VARIANT_TYPE_VARDICT)) {
        g_variant_lookup(metadata, "mpris:trackid", "&o", &id);
        g_variant_lookup(metadata, "xesam:title", "&s", &title);
        g_variant_lookup(metadata, "mpris:length", "x", &duration);
    }
    gchar *key = present ? g_strdup_printf("%s\n%s", id, title) : NULL;
    if (stopped || g_strcmp0(ui->track_key, key) != 0) {
        reset_position(ui, 0);
        ui->last_reported_position = -1;
        ui->track_generation++;
    } else if (ui->playing != playing) {
        ui->position = estimated_position(ui);
        ui->position_stamp = g_get_monotonic_time();
        ui->timeline_generation++;
    }
    g_free(ui->track_key);
    ui->track_key = key;
    ui->duration = duration;
    ui->playing = playing;
    g_clear_pointer(&metadata, g_variant_unref);
}

static void call_finished(GObject *source, GAsyncResult *result, gpointer data)
{
    (void)data;
    GError *error = NULL;
    GVariant *reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, &error);
    if (error) {
        g_warning("Nuclear toolbar: %s", error->message);
        g_error_free(error);
    }
    g_clear_pointer(&reply, g_variant_unref);
}

static void call_nuclear(Toolbar *ui, const char *interface, const char *method, GVariant *args)
{
    g_dbus_connection_call(g_dbus_proxy_get_connection(ui->player), NUCLEAR_BUS,
        MPRIS_PATH, interface, method, args, NULL, G_DBUS_CALL_FLAGS_NO_AUTO_START,
        1500, NULL, call_finished, NULL);
}

static gboolean has_player(Toolbar *ui)
{
    gchar *owner = ui->player ? g_dbus_proxy_get_name_owner(ui->player) : NULL;
    gboolean present = owner != NULL;
    g_free(owner);
    return present;
}

static gboolean player_flag(Toolbar *ui, const char *key)
{
    GVariant *value = g_dbus_proxy_get_cached_property(ui->player, key);
    gboolean enabled = value && g_variant_is_of_type(value, G_VARIANT_TYPE_BOOLEAN)
        && g_variant_get_boolean(value);
    g_clear_pointer(&value, g_variant_unref);
    return enabled;
}

static void update_volume_icon(Toolbar *ui, gdouble volume)
{
    const char *icon = volume == 0 ? "audio-volume-muted-symbolic"
        : volume < 0.34 ? "audio-volume-low-symbolic"
        : volume < 0.67 ? "audio-volume-medium-symbolic" : "audio-volume-high-symbolic";
    gtk_image_set_from_icon_name(GTK_IMAGE(gtk_button_get_image(GTK_BUTTON(ui->volume_button))),
        icon, GTK_ICON_SIZE_MENU);
}

static void update_controls(Toolbar *ui)
{
    const gboolean present = has_player(ui);
    const gboolean control = present && player_flag(ui, "CanControl");
    GVariant *status = present ? g_dbus_proxy_get_cached_property(ui->player, "PlaybackStatus") : NULL;
    const gboolean playing = status && g_variant_is_of_type(status, G_VARIANT_TYPE_STRING)
        && g_str_equal(g_variant_get_string(status, NULL), "Playing");
    const gboolean stopped = !present || (status && g_variant_is_of_type(status, G_VARIANT_TYPE_STRING)
        && g_str_equal(g_variant_get_string(status, NULL), "Stopped"));
    update_timeline(ui, present, playing, stopped);
    g_clear_pointer(&status, g_variant_unref);

    gtk_widget_set_sensitive(ui->stop, control);
    gtk_widget_set_sensitive(ui->previous, control && player_flag(ui, "CanGoPrevious"));
    gtk_widget_set_sensitive(ui->play, control && player_flag(ui, playing ? "CanPause" : "CanPlay"));
    gtk_widget_set_sensitive(ui->next, control && player_flag(ui, "CanGoNext"));
    gtk_widget_set_tooltip_text(ui->play, playing ? "Pausar" : "Reproducir");
    gtk_image_set_from_icon_name(GTK_IMAGE(gtk_button_get_image(GTK_BUTTON(ui->play))),
        playing ? "media-playback-pause-symbolic" : "media-playback-start-symbolic", GTK_ICON_SIZE_MENU);

    GVariant *volume = present ? g_dbus_proxy_get_cached_property(ui->player, "Volume") : NULL;
    const gboolean has_volume = volume && g_variant_is_of_type(volume, G_VARIANT_TYPE_DOUBLE);
    gtk_widget_set_sensitive(ui->volume_button, control && has_volume);
    if (has_volume) {
        const gdouble level = g_variant_get_double(volume);
        ui->syncing_volume = TRUE;
        if (!gtk_widget_get_mapped(ui->volume_popup)
            || !gtk_widget_has_grab(ui->volume))
            gtk_range_set_value(GTK_RANGE(ui->volume), level);
        ui->syncing_volume = FALSE;
        update_volume_icon(ui, level);
    } else {
        gtk_widget_hide(ui->volume_popup);
    }
    g_clear_pointer(&volume, g_variant_unref);
    if (!present)
        gtk_widget_hide(ui->preview);
    else if (gtk_widget_get_visible(ui->preview))
        update_preview(ui);
}

static void player_changed(GDBusProxy *proxy, GVariant *changed, const gchar *const *invalidated,
    GtkWidget *bar)
{
    (void)proxy;
    (void)changed;
    (void)invalidated;
    Toolbar *ui = g_object_get_data(G_OBJECT(bar), "nuclear-toolbar");
    if (!ui->closing)
        update_controls(ui);
}

static void owner_changed(GObject *proxy, GParamSpec *property, GtkWidget *bar)
{
    (void)proxy;
    (void)property;
    Toolbar *ui = g_object_get_data(G_OBJECT(bar), "nuclear-toolbar");
    if (!ui->closing)
        update_controls(ui);
}

static void player_signal(GDBusProxy *proxy, const gchar *sender, const gchar *signal,
    GVariant *params, GtkWidget *bar)
{
    (void)proxy;
    (void)sender;
    Toolbar *ui = g_object_get_data(G_OBJECT(bar), "nuclear-toolbar");
    if (!ui->closing && g_str_equal(signal, "Seeked")
        && g_variant_is_of_type(params, G_VARIANT_TYPE("(x)"))) {
        gint64 position;
        g_variant_get(params, "(x)", &position);
        reset_position(ui, position);
    }
}

static void player_ready(GObject *source, GAsyncResult *result, gpointer data)
{
    (void)source;
    GtkWidget *bar = data;
    Toolbar *ui = g_object_get_data(G_OBJECT(bar), "nuclear-toolbar");
    ui->player = g_dbus_proxy_new_for_bus_finish(result, NULL);
    if (ui->player && !ui->closing) {
        g_signal_connect_object(ui->player, "g-properties-changed", G_CALLBACK(player_changed), bar, 0);
        g_signal_connect_object(ui->player, "g-signal", G_CALLBACK(player_signal), bar, 0);
        g_signal_connect_object(ui->player, "notify::g-name-owner", G_CALLBACK(owner_changed), bar, 0);
        update_controls(ui);
    }
    g_object_unref(bar);
}

static void transport_clicked(GtkButton *button, Toolbar *ui)
{
    if (has_player(ui))
        call_nuclear(ui, PLAYER_IFACE, g_object_get_data(G_OBJECT(button), "mpris-method"), NULL);
}

static void volume_changed(GtkRange *range, Toolbar *ui)
{
    if (!ui->syncing_volume && has_player(ui)) {
        const gdouble value = gtk_range_get_value(range);
        update_volume_icon(ui, value);
        call_nuclear(ui, "org.freedesktop.DBus.Properties", "Set",
            g_variant_new("(ssv)", PLAYER_IFACE, "Volume", g_variant_new_double(value)));
    }
}

static gboolean widget_bounds(GtkWidget *widget, GdkRectangle *bounds)
{
    GtkWidget *parent = gtk_widget_get_toplevel(widget);
    gint offset_x, offset_y;
    if (!GTK_IS_WINDOW(parent) || !gtk_widget_get_window(parent)
        || !gtk_widget_translate_coordinates(widget, parent, 0, 0, &offset_x, &offset_y))
        return FALSE;
    gdk_window_get_origin(gtk_widget_get_window(parent), &bounds->x, &bounds->y);
    bounds->x += offset_x;
    bounds->y += offset_y;
    bounds->width = gtk_widget_get_allocated_width(widget);
    bounds->height = gtk_widget_get_allocated_height(widget);
    return TRUE;
}

static void place_popup(GtkWidget *popup, GtkWidget *anchor, gint width, gint height)
{
    GdkRectangle bounds;
    if (!widget_bounds(anchor, &bounds))
        return;
    GdkDisplay *display = gtk_widget_get_display(anchor);
    GdkMonitor *monitor = gdk_display_get_monitor_at_point(display, bounds.x, bounds.y);
    GdkRectangle area;
    gdk_monitor_get_geometry(monitor, &area);
    gint x = bounds.x + (bounds.width - width) / 2;
    gint y = bounds.y - height >= area.y ? bounds.y - height
        : bounds.y + bounds.height;
    x = CLAMP(x, area.x, MAX(area.x, area.x + area.width - width));
    y = CLAMP(y, area.y, MAX(area.y, area.y + area.height - height));
    if (gtk_widget_get_mapped(popup))
        gdk_window_move(gtk_widget_get_window(popup), x, y);
    else
        gtk_window_move(GTK_WINDOW(popup), x, y);
}

static void popup_resized(GtkWidget *popup, GtkAllocation *size, GtkWidget *anchor)
{
    if (size->width > 1 && size->height > 1)
        place_popup(popup, anchor, size->width, size->height);
}

static GtkWidget *new_popup(GtkWidget *anchor)
{
    GtkWidget *popup = gtk_window_new(GTK_WINDOW_POPUP);
    gtk_window_set_type_hint(GTK_WINDOW(popup), GDK_WINDOW_TYPE_HINT_POPUP_MENU);
    gtk_style_context_add_class(gtk_widget_get_style_context(popup), "nuclear-popup");
    g_signal_connect_object(popup, "size-allocate", G_CALLBACK(popup_resized), anchor, 0);
    return popup;
}

static void show_above(GtkWidget *popup, GtkWidget *anchor)
{
    GtkRequisition size;
    gtk_widget_get_preferred_size(gtk_bin_get_child(GTK_BIN(popup)), NULL, &size);
    if (!GTK_IS_WINDOW(gtk_widget_get_toplevel(anchor)))
        return;
    gtk_window_set_transient_for(GTK_WINDOW(popup), GTK_WINDOW(gtk_widget_get_toplevel(anchor)));
    place_popup(popup, anchor, size.width, size.height);
    gtk_window_resize(GTK_WINDOW(popup), size.width, size.height);
    gtk_widget_show(popup);
}

static gboolean hide_volume(gpointer data)
{
    Toolbar *ui = data;
    ui->volume_timer = 0;
    gtk_widget_hide(ui->volume_popup);
    return G_SOURCE_REMOVE;
}

static gboolean hover_volume(GtkWidget *widget, GdkEventCrossing *event, Toolbar *ui)
{
    (void)widget;
    if (event->detail == GDK_NOTIFY_INFERIOR)
        return FALSE;
    g_clear_handle_id(&ui->volume_timer, g_source_remove);
    if (event->type == GDK_LEAVE_NOTIFY && gtk_widget_get_visible(ui->volume_popup))
        ui->volume_timer = g_timeout_add(360, hide_volume, ui);
    return FALSE;
}

static void open_volume(GtkButton *button, Toolbar *ui)
{
    (void)button;
    ui->enter_time = 0;
    ui->leave_time = 0;
    gtk_widget_hide(ui->preview);
    if (gtk_widget_get_visible(ui->volume_popup))
        gtk_widget_hide(ui->volume_popup);
    else
        show_above(ui->volume_popup, ui->volume_button);
}

typedef struct {
    GtkImage *image;
    GCancellable *cancellable;
} Artwork;

static void free_artwork(Artwork *art)
{
    g_object_unref(art->image);
    g_object_unref(art->cancellable);
    g_free(art);
}

static void artwork_decoded(GObject *source, GAsyncResult *result, gpointer data)
{
    (void)source;
    Artwork *art = data;
    GdkPixbuf *pixbuf = gdk_pixbuf_new_from_stream_finish(result, NULL);
    if (pixbuf && !g_cancellable_is_cancelled(art->cancellable))
        gtk_image_set_from_pixbuf(art->image, pixbuf);
    g_clear_object(&pixbuf);
    free_artwork(art);
}

static void artwork_opened(GObject *source, GAsyncResult *result, gpointer data)
{
    Artwork *art = data;
    GFileInputStream *stream = g_file_read_finish(G_FILE(source), result, NULL);
    if (!stream) {
        free_artwork(art);
        return;
    }

    gdk_pixbuf_new_from_stream_at_scale_async(G_INPUT_STREAM(stream), 112, 112, TRUE,
        art->cancellable, artwork_decoded, art);
    g_object_unref(stream);
}

static void update_artwork(Toolbar *ui, const char *uri)
{
    if (g_strcmp0(ui->art_uri, uri) == 0)
        return;
    if (ui->art_request)
        g_cancellable_cancel(ui->art_request);
    g_clear_object(&ui->art_request);
    g_free(ui->art_uri);
    ui->art_uri = g_strdup(uri);
    gtk_image_set_from_icon_name(GTK_IMAGE(ui->cover), "audio-x-generic-symbolic",
        GTK_ICON_SIZE_DIALOG);

    if (!uri || !(g_str_has_prefix(uri, "https://") || g_str_has_prefix(uri, "http://")
        || g_str_has_prefix(uri, "file://")))
        return;

    ui->art_request = g_cancellable_new();
    Artwork *art = g_new0(Artwork, 1);
    art->image = GTK_IMAGE(g_object_ref(ui->cover));
    art->cancellable = g_object_ref(ui->art_request);
    GFile *file = g_file_new_for_uri(uri);
    g_file_read_async(file, G_PRIORITY_DEFAULT, art->cancellable, artwork_opened, art);
    g_object_unref(file);
}

static GVariant *seek_track_id(Toolbar *ui)
{
    if (ui->duration <= 0 || !has_player(ui) || !player_flag(ui, "CanSeek"))
        return NULL;
    GVariant *metadata = g_dbus_proxy_get_cached_property(ui->player, "Metadata");
    GVariant *id = metadata && g_variant_is_of_type(metadata, G_VARIANT_TYPE_VARDICT)
        ? g_variant_lookup_value(metadata, "mpris:trackid", G_VARIANT_TYPE_OBJECT_PATH) : NULL;
    g_clear_pointer(&metadata, g_variant_unref);
    if (id && g_str_equal(g_variant_get_string(id, NULL), "/org/mpris/MediaPlayer2/TrackList/NoTrack"))
        g_clear_pointer(&id, g_variant_unref);
    return id;
}

static void update_projectm(Toolbar *ui)
{
    projectm_preview_set_active(ui->projectm, ui->playing && gtk_widget_get_mapped(ui->preview)
        && g_strcmp0(gtk_stack_get_visible_child_name(GTK_STACK(ui->view)), "projectm") == 0);
}

static void update_preview(Toolbar *ui)
{
    GVariant *metadata = g_dbus_proxy_get_cached_property(ui->player, "Metadata");
    const gchar *title = NULL, *album = NULL, *art_uri = NULL;
    const gchar **artists = NULL;
    if (metadata && g_variant_is_of_type(metadata, G_VARIANT_TYPE_VARDICT)) {
        g_variant_lookup(metadata, "xesam:title", "&s", &title);
        g_variant_lookup(metadata, "xesam:artist", "^a&s", &artists);
        g_variant_lookup(metadata, "xesam:album", "&s", &album);
        if (g_strcmp0(gtk_stack_get_visible_child_name(GTK_STACK(ui->view)), "cover") == 0)
            g_variant_lookup(metadata, "mpris:artUrl", "&s", &art_uri);
    }
    gtk_label_set_text(GTK_LABEL(ui->title), title && *title ? title : "Nuclear");
    gchar *artist_names = artists ? g_strjoinv(", ", (gchar **)artists) : NULL;
    gtk_label_set_text(GTK_LABEL(ui->artist), artist_names ? artist_names : "");
    gtk_label_set_text(GTK_LABEL(ui->album), album ? album : "");
    gtk_widget_set_visible(ui->progress, ui->duration > 0);
    GVariant *id = seek_track_id(ui);
    gtk_widget_set_sensitive(ui->progress, id != NULL);
    g_clear_pointer(&id, g_variant_unref);
    update_artwork(ui, art_uri);
    update_projectm(ui);
    g_free(artist_names);
    g_free(artists);
    g_clear_pointer(&metadata, g_variant_unref);
}

typedef struct {
    GtkWidget *bar;
    guint generation;
} PositionRead;

static void paint_progress(Toolbar *ui)
{
    if (!ui->scrubbing && ui->duration > 0) {
        double fraction = (double)estimated_position(ui) / (double)ui->duration;
        gtk_range_set_value(GTK_RANGE(ui->progress), CLAMP(fraction, 0, 1));
    }
}

static void commit_seek(Toolbar *ui)
{
    if (!ui->seek_dirty)
        return;
    ui->seek_dirty = FALSE;
    if (ui->seek_track != ui->track_generation)
        return;
    GVariant *id = seek_track_id(ui);
    if (!id)
        return;
    call_nuclear(ui, PLAYER_IFACE, "SetPosition",
        g_variant_new("(ox)", g_variant_get_string(id, NULL), ui->seek_position));
    g_variant_unref(id);
    gint64 last_reported = ui->last_reported_position;
    reset_position(ui, ui->seek_position);
    ui->last_reported_position = last_reported;
}

static void scrub_at(Toolbar *ui, gdouble root_x)
{
    GdkRectangle bounds, range;
    if (!widget_bounds(ui->progress, &bounds))
        return;
    gtk_range_get_range_rect(GTK_RANGE(ui->progress), &range);
    if (range.width <= 0)
        return;
    gdouble fraction = (root_x - bounds.x - range.x) / range.width;
    fraction = CLAMP(fraction, 0, 1);
    gtk_range_set_value(GTK_RANGE(ui->progress), fraction);
    ui->seek_position = (gint64)(ui->duration * fraction);
    ui->seek_dirty = TRUE;
}

static gboolean scrub_start(GtkWidget *scale, GdkEventButton *event, Toolbar *ui)
{
    (void)scale;
    if (event->button == GDK_BUTTON_PRIMARY || event->button == GDK_BUTTON_MIDDLE) {
        ui->scrubbing = TRUE;
        ui->seek_dirty = FALSE;
        ui->seek_track = ui->track_generation;
        scrub_at(ui, event->x_root);
        return TRUE;
    }
    return FALSE;
}

static gboolean scrub_move(GtkWidget *scale, GdkEventMotion *event, Toolbar *ui)
{
    (void)scale;
    if (ui->scrubbing) {
        scrub_at(ui, event->x_root);
        return TRUE;
    }
    return FALSE;
}

static gboolean scrub_end(GtkWidget *scale, GdkEventButton *event, Toolbar *ui)
{
    (void)scale;
    if (ui->scrubbing && (event->button == GDK_BUTTON_PRIMARY || event->button == GDK_BUTTON_MIDDLE)) {
        scrub_at(ui, event->x_root);
        ui->scrubbing = FALSE;
        commit_seek(ui);
        return TRUE;
    }
    return FALSE;
}

static gboolean seek_selected(GtkRange *scale, GtkScrollType scroll, gdouble value, Toolbar *ui)
{
    (void)scale;
    (void)scroll;
    if (!ui->scrubbing)
        ui->seek_track = ui->track_generation;
    ui->seek_position = (gint64)(ui->duration * CLAMP(value, 0, 1));
    ui->seek_dirty = TRUE;
    if (!ui->scrubbing)
        commit_seek(ui);
    return FALSE;
}

static void position_received(GObject *source, GAsyncResult *result, gpointer data)
{
    PositionRead *read = data;
    Toolbar *ui = g_object_get_data(G_OBJECT(read->bar), "nuclear-toolbar");
    GVariant *reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, NULL);
    ui->position_pending = FALSE;
    if (reply && !ui->closing && read->generation == ui->timeline_generation) {
        GVariant *position = NULL;
        g_variant_get(reply, "(v)", &position);
        if (g_variant_is_of_type(position, G_VARIANT_TYPE_INT64)) {
            const gint64 sample = g_variant_get_int64(position);
            if (sample >= 0 && (sample > 0 || !ui->playing)
                && sample != ui->last_reported_position)
                reset_position(ui, sample);
        }
        g_variant_unref(position);
        paint_progress(ui);
    }
    g_clear_pointer(&reply, g_variant_unref);
    g_object_unref(read->bar);
    g_free(read);
}

static gboolean refresh_position(gpointer data)
{
    Toolbar *ui = data;
    paint_progress(ui);
    if (!ui->position_pending && ui->duration > 0 && has_player(ui)) {
        PositionRead *read = g_new(PositionRead, 1);
        read->bar = g_object_ref(ui->bar);
        read->generation = ui->timeline_generation;
        ui->position_pending = TRUE;
        g_dbus_connection_call(g_dbus_proxy_get_connection(ui->player), NUCLEAR_BUS,
            MPRIS_PATH, "org.freedesktop.DBus.Properties", "Get",
            g_variant_new("(ss)", PLAYER_IFACE, "Position"), G_VARIANT_TYPE("(v)"),
            G_DBUS_CALL_FLAGS_NO_AUTO_START, 1000, NULL, position_received, read);
    }
    return G_SOURCE_CONTINUE;
}

static void show_preview(Toolbar *ui)
{
    if (has_player(ui) && !gtk_widget_get_mapped(ui->volume_popup)) {
        update_preview(ui);
        show_above(ui->preview, ui->bar);
        update_projectm(ui);
        if (!ui->progress_timer)
            ui->progress_timer = g_timeout_add(500, refresh_position, ui);
        refresh_position(ui);
    }
}

static gboolean point_inside(GtkWidget *widget, gint x, gint y)
{
    GdkRectangle bounds;
    return gtk_widget_get_mapped(widget) && widget_bounds(widget, &bounds)
        && x >= bounds.x && x < bounds.x + bounds.width
        && y >= bounds.y && y < bounds.y + bounds.height;
}

static WnckWindow *find_nuclear_window(Toolbar *ui)
{
    if (!ui->screen)
        return NULL;
    for (GList *item = wnck_screen_get_windows(ui->screen); item; item = item->next) {
        WnckWindow *window = item->data;
        const char *instance = wnck_window_get_class_instance_name(window);
        const char *group = wnck_window_get_class_group_name(window);
        if (wnck_window_get_window_type(window) == WNCK_WINDOW_NORMAL
            && (g_strcmp0(instance, "nuclear-music-player") == 0
                || (group && g_ascii_strcasecmp(group, "nuclear-music-player") == 0)))
            return window;
    }
    return NULL;
}

static void restore_task_button(Toolbar *ui)
{
    if (!ui->hidden_window)
        return;
    WnckWindow *window = wnck_handle_get_window(ui->wm, ui->hidden_window);
    if (window)
        wnck_window_set_skip_tasklist(window, FALSE);
    gdk_display_flush(gtk_widget_get_display(ui->bar));
    ui->hidden_window = 0;
    if (ui->tasklist_state)
        g_unlink(ui->tasklist_state);
}

static void hide_task_button(Toolbar *ui, WnckWindow *window)
{
    if (ui->hidden_window || wnck_window_is_skip_tasklist(window)
        || !ui->tasklist_state || wnck_window_get_pid(window) <= 0
        || g_get_monotonic_time() < ui->restore_deadline
        || g_file_test(ui->tasklist_state, G_FILE_TEST_EXISTS))
        return;

    const gulong xid = wnck_window_get_xid(window);
    gchar *record = g_strdup_printf("0x%08lx %d\n", xid, wnck_window_get_pid(window));
    GError *error = NULL;
    if (g_file_set_contents(ui->tasklist_state, record, -1, &error)) {
        ui->hidden_window = xid;
        wnck_window_set_skip_tasklist(window, TRUE);
    } else {
        g_warning("Nuclear toolbar: %s", error->message);
        g_error_free(error);
        g_clear_pointer(&ui->tasklist_state, g_free);
    }
    g_free(record);
}

static void update_hover(Toolbar *ui)
{
    GdkDisplay *display = gtk_widget_get_display(ui->bar);
    GdkSeat *seat = gdk_display_get_default_seat(display);
    GdkDevice *pointer = seat ? gdk_seat_get_pointer(seat) : NULL;
    if (!pointer)
        return;

    gint x, y;
    gdk_device_get_position(pointer, NULL, &x, &y);
    gint64 now = g_get_monotonic_time();
    gboolean in_bar = point_inside(ui->bar, x, y);
    if (gtk_widget_get_mapped(ui->volume_popup)) {
        ui->enter_time = 0;
        return;
    }

    if (gtk_widget_get_mapped(ui->preview)) {
        if (in_bar || point_inside(ui->preview, x, y) || ui->scrubbing
            || gtk_widget_get_mapped(ui->view_menu)) {
            ui->leave_time = 0;
        } else {
            if (!ui->leave_time)
                ui->leave_time = now;
            if (now - ui->leave_time >= 300 * G_TIME_SPAN_MILLISECOND)
                gtk_widget_hide(ui->preview);
        }
    } else if (in_bar && has_player(ui)) {
        if (!ui->enter_time)
            ui->enter_time = now;
        if (now - ui->enter_time >= 280 * G_TIME_SPAN_MILLISECOND)
            show_preview(ui);
    } else {
        ui->enter_time = 0;
    }
}

static gboolean update_desktop(gpointer data)
{
    Toolbar *ui = data;
    WnckWindow *window = find_nuclear_window(ui);
    if (ui->hidden_window && (!window || wnck_window_get_xid(window) != ui->hidden_window
        || !wnck_window_is_minimized(window)))
        restore_task_button(ui);

    if (window && wnck_window_is_minimized(window)) {
        gtk_widget_show(ui->bar);
        if (gtk_widget_get_mapped(ui->bar))
            hide_task_button(ui, window);
        update_hover(ui);
    } else {
        gtk_widget_hide(ui->preview);
        gtk_widget_hide(ui->volume_popup);
        gtk_widget_hide(ui->bar);
        ui->enter_time = 0;
        ui->leave_time = 0;
    }
    return G_SOURCE_CONTINUE;
}

static void preview_closed(GtkWidget *popup, Toolbar *ui)
{
    (void)popup;
    ui->enter_time = 0;
    ui->leave_time = 0;
    ui->scrubbing = FALSE;
    ui->seek_dirty = FALSE;
    gtk_menu_popdown(GTK_MENU(ui->view_menu));
    projectm_preview_set_active(ui->projectm, FALSE);
    g_clear_handle_id(&ui->progress_timer, g_source_remove);
}

static void preview_mode_changed(GObject *stack, GParamSpec *spec, Toolbar *ui)
{
    (void)spec;
    if (has_player(ui))
        update_preview(ui);
    if (gtk_widget_get_visible(ui->preview))
        show_above(ui->preview, ui->bar);
    const gchar *mode = gtk_stack_get_visible_child_name(GTK_STACK(stack));
    gchar *path = g_build_filename(g_get_user_config_dir(), "toribio-nuclear-toolbar-view", NULL);
    GError *error = NULL;
    if (mode && !g_file_set_contents(path, mode, -1, &error)) {
        g_warning("Nuclear toolbar: %s", error->message);
        g_error_free(error);
    }
    g_free(path);
}

static void select_view(GtkCheckMenuItem *item, GtkStack *stack)
{
    if (gtk_check_menu_item_get_active(item))
        gtk_stack_set_visible_child_name(stack, g_object_get_data(G_OBJECT(item), "preview-mode"));
}

static void build_view_menu(Toolbar *ui, GtkWidget *row, const char *mode)
{
    GtkWidget *button = gtk_menu_button_new();
    gtk_widget_set_tooltip_text(button, "Vista de la ficha");
    atk_object_set_name(gtk_widget_get_accessible(button), "Vista de la ficha");
    gtk_button_set_label(GTK_BUTTON(button), "⋯");
    gtk_widget_set_valign(button, GTK_ALIGN_START);
    gtk_box_pack_end(GTK_BOX(row), button, FALSE, FALSE, 0);

    ui->view_menu = gtk_menu_new();
    GtkWidget *info = gtk_radio_menu_item_new_with_label(NULL, "Información");
    GtkWidget *cover = gtk_radio_menu_item_new_with_label_from_widget(GTK_RADIO_MENU_ITEM(info), "Carátula");
    g_object_set_data(G_OBJECT(info), "preview-mode", "info");
    g_object_set_data(G_OBJECT(cover), "preview-mode", "cover");
    gtk_menu_shell_append(GTK_MENU_SHELL(ui->view_menu), info);
    gtk_menu_shell_append(GTK_MENU_SHELL(ui->view_menu), cover);
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(g_strcmp0(mode, "cover") == 0 ? cover : info), TRUE);
    if (ui->projectm) {
        GtkWidget *visualizer = gtk_radio_menu_item_new_with_label_from_widget(GTK_RADIO_MENU_ITEM(info), "projectM");
        g_object_set_data(G_OBJECT(visualizer), "preview-mode", "projectm");
        gtk_menu_shell_append(GTK_MENU_SHELL(ui->view_menu), visualizer);
        if (g_strcmp0(mode, "projectm") == 0)
            gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(visualizer), TRUE);
        g_signal_connect_object(visualizer, "toggled", G_CALLBACK(select_view), ui->view, 0);
    }
    gtk_widget_show_all(ui->view_menu);
    gtk_menu_button_set_popup(GTK_MENU_BUTTON(button), ui->view_menu);
    g_signal_connect_object(info, "toggled", G_CALLBACK(select_view), ui->view, 0);
    g_signal_connect_object(cover, "toggled", G_CALLBACK(select_view), ui->view, 0);
}

static GtkWidget *info_line(GtkWidget *box)
{
    GtkWidget *label = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
    gtk_box_pack_start(GTK_BOX(box), label, FALSE, FALSE, 0);
    return label;
}

static void build_preview(Toolbar *ui)
{
    ui->preview = new_popup(ui->bar);
    gtk_widget_set_name(ui->preview, "nuclear-track-preview");
    GtkWidget *target = gtk_event_box_new();
    gtk_container_add(GTK_CONTAINER(ui->preview), target);
    GtkWidget *body = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_container_set_border_width(GTK_CONTAINER(body), 8);
    gtk_widget_set_size_request(body, 205, -1);
    gtk_container_add(GTK_CONTAINER(target), body);

    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_box_pack_start(GTK_BOX(body), row, FALSE, FALSE, 0);
    ui->view = gtk_stack_new();
    gtk_stack_set_vhomogeneous(GTK_STACK(ui->view), FALSE);
    GtkWidget *info = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    ui->title = info_line(info);
    gtk_style_context_add_class(gtk_widget_get_style_context(ui->title), "nuclear-track-title");
    ui->artist = info_line(info);
    ui->album = info_line(info);
    ui->cover = gtk_image_new();
    gtk_widget_set_size_request(ui->cover, -1, 112);
    gtk_stack_add_titled(GTK_STACK(ui->view), info, "info", "Información");
    gtk_stack_add_titled(GTK_STACK(ui->view), ui->cover, "cover", "Carátula");
    ui->projectm = projectm_preview_new();
    if (ui->projectm)
        gtk_stack_add_titled(GTK_STACK(ui->view), projectm_preview_widget(ui->projectm),
            "projectm", "projectM");
    gtk_box_pack_start(GTK_BOX(row), ui->view, TRUE, TRUE, 0);

    ui->progress = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0, 1, 0.01);
    gtk_scale_set_draw_value(GTK_SCALE(ui->progress), FALSE);
    gtk_scale_set_has_origin(GTK_SCALE(ui->progress), TRUE);
    gtk_widget_set_tooltip_text(ui->progress, "Haz clic o arrastra para cambiar la posición");
    atk_object_set_name(gtk_widget_get_accessible(ui->progress), "Posición de la canción");
    gtk_widget_add_events(ui->progress, GDK_POINTER_MOTION_MASK);
    g_signal_connect(ui->progress, "button-press-event", G_CALLBACK(scrub_start), ui);
    g_signal_connect(ui->progress, "motion-notify-event", G_CALLBACK(scrub_move), ui);
    g_signal_connect(ui->progress, "button-release-event", G_CALLBACK(scrub_end), ui);
    g_signal_connect(ui->progress, "change-value", G_CALLBACK(seek_selected), ui);
    gtk_box_pack_start(GTK_BOX(body), ui->progress, FALSE, FALSE, 0);

    gchar *path = g_build_filename(g_get_user_config_dir(), "toribio-nuclear-toolbar-view", NULL);
    gchar *mode = NULL;
    g_file_get_contents(path, &mode, NULL, NULL);
    build_view_menu(ui, row, mode);
    gtk_widget_show_all(target);
    if (mode && gtk_stack_get_child_by_name(GTK_STACK(ui->view), mode))
        gtk_stack_set_visible_child_name(GTK_STACK(ui->view), mode);
    g_free(mode);
    g_free(path);

    g_signal_connect(ui->view, "notify::visible-child-name", G_CALLBACK(preview_mode_changed), ui);
    g_signal_connect(ui->preview, "hide", G_CALLBACK(preview_closed), ui);
}

static void open_nuclear(GtkButton *button, Toolbar *ui)
{
    (void)button;
    WnckWindow *window = find_nuclear_window(ui);
    if (window) {
        ui->restore_deadline = g_get_monotonic_time() + G_TIME_SPAN_SECOND;
        restore_task_button(ui);
        wnck_window_activate(window, gtk_get_current_event_time());
    }
}

static GtkWidget *add_button(GtkWidget *box, const char *icon, const char *label)
{
    GtkWidget *button = gtk_button_new_from_icon_name(icon, GTK_ICON_SIZE_MENU);
    gtk_button_set_relief(GTK_BUTTON(button), GTK_RELIEF_NONE);
    gtk_widget_set_tooltip_text(button, label);
    atk_object_set_name(gtk_widget_get_accessible(button), label);
    gtk_box_pack_start(GTK_BOX(box), button, FALSE, FALSE, 0);
    return button;
}

static GtkWidget *add_transport(Toolbar *ui, const char *icon, const char *label, const char *method)
{
    GtkWidget *button = add_button(ui->transport, icon, label);
    g_object_set_data(G_OBJECT(button), "mpris-method", (gpointer)method);
    g_signal_connect(button, "clicked", G_CALLBACK(transport_clicked), ui);
    return button;
}

static void free_toolbar(gpointer data)
{
    Toolbar *ui = data;
    g_clear_object(&ui->player);
    g_clear_object(&ui->wm);
    g_clear_object(&ui->art_request);
    g_free(ui->art_uri);
    g_free(ui->track_key);
    g_free(ui->tasklist_state);
    projectm_preview_free(ui->projectm);
    g_free(ui);
}

static void toolbar_destroyed(GtkWidget *bar, Toolbar *ui)
{
    (void)bar;
    ui->closing = TRUE;
    restore_task_button(ui);
    g_clear_handle_id(&ui->desktop_timer, g_source_remove);
    g_clear_handle_id(&ui->progress_timer, g_source_remove);
    g_clear_handle_id(&ui->volume_timer, g_source_remove);
    if (ui->art_request)
        g_cancellable_cancel(ui->art_request);
    projectm_preview_set_active(ui->projectm, FALSE);
    gtk_widget_destroy(ui->preview);
    gtk_widget_destroy(ui->volume_popup);
}

static GtkWidget *create_toolbar(void)
{
    Toolbar *ui = g_new0(Toolbar, 1);
    ui->last_reported_position = -1;
    ui->tasklist_state = g_strdup(g_getenv("WINTC_NUCLEAR_TASKLIST_STATE"));
    ui->bar = gtk_event_box_new();
    gtk_event_box_set_visible_window(GTK_EVENT_BOX(ui->bar), FALSE);
    GtkWidget *buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_container_add(GTK_CONTAINER(ui->bar), buttons);
    gtk_widget_set_name(ui->bar, "nuclear-toolbar");
    g_object_set_data_full(G_OBJECT(ui->bar), "nuclear-toolbar", ui, free_toolbar);
    g_signal_connect(ui->bar, "destroy", G_CALLBACK(toolbar_destroyed), ui);

    ui->transport = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_box_pack_start(GTK_BOX(buttons), ui->transport, FALSE, FALSE, 0);
    ui->stop = add_transport(ui, "media-playback-stop-symbolic", "Detener", "Stop");
    ui->previous = add_transport(ui, "media-skip-backward-symbolic", "Anterior", "Previous");
    ui->play = add_transport(ui, "media-playback-start-symbolic", "Reproducir", "PlayPause");
    gtk_style_context_add_class(gtk_widget_get_style_context(ui->play), "suggested-action");
    ui->next = add_transport(ui, "media-skip-forward-symbolic", "Siguiente", "Next");

    ui->volume_button = add_button(buttons, "audio-volume-medium-symbolic", "Volumen");
    ui->volume_popup = new_popup(ui->volume_button);
    GtkWidget *volume_target = gtk_event_box_new();
    gtk_container_add(GTK_CONTAINER(ui->volume_popup), volume_target);
    ui->volume = gtk_scale_new_with_range(GTK_ORIENTATION_VERTICAL, 0, 1, 0.02);
    gtk_range_set_inverted(GTK_RANGE(ui->volume), TRUE);
    gtk_scale_set_draw_value(GTK_SCALE(ui->volume), FALSE);
    gtk_widget_set_size_request(ui->volume, 38, 125);
    atk_object_set_name(gtk_widget_get_accessible(ui->volume), "Volumen de Nuclear");
    gtk_container_add(GTK_CONTAINER(volume_target), ui->volume);
    gtk_widget_show_all(volume_target);
    gtk_widget_add_events(volume_target, GDK_ENTER_NOTIFY_MASK | GDK_LEAVE_NOTIFY_MASK);
    g_signal_connect(volume_target, "enter-notify-event", G_CALLBACK(hover_volume), ui);
    g_signal_connect(volume_target, "leave-notify-event", G_CALLBACK(hover_volume), ui);
    g_signal_connect(ui->volume_button, "enter-notify-event", G_CALLBACK(hover_volume), ui);
    g_signal_connect(ui->volume_button, "leave-notify-event", G_CALLBACK(hover_volume), ui);
    g_signal_connect(ui->volume_button, "clicked", G_CALLBACK(open_volume), ui);
    g_signal_connect(ui->volume, "value-changed", G_CALLBACK(volume_changed), ui);
    GtkWidget *restore = add_button(buttons, "view-restore-symbolic", "Restaurar Nuclear");
    g_signal_connect(restore, "clicked", G_CALLBACK(open_nuclear), ui);
    build_preview(ui);

    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css,
        "#nuclear-toolbar { margin: 0 3px; }"
        "#nuclear-toolbar button { min-width: 16px; min-height: 16px; padding: 1px 3px; }"
        "#nuclear-toolbar button.suggested-action { min-width: 25px; padding: 1px 4px; }"
        ".nuclear-popup { background-color: @theme_bg_color; border: 1px solid @borders; }"
        "#nuclear-track-preview { background-color: #202c3b; border-color: #52657c; }"
        "#nuclear-track-preview label { color: #f0f3f7; }"
        "#nuclear-track-preview button label { color: @theme_fg_color; }"
        "#nuclear-track-preview scale { padding: 3px 4px; }"
        "#nuclear-track-preview scale trough { min-height: 4px; background: #4a586a; }"
        "#nuclear-track-preview scale highlight { background: #74a8e8; }"
        "#nuclear-track-preview scale slider { min-width: 10px; min-height: 10px; }"
        "#nuclear-track-preview .nuclear-track-title { font-weight: bold; }",
        -1, NULL);
    gtk_style_context_add_provider_for_screen(gtk_widget_get_screen(ui->bar),
        GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    update_controls(ui);
    g_dbus_proxy_new_for_bus(G_BUS_TYPE_SESSION, G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START,
        NULL, NUCLEAR_BUS, MPRIS_PATH, PLAYER_IFACE, NULL, player_ready, g_object_ref(ui->bar));
    return ui->bar;
}

static gboolean attach_toolbar(gpointer data)
{
    guint *attempts = data;
    GList *windows = gtk_window_list_toplevels();
    for (GList *item = windows; item; item = item->next) {
        GtkWidget *window = item->data;
        if (g_strcmp0(G_OBJECT_TYPE_NAME(window), "WinTCTaskbandWindow") != 0)
            continue;
        GtkWidget *box = gtk_bin_get_child(GTK_BIN(window));
        if (!GTK_IS_BOX(box))
            continue;

        GList *children = gtk_container_get_children(GTK_CONTAINER(box));
        const guint count = g_list_length(children);
        g_list_free(children);
        if (count < 4)
            continue;

        GtkWidget *bar = create_toolbar();
        gtk_box_pack_start(GTK_BOX(box), bar, FALSE, FALSE, 0);
        gtk_box_reorder_child(GTK_BOX(box), bar, count - 1);
        gtk_widget_show_all(bar);
        gtk_widget_set_no_show_all(bar, TRUE);
        Toolbar *ui = g_object_get_data(G_OBJECT(bar), "nuclear-toolbar");
        if (GDK_IS_X11_DISPLAY(gtk_widget_get_display(bar))) {
            ui->wm = wnck_handle_new(WNCK_CLIENT_TYPE_PAGER);
            ui->screen = wnck_handle_get_default_screen(ui->wm);
            if (ui->screen)
                wnck_screen_force_update(ui->screen);
        }
        update_desktop(ui);
        ui->desktop_timer = g_timeout_add(90, update_desktop, ui);
        g_message("Nuclear toolbar: attached before notification area");
        g_list_free(windows);
        return G_SOURCE_REMOVE;
    }
    g_list_free(windows);
    return ++*attempts < 80;
}

G_MODULE_EXPORT void gtk_module_init(gint *argc, gchar ***argv)
{
    (void)argc;
    (void)argv;
    if (g_getenv("WINTC_NUCLEAR_EXPERIMENT") == NULL)
        return;

    gchar *previous_modules = g_strdup(g_getenv("WINTC_NUCLEAR_PREVIOUS_GTK_MODULES"));
    if (previous_modules && *previous_modules)
        g_setenv("GTK_MODULES", previous_modules, TRUE);
    else
        g_unsetenv("GTK_MODULES");
    g_free(previous_modules);
    g_unsetenv("WINTC_NUCLEAR_PREVIOUS_GTK_MODULES");
    g_unsetenv("WINTC_NUCLEAR_EXPERIMENT");

    guint *attempts = g_new0(guint, 1);
    g_timeout_add_full(G_PRIORITY_DEFAULT, 125, attach_toolbar, attempts, g_free);
}
