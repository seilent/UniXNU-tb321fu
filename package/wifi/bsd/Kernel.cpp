// SPDX-License-Identifier: GPL-2.0-or-later
#include <IOKit/IOLib.h>
#include <kern/clock.h>
#include <kern/sched_prim.h>
#include <kern/thread.h>
#include "../DmaWords.h"
#include "../Driver.h"
#include "Host.h"
#include "Inner.h"
#include "WindowPool.h"

struct Post {
    void (*function)(void *);
    void *argument;
};

static const uint32_t kLookMs = 1000, kPauseMs = 10, kSilentMs = 10000, kStopMs = 15000, kMinuteMs = 60000;
static const uint32_t kRestMs = 14000, kLinkLooks = 3;

static IOLock *driverLock;
static IOSimpleLock *postLock;
static thread_t holder, worker;
static wifi::WindowPool<wifi::kWindowPages> pool;
static Post posts[WIFI_POSTS];
static uint32_t postFirst, postCount, work, change, running;
static uint32_t gone, done, stopping, stopped, eventWaits, beats, report;
static const volatile void *asleep;
static bool roused;
static const char *reason;
static wifi_level asked;
static wifi_result result;
static const uint32_t kEventBells = 0x20, kLinkControl = 0x38, kLinkState = 0xff00, kLinkSleep = 0x400, kBellBytes = 8;
static uint32_t eventBells;
static wifi::Counts counts;

static uint32_t seen(const uint32_t &flag)
{
    return __atomic_load_n(&flag, __ATOMIC_ACQUIRE);
}

static void tell(uint32_t &flag)
{
    __atomic_store_n(&flag, 1u, __ATOMIC_RELEASE);
}

static void note(uint32_t &count, uint32_t value)
{
    __atomic_store_n(&count, value, __ATOMIC_RELAXED);
}

static void hold(thread_t thread)
{
    __atomic_store_n(&holder, thread, __ATOMIC_RELAXED);
}

static uint64_t msToNs(uint32_t ms)
{
    return static_cast<uint64_t>(ms) * NSEC_PER_MSEC;
}

static void markGone(const char *why)
{
    const char *none = nullptr;
    __atomic_compare_exchange_n(&reason, &none, why, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
    tell(gone);
    thread_wakeup(&work);
    thread_wakeup(&change);
    wifi::messagesCall();
}

__attribute__((noreturn)) static void leave()
{
    if (__atomic_load_n(&holder, __ATOMIC_RELAXED) == current_thread()) {
        wifiUnlock();
    }
    __atomic_sub_fetch(&running, 1u, __ATOMIC_ACQ_REL);
    thread_wakeup(&change);
    thread_terminate(current_thread());
    __builtin_unreachable();
}

static void leaveIfGone()
{
    if (seen(gone)) {
        leave();
    }
}

void wifiLock(void)
{
    IOLockLock(driverLock);
    hold(current_thread());
    leaveIfGone();
}

void wifiUnlock(void)
{
    hold(nullptr);
    IOLockUnlock(driverLock);
}

bool wifiOnWorker(void)
{
    return current_thread() == worker;
}

bool wifiGone(void)
{
    return seen(gone);
}

wifi_level wifiLevel(void)
{
    return asked;
}

uint64_t wifiNow(void)
{
    uint64_t nanoseconds = 0;
    absolutetime_to_nanoseconds(mach_absolute_time(), &nanoseconds);
    return nanoseconds;
}

void wifiEnd(const char *why)
{
    markGone(why);
    leave();
}

void wifiPause(uint32_t microseconds)
{
    if (microseconds < 1000) {
        IODelay(microseconds);
        leaveIfGone();
        return;
    }
    for (uint32_t left = (microseconds + 999) / 1000; left;) {
        const uint32_t part = left < kPauseMs ? left : kPauseMs;
        IOSleep(part);
        leaveIfGone();
        left -= part;
    }
}

bool wifiBlock(const volatile void *channel, uint64_t nanoseconds)
{
    const event_t event = const_cast<void *>(channel);
    const uint64_t end = wifiNow() + nanoseconds;
    asleep = channel;
    roused = false;
    for (uint64_t now = wifiNow(); !roused && now < end; now = wifiNow()) {
        const uint64_t part = end - now < msToNs(kLookMs) ? end - now : msToNs(kLookMs);
        uint64_t deadline = 0;
        nanoseconds_to_absolutetime(part, &deadline);
        hold(nullptr);
        (void)IOLockSleepDeadline(driverLock, event, mach_absolute_time() + deadline, THREAD_UNINT);
        hold(current_thread());
        leaveIfGone();
    }
    asleep = nullptr;
    return roused;
}

void wifiRouse(const volatile void *channel)
{
    roused |= channel == asleep;
    thread_wakeup(const_cast<void *>(channel));
}

void wifiWorkerCall(void)
{
    thread_wakeup(&work);
}

void wifiReport(void)
{
    tell(report);
}

void wifiEventCall(void)
{
    wifi::messagesCall();
}

bool wifiPost(void (*function)(void *), void *argument)
{
    bool taken = false;
    if (!seen(done)) {
        return false;
    }
    IOSimpleLockLock(postLock);
    if (!seen(gone) && postCount < WIFI_POSTS) {
        posts[(postFirst + postCount++) % WIFI_POSTS] = {function, argument};
        taken = true;
    }
    IOSimpleLockUnlock(postLock);
    if (taken) {
        thread_wakeup(&work);
    }
    return taken;
}

static bool postTake(Post &post)
{
    IOSimpleLockLock(postLock);
    const bool taken = postCount;
    if (taken) {
        post = posts[postFirst];
        postFirst = (postFirst + 1) % WIFI_POSTS;
        postCount--;
    }
    IOSimpleLockUnlock(postLock);
    return taken;
}

uint32_t wifiRegisterGet(uint32_t offset)
{
    leaveIfGone();
    const uint32_t value = wifi::registerGet(offset);
    if (offset == kEventBells) {
        eventBells = value;
    }
    return value;
}

void wifiRegisterPut(uint32_t offset, uint32_t value)
{
    leaveIfGone();
    if (offset == kLinkControl) {
        note(counts.sleeps, counts.sleeps + ((value & kLinkState) == kLinkSleep));
    } else if (eventBells && offset == eventBells) {
        note(counts.control, counts.control + 1);
    } else if (eventBells && offset == eventBells + kBellBytes) {
        note(counts.data, counts.data + 1);
    }
    wifi::registerPut(offset, value);
}

uint32_t wifiConfigGet(uint32_t offset)
{
    leaveIfGone();
    return wifi::configGet(offset);
}

void wifiConfigPut(uint32_t offset, uint32_t value)
{
    leaveIfGone();
    wifi::configPut(offset, value);
}

void *wifiWindowTake(size_t bytes, size_t align, uint32_t *iova)
{
    const uint32_t offset = pool.take(bytes, align);
    if (offset == pool.kNone) {
        note(counts.full, counts.full + 1);
        return nullptr;
    }
    note(counts.used, pool.used);
    note(counts.peak, pool.peak);
    *iova = wifi::window.iova + offset;
    return wifi::window.cpu + offset;
}

bool wifiWindowAddress(const void *memory, size_t bytes, uint32_t *iova)
{
    const uintptr_t offset = reinterpret_cast<uintptr_t>(memory) - reinterpret_cast<uintptr_t>(wifi::window.cpu);
    if (offset >= wifi::window.bytes || bytes > wifi::window.bytes - offset) {
        return false;
    }
    *iova = wifi::window.iova + static_cast<uint32_t>(offset);
    return true;
}

void *wifiWindowMemory(uint32_t iova)
{
    const uint32_t offset = iova - wifi::window.iova;
    return offset < wifi::window.bytes ? wifi::window.cpu + offset : nullptr;
}

void wifiWindowGive(void *memory, size_t bytes)
{
    const uintptr_t offset = reinterpret_cast<uintptr_t>(memory) - reinterpret_cast<uintptr_t>(wifi::window.cpu);
    if (!pool.give(offset, bytes)) {
        wifiEnd("window memory given back wrongly");
    }
    note(counts.used, pool.used);
}

static void workerWait()
{
    assert_wait_timeout(&work, THREAD_UNINT, kLookMs, NSEC_PER_MSEC);
    IOSimpleLockLock(postLock);
    const bool posted = postCount;
    IOSimpleLockUnlock(postLock);
    if (posted || seen(gone) || seen(stopping)) {
        thread_wakeup(&work);
    }
    wifiUnlock();
    thread_block(THREAD_CONTINUE_NULL);
    wifiLock();
}

static void deliver()
{
    wifiUnlock();
    wifiHostDeliver();
    wifiLock();
}

static void lend()
{
    if (!seen(eventWaits)) {
        return;
    }
    assert_wait_timeout(&eventWaits, THREAD_UNINT, kPauseMs, NSEC_PER_MSEC);
    wifiUnlock();
    thread_block(THREAD_CONTINUE_NULL);
    wifiLock();
}

static void eventLock()
{
    tell(eventWaits);
    wifiLock();
    __atomic_store_n(&eventWaits, 0u, __ATOMIC_RELEASE);
    thread_wakeup(&eventWaits);
    __atomic_add_fetch(&beats, 1u, __ATOMIC_RELEASE);
}

static void workerMain(void *, wait_result_t)
{
    wifiLock();
    worker = current_thread();
    wifiStart(asked, &result);
    result.window_peak = pool.peak;
    tell(done);
    thread_wakeup(&change);
    for (;;) {
        Post post = {};
        if (seen(stopping)) {
            wifiStop();
            tell(stopped);
            wifiEnd("stopped");
        }
        const bool posted = postTake(post);
        if (posted) {
            post.function(post.argument);
        }
        if (!wifiRunTasks() && !posted) {
            workerWait();
        }
        lend();
        deliver();
        leaveIfGone();
    }
}

static void eventMain(void *, wait_result_t)
{
    uint64_t looked = wifiNow();
    uint32_t downs = 0;
    for (;;) {
        eventLock();
        if (wifi::messagesPending()) {
            const uint32_t status = wifi::messagesTake();
            if (status == wifi::kWhole) {
                wifiEnd("controller gone");
            }
            note(counts.status, counts.status | status);
            note(counts.interrupts, counts.interrupts + 1);
            note(counts.empty, counts.empty + !status);
            note(counts.kept, counts.kept + (status && wifi::messagesKept() == status));
            wifiInterrupt();
        }
        if (wifiNow() - looked >= msToNs(kLookMs)) {
            looked = wifiNow();
            downs = wifi::chipLinked() ? 0 : downs + 1;
            const char *fault = downs >= kLinkLooks ? "link lost" : !downs && seen(done) ? wifiFault() : nullptr;
            if (fault) {
                wifiEnd(fault);
            }
        }
        const uint64_t next = wifiRunTimeouts(wifiNow()), now = wifiNow();
        wifiUnlock();
        wifiHostDeliver();
        const uint64_t left = next > now ? (next - now) / NSEC_PER_MSEC + 1 : 0;
        if (left) {
            wifi::messagesWait(left < kLookMs ? static_cast<uint32_t>(left) : kLookMs);
        }
    }
}

static bool waitFor(const uint32_t &flag, bool set, uint32_t ms)
{
    const uint64_t end = wifiNow() + msToNs(ms);
    while ((seen(flag) != 0) != set) {
        if (wifiNow() >= end) {
            return false;
        }
        assert_wait_timeout(&change, THREAD_UNINT, kPauseMs, NSEC_PER_MSEC);
        thread_block(THREAD_CONTINUE_NULL);
    }
    return true;
}

static const char *startThread(thread_continue_t function)
{
    thread_t thread = nullptr;
    __atomic_add_fetch(&running, 1u, __ATOMIC_ACQ_REL);
    if (kernel_thread_start(function, nullptr, &thread) != KERN_SUCCESS) {
        __atomic_sub_fetch(&running, 1u, __ATOMIC_ACQ_REL);
        return "driver thread";
    }
    thread_deallocate(thread);
    return nullptr;
}

const char *wifi::driverStart(unsigned level, wifi_result &found)
{
    asked = static_cast<wifi_level>(level);
    driverLock = IOLockAlloc();
    postLock = IOSimpleLockAlloc();
    if (!driverLock || !postLock) {
        markGone("no lock");
        return "driver lock";
    }
    const char *verdict = startThread(eventMain);
    verdict = verdict ? verdict : startThread(workerMain);
    const uint32_t startMs = static_cast<uint32_t>(WIFI_START_NS / NSEC_PER_MSEC);
    const uint64_t end = wifiNow() + msToNs(startMs);
    while (!verdict && !seen(done) && !seen(gone)) {
        if (wifiNow() >= end) {
            verdict = "driver start time";
        } else {
            waitFor(done, true, kPauseMs * 10);
        }
    }
    found = result;
    if (!verdict && seen(gone)) {
        verdict = "driver";
    }
    return verdict ? verdict : result.error ? "driver start" : nullptr;
}

const char *wifi::driverStop(void)
{
    if (!seen(gone) && seen(done)) {
        tell(stopping);
        thread_wakeup(&work);
        const uint64_t end = wifiNow() + msToNs(kStopMs);
        while (!seen(stopped) && !seen(gone) && wifiNow() < end) {
            waitFor(stopped, true, kPauseMs * 10);
        }
    }
    const bool clean = seen(stopped);
    markGone(clean ? "stopped" : seen(done) ? "stop time" : "start time");
    const bool rest = waitFor(running, false, kRestMs);
    printf("tb321fu wifi: driver off, %.60s, stop %.8s, threads %u\n",
           __atomic_load_n(&reason, __ATOMIC_ACQUIRE), clean ? "ok" : "not run", seen(running));
    if (rest) {
        wifiHostSpill();
    }
    return rest ? nullptr : "driver thread stays";
}

wifi::Counts wifi::driverCounts(void)
{
    const auto read = [](const uint32_t &count) { return __atomic_load_n(&count, __ATOMIC_RELAXED); };
    return {read(counts.interrupts), read(counts.status), read(counts.full), read(counts.used), read(counts.peak),
            read(counts.empty), read(counts.kept), read(counts.control), read(counts.data), read(counts.sleeps)};
}

wifi::Watch wifi::driverWatch(void)
{
    static uint64_t minute, since;
    static uint32_t last;
    if (!minute) {
        minute = since = wifiNow();
        last = seen(beats);
    }
    while (!waitFor(gone, true, kLookMs)) {
        wifiHostLinkPass();
        if (__atomic_exchange_n(&report, 0u, __ATOMIC_ACQ_REL)) {
            return Watch::Report;
        }
        if (wifiNow() - minute >= msToNs(kMinuteMs)) {
            minute += msToNs(kMinuteMs);
            return Watch::Minute;
        }
        const uint32_t beat = seen(beats);
        if (beat != last) {
            last = beat;
            since = wifiNow();
        } else if (wifiNow() - since >= msToNs(kSilentMs)) {
            markGone("driver silent");
        }
    }
    wifiHostLinkPass();
    return Watch::Gone;
}
