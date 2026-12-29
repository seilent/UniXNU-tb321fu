# SPDX-License-Identifier: GPL-2.0-or-later
arguments=" $(/usr/sbin/sysctl -n kern.bootargs) "
case $arguments in
*" tb321fu-tour=2 "*) ends= ;;
*" tb321fu-tour=3 "*) ends=-r ;;
*" tb321fu-tour=4 "*) ends=-h ;;
*) exit 0 ;;
esac
file=/Users/Shared/tb321fu-kept load=/Users/Shared/tb321fu-load

say() {
    printf 'tb321fu kept: %.200s\n' "$*" >/dev/console
}

note() {
    /usr/sbin/sysctl kern.tb321fu_note="$(printf '%.400s' "kept, $*")" >/dev/null
}

store_notes() {
    note "data $(/bin/df -k /private/var | /usr/bin/awk 'NR == 2 { print $3 " KiB used, " $4 " free" }')"
    note "keybags: $(/bin/ls -lT /private/var/db/keybags 2>&1 | /usr/bin/awk 'NF > 8 { print $NF, $5, $6, $7, $8; next }
        !/^total/' |
        /usr/bin/paste -s -d , -)"
    note "usermanagerd: $(/bin/ps -axo pid=,etime=,comm= | /usr/bin/awk '/usermanagerd$/ { print $1, $2 }' |
        /usr/bin/paste -s -d , -)"
    note "crash reports: $(/usr/bin/find /Library/Logs/DiagnosticReports /Users/*/Library/Logs/DiagnosticReports \
        -name '*.ips' -newermt "$(/bin/date -r "$boot" '+%Y-%m-%d %H:%M:%S')" 2>/dev/null |
        /usr/bin/sed 's|.*/||; s/-20[0-9][0-9]-.*//' | /usr/bin/sort | /usr/bin/uniq -c | /usr/bin/sort -rn |
        /usr/bin/awk '{ $1 = $1; print }' | /usr/bin/paste -s -d , -)"
}

uptime_boot() {
    /usr/bin/osascript -l JavaScript -e 'ObjC.import("Foundation")
        Math.round(Date.now() / 1000 - $.NSProcessInfo.processInfo.systemUptime)'
}

wait_until() {
    until [ "$(($(/bin/date +%s) - boot))" -ge "$1" ]; do
        /bin/sleep 1
    done
}

boot=$(uptime_boot)
case $boot in
'' | *[!0-9]*)
    say 'no uptime'
    exit 1
    ;;
esac
/bin/rm -f "$load"
count=$(($(/usr/bin/grep -c '^boot ' "$file" 2>/dev/null) + 1))
session=$(/usr/sbin/sysctl -n kern.bootsessionuuid)
if ! /usr/bin/grep -qs "^boot [0-9]* $session " "$file"; then
    printf 'boot %d %s %s\n' "$count" "$session" "$(/bin/date '+%Y-%m-%d %H:%M:%S')" >>"$file"
    /bin/sync
fi
/usr/bin/grep '^boot ' "$file" | while IFS= read -r line; do say "$line"; done
say "ticks $(/usr/bin/grep -c '^tick ' "$file"), last $(/usr/bin/grep '^tick ' "$file" | /usr/bin/tail -n 1)"
/bin/ls -l /private/var/vm | while IFS= read -r line; do say "vm $line"; done
/usr/bin/tmutil listlocalsnapshots / 2>&1 | while IFS= read -r line; do say "snapshots $line"; done &
/usr/bin/sfltool dumpbtm 2>&1 | LC_ALL=C /usr/bin/awk '
    /^ *#[0-9]+:/ { if (item ~ /tb321fu/) printf "%s", item; item = "" }
    { item = item $0 "\n" }
    END { if (item ~ /tb321fu/) printf "%s", item }' | /usr/bin/head -n 160 |
    while IFS= read -r line; do say "items $line"; done &
{
    wait_until 180
    store_notes
} &
case $arguments in
*" uefi-watchdog-hang="*)
    wait_until 1200
    say 'load from 1200 s'
    while :; do
        /bin/dd if=/dev/zero of="$load" bs=1048576 count=8192 2>&1 | /usr/bin/tail -n 1 |
            while IFS= read -r line; do say "$line"; done
        /bin/rm -f "$load"
        /bin/sleep 1
    done &
    wait_until 2400
    while :; do
        printf 'tick %d\n' "$(($(/bin/date +%s) - boot))" >>"$file"
        /bin/sleep 5
    done
    ;;
*" tb321fu-heat-test="*)
    wait_until 440
    said=$(/usr/bin/pmset sleepnow 2>&1)
    say "sleepnow rc $?, $said"
    wait_until 500
    say "awake at 500 s, beats $(/usr/sbin/sysctl -n kern.tb321fu_beat)"
    ;;
esac
if [ -n "$ends" ]; then
    wait_until 780
    say "still up at $(($(/bin/date +%s) - boot)) s, shutdown $ends now"
    /sbin/shutdown "$ends" now
else
    wait
fi
