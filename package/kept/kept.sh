# SPDX-License-Identifier: GPL-2.0-or-later
arguments=" $(/usr/sbin/sysctl -n kern.bootargs) "
case $arguments in
*" tb321fu-tour=2 "*) ends= ;;
*" tb321fu-tour=3 "* | *" tb321fu-tour=5 "*) ends=-r ;;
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

bounded() {
    ran=0
    while [ "$ran" -lt "$2" ] && kill -0 "$1" 2>/dev/null; do
        /bin/sleep 1
        ran=$((ran + 1))
    done
    if [ "$ran" -ge "$2" ]; then
        kill "$1" 2>/dev/null
        /bin/sleep 2
        kill -9 "$1" 2>/dev/null
    fi
    wait "$1" 2>/dev/null
}

slid_pages() {
    printf 'shared cache pages slid, errors: %s' "$(/usr/sbin/sysctl -n vm.shared_region_pager_slid \
        vm.shared_region_pager_slid_error 2>&1 | /usr/bin/paste -s -d , -)"
}

data_note() {
    note "data $(/bin/df -k /private/var | /usr/bin/awk 'NR == 2 { print $3 " KiB used, " $4 " free" }'); $(slid_pages)"
}

store_notes() {
    data_note
    note "keybags: $(/bin/ls -lT /private/var/db/keybags 2>&1 | /usr/bin/awk 'NF > 8 { print $NF, $5, $6, $7, $8; next }
        !/^total/' |
        /usr/bin/paste -s -d , -)"
    note "usermanagerd: $(/bin/ps -axwwo pid=,etime=,comm= | /usr/bin/awk '/usermanagerd$/ { print $1, $2 }' |
        /usr/bin/paste -s -d , -)$(/bin/ps -axwwo etime=,comm= |
        /usr/bin/awk -v up="$(($(/bin/date +%s) - boot))" '
            { count = split($1, part, "[-:]"); age = 0
              for (n = 1; n <= count; n++) age = age * (count - n == 2 && count == 4 ? 24 : 60) + part[n]
              name = $0; sub(/.*\//, "", name) }
            name == "loginwindow" || name == "Dock" || name == "Finder" { printf "; %s at %d s", name, up - age }')"
    note "crash reports: $(/usr/bin/find /Library/Logs/DiagnosticReports /Users/*/Library/Logs/DiagnosticReports \
        -name '*.ips' -newermt "$(/bin/date -r "$boot" '+%Y-%m-%d %H:%M:%S')" 2>&1 | /usr/bin/awk '
            /^find: .*No such file/ { next }
            /^find: / { errors++; next }
            { sub(/.*\//, ""); sub(/-20[0-9][0-9]-.*/, ""); count[$0]++ }
            END { printf "errors %d\n", errors; fflush()
                  for (name in count) print count[name], name | "/usr/bin/sort -rn" }' | /usr/bin/paste -s -d , -)"
}

crash_notes() {
    said=/private/var/db/tb321fu-crashes
    /bin/rm -f "$said" "$said.list"
    (umask 077 && /usr/bin/find /Library/Logs/DiagnosticReports /Users/*/Library/Logs/DiagnosticReports \
        -type f -name '*-20[0-9][0-9]-*.ips' -exec /usr/bin/stat -f '%m %Sm %N' -t '%m-%d %H:%M' {} + 2>/dev/null |
        /usr/bin/sort -rn | /usr/bin/awk '
            { name = $0; sub(/.*\//, "", name); sub(/-20[0-9][0-9]-.*/, "", name) }
            !seen[name]++ { sub(/^[0-9]+ /, ""); print }' >"$said.list")
    (umask 077 && exec /usr/bin/osascript -l JavaScript -e '
        ObjC.import("Foundation")
        const short = (value, size) => String(value).replace(/[^ -~]/g, "?").slice(0, size)
        function read(path) {
            const text = $.NSString.stringWithContentsOfFileEncodingError(path, 4, null)
            return text.isNil() ? "" : ObjC.unwrap(text)
        }
        function crash(text) {
            const body = text.slice(text.indexOf("\n") + 1)
            const report = JSON.parse(body.replace(/("value"\s*:\s*)(\d+)(?![\d.eE])/g, "$1\"$2\""))
            const exception = report.exception
            if (!exception) {
                return []
            }
            const threads = report.threads || [], images = report.usedImages || []
            const thread = threads[report.faultingThread] || threads.find((one) => one.triggered) || {}
            const stack = thread.frames || []
            const from = (frame) => String((images[frame.imageIndex] || {}).name || "?").split("/").pop()
            const at = (frame, size) => frame.symbol ? short(frame.symbol, size) :
                `+0x${Number(frame.imageOffset).toString(16)}`
            const frames = stack.slice(0, 6).map((frame) => `${short(from(frame), 16)} ${at(frame, 26)}`)
            const kind = [exception.signal, exception.type, exception.subtype].filter(Boolean).join(", ")
            const name = short(report.procName || "?", 16)
            const lines = [`${name}, ${short(kind, 74)}: ${frames.join("; ") || "no frames"}`]
            if (!/^libdispatch/.test(frames[0])) {
                return lines
            }
            const told = [].concat((report.asi || {})["libdispatch.dylib"] || "nothing").join(" | ")
            const said = `${name} said ${short(told, 140)}`
            const under = stack.map((frame, place) => place > 5 && /^libdispatch/.test(from(frame)) ?
                `${place} ${at(frame, 44)}` : "").filter(Boolean).join("; ") || "none"
            const list = under.length > 310 ? `${under.slice(0, 304)}; more` : under
            lines.push(`${name}, libdispatch below, of ${stack.length} frames: ${list}`)
            const x = ((thread.threadState || {}).x || []).map((one) => BigInt(one.value).toString(16))
            return !x.length ? [...lines, `${said}, no registers`] :
                [...lines, [`${said}; x0`, ...x.slice(0, 12)].join(" "), [`${name} x12`, ...x.slice(12, 29)].join(" ")]
        }
        function run(lists) {
            const lines = read(lists[0]).split("\n").filter((line) => /^\d\d-\d\d \d\d:\d\d \//.test(line))
            let told = 0
            for (const line of lines) {
                const date = line.slice(0, 11), path = line.slice(12)
                let said
                try {
                    said = crash(read(path))
                } catch (error) {
                    said = [`${short(path.split("/").pop().replace(/-20\d\d-.*/, ""), 16)}, report not readable`]
                }
                said.forEach((one) => console.log(`- ${date} ${one}`))
                if (said.length) {
                    if (++told === 4) {
                        return
                    }
                }
            }
            if (!told) {
                console.log(`- none, programs with reports ${lines.length}`)
            }
        }' "$said.list" >"$said" 2>&1) &
    bounded "$!" 10
    rc=$?
    {
        [ "$rc" = 0 ] || echo "reader rc $rc"
        /usr/bin/sed -n 's/^- //p' "$said"
    } | /usr/bin/sed -n 1,16p | while IFS= read -r line; do note "crash: $line"; done
    /bin/rm -f "$said" "$said.list"
}

kick_notes() {
    service=gui/501/com.apple.guidedbrowsingd pids= started=0 tries=0
    wait_until 45
    while [ "$(($(/bin/date +%s) - boot))" -lt 165 ]; do
        tries=$((tries + 1))
        /bin/launchctl kickstart "$service" >/dev/null 2>&1
        rc=$?
        /bin/sleep 1
        pid=$(/bin/launchctl print "$service" 2>/dev/null | /usr/bin/awk '$1 == "pid" && !found++ { print $3 }')
        case " $pids " in
        *" $pid "*) ;;
        *)
            pids="$pids $pid" started=$((started + 1))
            [ "$started" != 1 ] || note "kick: first start $pid at $(($(/bin/date +%s) - boot)) s, try $tries"
            ;;
        esac
        case $(/bin/ps -o comm= -p "${pid:-0}") in */guidedbrowsingd) kill -9 "$pid" ;; esac
        /bin/sleep 1
    done
    /bin/launchctl kickstart "$service" >/dev/null 2>&1
    note "kick: $started starts in $tries tries, last rc $rc, then rc $?, pids$pids"
}

dock_ask() {
    said=/private/var/db/tb321fu-dock
    /bin/rm -f "$said"
    (umask 077 && exec /bin/launchctl asuser "$1" /usr/bin/sudo -n -H -u "#$1" /usr/bin/osascript -l JavaScript -e '
        ObjC.import("AppKit")
        const app = "/System/Cryptexes/App/System/Applications/Safari.app", key = "NSURLLocalizedTypeDescriptionKey"
        const place = (path) => path === app ? "default" :
            /\/Preboot\/Cryptexes\/App\/System\/Applications\/Safari\.app$/i.test(path) ? "cryptex" : "elsewhere"
        const url = $.NSWorkspace.sharedWorkspace.URLForApplicationWithBundleIdentifier("com.apple.Safari")
        console.log(`- LaunchServices has ${url.isNil() ? "none" : place(ObjC.unwrap(url.path))}`)
        const readable = $.NSFileManager.defaultManager.isReadableFileAtPath(`${app}/Contents/Info.plist`)
        console.log(`- Info.plist ${readable ? "" : "not "}readable`)
        const values = $.NSURL.fileURLWithPath(app).resourceValuesForKeysError($([key]), null)
        const kind = values.isNil() ? values : values.objectForKey(key)
        console.log(`- kind ${kind.isNil() ? "none" : ObjC.unwrap(kind)}`)' >"$said" 2>&1) &
    bounded "$!" 15
    printf 'rc %d%s' "$?" "$(/usr/bin/sed -n 's/^- /, /p' "$said" | /usr/bin/tr -d '\n')"
    /bin/rm -f "$said"
}

dock_again() {
    wait_until 220
    user=$(/usr/bin/stat -f %u /dev/console) fresh= waited=0
    case $user in
    '' | 0)
        note 'dock restart: no user at the console'
        return
        ;;
    esac
    before=$(dock_ask "$user")
    case $before in
    'rc 0'*) ;;
    *)
        note "dock restart: not done, asked with $before"
        return
        ;;
    esac
    pid=$(/usr/bin/pgrep -o -x -u "$user" Dock)
    [ -z "$pid" ] || kill "$pid"
    while [ "$waited" -lt 20 ]; do
        /bin/sleep 1
        waited=$((waited + 1)) fresh=$(/usr/bin/pgrep -o -x -u "$user" Dock)
        [ -z "$fresh" ] || [ "$fresh" = "$pid" ] || break
    done
    /bin/sleep 5
    note "dock restart: before $before; pid ${pid:-none} to ${fresh:-none}, $waited s; after $(dock_ask "$user")"
}

login_notes() {
    wait_until 125
    said=/private/var/db/tb321fu-login-log
    widgets='subsystem ==[c] "com.apple.chrono" OR subsystem ==[c] "com.apple.widgetkit"'
    /bin/rm -f "$said" "$said.text"
    (umask 077 && exec /usr/bin/log show --info --start "$(/bin/date -r "$boot" '+%Y-%m-%d %H:%M:%S')" \
        --end "$(/bin/date -r "$((boot + 120))" '+%Y-%m-%d %H:%M:%S')" --style ndjson \
        --predicate "process IN {\"Dock\", \"chronod\"} OR $widgets" >"$said" 2>/dev/null) &
    bounded "$!" 40
    shown=$?
    (umask 077 && exec /usr/bin/osascript -l JavaScript -e '
        ObjC.import("Foundation")
        const short = (value, size) => String(value).replace(/[^ -~]/g, " ").slice(0, size)
        function parsed(line) {
            try {
                return JSON.parse(line)
            } catch (error) {
                return {}
            }
        }
        function codes(message) {
            const named = [...message.matchAll(/Domain=([\w.-]+) Code=(-?\d+)/g)]
            const found = named.map((one) => `${one[1]} ${one[2]}`)
            const bare = message.match(/\b(error|status|err)\b[^0-9-]{0,3}(-?\d+)/i)
            return found.length ? [...new Set(found)].join(", ") : bare ? `${bare[1]} ${bare[2]}` : "no code"
        }
        const program = (row) => String(row.processImagePath || "").split("/").pop()
        const failing = (row) => /^(Error|Fault)$/.test(row.messageType)
        const within = (row) => /^com\.apple\.(chrono|widgetkit)$/i.test(row.subsystem)
        const place = (row) => `${/kit$/i.test(row.subsystem) ? "WidgetKit " : ""}${short(row.category || "none", 16)}`
        function dock(rows) {
            const failed = rows.filter(failing)
            const kinds = new Map()
            for (const row of failed) {
                const message = String(row.eventMessage || "")
                const image = String(row.senderImagePath || "?").split("/").pop()
                const about = message.includes("Safari") ? "Safari, " : ""
                const fixed = short(row.formatString || "no text", 90)
                const kind = `${about}${short(image, 20)}: ${fixed}, ${short(codes(message), 50)}`
                const known = kinds.get(kind) || { about, at: row.at, times: 0 }
                known.times++
                kinds.set(kind, known)
            }
            console.log(`= ${failed.length} of ${rows.length} messages in ${kinds.size} kinds`)
            const ordered = [...kinds].sort((one, two) => (two[1].about > one[1].about) - (one[1].about > two[1].about))
            for (const [kind, known] of ordered) {
                console.log(`- ${known.at} s x${known.times} ${kind}`)
            }
        }
        const named = (given) => [...given, ...given.flatMap((name) => name.split(/\s+/))]
            .filter((name) => name.length > 2).sort((one, two) => two.length - one.length)
            .map((name) => new RegExp(unescape(encodeURIComponent(name)).replace(/\W/g, "\\$&"), "gi"))
        function plain(message, names) {
            const said = String(message || "no text").replace(/\/Users\/[^ \t\r\n"]*/g, "~")
                .replace(/"([^"]*)(?:"|$)|\u00e2\u0080\u009c([^]*?)(?:\u00e2\u0080\u009d|$)/g, (all, one, two) =>
                    /^com\.apple\.[\w.-]+$/.test(one || two) ? all : "~")
                .replace(/[\w.+-]+@[\w-]+\.[\w.-]+/g, "~")
                .replace(/[\da-f]{8}-[\da-f-]{27}|0x[\da-f]+|\d{6,}/gi, "#").replace(/\s+/g, " ")
            return names.reduce((text, name) => text.replace(name, "~"), said)
        }
        function kindOf(row, said) {
            const fixed = String(row.formatString || "").replace(/%(\{[^}]*\})?[-+ #0-9.*]*[hlqLztj]*[@a-zA-Z]/g, "")
            return `${place(row)} ${fixed.replace(/[^a-z]/gi, "").length > 7 ? fixed :
                said.replace(/com\.apple\.[\w.-]+|[\d#]+/g, "")}`
        }
        function kindsOf(rows, names) {
            const kinds = new Map()
            for (const row of rows) {
                const said = plain(row.eventMessage, names), kind = kindOf(row, said)
                const known = kinds.get(kind) || { said, place: place(row), from: row.at, times: 0 }
                known.times++
                known.to = row.at
                kinds.set(kind, known)
            }
            return [...kinds.values()]
        }
        const told = (kinds) => kinds.map((one) => `; ${one.from}${one.to > one.from ? `-${one.to}` : ""} s x${
            one.times} ${one.place}: ${short(one.said, 66)}`).join("")
        function widgets(all, names) {
            const rows = all.filter((row) => program(row) === "chronod"), own = rows.filter(within)
            const early = (row) => row.at <= 75, first = rows.filter(early), counts = new Map()
            for (const row of own.filter(early)) {
                counts.set(place(row), (counts.get(place(row)) || 0) + 1)
            }
            const list = [...counts].sort((one, two) => two[1] - one[1]).map(([name, count]) => `${name} ${count}`)
            const span = first.length ? ` from ${first[0].at} to ${first[first.length - 1].at} s` : ""
            const mine = own.filter(early).length, others = all.filter(within).filter(early).length - mine
            console.log(`+ chronod ${first.length} messages${span}, other programs ${others}; its own ${mine} in ${
                list.length} categories: ${list.slice(0, 8).join(", ") || "none"}`)
            const says = (pattern) => (row) => pattern.test(row.eventMessage)
            const failed = (row) => failing(row) || says(/fail|timed.?out|unable|interrupt/i)(row)
            const wrong = own.filter(failed), bad = kindsOf(wrong, names)
            console.log(`+ failed ${wrong.length} in ${bad.length} kinds${told(bad.slice(0, 3))}`)
            const about = says(/descriptor|extension|stale|\bfresh|up.to.date|unchanged|discover/i)
            const asking = says(new RegExp("reload|refresh|request|fetch|launch|quer(y|i)|receiv|respon[sd]|" +
                "repl(y|ied)|complet|finish|succe|\\bgot\\b|cancel|invalidat", "i"))
            const fine = own.filter((row) => !failed(row)), near = kindsOf(fine.filter(about), names)
            const far = kindsOf(fine.filter((row) => !about(row) && asking(row)), names)
            const shown = [...near, ...far].slice(0, 12).sort((one, two) => one.from - two.from)
            console.log(`+ kinds ${shown.length} of ${near.length + far.length}${told(shown.slice(0, 3))}`)
            for (let at = 3; at < shown.length; at += 3) {
                console.log(`+ kinds go on${told(shown.slice(at, at + 3))}`)
            }
            console.log(`+ last${first.slice(-3).map((row) => `; ${row.at} s ${place(row)}: ${
                short(plain(row.eventMessage, names), 84)}`).join("")}`)
        }
        function run(given) {
            const text = $.NSString.stringWithContentsOfFileEncodingError(given[0], 5, null)
            const lines = text.isNil() ? [] : ObjC.unwrap(text).split("\n")
            const rows = lines.map(parsed).filter((row) => row.messageType)
            for (const row of rows) {
                const stamp = String(row.timestamp).replace(" ", "T").replace(/\.\d+/, "").replace(/(\d\d)$/, ":$1")
                row.at = Math.round(Date.parse(stamp) / 1000 - Number(given[1]))
            }
            dock(rows.filter((row) => program(row) === "Dock" && row.messageType !== "Info"))
            widgets(rows, named(given.slice(2)))
        }' "$said" "$boot" "$(/usr/bin/id -F 501 2>/dev/null)" "$(/usr/bin/id -un 501 2>/dev/null)" \
        "$(/usr/sbin/scutil --get ComputerName 2>/dev/null)" \
        "$(/usr/sbin/scutil --get LocalHostName 2>/dev/null)" >"$said.text" 2>&1) &
    bounded "$!" 20
    rc=$?
    note "dock errors: log show rc $shown, reader rc $rc, $(/usr/bin/sed -n 's/^= //p' "$said.text")"
    /usr/bin/sed -n 's/^- //p' "$said.text" | /usr/bin/paste -d ';' - - | /usr/bin/sed -n -e 's/;$//' -e 1,5p |
        while IFS= read -r line; do note "dock errors: $line"; done
    /usr/bin/sed -n 's/^+ //p' "$said.text" | while IFS= read -r line; do note "widgets: $line"; done
    /bin/rm -f "$said" "$said.text"
}

stress_notes() {
    wait_until 240
    { /private/var/ngpu/stress/stress 60 2>&1 || echo "rc $?"; } |
        while IFS= read -r line; do note "stress: $line"; done
}

stall_read() {
    said=/private/var/db/tb321fu-stall report=$1 how='as saved'
    /bin/rm -f "$said" "$said.text"
    if ! LC_ALL=C /usr/bin/grep -q '^Process: ' "$report"; then
        (umask 077 && exec /usr/sbin/spindump -i "$report" -file "$said.text" >/dev/null 2>&1) &
        bounded "$!" 60
        how="through spindump rc $?, $(/bin/cat "$said.text" 2>/dev/null | LC_ALL=C /usr/bin/grep -c .) lines"
        ! LC_ALL=C /usr/bin/grep -qs '^Process: ' "$said.text" || report=$said.text
    fi
    (umask 077 && LC_ALL=C exec /usr/bin/awk -v said="$said" '
        function form(line) {
            sub(/^[ \t]+/, "", line)
            if (sub(/^<key>/, "", line)) {
                sub(/<.*/, "", line)
                return line ~ /\// ? "key" : "key " substr(line, 1, 24)
            }
            if (line ~ /^</) { sub(/[ >].*/, "", line); return substr(line, 1, 12) }
            if (line == "") return "empty"
            if (line !~ /^"?[A-Za-z][A-Za-z0-9 _-]*"? *:/) return length(line) > 40 ? "long" : "text"
            sub(/ *:.*/, "", line)
            return substr(line, 1, 24)
        }
        function shape() {
            if (same && ++runs < 41) shapes = shapes "; " was (same > 1 ? " x" same : "")
            same = 0 }
        function flush() {
            if (first == 1 && deep) stacks = stacks "; " name " " last[deep] (deep > 1 ? " < " last[deep - 1] : "")
            first = deep = 0 }
        NR == 1 { kind = substr($0, 1, 1) == "{" ? "json" : "text" }
        !programs { now = form($0); if (now != was) shape(); was = now; same++; forms[now]++ }
        /^Process: / { flush(); programs++; name = $0; sub(/^Process: */, "", name); sub(/ *[[(].*/, "", name)
            name = substr(name, 1, 24); next }
        name == "" { next }
        /^ *Thread 0x/ { flush(); threads++
            first = !(name in told) && name ~ ("^(syspolicyd|sandboxd|tccd|logd|opendirectoryd|launchd|" \
                "WindowServer|trustd|securityd|lsd|NotificationCenter|chronod|XProtectBridgeService)$")
            told[name] = 1; next }
        first == 1 && /^ +[0-9]+ +[^ ].* \+ [0-9]+ \(/ {
            frame = $0; sub(/^ +[0-9]+ +/, "", frame); sub(/ \+ .*/, "", frame); last[++deep] = substr(frame, 1, 20) }
        match($0, /\([^()]*(blocked by|waiting for|waiting on) [^()]*/) {
            text = substr($0, RSTART + 1, RLENGTH - 1)
            gsub(/ *\[[^]]*\]/, "", text); gsub(/ *(thread )?0x[0-9a-f]+/, "", text)
            waits[name ": " substr(text, 1, 70)]++ }
        END { flush(); shape()
              printf "%s, %d lines, %d programs, %d threads\n", kind, NR, programs, threads >said
              print programs ? stacks : "; shape" shapes >said; close(said); sorted = "/usr/bin/sort -rn >>" said
              if (programs) for (wait in waits) print waits[wait], wait | sorted
              else for (now in forms) print forms[now], now | sorted
              exit !programs }' "$report") &
    bounded "$!" 20
    rc=$?
    note "stall of $2: $how, rc $rc, $(/usr/bin/sed -n -e 2d -e 1,9p "$said" 2>/dev/null | /usr/bin/paste -s -d ';' -)"
    stacks=$(/usr/bin/sed -n 2p "$said" 2>/dev/null)
    note "stall stacks of $2$(printf '%.320s' "$stacks")"
    [ "${#stacks}" -le 320 ] || note "stall stacks go on: $(printf '%s' "$stacks" | /usr/bin/cut -c321-)"
    /bin/rm -f "$said" "$said.text"
    return "$rc"
}

stall_notes() {
    list=/private/var/db/tb321fu-stall-names
    /bin/rm -f "$list.new" "$list.err" "$list.again"
    (umask 077 && /usr/bin/find /Library/Logs/DiagnosticReports -type f \
        \( -name 'shutdown_stall*' -o -name '*.shutdownStall' -o -name '*.spin' \) \
        -exec /usr/bin/stat -f '%m %z %N' {} + 2>"$list.err" | /usr/bin/sort -rn | /usr/bin/awk -v saved="$list" '
            BEGIN { while ((getline line < saved) > 0) seen[line] = 1 }
            { size = $2; path = $0; sub(/^[0-9]+ [0-9]+ /, "", path); name = path; sub(/.*\//, "", name)
              label = match(name, /20[0-9][0-9]-[0-9-]+/) ? substr(name, 1, RSTART + RLENGTH - 1) : "undated"
              gsub(/ /, "_", label)
              print (name in seen ? "old" : "new"), int(size / 1024), label, path }' >"$list.new")
    note "stall reports: $(/usr/bin/awk -v errors="$(/usr/bin/grep -c . "$list.err")" '
        $1 == "new" && ++fresh < 5 { row = row "; " $3 " " $2 " KiB" }
        END { printf "%d new of %d, errors %d%s", fresh, NR, errors, row }' "$list.new"); $(slid_pages)"
    /usr/bin/awk '$1 == "new" && ++fresh < 2' "$list.new" | while read -r _ _ label path; do
        stall_read "$path" "$label" || printf '%s\n' "${path##*/}" >>"$list.again"
    done
    if [ -s "$list.new" ] && [ ! -s "$list.err" ]; then
        (umask 077 && /usr/bin/awk -v again="$list.again" '
            BEGIN { while ((getline line < again) > 0) unread[line] = 1 }
            { sub(/.*\//, ""); if (!($0 in unread)) print }' "$list.new" >"$list")
    fi
    /bin/rm -f "$list.new" "$list.err" "$list.again"
}

tile_note() {
    said=/private/var/db/tb321fu-tile
    /bin/rm -f "$said"
    (umask 077 && exec /usr/bin/osascript -l JavaScript -e '
        ObjC.import("AppKit")
        const SAFARI = "/System/Cryptexes/App/System/Applications/Safari.app"
        const files = $.NSFileManager.defaultManager
        const known = /^\/(System\/(?!Volumes\/Data\/)|private\/preboot\/|Applications\/Safari|Volumes\/AppCryptex\/)/
        const plain = (path) => path.replace("file://", "").replace(/\/$/, "")
        const place = (path) => !path ? "none" : plain(path) === SAFARI ? "default" : !known.test(plain(path)) ?
            "elsewhere" : plain(path).replace(/^.*\/(P|p)reboot\/Cryptexes\/App\//, "cryptex:/")
        const there = (path) => path && files.fileExistsAtPath(plain(path)) ? "there" : "not there"
        const tell = (text) => console.log(`- ${text}`)
        function text(values, key) {
            const value = values.isNil() ? values : values.objectForKey(key)
            return value.isNil() ? "" : String(ObjC.unwrap(value))
        }
        function leads(book) {
            const url = $.NSURL.URLByResolvingBookmarkDataOptionsRelativeToURLBookmarkDataIsStaleError(book, 0x300, $(),
                null, null)
            return url.isNil() ? "nowhere" : `to ${place(ObjC.unwrap(url.path))}`
        }
        function run(paths) {
            const path = paths.find((one) => files.isReadableFileAtPath(one))
            const saved = path && $.NSDictionary.dictionaryWithContentsOfFile(path)
            const list = saved && !saved.isNil() && saved.objectForKey("persistent-apps")
            if (!list || list.isNil()) {
                return tell("no saved Dock")
            }
            const count = Number(list.count)
            for (let at = 0; at < count; at++) {
                const tile = list.objectAtIndex(at).objectForKey("tile-data")
                const link = tile.isNil() ? "" : text(tile.objectForKey("file-data"), "_CFURLString")
                if (![text(tile, "bundle-identifier"), text(tile, "file-label"), link].some((name) =>
                    /(^|\.|\/)Safari(\.app\/?)?$/.test(name))) {
                    continue
                }
                tell(`tile ${at + 1} of ${count}; type ${text(tile, "file-type")}; path ${place(link)}, ${there(link)}`)
                tell(`default ${there(SAFARI)}`)
                const url = $.NSWorkspace.sharedWorkspace.URLForApplicationWithBundleIdentifier("com.apple.Safari")
                tell(`LaunchServices has ${url.isNil() ? "none" : place(ObjC.unwrap(url.path))}`)
                const fresh = $.NSURL.fileURLWithPath(SAFARI)
                    .bookmarkDataWithOptionsIncludingResourceValuesForKeysRelativeToURLError(0x20000000, $(), $(), null)
                tell(fresh.isNil() ? "no new bookmark" : `a new bookmark leads ${leads(fresh)}`)
                const book = tile.objectForKey("book")
                if (book.isNil()) {
                    return tell("no bookmark")
                }
                const values = $.NSURL.resourceValuesForKeysFromBookmarkData($(["_NSURLPathKey"]), book)
                const held = text(values, "_NSURLPathKey")
                tell(`bookmark holds ${place(held)}, ${there(held)}`)
                return tell(`bookmark leads ${leads(book)}`)
            }
            tell(`no tile among ${count}`)
        }' /Users/*/Library/Preferences/com.apple.dock.plist >"$said" 2>&1) &
    bounded "$!" 20
    rc=$?
    note "dock: rc $rc, $(/usr/bin/awk '
        sub(/^- /, "") || /execution error/ { printf "%s%s", count++ ? "; " : "", $0 }' "$said")"
    /bin/rm -f "$said"
}

container_note() {
    list=/private/var/db/tb321fu-containers
    /bin/rm -f "$list.new" "$list.err"
    set --
    for home in /Users/* /private/var/root; do
        for kind in Containers 'Group Containers' 'Daemon Containers'; do
            [ ! -d "$home/Library/$kind" ] || set -- "$@" "$home/Library/$kind"
        done
    done
    (umask 077 && exec /usr/bin/find "$@" -mindepth 1 -maxdepth 1 -type d -exec /usr/bin/stat -f '%i %N' {} + \
        >"$list.new" 2>"$list.err") &
    bounded "$!" 30
    rc=$?
    errors=$(/usr/bin/grep -c . "$list.err")
    [ "$rc" = 0 ] || [ "$errors" != 0 ] || errors=1
    note "containers: $(/usr/bin/awk -v saved="$list" -v errors="$errors" -v folders="$#" '
        function add(names, path) { sub(/.*\//, "", path); return names (names == "" ? "" : ", ") path }
        BEGIN { while ((getline line < saved) > 0) { at = index(line, " ")
                    was[substr(line, at + 1)] = substr(line, 1, at - 1); before++ } }
        { at = index($0, " "); path = substr($0, at + 1); now++
          if (!(path in was)) { fresh++; next }
          if (was[path] != substr($0, 1, at - 1)) { moved++; other = add(other, path) }
          delete was[path] }
        END { for (path in was) { lost++; gone = add(gone, path) }
              printf "%d now, %d at the last start, gone %d, other inode %d, new %d, errors %d, folders %d", now,
                  before, lost, moved, fresh, errors, folders
              if (lost) printf "; gone: %s", gone
              if (moved) printf "; other inode: %s", other }' "$list.new")"
    if [ "$errors" = 0 ] && [ -s "$list.new" ]; then
        /bin/mv "$list.new" "$list"
    fi
    /bin/rm -f "$list.new" "$list.err"
}

persona_note() {
    said=/private/var/db/tb321fu-personas
    /bin/rm -f "$said"
    (umask 077 && exec /usr/bin/log show --info --start "$(/bin/date -r "$boot" '+%Y-%m-%d %H:%M:%S')" \
        --style compact --predicate 'process == "usermanagerd"' >"$said" 2>&1) &
    bounded "$!" 40
    rc=$?
    note "personas: $(/usr/bin/awk -v rc="$rc" '
        !/^[^[]*usermanagerd\[/ { next }
        { all++ }
        /Loaded persona manifest version/ { loaded++ }
        /Failed to load persona manifest: Failed to/ { failed++ }
        /No personas for user/ { made++ }
        END { printf "read %d, not read %d, made anew %d, of %d messages, log show rc %d", loaded, failed, made, all,
                  rc }' "$said")"
    /bin/rm -f "$said"
}

deletion_note() {
    said=/private/var/db/tb321fu-deletions
    /bin/rm -f "$said"
    (umask 077 && exec /usr/bin/log show --start "$(/bin/date -r "$boot" '+%Y-%m-%d %H:%M:%S')" --style compact \
        --predicate 'process BEGINSWITH "containermanager"' >"$said" 2>&1) &
    bounded "$!" 108
    rc=$?
    note "container deletions: $(/usr/bin/awk -v rc="$rc" '
        !/^[^[]*containermanager[^[]*\[/ { next }
        { all++ }
        !/deleting|DELETED:/ { next }
        { sub(/^[^[]*\[[^]]*\] */, ""); gsub(/\/Users\/[^\/]*/, "~")
          if (++count < 3) row = row "; " substr($0, 1, 150) }
        END { printf "%d of %d messages, log show rc %d%s", count, all, rc, row }' "$said")"
    /bin/rm -f "$said"
}

memory_notes() {
    data_note
    note "swap: $(/usr/bin/vm_stat | /usr/bin/awk -F: '
        /^Pages (stored in|occupied by) compressor|^Swap(ins|outs)/ { gsub(/[ .]/, "", $2)
            printf "%s%s %s", count++ ? ", " : "", $1, $2 }')$(/bin/ls -l /private/var/vm 2>&1 | /usr/bin/awk '
        NF > 8 { printf "; %s %d MiB", $NF, $5 / 1048576; next }
        !/^total/ { printf "; %s", $0 }')"
    note "processor time: $(/bin/ps -axwwo time=,comm= | /usr/bin/awk '
        { split($1, part, ":"); sub(/^ *[^ ]+ +/, ""); sub(/.*\//, ""); used[$0] += 60 * part[1] + part[2] }
        END { for (name in used) printf "%d s %s\n", used[name], name | "/usr/bin/sort -rn" }' |
        /usr/bin/sed -n 1,10p | /usr/bin/paste -s -d , -)"
}

file_note() {
    found=/private/var/db/tb321fu-files
    (umask 077 && exec /usr/sbin/taskpolicy -b /usr/bin/find -x /System/Volumes/Data -type f -size +64M \
        -newermt "$(/bin/date -r "$boot" '+%Y-%m-%d %H:%M:%S')" -exec /usr/bin/stat -f '%b %N' {} \; \
        >"$found" 2>/dev/null) &
    bounded "$!" 20
    rc=$?
    note "new files over 64 MiB: $(/usr/bin/awk -v rc="$rc" -v top=/System/Volumes/Data '
        index($2, top "/") != 1 { next }
        { size = $1 / 2048; sub(/^[0-9]+ /, ""); path = substr($0, length(top) + 1)
          count = split(path, part, "/"); folder = ""
          for (n = 2; n < count && n < 6; n++) folder = folder "/" part[n]
          if (path ~ /^\/Users\//) folder = "/Users"
          if (path ~ /^\/private\/var\/folders\//) folder = "/private/var/folders"
          if (path ~ /^\/private\/tmp\//) folder = "/private/tmp"
          if (folder == "") folder = "/"
          used[folder] += size; files++ }
        END { printf "%d with find rc %d\n", files, rc; fflush()
              for (folder in used) printf "%d MiB in %s\n", used[folder], folder | "/usr/bin/sort -rn" }' "$found" |
        /usr/bin/sed -n 1,7p | /usr/bin/paste -s -d , -)"
    /bin/rm -f "$found"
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
noted=1
count=$(($(/usr/bin/grep -c '^boot ' "$file" 2>/dev/null) + 1))
session=$(/usr/sbin/sysctl -n kern.bootsessionuuid)
if ! /usr/bin/grep -qs "^boot [0-9]* $session " "$file"; then
    printf 'boot %d %s %s\n' "$count" "$session" "$(/bin/date '+%Y-%m-%d %H:%M:%S')" >>"$file"
    /bin/sync
    noted=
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
if [ -z "$noted" ]; then
    case $arguments in *" tb321fu-kick=1 "*) kick_notes & ;; esac
    case $arguments in *" tb321fu-dock=1 "*) dock_again & ;; esac
    case $arguments in *" tb321fu-stress=1 "*) stress_notes & ;; esac
    login_notes &
    {
        wait_until 110
        stall_notes
        wait_until 180
        store_notes
        crash_notes
        tile_note
        container_note
        case $arguments in
        *" tb321fu-heat-test="*) ;;
        *)
            persona_note
            deletion_note
            ;;
        esac
        wait_until 430
        memory_notes
        case $arguments in
        *" fb-turn="* | *" tb321fu-heat-test="*) ;;
        *)
            wait_until 454
            file_note
            ;;
        esac
    } &
fi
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
