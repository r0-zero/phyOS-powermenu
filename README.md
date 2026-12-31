# phyos-powermenu

The phyOS power menu: lock, log out, sleep, restart, power off and renew pdwm. A small GTK4
box in the middle of the screen, written in C, in the phyOS look (black `#0b0b0b`, blue
`#1e90ff`, red `#ff2d3d`, like phyos-askpass, ardai-popup and physettings). It replaces the
rofi power menu, which showed only icons and needed a dunst notification to say which one
was selected.

![menu](docs/menu.png) ![renew pdwm](docs/renew.png)

- **Box**: `user@host · up …` and the time on top, a row of icon tiles, and under them the
  name of the selected tile with its key. About 330x155 pixels with the five default tiles.
- **Keys**: arrows or Tab move, Enter or Space runs the selected tile, a tile's letter
  (L lock, O log out, S sleep, H hibernate, R restart, P power off, W renew pdwm) or number
  (1-9) runs it at once, Esc or q closes. A click on a tile runs it.
- **Renew pdwm** runs `pOS-powermenu restart`: pdwm reloads in place and the windows stay.
- **Confirmation**: with `POWERMENU_CONFIRM="true"` in `~/.config/phyos/phyos.conf` (the same
  switch the rofi menu and physettings use), restart, power off and log out ask first, in
  the line under the tiles, so the box doesn't change size. Enter, or the same letter again,
  runs it; Esc goes back. With `countdown = N` it runs by itself after N seconds, with a thin
  red line counting down.
- **Toggle**: starting it while it is open closes the open one, so the same key opens and
  closes it.
- **Keyboard**: while it is open it takes the keyboard, so keys can't reach another window.
- **pdwm**: the window is a dialog (`_NET_WM_WINDOW_TYPE_DIALOG`), which pdwm floats and
  centers like phyos-askpass; no pdwm rule is needed. Its WM_CLASS is `phyos-powermenu`, for
  picom rules. With no window manager it centers itself on the pointer's monitor.

![confirm](docs/confirm.png) ![countdown](docs/countdown.png)

## Usage

```
phyos-powermenu [OPTIONS] [ACTION]

  ACTION                  lock, logout, suspend, hibernate, reboot, poweroff, renew:
                          opens on that action's confirmation, or runs it at once
                          when it needs none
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
actions = lock logout poweroff reboot renew # tiles, in order (also suspend, hibernate)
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
