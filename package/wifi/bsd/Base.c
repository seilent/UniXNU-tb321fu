// SPDX-License-Identifier: MIT
#include <sys/param.h>
#include <sys/device.h>
#include <sys/errno.h>
#include "Host.h"

#define MOST_LINES 400
#define HOUR 3600000000000ULL
#define HEAD 16

int bcmp(const void *a, const void *b, size_t size)
{
	return memcmp(a, b, size);
}

void bcopy(const void *from, void *to, size_t size)
{
	memmove(to, from, size);
}

void explicit_bzero(void *memory, size_t size)
{
	memset(memory, 0, size);
	__asm__ volatile ("" : : "r"(memory) : "memory");
}

int timingsafe_bcmp(const void *a, const void *b, size_t size)
{
	const volatile uint8_t *one = a, *two = b;
	uint8_t differ = 0;

	for (size_t at = 0; at < size; at++)
		differ |= one[at] ^ two[at];
	return differ != 0;
}

int ffs(int value)
{
	return __builtin_ffs(value);
}

int fls(int value)
{
	return value == 0 ? 0 : 32 - __builtin_clz((unsigned int)value);
}

size_t strnlen(const char *text, size_t most)
{
	size_t length = 0;

	while (length < most && text[length] != '\0')
		length++;
	return length;
}

size_t strlen(const char *text)
{
	return strnlen(text, SIZE_MAX);
}

int strncmp(const char *a, const char *b, size_t most)
{
	for (; most != 0; a++, b++, most--) {
		if (*a != *b)
			return (int)(uint8_t)*a - (int)(uint8_t)*b;
		if (*a == '\0')
			break;
	}
	return 0;
}

int strcmp(const char *a, const char *b)
{
	return strncmp(a, b, SIZE_MAX);
}

size_t strlcpy(char *to, const char *from, size_t size)
{
	size_t length = strlen(from);

	if (size != 0) {
		size_t count = MIN(length, size - 1);

		memcpy(to, from, count);
		to[count] = '\0';
	}
	return length;
}

int snprintf(char *text, size_t size, const char *format, ...)
{
	va_list arguments;
	int length;

	__builtin_va_start(arguments, format);
	length = wifiHostFormat(text, size, format, arguments);
	__builtin_va_end(arguments);
	return length;
}

static int say(const char *format, va_list arguments)
{
	static char line[256];
	static uint32_t used, lines;
	static uint64_t since;
	int length = wifiHostFormat(line + used, sizeof(line) - used, format, arguments);

	if (length > 0)
		used = MIN(used + (uint32_t)length, (uint32_t)sizeof(line) - 1);
	if (used != 0 && (line[used - 1] == '\n' || used == sizeof(line) - 1)) {
		if (line[used - 1] == '\n')
			line[used - 1] = '\0';
		if (wifiNow() - since >= HOUR) {
			since = wifiNow();
			lines = 0;
		}
		if (lines < MOST_LINES)
			wifiHostSay(line);
		else if (lines == MOST_LINES)
			wifiHostSay("no more messages of the driver in this hour");
		lines = MIN(lines + 1, MOST_LINES + 1);
		used = 0;
	}
	return length;
}

int printf(const char *format, ...)
{
	va_list arguments;
	int length;

	__builtin_va_start(arguments, format);
	length = say(format, arguments);
	__builtin_va_end(arguments);
	return length;
}

void log(int level, const char *format, ...)
{
	va_list arguments;

	__builtin_va_start(arguments, format);
	say(format, arguments);
	__builtin_va_end(arguments);
}

void arc4random_buf(void *to, size_t size)
{
	wifiHostRandom(to, size);
}

uint32_t arc4random(void)
{
	uint32_t value;

	wifiHostRandom(&value, sizeof(value));
	return value;
}

uint32_t arc4random_uniform(uint32_t bound)
{
	uint32_t least, value;

	if (bound < 2)
		return 0;
	least = -bound % bound;
	do
		value = arc4random();
	while (value < least);
	return value % bound;
}

void *malloc(size_t size, int type, int flags)
{
	size_t *memory = size > SIZE_MAX - HEAD ? NULL : wifiHostTake(size + HEAD);

	if (memory == NULL) {
		if (!(flags & (M_NOWAIT | M_CANFAIL)))
			panic("no memory for the driver");
		return NULL;
	}
	*memory = size + HEAD;
	return (char *)memory + HEAD;
}

void *mallocarray(size_t count, size_t size, int type, int flags)
{
	if (size != 0 && count > SIZE_MAX / size)
		return malloc(SIZE_MAX, type, flags);
	return malloc(count * size, type, flags);
}

void free(void *memory, int type, size_t size)
{
	size_t *head;

	if (memory == NULL)
		return;
	head = (size_t *)((char *)memory - HEAD);
	if (size > *head - HEAD)
		panic("memory freed with a larger size");
	wifiHostGive(head, *head);
}

int copyin(const void *from, void *to, size_t size)
{
	memcpy(to, from, size);
	return 0;
}

int copyout(const void *from, void *to, size_t size)
{
	memcpy(to, from, size);
	return 0;
}

int suser(struct proc *process)
{
	return 0;
}

int loadfirmware(const char *name, u_char **data, size_t *size)
{
	size_t bytes;
	const void *file = wifiHostFirmware(name, &bytes);

	if (file == NULL)
		return ENOENT;
	*data = malloc(bytes, M_DEVBUF, M_NOWAIT);
	if (*data == NULL)
		return ENOMEM;
	memcpy(*data, file, bytes);
	*size = bytes;
	return 0;
}
