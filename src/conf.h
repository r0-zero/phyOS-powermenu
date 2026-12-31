/*
 * Settings and actions of phyos-powermenu. GTK-free, so tests run without a display.
 *
 * File: $XDG_CONFIG_HOME/phyos/powermenu/powermenu.conf (default ~/.config). Optional; a
 * missing key keeps its default. "key = value" lines, '#' starts a comment.
 *
 *   layout = overlay              overlay (dims the whole screen) | card (small centered box)
 *   actions = lock logout poweroff reboot renew
 *                                 which tiles to show, in this order
 *   select = poweroff             tile selected when the menu opens
 *   countdown = 0                 seconds the confirm screen waits before it runs the action
 *                                 by itself, 0 = wait for Enter
 *   grab = yes                    take the keyboard while the menu is open
 *   lock_cmd = ...                shell command of an action (lock, logout, suspend,
 *   logout_cmd = ...              hibernate, reboot, poweroff, renew), run with /bin/sh -c
 *
 * Whether reboot, power off and log out ask first is POWERMENU_CONFIRM in
 * ~/.config/phyos/phyos.conf, the same switch the rofi menu uses (see info.h).
 */
#ifndef CONF_H
#define CONF_H

#include <stddef.h>

#define CONF_CMD_MAX 512
#define CONF_COUNTDOWN_MAX 600

enum pm_action {
	PM_LOCK,
	PM_LOGOUT,
	PM_SUSPEND,
	PM_HIBERNATE,
	PM_REBOOT,
	PM_POWEROFF,
	PM_RENEW,
	PM_NACTIONS
};

enum pm_layout {
	PM_LAYOUT_OVERLAY,
	PM_LAYOUT_CARD,
};

struct pm_action_info {
	const char *id;		/* name in the config file and on the command line */
	const char *label;	/* tile text */
	char key;		/* shortcut letter, lower case */
	int destructive;	/* drawn in red when selected */
	int confirms;		/* asks first when confirmation is on */
	const char *question;	/* confirm screen title */
	const char *verb;	/* confirm button text */
	const char *warning;	/* confirm screen subtitle */
};

struct pm_conf {
	enum pm_layout layout;
	int order[PM_NACTIONS];	/* actions shown, in order */
	int norder;
	int select;		/* enum pm_action */
	int countdown;
	int grab;
	char cmd[PM_NACTIONS][CONF_CMD_MAX];	/* "" = built-in default */
};

const struct pm_action_info *pm_action(int a);
/* PM_NACTIONS when the name is unknown */
int pm_action_from_id(const char *id);
int pm_action_from_key(char key);

void conf_defaults(struct pm_conf *c);
/* applies the lines of text to c; returns the number of lines that could not be used */
int conf_parse(struct pm_conf *c, const char *text);
/* defaults, then the config file if there is one; path gets the file name (may be NULL) */
void conf_load(struct pm_conf *c, char *path, size_t pathlen);
/* index of a in c->order, or -1 */
int conf_slot(const struct pm_conf *c, int a);

/* the command an action runs: the configured one or the built-in default.
 * systemd selects systemctl over loginctl for the power actions. */
const char *conf_command(const struct pm_conf *c, int a, int systemd);

#endif
