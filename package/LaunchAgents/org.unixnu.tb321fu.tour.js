// SPDX-License-Identifier: GPL-2.0-or-later
ObjC.import('AppKit')
ObjC.import('QuartzCore')
ObjC.bindFunction('sysctlbyname', ['int', ['pointer', 'pointer', 'pointer', 'pointer', 'unsigned long']])

const PLAN = [
    ['small-a', 320000, 10000],
    ['small-b', 340000, 10000],
    ['small-c', 360000, 10000],
    ['small-d', 380000, 10000],
    ['full-1', 490000, 10000],
    ['small-1', 525000, 10000],
    ['full-2', 650000, 10000],
    ['small-2', 685000, 10000],
]
const RESIZES = {
    size: ['1600x2560 at 1600x2560', 755000, 15000],
    border: ['1598x998 at 1598x998', 795000, 10000],
}
const KEPT = { border: [RESIZES.border[0], 695000, 10000] }
const EARLY_UNTIL = 100000
const USUAL_AT = 385000
const MENU_AT = 406000
const MENU_UNTIL = 407000
const MENU_TAP = 408000
const MENU_AFTER = 409000
const MENU_LEVEL = 101
const MENU_ITEM = [100, 106]
const MENU_BAR_LEVEL = 24
const WINDOW_AT = [419000, 457500]
const WINDOW_WAIT = 7000
const SETTINGS = 'com.apple.systempreferences'
const PAGE = 'x-apple.systempreferences:com.apple.Desktop-Settings.extension'
const PAGE_AT = 418200
const ANY_PAGE = 'x-apple.systempreferences:'
const BEFORE = 3000
const AFTER = 1000
const HOT = 900
const CUT = 1000
const PERIOD = 512
const SPEED = 600
const BAND = 200
const TRAVEL = 40
const BAND_SPEED = 160
const LEVEL = 1000
const BASE64 = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/'
const SCALE = '/Library/LaunchAgents/org.unixnu.tb321fu.scale.js'
const TOUR = '/Library/LaunchAgents/org.unixnu.tb321fu.tour.js'
const MOUSE_DOWN = 1
const shell = Application.currentApplication()
shell.includeStandardAdditions = true
const ARGUMENTS = ` ${shell.doShellScript('/usr/sbin/sysctl -n kern.bootargs')} `
const TURNED = / fb-turn=[13] /.test(ARGUMENTS)
const EARLY = TURNED && ARGUMENTS.includes(' tb321fu-tour-early=1 ')
const USUAL = TURNED ? '1280x800 at 2560x1600' : '800x1280 at 1600x2560'

function uptime() {
    return $.NSProcessInfo.processInfo.systemUptime * 1000
}

function sleepUntil(at) {
    while (uptime() < at) {
        $.NSRunLoop.currentRunLoop.runUntilDate(
            $.NSDate.dateWithTimeIntervalSinceNow(Math.min(at - uptime(), 250) / 1000))
    }
}

function sysctl(name) {
    return shell.doShellScript(`/usr/sbin/sysctl -n ${name}`)
}

function integer(name) {
    const key = $(`${name}\0`).dataUsingEncoding($.NSUTF8StringEncoding)
    const size = $.NSData.alloc.initWithBase64EncodedStringOptions($('BAAAAAAAAAA='), 0).mutableCopy
    const value = $.NSMutableData.dataWithLength(4)
    if ($.sysctlbyname(key.bytes, value.mutableBytes, size.mutableBytes, $(), 0) !== 0) {
        return NaN
    }
    const digits = ObjC.unwrap(value.base64EncodedStringWithOptions(0)).replace(/=/g, '')
    const bits = Array.from(digits, (digit) => BASE64.indexOf(digit).toString(2).padStart(6, '0')).join('')
    return [0, 1, 2, 3].reduce((sum, at) => sum | parseInt(bits.slice(8 * at, 8 * at + 8), 2) << 8 * at, 0)
}

function heat() {
    const value = integer('kern.tb321fu_heat')
    if (!(value > -1000)) {
        return 'skipped, no heat'
    }
    return value >= HOT ? `skipped, heat ${value}` : ''
}

function watched(until) {
    while (uptime() < until) {
        sleepUntil(Math.min(until, uptime() + 1000))
        const value = integer('kern.tb321fu_heat')
        if (value >= CUT) {
            return `cut, heat ${value}`
        }
    }
    return ''
}

function click(until, sent) {
    const app = $.NSApplication.sharedApplication
    app.setActivationPolicy(1)
    app.finishLaunching
    const whole = $.NSScreen.mainScreen.frame
    const window = $.NSWindow.alloc.initWithContentRectStyleMaskBackingDefer(whole, 0, 2, false)
    window.releasedWhenClosed = false
    window.level = LEVEL
    window.opaque = false
    window.hasShadow = false
    window.ignoresMouseEvents = false
    window.backgroundColor = $.NSColor.colorWithSRGBRedGreenBlueAlpha(0, 0, 0, 0.02)
    window.orderFrontRegardless
    $.CATransaction.flush
    if (sent) {
        app.postEventAtStart(
            $.NSEvent.mouseEventWithTypeLocationModifierFlagsTimestampWindowNumberContextEventNumberClickCountPressure(
                MOUSE_DOWN, $.NSMakePoint(sent[0], whole.size.height - sent[1]), 0, 0, window.windowNumber, $(), 0, 1,
                1), true)
    }
    const over = () => Number($.NSWindow.windowNumberAtPointBelowWindowWithWindowNumber(
        $.NSMakePoint(399, whole.size.height - 219), 0)) === Number(window.windowNumber) ? 'own' : 'another'
    const first = over()
    const seen = {}
    try {
        while (uptime() < until) {
            const event = app.nextEventMatchingMaskUntilDateInModeDequeue(Number.MAX_SAFE_INTEGER,
                $.NSDate.dateWithTimeIntervalSinceNow(Math.min(until - uptime(), 250) / 1000), $.NSDefaultRunLoopMode,
                true)
            if (event.isNil()) {
                continue
            }
            if (Number(event.type) === MOUSE_DOWN) {
                const at = event.locationInWindow
                return `${Math.round(at.x)} ${Math.round(whole.size.height - at.y)}`
            }
            const type = Number(event.type)
            seen[type] = (seen[type] || 0) + 1
            app.sendEvent(event)
        }
        const types = Object.entries(seen).map(([type, count]) => `${type}x${count}`).join(' ')
        return `none in ${whole.size.width}x${whole.size.height}, ${first} window there at first and ${over()} at the end, ` +
            `events ${types || 'none'}`
    } finally {
        window.orderOut($())
        window.close
        $.CATransaction.flush
    }
}

function stripes(width, height, scale) {
    const image = $.NSImage.alloc.initWithSize($.NSMakeSize(width / scale, height / scale))
    const point = (x, y) => $.NSMakePoint(x / scale, y / scale)
    image.lockFocus
    $.NSColor.blackColor.setFill
    $.NSBezierPath.fillRect($.NSMakeRect(0, 0, width / scale, height / scale))
    $.NSColor.whiteColor.setFill
    for (let left = -PERIOD * Math.ceil(height / PERIOD); left < width; left += PERIOD) {
        const path = $.NSBezierPath.bezierPath
        path.moveToPoint(point(left, 0))
        path.lineToPoint(point(left + PERIOD / 2, 0))
        path.lineToPoint(point(left + PERIOD / 2 + height, height))
        path.lineToPoint(point(left + height, height))
        path.closePath
        path.fill
    }
    image.unlockFocus
    return image
}

function open(kind) {
    const app = $.NSApplication.sharedApplication
    app.setActivationPolicy(1)
    const screen = $.NSScreen.mainScreen
    if (screen.isNil()) {
        throw new Error('no screen')
    }
    const scale = Number(screen.backingScaleFactor)
    const whole = screen.frame
    const full = kind === 'full'
    const tall = full ? whole.size.height : (BAND + TRAVEL) / scale
    const low = full ? whole.origin.y : whole.origin.y + Math.round(whole.size.height / 2)
    const window = $.NSWindow.alloc.initWithContentRectStyleMaskBackingDefer(
        $.NSMakeRect(whole.origin.x, low, whole.size.width, tall), 0, 2, false)
    window.releasedWhenClosed = false
    window.level = LEVEL
    window.opaque = full
    window.hasShadow = false
    window.ignoresMouseEvents = true
    window.backgroundColor = full ? $.NSColor.blackColor : $.NSColor.clearColor
    window.contentView.wantsLayer = true
    const across = Math.round(whole.size.width * scale)
    const rows = full ? Math.round(tall * scale) + PERIOD : BAND
    const layer = $.CALayer.layer
    layer.contents = stripes(across, rows, scale)
    layer.contentsScale = scale
    layer.opaque = true
    layer.anchorPoint = $.NSMakePoint(0, 0)
    layer.bounds = $.NSMakeRect(0, 0, across / scale, rows / scale)
    layer.position = $.NSMakePoint(0, 0)
    window.contentView.layer.addSublayer(layer)
    const slide = $.CABasicAnimation.animationWithKeyPath('position.y')
    slide.fromValue = $(0)
    slide.toValue = $((full ? -PERIOD : TRAVEL) / scale)
    slide.duration = full ? PERIOD / SPEED : TRAVEL / BAND_SPEED
    slide.autoreverses = !full
    slide.repeatCount = 1e6
    slide.timingFunction = $.CAMediaTimingFunction.functionWithName('linear')
    layer.addAnimationForKey(slide, 'slide')
    window.orderFrontRegardless
    $.CATransaction.flush
    return { window, layer, note: `${rows} rows at scale ${scale}` }
}

function close(shown) {
    shown.layer.removeAllAnimations
    shown.window.orderOut($())
    shown.window.close
    $.CATransaction.flush
}

function show(kind, until) {
    const shown = open(kind)
    try {
        const cut = watched(until)
        if (cut) {
            return cut
        }
        if (!shown.window.isVisible || !(Number(shown.window.windowNumber) > 0)) {
            throw new Error('window not on screen')
        }
        if (shown.layer.animationForKey('slide').isNil()) {
            throw new Error('layer does not move')
        }
        return shown.note
    } finally {
        close(shown)
    }
}

function step(name, at, length) {
    if (uptime() > at - BEFORE + 500) {
        return 'late'
    }
    sleepUntil(at - BEFORE)
    const hot = heat()
    if (hot) {
        return hot
    }
    const end = show(name.split('-')[0], at + length + AFTER)
    return end.startsWith('cut') ? end : 'ok'
}

function size() {
    return shell.doShellScript(`/usr/bin/osascript -l JavaScript '${SCALE}' mode`)
}

function tell(value) {
    shell.doShellScript(`/usr/sbin/sysctl kern.tb321fu_tour_size=${value}`)
    if (sysctl('kern.tb321fu_tour_size') !== String(value)) {
        throw new Error(`the kernel did not take ${value}`)
    }
}

function usual() {
    sleepUntil(USUAL_AT)
    tell(0)
    const now = size()
    if (now !== USUAL) {
        resize(USUAL)
    }
    tell(1)
    const said = `ok at ${Math.round(uptime() / 1000)} s`
    return now === USUAL ? said : `${said}, for this session in place of ${now}`
}

function windows() {
    return ObjC.deepUnwrap(ObjC.castRefToObject($.CGWindowListCopyWindowInfo(1, 0)))
}

function placed(owners, layer) {
    const found = windows().find((window) => owners.includes(window.kCGWindowOwnerPID) &&
        window.kCGWindowLayer === layer && window.kCGWindowBounds.Width > 400)
    const place = found && found.kCGWindowBounds
    return place ? [place.X, place.Y, place.Width, place.Height].map(Math.round) : null
}

function point(place) {
    shell.doShellScript(`/usr/sbin/sysctl kern.tb321fu_tour_window='${place.join(' ')}'`)
}

function settings() {
    return ObjC.unwrap($.NSRunningApplication.runningApplicationsWithBundleIdentifier(SETTINGS))
        .map((app) => app.processIdentifier)
}

function menuOver([x, y], wide) {
    return windows().some((window) => {
        const { X, Y, Width, Height } = window.kCGWindowBounds
        return window.kCGWindowLayer > MENU_BAR_LEVEL && Width < wide / 2 && x >= X && x < X + Width && y >= Y &&
            y < Y + Height
    })
}

function menu() {
    sleepUntil(MENU_AT)
    point([0, 0, 1, 1])
    const { width, height } = $.NSScreen.mainScreen.frame.size
    let open = menuOver(MENU_ITEM, width)
    while (!open && uptime() < MENU_UNTIL) {
        sleepUntil(uptime() + 250)
        open = menuOver(MENU_ITEM, width)
    }
    if (open) {
        point([0, 0, Number(width), Number(height)])
        open = uptime() < MENU_TAP
    }
    sleepUntil(MENU_AFTER)
    point([0, 0, 1, 1])
    if (open && !menuOver(MENU_ITEM, width)) {
        return 'tapped'
    }
    if (!$.NSWorkspace.sharedWorkspace.openURL($.NSURL.URLWithString(ANY_PAGE))) {
        throw new Error('System Settings did not open')
    }
    return open ? 'still open' : 'not open'
}

function page() {
    sleepUntil(PAGE_AT)
    while (!settings().length && uptime() < PAGE_AT + WINDOW_WAIT) {
        sleepUntil(uptime() + 500)
    }
    if (!settings().length) {
        throw new Error('System Settings is not open')
    }
    if (!$.NSWorkspace.sharedWorkspace.openURL($.NSURL.URLWithString(PAGE))) {
        throw new Error('the page did not open')
    }
    return 'ok'
}

function aimed(at) {
    sleepUntil(at)
    point([0, 0, 1, 1])
    const read = () => placed(settings(), 0)
    let place = read()
    while (!place && uptime() < at + WINDOW_WAIT) {
        sleepUntil(uptime() + 500)
        place = read()
    }
    if (!place) {
        throw new Error('no window')
    }
    point(place)
    return place.join(' ')
}

function points() {
    const { width, height } = $.NSScreen.mainScreen.frame.size
    return `${Number(width)}x${Number(height)}`
}

function early() {
    const wanted = USUAL.split(' ')[0]
    while (points() !== wanted && uptime() < EARLY_UNTIL) {
        sleepUntil(uptime() + 250)
    }
    if (points() !== wanted) {
        throw new Error(`the display has ${points()}`)
    }
    tell(1)
    const visit = (page) => $.NSWorkspace.sharedWorkspace.openURL($.NSURL.URLWithString(page))
    const began = Math.round(uptime())
    if (!visit(ANY_PAGE)) {
        throw new Error('System Settings did not open')
    }
    let place = null, last = '', stands = false
    while (uptime() < EARLY_UNTIL) {
        sleepUntil(uptime() + 400)
        place = placed(settings(), 0)
        stands = place !== null && place.join(' ') === last
        if (stands) {
            break
        }
        last = place ? place.join(' ') : ''
    }
    if (!stands) {
        throw new Error('no window')
    }
    point(place)
    const stood = Math.round(uptime())
    return `${last}, asked ${began}, stood ${stood}, page ${visit(PAGE) ? 'ok' : 'not open'}`
}

function resize(wanted) {
    shell.doShellScript(`/usr/bin/osascript -l JavaScript '${SCALE}' session '${wanted}'`)
    sleepUntil(uptime() + 2000)
    const now = size()
    if (now !== wanted) {
        throw new Error(`reads ${now}`)
    }
}

function tapped(held) {
    return shell.doShellScript(`/usr/bin/osascript -l JavaScript '${TOUR}' click ${held}`)
}

function resized(name, plan) {
    const [wanted, at, held] = plan[name]
    if (uptime() > at + 500) {
        return 'late'
    }
    sleepUntil(at)
    const hot = heat()
    if (hot) {
        return hot
    }
    let said = 'ok'
    try {
        resize(wanted)
        const until = uptime() + held
        if (name === 'border') {
            said = `ok, ${told('tap', () => tapped(held - 1000))}`
        }
        sleepUntil(until)
    } finally {
        try {
            resize(USUAL)
        } catch (error) {
            if (plan === KEPT) {
                tell(0)
            }
            throw error
        }
    }
    return said
}

function told(name, action) {
    try {
        return `${name} ${action()}`
    } catch (error) {
        return `${name} failed: ${error.message}`
    }
}

function save(line) {
    const folder = $('~/Library/Logs').stringByExpandingTildeInPath
    $.NSFileManager.defaultManager.createDirectoryAtPathWithIntermediateDirectoriesAttributesError(folder, true, $(),
        $())
    const path = folder.stringByAppendingPathComponent('tb321fu-tour.log')
    const text = `${sysctl('kern.bootsessionuuid')} ${line.replace(/\s+/g, ' ')}\n`
    if (!$(text).writeToFileAtomicallyEncodingError(path, true, $.NSUTF8StringEncoding, $())) {
        throw new Error('tb321fu-tour.log not written')
    }
    return line
}

function run(argv) {
    if (argv[0] === 'click') {
        return click(uptime() + Number(argv[1]))
    }
    if (argv[0] === 'windows') {
        const [direct, said] = [integer('kern.maxproc'), Number(sysctl('kern.maxproc'))]
        if (direct !== said || !Number.isNaN(integer('kern.tb321fu_none'))) {
            throw new Error(`kern.maxproc reads ${direct}, sysctl says ${said}`)
        }
        const read = click(uptime() + 5000, [399, 219])
        if (read !== '399 219') {
            throw new Error(`a click at 399 219 reads ${read}`)
        }
        const handler = $.NSWorkspace.sharedWorkspace.URLForApplicationToOpenURL($.NSURL.URLWithString(PAGE))
        if (handler.isNil() || ObjC.unwrap(handler.lastPathComponent) !== 'System Settings.app') {
            throw new Error('System Settings does not take the page')
        }
        const wide = Number($.NSScreen.mainScreen.frame.size.width)
        if (menuOver(MENU_ITEM, wide)) {
            throw new Error('a menu is open')
        }
        const small = $.NSWindow.alloc.initWithContentRectStyleMaskBackingDefer(
            $.NSMakeRect(0, $.NSScreen.mainScreen.frame.size.height - 330, 260, 300), 0, 2, false)
        small.releasedWhenClosed = false
        small.level = MENU_LEVEL
        small.orderFrontRegardless
        sleepUntil(uptime() + 500)
        const over = menuOver(MENU_ITEM, wide)
        small.orderOut($())
        small.close
        if (!over) {
            throw new Error('a window at the level of a menu is not found')
        }
        const shown = open('small')
        try {
            sleepUntil(uptime() + 500)
            const place = placed([$.NSProcessInfo.processInfo.processIdentifier], LEVEL)
            if (!place || place[2] !== wide || !points().startsWith(`${wide}x`)) {
                throw new Error(`the own window reads ${place}, the screen is ${wide} wide, ${points()} points`)
            }
        } finally {
            close(shown)
        }
        return ['full', 'small'].map((kind) => `${kind} ${show(kind, uptime() + 1000)}`).join('\n')
    }
    const words = sysctl('kern.bootargs').split(/\s+/)
    const number = [1, 2, 3, 4, 5, 6].find((script) => words.includes(`tb321fu-tour=${script}`))
    if (!number) {
        return save('off')
    }
    const soon = number === 3 && EARLY ? [told('early', early)] : []
    const first = number === 1 ? [] : [...soon, told('usual', usual)]
    if (number > 2) {
        const menus = number === 3 ? [told('menu', menu)] : []
        const pages = number === 3 && TURNED ? [told('page', page)] : []
        const places = number === 3 ? WINDOW_AT.map((at) => told('window', () => aimed(at))) : []
        return save([...first, ...menus, ...pages, ...places].join(', '))
    }
    const kept = number === 2
    const plan = kept ? KEPT : RESIZES
    const marks = kept ? [] : PLAN.map(([name, at, length]) => told(name, () => step(name, at, length)))
    const sizes = Object.keys(plan).map((name) => told(name, () => resized(name, plan)))
    return save([...first, ...marks, ...sizes].join(', '))
}
