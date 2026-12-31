#include <stdio.h>
#include <string.h>

#include "info.h"

static int fails;

#define CHECK(c)                                                                     \
	do {                                                                         \
		if (!(c)) {                                                          \
			fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c);       \
			fails++;                                                     \
		}                                                                    \
	} while (0)

static const char *
up(long s)
{
	static char buf[64];

	info_uptime_text(s, buf, sizeof buf);
	return buf;
}

int
main(void)
{
	char v[64];

	CHECK(!strcmp(up(0), "1 min"));
	CHECK(!strcmp(up(59), "1 min"));
	CHECK(!strcmp(up(42 * 60 + 5), "42 min"));
	CHECK(!strcmp(up(3600), "1 h"));
	CHECK(!strcmp(up(3 * 3600 + 12 * 60), "3 h 12 min"));
	CHECK(!strcmp(up(86400), "1 day"));
	CHECK(!strcmp(up(86400 + 4 * 3600 + 59), "1 day 4 h"));
	CHECK(!strcmp(up(9 * 86400 + 600), "9 days"));

	/* phyos.conf is shell: quotes, export, comments, the last line wins */
	CHECK(info_shell_value("POWERMENU_CONFIRM=\"true\"\n", "POWERMENU_CONFIRM", v, sizeof v) == 0 &&
	      !strcmp(v, "true"));
	CHECK(info_shell_value("POWERMENU_CONFIRM='false'", "POWERMENU_CONFIRM", v, sizeof v) == 0 &&
	      !strcmp(v, "false"));
	CHECK(info_shell_value("  export POWERMENU_CONFIRM=true # ask\n", "POWERMENU_CONFIRM", v,
			       sizeof v) == 0 && !strcmp(v, "true"));
	CHECK(info_shell_value("POWERMENU_CONFIRM=true\nPOWERMENU_CONFIRM=false\n",
			       "POWERMENU_CONFIRM", v, sizeof v) == 0 && !strcmp(v, "false"));
	CHECK(info_shell_value("POWERMENU_CONFIRM_X=true\nXPOWERMENU_CONFIRM=true\n",
			       "POWERMENU_CONFIRM", v, sizeof v) == -1);
	CHECK(info_shell_value("# POWERMENU_CONFIRM=true\n", "POWERMENU_CONFIRM", v, sizeof v) == -1);
	CHECK(info_shell_value("POWERMENU_ENGINE=gtk", "POWERMENU_ENGINE", v, sizeof v) == 0 &&
	      !strcmp(v, "gtk"));
	CHECK(info_shell_value("K=\"a long value\"", "K", v, 4) == 0 && !strcmp(v, "a l"));

	CHECK(info_is_systemd("/nonexistent/init") == info_is_systemd("/also/missing"));

	if (fails)
		fprintf(stderr, "test_info: %d failed\n", fails);
	else
		printf("test_info: ok\n");
	return fails != 0;
}
