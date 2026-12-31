/*
 * phyos-powermenu — the phyOS power menu: lock, log out, sleep, restart, power off and
 * renew pdwm, in a small GTK4 box in the middle of the screen, written in C.
 *
 *   +--------------------------------------+
 *   | rzero@FTL · up 3 h 12 min      01:14 |   header
 *   |  [lock] [out] [pwr] [rst] [pdwm]     |   icon tiles, one selected
 *   | Power off                         P  |   footer: name of the selected tile + its key
 *   +--------------------------------------+   (or "Power off?  [Cancel] [Power off]")
 *
 * Flow:
 *   main: parse argv -> conf_load() -> single-instance lock (a second start closes the open
 *         menu, so the same key opens and closes it) -> build window -> main loop
 *   tiles: arrows/Tab move the selection, Enter/Space or a click runs the selected tile,
 *         a tile's letter or number runs it at once, Esc/q closes
 *   confirm (reboot, power off, log out, when POWERMENU_CONFIRM=true in phyos.conf or
 *         --confirm): the footer turns into the question in place, so the box keeps its
 *         size; Enter or the same letter again runs it, Esc goes back; with countdown = N
 *         it runs by itself after N seconds (a thin bar under the footer)
 *   exit: the window is destroyed and the keyboard released first, then the action's shell
 *         command is started in its own session and the menu exits 0; cancelled exits 1.
 *         --dry-run prints "ID<TAB>COMMAND" instead of running it (used by the tests).
 *
 * The window is a dialog (_NET_WM_WINDOW_TYPE_DIALOG), which pdwm floats and centers, like
 * phyos-askpass; without a window manager it centers itself on the pointer's monitor.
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
#define FADE_US (140 * 1000)
#define COUNT_TICK_MS 50
#define ICON_SIZE 24

struct ui {
	GtkWidget *win;
	GtkWidget *root;	/* overlay: the panel with the countdown bar over its bottom */
	GtkWidget *panel;
	GtkWidget *tiles[PM_NACTIONS];	/* by slot */
	GtkWidget *clock;
	GtkWidget *footer;	/* stack: "info" or "confirm" */
	GtkWidget *name;
	GtkWidget *key;
	GtkWidget *question;
	GtkWidget *go;
	GtkWidget *bar;

	struct pm_conf conf;
	int confirm;		/* reboot, power off and log out ask first */
	int dry_run;
	int sel;		/* selected slot */
	int pending;		/* action waiting on the confirmation, -1 */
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
	"window.powermenu { background: transparent; }\n"
	".panel { background: #0b0b0b; border: 1px solid alpha(#1e90ff, 0.45);"
	"  border-radius: 16px; padding: 12px 14px 12px 14px; }\n"
	".who { color: #6c6c6c; font-size: 11px; font-family: monospace; }\n"
	".clock { color: #d0d0d0; font-size: 12px; font-weight: 700;"
	"  font-feature-settings: \"tnum\"; }\n"
	"button.tile { background: #121212; color: #8c8c8c; border: 1px solid #1e1e1e;"
	"  border-radius: 12px; min-width: 54px; min-height: 54px; padding: 0;"
	"  box-shadow: none; outline: none;"
	"  transition: background 120ms ease-out, border-color 120ms ease-out,"
	"  color 120ms ease-out, box-shadow 120ms ease-out; }\n"
	"button.tile:hover { background: #161616; }\n"
	"button.tile.selected { background: alpha(#1e90ff, 0.14); color: #1e90ff;"
	"  border-color: #1e90ff; box-shadow: 0 0 0 3px alpha(#1e90ff, 0.14); }\n"
	"button.tile.danger.selected { background: alpha(#ff2d3d, 0.13); color: #ff2d3d;"
	"  border-color: #ff2d3d; box-shadow: 0 0 0 3px alpha(#ff2d3d, 0.14); }\n"
	".tile .glyph { color: inherit; }\n"
	".name { color: #ffffff; font-size: 13px; font-weight: 600; }\n"
	".keycap { color: #8a8a8a; background: #141414; border: 1px solid #262626;"
	"  border-radius: 5px; padding: 0 6px; font-size: 11px; font-family: monospace; }\n"
	".question { color: #ffffff; font-size: 13px; font-weight: 700; }\n"
	".question.danger { color: #ff2d3d; }\n"
	"button.small { min-height: 26px; padding: 0 12px; border-radius: 8px; font-size: 12px;"
	"  font-weight: 600; box-shadow: none; outline: none; }\n"
	"button.back { background: transparent; color: #b0b0b0; border: 1px solid #2a2a2a; }\n"
	"button.back:hover { color: #ffffff; border-color: #1e90ff; }\n"
	"button.go { background: #1e90ff; color: #ffffff; border: none; }\n"
	"button.go:hover { background: #3aa0ff; }\n"
	"button.go.danger { background: #ff2d3d; }\n"
	"button.go.danger:hover { background: #ff4a58; }\n"
	"progressbar.timer trough { min-height: 2px; min-width: 0; margin: 0; border: none;"
	"  background: transparent; border-radius: 2px; }\n"
	"progressbar.timer progress { min-height: 2px; min-width: 0; margin: 0; border: none;"
	"  background: #ff2d3d; border-radius: 2px; }\n";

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

/* without a window manager nothing places the window: center it on the pointer's monitor */
static void
center_self(struct ui *ui, Display *dpy, Window w)
{
	GListModel *mons = gdk_display_get_monitors(gtk_widget_get_display(ui->win));
	GdkRectangle area = { 0, 0, DisplayWidth(dpy, DefaultScreen(dpy)),
			      DisplayHeight(dpy, DefaultScreen(dpy)) };
	Window root_ret, child;
	int px = 0, py = 0, wx, wy;
	unsigned int mask, i;
	XWindowAttributes wa;

	XQueryPointer(dpy, DefaultRootWindow(dpy), &root_ret, &child, &px, &py, &wx, &wy, &mask);
	for (i = 0; i < g_list_model_get_n_items(mons); i++) {
		g_autoptr(GdkMonitor) m = g_list_model_get_item(mons, i);
		GdkRectangle g;

		gdk_monitor_get_geometry(m, &g);
		if (px >= g.x && px < g.x + g.width && py >= g.y && py < g.y + g.height) {
			area = g;
			break;
		}
	}
	if (XGetWindowAttributes(dpy, w, &wa))
		XMoveWindow(dpy, w, area.x + (area.width - wa.width) / 2,
			    area.y + (area.height - wa.height) / 2);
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
		center_self(ui, dpy, w);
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

/* marks the X window as a dialog before it is mapped, so pdwm floats and centers it */
static void
on_realize(GtkWidget *w, gpointer data)
{
	struct ui *ui = data;
	Display *dpy = xdisplay(ui);
	Window xw = xwindow(ui);
	Atom type, dialog, state, states[2];

	if (!dpy || xw == None)
		return;
	type = XInternAtom(dpy, "_NET_WM_WINDOW_TYPE", False);
	dialog = XInternAtom(dpy, "_NET_WM_WINDOW_TYPE_DIALOG", False);
	state = XInternAtom(dpy, "_NET_WM_STATE", False);
	states[0] = XInternAtom(dpy, "_NET_WM_STATE_MODAL", False);
	states[1] = XInternAtom(dpy, "_NET_WM_STATE_ABOVE", False);
	XChangeProperty(dpy, xw, type, XA_ATOM, 32, PropModeReplace, (unsigned char *)&dialog, 1);
	XChangeProperty(dpy, xw, state, XA_ATOM, 32, PropModeReplace, (unsigned char *)states, 2);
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

/* the footer names the selected tile and its key */
static void
show_info(struct ui *ui)
{
	const struct pm_action_info *info = pm_action(ui->conf.order[ui->sel]);
	char key[8];

	gtk_label_set_text(GTK_LABEL(ui->name), info->label);
	snprintf(key, sizeof key, "%c", info->key - 'a' + 'A');
	gtk_label_set_text(GTK_LABEL(ui->key), key);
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
	show_info(ui);
}

static int
in_confirm(struct ui *ui)
{
	return ui->pending >= 0;
}

static void
show_tiles(struct ui *ui)
{
	if (ui->count_id)
		g_source_remove(ui->count_id);
	ui->count_id = 0;
	ui->pending = -1;
	gtk_widget_set_opacity(ui->bar, 0);
	gtk_stack_set_visible_child_name(GTK_STACK(ui->footer), "info");
}

static gboolean
count_tick(gpointer data)
{
	struct ui *ui = data;
	gint64 left = ui->deadline - g_get_monotonic_time();

	if (left <= 0) {
		ui->count_id = 0;
		finish(ui, ui->pending);
		return G_SOURCE_REMOVE;
	}
	gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(ui->bar),
				      (double)left / ((double)ui->conf.countdown * G_USEC_PER_SEC));
	return G_SOURCE_CONTINUE;
}

static void
show_confirm(struct ui *ui, int a)
{
	const struct pm_action_info *info = pm_action(a);

	ui->pending = a;
	gtk_label_set_text(GTK_LABEL(ui->question), info->question);
	gtk_button_set_label(GTK_BUTTON(ui->go), info->verb);
	if (info->destructive) {
		gtk_widget_add_css_class(ui->question, "danger");
		gtk_widget_add_css_class(ui->go, "danger");
	} else {
		gtk_widget_remove_css_class(ui->question, "danger");
		gtk_widget_remove_css_class(ui->go, "danger");
	}
	gtk_stack_set_visible_child_name(GTK_STACK(ui->footer), "confirm");
	if (ui->conf.countdown > 0) {
		ui->deadline = g_get_monotonic_time() + (gint64)ui->conf.countdown * G_USEC_PER_SEC;
		gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(ui->bar), 1.0);
		gtk_widget_set_opacity(ui->bar, 1);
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
		if (ch && pm_action_from_key((char)ch) == ui->pending)
			finish(ui, ui->pending);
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
	if (ch && (a = pm_action_from_key((char)ch)) != PM_NACTIONS && conf_slot(&ui->conf, a) >= 0)
		activate(ui, a);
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
	} else if (!ui->pointer_moved &&
		   (x - ui->px) * (x - ui->px) + (y - ui->py) * (y - ui->py) > 16) {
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

	gtk_label_set_text(GTK_LABEL(ui->clock), t);
	return G_SOURCE_CONTINUE;
}

/* fades the box in while the window appears */
static gboolean
fade_tick(GtkWidget *w, GdkFrameClock *clock, gpointer data)
{
	struct ui *ui = data;
	gint64 now = gdk_frame_clock_get_frame_time(clock);
	double t;

	if (!ui->fade_start)
		ui->fade_start = now;
	t = (double)(now - ui->fade_start) / FADE_US;
	if (t > 1)
		t = 1;
	gtk_widget_set_opacity(ui->root, 1 - (1 - t) * (1 - t) * (1 - t));	/* ease-out */
	return t < 1 ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE;
}

static void
on_map(GtkWidget *w, gpointer data)
{
	struct ui *ui = data;

	ui->fade_start = 0;
	gtk_widget_set_opacity(ui->root, 0);
	gtk_widget_add_tick_callback(ui->root, fade_tick, ui, NULL);
	if (!ui->grab_id && xdisplay(ui))
		ui->grab_id = g_timeout_add(GRAB_INTERVAL_MS, grab_tick, ui);
}

static GtkWidget *
label(const char *text, const char *klass, GtkAlign align)
{
	GtkWidget *l = gtk_label_new(text);

	if (klass)
		gtk_widget_add_css_class(l, klass);
	gtk_widget_set_halign(l, align);
	gtk_widget_set_valign(l, GTK_ALIGN_CENTER);
	return l;
}

static GtkWidget *
tile(struct ui *ui, int slot, int a)
{
	const struct pm_action_info *info = pm_action(a);
	GtkWidget *b = gtk_button_new(), *area = gtk_drawing_area_new();
	GtkEventController *motion = gtk_event_controller_motion_new();

	gtk_widget_add_css_class(b, "tile");
	if (info->destructive)
		gtk_widget_add_css_class(b, "danger");
	gtk_widget_set_focusable(b, FALSE);
	g_object_set_data(G_OBJECT(b), "action", GINT_TO_POINTER(a));
	g_object_set_data(G_OBJECT(b), "slot", GINT_TO_POINTER(slot));

	gtk_widget_add_css_class(area, "glyph");
	gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(area), ICON_SIZE);
	gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(area), ICON_SIZE);
	gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(area), icon_draw, GINT_TO_POINTER(a), NULL);
	gtk_widget_set_halign(area, GTK_ALIGN_CENTER);
	gtk_widget_set_valign(area, GTK_ALIGN_CENTER);
	gtk_button_set_child(GTK_BUTTON(b), area);

	g_signal_connect(b, "clicked", G_CALLBACK(on_tile), ui);
	g_signal_connect(motion, "enter", G_CALLBACK(on_tile_motion), ui);
	g_signal_connect(motion, "motion", G_CALLBACK(on_tile_motion), ui);
	gtk_widget_add_controller(b, motion);
	return b;
}

static GtkWidget *
small_button(const char *text, const char *klass, GCallback cb, struct ui *ui)
{
	GtkWidget *b = gtk_button_new_with_label(text);

	gtk_widget_add_css_class(b, "small");
	gtk_widget_add_css_class(b, klass);
	gtk_widget_set_focusable(b, FALSE);
	gtk_widget_set_valign(b, GTK_ALIGN_CENTER);
	g_signal_connect(b, "clicked", cb, ui);
	return b;
}

static void
build(struct ui *ui)
{
	GtkWidget *head, *row, *info, *confirm, *who;
	GtkEventController *keys, *motion;
	char uptime[64], whotext[256];
	long up = info_uptime();
	int i;

	ui->win = gtk_window_new();
	gtk_window_set_title(GTK_WINDOW(ui->win), "phyOS power menu");
	gtk_window_set_decorated(GTK_WINDOW(ui->win), FALSE);
	gtk_window_set_resizable(GTK_WINDOW(ui->win), FALSE);
	gtk_widget_add_css_class(ui->win, "powermenu");

	ui->panel = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
	gtk_widget_add_css_class(ui->panel, "panel");

	/* header: who and how long up, the time on the right */
	head = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
	if (up >= 0)
		info_uptime_text(up, uptime, sizeof uptime);
	snprintf(whotext, sizeof whotext, "%s@%s%s%s", g_get_user_name(), g_get_host_name(),
		 up >= 0 ? " \u00b7 up " : "", up >= 0 ? uptime : "");
	who = label(whotext, "who", GTK_ALIGN_START);
	gtk_label_set_ellipsize(GTK_LABEL(who), PANGO_ELLIPSIZE_END);
	gtk_widget_set_hexpand(who, TRUE);
	gtk_box_append(GTK_BOX(head), who);
	ui->clock = label("", "clock", GTK_ALIGN_END);
	gtk_box_append(GTK_BOX(head), ui->clock);
	gtk_box_append(GTK_BOX(ui->panel), head);

	row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	gtk_box_set_homogeneous(GTK_BOX(row), TRUE);
	for (i = 0; i < ui->conf.norder; i++) {
		ui->tiles[i] = tile(ui, i, ui->conf.order[i]);
		gtk_box_append(GTK_BOX(row), ui->tiles[i]);
	}
	gtk_box_append(GTK_BOX(ui->panel), row);

	/* footer: the selected tile's name and key, or the confirmation in the same place */
	ui->footer = gtk_stack_new();
	gtk_stack_set_transition_type(GTK_STACK(ui->footer), GTK_STACK_TRANSITION_TYPE_CROSSFADE);
	gtk_stack_set_transition_duration(GTK_STACK(ui->footer), 120);
	gtk_stack_set_hhomogeneous(GTK_STACK(ui->footer), TRUE);
	gtk_stack_set_vhomogeneous(GTK_STACK(ui->footer), TRUE);

	info = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	ui->name = label("", "name", GTK_ALIGN_START);
	gtk_widget_set_hexpand(ui->name, TRUE);
	ui->key = label("", "keycap", GTK_ALIGN_END);
	gtk_box_append(GTK_BOX(info), ui->name);
	gtk_box_append(GTK_BOX(info), ui->key);
	gtk_stack_add_named(GTK_STACK(ui->footer), info, "info");

	confirm = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	ui->question = label("", "question", GTK_ALIGN_START);
	gtk_widget_set_hexpand(ui->question, TRUE);
	gtk_box_append(GTK_BOX(confirm), ui->question);
	gtk_box_append(GTK_BOX(confirm), small_button("Cancel", "back", G_CALLBACK(on_back), ui));
	ui->go = small_button("", "go", G_CALLBACK(on_go), ui);
	gtk_box_append(GTK_BOX(confirm), ui->go);
	gtk_stack_add_named(GTK_STACK(ui->footer), confirm, "confirm");
	gtk_stack_set_visible_child_name(GTK_STACK(ui->footer), "info");
	gtk_widget_set_margin_start(ui->footer, 2);
	gtk_widget_set_margin_end(ui->footer, 2);
	gtk_box_append(GTK_BOX(ui->panel), ui->footer);

	/* countdown: a 2px line over the bottom edge of the box, shown only while it counts */
	ui->root = gtk_overlay_new();
	gtk_overlay_set_child(GTK_OVERLAY(ui->root), ui->panel);
	ui->bar = gtk_progress_bar_new();
	gtk_widget_add_css_class(ui->bar, "timer");
	gtk_widget_set_opacity(ui->bar, 0);
	gtk_widget_set_valign(ui->bar, GTK_ALIGN_END);
	gtk_widget_set_margin_start(ui->bar, 18);
	gtk_widget_set_margin_end(ui->bar, 18);
	gtk_widget_set_margin_bottom(ui->bar, 4);
	gtk_widget_set_can_target(ui->bar, FALSE);
	gtk_overlay_add_overlay(GTK_OVERLAY(ui->root), ui->bar);

	gtk_window_set_child(GTK_WINDOW(ui->win), ui->root);

	keys = gtk_event_controller_key_new();
	gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
	g_signal_connect(keys, "key-pressed", G_CALLBACK(on_key), ui);
	gtk_widget_add_controller(ui->win, keys);

	motion = gtk_event_controller_motion_new();
	gtk_event_controller_set_propagation_phase(motion, GTK_PHASE_CAPTURE);
	g_signal_connect(motion, "motion", G_CALLBACK(on_win_motion), ui);
	gtk_widget_add_controller(ui->win, motion);

	g_signal_connect(ui->win, "close-request", G_CALLBACK(on_close), ui);
	g_signal_connect_after(ui->win, "realize", G_CALLBACK(on_realize), ui);
	g_signal_connect(ui->win, "map", G_CALLBACK(on_map), ui);

	i = conf_slot(&ui->conf, ui->conf.select);
	select_slot(ui, i >= 0 ? i : 0);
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
 * the menu's key a second time closes it. -2 means there is no runtime dir to lock in.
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
		return -2;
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
	int i, direct = -1, status, lock_fd, list = 0, confirm_flag = -1;

	ui.pending = ui.chosen = -1;
	conf_load(&ui.conf, NULL, 0);

	for (i = 1; i < argc; i++) {
		const char *a = argv[i];

		if (!strcmp(a, "-h") || !strcmp(a, "--help")) {
			usage(stdout);
			return 0;
		} else if (!strcmp(a, "-v") || !strcmp(a, "--version")) {
			printf("phyos-powermenu %s\n", POWERMENU_VERSION);
			return 0;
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
		} else if (a[0] != '-' && direct < 0 && pm_action_from_id(a) != PM_NACTIONS) {
			direct = pm_action_from_id(a);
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
	if (lock_fd == -1)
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

	gtk_window_present(GTK_WINDOW(ui.win));
	while (!ui.done)
		g_main_context_iteration(NULL, TRUE);
	gtk_window_destroy(GTK_WINDOW(ui.win));
	while (g_main_context_pending(NULL))
		g_main_context_iteration(NULL, FALSE);
	if (GDK_IS_X11_DISPLAY(gdk_display_get_default()))
		XSync(gdk_x11_display_get_xdisplay(gdk_display_get_default()), False);

	status = ui.chosen >= 0 ? run_action(&ui, ui.chosen) : 1;
	if (lock_fd >= 0)
		close(lock_fd);
	return status;
}
