// SPDX-License-Identifier: MIT
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

static jmp_buf ended;

unsigned int runJoinCases(void);

__attribute__((noreturn)) void caseFails(int line, unsigned int round)
{
    printf("FAIL: line %d, run %u\n", line, round);
    exit(1);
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

int main(void)
{
    printf("PASS: join: %u runs: joined, left, a wrong key, no answer, no known network, a scan with no end, a stop\n",
           runJoinCases());
    return 0;
}
