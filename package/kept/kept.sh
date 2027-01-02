# SPDX-License-Identifier: GPL-2.0-or-later
arguments=" $(/usr/sbin/sysctl -n kern.bootargs) "
last=780 long=
case $arguments in *" tb321fu-long="*) ;; *) /bin/rm -f /private/var/db/tb321fu-traffic /private/var/db/tb321fu-traffic.routes ;; esac
case $arguments in
*" tb321fu-tour=2 "*) ends= ;;
*" tb321fu-tour=3 "* | *" tb321fu-tour=5 "*) ends=-r ;;
*" tb321fu-tour=4 "*) ends=-h ;;
*" tb321fu-tour=6 "*) ends=-r last=1570 ;;
*" tb321fu-long=3600 "*) ends=-r last=3600 long=yes ;;
*" tb321fu-long=4500 "*) ends=-r last=4500 long=yes ;;
*) exit 0 ;;
esac
case $arguments in *" tb321fu-desk-end=1 "*) last=570 ;; esac
case $arguments in *" tb321fu-tools=1 "*) last=460 ;; *" tb321fu-tools=2 "*) last=1080 ;; esac
file=/Users/Shared/tb321fu-kept load=/Users/Shared/tb321fu-load

say() {
    printf 'tb321fu kept: %.200s\n' "$*" >/dev/console
}

note() {
    /usr/sbin/sysctl kern.tb321fu_note="$(printf '%.470s' "kept, $*")" >/dev/null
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
            const x = ((thread.threadState || {}).x || []).map((one) => BigInt(one.value || 0).toString(16))
            if (!/^libdispatch/.test(frames[0])) {
                const words = Object.entries(report.asi || {}).map(([image, texts]) =>
                    `${short(image, 20)}: ${[].concat(texts).join(" | ")}`).join("; ")
                    .replace(/\/Users\/[^ \t\r\n";]*/g, "~").replace(/[\w.+-]+@[\w-]+\.[\w.-]+/g, "~")
                const trap = exception.signal === "SIGTRAP"
                return !words && !trap ? lines : [...lines, `${name} said ${short(words || "nothing", 180)}${
                    !trap ? "" : x.length ? ["; x0", ...x.slice(0, 9)].join(" ") : ", no registers"}`]
            }
            const told = [].concat((report.asi || {})["libdispatch.dylib"] || "nothing").join(" | ")
            const said = `${name} said ${short(told, 140)}`
            const under = stack.map((frame, place) => place > 5 && /^libdispatch/.test(from(frame)) ?
                `${place} ${at(frame, 44)}` : "").filter(Boolean).join("; ") || "none"
            const list = under.length > 310 ? `${under.slice(0, 304)}; more` : under
            lines.push(`${name}, libdispatch below, of ${stack.length} frames: ${list}`)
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

log_tools() {
    /bin/cat <<'TOOLS'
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
    const place = (row) => `${/kit$/i.test(row.subsystem) ? "WidgetKit " : ""}${short(row.category || "none", 16)}`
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
    const fixedOf = (row) => String(row.formatString || "")
        .replace(/%(\{[^}]*\})?[-+ #0-9.*]*[hlqLztj]*[@a-zA-Z]/g, "")
    const spoken = (text) => text.replace(/[^a-z]/gi, "").length > 7
    function kindsOf(rows, label, textOf, codeOf = () => "") {
        const kinds = new Map()
        for (const row of rows) {
            const said = textOf(row), from = label(row), fixed = fixedOf(row)
            const kind = [from, codeOf(row), spoken(fixed) ? fixed :
                said.replace(/com\.apple\.[\w.-]+|[\d#]+/g, "")].join(" ")
            const known = kinds.get(kind) || { said, place: from, from: row.at, times: 0 }
            known.times++
            known.to = row.at
            kinds.set(kind, known)
        }
        return [...kinds.values()]
    }
    const told = (kinds) => kinds.map((one) => `; ${one.from}${one.to > one.from ? `-${one.to}` : ""} s x${
        one.times} ${one.place}: ${short(one.said, 66)}`).join("")
    function tell(name, kinds, most) {
        const shown = kinds.slice(0, most).sort((one, two) => one.from - two.from)
        console.log(`+ ${name} ${shown.length} of ${kinds.length}${told(shown.slice(0, 3))}`)
        for (let at = 3; at < shown.length; at += 3) {
            console.log(`+ ${name} go on${told(shown.slice(at, at + 3))}`)
        }
    }
    const codeText = (row) => codes(String(row.eventMessage || "")).replace(/^no code$/, "").slice(0, 44)
    const fixedText = (row) => {
        const code = codeText(row), text = spoken(fixedOf(row)) ? row.formatString : "no fixed text"
        return code ? `${short(text, 64 - code.length)}, ${code}` : text
    }
    function read(path, boot) {
        const text = $.NSString.stringWithContentsOfFileEncodingError(path, 5, null)
        const lines = text.isNil() ? [] : ObjC.unwrap(text).split("\n")
        const rows = lines.map(parsed).filter((row) => row.messageType)
        for (const row of rows) {
            const stamp = String(row.timestamp).replace(" ", "T").replace(/\.\d+/, "").replace(/(\d\d)$/, ":$1")
            row.at = Math.round(Date.parse(stamp) / 1000 - Number(boot))
        }
        return rows
    }
TOOLS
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

dock_log() {
    /bin/rm -f "$1.text"
    (umask 077 && exec /usr/bin/osascript -l JavaScript -e "$(log_tools)" -e '
        function resolved(rows) {
            const open = new Map(), all = []
            for (const row of rows) {
                if (/^STARTING RESOLUTION/.test(row.formatString)) {
                    open.set(row.threadID, { at: row.at, image: row.senderImagePath, steps: new Map() })
                    all.push(open.get(row.threadID))
                }
                const one = open.get(row.threadID)
                if (one && one.image === row.senderImagePath && row.at - one.at < 5) {
                    const kind = `${fixedOf(row)} ${codeText(row)}`
                    one.steps.delete(kind)
                    one.steps.set(kind, short(fixedText(row), 84))
                }
            }
            return all
        }
        function ways(all) {
            const kinds = new Map()
            for (const one of all) {
                const key = [...one.steps.keys()].sort().join("|")
                kinds.set(key, { ...(kinds.get(key) || one), times: ((kinds.get(key) || {}).times || 0) + 1 })
            }
            const list = [...kinds.values()].sort((one, two) => two.times - one.times), usual = list[0]
            const apart = (one, two) => [...one.steps].filter((step) => !two.steps.has(step[0])).map((step) => step[1])
            const some = (texts) => `${texts.length}${texts.slice(-3).map((text) => `; ${text}`).join("")}`
            console.log(`+ bookmarks ${all.length} in ${list.length} ways`)
            for (const one of [usual, ...list.slice(1).slice(-3)].filter(Boolean)) {
                console.log(`+ bookmark way x${one.times} at ${one.at} s ends: ${some([...one.steps.values()])}`)
                if (one !== usual) {
                    console.log(`+ bookmark way x${one.times} at ${one.at} s alone has ${some(apart(one, usual))}`)
                    console.log(`+ bookmark way x${one.times} at ${one.at} s lacks ${some(apart(usual, one))}`)
                }
            }
        }
        function run(given) {
            const rows = read(given[0], given[1]), own = rows.filter((row) => program(row) === "Dock")
            const others = rows.filter((row) => !/^(Dock|osascript|sudo|launchctl|log|kernel)$/.test(program(row)))
            console.log(`+ ${own.length} messages of the Dock, ${others.length} of others on Safari`)
            const all = resolved(own), images = all.map((one) => one.image)
            ways(all)
            const left = own.filter((row) => !images.includes(row.senderImagePath))
            const about = (row) => /placeholder|bookmark|url|tile|icon|image|binding/i.test(fixedOf(row))
            const from = (row) => short(program(row), 20), kinds = (list) => kindsOf(list, from, fixedText, codeText)
            tell("kinds", [...kinds(left.filter(about)), ...kinds(left.filter((row) => !about(row)))], 12)
            tell("others", kinds(others), 6)
        }' "$1" "$boot" >"$1.text" 2>&1) &
    bounded "$!" 20
    note "dock log: log stream rc $2, reader rc $?"
    /usr/bin/sed -n 's/^+ //p' "$1.text" | while IFS= read -r line; do note "dock log: $line"; done
    /bin/rm -f "$1.text"
}

dock_cache() {
    folder=$(/usr/bin/sudo -n -H -u "#$1" /usr/bin/getconf DARWIN_USER_CACHE_DIR 2>/dev/null)
    cache=${folder%/}/com.apple.dock.iconcache
    case $folder in
    /*) ;;
    *)
        echo 'no folder'
        return
        ;;
    esac
    if [ ! -f "$cache" ]; then
        echo none
        return
    fi
    /usr/bin/stat -f '%z bytes of %Sm' -t '%m-%d %H:%M' "$cache"
    if [ "$2" = remove ]; then
        /bin/rm -f "$cache"
        [ -e "$cache" ] || echo ', removed'
    fi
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
    log=/private/var/db/tb321fu-dock-stream
    /bin/rm -f "$log"
    (umask 077 && exec /usr/bin/log stream --timeout 30 --level debug --style ndjson \
        --predicate 'process == "Dock" OR eventMessage CONTAINS "Safari"' >"$log" 2>/dev/null) &
    stream=$!
    /bin/sleep 3
    pid=$(/usr/bin/pgrep -o -x -u "$user" Dock)
    [ -z "$pid" ] || kill -STOP "$pid"
    icons=$(dock_cache "$user" remove | /usr/bin/tr -d '\n')
    [ -z "$pid" ] || kill -KILL "$pid"
    while [ "$waited" -lt 20 ]; do
        /bin/sleep 1
        waited=$((waited + 1)) fresh=$(/usr/bin/pgrep -o -x -u "$user" Dock)
        [ -z "$fresh" ] || [ "$fresh" = "$pid" ] || break
    done
    /bin/sleep 5
    note "dock restart: before $before; pid ${pid:-none} to ${fresh:-none}, $waited s; after $(dock_ask "$user")"
    note "dock icons: before $icons; after $(dock_cache "$user" read)"
    bounded "$stream" 40
    streamed=$?
    dock_log "$log" "$streamed"
    /bin/rm -f "$log"
}

cpu_note() {
    note "cpu to $(($(/bin/date +%s) - boot)) s: $(/bin/ps -axwwo pri=,time=,utime=,ucomm= | /usr/bin/awk '
        { priority = $1; split($2, part, ":"); used = 60 * part[1] + part[2]; split($3, part, ":")
          sub(/^ *[^ ]+ +[^ ]+ +[^ ]+ +/, ""); sub(/ +$/, "")
          printf "%.1f %s %.1f %.1f %d\n", used, $0, used, 60 * part[1] + part[2], priority }' | /usr/bin/sort -rn |
        /usr/bin/sed -n '1,15s/^[^ ]* //p' | /usr/bin/paste -s -d , -)"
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
    (umask 077 && exec /usr/bin/osascript -l JavaScript -e "$(log_tools)" -e '
        const within = (row) => /^com\.apple\.(chrono|widgetkit)$/i.test(row.subsystem)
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
            const kindsIn = (list) => kindsOf(list, place, (row) => plain(row.eventMessage, names))
            const wrong = own.filter(failed), bad = kindsIn(wrong)
            console.log(`+ failed ${wrong.length} in ${bad.length} kinds${told(bad.slice(0, 3))}`)
            const about = says(/descriptor|extension|stale|\bfresh|up.to.date|unchanged|discover/i)
            const asking = says(new RegExp("reload|refresh|request|fetch|launch|quer(y|i)|receiv|respon[sd]|" +
                "repl(y|ied)|complet|finish|succe|\\bgot\\b|cancel|invalidat", "i"))
            const fine = own.filter((row) => !failed(row)), near = kindsIn(fine.filter(about))
            const far = kindsIn(fine.filter((row) => !about(row) && asking(row)))
            tell("kinds", [...near, ...far], 12)
            console.log(`+ last${first.slice(-3).map((row) => `; ${row.at} s ${place(row)}: ${
                short(plain(row.eventMessage, names), 84)}`).join("")}`)
        }
        function run(given) {
            const rows = read(given[0], given[1])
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

safari_page() {
    /bin/cat <<'PAGE'
    <!doctype html>
    <title>tb321fu</title>
    <style>
    body { margin: 0; display: flex; background: #000 }
    body > * { width: 33.4vw; height: 100vh }
    div { background: #00f }
    i { display: block; width: 20vw; height: 20vw; background: #fff; animation: fall 2s linear infinite alternate }
    @keyframes fall { to { transform: translateY(60vh) } }
    </style>
    <div><i></i></div>
    <canvas id="flat"></canvas>
    <canvas id="deep"></canvas>
    <script>
    const flat = document.getElementById("flat").getContext("2d")
    const deep = document.getElementById("deep").getContext("webgl")
    let turn = 0
    function draw() {
        turn++
        flat.fillStyle = "#0a0"
        flat.fillRect(0, 0, 300, 150)
        flat.fillStyle = "#fff"
        flat.fillRect(turn % 280, 60, 20, 20)
        if (!deep || deep.isContextLost()) {
            document.getElementById("deep").style.background = "#f00"
        } else {
            deep.clearColor(0, 0.6 + 0.3 * Math.sin(turn / 30), 0, 1)
            deep.clear(deep.COLOR_BUFFER_BIT)
        }
        requestAnimationFrame(draw)
    }
    draw()
    </script>
PAGE
}

safari_seen() {
    /bin/ps -axwwo pid=,stat=,comm= | /usr/bin/awk -v at="$(($(/bin/date +%s) - boot))" '
        { pid = $1; state = $2; sub(/.*\//, "") }
        $0 == "Safari" || /^com\.apple\.WebKit\./ { sub(/^com\.apple\.WebKit\./, ""); print at, pid, state, $0 }
        END { print at, "end" }'
}

safari_opens() {
    /sbin/dmesg | LC_ALL=C /usr/bin/sed -E -n \
        's/.*tb321fu gpu: metal (open [0-9]|client |clients, |calls, )/\1/p'
}

safari_window() {
    said=/private/var/db/tb321fu-window
    /bin/rm -f "$said"
    (umask 077 && exec /bin/launchctl asuser "$1" /usr/bin/sudo -n -H -u "#$1" /usr/bin/osascript -l JavaScript -e '
        ObjC.import("AppKit")
        const apps = ObjC.unwrap($.NSRunningApplication.runningApplicationsWithBundleIdentifier("com.apple.Safari"))
        const pids = apps.map((app) => Number(app.processIdentifier))
        const own = (option) => ObjC.deepUnwrap(ObjC.castRefToObject($.CGWindowListCopyWindowInfo(option, 0)))
            .filter((one) => pids.includes(one.kCGWindowOwnerPID) && one.kCGWindowLayer === 0)
        const shown = own(1).map((one) => one.kCGWindowBounds).sort((one, two) => two.Width - one.Width)
        const size = shown.length ? `, the widest ${Math.round(shown[0].Width)} by ${Math.round(shown[0].Height)}` : ""
        const state = apps.map((app) => `${app.isFinishedLaunching ? "" : "not "}launched, ${
            app.isActive ? "" : "not "}in front${app.isHidden ? ", hidden" : ""}`).join(", ")
        console.log(`- ${apps.length} running${state ? `, ${state}` : ""}, windows ${own(0).length}, on screen ${
            shown.length}${size}`)' >"$said" 2>&1) &
    bounded "$!" 15
    printf 'rc %d%s' "$?" "$(/usr/bin/sed -n 's/^- /, /p' "$said" | /usr/bin/tr -d '\n')"
    /bin/rm -f "$said"
}

safari_log() {
    said=/private/var/db/tb321fu-safari-log
    browser='process == "Safari" OR process BEGINSWITH "com.apple.WebKit"'
    about='eventMessage CONTAINS "WebK" OR eventMessage CONTAINS "Safari" OR eventMessage CONTAINS "GPUBundles"'
    /bin/rm -f "$said" "$said.text"
    from=$(/bin/date -r "$1" '+%Y-%m-%d %H:%M:%S')
    shift
    (umask 077 && exec /usr/bin/log show --info --start "$from" --style ndjson \
        --predicate "$browser OR (eventMessage CONTAINS \"deny(\" AND ($about))" >"$said" 2>/dev/null) &
    bounded "$!" 40
    shown=$?
    (umask 077 && exec /usr/bin/osascript -l JavaScript -e "$(log_tools)" -e '
        const kit = (row) => short(program(row).replace("com.apple.WebKit.", ""), 20)
        function target(text) {
            return text.includes("/Library/GPUBundles") ? "GPUBundles" :
                /^\/(System|usr|Library)\//.test(text) ? short(text.split("/").slice(0, 4).join("/"), 50) :
                text.startsWith("/") ? "another path" :
                /^(com\.apple\.[\w.-]+|[A-Z][A-Za-z0-9]+)$/.test(text) ? short(text, 50) : "other"
        }
        function refusals(found, names) {
            const kernel = found.filter((row) => program(row) === "kernel"), rows = kernel.length ? kernel : found
            const counts = new Map()
            for (const row of rows) {
                const said = String(row.eventMessage).match(/([\w.-]+)\((\d+)\) deny\(\d+\) ([\w*-]+)\s*(\S*)/)
                const kind = !said ? "unread" :
                    `${names.get(said[2]) || said[1].replace("com.apple.WebKit.", "")} ${said[3]} ${target(said[4])}`
                counts.set(kind, (counts.get(kind) || 0) + 1)
            }
            const drivers = [...counts].filter((one) => one[0].endsWith("GPUBundles"))
            const list = [...drivers, ...[...counts].filter((one) => !one[0].endsWith("GPUBundles"))
                .sort((one, two) => two[1] - one[1])].slice(0, 8).map((one) => `; x${one[1]} ${one[0]}`)
            const sum = drivers.reduce((all, one) => all + one[1], 0)
            console.log(`+ sandbox ${rows.length} refusals in ${counts.size} kinds, GPUBundles ${sum}`)
            for (let at = 0; at < list.length; at += 4) {
                console.log(`+ sandbox${list.slice(at, at + 4).join("")}`)
            }
        }
        function run(given) {
            const rows = read(given[0], given[1]), refused = (row) => /deny\(\d+\)/.test(row.eventMessage)
            refusals(rows.filter(refused), new Map(given.slice(2).map((one) => one.split(":"))))
            const own = rows.filter((row) => /^(Safari$|com\.apple\.WebKit)/.test(program(row)) && !refused(row))
            const counts = new Map()
            for (const row of own) {
                counts.set(kit(row), (counts.get(kit(row)) || 0) + 1)
            }
            const list = [...counts].map((one) => `${one[0]} ${one[1]}`)
            console.log(`+ messages ${own.length}: ${list.slice(0, 8).join(", ") || "none"}; errors ${
                own.filter(failing).length}`)
            const driver = (row) => /nmv2|NM-V2/.test(row.eventMessage)
            const drawing = (row) => /gpu|metal|webgl|\bangle\b|iosurface/i.test(fixedOf(row))
            const ending = (row) => /crash|terminat|jetsam|exit|unresponsive|invalid/i.test(fixedOf(row))
            const refusing = (row) => /nmv2-err/.test(row.eventMessage), lines = own.filter(driver)
            tell("driver", [lines.filter(refusing), lines.filter((row) => !refusing(row))].flatMap((part) =>
                kindsOf(part, kit, (row) => plain(row.eventMessage, []))), 3)
            const rest = own.filter((row) => !driver(row)), other = (row) => !drawing(row) && !ending(row)
            const order = [rest.filter((row) => failing(row) && drawing(row)), rest.filter(ending),
                rest.filter((row) => !failing(row) && drawing(row) && !ending(row)),
                rest.filter((row) => failing(row) && other(row))]
            tell("kinds", order.flatMap((part) => kindsOf(part, kit, fixedText, codeText)), 12)
        }' "$said" "$boot" "$@" >"$said.text" 2>&1) &
    bounded "$!" 20
    note "safari: log show rc $shown, reader rc $?"
    /usr/bin/sed -n 's/^+ //p' "$said.text" | while IFS= read -r line; do note "safari $line"; done
    /bin/rm -f "$said" "$said.text"
}

safari_notes() {
    page=/Users/Shared/tb321fu-page.html seen=/private/var/db/tb321fu-seen
    wait_until 408
    user=$(/usr/bin/stat -f %u /dev/console)
    case $user in
    '' | 0)
        note 'safari: no user at the console'
        return
        ;;
    esac
    /bin/rm -f "$page" "$seen" "$seen.open" "$seen.page" "$seen.metal"
    safari_page >"$seen.page"
    /bin/chmod 644 "$seen.page"
    /bin/mv "$seen.page" "$page"
    safari_seen >"$seen"
    { safari_opens && echo begin; } >"$seen.metal"
    turns=0
    wait_until 410
    opened=$(/bin/date +%s)
    (umask 077 && exec /bin/launchctl asuser "$user" /usr/bin/sudo -n -H -u "#$user" \
        /usr/bin/open -b com.apple.Safari "$page" >"$seen.open" 2>&1) &
    asked=$!
    while [ "$(($(/bin/date +%s) - boot))" -lt 440 ]; do
        safari_seen >>"$seen"
        turns=$((turns + 1))
        [ "$((turns % 5))" != 0 ] || safari_opens >>"$seen.metal"
        /bin/sleep 1
    done
    bounded "$asked" 1
    note "safari: open rc $?$(/usr/bin/sed -n 's/.*Domain=\([A-Za-z.]*\) Code=\(-*[0-9]*\).*/, \1 \2/p' "$seen.open" |
        /usr/bin/sed -n 1p); window: $(safari_window "$user")"
    note "safari processes: $(/usr/bin/awk '
        $2 == "end" { last = $1; next }
        !($2 in first) { first[$2] = $1; order[++count] = $2 }
        { till[$2] = $1; state[$2] = $3; name[$2] = $4 }
        END { for (n = 1; n <= count; n++) { pid = order[n]
                  row = row "; " name[pid] " " pid " " state[pid] " from " first[pid] " s"
                  if (till[pid] < last) { ended++; row = row " to " till[pid] " s" } }
              printf "%d seen, %d ended%s", count, ended, row }' "$seen")"
    safari_opens >>"$seen.metal"
    note "safari metal: $(LC_ALL=C /usr/bin/awk -v list="$seen" '
        BEGIN { while ((getline line < list) > 0) { split(line, part, " "); if (part[2] != "end") ours[part[2]] = 1 } }
        $1 == "open" { number = $2; sub(/^open [0-9]+ /, ""); sub(/, resolver.*/, "")
            if (!(number in opens)) opens[number] = $0; next }
        $1 == "client" {
            pid = $0; sub(/.* pid /, "", pid); sub(/ .*/, "", pid)
            if (pid in ours) { sub(/.*submits /, "submits "); sub(/, last.*/, ""); client[pid] = $0 }; next }
        $1 == "clients," { sub(/^clients, /, ""); all = $0; logged = $NF; next }
        $1 == "begin" { before = logged; next }
        $1 == "calls," { sub(/.*unrecorded /, ""); unknown = $0 }
        END { for (number in opens) if (number + 0 > before + 0) { read++
                  if (opens[number] ~ /^(Safari|com\.apple\.WebK)/) own[opens[number]]++ }
              printf "since 408 s %d opens, %d read", logged - before, read
              for (one in own) printf "; open %s x%d", one, own[one]
              for (pid in client) printf "; %d %s", pid, client[pid]
              printf "; all %s, unrecorded %s", all, unknown }' "$seen.metal")"
    names=$(/usr/bin/awk '$2 != "end" && !told[$2]++ { print $2 ":" $4 }' "$seen")
    set -f
    safari_log "$((opened - 2))" $names
    set +f
    if [ -n "$(/usr/bin/find /Library/Logs/DiagnosticReports /Users/*/Library/Logs/DiagnosticReports -type f \
        \( -name 'Safari-*.ips' -o -name 'com.apple.WebKit*.ips' \) \
        -newermt "$(/bin/date -r "$opened" '+%Y-%m-%d %H:%M:%S')" 2>/dev/null)" ]; then
        crash_notes
    fi
    /bin/rm -f "$page" "$seen" "$seen.open" "$seen.metal"
}

stress_notes() {
    wait_until 240
    { /private/var/ngpu/stress/stress 60 2>&1 || echo "rc $?"; } |
        while IFS= read -r line; do note "stress: $line"; done
}

bad_blocks() {
    /usr/sbin/sysctl -n vm.cs_native4k_stats 2>/dev/null | /usr/bin/awk '
        { for (field = 1; field < NF; field++) if ($field == "bad") found = $(field + 1) }
        END { print found + 0 }'
}

tool_says() {
    LC_ALL=C /usr/bin/awk -v rc="$1" -v name="$2" -v blocks="$3" '
        function told(kind) { return kind " " count[kind] + 0 }
        /^Filtering the log data|^Timestamp |tb321fu note: kept/ { next }
        { line = $0; kind = "" }
        /cs_invalid_page|invalid initial page/ { kind = "pages" }
        kind == "" && /[Ll]aunch refused|[Cc]onstraint/ { kind = "constraints" }
        kind == "" && / amfid\[/ { kind = "amfid" }
        kind == "" && / syspolicyd\[/ { kind = "syspolicyd" }
        kind == "" && /AMFI|MobileFileIntegrity|code signature/ { kind = "AMFI" }
        kind == "" { next }
        {
            sub(/^\[ *[0-9.]+\]: /, "", line)
            sub(/^[0-9-]+ [0-9:.]+ +[A-Za-z]+ +/, "", line)
            sub(/^kernel\[[^]]*\] +(\([^)]*\) +)?/, "", line)
            gsub(/\/Users\/[^\/]*/, "~", line)
            if (seen[line]++) next
            count[kind]++
            if (first == "") first = line
            if (line !~ /[Ii]nvalid|[Rr]efus|[Rr]eject|[Ff]ail|[Dd]en(y|ied)|[Uu]ntrusted|[Ee]rror|[Uu]nrecoverable/ &&
                line !~ /[Kk]illing|bailing|not (valid|permitted|allowed|in trust)/) next
            named = index(line, name) > 0
            if (who == "" || (named && !sure)) { who = kind; first = line; sure = named }
        }
        END {
            by["pages"] = "the page check of the kernel"; by["constraints"] = "the launch constraints"
            by["AMFI"] = "AMFI in the kernel"; by["amfid"] = "amfid"; by["syspolicyd"] = "syspolicyd"
            if (rc == 0) verdict = "not refused"
            else if (rc == 124) verdict = "stopped at its limit"
            else if (rc != 126 && rc != 137 && !(rc > 128 && (sure || blocks > 0))) verdict = "ended by itself"
            else if (sure) verdict = "refused by " by[who]
            else if (blocks > 0) verdict = "refused, the page check found a bad block"
            else if (who != "") verdict = "refused, no line names it, the nearest is of " by[who]
            else verdict = "refused, no line says by whom"
            printf "%s; bad blocks %d; lines: %s, %s, %s, %s, %s; %.110s\n", verdict, blocks, told("pages"),
                told("AMFI"), told("amfid"), told("syspolicyd"), told("constraints"), (first == "" ? "none" : first)
        }'
}

tool_report() {
    for wait in 1 2 3; do
        /bin/sleep 3
        report=$(/usr/bin/find /Library/Logs/DiagnosticReports /Users/*/Library/Logs/DiagnosticReports \
            -name "$1-*.ips" -newer "$said" 2>/dev/null | /usr/bin/sed -n 1p)
        [ -z "$report" ] || break
    done
    [ -n "$report" ] || { echo none; return; }
    /usr/bin/sed -n 's/.*"termination" *: *{\(.*\)/\1/p' "$report" | /usr/bin/sed -n 1p | /usr/bin/awk '{
        for (part = split("namespace indicator", names, " "); part > 0; part--)
            if (match($0, "\"" names[part] "\" *: *\"[^\"]*\"")) {
                text = substr($0, RSTART, RLENGTH); sub(/^"[a-z]*" *: */, "", text); gsub(/"/, "", text)
                said = text (said == "" ? "" : ", " said) } }
        END { print (said == "" ? "with no reason" : said) }'
}

tool_mark() {
    (umask 077 && : >"$said" && : >"$said.out" && : >"$said.log")
    begun=$(/bin/date '+%Y-%m-%d %H:%M:%S') newest=$(/sbin/dmesg | /usr/bin/tail -n 1) blocks=$(bad_blocks)
}

tool_logs() {
    /bin/sleep 3
    /usr/bin/log show --info --debug --start "$begun" --style compact --predicate "process == 'amfid' OR $(
        )(process == 'syspolicyd' AND eventMessage CONTAINS '$1') OR (process == 'kernel' AND $(
        )(senderImagePath CONTAINS 'MobileFileIntegrity' OR eventMessage CONTAINS 'AMFI' OR $(
        )eventMessage CONTAINS 'CODE SIGNING' OR eventMessage CONTAINS 'code signature'))" >"$said.log" 2>/dev/null &
    bounded "$!" 15
    shown=$?
    /sbin/dmesg | seen=$newest LC_ALL=C /usr/bin/awk '
        { lines[++count] = $0 }
        ENVIRON["seen"] != "" && $0 == ENVIRON["seen"] { count = 0 }
        END { for (line = 1; line <= count; line++) print lines[line] }' | /bin/cat - "$said.log" >"$said"
}

tool_note() {
    changed=$(/usr/bin/cmp -l "$3" "$2" 2>/dev/null) || [ $? = 1 ] || changed='not read'
    case $changed in 'not read') ;; *) changed=$(printf '%s' "$changed" | /usr/bin/grep -c .) ;; esac
    /bin/sleep 2
    tool_mark
    (exec "$2" --version >"$said.out" 2>&1 </dev/null) &
    bounded "$!" 20
    rc=$? report=
    [ "$ran" -lt 20 ] || rc=124
    blocks=$(($(bad_blocks) - blocks))
    [ "$rc" = 0 ] || report=", crash report $(tool_report "$1")"
    tool_logs "$1"
    note "tools: $1, bytes changed $changed, rc $rc, log show rc $shown, $(
        /usr/bin/sed -n -e '1s/^.*: line [0-9]*: .*: //' -e 1p "$said.out" | /usr/bin/cut -c 1-40)$report; $(
        tool_says "$rc" "$1" "$blocks" <"$said")"
}

tools_notes() {
    own=/private/var/ngpu/tools copies=/private/var/db/tb321fu-tools said=/private/var/db/tb321fu-tools-said
    /bin/rm -rf /private/var/db/tb321fu-tools
    /bin/mkdir -m 755 "$copies"
    for copy in same page sign; do /bin/cp "$own/gnumake" "$copies/gnumake-$copy"; done
    printf N | /bin/dd of="$copies/gnumake-page" bs=1 seek=128426 conv=notrunc 2>/dev/null
    printf n | /bin/dd of="$copies/gnumake-sign" bs=1 seek=186985 conv=notrunc 2>/dev/null
    wait_until 180
    tool_note gnumake "$own/gnumake" "$own/gnumake"
    for copy in same page sign; do tool_note "gnumake-$copy" "$copies/gnumake-$copy" "$own/gnumake"; done
    tool_note llvm-cxxfilt "$own/llvm-cxxfilt" "$own/llvm-cxxfilt"
    /bin/rm -rf /private/var/db/tb321fu-tools
    /bin/rm -f "$said" "$said.out" "$said.log"
}

clt_sum() {
    [ ! -s "$1" ] || /usr/bin/openssl dgst -sha256 -r "$1" 2>/dev/null | /usr/bin/cut -c 1-64
}

clt_line() {
    /usr/bin/sed -n 1p "$1" | /usr/bin/sed 's#/Users/[^/ ]*#~#g' | /usr/bin/cut -c "1-$2"
}

clt_fetch() {
    told='was there'
    if [ "$(clt_sum "$held/$1")" != "$3" ]; then
        (umask 077 && exec /usr/bin/curl -sS -f --proto =https --connect-timeout 20 --max-time 420 -C - -o "$held/$1" \
            -w '%{http_code} %{size_download} %{speed_download} %{time_total}\n' "$source/$1" \
            >"$said" 2>&1 </dev/null) &
        bounded "$!" 430
        rc=$?
        if [ "$rc" != 0 ]; then
            note "clt: $1 not fetched, curl rc $rc, $(clt_line "$said" 120)"
            [ "$rc" != 33 ] || /bin/rm -f "$held/$1"
            return 1
        fi
        told=$(/usr/bin/awk 'NF == 4 { printf "%d B in %d s, %.1f MB/s", $2, $4, $3 / 1000000 }' "$said")
    fi
    sum=$(clt_sum "$held/$1")
    if [ "$sum" != "$3" ]; then
        note "clt: $1 is another file, $(/usr/bin/stat -f %z "$held/$1") of $2 B, sha256 $(
            echo "$sum" | /usr/bin/cut -c 1-16)"
        /bin/rm -f "$held/$1"
        return 1
    fi
    /usr/sbin/pkgutil --check-signature "$held/$1" >"$said" 2>&1 </dev/null &
    bounded "$!" 60
    rc=$? status=$(/usr/bin/sed -n 's/^ *Status: *//p' "$said" | /usr/bin/cut -c 1-80)
    note "clt: $1, $told, sha256 right, signature rc $rc, ${status:-no status}"
    [ "$rc" = 0 ]
}

clt_unpack() {
    /bin/rm -rf "/private/var/db/tb321fu-clt/${1%.pkg}"
    /usr/sbin/pkgutil --expand-full "$held/$1" "$held/${1%.pkg}" >"$said" 2>&1 </dev/null &
    bounded "$!" 300
    rc=$?
    [ "$rc" != 0 ] || [ ! -d "$held/${1%.pkg}/Payload/Library/Developer/CommandLineTools" ] || return 0
    note "clt: $1 not unpacked, rc $rc, $(clt_line "$said" 120)"
    return 1
}

clt_other() {
    /bin/ls -A "$clt" 2>/dev/null | /usr/bin/grep -v -x -F .beta
}

clt_install() {
    /bin/rm -rf /Library/Developer/CommandLineTools.tb321fu /private/var/db/tb321fu-clt/CLTools_Executables \
        /private/var/db/tb321fu-clt/CLTools_macOSNMOS_SDK
    room=$(/bin/df -m /private/var | /usr/bin/awk 'NR == 2 { print $4 }')
    if [ "${room:-0}" -lt 8192 ]; then
        note "clt: ${room:-no} MiB free, 8192 wanted"
        return 1
    fi
    /bin/mkdir -p -m 700 "$held"
    until [ -n "$(/usr/sbin/ipconfig getoption en0 lease_time 2>/dev/null)" ]; do
        if [ "$(($(/bin/date +%s) - boot))" -ge 300 ]; then
            note 'clt: no lease at 300 s'
            return 1
        fi
        /bin/sleep 2
    done
    clt_fetch "$tools" 355046523 79e98a9a124171de68b51f0bad7ae9fef2dd285a556d9ca54a6177db7bb9608e || return 1
    clt_fetch "$macos" 72008211 c83c0a30f02c70b1b36bc0b82aa8216ae8e0fb51fd768ce09072d7a1d4b356ec || return 1
    since=$(/bin/date +%s)
    clt_unpack "$tools" && clt_unpack "$macos" || return 1
    /bin/mkdir -p /Library/Developer &&
        /bin/mv "$held/${tools%.pkg}/Payload/Library/Developer/CommandLineTools" "$fresh" &&
        /bin/mv "$held/${macos%.pkg}/Payload/Library/Developer/CommandLineTools/SDKs" "$fresh/SDKs" &&
        /bin/ln -s MacOSX27.3.sdk "$fresh/SDKs/MacOSX.sdk" &&
        echo '27.3 142-28105' >"$fresh/.tb321fu" && /bin/sync
    rc=$?
    if [ -n "$(clt_other)" ]; then
        note 'clt: other tools came meanwhile, left as they are'
        return 1
    fi
    if [ "$rc" = 0 ] && [ -L "$clt/.beta" ] && [ ! -L "$fresh/.beta" ]; then
        /bin/cp -RP "$clt/.beta" "$fresh/.beta" || rc=1
    fi
    if [ "$rc" = 0 ] && [ -e "$clt" ]; then
        /bin/mv "$clt" "$held/before" || rc=1
    fi
    if [ "$rc" = 0 ] && { ! /bin/mv "$fresh" "$clt" || [ ! -s "$clt/.tb321fu" ]; }; then
        rc=1
        [ -e "$clt" ] || [ ! -e "$held/before" ] || /bin/mv "$held/before" "$clt"
    fi
    note "clt: unpacked, rc $rc, $(/usr/bin/find "$clt" 2>/dev/null | /usr/bin/grep -c .) files, $(
        /usr/bin/du -sm "$clt" 2>/dev/null | /usr/bin/cut -f 1) MiB, $(($(/bin/date +%s) - since)) s; $(
        /bin/df -m /private/var | /usr/bin/awk 'NR == 2 { print $4 }') MiB free"
    [ "$rc" = 0 ] || return 1
    if [ -e "$held/before" ]; then
        /bin/rm -f "$held/before/.beta"
        if ! /bin/rmdir "$held/before"; then
            /bin/mv "$held/before" "/Library/Developer/CommandLineTools.before.$(/bin/date +%s)" || return 0
            note 'clt: the folder from before was not empty, it is kept beside the new one'
        fi
    fi
    /bin/rm -rf /private/var/db/tb321fu-clt
}

clt_run() {
    label=$1 limit=$2
    shift 2
    tool_mark
    (cd "$work" && exec /bin/launchctl asuser "$user" /usr/bin/sudo -n -H -u "#$user" /usr/bin/time -l "$@" \
        >"$said.out" 2>&1 </dev/null) &
    bounded "$!" "$limit"
    rc=$?
    if [ "$ran" -ge "$limit" ]; then
        rc=124
        /usr/bin/pkill -9 -u "$user" -f "$clt/usr/bin/|$work/"
    fi
    blocks=$(($(bad_blocks) - blocks))
    line=$(clt_line "$said.out" 70)
    cost=$(/usr/bin/awk -v real="$ran" '$2 == "real" { real = $1 } /maximum resident set size/ { most = $1 }
        END { printf "%.1f s, %d MiB", real, most / 1048576 }' "$said.out")
    [ "$rc" != 0 ] || return 0
    tool_logs "$label"
    note "clt: $label rc $rc, $cost, $line; $(tool_says "$rc" "$label" "$blocks" <"$said")"
    return 1
}

clt_sources() {
    /bin/rm -rf /Users/Shared/tb321fu-clt
    /bin/mkdir -m 755 "$work" || return 1
    printf '%s\n' '#include <stdio.h>' 'int main(void) { printf("clt c %d\n", 6 * 7); return 0; }' >"$work/clt.c"
    printf '%s\n' 'import Foundation' 'print("clt swift \(6 * 7), \(ProcessInfo.processInfo.processorCount) cores")' \
        >"$work/clt.swift"
    printf '%s\n' 'int clt_ios(int value) { return value * 7; }' >"$work/ios.c"
    /usr/sbin/chown "$user" "$work"
}

clt_steps() {
    /usr/bin/xcode-select -p >"$said" 2>&1
    if [ "$(/bin/cat "$said")" != "$clt" ]; then
        note "clt: xcode-select says $(clt_line "$said" 120)"
        return 1
    fi
    clt_run clang 60 "$clt/usr/bin/clang" --version || return 1
    clang=$line
    clt_run swift-frontend 90 "$clt/usr/bin/swiftc" --version || return 1
    note "clt: path right, $clang, $line"
    clt_run clang 60 "$clt/usr/bin/clang" -isysroot "$sdk" -O2 -o clt-c clt.c || return 1
    built=$cost
    clt_run clt-c 20 "$work/clt-c" || return 1
    note "clt: c built in $built, says $line"
    [ "$line" = 'clt c 42' ] || return 1
    clt_run swift-frontend 240 "$clt/usr/bin/swiftc" -sdk "$sdk" -O -module-cache-path "$work/cache" -o clt-swift \
        clt.swift || return 1
    built=$cost
    clt_run clt-swift 30 "$work/clt-swift" || return 1
    note "clt: swift built in $built, says $line"
    case $line in 'clt swift 42, '*) ;; *) return 1 ;; esac
    clt_run clang 60 "$clt/usr/bin/clang" -target arm64-apple-ios15.0 -ffreestanding -O2 -c -o ios.o ios.c || return 1
    clt_run vtool 20 "$clt/usr/bin/vtool" -show-build ios.o || return 1
    platform=$(/usr/bin/sed -n 's/^ *platform //p' "$said.out" | /usr/bin/sed -n 1p)
    note "clt: object for ios, platform ${platform:-not read}"
    [ "$platform" = IOS ]
}

clt_notes() {
    clt=/Library/Developer/CommandLineTools fresh=/Library/Developer/CommandLineTools.tb321fu
    held=/private/var/db/tb321fu-clt said=/private/var/db/tb321fu-clt-said work=/Users/Shared/tb321fu-clt
    tools=CLTools_Executables.pkg macos=CLTools_macOSNMOS_SDK.pkg sdk=$clt/SDKs/MacOSX27.3.sdk
    source=https://swcdn.apple.com/content/downloads/08/36/142-28105-A_F0FG4R1Z8A/izhlhjech0hbdntjjczgxtbxekul3hbw4l
    (umask 077 && : >"$said")
    wait_until 130
    ready=
    if [ ! -e "$clt" ] && [ -e "$held/before" ]; then
        /bin/mv "$held/before" "$clt" || note 'clt: the folder of macOS did not come back'
    fi
    if [ -s "$clt/.tb321fu" ]; then
        note "clt: $(/usr/bin/sed -n 1p "$clt/.tb321fu") is there from an earlier start"
        /bin/rm -rf /private/var/db/tb321fu-clt
        ready=yes
    elif [ -n "$(clt_other)" ]; then
        note "clt: other tools are there, left as they are: $(clt_other | /usr/bin/head -5 | /usr/bin/tr '\n' ' ')"
        /bin/rm -rf /Library/Developer/CommandLineTools.tb321fu /private/var/db/tb321fu-clt
    else
        case $arguments in
        *" tb321fu-wifi=8 "*) if clt_install; then ready=yes; fi ;;
        *) note 'clt: not there, and this start has no network' ;;
        esac
    fi
    passed=no user=$(/usr/bin/stat -f %u /dev/console)
    case $user in
    '' | 0 | *[!0-9]*)
        note 'clt: nobody is logged in, nothing is built'
        ready=
        ;;
    esac
    if [ -n "$ready" ]; then
        if clt_sources && clt_steps; then passed=yes; fi
        /bin/rm -rf /Users/Shared/tb321fu-clt
    fi
    /bin/rm -f "$said" "$said.out" "$said.log"
    note "clt: all steps pass: $passed, at $(($(/bin/date +%s) - boot)) s"
    case $arguments in *" tb321fu-wifi=8 "*) wait_until 560 ;; esac
    /bin/sleep 60
    say 'the tools are done, shutdown -r now'
    /sbin/shutdown -r now
}

load_notes() {
    own=/private/var/ngpu/load said=/private/var/db/tb321fu-built
    wait_until 270
    for name in built built-arm64e; do
        /bin/rm -f "$said"
        (umask 077 && exec "$own/$name" >"$said" 2>&1) &
        bounded "$!" 20
        rc=$?
        note "load: $name, not in the trust cache, rc $rc, $(/usr/bin/sed -n 1p "$said")"
    done
    /bin/rm -f "$said"
    wait_until 300
    { "$own/load" run /private/var/tb321fu-load "$own/sums.txt" 300 300 40 120 300 2>&1 || echo "result: rc $?"; } |
        /usr/bin/awk '/^(at )?[0-9]+ s[,:]|^done |^last look|^result/ || ++other < 7 { print; fflush() }' |
        while IFS= read -r line; do
            note "load: $line"
            case $line in *' s, part 2c begins'*) load_stacks & ;; esac
        done
}

load_stacks() {
    seen=/private/var/db/tb321fu-stacks
    /bin/rm -f "$seen"
    /bin/sleep 5
    (umask 077 && exec /usr/sbin/spindump -notarget 10 20 -onlyRunning -noSymbolicate -noBinary \
        -noProcessingWhileSampling -aggregateCallTreesByProcess -aggregateProcessesByExecutable \
        -o "$seen" >/dev/null 2>&1) &
    bounded "$!" 120
    kernel_notes load "$seen" "$?" "$(/usr/sbin/sysctl -n kern.uuid)"
    /bin/rm -f "$seen"
}

kernel_notes() {
    if [ ! -s "$2" ]; then
        note "load, kernel: no report, rc $3"
        return
    fi
    LC_ALL=C /usr/bin/awk -v ours="$1" -v rc="$3" -v uuid="$4" '
        function drop(to,    own, name, up) {
            while (deep && place[deep] >= to) {
                own = count[deep] - below[deep]
                if (own > 0 && kernel[deep]) {
                    inside += own
                    for (up = deep - 1; up && kernel[up] && frame[up] == frame[deep]; up--) { }
                    name = frame[deep] (up && kernel[up] ? "<" frame[up] : "")
                    leaves[name] += own
                } else if (own > 0) outside += own
                deep--
            } }
        function named(text,    file, at) {
            if (match(text, /\([^()]* \+ [0-9]+\)/)) {
                file = substr(text, RSTART + 1, RLENGTH - 2); at = file
                sub(/.* \+ /, "", at); sub(/ \+ .*/, "", file)
                if (file ~ /^(com\.apple\.)?kernel/ || (uuid != "" && file == "<" uuid ">")) file = "k"
                else if (file ~ /^</) file = "u" substr(file, 2, 4)
                else sub(/.*\./, "", file)
                file = sprintf("%.12s+%x", file, at)
                if (!(first ~ /^k[+]/) && (!first || file ~ /^k[+]/) && match(text, /\[0x[0-9a-f]+\]/))
                    first = file " at " substr(text, RSTART + 1, RLENGTH - 2)
                return file }
            if (match(text, /\[0x[0-9a-f]+\]/)) return substr(text, RSTART + RLENGTH - 9, 8)
            return "unnamed" }
        /^Process: / { drop(0); tree = $2 == ours; programs += tree; next }
        /^ *Heaviest stack|^ *Binary Images:/ { drop(0); tree = 0 }
        !tree { next }
        /^ +(Thread|DispatchQueue) / { drop(0); next }
        match($0, /^ +\*?[0-9]+ +/) && substr($0, RLENGTH + 1) !~ /^</ {
            head = substr($0, 1, RLENGTH); rest = substr($0, RLENGTH + 1)
            match(head, /[0-9]/); drop(RSTART)
            many = substr(head, RSTART) + 0
            if (deep) below[deep] += many
            deep++
            place[deep] = RSTART; count[deep] = many; below[deep] = 0
            kernel[deep] = head ~ /\*/; frame[deep] = kernel[deep] ? named(rest) : "" }
        END { drop(0)
              printf "0 rc %s, %d lines, %d entries of %s, running samples %d in the kernel, %d outside, ", rc, NR,
                  programs, ours, inside, outside
              printf "kernel frame %s\n", first ? first : "none"
              for (name in leaves) printf "%d %s\n", leaves[name], name }' "$2" 2>/dev/null |
        /usr/bin/sort -k 1,1n | /usr/bin/awk -v rc="$3" '
            $1 == "0" && !told { told = 1; sub(/^0 /, ""); print; next }
            { row[++rows] = $2 " " $1 }
            END { if (!told) print "report not read, rc " rc
                  for (n = rows; n && sent < 4; n--) {
                      line = line "; " row[n]
                      if (n == 1 || length(line) + length(row[n - 1]) > 368) {
                          print "stacks" line; line = ""; sent++ } } }' |
        while IFS= read -r line; do note "load, kernel: $line"; done
}

killed_notes() {
    killed=0 idle=0 noted=0 told=0 waits=0 latest=
    while [ "$(($(/bin/date +%s) - boot))" -lt 1440 ] && [ "$told" -lt 12 ]; do
        waits=$((waits - 1))
        fresh=$(/sbin/dmesg | LC_ALL=C /usr/bin/awk -v seen="$latest" '
            /memorystatus: killing/ && !/killing \(idle\) |killing process |killing due to |tb321fu note/ {
                count++; idle += /killing_idle_process/; newest = $0 }
            seen != "" && $0 == seen { count = idle = 0 }
            END { print count + 0, idle + 0, newest }')
        killed=$((killed + ${fresh%% *})) fresh=${fresh#* }
        idle=$((idle + ${fresh%% *}))
        [ -z "${fresh#* }" ] || latest=${fresh#* }
        if [ "$waits" -le 0 ] && [ "$killed" -gt "$noted" ]; then
            noted=$killed told=$((told + 1)) waits=4
            note "load: $killed kill lines, $idle of idle daemons, at $(($(/bin/date +%s) - boot)) s, the last: $latest"
        fi
        /bin/sleep 15
    done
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

size_note() {
    note "hw.memsize, hw.memsize_usable, hw.physmem, hw.usermem, wire limit, swap: $(/usr/sbin/sysctl -n hw.memsize \
        hw.memsize_usable hw.physmem hw.usermem vm.global_user_wire_limit vm.swapusage 2>&1 |
        /usr/bin/paste -s -d , -)"
    (note "memory shown by macOS: $(/usr/sbin/system_profiler SPHardwareDataType |
        /usr/bin/awk -F ': ' '/^ *Memory: / { print $2 }')") &
    bounded "$!" 15
}

name_note() {
    name=$(/usr/sbin/scutil --get ComputerName 2>/dev/null)
    case $name in '' | *[!A-Za-z0-9.-]*) name=$(/usr/sbin/scutil --get LocalHostName 2>/dev/null) ;; esac
    note "name macOS gives a router: $(/usr/bin/dscl . -list /Users UniqueID | /usr/bin/awk '$2 > 500 { print $1 }' |
        while IFS= read -r user; do
            printf '%s\n' "$user"
            /usr/bin/dscl -plist . -read "/Users/$user" RealName |
                /usr/bin/plutil -extract 'dsAttrTypeStandard:RealName.0' raw -o - -
        done | NAME=$name /usr/bin/awk '
            function plain(text) { text = tolower(text); gsub(/[^a-z0-9]/, "", text); return text }
            BEGIN { name = plain(ENVIRON["NAME"]) }
            { users++
              for (n = 1; n <= NF; n++) { word = plain($n); if (length(word) > 2 && index(name, word)) held++ } }
            END { if (name == "") kind = "none"
                  else if (held) kind = "holds the name of an account"
                  else if (name ~ /^(macbook(pro|air|neo)?|mac(mini|studio|pro)?|imac)[0-9]*$/) kind = "a model name"
                  else kind = "another name"
                  printf "%s, %d names compared", kind, users }')"
}

update_ask() {
    /usr/sbin/softwareupdate --background >/dev/null 2>&1 &
    bounded "$!" 30
    asked=$?
}

update_note() {
    said=/private/var/db/tb321fu-updates-said set=Library/Preferences/com.apple.SoftwareUpdate.plist
    /bin/rm -f "$said"
    (umask 077 && exec /usr/sbin/softwareupdate --schedule >"$said" 2>&1) &
    bounded "$!" 20
    case $(/usr/bin/sed -n '/^Automatic checking for updates is turned/p' "$said") in
    'Automatic checking for updates is turned on'*) state=on ;;
    'Automatic checking for updates is turned off'*) state=off ;;
    *) state='in no known words' ;;
    esac
    note "updates: a check asked for, rc $asked; the automatic check is $state; other files with the settings: $(
        )$(/bin/ls "/Library/Managed Preferences"/com.apple.SoftwareUpdate.plist \
            "/Library/Managed Preferences"/*/com.apple.SoftwareUpdate.plist /private/var/root/$set /Users/*/$set \
            2>/dev/null | /usr/bin/grep -c .)"
    update_count . 60 20
}

large_files() {
    /usr/bin/find /Library/Updates /System/Library/AssetsV2/downloadDir /System/Library/AssetsV2/*SoftwareUpdate* \
        /System/Library/AssetsV2/*RecoveryOSUpdate* /System/Library/AssetsV2/*Splat* -type f -size +2048 -newerct "$1" \
        ! -name '*.xml' ! -path '*Documentation*' ! -path '*SoftwareUpdateConfiguration*' 2>&1 | /usr/bin/awk '
            /^find: .*No such file/ { next }
            /^find: / { errors++; next }
            { large++ }
            END { print large + 0 ", folders not read " errors + 0 }'
}

update_count() {
    said=/private/var/db/tb321fu-updates-said
    /bin/rm -f "$said" "$said.text"
    since=$(/bin/date -r "$((boot + from))" '+%Y-%m-%d %H:%M:%S') until=$(($(/bin/date +%s) - boot))
    large=$(large_files "$since")
    (umask 077 && exec /usr/bin/log show --info --debug --start "$since" --style ndjson \
        --predicate "process IN {'softwareupdated', 'suhelperd', 'SoftwareUpdateNotificationManager', $(
            )'SoftwareUpdateConfigData', 'installd', 'system_installd'}" >"$said" 2>&1) &
    bounded "$!" "$2"
    rc=$?
    (umask 077 && exec /usr/bin/osascript -l JavaScript -e "$(log_tools)" -e '
        function run(given) {
            const rows = read(given[0], given[1])
            const own = rows.filter((row) =>
                /automatic|schedule|background|critical|config|download|install/i.test(fixedOf(row)))
            const said = (text) => rows.filter((row) => String(row.eventMessage).includes(text)).length
            const form = (row) => String((spoken(fixedOf(row)) ? row.formatString : row.eventMessage) || "")
            const meant = (forms) => rows.filter((row) => forms.test(form(row))).length
            const downloads = new RegExp(["Starting (a|foreground) download",
                "(^|: )[Ss]tarting download of .*[(]", "Starting download[+]prepare",
                "Starting a preflight, download", "Start downloading updates",
                "Downloading .* products: ", "Selected product to download", "Performing Download (and|with) ",
                "downloading software update asset", "[[]HandleCommandDownload"].join("|"))
            const installs = new RegExp(["background installing now", "Installing config data", "Install initiated for",
                "Install started", "Start installing updates", "action[^,]*, installing now", "Starting [Aa]pply", "Starting an apply",
                "Starting install: ", "Starting a (package )?prepare", "performing MSU apply", "[[]HandleCommand(Prepare|Apply)",
                "Applying (splat|MSU update)", "[Aa]ctivating semi-splat", "semi-splat activation[.]", "finishing staging now",
                "Begin install"].join("|"))
            const skips = said("Skipping background scan")
            const named = said("scan - Automatically check for updates disabled")
            console.log(`+ downloads begun ${meant(downloads)}, installs begun ${meant(installs)}, checks begun ${
                said("BackgroundActions: checking for updates") + said("BackgroundActivity: Perform")}, ` +
                `refused as turned off ${said("Automatic checking disabled") + named}, ` +
                `for another or a hidden reason ${skips - named}, old settings removed ${meant(/Removed legacy user default/)}, ` +
                `of ${rows.length} messages, ${own.length} on checks and installs`)
            const kinds = (given) => kindsOf(given, (row) => short(program(row), 20), fixedText, codeText)
            const counted = rows.filter((row) => downloads.test(form(row)) || installs.test(form(row)))
            if (counted.length) tell("downloads and installs by text", kinds(counted), 3)
            tell("kinds", kinds(own), 6)
        }' "$said" "$boot" >"$said.text" 2>&1) &
    bounded "$!" "$3"
    note "updates ${from:+from $from }to $until s: log show rc $rc, reader rc $?, new files over 1 MiB $large"
    /usr/bin/sed -n "/^+ $1/s/^+ //p" "$said.text" | while IFS= read -r line; do note "updates: $line"; done
    /bin/rm -f "$said" "$said.text"
}

fresh_files() {
    (umask 077 && exec /usr/bin/find /System/Library/AssetsV2/ '/Library/Application Support/com.apple.idleassetsd' \
        /Users/*/Library/'Application Support/com.apple.wallpaper' -type f -newerBt "$1" \
        -exec /usr/bin/stat -f 'size %z %N' {} + >"$said" 2>&1) &
    bounded "$!" 15
}

fresh_sums() {
    /usr/bin/awk '
        $1 == "size" { files++; bytes += $2; next }
        /No such file/ { next }
        { errors++ }
        END { printf "%d, %d MiB, errors %d", files, bytes / 1048576, errors }' "$said"
}

asset_note() {
    said=/private/var/db/tb321fu-assets-said
    /bin/rm -f "$said" "$said.text"
    since=$(/bin/date -r "$((boot + from))" '+%Y-%m-%d %H:%M:%S') until=$(($(/bin/date +%s) - boot))
    fresh_files "$since"
    fresh="find rc $?, new files $(fresh_sums)"
    disk=$(/usr/bin/awk '
        $1 == "size" && match($0, /com_apple_MobileAsset_[A-Za-z0-9_-]+/) {
            used[substr($0, RSTART + 22, RLENGTH - 22)] += $2 }
        END { for (kind in used) printf "%s %d ", kind, (used[kind] + 1023) / 1024 }' "$said")
    (umask 077 && exec /usr/bin/log show --info --start "$since" --style ndjson \
        --predicate "formatString CONTAINS 'unless the download is user-initiated' OR $(
            )(process IN {'mobileassetd', 'com.apple.MobileAsset.DownloadService.Builtin'} AND $(
            )(formatString CONTAINS '[StartDownload]: Starting ' OR formatString CONTAINS 'progress(first event)' $(
            )OR formatString CONTAINS '[Manager]: Started download for task' OR formatString CONTAINS 'Background updates ' $(
            )OR formatString CONTAINS '[Manager]: Download for task completed successfully' $(
            )OR formatString CONTAINS 'The in process download taskID is' OR formatString CONTAINS 'Download process complete for: ' $(
            )OR formatString CONTAINS 'Catalog Download Started')) OR $(
            )(process == 'WallpaperAerialsExtension' AND (formatString CONTAINS 'Starting download of: ' $(
            )OR formatString CONTAINS 'Completing download of: ' $(
            )OR formatString CONTAINS 'automatic system data installs are disabled')) OR $(
            )(process == 'XProtectUpdateService' AND (formatString CONTAINS ' for installation' $(
            )OR formatString CONTAINS 'Update completed. ' OR formatString CONTAINS 'Skipping CloudKit updates')) OR $(
            )(process IN {'triald', 'triald_system'} AND (formatString CONTAINS 'on disk; will be downloaded' $(
            )OR formatString CONTAINS 'Finished downloading ')) OR $(
            )formatString CONTAINS '(assistant enabled: ' OR formatString CONTAINS 'Siri IE is now: '" >"$said" 2>&1) &
    bounded "$!" 25
    rc=$?
    (umask 077 && exec /usr/bin/osascript -l JavaScript -e "$(log_tools)" -e '
        function run(given) {
            const rows = read(given[0], given[1]), from = "com.apple.MobileAsset.DownloadService.Builtin"
            const having = (text, by) => rows.filter((row) =>
                String(row.formatString).includes(text) && (!by || program(row) === by))
            const daemon = having("[StartDownload]: Starting daemon managed asset download")
            const typed = [...daemon, ...having("[StartDownload]: Starting service managed asset download")]
            const kinds = new Map()
            const kindOf = (row) => {
                const found = String(row.eventMessage).match(/com([._])apple\1MobileAsset\1([\w-]+(?:\.[\w-]+)*)/)
                if (!found) return "no kind"
                return (found[1] === "_" ? found[2].split(".")[0] : found[2]).replace(/\.(xml|pmv)(\..*)?$/, "").replace(/_/g, ".")
            }
            const add = (kind, what, much = 1) => {
                const one = kinds.get(kind) || { begun: 0, lists: 0, bytes: 0, done: 0, disk: 0 }
                one[what] += much
                kinds.set(kind, one)
            }
            for (const row of typed) add(kindOf(row), "begun")
            for (const row of having("The in process download taskID is")) {
                if (/com[._]apple[._]MobileAsset[^ ]*\.xml/.test(row.eventMessage)) add(kindOf(row), "lists")
            }
            const counted = new Set()
            for (const row of having("progress(first event)")) {
                const task = (String(row.eventMessage).match(/TaskDescriptor:([^ ]+)/) || [])[1]
                if (!task || !counted.has(task)) add(kindOf(row), "bytes")
                counted.add(task)
            }
            for (const row of having("Download process complete for: ")) {
                if (/, with 0\. task /.test(row.eventMessage)) add(kindOf(row), "done")
            }
            const disk = String(given[2] || "").split(" ")
            for (let at = 0; at + 1 < disk.length; at += 2) add(disk[at].replace(/_/g, "."), "disk", Number(disk[at + 1]))
            const shown = [...kinds].sort((one, two) => two[1].disk - one[1].disk || two[1].bytes - one[1].bytes ||
                two[1].begun - one[1].begun)
            const most = shown.slice(0, 14), left = shown.length - most.length
            for (let at = 0; at < most.length; at += 7) {
                const some = most.slice(at, at + 7).map(([kind, one]) =>
                    `${short(kind, 25)} ${one.begun} ${one.lists} ${one.bytes} ${one.done} ${one.disk}`)
                console.log(`= ${some.join("; ")}${left && at + 7 >= most.length ? `; ${left} more` : ""}`)
            }
            const said = having("Background updates ").map((row) => String(row.eventMessage)).pop()
            const found = String(said).match(/Background updates are (not )?allowed/)
            const wish = found ? `${found[1] || ""}allowed` : said ? "in no known words" : "not said"
            const begun = having("[Manager]: Started download for task", from).length
            console.log(`+ downloads begun ${begun} by the service, ${daemon.length} by mobileassetd; service with bytes ${
                    having("progress(first event)", from).length}, done ${
                    having("[Manager]: Download for task completed successfully", from).length}, lists ${
                    having("Catalog Download Started").length}; background updates ${wish}, refused by the settings ${
                    having("unless the download is user-initiated").length}; kinds ${
                    kinds.size}`)
            const videos = "WallpaperAerialsExtension", lists = "XProtectUpdateService"
            const count = (text, by) => having(text, by).length
            const last = (text, form) => {
                const match = String(having(text).map((row) => row.eventMessage).pop()).match(form)
                return match ? match[1] : "not said"
            }
            const whole = rows.filter((row) => program(row) === videos &&
                /Completing download of: .*successfully/.test(row.formatString)).length
            console.log(`: wallpaper videos begun ${count("Starting download of: ", videos)}, done ${whole}, refused ${
                    count("automatic system data installs are disabled", videos)}; XProtect picked ${
                    count(" for installation", lists)}, done ${count("Update completed. ", lists)}, refused ${
                    count("Skipping CloudKit updates", lists)}; triald needs ${
                    count("on disk; will be downloaded")}, done ${count("Finished downloading ")}; Siri enabled ${
                    last("(assistant enabled: ", /assistant enabled: (\d+)/)}, Apple Intelligence wants assets ${
                    last("Siri IE is now: ", /wants assets: (\d+)/)}`)
        }' "$said" "$boot" "$disk" >"$said.text" 2>&1) &
    bounded "$!" 10
    note "assets ${from:+from $from }to $until s: log show rc $rc, reader rc $?, $fresh; $(
        /usr/bin/sed -n 's/^+ //p' "$said.text")"
    others=$(/usr/bin/sed -n 's/^: //p' "$said.text")
    note "other downloads ${from:+from $from }to $until s: ${others:-not read}"
    /usr/bin/sed -n 's/^= //p' "$said.text" | while IFS= read -r line; do
        note "asset kinds ${from:+from $from }to $until s, begun, lists, bytes, done, KiB: $line"
    done
    /bin/rm -f "$said" "$said.text"
}

lease_note() {
    until [ -n "$(/usr/sbin/ipconfig getoption en0 lease_time 2>/dev/null)" ]; do
        if [ "$(($(/bin/date +%s) - boot))" -ge "$1" ]; then
            note "lease no at $1 s"
            return
        fi
        /bin/sleep 2
    done
    note "lease yes at $(($(/bin/date +%s) - boot)) s"
}

traffic_sums() {
    note "traffic to $(($(/bin/date +%s) - boot)) s, KiB in and out: $(/usr/sbin/netstat -I en0 -b -n 2>/dev/null | /usr/bin/awk '
        $3 ~ /^<Link/ { printf "en0 %d %d", $(NF - 4) / 1024, $(NF - 1) / 1024; exit }'); $(/usr/bin/awk -F, '
        /bytes_in/ { samples++; came = went = 0
            for (n = 1; n <= NF; n++) { if ($n == "bytes_in") came = n; if ($n == "bytes_out") went = n }
            next }
        /<->/ { next }
        came && went {
            for (n = 1; n <= NF && ($n !~ /[A-Za-z].*\.[0-9]+$/ || $n ~ /%|:.*:|^((tcp|udp)[46?]* |[0-9]+[.][0-9]+[.][0-9]+[.][0-9]+[.])/); n++) continue
            if (n > NF || $came !~ /^[0-9]+$/ || $went !~ /^[0-9]+$/) next
            one = $n; name = one; sub(/\.[0-9]+$/, "", name)
            into[name] += $came > last[one, 1] ? $came - last[one, 1] : 0
            out[name] += $went > last[one, 2] ? $went - last[one, 2] : 0
            last[one, 1] = $came; last[one, 2] = $went }
        END {
            for (name in into) if (into[name] + out[name]) { programs++; left[name] = into[name] + out[name] }
            printf "%d samples, %d programs", samples, programs
            for (shown = 0; shown < 8 && shown < programs; shown++) {
                most = ""
                for (name in left) if (most == "" || left[name] > left[most]) most = name
                printf "%s %.18s %d %d", shown ? "," : ":", most, (into[most] + 1023) / 1024, (out[most] + 1023) / 1024
                delete left[most]
            }
        }' "$said")"
}

place_sums() {
    until=$(($(/bin/date +%s) - boot))
    /usr/bin/awk -F, '
        function alone(side) {
            sub(/[:.][^:.]*$/, "", side)
            sub(/%.*/, "", side)
            sub(/^::ffff:/, "", side)
            return side
        }
        function front(address, part, count, n, zeros, text) {
            count = split(address, part, ":")
            zeros = 8
            for (n = 1; n <= count; n++) if (part[n] != "") zeros--
            for (n = 1; n <= count; n++) {
                if (part[n] != "") text = text part[n] ":"
                else for (; zeros > 0; zeros--) text = text "0:"
            }
            split(text, part, ":")
            return part[1] ":" part[2] ":" part[3] ":" part[4]
        }
        function place(near, far) {
            if (far == "*" || far == "?") return "no peer named"
            if (far ~ /^(22[4-9]|23[0-9]|255)[.]/ || far ~ /^[Ff][Ff]..:/) return "multicast"
            if (far ~ /^(10|192[.]168|169[.]254|172[.](1[6-9]|2[0-9]|3[01]))[.]/ || far ~ /^[Ff]([CcDd]..|[Ee][89AaBb].):/)
                return "home network"
            return far ~ /:/ && near ~ /:/ && front(far) == front(near) ? "home network" : "internet"
        }
        function settle(key, side, gain) {
            for (key in where) for (side = 1; side < 3; side++) {
                gain = now[key, side] - last[key, side]
                if (gain > 0) { moved[where[key], owner[key], side] += gain; all[where[key], side] += gain
                                met[where[key], owner[key]] = 1 }
                last[key, side] = now[key, side]
                now[key, side] = 0
            }
            split("", where)
            for (side = 1; there_is && side < 3; side++) {
                gain = whole[side] > part[side] ? whole[side] - part[side] : 0
                both = gain < before[side] ? gain : before[side]
                before[side] = gain
                if (both > rest[side]) hidden[side] += both - rest[side]
                if (both > rest[side] || whole[side] < held_by[side]) rest[side] = both
                held_by[side] = whole[side]
            }
            there_is = whole[1] = whole[2] = part[1] = part[2] = 0
        }
        /bytes_in/ { settle(); came = went = 0; one = ""
            for (n = 1; n <= NF; n++) { if ($n == "bytes_in") came = n; if ($n == "bytes_out") went = n }
            next }
        !/<->/ {
            one = "unknown.0"
            for (n = 1; n <= NF; n++) if ($n ~ /[A-Za-z].*\.[0-9]+$/ && $n !~ /%|:.*:|^((tcp|udp)[46?]* |[0-9]+[.][0-9]+[.][0-9]+[.][0-9]+[.])/) { one = $n; break }
            if (one ~ /^kernel_task[.]/ && came && went && $came ~ /^[0-9]+$/ && $went ~ /^[0-9]+$/) { there_is = 1; whole[1] += $came; whole[2] += $went }
            next }
        !came || !went || $came !~ /^[0-9]+$/ || $went !~ /^[0-9]+$/ { next }
        {
            for (n = 1; n <= NF && $n !~ /<->/; n++) continue
            text = key = $n; split(key, half, "<->"); sub(/.* /, "", half[1])
            there = place(alone(half[1]), alone(half[2]))
            if (there == "no peer named" || there == "multicast") {
                if (one !~ /^kernel_task[.]/) held[text] = one
                key = (text in held ? held[text] : one) " " text
            }
            name = one; sub(/\.[0-9]+$/, "", name)
            if (!(key in owner) || owner[key] == "kernel_task") owner[key] = name
            if (one ~ /^kernel_task[.]/) { part[1] += $came; part[2] += $went }
            where[key] = there; now[key, 1] += $came; now[key, 2] += $went }
        END {
            settle()
            count = split("internet,home network,multicast,no peer named", places, ",")
            for (n = 1; n <= count; n++) {
                programs = 0
                split("", left)
                for (pair in met) {
                    split(pair, half, SUBSEP)
                    if (half[1] == places[n]) { programs++; left[half[2]] = moved[pair, 1] + moved[pair, 2] }
                }
                printf "%s: %d %d, %d programs", places[n], (all[places[n], 1] + 1023) / 1024, (all[places[n], 2] + 1023) / 1024, programs
                for (shown = 0; shown < (n == 1 ? 8 : 3) && shown < programs; shown++) {
                    most = ""
                    for (name in left) if (most == "" || left[name] > left[most]) most = name
                    printf "%s %s %d %d", shown ? "," : ":", substr(most, 1, n == 1 ? 18 : 14), (moved[places[n], most, 1] + 1023) / 1024,
                        (moved[places[n], most, 2] + 1023) / 1024
                    delete left[most]
                }
                if (n == 1) printf "\nended or in no row: %d %d; ", (hidden[1] + 1023) / 1024, (hidden[2] + 1023) / 1024
                else printf "%s", (n == count) ? "\n" : "; "
            }
        }' "$said" | while IFS= read -r line; do note "traffic by place to $until s, KiB in and out, $line"; done
}

route_sums() {
    until=$(($(/bin/date +%s) - boot))
    (umask 077 && exec /usr/bin/nettop -m route -x -n -L 1 -J bytes_in,bytes_out >"$said.routes" 2>/dev/null </dev/null) &
    bounded "$!" 10
    note "traffic by route to $until s, nettop rc $?, KiB in by TCP and out: $(/usr/bin/awk -F, '
        /bytes_in/ { came = went = 0
            for (n = 1; n <= NF; n++) { if ($n == "bytes_in") came = n; if ($n == "bytes_out") went = n }
            next }
        !came || !went || $came !~ /^[0-9]+$/ || $went !~ /^[0-9]+$/ { next }
        {
            for (n = 1; n <= NF && $n !~ / -> /; n++) continue
            if (n > NF) next
            parts = split($n, part, " -> ")
            if (part[2] != "en0") next
            to = part[1]; sub(/^ */, "", to); kind = (to == "default" || to ~ /\//) ? 1 : 2
            sub(/\/.*/, "", to); to = to "."
            there = parts > 2 || to == "default." ? "internet" : "home network"
            if (to ~ /^(22[4-9]|23[0-9]|255)[.]/ || to ~ /^[Ff][Ff]..:/) there = "multicast"
            rows++; sum[there, kind, 1] += $came; sum[there, kind, 2] += $went
        }
        END {
            count = split("internet,home network,multicast", places, ",")
            for (n = 1; n <= count; n++) {
                for (side = 1; side < 3; side++) {
                    most[side] = sum[places[n], 1, side]
                    if (sum[places[n], 2, side] > most[side]) most[side] = sum[places[n], 2, side]
                }
                printf "%s%s %d %d", (n > 1) ? "; " : "", places[n], (most[1] + 1023) / 1024, (most[2] + 1023) / 1024
            }
            printf "; %d routes of en0", rows
        }' "$said.routes")"
    /bin/rm -f "$said.routes"
}

traffic_read() {
    /usr/bin/nettop $1 -x -n -t external -L 1 -J bytes_in,bytes_out >>"$said" 2>/dev/null </dev/null &
    bounded "$!" 10
}

traffic_notes() {
    said=/private/var/db/tb321fu-traffic
    if [ ! -x /usr/bin/nettop ]; then
        note 'traffic, no nettop'
        return
    fi
    /bin/rm -f "$said"
    (umask 077 && : >"$said")
    for at in 75 311 522; do
        while [ "$(($(/bin/date +%s) - boot))" -lt "$at" ]; do
            traffic_read
            /bin/sleep 4
        done
        traffic_sums
        [ "$at" = 75 ] || { place_sums; route_sums; }
    done
    /bin/rm -f "$said"
}

owner_note() {
    large=$(/usr/bin/awk '
        match($0, /[ {]response_bytes=[0-9]+/) {
            came = substr($0, RSTART + 16, RLENGTH - 16) + 0
            if (came > 8388608 && match($0, /Task <[0-9A-Fa-f-]+>/))
                print came, substr($0, RSTART + 6, RLENGTH - 7) }' "$said" | /usr/bin/sort -rn |
        /usr/bin/awk '!seen[$2]++ && ++tasks < 4')
    chosen=$(echo "$large" | /usr/bin/awk '
        NF == 2 { printf "%s eventMessage CONTAINS \047%s\047", tasks++ ? " OR" : "", $2 }')
    [ -z "$chosen" ] || chosen=" OR (subsystem == 'com.apple.CFNetwork' AND ($chosen))"
    (umask 077 && exec /usr/bin/log show --info --style ndjson --start "$2" --end "$3" \
        --predicate "(process == 'nsurlsessiond' AND eventMessage CONTAINS 'com.apple.')$chosen" >"$said" 2>/dev/null) &
    bounded "$!" 25
    rc=$?
    (umask 077 && exec /usr/bin/osascript -l JavaScript -e "$(log_tools)" -e '
        function run(given) {
            const rows = read(given[0], 0)
            const own = /^com\.apple\.(CFNetwork|network|nsurlsessiond)\b/, users = named(given.slice(2))
            const names = (row) => (String(row.eventMessage).match(/\bcom\.apple\.[\w.-]*\w/g) || [])
                .map((name) => users.reduce((text, user) => text.replace(user, "~"), name)
                    .replace(/[\da-f]{8}-[\da-f-]{27}|[\da-f]{12,}|\d{5,}/gi, "#")).filter((name) => !own.test(name))
            const counted = (list, most) => {
                const times = new Map()
                for (const one of list) times.set(one, (times.get(one) || 0) + 1)
                return [...times].sort((one, two) => two[1] - one[1]).slice(0, most)
                    .map(([one, count]) => `${short(one, 48)} ${count}`).join(", ") || "none"
            }
            for (const line of given[1].split("\n").filter(Boolean)) {
                const [bytes, task] = line.split(" ")
                const having = rows.filter((row) => String(row.eventMessage).includes(task))
                const end = having.find((row) => String(row.eventMessage).includes("response_bytes=")) || {}
                console.log(`+ ${Math.ceil(bytes / 1024)} KiB by ${short(program(end), 24)}, ended ${
                    String(end.timestamp || "").slice(11, 19)}, lines ${having.length}; other programs ${
                    counted(having.map(program).filter((name) => name !== program(end)), 3)}; names ${
                    counted(having.flatMap(names), 3)}`)
            }
            if (!given[1]) console.log("+ none over 8 MiB")
            console.log(`= names in all lines of nsurlsessiond: ${
                counted(rows.filter((row) => program(row) === "nsurlsessiond").flatMap(names), 5)}`)
        }' "$said" "$large" "$(/usr/bin/id -F 501 2>/dev/null)" "$(/usr/bin/id -un 501 2>/dev/null)" \
        >"$said.text" 2>&1) &
    bounded "$!" 10
    note "large fetches of $1, log show rc $rc, reader rc $?, $(/usr/bin/sed -n 's/^= //p' "$said.text")"
    /usr/bin/sed -n 's/^+ //p' "$said.text" | while IFS= read -r line; do note "large fetches: $line"; done
}

fetch_note() {
    said=/private/var/db/tb321fu-fetched
    /bin/rm -f "$said" "$said.text"
    (umask 077 && exec /usr/bin/log show --style ndjson --start "$2" --end "$3" \
        --predicate "(subsystem == 'com.apple.CFNetwork' AND eventMessage CONTAINS 'response_bytes=') OR $(
            )(subsystem == 'com.apple.network' AND eventMessage CONTAINS 'bytes in/out: ')" >"$said" 2>/dev/null) &
    bounded "$!" "${5:-40}"
    rc=$?
    for kind in fetches connections; do
        note "$kind of $1, log show rc $rc, $(/usr/bin/awk -v kind="$kind" '
            function told(name) {
                printf ", %.18s %d %d %d %d", name, times[name], (into[name] + 1023) / 1024,
                    (out[name] + 1023) / 1024, (largest[name] + 1023) / 1024
                delete into[name] }
            { came = went = "" }
            kind == "fetches" && match($0, /[ {]response_bytes=[0-9]+/) {
                came = substr($0, RSTART + 16, RLENGTH - 16)
                if (match($0, /[ {]request_bytes=[0-9]+/)) went = substr($0, RSTART + 15, RLENGTH - 15) }
            kind == "connections" && match($0, /bytes in\\*\/out: *[0-9]+\\*\/[0-9]+/) {
                split(substr($0, RSTART, RLENGTH), part, /[^0-9]+/)
                came = part[2]; went = part[3] }
            came == "" || !match($0, /"processImagePath" *: *"[^"]*"/) { next }
            { name = substr($0, RSTART, RLENGTH - 1); sub(/.*[\/"]/, "", name)
              times[name]++; into[name] += came; out[name] += went; all++; sum += came; sent += went
              if (came + 0 > largest[name] + 0) largest[name] = came + 0 }
            END {
                printf "%d, KiB in %d out %d; number, in, out, largest", all, sum / 1024, sent / 1024
                told("trustd")
                told("ValidUpdater")
                told("SubmitDiagInfo")
                for (shown = 0; shown < 4; shown++) {
                    most = ""
                    for (name in into) if (most == "" || into[name] + out[name] > into[most] + out[most]) most = name
                    if (most == "") break
                    told(most)
                }
            }' "$said")"
    done
    [ -n "$4" ] || owner_note "$1" "$2" "$3"
    /bin/rm -f "$said" "$said.text"
}

last_fetches() {
    at=$(/bin/date -r "$boot" +%Y%m%d%H%M%S) chosen=
    case $arguments in *" tb321fu-log-at="*) at=${arguments#* tb321fu-log-at=} at=${at%% *}59 chosen=yes ;; esac
    begun=$(/usr/bin/awk -v at="$at" '
        $1 == "boot" { when = $4 $5; gsub(/[^0-9]/, "", when)
            if (when + 0 <= at + 0) { found = $4 " " $5; after = "" } else if (after == "") after = $4 " " $5 }
        END { if (found != "") print found; if (found != "" && after != "") print after }' "$file")
    after=$(echo "$begun" | /usr/bin/sed -n 2p) begun=$(echo "$begun" | /usr/bin/sed -n 1p)
    if [ -z "$after" ]; then
        note "fetches, no start at $at in the list of starts"
        return
    fi
    before=$(/bin/date -j -v-1M -f '%Y-%m-%d %H:%M:%S' "$begun" '+%Y-%m-%d %H:%M:%S')
    after=$(/bin/date -j -v-1M -f '%Y-%m-%d %H:%M:%S' "$after" '+%Y-%m-%d %H:%M:%S')
    if [ -n "$chosen" ]; then
        close=$(/bin/date -j -v+700S -f '%Y-%m-%d %H:%M:%S' "$begun" '+%Y-%m-%d %H:%M:%S')
        after=$(printf '%s\n' "$after" "$close" | /usr/bin/sort | /usr/bin/sed -n 1p)
        fetch_note "the start at $begun to ${after#* }" "$before" "$after" sums
        return
    fi
    fetch_note "the start at $begun" "$before" "$after"
    file_note 8 "$before"
}

own_fetches() {
    fetch_note "this start${from:+ from $from} to $(($(/bin/date +%s) - boot)) s" \
        "$(/bin/date -r "$((boot + from))" '+%Y-%m-%d %H:%M:%S')" "$(/bin/date '+%Y-%m-%d %H:%M:%S')" "$1" "$2"
}

port_note() {
    said=/private/var/db/tb321fu-ports
    /bin/rm -f "$said"
    (umask 077 && exec /usr/sbin/lsof +c 0 -nP -i -sTCP:LISTEN -F cPn >"$said" 2>/dev/null) &
    bounded "$!" 15
    rc=$?
    for kind in TCP UDP; do
        note "open ports, $kind, lsof rc $rc: $(/usr/bin/awk -v kind="$kind" '
            /^c/ { name = substr($0, 2) }
            /^P/ { mine = substr($0, 2) == kind }
            /^n/ && mine && !/->/ {
                port = $0; sub(/.*:/, "", port)
                local = /^n(127\.|\[::1\]:)/
                if (port !~ /^[0-9]+$/ || seen[name, port, local]++) next
                if (local) { own++; next }
                if (!(name in ports)) order[++names] = name
                ports[name] = ports[name] " " port; count++
            }
            END {
                printf "%d for other devices, %d for this one alone", count, own
                for (n = 1; n <= names; n++) list = list (n == 1 ? "; " : ", ") order[n] ports[order[n]]
                if (length(list) > 300) {
                    list = substr(list, 1, 300)
                    sub(/,? [^ ]*$/, " and more", list)
                }
                print list
            }' "$said")"
    done
    /bin/rm -f "$said"
}

xprotect_note() {
    if [ -z "$(/usr/sbin/ipconfig getoption en0 lease_time 2>/dev/null)" ]; then
        note 'xprotect, not run, no lease'
        return
    fi
    wait_until 180
    if [ "$(($(/bin/date +%s) - boot))" -gt 220 ]; then
        note 'xprotect, not run, a late lease'
        return
    fi
    said=/private/var/db/tb321fu-xprotect
    for step in 'version 10' 'check 30' 'update 240' 'version 10'; do
        /bin/rm -f "$said"
        begun=$(/bin/date +%s)
        (umask 077 && exec /usr/bin/xprotect "${step% *}" >"$said" 2>&1 </dev/null) &
        bounded "$!" "${step#* }"
        note "xprotect ${step% *}, rc $?, $(($(/bin/date +%s) - begun)) s: $(/usr/bin/paste -s -d ';' "$said" | /usr/bin/cut -c 1-250)"
    done
    /bin/rm -f "$said"
    note "xprotect lists, KiB: $(/usr/bin/du -sk /private/var/protected/xprotect \
        /Library/Apple/System/Library/CoreServices/XProtect.bundle 2>&1 | /usr/bin/tr '\t' ' ' | /usr/bin/paste -s -d ';' -)"
}

desk_note() {
    note "desktop, $1, $(($(/bin/date +%s) - boot)) s: $(/bin/ps -axwwo pid=,etime=,time=,comm= | /usr/bin/awk '
        { name = $4; sub(/.*\//, "", name) }
        name == "WindowServer" || name ~ /^login(window|d)$/ { print name, $1, $2 }
        name == "audiomxd" || name == "configd" { print name, "processor time", $3 }' | /usr/bin/paste -s -d , -)"
    said=/private/var/db/tb321fu-desk
    for job in loginwindow WindowServer; do
        /bin/rm -f "$said"
        (umask 077 && exec /bin/launchctl print "system/com.apple.$job" >"$said" 2>&1) &
        bounded "$!" 10
        note "desktop, launchd on $job, rc $?: $(/usr/bin/awk '
            /^\t(state|runs|pid|properties|immediate reason|spawn type|last [a-z ]+|[a-z ]*(throttl|crash|penalt)[a-z ]*) = / ||
                (NF && !/^\t|^}|= [{]$/) { sub(/^\t/, ""); print }' "$said" | /usr/bin/paste -s -d ';' -)"
    done
    /bin/rm -f "$said"
}

desk_end() {
    wait_until 290
    desk_note 'before its end'
    wait_until 300
    user=$(/usr/bin/stat -f %u /dev/console)
    case $user in
    '' | 0) note 'desktop, no user to log out' ;;
    *)
        (exec /bin/launchctl asuser "$user" /usr/bin/sudo -n -H -u "#$user" \
            /bin/launchctl reboot logout >/dev/null 2>&1) &
        bounded "$!" 30
        note "desktop, log out asked, rc $?"
        ;;
    esac
    wait_until 345
    desk_note 'after the log out'
    for at in 360 420 480; do
        wait_until "$at"
        [ "$at" != 480 ] || plain_textures
        kill -KILL $(/usr/bin/pgrep -x WindowServer)
        note "desktop, WindowServer killed, rc $?"
        wait_until "$((at + 45))"
        desk_note 'after its end'
    done
    (umask 077 && exec /bin/launchctl print system/com.apple.WindowServer >"$said" 2>&1) &
    bounded "$!" 5
    note "desktop, compression off, named by launchd $(/usr/bin/grep -c NATIVE_METAL_DISABLE_UBWC "$said"), $(
        )by the process $(/bin/ps -Ewwo command= -p "$(/usr/bin/pgrep -x WindowServer)" 2>/dev/null | /usr/bin/awk '
            /NATIVE_METAL_DISABLE_UBWC=1/ { ours++ }
            /XPC_[A-Z_]*=/ { others++ }
            END { printf "%d, its other variables shown %s", ours, others ? "yes" : "no" }')"
    /bin/rm -f "$said"
    wait_until 555
    desk_note 'at the end'
}

plain_textures() {
    /bin/launchctl setenv NATIVE_METAL_DISABLE_UBWC 1 >/dev/null 2>&1
    rc=$?
    (exec /bin/launchctl debug system/com.apple.WindowServer --environment NATIVE_METAL_DISABLE_UBWC=1 \
        >/dev/null 2>&1 </dev/null) &
    bounded "$!" 5
    note "desktop, compression off asked, setenv rc $rc, debug rc $?"
}

vnode_notes() {
    at=$1 rows=
    while [ "$at" -lt "$2" ]; do
        left=$((at + boot - $(/bin/date +%s)))
        [ "$left" -le 0 ] || /bin/sleep "$left"
        rows="$rows; $(($(/bin/date +%s) - boot)) s $(/usr/sbin/sysctl -n vfs.vnstats.num_vnodes \
            vfs.vnstats.num_free_vnodes vfs.vnstats.num_recycledvnodes 2>&1 | /usr/bin/paste -s -d , -)"
        at=$((at + 60))
        if [ "$at" -ge "$2" ] || [ $(((at - $1) % 300)) -eq 0 ]; then
            note "vnodes, on the free list, cleared: ${rows#; }"
            rows=
        fi
    done
}

memory_notes() {
    data_note
    note "swap: $(/usr/bin/vm_stat | /usr/bin/awk -F: '
        /^Pages (stored in|occupied by) compressor|^Swap(ins|outs)/ { gsub(/[ .]/, "", $2)
            printf "%s%s %s", count++ ? ", " : "", $1, $2 }')$(/bin/ls -l /private/var/vm 2>&1 | /usr/bin/awk '
        NF > 8 { printf "; %s %d MiB", $NF, $5 / 1048576; next }
        !/^total/ { printf "; %s", $0 }')"
    note "processor time: $(/bin/ps -axwwo time=,ucomm= | /usr/bin/awk '
        { split($1, part, ":"); sub(/^ *[^ ]+ +/, ""); sub(/ +$/, ""); used[$0] += 60 * part[1] + part[2] }
        END { for (name in used) printf "%d s %s\n", used[name], name | "/usr/bin/sort -rn" }' |
        /usr/bin/sed -n 1,10p | /usr/bin/paste -s -d , -)"
}

file_note() {
    found=/private/var/db/tb321fu-files newer=-newermt
    [ -z "$2" ] || newer=-newerct
    (umask 077 && exec /usr/sbin/taskpolicy -b /usr/bin/find -x /System/Volumes/Data -type f -size "+${1:-64}M" \
        "$newer" "${2:-$(/bin/date -r "$boot" '+%Y-%m-%d %H:%M:%S')}" -exec /usr/bin/stat -f '%b %N' {} \; \
        >"$found" 2>/dev/null) &
    bounded "$!" 20
    rc=$?
    note "new files over ${1:-64} MiB${2:+ since $2}: $(/usr/bin/awk -v rc="$rc" -v top=/System/Volumes/Data '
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

full_note() {
    said=/private/var/db/tb321fu-full
    wait_until 525
    clock_again
    wait_until 550
    user=$(/usr/bin/stat -f %u /dev/console)
    case $user in
    '' | 0)
        note 'full screen window: no user at the console'
        return
        ;;
    esac
    /bin/rm -f "$said"
    (umask 077 && exec /bin/launchctl asuser "$user" /usr/bin/sudo -n -H -u "#$user" /usr/bin/osascript -l JavaScript \
        -e "$(/bin/cat /Library/LaunchAgents/org.unixnu.tb321fu.tour.js)" -e '
        function run() {
            return told("full-a", () => step("full-a", 560000, 10000))
        }' >"$said" 2>&1) &
    bounded "$!" 30
    shown="full screen window: rc $?, $(/usr/bin/tail -n 1 "$said" | /usr/bin/cut -c 1-150)"
    say "$shown"
    note "$shown"
    /bin/rm -f "$said"
}

end_guard() {
    set -m
    {
        rest=$((last + 400))
        while [ "$rest" -gt 0 ]; do
            nap=$((rest < 60 ? rest : 60))
            if /bin/sleep "$nap"; then rest=$((rest - nap)); else /bin/sleep 1; fi
        done
        say "still up 400 s after $last s, reboot now" &
        until /sbin/reboot -q; do
            /bin/sleep 10
        done
    } &
    set +m
}

uptime_age() {
    exec /usr/bin/osascript -l JavaScript -e 'ObjC.import("Foundation")
        Math.round($.NSProcessInfo.processInfo.systemUptime)'
}

clock_again() {
    told=$(uptime_age & bounded "$!" 20)
    case $told in '' | *[!0-9]*) return 1 ;; esac
    age=$told boot=$(($(/bin/date +%s) - told))
}

wait_long() {
    while :; do
        left=20
        if clock_again; then
            left=$(($1 - age))
            [ "$left" -gt 0 ] || return 0
        fi
        /bin/sleep "$((left < 300 ? left : 300))"
    done
}

link_read() {
    if /sbin/ifconfig en0 2>/dev/null | /usr/bin/grep 'status: active' >/dev/null; then echo up; else echo down; fi
}

link_notes() {
    was=$(/usr/bin/tail -n 1 "$links")
    was=${was%% *}
    was=${was:-down}
    while :; do
        link=$(link_read)
        if [ "$link" != "$was" ]; then
            clock_again
            at=$(($(/bin/date +%s) - boot)) was=$link
            echo "$link $at" >>"$links"
            [ "$(/usr/bin/grep -c . "$links")" -gt 12 ] || note "long, link of en0 $link at $at s"
        fi
        /bin/sleep 5
    done
}

long_note() {
    now=$(($(/bin/date +%s) - boot)) since=$(/bin/date -r "$boot" '+%Y-%m-%d %H:%M:%S')
    note "long, $now s: MiB $(/usr/bin/vm_stat | /usr/bin/awk -F: '
        match($0, /page size of [0-9]+/) { size = substr($0, RSTART + 13, RLENGTH - 13) / 1048576 }
        { gsub(/[ .]/, "", $2) }
        /^Pages free/ { free = $2 }
        /^File-backed/ { files = $2 }
        /^Pages occupied by compressor/ { packed = $2 }
        /^Swapouts/ { out = $2 }
        /^Pages wired down/ { wired = $2 }
        /^Anonymous pages/ { own = $2 }
        END { printf "free %d, of files %d, wired %d, of programs %d, compressed %d, swapped out %d", free * size,
                  files * size, wired * size, own * size, packed * size, out * size }'), zones $(
        /usr/bin/zprint -L -w 2>/dev/null | /usr/bin/awk '
        /^TOTAL SIZE/ { total = int($NF / 1048576) }
        END { print total ? total : "not known" }'), swap used $(/usr/sbin/sysctl -n vm.swapusage |
        /usr/bin/sed -n 's/.*used = \([^ ]*\).*/\1/p'); crash reports $(/usr/bin/find /Library/Logs/DiagnosticReports \
        /Users/*/Library/Logs/DiagnosticReports -name '*.ips' -newermt "$since" 2>/dev/null |
        /usr/bin/awk '{ sub(/.*\//, ""); sub(/-20[0-9][0-9]-.*/, ""); names = names (NR > 1 ? ", " : " ") $0 }
            END { printf "%d%.50s", NR, names }'); hottest $(/usr/sbin/sysctl -n kern.tb321fu_heat |
        /usr/bin/awk 'NR == 1 { printf "%.1f", $1 / 10 }') C; load $(/usr/sbin/sysctl -n vm.loadavg |
        /usr/bin/awk '{ print $3; exit }'); MiB written $(/usr/sbin/ioreg -rc IOBlockStorageDriver -d 1 -w 0 | /usr/bin/awk '
        match($0, /"Bytes \(Write\)"=[0-9]+/) {
            bytes = substr($0, RSTART + 16, RLENGTH - 16) + 0
            if (!found++ || bytes > most) most = bytes }
        END { print found ? int(most / 1048576) : "not known" }'), $(/bin/df -m /private/var | /usr/bin/awk '
        NR == 2 { print $3 " used, " $4 " free" }'); WindowServer $(/usr/sbin/sysctl -n kern.tb321fu_beat |
        /usr/bin/sed -n 1p) min"
}

grow_note() {
    reading=/private/var/db/tb321fu-memory
    (umask 077 && exec /usr/bin/top -l 1 -stats pid,mem,command >"$reading.now" 2>/dev/null) &
    bounded "$!" 5
    rc=$?
    /usr/bin/awk -v at="$now" '
        function kib(text) {
            return text ~ /G/ ? text * 1048576 : text ~ /M/ ? text * 1024 : text ~ /K/ ? text + 0 : text / 1024 }
        $1 ~ /^[0-9]+[*]?$/ && $2 ~ /^[0-9.]+[BKMG]/ {
            name = $0; sub(/^ *[^ ]+ +[^ ]+ +/, "", name); sub(/ +$/, "", name); used[name] += kib($2) }
        END { print at; for (name in used) printf "%d %s\n", used[name], name }' "$reading.now" >"$reading.sums"
    base=$reading
    if [ ! -s "$reading" ]; then
        if [ "$rc" = 0 ]; then /bin/cp "$reading.sums" "$reading"; else base=$reading.sums; fi
    fi
    note "long, $now s: memory by program, top rc $rc, $(/usr/bin/awk '
        FNR == 1 { file++; if (file == 1) from = $1; next }
        { size = $1; name = $0; sub(/^[0-9]+ /, "", name) }
        file == 1 { first[name] = size; next }
        { all += size; count++; now[name] = size; more[name] = size - first[name] }
        END {
            printf "%d MiB in %d; grown since %d s:", all / 1024, count, from
            for (shown = 0; shown < 6; shown++) {
                if (shown == 3) printf "; largest:"
                most = ""
                if (shown < 3) { for (name in more) if (most == "" || more[name] > more[most]) most = name }
                else for (name in now) if (most == "" || now[name] > now[most]) most = name
                if (most == "") break
                printf "%s %.24s %d", shown % 3 ? "," : "", most, (shown < 3 ? more[most] : now[most]) / 1024
                if (shown < 3) delete more[most]; else delete now[most]
            }
        }' "$base" "$reading.sums")"
    /bin/rm -f "$reading.now" "$reading.sums"
}

net_note() {
    said=/private/var/db/tb321fu-fresh
    fresh_files "$since"
    rc=$?
    lease=$(/usr/sbin/ipconfig getoption en0 lease_time 2>/dev/null)
    case $lease in
    '' | *[!0-9]*) lease=no ;;
    *) lease="yes, $lease s from $(/usr/sbin/ipconfig getsummary en0 2>/dev/null |
        /usr/bin/sed -n 's/^ *LeaseStartTime : .* \([0-9][0-9:]*\)$/\1/p' | /usr/bin/sed -n 1p)" ;;
    esac
    note "long, $now s: link of en0 $(link_read), $(/usr/bin/awk '
        { times[$1]++; last[$1] = $2 }
        END { printf "up %d times%s, down %d times%s", times["up"], times["up"] ? ", last at " last["up"] " s" : "",
                  times["down"], times["down"] ? ", last at " last["down"] " s" : "" }' "$links"); lease $lease; $(
        /usr/sbin/netstat -I en0 -b -n 2>/dev/null | /usr/bin/awk '
        $3 ~ /^<Link/ { printf "in %d frames, %d errors, %d KiB, out %d frames, %d errors, %d KiB", $(NF - 6), $(NF - 5),
                            $(NF - 4) / 1024, $(NF - 3), $(NF - 2), $(NF - 1) / 1024; exit }'); assets, find rc $rc, new files $(
        fresh_sums); updates, new files over 1 MiB $(large_files "$since")"
    /bin/rm -f "$said"
}

net_counts() {
    begun=$(($(/bin/date +%s) - boot)) said=$traffic
    traffic_read -P
    traffic_sums
    asset_note
    own_fetches
    update_count downloads 40 10
    from=$begun
}

long_notes() {
    at=$((age / 300 * 300 + 300)) net=
    case $arguments in *" tb321fu-wifi=8 "*) net=yes ;; esac
    while [ "$at" -lt "$((last - 240))" ]; do
        wait_long "$at"
        long_note
        [ "$at" -gt 300 ] && [ $((at % 900)) != 0 ] || grow_note
        if [ -n "$net" ]; then
            net_note
            [ $((at % 900)) != 0 ] || net_counts
        fi
        at=$((at + 300))
    done
    wait_long "$((last - 240))"
    long_note
    grow_note
    [ -z "$net" ] || net_note
    memory_notes
    [ -z "$net" ] || net_counts
}

if [ -n "$long" ]; then
    end_guard
    trap 'exit 1' EXIT
    until clock_again; do
        /bin/sleep 20
    done
else
    boot=$(uptime_boot)
fi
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
if [ -n "$long" ]; then
    links=/private/var/db/tb321fu-links traffic=/private/var/db/tb321fu-traffic
    [ -n "$noted" ] || /bin/rm -f "$links" "$traffic" "$traffic.routes" /private/var/db/tb321fu-memory
    (umask 077 && : >>"$links" && : >>"$traffic")
    long_notes &
    case $arguments in *" tb321fu-wifi=8 "*) link_notes & ;; esac
elif [ -z "$noted" ]; then
    case $arguments in *" tb321fu-tour-early=1 "*) { wait_until 45; cpu_note; wait_until 100; clock_again; cpu_note; } & ;; esac
    case $arguments in *" tb321fu-kick=1 "*) kick_notes & ;; esac
    case $arguments in *" tb321fu-dock=1 "*) dock_again & ;; esac
    case $arguments in *" tb321fu-desk-end=1 "*) desk_end & ;; esac
    case $arguments in *" tb321fu-stress=1 "*) stress_notes & ;; esac
    case $arguments in *" tb321fu-tools=1 "*) tools_notes & ;; *" tb321fu-tools=2 "*) clt_notes & ;; esac
    case $arguments in *" tb321fu-tour=5 "*) safari_notes & ;; esac
    case $arguments in
    *" tb321fu-desk-end=1 "* | *" tb321fu-tools="*) ;;
    *" fb-turn="*) case $arguments in *" tb321fu-tour=3 "*) full_note & ;; esac ;;
    esac
    case $arguments in *" tb321fu-load=1 "*) load_notes & killed_notes & ;; esac
    login_notes &
    vnode_notes 120 1440 &
    case $arguments in *" tb321fu-wifi=8 "*) traffic_notes & ;; esac
    case $arguments in
    *" tb321fu-xprotect=1 "*) { lease_note 500; xprotect_note; } & ;;
    *" tb321fu-wifi=8 "*) lease_note 500 & ;;
    esac
    {
        wait_until 110
        stall_notes
        wait_until 180
        store_notes
        size_note
        name_note &
        case $arguments in
        *" tb321fu-load=1 "*) ;;
        *)
            {
                update_ask
                case $arguments in *" tb321fu-wifi=8 "*) last_fetches ;; esac
                wait_until 290
                update_note
                asset_note
                case $arguments in
                *" tb321fu-wifi=8 "*)
                    ended=$(($(/bin/date +%s) - boot))
                    own_fetches
                    wait_until 446
                    port_note
                    wait_until 522
                    from=$ended
                    own_fetches sums 20 &
                    from=
                    update_count downloads 40 10
                    asset_note
                    ;;
                esac
            } &
            ;;
        esac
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
        *" fb-turn="* | *" tb321fu-heat-test="* | *" tb321fu-load=1 "*) ;;
        *)
            wait_until 454
            file_note
            ;;
        esac
    } &
elif printf 'again %s\n' "$session" >>"$file" && [ "$(/usr/bin/grep -c "^again $session$" "$file")" -le 2 ]; then
    {
        desk_note 'this job started again'
        /bin/sleep 60
        desk_note 'a minute later'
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
if [ -n "$long" ]; then
    wait_long "$last"
    say "$last s are over, shutdown $ends now" &
    /sbin/shutdown "$ends" now &
    /bin/sleep 180
    say 'still up 180 s after the shutdown was asked, reboot now' &
    /bin/sync &
    /bin/sleep 10
    /sbin/reboot -q
elif [ -n "$ends" ]; then
    wait_until "$last"
    say "still up at $(($(/bin/date +%s) - boot)) s, shutdown $ends now"
    /sbin/shutdown "$ends" now
else
    wait
fi
