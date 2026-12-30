// Copyright (c) 2026, UniXNU contributors. All rights reserved.
// SPDX-License-Identifier: MIT
#include <kern/startup.h>
#include <kern/debug.h>
#include <kern/thread.h>
#include <kern/clock.h>
#include <mach/mach_time.h>
#include <machine/machine_routines.h>
#include <string.h>
#include <pexpert/pexpert.h>
#include <kern/misc_protos.h>
#include <IOKit/IOLib.h>
#include "BootLogOpen.h"
#include "PictureRecord.h"

extern int native_ufs_log_open(uint64_t *, uint64_t *, const char **);
extern int native_ufs_log_write(uint64_t, uint32_t, const void *);
extern int native_ufs_log_sync(void);
extern int native_ufs_log_panic(void);
extern unsigned native_ufs_store_gpt_check(void);
extern volatile uint32_t native_ufs_blocks_published;
extern volatile uint64_t native_ufs_block_reads, native_ufs_block_failures;
extern volatile uint32_t native_data_persist_state, native_data_persist_header, native_data_persist_gpt,
  native_data_persist_gpt_after;
extern volatile uint64_t native_data_persist_pages, native_data_persist_loaded, native_data_persist_writes,
  native_data_persist_syncs, native_data_persist_errors, native_data_persist_first_lba, native_data_persist_present;
extern volatile uint64_t native_legacy_frame_waits[5], native_legacy_frame_gaps[8];
extern uint32_t native_tb321fu_mark_row_read(uint32_t index, char *row, size_t bytes);
extern int native_tb321fu_tasks_start_row(unsigned late, char *row, size_t bytes);
extern int native_tb321fu_heat_row(char *row, size_t bytes);
extern int native_tb321fu_clock_row(char *row, size_t bytes);
extern void native_tb321fu_touch_counts(uint32_t *);
extern void native_tb321fu_tasks_swap_thread(int *, uint64_t *, int *, uint32_t *, uint32_t *, uint32_t *, int *);

struct boot_log_msgbuf {int msg_magic, msg_size, msg_bufx, msg_bufr; char *msg_bufc;};
extern struct boot_log_msgbuf *msgbufp;

enum {LogBlock = 4096, LogMsgFirst = 1, LogMsgBlocks = 32, LogSlotFirst = 33, LogSlotBlocks = 1, LogSlotCount = 1024,
      LogPictureFirst = LogSlotFirst + LogSlotCount * LogSlotBlocks, LogPeriodMs = 2000, LogStepMs = 100,
      LogMarkRoom = 160, LogMaxErrors = 3};

struct boot_log_header {
  char magic[8];
  uint32_t version, header_bytes;
  uint64_t boot_id;
  uint64_t first_lba;
  uint32_t window_blocks, msg_first, msg_blocks, msg_bytes, slot_first, slot_blocks, slot_count, slots_written;
  uint32_t uptime_s, rounds, write_errors, gpt_open, gpt_last, state;
  char tag[32];
};
_Static_assert(sizeof(struct boot_log_header) == 120, "the version 2 SHLOG001 header");
_Static_assert(sizeof(struct boot_log_head) == 24, "the TBHEAD01 record");
_Static_assert(sizeof(struct boot_log_panic_record) == 24, "the TBPANIC1 record");

void boot_log_start(void);
void boot_log_panic(void);
const char *boot_log_picture(struct picture_record *record, const void *data, uint32_t *block);

volatile uint32_t boot_log_state, boot_log_rounds, boot_log_errors;
static int boot_log_started;
static uint8_t *boot_log_buffer;
static struct boot_log_header *boot_log_now;
static uint64_t boot_log_start_ticks, boot_log_rate;

static uint64_t log_ticks(void) {uint64_t v; __asm__ volatile("isb\n\tmrs %0, cntpct_el0" : "=r"(v)); return v;}

static size_t put(char *out, size_t at, size_t cap, const char *text, size_t max) {
  size_t n = strnlen(text, max);
  while (n && (text[n - 1] == ' ' || text[n - 1] == 0)) --n;
  for (size_t i = 0; i < n && at + 2 < cap; ++i) {char c = text[i]; out[at++] = (c >= 32 && c < 127) ? c : '?';}
  if (at + 1 < cap) out[at++] = '\n';
  return at;
}

static uint32_t copy_msgbuf(uint8_t *out) {
  memset(out, 0, LogMsgBlocks * LogBlock);
  struct boot_log_msgbuf *m = msgbufp;
  if (!m || !m->msg_bufc || m->msg_size <= 0) return 0;
  int size = m->msg_size, x = m->msg_bufx;
  if (x < 0 || x >= size) x = 0;
  uint32_t n = 0;
  int i = size > (int)(LogMsgBlocks * LogBlock) ? size - (int)(LogMsgBlocks * LogBlock) : 0;
  for (; i < size && n < LogMsgBlocks * LogBlock; ++i) {
    char c = m->msg_bufc[(x + i) % size];
    if (c) out[n++] = (uint8_t)c;
  }
  return n;
}

static const char *head_step(const struct boot_log_header *h, int *open) {
  const struct boot_log_msgbuf *m = msgbufp;
  *open = 0;
  if (!m || !m->msg_bufc) return "no message buffer";
  const uint32_t bytes = boot_log_head_bytes(m->msg_bufc, m->msg_size, m->msg_bufx);
  memset(boot_log_buffer, 0, LogHeadBytes);
  memcpy(boot_log_buffer, m->msg_bufc, bytes);
  if (!bytes || m->msg_bufc[m->msg_size - 1]) return "the message buffer wrapped";
  if (!native_ufs_log_write(LogHeadFirst + 1, LogHeadBlocks, boot_log_buffer) || !native_ufs_log_sync())
    return "text not written";
  const struct boot_log_head head = {{'T', 'B', 'H', 'E', 'A', 'D', '0', '1'}, h->boot_id, bytes,
                                     bytes == LogHeadBytes};
  memset(boot_log_buffer, 0, LogBlock);
  memcpy(boot_log_buffer, &head, sizeof head);
  if (!native_ufs_log_write(LogHeadFirst, 1, boot_log_buffer)) return "record not written";
  *open = !head.whole;
  return 0;
}

static int span_write(uint32_t kept, uint32_t bytes) {
  const uint32_t blocks = (kept % LogBlock + bytes + LogBlock - 1) / LogBlock;
  return native_ufs_log_write(LogSpanFirst + 1 + kept / LogBlock, blocks, boot_log_buffer);
}

static const char *span_step(const struct boot_log_header *h, int *open) {
  static uint8_t tail[LogBlock];
  static uint32_t kept;
  static int from = -1;
  const struct boot_log_msgbuf *m = msgbufp;
  uint64_t ns = 0;
  absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
  const uint32_t now = (uint32_t)(ns / NSEC_PER_SEC);
  if (!m || !m->msg_bufc) return 0;
  const int size = m->msg_size, at = m->msg_bufx;
  if (from < 0) from = boot_log_span_from(m->msg_bufc, size, at);
  if (from < 0) return 0;
  *open = 0;
  for (uint32_t left = boot_log_span_new(size, from, at); left && kept < LogSpanBytes;) {
    const uint32_t before = kept % LogBlock, room = LogMsgBlocks * LogBlock - before, most = LogSpanBytes - kept;
    uint32_t part = left < room ? left : room;
    if (part > most) part = most;
    memset(boot_log_buffer, 0, LogMsgBlocks * LogBlock);
    memcpy(boot_log_buffer, tail, before);
    for (uint32_t i = 0; i < part; ++i) boot_log_buffer[before + i] = (uint8_t)m->msg_bufc[(from + (int)i) % size];
    if (!span_write(kept, part)) return "text not written";
    memcpy(tail, boot_log_buffer + (before + part) / LogBlock * LogBlock, (before + part) % LogBlock);
    kept += part;
    left -= part;
    from = (int)(((uint32_t)from + part) % (uint32_t)size);
  }
  if (!native_ufs_log_sync()) return "text not synchronized";
  const struct boot_log_panic_record record = {{'T', 'B', 'S', 'P', 'A', 'N', '0', '1'}, h->boot_id, kept, now};
  memset(boot_log_buffer, 0, LogBlock);
  memcpy(boot_log_buffer, &record, sizeof record);
  if (!native_ufs_log_write(LogSpanFirst, 1, boot_log_buffer)) return "record not written";
  *open = now < LogSpanToS && kept < LogSpanBytes;
  return 0;
}

static size_t compose(char *out, size_t cap, const struct boot_log_header *h, unsigned now) {
  char row[500];
  size_t at = 0;
  snprintf(row, sizeof row, "#slot %u t=%us tag=%s", h->slots_written, now, h->tag);
  at = put(out, at, cap, row, sizeof row);
  snprintf(row, sizeof row, "[root] published=%u reads=%llu failures=%llu", native_ufs_blocks_published,
           (unsigned long long)native_ufs_block_reads, (unsigned long long)native_ufs_block_failures);
  at = put(out, at, cap, row, sizeof row);
  if (native_data_persist_state) {
    const uint64_t pres = __atomic_load_n(&native_data_persist_present, __ATOMIC_ACQUIRE);
    const uint64_t wr = __atomic_load_n(&native_data_persist_writes, __ATOMIC_RELAXED);
    snprintf(row, sizeof row, "D st=%u hdr=%u gpt=%x/%x lba=%llx pres=%llu ld=%llu wr=%llu cm=%llu er=%llu pages=%llu",
             native_data_persist_state, native_data_persist_header, native_data_persist_gpt,
             native_data_persist_gpt_after,
             (unsigned long long)native_data_persist_first_lba, (unsigned long long)pres,
             (unsigned long long)native_data_persist_loaded, (unsigned long long)wr,
             (unsigned long long)native_data_persist_syncs, (unsigned long long)native_data_persist_errors,
             (unsigned long long)native_data_persist_pages);
    at = put(out, at, cap, "[data]", 8);
    at = put(out, at, cap, row, sizeof row);
  }
  const uint64_t frames = native_legacy_frame_waits[0];
  if (frames) {
    const uint64_t started = native_legacy_frame_waits[2], ended = native_legacy_frame_waits[3];
    uint64_t late = 0, slow = 0, tid = 0;
    for (unsigned i = 1; i < 7; ++i) {
      const uint64_t gaps = native_legacy_frame_gaps[i];
      late += gaps;
      if (i > 2) slow += gaps;
    }
    int pid = 0, state = 0, cpu = 0;
    uint32_t hint = 0, user = 0, system = 0;
    native_tb321fu_tasks_swap_thread(&pid, &tid, &state, &hint, &user, &system, &cpu);
    snprintf(row, sizeof row, "[show] frames=%llu late=%llu slow=%llu wait=%llu copy=%llu us swap=%u ms",
             (unsigned long long)frames, (unsigned long long)late, (unsigned long long)slow,
             (unsigned long long)started, (unsigned long long)(ended > started ? ended - started : 0),
             user + system);
    at = put(out, at, cap, row, sizeof row);
    for (unsigned after = 0; after < 2; ++after)
      if (native_tb321fu_tasks_start_row(after, row, sizeof row)) at = put(out, at, cap, row, sizeof row);
  }
  uint32_t touch[8] = {0};
  native_tb321fu_touch_counts(touch);
  if (touch[0] || touch[1] || touch[3]) {
    snprintf(row, sizeof row, "[touch] frames=%u good=%u faults=%u contacts=%u reloads=%u failed=%u test=%u command=%d",
             touch[0], touch[5], touch[2], touch[1], touch[3], touch[4], touch[6], (int)touch[7]);
    at = put(out, at, cap, row, sizeof row);
  }
  if (native_tb321fu_heat_row(row, sizeof row)) at = put(out, at, cap, row, sizeof row);
  if (native_tb321fu_clock_row(row, sizeof row)) at = put(out, at, cap, row, sizeof row);
  static uint32_t next;
  for (uint32_t first = next, index = first; index - first < native_tb321fu_mark_row_read(index, row, sizeof row);
       ++index) {
    if (at + strnlen(row, sizeof row) + LogMarkRoom > cap) break;
    at = put(out, at, cap, row, sizeof row);
    next = index + 1;
  }
  snprintf(row, sizeof row, "[log] rounds=%u errors=%u gpt=%x/%x", h->rounds, h->write_errors, h->gpt_open,
           h->gpt_last);
  return put(out, at, cap, row, sizeof row);
}

struct picture_request {
  struct picture_record *record;
  const uint8_t *data;
  uint32_t block;
  const char *refusal;
  volatile uint32_t done;
};
static struct picture_request *boot_log_picture_asked;

static const char *picture_write(const struct boot_log_header *h, struct picture_request *asked) {
  static uint32_t next = LogPictureFirst;
  const uint32_t bytes = asked->record->packed_bytes, blocks = picture_blocks(next, LogSpanFirst, bytes);
  if (!blocks) return "no room in the log window";
  for (uint32_t at = 0; at < bytes; at += LogMsgBlocks * LogBlock) {
    const uint32_t left = bytes - at, part = left < LogMsgBlocks * LogBlock ? left : LogMsgBlocks * LogBlock;
    memset(boot_log_buffer, 0, LogMsgBlocks * LogBlock);
    memcpy(boot_log_buffer, asked->data + at, part);
    if (!native_ufs_log_write(next + 1 + at / LogBlock, (part + LogBlock - 1) / LogBlock, boot_log_buffer))
      return "data not written";
  }
  if (!native_ufs_log_sync()) return "data not synchronized";
  asked->record->boot_id = h->boot_id;
  memset(boot_log_buffer, 0, LogBlock);
  memcpy(boot_log_buffer, asked->record, sizeof *asked->record);
  if (!native_ufs_log_write(next, 1, boot_log_buffer) || !native_ufs_log_sync()) return "record not written";
  asked->block = next;
  next += blocks;
  return 0;
}

static void picture_step(const struct boot_log_header *h) {
  struct picture_request *asked = __atomic_exchange_n(&boot_log_picture_asked, (struct picture_request *)0,
                                                      __ATOMIC_ACQUIRE);
  if (!asked) return;
  asked->refusal = picture_write(h, asked);
  __atomic_store_n(&asked->done, 1, __ATOMIC_RELEASE);
}

const char *boot_log_picture(struct picture_record *record, const void *data, uint32_t *block) {
  struct picture_request asked = {record, data, 0, 0, 0}, *none = 0;
  if (!__atomic_compare_exchange_n(&boot_log_picture_asked, &none, &asked, 0, __ATOMIC_RELEASE, __ATOMIC_RELAXED))
    return "another picture waits";
  while (!__atomic_load_n(&asked.done, __ATOMIC_ACQUIRE)) {
    struct picture_request *mine = &asked;
    if (boot_log_state != 2 && __atomic_compare_exchange_n(&boot_log_picture_asked, &mine, (struct picture_request *)0,
                                                           0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
      return "the log does not run";
    IOSleep(10);
  }
  *block = asked.block;
  return asked.refusal;
}

static int panic_put(uint64_t first, uint32_t blocks) {
  return native_ufs_log_write(first, blocks, boot_log_buffer) && native_ufs_log_sync();
}

void boot_log_panic(void) {
  static uint32_t busy;
  if (boot_log_state != 2 || __atomic_exchange_n(&busy, 1, __ATOMIC_ACQUIRE)) return;
  const uint32_t bytes = boot_log_panic_bytes((uintptr_t)debug_buf_base, (uintptr_t)debug_buf_ptr, debug_buf_size);
  if (bytes && native_ufs_log_panic()) {
    memset(boot_log_buffer, 0, LogPanicBytes);
    memcpy(boot_log_buffer, debug_buf_base, bytes);
    const int kept = panic_put(LogPanicFirst + 1, LogPanicBlocks);
    const struct boot_log_panic_record record = {{'T', 'B', 'P', 'A', 'N', 'I', 'C', '1'}, boot_log_now->boot_id, bytes,
                                                 (uint32_t)((log_ticks() - boot_log_start_ticks) / boot_log_rate)};
    memset(boot_log_buffer, 0, LogBlock);
    memcpy(boot_log_buffer, &record, sizeof record);
    if (kept && panic_put(LogPanicFirst, 1)) {
      boot_log_now->msg_bytes = copy_msgbuf(boot_log_buffer);
      if (panic_put(LogMsgFirst, LogMsgBlocks)) {
        memset(boot_log_buffer, 0, LogBlock);
        memcpy(boot_log_buffer, boot_log_now, sizeof *boot_log_now);
        (void)panic_put(0, 1);
      }
    }
  }
  __atomic_store_n(&busy, 0, __ATOMIC_RELEASE);
}

static void writer(void *arg, wait_result_t result) {
  (void)arg; (void)result;
  thread_set_thread_name(current_thread(), "boot_log");
  uint64_t first = 0, blocks = 0;
  const char *why = "";
  int waited = 0;
  boot_log_state = 1;
  while (!native_ufs_log_open(&first, &blocks, &why)) {
    if (strcmp(why, "no root layout")) {
      boot_log_state = 3;
      printf("tb321fu log: window refused: %s\n", why);
      return;
    }
    if (!waited++) printf("tb321fu log: waiting for the root layout\n");
    IOSleep(1000);
  }
  const uint32_t gpt = native_ufs_store_gpt_check();
  const char *refusal = boot_log_open_refusal(blocks, gpt);
  if (refusal) {
    boot_log_state = gpt ? 4 : 3;
    printf("tb321fu log: not started, %s (%llu blocks, gpt %x)\n", refusal, (unsigned long long)blocks, gpt);
    return;
  }
  static struct boot_log_header h;
  memset(&h, 0, sizeof h);
  memcpy(h.magic, "SHLOG001", 8);
  h.version = 2; h.header_bytes = sizeof h;
  h.boot_id = log_ticks(); h.first_lba = first; h.window_blocks = (uint32_t)blocks;
  h.msg_first = LogMsgFirst; h.msg_blocks = LogMsgBlocks; h.slot_first = LogSlotFirst; h.slot_blocks = LogSlotBlocks;
  h.slot_count = LogSlotCount;
  h.gpt_open = h.gpt_last = gpt;
  strlcpy(h.tag, "tb321fu", sizeof h.tag);
  uint64_t f = 0; __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(f)); if (!f) f = 19200000;
  const uint64_t start = log_ticks();
  uint32_t errors = 0;
  int head_open = 1, span_open = 1;
  boot_log_now = &h;
  boot_log_start_ticks = start;
  boot_log_rate = f;
  boot_log_state = 2;
  printf("tb321fu log: window at LBA %llu, %llu blocks, boot %llx, gpt %x\n", (unsigned long long)first,
         (unsigned long long)blocks, (unsigned long long)h.boot_id, h.gpt_open);
  for (;;) {
    const unsigned now = (unsigned)((log_ticks() - start) / f);
    memset(boot_log_buffer, 0, LogSlotBlocks * LogBlock);
    const size_t text = compose((char *)boot_log_buffer, LogSlotBlocks * LogBlock, &h, now);
    uint32_t used = (uint32_t)(text / LogBlock + 1);
    if (used > LogSlotBlocks) used = LogSlotBlocks;
    int ok = native_ufs_log_write(LogSlotFirst + (uint64_t)(h.slots_written % h.slot_count) * LogSlotBlocks, used,
                                  boot_log_buffer);
    const uint32_t bytes = copy_msgbuf(boot_log_buffer);
    const int message = native_ufs_log_write(LogMsgFirst, LogMsgBlocks, boot_log_buffer);
    if (message) h.msg_bytes = bytes;
    ok &= message;
    const char *lost = head_open ? head_step(&h, &head_open) : 0;
    if (lost) printf("tb321fu log: the first lines are not kept whole, %s\n", lost);
    lost = span_open && !head_open ? span_step(&h, &span_open) : 0;
    if (lost) printf("tb321fu log: the lines after the first 64 KiB are not kept whole, %s\n", lost);
    if (ok) ++h.slots_written;
    else ++h.write_errors;
    h.uptime_s = now; h.rounds = boot_log_rounds + 1; h.state = boot_log_state;
    if (!(h.rounds % 30)) h.gpt_last = native_ufs_store_gpt_check();
    memset(boot_log_buffer, 0, LogBlock);
    memcpy(boot_log_buffer, &h, sizeof h);
    ok &= native_ufs_log_write(0, 1, boot_log_buffer);
    ok &= native_ufs_log_sync();
    boot_log_rounds = h.rounds;
    if (!ok) boot_log_errors = ++errors;
    else errors = 0;
    if (errors >= LogMaxErrors) {
      boot_log_state = 3;
      printf("tb321fu log: stopped after %u write errors in a row, round %u\n", errors, h.rounds);
      return;
    }
    if (h.gpt_last != h.gpt_open) {
      boot_log_state = 4;
      printf("tb321fu log: stopped, the GPT check reads %x, %x at the open\n", h.gpt_last, h.gpt_open);
      return;
    }
    for (unsigned slept = 0; slept < LogPeriodMs; slept += LogStepMs) {
      picture_step(&h);
      IOSleep(LogStepMs);
    }
  }
}

void boot_log_start(void) {
  if (boot_log_started) return;
  boot_log_started = 1;
  uint32_t mode = 0;
  if (!PE_parse_boot_argn("sheng-log", &mode, sizeof mode) || mode != 1) return;
  boot_log_buffer = (uint8_t *)IOMallocAligned(LogMsgBlocks * LogBlock, LogBlock);
  thread_t thread;
  if (!boot_log_buffer) printf("tb321fu log: not started, no buffer\n");
  else if (kernel_thread_start_priority(writer, 0, BASEPRI_KERNEL, &thread) != KERN_SUCCESS)
    printf("tb321fu log: not started, no thread\n");
  else thread_deallocate(thread);
}
