#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "info.h"

void
info_uptime_text(long s, char *buf, size_t len)
{
	long d, h, m;

	if (s < 60)
		s = 60;
	d = s / 86400;
	h = s % 86400 / 3600;
	m = s % 3600 / 60;
	if (d > 0 && h > 0)
		snprintf(buf, len, "%ld %s %ld h", d, d == 1 ? "day" : "days", h);
	else if (d > 0)
		snprintf(buf, len, "%ld %s", d, d == 1 ? "day" : "days");
	else if (h > 0 && m > 0)
		snprintf(buf, len, "%ld h %ld min", h, m);
	else if (h > 0)
		snprintf(buf, len, "%ld h", h);
	else
		snprintf(buf, len, "%ld min", m);
}

long
info_uptime(void)
{
	FILE *f = fopen("/proc/uptime", "r");
	double up;
	int ok;

	if (!f)
		return -1;
	ok = fscanf(f, "%lf", &up) == 1;
	fclose(f);
	return ok ? (long)up : -1;
}

int
info_shell_value(const char *text, const char *key, char *buf, size_t len)
{
	size_t klen = strlen(key), n;
	const char *p = text, *nl, *s, *e;
	int found = -1;
	char q;

	while (p && *p) {
		nl = strchr(p, '\n');
		e = nl ? nl : p + strlen(p);
		s = p;
		while (s < e && isspace((unsigned char)*s))
			s++;
		if ((size_t)(e - s) > 7 && !strncmp(s, "export", 6) &&
		    isspace((unsigned char)s[6])) {
			s += 7;
			while (s < e && isspace((unsigned char)*s))
				s++;
		}
		if ((size_t)(e - s) > klen && !strncmp(s, key, klen) && s[klen] == '=') {
			s += klen + 1;
			q = (*s == '"' || *s == '\'') ? *s : 0;
			if (q) {
				const char *c = memchr(s + 1, q, (size_t)(e - s - 1));

				s++;
				n = c ? (size_t)(c - s) : (size_t)(e - s);
			} else {
				const char *c = s;

				while (c < e && !isspace((unsigned char)*c) && *c != '#' && *c != ';')
					c++;
				n = (size_t)(c - s);
			}
			if (n >= len)
				n = len - 1;
			memcpy(buf, s, n);
			buf[n] = '\0';
			found = 0;
		}
		p = nl ? nl + 1 : NULL;
	}
	return found;
}

int
info_confirm_from_phyos_conf(void)
{
	const char *home = getenv("HOME");
	char path[4096], text[16384], val[32];
	size_t n;
	FILE *f;

	if (!home || !*home)
		return 0;
	snprintf(path, sizeof path, "%s/.config/phyos/phyos.conf", home);
	if (!(f = fopen(path, "r")))
		return 0;
	n = fread(text, 1, sizeof text - 1, f);
	fclose(f);
	text[n] = '\0';
	if (info_shell_value(text, "POWERMENU_CONFIRM", val, sizeof val) < 0)
		return 0;
	return !strcmp(val, "true");
}

int
info_is_systemd(const char *init_path)
{
	char buf[PATH_MAX];

	if (!realpath(init_path ? init_path : "/sbin/init", buf))
		return access("/run/systemd/system", F_OK) == 0;
	return strstr(buf, "systemd") != NULL;
}
