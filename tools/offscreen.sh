#!/bin/sh
# Runs a windowed X11 program on a compositor of its own, so a GPU test opens nothing on the desktop: offscreen.sh <command> ...
# It goes through Xwayland because a native Wayland window here stops being presented once a slow load has blocked it.
exec dbus-run-session -- mutter --headless --virtual-monitor 1280x720 --wayland-display "offscreen-$$" -- env -u WAYLAND_DISPLAY "$@"
