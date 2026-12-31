#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "conf.h"

#define LINE_MAX_LEN (CONF_CMD_MAX + 64)

static const struct pm_action_info actions[PM_NACTIONS] = {
	[PM_LOCK] = { "lock", "Lock", 'l', 0, 0, NULL, NULL, NULL },
	[PM_LOGOUT] = { "logout", "Log out", 'o', 0, 1, "Log out?", "Log out",
			"pdwm closes and every open app quits." },
	[PM_SUSPEND] = { "suspend", "Sleep", 's', 0, 0, NULL, NULL, NULL },
	[PM_HIBERNATE] = { "hibernate", "Hibernate", 'h', 0, 0, NULL, NULL, NULL },
	[PM_REBOOT] = { "reboot", "Restart", 'r', 1, 1, "Restart the computer?", "Restart",
			"Unsaved work in open apps will be lost." },
	[PM_POWEROFF] = { "poweroff", "Power off", 'p', 1, 1, "Power off the computer?",
			  "Power off", "Unsaved work in open apps will be lost." },
	[PM_RENEW] = { "renew", "Reload pdwm", 'w', 0, 0, NULL, NULL, NULL },
};

const struct pm_action_info *
pm_action(int a)
{
	return (a >= 0 && a < PM_NACTIONS) ? &actions[a] : NULL;
}

int
pm_action_from_id(const char *id)
{
	int a;

	for (a = 0; a < PM_NACTIONS; a++)
		if (!strcmp(actions[a].id, id))
			return a;
	return PM_NACTIONS;
}

int
pm_action_from_key(char key)
{
	int a;

	key = (char)tolower((unsigned char)key);
	for (a = 0; a < PM_NACTIONS; a++)
		if (actions[a].key == key)
			return a;
	return PM_NACTIONS;
}

void
conf_defaults(struct pm_conf *c)
{
	static const int order[] = { PM_LOCK, PM_LOGOUT, PM_POWEROFF, PM_REBOOT, PM_RENEW };
	size_t i;

	memset(c, 0, sizeof *c);
	c->layout = PM_LAYOUT_OVERLAY;
	for (i = 0; i < sizeof order / sizeof order[0]; i++)
		c->order[i] = order[i];
	c->norder = (int)i;
	c->select = PM_POWEROFF;
	c->countdown = 0;
	c->grab = 1;
}

int
conf_slot(const struct pm_conf *c, int a)
{
	int i;

	for (i = 0; i < c->norder; i++)
		if (c->order[i] == a)
			return i;
	return -1;
}

static char *
trim(char *s)
{
	char *e;

	while (isspace((unsigned char)*s))
		s++;
	e = s + strlen(s);
	while (e > s && isspace((unsigned char)e[-1]))
		*--e = '\0';
	return s;
}

static int
parse_bool(const char *v, int *out)
{
	if (!strcasecmp(v, "yes") || !strcasecmp(v, "true") || !strcmp(v, "1") ||
	    !strcasecmp(v, "on")) {
		*out = 1;
		return 0;
	}
	if (!strcasecmp(v, "no") || !strcasecmp(v, "false") || !strcmp(v, "0") ||
	    !strcasecmp(v, "off")) {
		*out = 0;
		return 0;
	}
	return -1;
}

static int
parse_int(const char *v, int max, int *out)
{
	char *end;
	long n;

	if (!*v)
		return -1;
	n = strtol(v, &end, 10);
	if (*end || n < 0 || n > max)
		return -1;
	*out = (int)n;
	return 0;
}

/* "lock logout, poweroff": space or comma separated, unknown names make the line bad,
 * a name given twice counts once */
static int
parse_actions(char *v, struct pm_conf *c)
{
	int order[PM_NACTIONS], n = 0, a, i, dup;
	char *tok, *save = NULL;

	for (tok = strtok_r(v, " \t,", &save); tok; tok = strtok_r(NULL, " \t,", &save)) {
		a = pm_action_from_id(tok);
		if (a == PM_NACTIONS)
			return -1;
		for (dup = 0, i = 0; i < n; i++)
			dup |= order[i] == a;
		if (!dup)
			order[n++] = a;
	}
	if (n == 0)
		return -1;
	memcpy(c->order, order, sizeof order);
	c->norder = n;
	return 0;
}

static int
apply_line(struct pm_conf *c, char *line)
{
	char *eq, *key, *val, *p;
	size_t klen;
	int a;

	line = trim(line);
	if (!*line || *line == '#')
		return 0;
	if (!(eq = strchr(line, '=')))
		return -1;
	*eq = '\0';
	key = trim(line);
	val = trim(eq + 1);

	klen = strlen(key);
	if (klen > 4 && !strcmp(key + klen - 4, "_cmd")) {
		key[klen - 4] = '\0';
		a = pm_action_from_id(key);
		if (a == PM_NACTIONS || strlen(val) >= CONF_CMD_MAX)
			return -1;
		/* a command keeps its '#' characters; only an empty one means the default */
		strcpy(c->cmd[a], val);
		return 0;
	}

	/* other values may carry a trailing comment */
	if ((p = strchr(val, '#'))) {
		*p = '\0';
		val = trim(val);
	}
	if (!strcmp(key, "layout")) {
		if (!strcmp(val, "overlay"))
			c->layout = PM_LAYOUT_OVERLAY;
		else if (!strcmp(val, "card"))
			c->layout = PM_LAYOUT_CARD;
		else
			return -1;
		return 0;
	}
	if (!strcmp(key, "actions"))
		return parse_actions(val, c);
	if (!strcmp(key, "select")) {
		a = pm_action_from_id(val);
		if (a == PM_NACTIONS)
			return -1;
		c->select = a;
		return 0;
	}
	if (!strcmp(key, "countdown"))
		return parse_int(val, CONF_COUNTDOWN_MAX, &c->countdown);
	if (!strcmp(key, "grab"))
		return parse_bool(val, &c->grab);
	return -1;
}

int
conf_parse(struct pm_conf *c, const char *text)
{
	char line[LINE_MAX_LEN];
	const char *p = text, *nl;
	size_t len;
	int bad = 0;

	while (p && *p) {
		nl = strchr(p, '\n');
		len = nl ? (size_t)(nl - p) : strlen(p);
		if (len >= sizeof line) {
			bad++;
		} else {
			memcpy(line, p, len);
			line[len] = '\0';
			if (apply_line(c, line) < 0)
				bad++;
		}
		p = nl ? nl + 1 : NULL;
	}
	return bad;
}

void
conf_load(struct pm_conf *c, char *path, size_t pathlen)
{
	const char *xdg = getenv("XDG_CONFIG_HOME"), *home = getenv("HOME");
	char file[4096], text[16384];
	size_t n;
	FILE *f;

	conf_defaults(c);
	if (xdg && *xdg)
		snprintf(file, sizeof file, "%s/phyos/powermenu/powermenu.conf", xdg);
	else if (home && *home)
		snprintf(file, sizeof file, "%s/.config/phyos/powermenu/powermenu.conf", home);
	else
		file[0] = '\0';
	if (path && pathlen)
		snprintf(path, pathlen, "%s", file);
	if (!file[0] || !(f = fopen(file, "r")))
		return;
	n = fread(text, 1, sizeof text - 1, f);
	fclose(f);
	text[n] = '\0';
	if (conf_parse(c, text) > 0)
		fprintf(stderr, "phyos-powermenu: ignored unknown or bad lines in %s\n", file);
}

const char *
conf_command(const struct pm_conf *c, int a, int systemd)
{
	const char *ctl = systemd ? "systemctl" : "loginctl";
	static char buf[128];

	if (a < 0 || a >= PM_NACTIONS)
		return NULL;
	if (c->cmd[a][0])
		return c->cmd[a];
	switch (a) {
	case PM_LOCK:
		return "if pacman -Qq lightdm >/dev/null 2>&1; then dm-tool lock; "
		       "else betterlockscreen -l; fi";
	case PM_LOGOUT:
		return "pkill -TERM -x pdwm; pkill -TERM -x dwm; true";
	case PM_SUSPEND:
		snprintf(buf, sizeof buf, "%s suspend", ctl);
		return buf;
	case PM_HIBERNATE:
		snprintf(buf, sizeof buf, "%s hibernate", ctl);
		return buf;
	case PM_REBOOT:
		snprintf(buf, sizeof buf, "%s reboot -i", ctl);
		return buf;
	case PM_POWEROFF:
		snprintf(buf, sizeof buf, "%s poweroff -i", ctl);
		return buf;
	case PM_RENEW:
		return "pOS-powermenu restart";
	}
	return NULL;
}
