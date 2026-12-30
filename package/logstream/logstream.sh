# SPDX-License-Identifier: GPL-2.0-or-later
case " $(/usr/sbin/sysctl -n kern.bootargs) " in
*" tb321fu-logstream=1 "*) ;;
*) exit 0 ;;
esac

bounded() {
    ran=0
    while [ "$ran" -lt 90 ] && kill -0 "$1" 2>/dev/null; do
        /bin/sleep 1
        ran=$((ran + 1))
    done
    waited=$((waited + ran))
    if [ "$ran" -ge 90 ]; then
        kill "$1" 2>/dev/null
        /bin/sleep 2
        kill -9 "$1" 2>/dev/null
    fi
    wait "$1" 2>/dev/null
}

login_log() {
    file=/private/var/ngpu/logstream/login.log
    launched=$(LC_ALL=C /bin/ps -o lstart= -p "$(/usr/bin/pgrep -o -x loginwindow)" 2>/dev/null)
    from=$(LC_ALL=C /bin/date -j -v-2S -f '%a %b %e %T %Y' "$launched" '+%Y-%m-%d %H:%M:%S' 2>/dev/null)
    [ -n "$from" ] || from=$(/bin/date -r "$boot" '+%Y-%m-%d %H:%M:%S')
    /bin/rm -f "$file"
    (umask 077 && exec /usr/bin/log show --start "$from" --style compact --predicate \
        'process IN {"loginwindow", "opendirectoryd", "authd", "securityd", "keybagd", "SecurityAgent"}' \
        >"$file" 2>&1) &
    bounded "$!"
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
    script=$(/usr/sbin/sysctl -n kern.bootargs | /usr/bin/tr ' ' '\n' | /usr/bin/sed -n 's/^tb321fu-tour=//p')
    if [ -z "$script" ]; then
        printf 'tb321fu tour: off\n'
        return
    fi
    limit=870
    case $script in 3 | 4 | 5 | 6) limit=600 ;; esac
    until user_file tb321fu-tour.log 1024; do
        if [ "$(($(/bin/date +%s) - boot))" -ge "$limit" ]; then
            printf 'tb321fu tour: no result\n'
            return
        fi
        /bin/sleep 5
    done
    text=${text%%"$newline"*}
    printf 'tb321fu tour: %.480s\n' "${text# }"
}

sample_lines() {
    LC_ALL=C /usr/bin/awk -v whose="$1" -v tid="$2" -v most="$3" '
        function pop(from,  own, up, call) {
            while (depth && place[depth] >= from) {
                own = count[depth] - below[depth]
                if (own > 0 && name[depth] ~ waits) {
                    call = 0
                    for (up = depth - 1; up > 1 && up >= depth - 8; up--) if (name[up] ~ /IOConnectCall/) call = 1
                    if (call) calls += own
                    else waiting += own
                }
                depth--
            }
        }
        function thread_out() {
            pop(0)
            if (thread != "" && again) printf "tb321fu sample: %s %.100s, samples %d waiting %d driver calls %d work %d\n", whose, \
                thread, total, waiting, calls, total - waiting - calls
            if (thread != "" && !again && total - waiting - calls > hard) {
                hard = total - waiting - calls
                busiest = id
            }
            thread = ""
            waiting = calls = 0
        }
        BEGIN {
            waits = "^(mach_msg2?_trap|mach_msg_overwrite_trap|semaphore_(timed)?wait(_signal)?_trap|__psynch_" \
                "(cvwait|mutexwait|rw_rdlock|rw_wrlock)|__ulock_wait2?|__workq_kernreturn|kevent(_qos|_id)?|" \
                "__select|__semwait_signal|__sigsuspend|poll)$"
        }
        FNR == 1 && NR > 1 {
            thread_out()
            again = 1
            graph = 0
            if (tid == "main") tid = first
            if (!(tid in ids)) {
                printf "tb321fu sample: %s thread %s not in the sample, the busiest is %s\n", whose, tid, busiest
                tid = busiest
            }
        }
        /^Call graph:/ { graph = 1; next }
        graph && !/^[ +!:|]*[0-9]+ / { if (NF) graph = 0; next }
        !graph { next }
        {
            match($0, /^[ +!:|]*/)
            at = RLENGTH
            rest = substr($0, at + 1)
            seen = rest + 0
            sub(/^[0-9]+ +/, "", rest)
            if (rest ~ /^Thread_/) {
                thread_out()
                thread = rest
                total = seen
                id = substr(rest, 8)
                sub(/[^0-9A-Za-z].*/, "", id)
                if (!again && first == "") first = id
                ids[id] = 1
                own = again && id == tid
            }
            pop(at)
            if (depth) below[depth] += seen
            depth++
            place[depth] = at
            count[depth] = seen
            below[depth] = 0
            name[depth] = rest
            sub(/  \(in .*/, "", name[depth])
            if (own && seen >= 7 && tree++ < most) printf "tb321fu sample: %s %d %d %.180s\n", whose, depth, seen, rest
        }
        END {
            thread_out()
            if (tree > most) printf "tb321fu sample: %s cut at %d of %d lines\n", whose, most, tree
        }' "$4" "$4"
}

uptime_boot() {
    /usr/bin/osascript -l JavaScript -e 'ObjC.import("Foundation")
        Math.round(Date.now() / 1000 - $.NSProcessInfo.processInfo.systemUptime)'
}

sample_start() {
    kept=/private/var/ngpu/logstream/sample-$1
    /bin/rm -f "$kept.txt" "$kept.end" "$kept.said"
    if ! pid=$(/usr/bin/pgrep -o -x "$2"); then
        printf 'none 0\n' >"$kept.end"
        return
    fi
    (
        umask 077
        /usr/bin/sample "$pid" 7 10 -file "$kept.txt" >"$kept.said" 2>&1
        printf '%d %d\n' "$?" "$(($(/bin/date +%s) - boot))" >"$kept.new"
        /bin/mv "$kept.new" "$kept.end"
    ) &
}

sample_result() {
    kept=/private/var/ngpu/logstream/sample-$1
    until [ -f "$kept.end" ] || [ "$(($(/bin/date +%s) - boot))" -ge 800 ]; do
        /bin/sleep 1
    done
    if [ ! -f "$kept.end" ]; then
        /usr/bin/pkill -x sample
        printf 'tb321fu sample: %s stopped at 800 s\n' "$1"
        return
    fi
    read -r rc ended <"$kept.end"
    if [ "$rc" = none ]; then
        printf 'tb321fu sample: %s not running\n' "$1"
        return
    fi
    printf 'tb321fu sample: %s rc %s, ended at %s s\n' "$1" "$rc" "$ended"
    if [ "$rc" != 0 ] || [ ! -f "$kept.txt" ]; then
        printf 'tb321fu sample: %s said %.200s\n' "$1" "$(/usr/bin/tail -n 1 "$kept.said")"
        return
    fi
    sample_lines "$1" "$2" "$3" "$kept.txt"
}

slow_jobs() {
    case " $(/usr/sbin/sysctl -n kern.bootargs) " in
    *" tb321fu-measure=2 "*) ;;
    *) return ;;
    esac
    file=/private/var/ngpu/logstream/slow.log
    /bin/rm -f "$file"
    (umask 077 && exec /usr/bin/log show --start "$(/bin/date -r "$boot" '+%Y-%m-%d %H:%M:%S')" --style compact \
        --predicate 'eventMessage BEGINSWITH "nmv2-slow "' >"$file" 2>&1) &
    bounded "$!"
    rc=$?
    LC_ALL=C /usr/bin/sed -n 's/.*nmv2-slow //p' "$file" | /usr/bin/sort -rn >"$file.sorted"
    /usr/sbin/sysctl kern.tb321fu_note="command buffers over 30 ms: $(/usr/bin/grep -c . "$file.sorted"), log show rc $rc"
    /usr/bin/sed -n 1,20p "$file.sorted" | while IFS= read -r line; do
        /usr/sbin/sysctl kern.tb321fu_note="$(printf '%.470s' "$line")"
    done
}

samples() {
    case " $(/usr/sbin/sysctl -n kern.bootargs) " in
    *" tb321fu-measure=1 "*) ;;
    *) return ;;
    esac
    if [ -z "$counted" ]; then
        printf 'tb321fu sample: not started, no uptime\n'
        return
    fi
    now=$(($(/bin/date +%s) - boot))
    if [ "$now" -gt 722 ]; then
        printf 'tb321fu sample: not started, late at %d s\n' "$now"
        return
    fi
    /bin/sleep "$((721 - now > 0 ? 721 - now : 0))"
    printf 'tb321fu sample: started at %d s\n' "$(($(/bin/date +%s) - boot))"
    sample_start windowserver WindowServer
    sample_start settings 'System Settings'
    /bin/sleep 12
    swap=$(/sbin/dmesg | LC_ALL=C /usr/bin/sed -n 's/.*tb321fu display: swap thread pid [0-9]* tid \([0-9]*\),.*/\1/p' |
        /usr/bin/tail -n 1)
    sample_result windowserver "${swap:-unknown}" 300
    sample_result settings main 150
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
    slow_jobs
    counted=$(uptime_boot)
    case $counted in
    '' | *[!0-9]*) counted= ;;
    *) boot=$counted ;;
    esac
    samples
    tour_result
    printf '%s\n' "$session" >"$reported"
} 2>&1 | LC_ALL=C /usr/bin/sed -l 's/[^ -~]//g' >/dev/console 2>&1 &
exec /usr/bin/log stream --style compact \
    --predicate 'process IN {"WindowServer", "loginwindow", "SecurityAgent", "Dock", "Finder", "WindowManager", "ControlCenter", "Setup Assistant", "mbuseragent", "Language Chooser", "UserNotificationCenter", "usermanagerd"} AND NOT (eventMessage CONTAINS "GestureEventCollector" OR eventMessage CONTAINS "Invalid event type")' \
    >/dev/console 2>&1
