# phyos-powermenu

The phyOS power menu: lock, log out, sleep, restart, power off and reload pdwm. A GTK4 window
written in C, in the phyOS look (black `#0b0b0b`, blue `#1e90ff`, red `#ff2d3d`, like
phyos-askpass, ardai-popup and physettings). It replaces the rofi power menu, which showed
only icons and needed a dunst notification to say which one was selected.

![overlay](docs/overlay.png)

- **Tiles** with an icon, a name and their letter. The selected one is outlined in blue,
  restart and power off in red.
- **Keys**: arrows or Tab move, Enter or Space runs the selected tile, a tile's letter
  (L, O, S, H, R, P, W) or number (1-9) runs it at once, Esc or q closes. A click on a tile
  runs it; a click outside the tiles closes the menu.
- **Confirmation**: with `POWERMENU_CONFIRM="true"` in `~/.config/phyos/phyos.conf` (the same
  switch the rofi menu and physettings use), restart, power off and log out ask first. Enter,
  or the same letter again, runs it; Esc goes back to the tiles. With `countdown = N` it runs
  by itself after N seconds.
- **Toggle**: starting it while it is open closes the open one, so the same key opens and
  closes it.
- **Keyboard**: while it is open it takes the keyboard, so keys can't reach another window.
- **Header**: the time, the date, `user@host` and the uptime.

![confirm](docs/confirm.png)

Two layouts:

- `overlay` (default): a fullscreen window over the monitor under the pointer that dims it.
  It is translucent with a compositor (picom). Its WM_CLASS is `phyos-powermenu`, so picom
  rules (blur, shadow, animations) can match it with `class_g = 'phyos-powermenu'`.
- `card`: a small box. The window is a dialog (`_NET_WM_WINDOW_TYPE_DIALOG`), which pdwm
  floats and centers like phyos-askpass; no pdwm rule is needed.

![card](docs/card.png) ![card confirm](docs/card-confirm.png)

## Usage

```
phyos-powermenu [OPTIONS] [ACTION]

  ACTION                  lock, logout, suspend, hibernate, reboot, poweroff, renew:
                          opens on that action's confirmation, or runs it at once
                          when it needs none
  --layout=overlay|card
  --confirm, --no-confirm override POWERMENU_CONFIRM
  --countdown=SECONDS
  --dry-run               print "ID<TAB>COMMAND" instead of running the command
  --commands              list every action with its command
```

Exit status 0 when an action ran, 1 when the menu was closed.

The menu closes and lets go of the keyboard before the command starts, so a lock screen can
take the keyboard. Commands run with `/bin/sh -c` in their own session.

In phyOS, `pOS-powermenu` (the script pdwm's power key runs) starts this menu when
`POWERMENU_ENGINE` in `phyos.conf` is `gtk`, or is unset and this menu is installed;
`POWERMENU_ENGINE="rofi"` keeps the rofi menu. physettings' Appearance page sets it.

## Settings

`~/.config/phyos/powermenu/powermenu.conf` (or `$XDG_CONFIG_HOME/phyos/powermenu/...`),
optional. All keys are in [powermenu.conf.example](powermenu.conf.example), which is installed
as `/usr/share/doc/phyos-powermenu/powermenu.conf.example`.

```
layout = overlay                            # or card
actions = lock logout poweroff reboot renew # tiles, in order
select = poweroff                           # selected when it opens
countdown = 0                               # 0 = wait for Enter
grab = yes
lock_cmd = betterlockscreen -l              # any action's command, <action>_cmd
```

The built-in commands are the ones the rofi menu ran:

| action | command |
| --- | --- |
| lock | `dm-tool lock` with lightdm, otherwise `betterlockscreen -l` |
| logout | SIGTERM to pdwm (or dwm) |
| suspend, hibernate, reboot, poweroff | `systemctl` (or `loginctl` without systemd); reboot and power off with `-i` |
| renew | `pOS-powermenu restart`: pdwm reloads in place, windows stay |

## Build

Needs `gtk4` and `libx11`.

```
make
make test       # GTK-free tests
make test-x     # drives the real window under Xvfb (needs xorg-server-xvfb, xdotool,
                # xorg-xprop, imagemagick; xcompmgr and hsetroot for nicer screenshots)
sudo make install   # /usr/bin/phyos-powermenu
```
