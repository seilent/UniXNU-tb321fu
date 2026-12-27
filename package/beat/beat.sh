# SPDX-License-Identifier: GPL-2.0-or-later
case " $(/usr/sbin/sysctl -n kern.bootargs) " in
*" uefi-watchdog=1 "*) ;;
*) exit 0 ;;
esac

last=
while :; do
    now=$(/usr/bin/pgrep -o -x WindowServer)
    value=2
    if [ -n "$now" ] && [ "$now" = "$last" ]; then
        value=1
    fi
    last=$now
    /usr/sbin/sysctl kern.tb321fu_beat="$value" >/dev/null 2>&1
    /bin/sleep 60
done
