/*
 * Each icon is drawn in a unit square (0..1 on both axes), scaled to the smaller side of the
 * widget and centered, with round caps and joins, so they share one stroke weight.
 */
#include <math.h>

#include "conf.h"
#include "icons.h"

#define STROKE 0.075

static void
power(cairo_t *cr)
{
	/* ring with a gap at the top, and the bar through the gap */
	cairo_arc(cr, 0.5, 0.54, 0.31, -G_PI / 2 + 0.62, -G_PI / 2 - 0.62 + 2 * G_PI);
	cairo_stroke(cr);
	cairo_move_to(cr, 0.5, 0.13);
	cairo_line_to(cr, 0.5, 0.47);
	cairo_stroke(cr);
}

static void
reboot(cairo_t *cr)
{
	double a0 = -G_PI / 2 + 0.25, a1 = a0 + 2 * G_PI - 0.95, r = 0.31;
	double ex = 0.5 + r * cos(a1), ey = 0.52 + r * sin(a1);
	/* tangent of a clockwise arc at its end, and the normal to it */
	double tx = -sin(a1), ty = cos(a1), nx = cos(a1), ny = sin(a1), h = 0.13;

	cairo_arc(cr, 0.5, 0.52, r, a0, a1);
	cairo_stroke(cr);
	/* arrowhead: a chevron pointing along the tangent */
	cairo_move_to(cr, ex - tx * h + nx * h, ey - ty * h + ny * h);
	cairo_line_to(cr, ex + tx * 0.02, ey + ty * 0.02);
	cairo_line_to(cr, ex - tx * h - nx * h, ey - ty * h - ny * h);
	cairo_stroke(cr);
}

static void
rounded(cairo_t *cr, double x, double y, double w, double h, double r)
{
	cairo_new_sub_path(cr);
	cairo_arc(cr, x + w - r, y + r, r, -G_PI / 2, 0);
	cairo_arc(cr, x + w - r, y + h - r, r, 0, G_PI / 2);
	cairo_arc(cr, x + r, y + h - r, r, G_PI / 2, G_PI);
	cairo_arc(cr, x + r, y + r, r, G_PI, 3 * G_PI / 2);
	cairo_close_path(cr);
}

static void
lock(cairo_t *cr)
{
	/* shackle */
	cairo_move_to(cr, 0.32, 0.46);
	cairo_line_to(cr, 0.32, 0.34);
	cairo_arc(cr, 0.5, 0.34, 0.18, G_PI, 2 * G_PI);
	cairo_line_to(cr, 0.68, 0.46);
	cairo_stroke(cr);
	/* body and keyhole */
	rounded(cr, 0.22, 0.46, 0.56, 0.4, 0.08);
	cairo_stroke(cr);
	cairo_arc(cr, 0.5, 0.63, 0.05, 0, 2 * G_PI);
	cairo_fill(cr);
	cairo_move_to(cr, 0.5, 0.65);
	cairo_line_to(cr, 0.5, 0.74);
	cairo_stroke(cr);
}

static void
logout(cairo_t *cr)
{
	/* door frame open on the right, arrow leaving through it */
	cairo_move_to(cr, 0.56, 0.2);
	cairo_line_to(cr, 0.3, 0.2);
	cairo_arc_negative(cr, 0.3, 0.28, 0.08, -G_PI / 2, G_PI);
	cairo_line_to(cr, 0.22, 0.72);
	cairo_arc_negative(cr, 0.3, 0.72, 0.08, G_PI, G_PI / 2);
	cairo_line_to(cr, 0.56, 0.8);
	cairo_stroke(cr);
	cairo_move_to(cr, 0.44, 0.5);
	cairo_line_to(cr, 0.86, 0.5);
	cairo_stroke(cr);
	cairo_move_to(cr, 0.72, 0.36);
	cairo_line_to(cr, 0.86, 0.5);
	cairo_line_to(cr, 0.72, 0.64);
	cairo_stroke(cr);
}

static void
suspend(cairo_t *cr)
{
	/* crescent: a disc with an offset disc cut out of it */
	cairo_push_group(cr);
	cairo_arc(cr, 0.47, 0.53, 0.32, 0, 2 * G_PI);
	cairo_fill(cr);
	cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
	cairo_arc(cr, 0.64, 0.4, 0.27, 0, 2 * G_PI);
	cairo_fill(cr);
	cairo_pop_group_to_source(cr);
	cairo_paint(cr);
}

static void
hibernate(cairo_t *cr)
{
	int i;

	/* snowflake: three bars with a chevron near each end */
	for (i = 0; i < 3; i++) {
		double a = G_PI / 2 + i * G_PI / 3, c = cos(a), s = sin(a), e;
		int end;

		cairo_move_to(cr, 0.5 - 0.36 * c, 0.5 - 0.36 * s);
		cairo_line_to(cr, 0.5 + 0.36 * c, 0.5 + 0.36 * s);
		for (end = -1; end <= 1; end += 2) {
			e = 0.22 * end;
			cairo_move_to(cr, 0.5 + e * c - 0.09 * s * end + 0.08 * c * end,
				      0.5 + e * s + 0.09 * c * end + 0.08 * s * end);
			cairo_line_to(cr, 0.5 + e * c, 0.5 + e * s);
			cairo_line_to(cr, 0.5 + e * c + 0.09 * s * end + 0.08 * c * end,
				      0.5 + e * s - 0.09 * c * end + 0.08 * s * end);
		}
	}
	cairo_stroke(cr);
}

static void
renew(cairo_t *cr)
{
	/* a tiled layout: master on the left, two stacked on the right */
	rounded(cr, 0.16, 0.2, 0.68, 0.6, 0.08);
	cairo_stroke(cr);
	cairo_move_to(cr, 0.52, 0.2);
	cairo_line_to(cr, 0.52, 0.8);
	cairo_move_to(cr, 0.52, 0.5);
	cairo_line_to(cr, 0.84, 0.5);
	cairo_stroke(cr);
	cairo_arc(cr, 0.34, 0.5, 0.06, 0, 2 * G_PI);
	cairo_fill(cr);
}

void
icon_draw(GtkDrawingArea *area, cairo_t *cr, int w, int h, gpointer data)
{
	int a = GPOINTER_TO_INT(data);
	double s = MIN(w, h);
	GdkRGBA c;

	gtk_widget_get_color(GTK_WIDGET(area), &c);
	gdk_cairo_set_source_rgba(cr, &c);
	cairo_translate(cr, (w - s) / 2.0, (h - s) / 2.0);
	cairo_scale(cr, s, s);
	cairo_set_line_width(cr, STROKE);
	cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
	cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);

	switch (a) {
	case PM_LOCK: lock(cr); break;
	case PM_LOGOUT: logout(cr); break;
	case PM_SUSPEND: suspend(cr); break;
	case PM_HIBERNATE: hibernate(cr); break;
	case PM_REBOOT: reboot(cr); break;
	case PM_POWEROFF: power(cr); break;
	case PM_RENEW: renew(cr); break;
	}
}
