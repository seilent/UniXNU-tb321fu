// SPDX-License-Identifier: GPL-2.0-or-later
ObjC.import('Foundation')
ObjC.import('CoreGraphics')
ObjC.bindFunction('CGMainDisplayID', ['unsigned int', []])
ObjC.bindFunction('CGDisplayCopyDisplayMode', ['id', ['unsigned int']])
ObjC.bindFunction('CGDisplayCopyAllDisplayModes', ['id', ['unsigned int', 'id']])
for (const size of ['Width', 'Height', 'PixelWidth', 'PixelHeight']) {
    ObjC.bindFunction('CGDisplayModeGet' + size, ['unsigned long', ['id']])
}
ObjC.bindFunction('CGDisplayModeIsUsableForDesktopGUI', ['bool', ['id']])
ObjC.bindFunction('CGConfigureDisplayWithDisplayMode', ['int', ['pointer', 'unsigned int', 'id', 'id']])

const HELD = 60
const LIMIT = 180
const PAUSE = 5
const COPY = String.raw`umask 077
logs=$HOME/Library/Logs
/bin/mkdir -p "$logs"
new=$(/usr/bin/mktemp "$logs/tb321fu-displays.XXXXXX") || exit 1
{
    /usr/sbin/sysctl -n kern.bootsessionuuid
    /usr/bin/find "$HOME/Library/Preferences" -type f -name 'com.apple.windowserver*' ! -path '*[![:print:]]*' |
    while IFS= read -r file; do
        printf '== %s bytes %d\n' "$file" "$(/usr/bin/stat -f %z "$file")"
        /usr/bin/plutil -convert xml1 -o - "$file" 2>&1
        printf '\n'
    done
} >"$new"
/bin/mv -f "$new" "$logs/tb321fu-displays.log"`
const shell = Application.currentApplication()
shell.includeStandardAdditions = true
const TURNED = / fb-turn=[13] /.test(` ${shell.doShellScript('/usr/sbin/sysctl -n kern.bootargs')} `)
const WANTED = TURNED ? '1280x800 at 2560x1600' : '800x1280 at 1600x2560'
const NAMES = ['CGMainDisplayID', 'CGDisplayCopyDisplayMode', 'CGDisplayCopyAllDisplayModes', 'CGDisplayModeGetWidth',
    'CGDisplayModeGetHeight', 'CGDisplayModeGetPixelWidth', 'CGDisplayModeGetPixelHeight',
    'CGDisplayModeIsUsableForDesktopGUI', 'CGBeginDisplayConfiguration', 'CGConfigureDisplayWithDisplayMode',
    'CGCancelDisplayConfiguration', 'CGCompleteDisplayConfiguration', 'kCGDisplayShowDuplicateLowResolutionModes',
    'kCGConfigurePermanently', 'kCGConfigureForSession']
let step = 'start'

function sizes(mode) {
    const [width, height, across, down] = [$.CGDisplayModeGetWidth(mode), $.CGDisplayModeGetHeight(mode),
        $.CGDisplayModeGetPixelWidth(mode), $.CGDisplayModeGetPixelHeight(mode)].map(Number)
    return `${width}x${height} at ${across}x${down}`
}

function current() {
    step = 'read'
    const now = sizes($.CGDisplayCopyDisplayMode($.CGMainDisplayID()))
    if (now.startsWith('0x')) {
        throw new Error('no mode')
    }
    return now
}

function modes() {
    step = 'list'
    const key = ObjC.castRefToObject($.kCGDisplayShowDuplicateLowResolutionModes)
    const options = $.NSDictionary.dictionaryWithObjectForKey($(true), key)
    const listed = $.CGDisplayCopyAllDisplayModes($.CGMainDisplayID(), options)
    return Array.from({ length: Number(listed.count) }, (_, index) => listed.objectAtIndex(index))
}

function call(code) {
    if (code !== 0) {
        throw new Error(`returned ${code}`)
    }
}

function configure(mode, finish) {
    const config = Ref()
    step = 'begin'
    call($.CGBeginDisplayConfiguration(config))
    try {
        step = 'configure'
        call($.CGConfigureDisplayWithDisplayMode(config[0], $.CGMainDisplayID(), mode, $()))
    } catch (error) {
        $.CGCancelDisplayConfiguration(config[0])
        throw error
    }
    finish(config[0])
}

function optionOf(name) {
    step = 'option'
    const option = Number($[name])
    if (!(option > 0)) {
        throw new Error(`${name} reads ${option}`)
    }
    return option
}

function choose(wanted, name) {
    const option = optionOf(name)
    const sized = modes().filter((candidate) => sizes(candidate) === wanted)
    const mode = sized.find((candidate) => $.CGDisplayModeIsUsableForDesktopGUI(candidate)) || sized[0]
    if (!mode) {
        throw new Error('no such mode')
    }
    configure(mode, (config) => {
        step = 'complete'
        call($.CGCompleteDisplayConfiguration(config, option))
    })
    return 'set'
}

function copy() {
    step = 'copy'
    return shell.doShellScript(COPY)
}

function check() {
    step = 'names'
    const types = NAMES.map((name) => [name, typeof $[name]])
    const missing = types.filter(([, type]) => type === 'undefined').map(([name]) => name)
    if (missing.length) {
        throw new Error(`missing: ${missing.join(', ')}`)
    }
    const permanently = optionOf('kCGConfigurePermanently')
    const session = optionOf('kCGConfigureForSession')
    const listed = modes()
    const usable = listed.filter((mode) => $.CGDisplayModeIsUsableForDesktopGUI(mode)).length
    const now = current()
    const again = child('mode')
    if (now !== again || !listed.some((mode) => sizes(mode) === now)) {
        throw new Error(`the display reads ${now}, then ${again}, with ${listed.length} modes listed`)
    }
    configure($.CGDisplayCopyDisplayMode($.CGMainDisplayID()), (config) => {
        step = 'cancel'
        call($.CGCancelDisplayConfiguration(config))
    })
    return [...types.map((pair) => pair.join(' ')), `now ${now}, ${listed.length} modes, ${usable} usable`,
        ...listed.map(sizes),
        `begin, configure and cancel returned 0, permanent option ${permanently}, session option ${session}`].join('\n')
}

function child(action) {
    step = action
    const script = ObjC.deepUnwrap($.NSProcessInfo.processInfo.arguments).find((part) => part.endsWith('.js'))
    try {
        return shell.doShellScript(`/usr/bin/osascript -l JavaScript '${script}' ${action}`)
    } catch (error) {
        const told = error.message.match(/execution error: (?:Error: )*(.*?)(?: \(-?\d+\))?\s*$/)
        throw new Error(told ? told[1] : `${action} ended with status ${error.errorNumber}`)
    }
}

function uptime() {
    return Math.round($.NSProcessInfo.processInfo.systemUptime)
}

function tried(action) {
    try {
        return { value: child(action), error: '' }
    } catch (error) {
        return { value: '', error: error.message }
    }
}

function mark() {
    return $('~/Library/Preferences/org.unixnu.tb321fu.scaled').stringByExpandingTildeInPath
}

function saved() {
    const text = $.NSString.stringWithContentsOfFileEncodingError(mark(), $.NSUTF8StringEncoding, $())
    const said = text.isNil() ? '' : ObjC.unwrap(text).trim()
    return said === WANTED || (said === 'held' && !TURNED)
}

function job() {
    const started = uptime()
    const first = tried('mode')
    if (saved()) {
        return `saved before, mode ${first.error ? `unread (${first.error})` : first.value}`
    }
    $.NSFileManager.defaultManager.removeItemAtPathError(mark(), $())
    const tries = [tried('set')]
    let since = uptime()
    let last = first
    let unread = 0
    let result = 'held too short'
    for (delay(PAUSE); uptime() - started < LIMIT; delay(PAUSE)) {
        last = tried('mode')
        if (last.error) {
            unread++
            continue
        }
        const moved = last.value !== WANTED
        const quiet = !moved && uptime() - since >= HELD
        if (tries.length < 2 && (moved || (quiet && tries[0].error))) {
            tries.push(tried('set'))
            since = uptime()
        } else if (moved || quiet) {
            result = moved ? 'not held' : tries.some((one) => !one.error) ? 'held' : 'held, not saved'
            break
        }
    }
    const marked = result === 'held' &&
        $(`${WANTED}\n`).writeToFileAtomicallyEncodingError(mark(), true, $.NSUTF8StringEncoding, $())
    if (result === 'held' && !marked) {
        result = 'held, not marked'
    }
    const told = (one) => one.error ? `unread (${one.error})` : one.value
    const parts = [result, `first ${told(first)}`, `last ${told(last)} at +${uptime()} s`,
        ...tries.map((one, index) => `try ${index + 1} ${one.error || 'ok'}`), ...(unread ? [`${unread} unread`] : [])]
    return parts.join(', ')
}

function write(name, text) {
    const session = shell.doShellScript('/usr/sbin/sysctl -n kern.bootsessionuuid')
    const folder = $('~/Library/Logs').stringByExpandingTildeInPath
    const files = $.NSFileManager.defaultManager
    files.createDirectoryAtPathWithIntermediateDirectoriesAttributesError(folder, true, $(), $())
    const path = folder.stringByAppendingPathComponent(name)
    const written = $(`${session}${text}\n`).writeToFileAtomicallyEncodingError(path, true, $.NSUTF8StringEncoding, $())
    if (!written) {
        throw new Error(`${name} not written`)
    }
}

function save(line) {
    write('tb321fu-scale.log', ` ${line}`)
}

function list() {
    const listed = modes().map(sizes)
    step = 'write'
    write('tb321fu-modes.log', ['', ...listed].join('\n'))
    return `${listed.length} listed`
}

function run(argv) {
    if (argv.length) {
        try {
            return {
                mode: current,
                set: () => choose(WANTED, 'kCGConfigurePermanently'),
                session: () => choose(argv[1], 'kCGConfigureForSession'),
                list,
                copy,
                check,
                save: () => save(argv[1]),
            }[argv[0]]()
        } catch (error) {
            throw new Error(`${step}: ${error.message}`)
        }
    }
    let line
    try {
        line = job()
    } catch (error) {
        line = `failed at ${step}: ${error.message}`
    }
    try {
        copy()
    } catch (error) {
        line += `, displays not copied: ${error.message}`
    }
    const listed = tried('list')
    if (listed.error) {
        line += `, modes not listed: ${listed.error}`
    }
    save(line.replace(/\s+/g, ' '))
    return line
}
