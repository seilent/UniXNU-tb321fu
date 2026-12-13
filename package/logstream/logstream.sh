# SPDX-License-Identifier: GPL-2.0-or-later
case " $(/usr/sbin/sysctl -n kern.bootargs) " in
*" tb321fu-logstream=1 "*) ;;
*) exit 0 ;;
esac
exec /usr/bin/log stream --style compact \
    --predicate 'process IN {"WindowServer", "loginwindow", "clocksyncd", "configd", "Language Chooser", "MenuBarAgent", "spindump"}' \
    >/dev/console 2>&1
