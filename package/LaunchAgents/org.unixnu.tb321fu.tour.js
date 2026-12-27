// SPDX-License-Identifier: GPL-2.0-or-later
ObjC.import('AppKit')
ObjC.import('QuartzCore')

const PLAN = [
    ['full-1', 460000, 10000],
    ['small-1', 475000, 10000],
    ['full-2', 580000, 10000],
    ['small-2', 595000, 10000],
]
const SIZE = 620000
const SIZE_HELD = 15
const SIZES = ['1600x2560 at 1600x2560', '800x1280 at 1600x2560']
const BEFORE = 3000
const AFTER = 1000
const HOT = 900
const PERIOD = 512
const SPEED = 600
const BAND = 200
const TRAVEL = 40
const BAND_SPEED = 160
const LEVEL = 1000
const SCALE = '/Library/LaunchAgents/org.unixnu.tb321fu.scale.js'
const shell = Application.currentApplication()
shell.includeStandardAdditions = true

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

function heat() {
    let value
    try {
        value = parseInt(sysctl('kern.tb321fu_heat'), 10)
    } catch (error) {
        return 'skipped, no heat'
    }
    if (!(value > -1000)) {
        return 'skipped, no heat'
    }
    return value >= HOT ? `skipped, heat ${value}` : ''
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
    return { window, layer, rows, scale }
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
        sleepUntil(until)
        if (!shown.window.isVisible || !(Number(shown.window.windowNumber) > 0)) {
            throw new Error('window not on screen')
        }
        if (shown.layer.animationForKey('slide').isNil()) {
            throw new Error('layer does not move')
        }
        return `${shown.rows} rows at scale ${shown.scale}`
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
    if (!hot) {
        show(name.split('-')[0], at + length + AFTER)
    }
    return hot || 'ok'
}

function resize(wanted) {
    shell.doShellScript(`/usr/bin/osascript -l JavaScript '${SCALE}' session '${wanted}'`)
    sleepUntil(uptime() + 2000)
    const now = shell.doShellScript(`/usr/bin/osascript -l JavaScript '${SCALE}' mode`)
    if (now !== wanted) {
        throw new Error(`reads ${now}`)
    }
}

function sizes() {
    if (uptime() > SIZE + 500) {
        return 'late'
    }
    sleepUntil(SIZE)
    const hot = heat()
    if (hot) {
        return hot
    }
    try {
        resize(SIZES[0])
        sleepUntil(SIZE + 1000 * SIZE_HELD)
    } finally {
        resize(SIZES[1])
    }
    return 'ok'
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
    if (argv[0] === 'windows') {
        return ['full', 'small'].map((kind) => `${kind} ${show(kind, uptime() + 1000)}`).join('\n')
    }
    if (!sysctl('kern.bootargs').split(/\s+/).includes('tb321fu-tour=1')) {
        return save('off')
    }
    return save([...PLAN.map(([name, at, length]) => told(name, () => step(name, at, length))), told('size', sizes)]
        .join(', '))
}
