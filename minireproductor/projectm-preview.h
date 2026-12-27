#pragma once

#include <gtk/gtk.h>

typedef struct ProjectMPreview ProjectMPreview;

ProjectMPreview *projectm_preview_new(void);
GtkWidget *projectm_preview_widget(ProjectMPreview *preview);
void projectm_preview_set_active(ProjectMPreview *preview, gboolean active);
void projectm_preview_free(ProjectMPreview *preview);
