/*
 * phyos-powermenu — the phyOS power menu: lock, log out, sleep, restart, power off and
 * reload pdwm, in a GTK4 window written in C.
 *
 * Flow:
 *   main: parse argv -> conf_load() -> single-instance lock (a second start closes the open
 *         menu, so the same key opens and closes it) -> build window -> main loop
 *   tiles page: arrows/Tab move the selection, Enter/Space or a click runs the selected tile,
 *         a tile's letter or number runs it at once, Esc/q or a click outside closes
 *   confirm page (reboot, power off, log out, when POWERMENU_CONFIRM=true in phyos.conf or
 *         --confirm): Enter or the same letter again runs it, Esc goes back; with
 *         countdown = N it runs by itself after N seconds
 *   exit: the window is destroyed and the keyboard released first, then the action's shell
 *         command is started in its own session and the menu exits 0; cancelled exits 1.
 *         --dry-run prints "ID<TAB>COMMAND" instead of running it (used by the tests).
 *
 * Layouts: overlay (default) is a fullscreen window that dims the monitor under the pointer
 * (translucent with a compositor such as picom, black without one); card is a small dialog
 * that pdwm floats and centers, like phyos-askpass.
 */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <unistd.h>

#include <gtk/gtk.h>
#include <gdk/x11/gdkx.h>
#include <glib-unix.h>
#include <X11/Xatom.h>
#include <X11/Xlib.h>

#include "conf.h"
#include "icons.h"
#include "info.h"

#ifndef POWERMENU_VERSION
#define POWERMENU_VERSION "dev"
#endif

#define GRAB_TRIES 60
#define GRAB_INTERVAL_MS 50
#define FADE_US (180 * 1000)
#define COUNT_TICK_MS 100

struct ui {
	GtkWidget *win;
	GtkWidget *content;	/* faded in when the window maps */
	GtkWidget *stack;
	GtkWidget *tiles[PM_NACTIONS];	/* by slot */
	GtkWidget *clock;
	GtkWidget *date;

	GtkWidget *q_icon;
	GtkWidget *q_ring;
	GtkWidget *q_title;
	GtkWidget *q_warn;
	GtkWidget *q_go;
	GtkWidget *q_bar;
	GtkWidget *q_count;

	struct pm_conf conf;
	int confirm;		/* reboot, power off and log out ask first */
	int dry_run;
	int sel;		/* selected slot */
	int pending;		/* action on the confirm page, -1 */
	int chosen;		/* action to run after the window is gone, -1 */

	gboolean done;
	gboolean grabbed;
	int grab_tries;
	guint grab_id;
	guint clock_id;
	guint count_id;
	gint64 deadline;
	gint64 fade_start;

	/* the pointer selects a tile only after it really moved, so a pointer that happens to
	 * rest where a tile opens doesn't take the selection away from the keyboard */
	gboolean pointer_seen;
	gboolean pointer_moved;
	double px, py;
};

static const char css[] =
	"window.powermenu.overlay { background: rgba(4, 6, 10, 0.74); }\n"
	"window.powermenu.card { background: transparent; }\n"
	".panel { background: #0b0b0b; border: 1px solid alpha(#1e90ff, 0.55);"
	"  border-radius: 20px; padding: 26px 30px 20px 30px; }\n"
	".brand { color: #1e90ff; font-weight: 800; font-size: 12px; letter-spacing: 5px; }\n"
	".clock { color: #ffffff; font-size: 88px; font-weight: 200; }\n"
	".card .clock { font-size: 44px; font-weight: 300; }\n"
	".date { color: #c8c8c8; font-size: 17px; }\n"
	".card .date { font-size: 14px; }\n"
	".who { color: #767676; font-size: 13px; font-family: monospace; }\n"
	"button.tile { background: alpha(#ffffff, 0.035); color: #cfcfcf;"
	"  border: 1px solid alpha(#ffffff, 0.07); border-radius: 22px;"
	"  padding: 20px 8px 14px 8px; min-width: 126px; box-shadow: none; outline: none;"
	"  transition: background 160ms ease-out, border-color 160ms ease-out,"
	"  box-shadow 160ms ease-out, color 160ms ease-out; }\n"
	".card button.tile { min-width: 104px; padding: 16px 6px 12px 6px; border-radius: 18px; }\n"
	"button.tile.selected { background: alpha(#1e90ff, 0.13); color: #ffffff;"
	"  border-color: #1e90ff;"
	"  box-shadow: 0 0 0 4px alpha(#1e90ff, 0.16), 0 12px 32px alpha(#1e90ff, 0.20); }\n"
	"button.tile.danger.selected { background: alpha(#ff2d3d, 0.12); border-color: #ff2d3d;"
	"  box-shadow: 0 0 0 4px alpha(#ff2d3d, 0.16), 0 12px 32px alpha(#ff2d3d, 0.20); }\n"
	".glyph-wrap { background: alpha(#ffffff, 0.04); border-radius: 999px; padding: 15px;"
	"  transition: background 160ms ease-out; }\n"
	".card .glyph-wrap { padding: 12px; }\n"
	".tile.selected .glyph-wrap { background: alpha(#1e90ff, 0.16); }\n"
	".tile.danger.selected .glyph-wrap { background: alpha(#ff2d3d, 0.16); }\n"
	".glyph { color: #9a9a9a; }\n"
	".tile.selected .glyph { color: #1e90ff; }\n"
	".tile.danger.selected .glyph { color: #ff2d3d; }\n"
	".name { font-size: 14px; font-weight: 600; }\n"
	".keycap { color: #7c7c7c; background: #121212; border: 1px solid #262626;"
	"  border-radius: 6px; padding: 0 7px; font-size: 11px; font-family: monospace; }\n"
	".tile.selected .keycap { color: #ffffff; border-color: alpha(#1e90ff, 0.6); }\n"
	".tile.danger.selected .keycap { border-color: alpha(#ff2d3d, 0.6); }\n"
	".hint { color: #5a5a5a; font-size: 12px; }\n"
	".ring { background: alpha(#ff2d3d, 0.10); border: 1px solid alpha(#ff2d3d, 0.45);"
	"  border-radius: 999px; padding: 24px; }\n"
	".ring .glyph { color: #ff2d3d; }\n"
	".ring.calm { background: alpha(#1e90ff, 0.10); border-color: alpha(#1e90ff, 0.45); }\n"
	".ring.calm .glyph { color: #1e90ff; }\n"
	".q-title { color: #ffffff; font-size: 26px; font-weight: 700; }\n"
	".card .q-title { font-size: 20px; }\n"
	".q-warn { color: #a3a3a3; font-size: 14px; }\n"
	"button.action { border-radius: 11px; min-height: 40px; min-width: 120px; padding: 0 20px;"
	"  font-weight: 600; box-shadow: none; border: none; outline: none; }\n"
	"button.go { background: #ff2d3d; color: #ffffff; }\n"
	"button.go:hover { background: #ff4a58; }\n"
	"button.go.calm { background: #1e90ff; }\n"
	"button.go.calm:hover { background: #3aa0ff; }\n"
	"button.back { background: transparent; color: #bdbdbd; border: 1px solid #2a2a2a; }\n"
	"button.back:hover { color: #ffffff; border-color: #1e90ff; background: alpha(#1e90ff, 0.08); }\n"
	".count { color: #8a8a8a; font-size: 12px; }\n"
	"progressbar.timer trough { min-height: 3px; min-width: 0; margin: 0; border: none;"
	"  background: #1a1a1a; border-radius: 3px; }\n"
	"progressbar.timer progress { min-height: 3px; min-width: 0; margin: 0; border: none;"
	"  background: #ff2d3d; border-radius: 3px; }\n";

/* ---------------------------------------------------------------- X11 helpers */

static Display *
xdisplay(struct ui *ui)
{
	GdkDisplay *d = gtk_widget_get_display(ui->win);

	return GDK_IS_X11_DISPLAY(d) ? gdk_x11_display_get_xdisplay(d) : NULL;
}

static Window
xwindow(struct ui *ui)
{
	GdkSurface *s = gtk_native_get_surface(GTK_NATIVE(ui->win));

	return (s && GDK_IS_X11_SURFACE(s)) ? gdk_x11_surface_get_xid(s) : None;
}

static int
wm_running(Display *dpy)
{
	Atom check = XInternAtom(dpy, "_NET_SUPPORTING_WM_CHECK", False), type;
	unsigned long n = 0, rest;
	unsigned char *prop = NULL;
	int fmt, ok;

	ok = XGetWindowProperty(dpy, DefaultRootWindow(dpy), check, 0, 1, False, XA_WINDOW,
				&type, &fmt, &n, &rest, &prop) == Success && n == 1;
	if (prop)
		XFree(prop);
	return ok;
}

/* the monitor under the pointer, or the first one */
static GdkMonitor *
pointer_monitor(GdkDisplay *gd, GdkRectangle *area)
{
	GListModel *mons = gdk_display_get_monitors(gd);
	GdkMonitor *found = NULL;
	Window root_ret, child;
	int px = 0, py = 0, wx, wy;
	unsigned int mask, i;
	Display *dpy = GDK_IS_X11_DISPLAY(gd) ? gdk_x11_display_get_xdisplay(gd) : NULL;

	if (dpy)
		XQueryPointer(dpy, DefaultRootWindow(dpy), &root_ret, &child, &px, &py, &wx, &wy,
			      &mask);
	for (i = 0; i < g_list_model_get_n_items(mons); i++) {
		GdkMonitor *m = g_list_model_get_item(mons, i);
		GdkRectangle g;

		gdk_monitor_get_geometry(m, &g);
		if (!found || (px >= g.x && px < g.x + g.width && py >= g.y && py < g.y + g.height)) {
			if (found)
				g_object_unref(found);
			found = m;
			*area = g;
			if (px >= g.x && px < g.x + g.width && py >= g.y && py < g.y + g.height)
				break;
		} else {
			g_object_unref(m);
		}
	}
	return found;	/* owned by the caller */
}

static void
ungrab(struct ui *ui)
{
	Display *dpy = xdisplay(ui);

	if (ui->grabbed && dpy) {
		XUngrabKeyboard(dpy, CurrentTime);
		XFlush(dpy);
	}
	ui->grabbed = FALSE;
}

/* without a window manager nothing places the window: put it on the pointer's monitor */
static void
place_self(struct ui *ui, Display *dpy, Window w)
{
	GdkRectangle area = { 0, 0, DisplayWidth(dpy, DefaultScreen(dpy)),
			      DisplayHeight(dpy, DefaultScreen(dpy)) };
	GdkMonitor *m = pointer_monitor(gtk_widget_get_display(ui->win), &area);
	XWindowAttributes wa;

	if (m)
		g_object_unref(m);
	if (ui->conf.layout == PM_LAYOUT_OVERLAY) {
		XMoveResizeWindow(dpy, w, area.x, area.y, (unsigned)area.width,
				  (unsigned)area.height);
		return;
	}
	if (XGetWindowAttributes(dpy, w, &wa))
		XMoveWindow(dpy, w, area.x + (area.width - wa.width) / 2,
			    area.y + (area.height - wa.height) / 2);
}

static gboolean
grab_tick(gpointer data)
{
	struct ui *ui = data;
	Display *dpy = xdisplay(ui);
	Window w = xwindow(ui);
	GdkDisplay *gd = gtk_widget_get_display(ui->win);
	XWindowAttributes wa;
	int viewable;

	if (ui->done || !dpy || w == None) {
		ui->grab_id = 0;
		return G_SOURCE_REMOVE;
	}
	gdk_x11_display_error_trap_push(gd);
	viewable = XGetWindowAttributes(dpy, w, &wa) && wa.map_state == IsViewable;
	if (viewable && ui->grab_tries == 0 && !wm_running(dpy))
		place_self(ui, dpy, w);
	if (viewable) {
		XRaiseWindow(dpy, w);
		XSetInputFocus(dpy, w, RevertToParent, CurrentTime);
		if (!ui->conf.grab ||
		    XGrabKeyboard(dpy, w, True, GrabModeAsync, GrabModeAsync, CurrentTime) ==
			    GrabSuccess)
			ui->grabbed = ui->conf.grab;
	}
	XFlush(dpy);
	gdk_x11_display_error_trap_pop_ignored(gd);

	if ((viewable && (ui->grabbed || !ui->conf.grab)) || ++ui->grab_tries >= GRAB_TRIES) {
		if (!ui->grabbed && ui->conf.grab)
			fprintf(stderr, "phyos-powermenu: could not take the keyboard\n");
		ui->grab_id = 0;
		return G_SOURCE_REMOVE;
	}
	if (viewable)
		ui->grab_tries++;
	return G_SOURCE_CONTINUE;
}

/* card: a dialog pdwm floats and centers; overlay: stays above, fullscreen is asked by GTK */
static void
on_realize(GtkWidget *w, gpointer data)
{
	struct ui *ui = data;
	Display *dpy = xdisplay(ui);
	Window xw = xwindow(ui);
	Atom type, kind, state, states[3];
	int n = 0;

	if (!dpy || xw == None)
		return;
	type = XInternAtom(dpy, "_NET_WM_WINDOW_TYPE", False);
	state = XInternAtom(dpy, "_NET_WM_STATE", False);
	kind = XInternAtom(dpy, ui->conf.layout == PM_LAYOUT_CARD ? "_NET_WM_WINDOW_TYPE_DIALOG"
								  : "_NET_WM_WINDOW_TYPE_NORMAL",
			   False);
	XChangeProperty(dpy, xw, type, XA_ATOM, 32, PropModeReplace, (unsigned char *)&kind, 1);
	states[n++] = XInternAtom(dpy, "_NET_WM_STATE_ABOVE", False);
	if (ui->conf.layout == PM_LAYOUT_CARD)
		states[n++] = XInternAtom(dpy, "_NET_WM_STATE_MODAL", False);
	else
		states[n++] = XInternAtom(dpy, "_NET_WM_STATE_FULLSCREEN", False);
	XChangeProperty(dpy, xw, state, XA_ATOM, 32, PropModeReplace, (unsigned char *)states, n);
}

/* ---------------------------------------------------------------- state */

static void
finish(struct ui *ui, int action)
{
	if (ui->done)
		return;
	ui->chosen = action;
	ui->done = TRUE;
	if (ui->grab_id)
		g_source_remove(ui->grab_id);
	if (ui->clock_id)
		g_source_remove(ui->clock_id);
	if (ui->count_id)
		g_source_remove(ui->count_id);
	ui->grab_id = ui->clock_id = ui->count_id = 0;
	ungrab(ui);
	gtk_widget_set_visible(ui->win, FALSE);
}

static void
select_slot(struct ui *ui, int slot)
{
	int i;

	if (ui->conf.norder == 0)
		return;
	slot = ((slot % ui->conf.norder) + ui->conf.norder) % ui->conf.norder;
	for (i = 0; i < ui->conf.norder; i++) {
		if (i == slot)
			gtk_widget_add_css_class(ui->tiles[i], "selected");
		else
			gtk_widget_remove_css_class(ui->tiles[i], "selected");
	}
	ui->sel = slot;
}

static void
stop_countdown(struct ui *ui)
{
	if (ui->count_id)
		g_source_remove(ui->count_id);
	ui->count_id = 0;
}

static void
show_tiles(struct ui *ui)
{
	stop_countdown(ui);
	ui->pending = -1;
	gtk_stack_set_visible_child_name(GTK_STACK(ui->stack), "tiles");
}

static gboolean
count_tick(gpointer data)
{
	struct ui *ui = data;
	gint64 left = ui->deadline - g_get_monotonic_time();
	char text[64];

	if (left <= 0) {
		ui->count_id = 0;
		finish(ui, ui->pending);
		return G_SOURCE_REMOVE;
	}
	gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(ui->q_bar),
				      (double)left / ((double)ui->conf.countdown * G_USEC_PER_SEC));
	snprintf(text, sizeof text, "%s in %d s", pm_action(ui->pending)->verb,
		 (int)((left + G_USEC_PER_SEC - 1) / G_USEC_PER_SEC));
	gtk_label_set_text(GTK_LABEL(ui->q_count), text);
	return G_SOURCE_CONTINUE;
}

static void
show_confirm(struct ui *ui, int a)
{
	const struct pm_action_info *info = pm_action(a);

	ui->pending = a;
	gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(ui->q_icon), icon_draw,
				       GINT_TO_POINTER(a), NULL);
	gtk_label_set_text(GTK_LABEL(ui->q_title), info->question);
	gtk_label_set_text(GTK_LABEL(ui->q_warn), info->warning);
	gtk_button_set_label(GTK_BUTTON(ui->q_go), info->verb);
	if (info->destructive) {
		gtk_widget_remove_css_class(ui->q_ring, "calm");
		gtk_widget_remove_css_class(ui->q_go, "calm");
	} else {
		gtk_widget_add_css_class(ui->q_ring, "calm");
		gtk_widget_add_css_class(ui->q_go, "calm");
	}
	if (ui->conf.layout == PM_LAYOUT_CARD) {
		/* the card's tiles page is the taller one, so hiding them moves nothing */
		gtk_widget_set_visible(ui->q_bar, ui->conf.countdown > 0);
		gtk_widget_set_visible(ui->q_count, ui->conf.countdown > 0);
	} else {
		gtk_widget_set_opacity(ui->q_bar, ui->conf.countdown > 0);
		gtk_widget_set_opacity(ui->q_count, ui->conf.countdown > 0);
	}
	gtk_label_set_text(GTK_LABEL(ui->q_count), " ");
	gtk_stack_set_visible_child_name(GTK_STACK(ui->stack), "confirm");
	if (ui->conf.countdown > 0) {
		ui->deadline = g_get_monotonic_time() + (gint64)ui->conf.countdown * G_USEC_PER_SEC;
		gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(ui->q_bar), 1.0);
		count_tick(ui);
		ui->count_id = g_timeout_add(COUNT_TICK_MS, count_tick, ui);
	}
}

static void
activate(struct ui *ui, int a)
{
	const struct pm_action_info *info = pm_action(a);
	int slot = conf_slot(&ui->conf, a);

	if (!info || slot < 0)
		return;
	select_slot(ui, slot);
	if (ui->confirm && info->confirms)
		show_confirm(ui, a);
	else
		finish(ui, a);
}

static int
in_confirm(struct ui *ui)
{
	return ui->pending >= 0;
}

/* ---------------------------------------------------------------- input */

static gboolean
on_key(GtkEventControllerKey *k, guint keyval, guint code, GdkModifierType mods, gpointer data)
{
	struct ui *ui = data;
	gunichar ch = gdk_keyval_to_unicode(keyval);
	int a;

	if (mods & (GDK_CONTROL_MASK | GDK_ALT_MASK | GDK_SUPER_MASK))
		return FALSE;

	if (in_confirm(ui)) {
		switch (keyval) {
		case GDK_KEY_Escape:
		case GDK_KEY_BackSpace:
			show_tiles(ui);
			return TRUE;
		case GDK_KEY_Return:
		case GDK_KEY_KP_Enter:
		case GDK_KEY_space:
			finish(ui, ui->pending);
			return TRUE;
		}
		if (ch && pm_action_from_key((char)ch) == ui->pending) {
			finish(ui, ui->pending);
			return TRUE;
		}
		return TRUE;	/* nothing else does anything here */
	}

	switch (keyval) {
	case GDK_KEY_Escape:
	case GDK_KEY_q:
		finish(ui, -1);
		return TRUE;
	case GDK_KEY_Left:
	case GDK_KEY_Up:
	case GDK_KEY_ISO_Left_Tab:
		select_slot(ui, ui->sel - 1);
		return TRUE;
	case GDK_KEY_Right:
	case GDK_KEY_Down:
	case GDK_KEY_Tab:
		select_slot(ui, ui->sel + (mods & GDK_SHIFT_MASK ? -1 : 1));
		return TRUE;
	case GDK_KEY_Home:
		select_slot(ui, 0);
		return TRUE;
	case GDK_KEY_End:
		select_slot(ui, ui->conf.norder - 1);
		return TRUE;
	case GDK_KEY_Return:
	case GDK_KEY_KP_Enter:
	case GDK_KEY_space:
		activate(ui, ui->conf.order[ui->sel]);
		return TRUE;
	}
	if (ch >= '1' && ch <= '9' && (int)(ch - '1') < ui->conf.norder) {
		activate(ui, ui->conf.order[ch - '1']);
		return TRUE;
	}
	if (ch && (a = pm_action_from_key((char)ch)) != PM_NACTIONS && conf_slot(&ui->conf, a) >= 0) {
		activate(ui, a);
		return TRUE;
	}
	return TRUE;
}

static void
on_tile(GtkButton *b, gpointer data)
{
	struct ui *ui = data;

	activate(ui, GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "action")));
}

static void
on_tile_motion(GtkEventControllerMotion *m, double x, double y, gpointer data)
{
	struct ui *ui = data;
	GtkWidget *w = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(m));
	int slot = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(w), "slot"));

	if (ui->pointer_moved && !in_confirm(ui) && slot != ui->sel)
		select_slot(ui, slot);
}

static void
on_win_motion(GtkEventControllerMotion *m, double x, double y, gpointer data)
{
	struct ui *ui = data;

	if (!ui->pointer_seen) {
		ui->pointer_seen = TRUE;
		ui->px = x;
		ui->py = y;
	} else if (!ui->pointer_moved && (x - ui->px) * (x - ui->px) + (y - ui->py) * (y - ui->py) > 16) {
		ui->pointer_moved = TRUE;
	}
}

static void
on_go(GtkButton *b, gpointer data)
{
	struct ui *ui = data;

	if (in_confirm(ui))
		finish(ui, ui->pending);
}

static void
on_back(GtkButton *b, gpointer data)
{
	show_tiles(data);
}

/* a click that lands on no button: outside the menu in overlay, closes it */
static void
on_bg_release(GtkGestureClick *g, int n, double x, double y, gpointer data)
{
	struct ui *ui = data;
	GtkWidget *hit = gtk_widget_pick(ui->win, x, y, GTK_PICK_DEFAULT);

	if (ui->conf.layout != PM_LAYOUT_OVERLAY)
		return;
	if (hit && (GTK_IS_BUTTON(hit) || gtk_widget_get_ancestor(hit, GTK_TYPE_BUTTON)))
		return;
	if (in_confirm(ui))
		show_tiles(ui);
	else
		finish(ui, -1);
}

static gboolean
on_close(GtkWindow *w, gpointer data)
{
	finish(data, -1);
	return TRUE;
}

static gboolean
on_signal(gpointer data)
{
	finish(data, -1);
	return G_SOURCE_CONTINUE;
}

/* ---------------------------------------------------------------- look */

static gboolean
clock_tick(gpointer data)
{
	struct ui *ui = data;
	g_autoptr(GDateTime) now = g_date_time_new_now_local();
	g_autofree char *t = g_date_time_format(now, "%H:%M");
	g_autofree char *d = g_date_time_format(now, "%A, %e %B");

	gtk_label_set_text(GTK_LABEL(ui->clock), t);
	gtk_label_set_text(GTK_LABEL(ui->date), g_strstrip(d));
	return G_SOURCE_CONTINUE;
}

/* fades the content in and lifts it a few pixels while the window appears */
static gboolean
fade_tick(GtkWidget *w, GdkFrameClock *clock, gpointer data)
{
	struct ui *ui = data;
	gint64 now = gdk_frame_clock_get_frame_time(clock);
	double t, e;

	if (!ui->fade_start)
		ui->fade_start = now;
	t = (double)(now - ui->fade_start) / FADE_US;
	if (t > 1)
		t = 1;
	e = 1 - (1 - t) * (1 - t) * (1 - t);	/* ease-out cubic */
	gtk_widget_set_opacity(ui->content, e);
	/* the card window is as big as its content, so only the overlay may move it */
	if (ui->conf.layout == PM_LAYOUT_OVERLAY)
		gtk_widget_set_margin_top(ui->content, (int)((1 - e) * 18));
	return t < 1 ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE;
}

static void
on_map(GtkWidget *w, gpointer data)
{
	struct ui *ui = data;

	ui->fade_start = 0;
	gtk_widget_set_opacity(ui->content, 0);
	gtk_widget_add_tick_callback(ui->content, fade_tick, ui, NULL);
	if (!ui->grab_id && xdisplay(ui))
		ui->grab_id = g_timeout_add(GRAB_INTERVAL_MS, grab_tick, ui);
}

static GtkWidget *
label(const char *text, const char *klass)
{
	GtkWidget *l = gtk_label_new(text);

	if (klass)
		gtk_widget_add_css_class(l, klass);
	return l;
}

static GtkWidget *
glyph(int a, int size, GtkWidget **area_out)
{
	GtkWidget *wrap = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	GtkWidget *area = gtk_drawing_area_new();

	gtk_widget_add_css_class(wrap, "glyph-wrap");
	gtk_widget_set_halign(wrap, GTK_ALIGN_CENTER);
	gtk_widget_add_css_class(area, "glyph");
	gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(area), size);
	gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(area), size);
	gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(area), icon_draw, GINT_TO_POINTER(a), NULL);
	gtk_box_append(GTK_BOX(wrap), area);
	if (area_out)
		*area_out = area;
	return wrap;
}

static GtkWidget *
tile(struct ui *ui, int slot, int a, int card)
{
	const struct pm_action_info *info = pm_action(a);
	GtkWidget *b = gtk_button_new(), *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
	GtkEventController *motion = gtk_event_controller_motion_new();
	char key[16];

	gtk_widget_add_css_class(b, "tile");
	if (info->destructive)
		gtk_widget_add_css_class(b, "danger");
	gtk_widget_set_focusable(b, FALSE);
	g_object_set_data(G_OBJECT(b), "action", GINT_TO_POINTER(a));
	g_object_set_data(G_OBJECT(b), "slot", GINT_TO_POINTER(slot));

	gtk_box_append(GTK_BOX(box), glyph(a, card ? 30 : 38, NULL));
	gtk_box_append(GTK_BOX(box), label(info->label, "name"));
	snprintf(key, sizeof key, "%c", info->key - 'a' + 'A');
	{
		GtkWidget *cap = label(key, "keycap");

		gtk_widget_set_halign(cap, GTK_ALIGN_CENTER);
		gtk_box_append(GTK_BOX(box), cap);
	}
	gtk_button_set_child(GTK_BUTTON(b), box);
	g_signal_connect(b, "clicked", G_CALLBACK(on_tile), ui);
	g_signal_connect(motion, "enter", G_CALLBACK(on_tile_motion), ui);
	g_signal_connect(motion, "motion", G_CALLBACK(on_tile_motion), ui);
	gtk_widget_add_controller(b, motion);
	return b;
}

/*
 * overlay: ring, question, warning, buttons and the countdown stacked in a column;
 * card: the ring on the left and the rest beside it, so the page is no taller than the tiles
 * and the card keeps its size when it switches pages.
 */
static GtkWidget *
confirm_page(struct ui *ui)
{
	int card = ui->conf.layout == PM_LAYOUT_CARD;
	GtkWidget *page = gtk_box_new(card ? GTK_ORIENTATION_HORIZONTAL : GTK_ORIENTATION_VERTICAL,
				      card ? 22 : 14);
	GtkWidget *col = card ? gtk_box_new(GTK_ORIENTATION_VERTICAL, 8) : page;
	GtkWidget *row, *back;
	GtkAlign text_align = card ? GTK_ALIGN_START : GTK_ALIGN_CENTER;

	gtk_widget_set_halign(page, GTK_ALIGN_CENTER);
	gtk_widget_set_valign(page, GTK_ALIGN_CENTER);

	ui->q_ring = glyph(PM_POWEROFF, card ? 40 : 52, &ui->q_icon);
	gtk_widget_remove_css_class(ui->q_ring, "glyph-wrap");
	gtk_widget_add_css_class(ui->q_ring, "ring");
	gtk_widget_set_valign(ui->q_ring, GTK_ALIGN_CENTER);
	if (!card)
		gtk_widget_set_margin_bottom(ui->q_ring, 6);
	gtk_box_append(GTK_BOX(page), ui->q_ring);
	if (card) {
		gtk_widget_set_valign(col, GTK_ALIGN_CENTER);
		gtk_box_append(GTK_BOX(page), col);
	}

	ui->q_title = label("", "q-title");
	gtk_widget_set_halign(ui->q_title, text_align);
	gtk_box_append(GTK_BOX(col), ui->q_title);
	ui->q_warn = label("", "q-warn");
	gtk_widget_set_halign(ui->q_warn, text_align);
	gtk_box_append(GTK_BOX(col), ui->q_warn);

	row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
	gtk_widget_set_halign(row, text_align);
	gtk_widget_set_margin_top(row, card ? 6 : 10);
	back = gtk_button_new_with_label("Cancel");
	gtk_widget_add_css_class(back, "action");
	gtk_widget_add_css_class(back, "back");
	gtk_widget_set_focusable(back, FALSE);
	g_signal_connect(back, "clicked", G_CALLBACK(on_back), ui);
	ui->q_go = gtk_button_new_with_label("");
	gtk_widget_add_css_class(ui->q_go, "action");
	gtk_widget_add_css_class(ui->q_go, "go");
	gtk_widget_set_focusable(ui->q_go, FALSE);
	g_signal_connect(ui->q_go, "clicked", G_CALLBACK(on_go), ui);
	gtk_box_append(GTK_BOX(row), back);
	gtk_box_append(GTK_BOX(row), ui->q_go);
	gtk_box_append(GTK_BOX(col), row);

	/* in the overlay the countdown keeps its space when it is off (opacity 0), so the page
	 * doesn't change height and move the clock */
	ui->q_bar = gtk_progress_bar_new();
	gtk_widget_add_css_class(ui->q_bar, "timer");
	gtk_widget_set_size_request(ui->q_bar, 252, -1);
	gtk_widget_set_halign(ui->q_bar, text_align);
	gtk_widget_set_margin_top(ui->q_bar, 6);
	gtk_box_append(GTK_BOX(col), ui->q_bar);
	ui->q_count = label("", "count");
	gtk_widget_set_halign(ui->q_count, text_align);
	gtk_box_append(GTK_BOX(col), ui->q_count);

	if (!card)
		gtk_box_append(GTK_BOX(page),
			       label("Enter to confirm  \u00b7  Esc to go back", "hint"));
	return page;
}

static void
build(struct ui *ui)
{
	int card = ui->conf.layout == PM_LAYOUT_CARD, i;
	GtkWidget *content, *head, *tiles, *hint, *who;
	GtkEventController *keys;
	GtkGesture *click;
	char uptime[64], whotext[256];
	long up = info_uptime();

	ui->win = gtk_window_new();
	gtk_window_set_title(GTK_WINDOW(ui->win), "phyOS power menu");
	gtk_window_set_decorated(GTK_WINDOW(ui->win), FALSE);
	gtk_widget_add_css_class(ui->win, "powermenu");
	gtk_widget_add_css_class(ui->win, card ? "card" : "overlay");
	if (card)
		gtk_window_set_resizable(GTK_WINDOW(ui->win), FALSE);

	content = gtk_box_new(GTK_ORIENTATION_VERTICAL, card ? 18 : 34);
	ui->content = content;
	gtk_widget_set_halign(content, GTK_ALIGN_CENTER);
	gtk_widget_set_valign(content, GTK_ALIGN_CENTER);
	if (card)
		gtk_widget_add_css_class(content, "panel");

	head = gtk_box_new(GTK_ORIENTATION_VERTICAL, card ? 2 : 4);
	gtk_box_append(GTK_BOX(head), label("PHYOS", "brand"));
	ui->clock = label("", "clock");
	ui->date = label("", "date");
	gtk_box_append(GTK_BOX(head), ui->clock);
	gtk_box_append(GTK_BOX(head), ui->date);
	if (up >= 0)
		info_uptime_text(up, uptime, sizeof uptime);
	snprintf(whotext, sizeof whotext, "%s@%s%s%s", g_get_user_name(), g_get_host_name(),
		 up >= 0 ? "  \u00b7  up " : "", up >= 0 ? uptime : "");
	who = label(whotext, "who");
	gtk_widget_set_margin_top(who, 6);
	gtk_box_append(GTK_BOX(head), who);
	gtk_box_append(GTK_BOX(content), head);

	ui->stack = gtk_stack_new();
	gtk_stack_set_transition_type(GTK_STACK(ui->stack), GTK_STACK_TRANSITION_TYPE_CROSSFADE);
	gtk_stack_set_transition_duration(GTK_STACK(ui->stack), 160);
	gtk_stack_set_hhomogeneous(GTK_STACK(ui->stack), TRUE);
	gtk_stack_set_vhomogeneous(GTK_STACK(ui->stack), TRUE);
	gtk_stack_set_interpolate_size(GTK_STACK(ui->stack), FALSE);

	tiles = gtk_box_new(GTK_ORIENTATION_VERTICAL, card ? 16 : 26);
	{
		GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, card ? 12 : 20);

		gtk_widget_set_halign(row, GTK_ALIGN_CENTER);
		for (i = 0; i < ui->conf.norder; i++) {
			ui->tiles[i] = tile(ui, i, ui->conf.order[i], card);
			gtk_box_append(GTK_BOX(row), ui->tiles[i]);
		}
		gtk_box_append(GTK_BOX(tiles), row);
	}
	hint = label("\u2190 \u2192 choose  \u00b7  Enter  \u00b7  a letter runs it  \u00b7  Esc closes",
		     "hint");
	gtk_box_append(GTK_BOX(tiles), hint);
	gtk_stack_add_named(GTK_STACK(ui->stack), tiles, "tiles");
	gtk_stack_add_named(GTK_STACK(ui->stack), confirm_page(ui), "confirm");
	gtk_stack_set_visible_child_name(GTK_STACK(ui->stack), "tiles");
	gtk_box_append(GTK_BOX(content), ui->stack);

	gtk_window_set_child(GTK_WINDOW(ui->win), content);

	keys = gtk_event_controller_key_new();
	gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
	g_signal_connect(keys, "key-pressed", G_CALLBACK(on_key), ui);
	gtk_widget_add_controller(ui->win, keys);

	{
		GtkEventController *motion = gtk_event_controller_motion_new();

		gtk_event_controller_set_propagation_phase(motion, GTK_PHASE_CAPTURE);
		g_signal_connect(motion, "motion", G_CALLBACK(on_win_motion), ui);
		gtk_widget_add_controller(ui->win, motion);
	}

	click = gtk_gesture_click_new();
	gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(click), GTK_PHASE_BUBBLE);
	g_signal_connect(click, "released", G_CALLBACK(on_bg_release), ui);
	gtk_widget_add_controller(ui->win, GTK_EVENT_CONTROLLER(click));

	g_signal_connect(ui->win, "close-request", G_CALLBACK(on_close), ui);
	g_signal_connect_after(ui->win, "realize", G_CALLBACK(on_realize), ui);
	g_signal_connect(ui->win, "map", G_CALLBACK(on_map), ui);

	{
		int slot = conf_slot(&ui->conf, ui->conf.select);

		select_slot(ui, slot >= 0 ? slot : 0);
	}
	clock_tick(ui);
	ui->clock_id = g_timeout_add_seconds(1, clock_tick, ui);
}

static void
load_css(void)
{
	GtkCssProvider *p = gtk_css_provider_new();

	gtk_css_provider_load_from_string(p, css);
	gtk_style_context_add_provider_for_display(gdk_display_get_default(),
						   GTK_STYLE_PROVIDER(p),
						   GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
	g_object_unref(p);
}

/* ---------------------------------------------------------------- single instance */

/*
 * Holds an flock on $XDG_RUNTIME_DIR/phyos-powermenu.pid for the life of the menu. When the
 * lock is taken, the running menu gets SIGTERM (it closes) and this one returns -1: pressing
 * the menu's key a second time closes it.
 */
static int
take_instance(void)
{
	const char *dir = g_get_user_runtime_dir();
	g_autofree char *path = g_build_filename(dir, "phyos-powermenu.pid", NULL);
	char buf[32];
	ssize_t n;
	int fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
	long pid;

	if (fd < 0)
		return 0;	/* no runtime dir: run without the lock */
	if (flock(fd, LOCK_EX | LOCK_NB) < 0) {
		n = pread(fd, buf, sizeof buf - 1, 0);
		if (n > 0) {
			buf[n] = '\0';
			pid = strtol(buf, NULL, 10);
			if (pid > 1)
				kill((pid_t)pid, SIGTERM);
		}
		close(fd);
		return -1;
	}
	if (ftruncate(fd, 0) == 0) {
		n = snprintf(buf, sizeof buf, "%ld\n", (long)getpid());
		if (pwrite(fd, buf, (size_t)n, 0) < 0)
			fprintf(stderr, "phyos-powermenu: cannot write %s\n", path);
	}
	return fd;	/* kept open: the lock lives until exit */
}

/* ---------------------------------------------------------------- run */

static void
child_setup(gpointer data)
{
	setsid();
}

static int
run_action(struct ui *ui, int a)
{
	const char *cmd = conf_command(&ui->conf, a, info_is_systemd(NULL));
	const char *argv[] = { "/bin/sh", "-c", cmd, NULL };
	g_autoptr(GError) err = NULL;

	if (ui->dry_run) {
		printf("%s\t%s\n", pm_action(a)->id, cmd);
		fflush(stdout);
		return 0;
	}
	if (!g_spawn_async(NULL, (char **)argv, NULL, G_SPAWN_DEFAULT, child_setup, NULL, NULL,
			   &err)) {
		fprintf(stderr, "phyos-powermenu: %s: %s\n", pm_action(a)->id, err->message);
		return 1;
	}
	return 0;
}

static void
usage(FILE *f)
{
	fprintf(f,
		"usage: phyos-powermenu [OPTIONS] [ACTION]\n"
		"Opens the phyOS power menu. With ACTION (lock, logout, suspend, hibernate,\n"
		"reboot, poweroff, renew) it opens on that action's confirmation, or runs it\n"
		"at once when it needs none.\n"
		"\n"
		"  --layout=overlay|card   overlay dims the screen, card is a small box\n"
		"  --confirm, --no-confirm ask before reboot, power off and log out\n"
		"                          (default: POWERMENU_CONFIRM in phyos.conf)\n"
		"  --countdown=SECONDS     confirmation runs the action by itself after this\n"
		"  --dry-run               print the command instead of running it\n"
		"  --commands              list every action with its command and exit\n"
		"  -h, --help, -v, --version\n"
		"\n"
		"Settings: ~/.config/phyos/powermenu/powermenu.conf\n"
		"Exit status: 0 when an action ran, 1 when the menu was closed.\n");
}

int
main(int argc, char **argv)
{
	struct ui ui = { 0 };
	char conf_path[4096];
	int i, direct = -1, status, lock_fd, list = 0, confirm_flag = -1;

	ui.pending = ui.chosen = -1;
	conf_load(&ui.conf, conf_path, sizeof conf_path);

	for (i = 1; i < argc; i++) {
		const char *a = argv[i];

		if (!strcmp(a, "-h") || !strcmp(a, "--help")) {
			usage(stdout);
			return 0;
		} else if (!strcmp(a, "-v") || !strcmp(a, "--version")) {
			printf("phyos-powermenu %s\n", POWERMENU_VERSION);
			return 0;
		} else if (!strcmp(a, "--layout=overlay")) {
			ui.conf.layout = PM_LAYOUT_OVERLAY;
		} else if (!strcmp(a, "--layout=card")) {
			ui.conf.layout = PM_LAYOUT_CARD;
		} else if (!strcmp(a, "--confirm")) {
			confirm_flag = 1;
		} else if (!strcmp(a, "--no-confirm")) {
			confirm_flag = 0;
		} else if (!strncmp(a, "--countdown=", 12)) {
			char *end;
			long n = strtol(a + 12, &end, 10);

			if (*end || n < 0 || n > CONF_COUNTDOWN_MAX) {
				fprintf(stderr, "phyos-powermenu: bad countdown: %s\n", a + 12);
				return 2;
			}
			ui.conf.countdown = (int)n;
		} else if (!strcmp(a, "--dry-run")) {
			ui.dry_run = 1;
		} else if (!strcmp(a, "--commands")) {
			list = 1;
		} else if (a[0] != '-' && direct < 0 &&
			   (direct = pm_action_from_id(a)) != PM_NACTIONS) {
			continue;
		} else {
			fprintf(stderr, "phyos-powermenu: unknown argument: %s\n", a);
			usage(stderr);
			return 2;
		}
	}
	ui.confirm = confirm_flag >= 0 ? confirm_flag : info_confirm_from_phyos_conf();

	if (list) {
		int sd = info_is_systemd(NULL);

		for (i = 0; i < PM_NACTIONS; i++)
			printf("%s\t%s\n", pm_action(i)->id, conf_command(&ui.conf, i, sd));
		return 0;
	}

	/* an action given on the command line must have a tile to show its confirmation */
	if (direct >= 0 && conf_slot(&ui.conf, direct) < 0 && ui.conf.norder < PM_NACTIONS)
		ui.conf.order[ui.conf.norder++] = direct;
	if (direct >= 0 && !(ui.confirm && pm_action(direct)->confirms))
		return run_action(&ui, direct);

	lock_fd = take_instance();
	if (lock_fd < 0)
		return 1;

	g_set_prgname("phyos-powermenu");
	if (!gtk_init_check()) {
		fprintf(stderr, "phyos-powermenu: cannot open the display\n");
		return 1;
	}
	load_css();
	build(&ui);
	if (direct >= 0)
		activate(&ui, direct);

	g_unix_signal_add(SIGTERM, on_signal, &ui);
	g_unix_signal_add(SIGINT, on_signal, &ui);
	g_unix_signal_add(SIGHUP, on_signal, &ui);

	if (ui.conf.layout == PM_LAYOUT_OVERLAY) {
		GdkRectangle area;
		GdkMonitor *m = pointer_monitor(gdk_display_get_default(), &area);

		if (m) {
			gtk_window_set_default_size(GTK_WINDOW(ui.win), area.width, area.height);
			gtk_window_fullscreen_on_monitor(GTK_WINDOW(ui.win), m);
			g_object_unref(m);
		} else {
			gtk_window_fullscreen(GTK_WINDOW(ui.win));
		}
	}
	gtk_window_present(GTK_WINDOW(ui.win));
	while (!ui.done)
		g_main_context_iteration(NULL, TRUE);
	gtk_window_destroy(GTK_WINDOW(ui.win));
	while (g_main_context_pending(NULL))
		g_main_context_iteration(NULL, FALSE);
	{
		Display *dpy = GDK_IS_X11_DISPLAY(gdk_display_get_default())
				       ? gdk_x11_display_get_xdisplay(gdk_display_get_default())
				       : NULL;

		if (dpy)
			XSync(dpy, False);
	}

	status = ui.chosen >= 0 ? run_action(&ui, ui.chosen) : 1;
	if (lock_fd > 0)
		close(lock_fd);
	return status;
}
