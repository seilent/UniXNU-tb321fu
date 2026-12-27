# SPDX-License-Identifier: GPL-2.0-or-later
case " $(/usr/sbin/sysctl -n kern.bootargs) " in
*" tb321fu-logstream=1 "*) ;;
*) exit 0 ;;
esac

login_log() {
    file=/private/var/ngpu/logstream/login.log
    launched=$(LC_ALL=C /bin/ps -o lstart= -p "$(/usr/bin/pgrep -o -x loginwindow)" 2>/dev/null)
    from=$(LC_ALL=C /bin/date -j -v-2S -f '%a %b %e %T %Y' "$launched" '+%Y-%m-%d %H:%M:%S' 2>/dev/null)
    [ -n "$from" ] || from=$(/bin/date -r "$boot" '+%Y-%m-%d %H:%M:%S')
    /bin/rm -f "$file"
    (umask 077 && exec /usr/bin/log show --start "$from" --style compact --predicate \
        'process IN {"loginwindow", "opendirectoryd", "authd", "securityd", "keybagd", "SecurityAgent"}' \
        >"$file" 2>&1) &
    show=$!
    ran=0
    while [ "$ran" -lt 90 ] && kill -0 "$show" 2>/dev/null; do
        /bin/sleep 1
        ran=$((ran + 1))
    done
    waited=$((waited + ran))
    if [ "$ran" -ge 90 ]; then
        kill "$show" 2>/dev/null
        /bin/sleep 2
        kill -9 "$show" 2>/dev/null
    fi
    wait "$show" 2>/dev/null
    printf 'tb321fu login log: rc %d, from %s, stream from %s\n' "$?" "$from" "$stream"
    /usr/bin/awk -v attached="$attached" '
        BEGIN {
            count = split("loginwindow opendirectoryd SecurityAgent authd securityd keybagd", names, " ")
            split("120 120 40 40 40 40", shares, " ")
            for (n = 1; n <= count; n++) share[names[n]] = shares[n]
        }
        !/^[0-9]/ { if (other++ < 3) print "tb321fu login log: " substr($0, 1, 200); next }
        {
            name = $4
            sub(/\[.*/, "", name)
            had[name]++
            streamed = name == "loginwindow" || name == "SecurityAgent"
            if (streamed && $1 " " substr($2, 1, 8) >= attached) next
            if (kept[name] < share[name]) line[name, ++kept[name]] = substr($0, 1, 240)
        }
        END {
            for (n = 1; n <= count; n++) {
                name = names[n]
                printf "tb321fu login log: %s, lines %d, printed %d\n", name, had[name], kept[name]
                for (at = 1; at <= kept[name]; at++) print line[name, at]
            }
        }' "$file"
}

user_file() {
    for file in /Users/*/Library/Logs/"$1"; do
        if [ -f "$file" ] && [ ! -L "$file" ] && [ "$(/usr/bin/stat -f %u "$file")" = 501 ]; then
            size=$(/usr/bin/stat -f %z "$file")
            text=$(/usr/bin/head -c "$2" "$file" | LC_ALL=C /usr/bin/tr -cd '\12\40-\176')
            word=${text%%[[:space:]]*}
            if [ "$word" = "$session" ]; then
                text=${text#"$word"}
                return 0
            fi
        fi
    done
    return 1
}

scale_result() {
    until user_file tb321fu-scale.log 512; do
        if [ "$waited" -ge 240 ]; then
            printf 'tb321fu scale: no result\n'
            return
        fi
        /bin/sleep 2
        waited=$((waited + 2))
    done
    text=${text%%"$newline"*}
    printf 'tb321fu scale: %.200s\n' "${text# }"
}

listed_modes() {
    if ! user_file tb321fu-modes.log 8192; then
        printf 'tb321fu modes: no list\n'
        return
    fi
    printf '%s\n' "$text" | LC_ALL=C /usr/bin/awk '
        NF { if (++count <= 64) line[count] = $0 }
        END {
            printf "tb321fu modes: %d listed\n", count
            for (at = 1; at <= count && at <= 64; at++) printf "tb321fu modes: %.60s\n", line[at]
            if (count > 64) printf "tb321fu modes: cut at 64 of %d\n", count
        }'
}

tour_result() {
    case " $(/usr/sbin/sysctl -n kern.bootargs) " in
    *" tb321fu-tour=1 "*) ;;
    *)
        printf 'tb321fu tour: off\n'
        return
        ;;
    esac
    until user_file tb321fu-tour.log 1024; do
        if [ "$(($(/bin/date +%s) - boot))" -ge 870 ]; then
            printf 'tb321fu tour: no result\n'
            return
        fi
        /bin/sleep 5
    done
    text=${text%%"$newline"*}
    printf 'tb321fu tour: %.480s\n' "${text# }"
}

system_displays() {
    /usr/bin/find /Library/Preferences -type f -name 'com.apple.windowserver*' ! -path '*[![:print:]]*' |
    while IFS= read -r file; do
        printf '== %s bytes %d\n' "$file" "$(/usr/bin/stat -f %z "$file")"
        /usr/bin/plutil -convert xml1 -o - "$file" 2>&1
        printf '\n'
    done
}

display_pieces() {
    LC_ALL=C /usr/bin/awk -v whose="$1" '
        function flush(  at, pieces) {
            pieces = int((length(body) + 199) / 200)
            for (at = 1; at <= pieces && at <= 60; at++)
                printf "tb321fu displays: %s file %d piece %d %s\n", whose, number, at, substr(body, at * 200 - 199, 200)
            if (pieces > 60) printf "tb321fu displays: %s file %d cut at 60 of %d pieces\n", whose, number, pieces
            body = ""
        }
        number > 8 { next }
        /^== / {
            flush()
            if (++number > 8) { printf "tb321fu displays: %s files cut at 8\n", whose; next }
            printf "tb321fu displays: %s file %d path %.200s\n", whose, number, substr($0, 4)
            next
        }
        number { gsub(/\t/, ""); body = body $0 }
        END { flush(); if (!number) printf "tb321fu displays: %s no file\n", whose }'
}

saved_displays() {
    system_displays | display_pieces system
    if user_file tb321fu-displays.log 65536; then
        printf '%s\n' "$text" | display_pieces user
        if [ "$size" -gt 65536 ]; then
            printf 'tb321fu displays: user copy cut at 65536 bytes\n'
        fi
    else
        printf 'tb321fu displays: user no copy\n'
    fi
}

boot=$(/usr/sbin/sysctl -n kern.boottime | /usr/bin/sed 's/^{ sec = \([0-9]*\),.*/\1/')
session=$(/usr/sbin/sysctl -n kern.bootsessionuuid)
newline='
'
reported=/private/var/ngpu/logstream/reported
stream=$(/bin/date '+%Y-%m-%d %H:%M:%S')
attached=$(/bin/date -v+5S '+%Y-%m-%d %H:%M:%S')
waited=60
[ "$(/bin/cat "$reported" 2>/dev/null)" = "$session" ] || {
    /bin/sleep 60
    login_log
    scale_result
    listed_modes
    saved_displays
    tour_result
    printf '%s\n' "$session" >"$reported"
} 2>&1 | LC_ALL=C /usr/bin/sed -l 's/[^ -~]//g' >/dev/console 2>&1 &
exec /usr/bin/log stream --style compact \
    --predicate 'process IN {"WindowServer", "loginwindow", "SecurityAgent", "Dock", "Finder", "WindowManager", "ControlCenter", "Setup Assistant", "mbuseragent", "Language Chooser", "UserNotificationCenter"} AND NOT (eventMessage CONTAINS "GestureEventCollector" OR eventMessage CONTAINS "Invalid event type")' \
    >/dev/console 2>&1
