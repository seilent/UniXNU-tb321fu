// SPDX-License-Identifier: MIT
#include <setjmp.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define SLABS 40

int runMbufCases(unsigned int *lost);
unsigned int runScanCases(void);
unsigned int runFrameCases(void);

static jmp_buf ended;
static unsigned int slabs;
static uint64_t state = 88172645463325252u;

__attribute__((noreturn)) void caseFails(int line, unsigned int round)
{
    printf("FAIL: line %d, round %u\n", line, round);
    exit(1);
}

__attribute__((noreturn)) void casePanic(const char *format)
{
    printf("FAIL: panic: %s\n", format);
    exit(1);
}

unsigned int caseRandom(unsigned int bound)
{
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    return (unsigned int)((state >> 20) % bound);
}

__attribute__((noreturn)) void caseEnd(void)
{
    longjmp(ended, 1);
}

int caseEnded(void (*step)(void))
{
    if (setjmp(ended)) {
        return 1;
    }
    step();
    return 0;
}

int caseFormat(char *text, size_t size, const char *format, va_list arguments)
{
    return vsnprintf(text, size, format, arguments);
}

void *caseTake(size_t bytes)
{
    return malloc(bytes);
}

void caseGive(void *memory)
{
    free(memory);
}

void *wifiWindowTake(size_t bytes, size_t align, uint32_t *iova)
{
    *iova = 0;
    if (slabs == SLABS) {
        return NULL;
    }
    slabs++;
    return aligned_alloc(align, bytes);
}

int main(void)
{
    unsigned int lost = 0;
    const int rounds = runMbufCases(&lost);

    printf("PASS: mbufs: %d steps on packets against plain copies, %u failed for lack of memory, none lost\n", rounds,
           lost);
    printf("PASS: scan: %u runs with networks, none, no end, a restart and an interface that stays up\n",
           runScanCases());
    printf("PASS: frames: %u frames each way, whole or in two parts, wrong sizes and no memory\n", runFrameCases());
    return 0;
}
