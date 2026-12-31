#!/bin/sh
# Drives phyos-powermenu in a virtual X display (with xcompmgr when it is installed, so the
# rounded corners are transparent like under picom). Every run uses --dry-run, so the chosen action's
# command is printed instead of run. Screenshots go to tests/out/.
# usage: tests/xvfb.sh ./phyos-powermenu
set -u

bin=$(realpath "${1:-./phyos-powermenu}")
here=$(dirname "$(realpath "$0")")
out="$here/out"
disp=:${POWERMENU_TEST_DISPLAY:-88}
tmp=$(mktemp -d)
fails=0

mkdir -p "$out" "$tmp/home/.config/phyos" "$tmp/run"
chmod 700 "$tmp/run"
Xvfb "$disp" -screen 0 1600x900x24 >/dev/null 2>&1 &
xpid=$!
cpid=""
trap 'kill $xpid $cpid 2>/dev/null; rm -rf "$tmp"' EXIT
export DISPLAY=$disp HOME=$tmp/home XDG_CONFIG_HOME=$tmp/home/.config XDG_RUNTIME_DIR=$tmp/run \
	GDK_BACKEND=x11 NO_AT_BRIDGE=1
sleep 1
# a wallpaper-like background behind the box in the screenshots
if command -v convert >/dev/null && command -v hsetroot >/dev/null; then
	convert -size 1600x900 radial-gradient:'#1e5a9a-#0b0f1a' "$tmp/bg.png" 2>/dev/null &&
		hsetroot -fill "$tmp/bg.png" >/dev/null 2>&1
fi
if command -v xcompmgr >/dev/null; then
	xcompmgr >/dev/null 2>&1 &
	cpid=$!
	sleep 0.5
fi

conf="$tmp/home/.config/phyos/powermenu/powermenu.conf"
phyconf="$tmp/home/.config/phyos/phyos.conf"
mkdir -p "$(dirname "$conf")"

fail() { echo "FAIL: $*"; fails=$((fails + 1)); }
pass() { echo "ok: $*"; }

# start NAME ARGS... : runs the menu in the background and waits for its window
start() {
	name=$1; shift
	"$bin" --dry-run "$@" >"$out/$name.stdout" 2>"$out/$name.stderr" &
	mpid=$!
	win=""
	for _ in $(seq 50); do
		win=$(xdotool search --name '^phyOS power menu$' 2>/dev/null | head -1)
		[ -n "$win" ] && break
		sleep 0.1
	done
	[ -n "$win" ] || fail "$name: no window"
	sleep 0.7
}

finish() {
	wait "$mpid"
	status=$?
	got=$(cut -f1 "$out/$name.stdout")
}

shot() {
	eval "$(xdotool getwindowgeometry --shell "$win")"
	import -window root -crop "$((WIDTH + 120))x$((HEIGHT + 120))+$((X - 60))+$((Y - 60))" \
		"$out/$1.png" 2>/dev/null
}

expect() { # expect WHAT STATUS ACTION
	if [ "$status" = "$2" ] && [ "$got" = "$3" ]; then
		pass "$1"
	else
		fail "$1: status $status, action '$got'"
	fi
}

# park the pointer in a corner: it must not pick a tile unless it moves
xdotool mousemove 5 5

# 1. a small dialog in the middle; Enter runs the default tile (power off)
start menu
xprop -id "$win" WM_CLASS | grep -q '"phyos-powermenu"' && pass "WM_CLASS phyos-powermenu" ||
	fail "WM_CLASS: $(xprop -id "$win" WM_CLASS)"
xprop -id "$win" _NET_WM_WINDOW_TYPE | grep -q _NET_WM_WINDOW_TYPE_DIALOG &&
	pass "window is a dialog" || fail "window type"
eval "$(xdotool getwindowgeometry --shell "$win")"
cx=$((X + WIDTH / 2)); cy=$((Y + HEIGHT / 2))
[ $((cx - 800)) -le 2 ] && [ $((800 - cx)) -le 2 ] && [ $((cy - 450)) -le 2 ] &&
	[ $((450 - cy)) -le 2 ] && pass "centered" || fail "not centered: $cx,$cy"
[ "$WIDTH" -le 420 ] && [ "$HEIGHT" -le 200 ] && pass "small: ${WIDTH}x$HEIGHT" ||
	fail "too big: ${WIDTH}x$HEIGHT"
tile_x=$((X + 43)); tile_y=$((Y + 66))	# middle of the first tile
shot menu
xdotool key Return
finish
expect "Enter runs the selected tile (power off)" 0 poweroff
grep -q 'poweroff -i' "$out/menu.stdout" && pass "power off command" ||
	fail "command: $(cat "$out/menu.stdout")"

# 2. arrows move the selection, and wrap
start arrows
xdotool key Right
sleep 0.2
xdotool key Return
finish
expect "Right then Enter runs Restart" 0 reboot
start wrap
xdotool key Left Left Left
sleep 0.3
shot renew
xdotool key Return
finish
expect "Left wraps to the last tile (Renew pdwm)" 0 renew
start renew-key
xdotool key w
finish
expect "W runs Renew pdwm" 0 renew
grep -q 'pOS-powermenu restart' "$out/renew-key.stdout" && pass "renew runs pOS-powermenu restart" ||
	fail "renew command: $(cat "$out/renew-key.stdout")"

# 3. a letter or a number runs its tile at once
start letter
xdotool key l
finish
expect "L runs Lock" 0 lock
start number
xdotool key 2
finish
expect "2 runs the second tile (Log out)" 0 logout

# 4. Esc, q and SIGTERM close it without running anything
for how in Escape q; do
	start "close-$how"
	xdotool key "$how"
	finish
	expect "$how closes" 1 ""
done
start close-term
kill -TERM "$mpid"
finish
expect "SIGTERM closes" 1 ""

# 5. a click on a tile runs it (Lock is the first tile)
start click
xdotool mousemove "$tile_x" "$tile_y"
sleep 0.2
xdotool mousemove "$((tile_x + 2))" "$((tile_y + 2))"
sleep 0.3
shot hover
xdotool click 1
finish
expect "click on Lock runs it" 0 lock
xdotool mousemove 5 5

# 6. confirmation from phyos.conf: P opens it, Esc goes back, P and Enter run it
printf 'POWERMENU_TYPE="type-2"\nPOWERMENU_CONFIRM="true"\n' >"$phyconf"
start confirm
xdotool key p
sleep 0.4
shot confirm
xdotool key Escape
sleep 0.3
xdotool search --name '^phyOS power menu$' >/dev/null && [ ! -s "$out/confirm.stdout" ] &&
	pass "Esc on the confirmation goes back" || fail "Esc on the confirmation closed the menu"
xdotool key p
sleep 0.3
xdotool key Return
finish
expect "P, Enter on the confirmation runs it" 0 poweroff
start twice
xdotool key r
sleep 0.3
xdotool key r
finish
expect "R twice runs Restart" 0 reboot
start noask
xdotool key l
finish
expect "Lock never asks" 0 lock
start flag
xdotool key Escape
finish
"$bin" --dry-run --no-confirm reboot >"$out/flag.stdout" 2>&1
[ "$(cut -f1 "$out/flag.stdout")" = reboot ] && pass "--no-confirm ACTION runs without a window" ||
	fail "--no-confirm reboot: $(cat "$out/flag.stdout")"

# 7. countdown: the confirmation runs the action by itself
printf 'countdown = 2\n' >"$conf"
t0=$(date +%s)
start countdown
xdotool key p
sleep 0.6
shot countdown
finish
t=$(($(date +%s) - t0))
[ "$status" = 0 ] && [ "$got" = poweroff ] && [ "$t" -le 6 ] &&
	pass "countdown runs power off after ${t}s" || fail "countdown: status $status '$got' ${t}s"
rm -f "$phyconf"

# 8. tiles and the first selection from the config; the box stays centered
printf 'actions = lock suspend reboot poweroff renew\nselect = lock\n' >"$conf"
start tiles
eval "$(xdotool getwindowgeometry --shell "$win")"
cx=$((X + WIDTH / 2))
[ $((cx - 800)) -le 2 ] && [ $((800 - cx)) -le 2 ] && pass "six-tile box centered" ||
	fail "six-tile box not centered: $cx"
shot sleep-tile
xdotool key Right
xdotool key Return
finish
expect "config: Right from Lock is Sleep" 0 suspend
start tiles-confirm --confirm
xdotool key p
sleep 0.4
shot confirm-sleep-tile
eval "$(xdotool getwindowgeometry --shell "$win")"
[ $((X + WIDTH / 2 - 800)) -le 2 ] && [ $((800 - X - WIDTH / 2)) -le 2 ] &&
	pass "confirmation keeps the box in place" || fail "box moved on confirmation"
xdotool key Return
finish
expect "confirmation with the config's tiles" 0 poweroff
rm -f "$conf"

# 9. an ACTION on the command line opens on its confirmation
start direct --confirm poweroff
sleep 0.2
shot direct
xdotool key Return
finish
expect "poweroff ACTION opens its confirmation" 0 poweroff

# 10. a second start closes the open menu (the same key opens and closes it)
start toggle
"$bin" --dry-run >"$out/toggle2.stdout" 2>&1
s2=$?
finish
[ "$s2" = 1 ] && [ "$status" = 1 ] && [ -z "$got" ] && pass "second start closes the menu" ||
	fail "toggle: second $s2, first $status '$got'"

# 11. the keyboard is grabbed: keys reach the menu, not other windows
start grab
grep -q "could not take the keyboard" "$out/grab.stderr" && fail "grab failed" ||
	pass "keyboard grabbed"
xdotool key Escape
finish

echo
[ "$fails" = 0 ] && echo "all X tests passed" || echo "$fails X test(s) failed"
exit "$fails"
