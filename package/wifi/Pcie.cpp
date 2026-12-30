// SPDX-License-Identifier: GPL-2.0-or-later
#include <IOKit/IOLib.h>
#include "DmaWords.h"
#include "Driver.h"
#include "Keys.h"
#include "bsd/Shim.h"
#include "../gpu/Gpu.h"

using namespace tb321fu;
using wifi::Field;

extern "C" void tb321fu_access_open(void);
extern "C" void tb321fu_access_close(void);
extern "C" int native_tb321fu_note(const char *text);
extern "C" IOReturn native_ufs_wifi_faults(uint32_t words[5]) __attribute__((weak_import));

struct Block {
    uint64_t base;
    uint32_t bytes;
    Window window;
};

struct Step {
    const char *block;
    const char *(*run)(void);
    unsigned level;
};

static const uint64_t kTlmm = 0x0f100000, kGcc = 0x00100000, kTcsr = 0x01fc0000;
static const uint32_t kPage = 0x1000, kPinIo = 4, kPollUs = 10;
static const uint32_t kChipOffMs = 20, kChipOnMs = 50, kResetMs = 100, kLinkMs = 1000, kSettleMs = 100, kIdMs = 5000;

static Block pins[] = {{kTlmm + kPage * 16, kPage, {}},
                       {kTlmm + kPage * 94, kPage, {}},
                       {kTlmm + kPage * 95, kPage, {}},
                       {kTlmm + kPage * 96, kPage, {}}};
static Block gcc[] = {{kGcc, kPage, {}},           {kGcc + 0x10000, kPage, {}}, {kGcc + 0x52000, kPage, {}},
                      {kGcc + 0x6b000, kPage, {}}, {kGcc + 0x6c000, kPage, {}}};
static Block tcsr = {kTcsr + 0x31000, kPage, {}}, parf = {wifi::kParf, wifi::kParfBytes, {}};
static Block phy = {wifi::kPhy, wifi::kPhyBytes, {}}, dbi = {wifi::kDbi, kPage, {}}, atu = {wifi::kAtu, kPage, {}};
static Block config = {wifi::kConfig, kPage, {}}, bar = {wifi::kBar, wifi::kBarBytes, {}};
static Block *const blocks[] = {&pins[0], &pins[1], &pins[2], &pins[3], &gcc[0], &gcc[1], &gcc[2], &gcc[3],
                                &gcc[4],  &tcsr,    &parf,    &phy,     &dbi,    &atu,    &config, &bar};
static struct {
    bool pins, clocks, switches, reference, pipe, phy, parf, messages, training, firmware, known, driver;
} used;
static uint32_t express;
static unsigned runLevel;
static wifi::Rails rails;

static uint32_t get(const Block &block, uint32_t offset)
{
    tb321fu_access_open();
    const uint32_t value = mmioRead(block.window, offset);
    tb321fu_access_close();
    return value;
}

static void put(const Block &block, uint32_t offset, uint32_t value)
{
    tb321fu_access_open();
    mmioWrite(block.window, offset, value);
    tb321fu_access_close();
}

static void change(const Block &block, const Field &field)
{
    tb321fu_access_open();
    const uint32_t old = field.mask == wifi::kWhole ? 0 : mmioRead(block.window, field.offset);
    mmioWrite(block.window, field.offset, wifi::changed(old, field));
    tb321fu_access_close();
}

static bool waits(const Block &block, uint32_t offset, uint32_t mask, uint32_t wanted, uint32_t us)
{
    for (uint32_t waited = 0;; waited += kPollUs) {
        const uint32_t value = get(block, offset);
        if (value != wifi::kWhole && (value & mask) == wanted) {
            return true;
        }
        if (waited >= us) {
            return false;
        }
        IODelay(kPollUs);
    }
}

static const Block &gccPage(uint32_t offset)
{
    for (const Block &page : gcc) {
        if (page.base == kGcc + (offset & ~(kPage - 1))) {
            return page;
        }
    }
    panic("tb321fu wifi: no window for the clock word %05x", offset);
}

static uint32_t gccGet(uint32_t offset)
{
    return get(gccPage(offset), offset & (kPage - 1));
}

static void gccChange(const Field &field)
{
    change(gccPage(field.offset), {field.offset & (kPage - 1), field.mask, field.value});
}

static bool gccWaits(uint32_t offset, uint32_t mask, uint32_t wanted, uint32_t us)
{
    return waits(gccPage(offset), offset & (kPage - 1), mask, wanted, us);
}

static const char *mapAll(void)
{
    for (Block *block : blocks) {
        if (!mapWindow(block->window, block->base, block->bytes, true)) {
            return "pcie map";
        }
    }
    return nullptr;
}

static void unmapAll(void)
{
    for (Block *block : blocks) {
        unmapWindow(block->window);
    }
}

static const char *railsOn(void)
{
    wifi::RailVote votes[wifi::kRailVotes] = {};
    VrmRead rows[wifi::kRailVotes] = {};
    unsigned count = 0;
    const char *verdict = wifi::railPlan(rails, wifi::kRailReads, wifi::kLowRails, votes, count);
    if (verdict) {
        return verdict;
    }
    for (unsigned index = 0; index < count; index++) {
        rows[index].name = votes[index].name;
        rows[index].first = rows[index].last = votes[index].word;
        printf("tb321fu wifi: vote %.8s word %u, %u to %u\n", votes[index].name, votes[index].word, votes[index].read,
               votes[index].value);
    }
    if (!count) {
        printf("tb321fu wifi: votes, no rail reads low\n");
        return nullptr;
    }
    uint32_t status[2] = {};
    unsigned sent = 0;
    verdict = vrmRaise(votes, count, status, sent);
    printf("tb321fu wifi: votes %u of %u sent, status %08x %08x, %.40s\n", sent, count, status[0], status[1],
           verdict ? verdict : "ok");
    if (verdict) {
        return "rail vote";
    }
    IOSleep(1);
    if (vrmRead(rows, count, status)) {
        return "rail read back";
    }
    for (unsigned index = 0; index < count; index++) {
        const wifi::Reading read = wifi::reading(rows[index].words);
        if (!rows[index].done || wifi::railWord(read, votes[index].word) < votes[index].value) {
            return "a vote was not taken";
        }
    }
    return nullptr;
}

static const char *busOn(void)
{
    static const char *const kNames[] = {"SN4", "SH1", "CN0"};
    for (const char *name : kNames) {
        Floor floor = {};
        const char *verdict = bcmFloor(name, floor);
        printf("tb321fu wifi: bus %.4s at %05x word %08x status %08x, %.40s\n", name, floor.address, floor.word,
               floor.status, verdict ? verdict : "ok");
        if (verdict) {
            return "bus vote";
        }
    }
    return nullptr;
}

static void pinSet(const Block &block, const wifi::PinSet &pin)
{
    change(block, {0, wifi::kPinFields, pin.word});
}

static void pinDrive(const Block &block, bool high)
{
    change(block, {kPinIo, wifi::kPinHigh, high ? wifi::kPinHigh : 0});
}

static const char *pinsLow(void)
{
    used.pins = true;
    pinDrive(pins[1], false);
    pinSet(pins[1], wifi::kPerst);
    pinDrive(pins[0], false);
    pinSet(pins[0], wifi::kWlanEnable);
    pinSet(pins[2], wifi::kClockRequest);
    pinSet(pins[3], wifi::kWake);
    IOSleep(kChipOffMs);
    return nullptr;
}

static bool switchOn(uint32_t gate, const wifi::Switch &supply)
{
    gccChange({gate, wifi::kGateWaits.mask, wifi::kGateWaits.value});
    gccChange({wifi::kSwitchVote, supply.vote, 0});
    const bool on = gccWaits(gate + wifi::kGateStatus, supply.status, supply.status, 2000);
    IODelay(kPollUs);
    if (on) {
        gccChange({gate, wifi::kGateRetain.mask, wifi::kGateRetain.value});
    }
    return on;
}

static const char *switchesOn(void)
{
    used.switches = true;
    if (!switchOn(wifi::kPcieGate, wifi::kPcieSwitch)) {
        return "pcie switch";
    }
    return switchOn(wifi::kPhyGate, wifi::kPhySwitch) ? nullptr : "phy switch";
}

static bool rootSet(const wifi::Root &root)
{
    gccChange({root.command, wifi::kRootForce, wifi::kRootForce});
    bool set = gccWaits(root.command, wifi::kRootOff, 0, 500);
    if (set) {
        gccChange({root.command + 4, wifi::kRootFields, root.value});
        gccChange({root.command, wifi::kRootUpdate, wifi::kRootUpdate});
        set = gccWaits(root.command, wifi::kRootUpdate, 0, 500);
    }
    gccChange({root.command, wifi::kRootForce, 0});
    printf("tb321fu wifi: source %.8s %08x %08x, %.8s\n", root.name, gccGet(root.command), gccGet(root.command + 4),
           set ? "ok" : "stuck");
    return set;
}

static bool branchOn(const wifi::Branch &branch)
{
    for (unsigned polls = 0; polls < 20; polls++) {
        if (clockReady(gccGet(branch.offset), branch.gated ? kHaltVotedHwcg : kHaltVoted)) {
            return true;
        }
        IODelay(kPollUs);
    }
    return false;
}

static const char *clocksOn(void)
{
    used.clocks = true;
    gccChange({wifi::kPllVote, 1, 1});
    for (unsigned polls = 0; !wifi::pllOn(gccGet(wifi::kPllMode)); polls++) {
        if (polls >= 150) {
            return "gpll0";
        }
        IODelay(kPollUs);
    }
    if (!rootSet(wifi::kAuxRoot) || !rootSet(wifi::kRchngRoot)) {
        return "clock source";
    }
    gccChange({wifi::kPipeMux, wifi::kPipeFields, wifi::kPipeReference});
    for (const Field &votes : wifi::kClockVotes) {
        gccChange(votes);
    }
    for (const wifi::Branch &branch : wifi::kBranches) {
        if (!branchOn(branch)) {
            printf("tb321fu wifi: clock %05x reads %08x\n", branch.offset, gccGet(branch.offset));
            return "clock";
        }
    }
    return nullptr;
}

static const char *referenceOn(void)
{
    used.reference = true;
    change(tcsr, {wifi::kReferenceClock.offset & (kPage - 1), wifi::kReferenceClock.mask, wifi::kReferenceClock.value});
    IODelay(kPollUs);
    return nullptr;
}

static const char *controllerOn(void)
{
    gccChange({wifi::kPcieReset, 1, 1});
    gccGet(wifi::kPcieReset);
    IOSleep(2);
    gccChange({wifi::kPcieReset, 1, 0});
    gccGet(wifi::kPcieReset);
    IOSleep(2);
    printf("tb321fu wifi: parf type %08x control %08x\n", get(parf, wifi::kParfWords[0].offset), get(parf, 0));
    used.parf = true;
    change(parf, wifi::cleared(wifi::kTraining));
    for (const Field &field : wifi::kParfWords) {
        change(parf, field);
        const uint32_t value = get(parf, field.offset);
        if (!wifi::holds(value, field)) {
            printf("tb321fu wifi: parf %03x reads %08x\n", field.offset, value);
            return "parf";
        }
    }
    return nullptr;
}

static const char *phyOn(void)
{
    gccChange({wifi::kPhyReset, 1, 1});
    gccGet(wifi::kPhyReset);
    IODelay(300);
    gccChange({wifi::kPhyReset, 1, 0});
    gccGet(wifi::kPhyReset);
    IODelay(kPollUs);
    used.phy = true;
    change(phy, wifi::kPhyPower);
    for (const wifi::PhyTable &table : wifi::kPhyTables) {
        for (unsigned index = 0; index < table.count; index++) {
            put(phy, table.base + table.words[index].offset, table.words[index].value);
        }
    }
    used.pipe = true;
    gccChange({wifi::kPipeMux, wifi::kPipeFields, wifi::kPipePhy});
    gccChange(wifi::kPipeVote);
    change(phy, wifi::cleared(wifi::kPhyHeld));
    change(phy, wifi::kPhyStart);
    IOSleep(2);
    const bool ready = waits(phy, wifi::kPhyStatus, wifi::kPhyBusy, 0, 10000);
    printf("tb321fu wifi: phy status %08x, %.8s\n", get(phy, wifi::kPhyStatus), ready ? "ok" : "not ready");
    return ready ? nullptr : "phy";
}

static const char *portOn(void)
{
    const auto read = [](uint32_t offset) { return get(dbi, offset); };
    const uint32_t id = read(wifi::kIds);
    express = wifi::capability(read, wifi::kExpress);
    printf("tb321fu wifi: port %04x:%04x, express at %02x, viewport %08x\n", id & 0xffff, id >> 16, express,
           read(wifi::kViewport));
    if (!express || read(wifi::kViewport) != wifi::kWhole) {
        return "port";
    }
    Field words[12];
    wifi::portWords(express, words);
    for (const Field &field : words) {
        change(dbi, field);
    }
    return nullptr;
}

static const char *windowsOn(void)
{
    static const struct {
        uint32_t type, base, bytes, target;
    } kRegions[] = {{wifi::kAtuConfig, static_cast<uint32_t>(wifi::kConfig), wifi::kConfigBytes, wifi::kChipBus},
                    {wifi::kAtuMemory, static_cast<uint32_t>(wifi::kBar), wifi::kBarBytes,
                     static_cast<uint32_t>(wifi::kBar)}};
    unsigned region = 0;
    for (const auto &row : kRegions) {
        Field words[wifi::kAtuWords];
        wifi::atuWords(region, row.type, row.base, row.bytes, row.target, words);
        for (const Field &field : words) {
            change(atu, field);
        }
        if (!waits(atu, (region << 9) + wifi::kAtuControl, wifi::kAtuOn, wifi::kAtuOn, 45000)) {
            return "address window";
        }
        region++;
    }
    return nullptr;
}

static const char *streamsOn(void)
{
    change(parf, wifi::kStreamBypass);
    for (uint32_t pass = 0; pass < 2; pass++) {
        for (uint32_t slot = 0; slot < wifi::kStreamSlots; slot++) {
            put(parf, wifi::kStreamTable + 4 * slot, pass ? wifi::streamValue(slot) : 0);
        }
    }
    uint32_t wrong = 0;
    for (uint32_t slot = 0; slot < wifi::kStreamSlots; slot++) {
        wrong += get(parf, wifi::kStreamTable + 4 * slot) != wifi::streamValue(slot);
    }
    const uint32_t bypass = get(parf, wifi::kStreamBypass.offset);
    if (wrong || !wifi::holds(bypass, wifi::kStreamBypass)) {
        printf("tb321fu wifi: sid table, %u slots wrong, bypass word %08x\n", wrong, bypass);
        return "sid table";
    }
    return nullptr;
}

static const char *messagesReady(void)
{
    used.messages = true;
    return wifi::messagesOn();
}

static uint32_t linkWord(void)
{
    return get(dbi, express + wifi::kLinkWord);
}

static const char *linkOn(void)
{
    pinDrive(pins[0], true);
    IOSleep(kChipOnMs);
    IOSleep(kResetMs);
    pinDrive(pins[1], true);
    IOSleep(1);
    used.training = true;
    change(parf, wifi::kTraining);
    uint32_t waited = 0;
    while (!wifi::linkUp(linkWord()) && waited < kLinkMs) {
        IOSleep(10);
        waited += 10;
    }
    if (!wifi::linkUp(linkWord())) {
        printf("tb321fu wifi: no link after %u ms, state %02x, word %08x\n", waited,
               get(parf, wifi::kTraining.offset) & wifi::kTrainingState, linkWord());
        return "link";
    }
    IOSleep(kSettleMs);
    return nullptr;
}

static uint32_t chipGet(const Block &block, uint32_t offset)
{
    return wifi::linkUp(linkWord()) ? get(block, offset) : wifi::kWhole;
}

static bool chipPut(const Block &block, uint32_t offset, uint32_t value)
{
    if (!wifi::linkUp(linkWord())) {
        return false;
    }
    put(block, offset, value);
    return true;
}

static const char *chipRead(void)
{
    wifi::Chip chip = {};
    for (uint32_t waited = 0; !wifi::chipAnswers(chip.id = chipGet(config, wifi::kIds)); waited += 10) {
        if (waited >= kIdMs) {
            printf("tb321fu wifi: chip reads %08x, link %08x\n", chip.id, linkWord());
            return "chip id";
        }
        IOSleep(10);
    }
    chip.revision = chipGet(config, wifi::kRevision) & 0xff;
    chip.subsystem = chipGet(config, wifi::kSubsystem);
    chipPut(config, wifi::kCommand, 0);
    chipPut(config, wifi::kBar0, wifi::kWhole);
    const uint32_t size = chipGet(config, wifi::kBar0);
    chip.bytes = wifi::barSize(size);
    chipPut(config, wifi::kBar0, static_cast<uint32_t>(wifi::kBar));
    if (size & wifi::kBarWide) {
        chipPut(config, wifi::kBar0 + 4, 0);
    }
    if (chip.bytes != wifi::kBarBytes || (chipGet(config, wifi::kBar0) & ~0xfu) != wifi::kBar) {
        printf("tb321fu wifi: bar size word %08x, address %08x\n", size, chipGet(config, wifi::kBar0));
        return "chip bar";
    }
    chipPut(config, wifi::kCommand, wifi::kMemoryOn);
    const uint32_t command = chipGet(config, wifi::kCommand);
    if (command == wifi::kWhole || !(command & wifi::kMemoryOn)) {
        return "chip memory";
    }
    wifi::announce("bar", 2);
    chipPut(bar, wifi::kChipWindow, wifi::chipSelect(wifi::kChipVersion));
    const uint32_t select = chipGet(bar, wifi::kChipWindow);
    chip.version = chipGet(bar, wifi::chipOffset(wifi::kChipVersion));
    chipPut(config, wifi::kCommand, 0);
    const uint32_t link = linkWord();
    const bool right = select == wifi::chipSelect(wifi::kChipVersion) && wifi::chipRight(chip);
    char line[200];
    snprintf(line, sizeof(line),
             "link gen %u x%u, chip %04x:%04x rev %02x subsystem %04x:%04x, bar %u MiB, version %08x",
             wifi::linkGeneration(link), wifi::linkLanes(link), chip.id & 0xffff, chip.id >> 16, chip.revision,
             chip.subsystem & 0xffff, chip.subsystem >> 16, chip.bytes >> 20, chip.version);
    printf("tb321fu wifi: %s\n", line);
    snprintf(line, sizeof(line), "wifi link %.8s, gen %u x%u, version %08x", right ? "ok" : "refused",
             wifi::linkGeneration(link), wifi::linkLanes(link), chip.version);
    native_tb321fu_note(line);
    return right ? nullptr : "chip words";
}

bool wifi::chipLinked(void)
{
    return wifi::linkUp(linkWord());
}

uint32_t wifi::registerGet(uint32_t offset)
{
    return chipGet(bar, offset);
}

void wifi::registerPut(uint32_t offset, uint32_t value)
{
    chipPut(bar, offset, value);
}

uint32_t wifi::configGet(uint32_t offset)
{
    return chipGet(config, offset);
}

void wifi::configPut(uint32_t offset, uint32_t value)
{
    chipPut(config, offset, value);
}

static const char *busRate(void)
{
    const uint32_t link = linkWord(), kbps = wifi::linkKbps(wifi::linkGeneration(link), wifi::linkLanes(link));
    Floor floor = {};
    const char *verdict = kbps ? bcmFloor("SN4", floor, kbps, wifi::kPathBytes) : "refused (link)";
    printf("tb321fu wifi: bus rate %u kB/s, word %08x status %08x, %.40s\n", kbps, floor.word, floor.status,
           verdict ? verdict : "ok");
    return verdict ? "bus rate" : nullptr;
}

static void faultsPrint(void)
{
    uint32_t words[5] = {};
    const IOReturn result = &native_ufs_wifi_faults ? native_ufs_wifi_faults(words) : kIOReturnUnsupported;
    const wifi::Counts counts = wifi::driverCounts();
    printf("tb321fu wifi: smmu %08x, %08x %08x %08x %08x %08x, irqs %u status %08x, window %u KiB peak %u "
           "full %u\n",
           static_cast<uint32_t>(result), words[0], words[1], words[2], words[3], words[4], counts.interrupts,
           counts.status, counts.used * 4, counts.peak * 4, counts.full);
}

static void countsPrint(unsigned minutes)
{
    const wifi::Counts counts = wifi::driverCounts();
    printf("tb321fu wifi: %u min, irqs %u, window %u KiB peak %u full %u\n", minutes, counts.interrupts,
           counts.used * 4, counts.peak * 4, counts.full);
}

static void countsNote(void)
{
    const wifi::Counts counts = wifi::driverCounts();
    char line[120];
    snprintf(line, sizeof(line), "wifi irqs %u, empty %u, kept %u, control %u, data %u, sleeps %u", counts.interrupts,
             counts.empty, counts.kept, counts.control, counts.data, counts.sleeps);
    printf("tb321fu wifi: %s\n", line);
    native_tb321fu_note(line);
}

static const char *filesRead(void)
{
    used.firmware = true;
    return wifiFirmwareRead() ? nullptr : "firmware files";
}

static const char *networksRead(void)
{
    used.known = true;
    return wifi::knownRead();
}

static const char *driverOn(void)
{
    chipPut(config, wifi::kCommand, wifi::kMemoryOn);
    const uint32_t command = chipGet(config, wifi::kCommand);
    if (command == wifi::kWhole || !(command & wifi::kMemoryOn)) {
        return "chip memory";
    }
    used.driver = true;
    change(dbi, {wifi::kCommand, wifi::kMasterOn, wifi::kMasterOn});
    wifi_result found = {};
    const uint64_t begin = wifiNow();
    const char *verdict = wifi::driverStart(runLevel, found);
    char line[160];
    if (runLevel == WIFI_MHI) {
        snprintf(line, sizeof(line), "wifi mission mode %.20s, error %d, %u ms", verdict ? verdict : "ok", found.error,
                 static_cast<uint32_t>((wifiNow() - begin) / NSEC_PER_MSEC));
    } else {
        snprintf(line, sizeof(line),
                 "wifi firmware %08x, chip %u board %02x soc %08x, %.20s, error %d, %u channels, %u ms",
                 found.firmware, found.chip, found.board, found.soc, verdict ? verdict : "ready", found.error,
                 found.channels, static_cast<uint32_t>((wifiNow() - begin) / NSEC_PER_MSEC));
    }
    printf("tb321fu wifi: %s\n", line);
    native_tb321fu_note(line);
    faultsPrint();
    countsNote();
    if (!verdict && runLevel >= WIFI_STATION) {
        unsigned minutes = 0;
        for (wifi::Watch seen; (seen = wifi::driverWatch()) != wifi::Watch::Gone;) {
            if (seen == wifi::Watch::Minute) {
                countsPrint(++minutes);
            } else {
                faultsPrint();
            }
        }
        verdict = "driver gone";
    }
    return verdict;
}

static void backOut(void)
{
    bool rest = true;
    if (used.driver) {
        rest = !wifi::driverStop();
        faultsPrint();
        countsNote();
        if (!wifi::driverCounts().interrupts) {
            printf("tb321fu wifi: no interrupt came, message word %08x\n", get(dbi, wifi::kMessageStatus));
        }
        chipPut(config, wifi::kCommand, 0);
        change(dbi, {wifi::kCommand, wifi::kMasterOn, 0});
    }
    if (used.known && rest) {
        wifi::knownForget();
        wifiForget();
    }
    if (used.firmware && rest) {
        wifiFirmwareDrop();
    }
    if (used.messages) {
        wifi::messagesOff();
    }
    if (used.pins) {
        pinDrive(pins[1], false);
    }
    if (used.training) {
        change(parf, wifi::cleared(wifi::kTraining));
    }
    if (used.pins) {
        pinDrive(pins[0], false);
    }
    if (used.pipe) {
        gccChange(wifi::cleared(wifi::kPipeVote));
        gccChange({wifi::kPipeMux, wifi::kPipeFields, wifi::kPipeReference});
    }
    if (used.phy) {
        change(phy, wifi::kPhyHeld);
        change(phy, wifi::cleared(wifi::kPhyStart));
        change(phy, wifi::cleared(wifi::kPhyPower));
        get(phy, wifi::kPhyPower.offset);
    }
    if (used.parf) {
        change(parf, wifi::kParfPhyDown);
        get(parf, wifi::kParfPhyDown.offset);
    }
    if (used.phy) {
        gccChange({wifi::kPhyReset, 1, 1});
    }
    if (used.reference) {
        change(tcsr, {wifi::kReferenceClock.offset & (kPage - 1), wifi::kReferenceClock.mask, 0});
    }
    if (used.clocks) {
        gccChange(wifi::cleared(wifi::kPipeVote));
        for (const Field &votes : wifi::kClockVotes) {
            gccChange(wifi::cleared(votes));
        }
        IODelay(kPollUs);
    }
    if (used.switches) {
        const uint32_t both = wifi::kPcieSwitch.vote | wifi::kPhySwitch.vote;
        gccChange({wifi::kSwitchVote, both, both});
        IODelay(500);
        printf("tb321fu wifi: off again, switches %08x %08x %08x\n", gccGet(wifi::kSwitchVote),
               gccGet(wifi::kPcieGate + wifi::kGateStatus), gccGet(wifi::kPhyGate + wifi::kGateStatus));
    }
    used = {};
}

uint32_t wifi::portGet(uint32_t offset)
{
    return get(dbi, offset);
}

void wifi::portPut(uint32_t offset, uint32_t value)
{
    put(dbi, offset, value);
}

const char *wifi::linkRead(const Rails &read, unsigned level)
{
    static const Step kSteps[] = {{"known networks", networksRead, 8},
                                  {"firmware", filesRead, 4},
                                  {"dma window", windowOn, 3},
                                  {"rails", railsOn, 2},
                                  {"bus", busOn, 2},
                                  {"pins low", pinsLow, 2},
                                  {"switches", switchesOn, 2},
                                  {"clocks", clocksOn, 2},
                                  {"reference", referenceOn, 2},
                                  {"parf", controllerOn, 2},
                                  {"phy", phyOn, 2},
                                  {"sid table", streamsOn, 3},
                                  {"port", portOn, 2},
                                  {"windows", windowsOn, 2},
                                  {"messages", messagesReady, 3},
                                  {"link", linkOn, 2},
                                  {"chip", chipRead, 2},
                                  {"message test", messagesTest, 3},
                                  {"bus rate", busRate, 4},
                                  {"driver", driverOn, 4}};
    rails = read;
    runLevel = level;
    const char *verdict = mapAll();
    for (const Step &step : kSteps) {
        if (verdict) {
            break;
        }
        if (step.level > level) {
            continue;
        }
        announce(step.block, step.level);
        verdict = step.run();
    }
    announce("back out", level);
    backOut();
    unmapAll();
    return verdict;
}
