/*
 * What the menu shows and checks besides its own settings. GTK-free.
 */
#ifndef INFO_H
#define INFO_H

#include <stddef.h>

/* "42 min", "3 h 12 min", "2 days 4 h"; seconds < 60 gives "1 min" */
void info_uptime_text(long seconds, char *buf, size_t len);
/* seconds since boot from /proc/uptime, -1 when it can't be read */
long info_uptime(void);

/*
 * Value of KEY in shell text such as phyos.conf: the last "KEY=value", "KEY='value'",
 * "KEY=\"value\"" or "export KEY=value" line wins. Returns 0 and fills buf, -1 when the key
 * is not set.
 */
int info_shell_value(const char *text, const char *key, char *buf, size_t len);
/* POWERMENU_CONFIRM from ~/.config/phyos/phyos.conf: 1 for "true", 0 otherwise or unset */
int info_confirm_from_phyos_conf(void);

/* 1 when /sbin/init is systemd (systemctl), 0 for anything else (loginctl) */
int info_is_systemd(const char *init_path);

#endif
