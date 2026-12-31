/* Line icons of the power menu tiles, drawn with cairo in the widget's CSS color. */
#ifndef ICONS_H
#define ICONS_H

#include <gtk/gtk.h>

/* draw func for a GtkDrawingArea; data is GINT_TO_POINTER(enum pm_action) */
void icon_draw(GtkDrawingArea *area, cairo_t *cr, int w, int h, gpointer data);

#endif
