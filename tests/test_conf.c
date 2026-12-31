#include <stdio.h>
#include <string.h>

#include "conf.h"

static int fails;

#define CHECK(c)                                                                     \
	do {                                                                         \
		if (!(c)) {                                                          \
			fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c);       \
			fails++;                                                     \
		}                                                                    \
	} while (0)

int
main(void)
{
	struct pm_conf c;
	char big[CONF_CMD_MAX + 40];

	conf_defaults(&c);
	CHECK(c.layout == PM_LAYOUT_OVERLAY);
	CHECK(c.norder == 5);
	CHECK(c.order[0] == PM_LOCK && c.order[4] == PM_RENEW);
	CHECK(c.select == PM_POWEROFF);
	CHECK(c.grab == 1 && c.countdown == 0);
	CHECK(conf_slot(&c, PM_POWEROFF) == 2);
	CHECK(conf_slot(&c, PM_SUSPEND) == -1);

	/* defaults follow the init system */
	CHECK(!strcmp(conf_command(&c, PM_POWEROFF, 1), "systemctl poweroff -i"));
	CHECK(!strcmp(conf_command(&c, PM_REBOOT, 0), "loginctl reboot -i"));
	CHECK(!strcmp(conf_command(&c, PM_SUSPEND, 1), "systemctl suspend"));
	CHECK(!strcmp(conf_command(&c, PM_RENEW, 1), "pOS-powermenu restart"));
	CHECK(strstr(conf_command(&c, PM_LOCK, 1), "betterlockscreen -l"));
	CHECK(conf_command(&c, PM_NACTIONS, 1) == NULL);

	/* every key, comments, blank lines */
	CHECK(conf_parse(&c, "# comment\n\n"
			     "layout = card   # small box\n"
			     "actions = suspend, lock reboot poweroff\n"
			     "select = reboot\n"
			     "countdown = 10\n"
			     "grab = no\n"
			     "lock_cmd = i3lock -c 000000 # '#' stays in commands\n") == 0);
	CHECK(c.layout == PM_LAYOUT_CARD);
	CHECK(c.norder == 4 && c.order[0] == PM_SUSPEND && c.order[1] == PM_LOCK &&
	      c.order[3] == PM_POWEROFF);
	CHECK(c.select == PM_REBOOT);
	CHECK(c.countdown == 10 && c.grab == 0);
	CHECK(!strcmp(conf_command(&c, PM_LOCK, 1), "i3lock -c 000000 # '#' stays in commands"));
	CHECK(!strcmp(conf_command(&c, PM_LOGOUT, 1), "pkill -TERM -x pdwm; pkill -TERM -x dwm; true"));

	/* an empty command goes back to the default */
	CHECK(conf_parse(&c, "lock_cmd =\n") == 0);
	CHECK(strstr(conf_command(&c, PM_LOCK, 1), "betterlockscreen"));

	/* bad lines are counted and change nothing */
	conf_defaults(&c);
	CHECK(conf_parse(&c, "layout = huge\nactions = lock dance\nactions =\nselect = nope\n"
			     "countdown = -1\ncountdown = 601\ncountdown = 5s\ngrab = maybe\n"
			     "colour = blue\nno equals sign\nfoo_cmd = x\n") == 11);
	CHECK(c.layout == PM_LAYOUT_OVERLAY && c.norder == 5 && c.select == PM_POWEROFF);
	CHECK(c.countdown == 0 && c.grab == 1);

	/* a name given twice counts once */
	CHECK(conf_parse(&c, "actions = lock lock poweroff lock\n") == 0);
	CHECK(c.norder == 2 && c.order[0] == PM_LOCK && c.order[1] == PM_POWEROFF);

	/* a command too long for the buffer, and a line too long to read, are refused */
	memset(big, 'x', sizeof big - 1);
	big[sizeof big - 1] = '\0';
	memcpy(big, "lock_cmd=", 9);
	CHECK(conf_parse(&c, big) == 1);
	CHECK(strstr(conf_command(&c, PM_LOCK, 1), "betterlockscreen"));

	/* lookups */
	CHECK(pm_action_from_id("hibernate") == PM_HIBERNATE);
	CHECK(pm_action_from_id("shutdown") == PM_NACTIONS);
	CHECK(pm_action_from_key('P') == PM_POWEROFF);
	CHECK(pm_action_from_key('w') == PM_RENEW);
	CHECK(pm_action_from_key('x') == PM_NACTIONS);
	CHECK(pm_action(PM_REBOOT)->confirms && pm_action(PM_REBOOT)->destructive);
	CHECK(!pm_action(PM_LOCK)->confirms);
	CHECK(pm_action(-1) == NULL);

	if (fails)
		fprintf(stderr, "test_conf: %d failed\n", fails);
	else
		printf("test_conf: ok\n");
	return fails != 0;
}
