// SPDX-License-Identifier: MIT
#pragma once

#ifndef NULL
#define NULL ((void *)0)
#endif
#ifndef __BSD_VISIBLE
#define __BSD_VISIBLE 1
#endif

#define __packed __attribute__((__packed__))
#define __aligned(x) __attribute__((__aligned__(x)))
#define __unused __attribute__((__unused__))
#define __used __attribute__((__used__))
#define __dead __attribute__((__noreturn__))
#define __pure __attribute__((__pure__))
#define __predict_true(x) __builtin_expect(((x) != 0), 1)
#define __predict_false(x) __builtin_expect(((x) != 0), 0)
#define __BEGIN_DECLS
#define __END_DECLS
#define offsetof(type, member) __builtin_offsetof(type, member)

typedef __INT8_TYPE__ int8_t;
typedef __INT16_TYPE__ int16_t;
typedef __INT32_TYPE__ int32_t;
typedef __INT64_TYPE__ int64_t;
typedef __UINT8_TYPE__ uint8_t;
typedef __UINT16_TYPE__ uint16_t;
typedef __UINT32_TYPE__ uint32_t;
typedef __UINT64_TYPE__ uint64_t;
typedef __INTPTR_TYPE__ intptr_t;
typedef __UINTPTR_TYPE__ uintptr_t;
typedef __SIZE_TYPE__ size_t;
typedef __PTRDIFF_TYPE__ ssize_t;
typedef uint8_t u_int8_t;
typedef uint16_t u_int16_t;
typedef uint32_t u_int32_t;
typedef uint64_t u_int64_t;
typedef unsigned char u_char;
typedef unsigned short u_short;
typedef unsigned int u_int;
typedef unsigned long u_long;
typedef int64_t quad_t;
typedef uint64_t u_quad_t;
typedef char *caddr_t;
typedef int64_t off_t;
typedef int64_t time_t;
typedef long suseconds_t;
typedef int clockid_t;
typedef uint8_t sa_family_t;
typedef uint32_t in_addr_t;
typedef uint16_t in_port_t;
typedef unsigned long vaddr_t;
typedef unsigned long paddr_t;
typedef unsigned long vsize_t;
typedef unsigned long psize_t;
typedef __builtin_va_list va_list;
typedef _Bool bool;
#define true 1
#define false 0

#define INT_MAX 0x7fffffff
#define INT_MIN (-INT_MAX - 1)
#define UINT_MAX 0xffffffffU
#define LONG_MAX 0x7fffffffffffffffL
#define ULONG_MAX 0xffffffffffffffffUL
#define USHRT_MAX 0xffff
#define UINT8_MAX 0xff
#define UINT16_MAX 0xffff
#define UINT32_MAX 0xffffffffU
#define UINT64_MAX 0xffffffffffffffffULL
#define INT32_MAX 0x7fffffff
#define INT64_MAX 0x7fffffffffffffffLL
#define SIZE_MAX ULONG_MAX
#define PATH_MAX 1024

#define PAGE_SHIFT 12
#define PAGE_SIZE (1 << PAGE_SHIFT)
#define PAGE_MASK (PAGE_SIZE - 1)
#define NBBY 8

#define MIN(a, b) (((a) < (b)) ? (a) : (b))
#define MAX(a, b) (((a) > (b)) ? (a) : (b))
#define nitems(a) (sizeof((a)) / sizeof((a)[0]))
#define howmany(x, y) (((x) + ((y) - 1)) / (y))
#define roundup(x, y) ((((x) + ((y) - 1)) / (y)) * (y))
#define powerof2(x) ((((x) - 1) & (x)) == 0)
#define SET(t, f) ((t) |= (f))
#define CLR(t, f) ((t) &= ~(f))
#define ISSET(t, f) ((t) & (f))
#define setbit(a, i) ((a)[(i) >> 3] |= 1 << ((i) & (NBBY - 1)))
#define clrbit(a, i) ((a)[(i) >> 3] &= ~(1 << ((i) & (NBBY - 1))))
#define isset(a, i) ((a)[(i) >> 3] & (1 << ((i) & (NBBY - 1))))
#define isclr(a, i) (((a)[(i) >> 3] & (1 << ((i) & (NBBY - 1)))) == 0)
#define ALIGNED_POINTER(p, t) ((((uintptr_t)(p)) & (sizeof(t) - 1)) == 0)
#define READ_ONCE(x) (*(volatile __typeof(x) *)&(x))
#define WRITE_ONCE(x, v) (*(volatile __typeof(x) *)&(x) = (v))

#define KASSERT(e) ((void)0)
#define KASSERTMSG(e, ...) ((void)0)
#define CTASSERT(e) _Static_assert(e, #e)

#define _LITTLE_ENDIAN 1234
#define _BIG_ENDIAN 4321
#define _PDP_ENDIAN 3412
#define _BYTE_ORDER _LITTLE_ENDIAN
#define LITTLE_ENDIAN _LITTLE_ENDIAN
#define BIG_ENDIAN _BIG_ENDIAN
#define PDP_ENDIAN _PDP_ENDIAN
#define BYTE_ORDER _BYTE_ORDER
#define swap16(x) __builtin_bswap16(x)
#define swap32(x) __builtin_bswap32(x)
#define swap64(x) __builtin_bswap64(x)
#define htole16(x) ((uint16_t)(x))
#define htole32(x) ((uint32_t)(x))
#define htole64(x) ((uint64_t)(x))
#define le16toh(x) ((uint16_t)(x))
#define le32toh(x) ((uint32_t)(x))
#define le64toh(x) ((uint64_t)(x))
#define letoh16(x) le16toh(x)
#define letoh32(x) le32toh(x)
#define letoh64(x) le64toh(x)
#define htobe16(x) swap16(x)
#define htobe32(x) swap32(x)
#define htobe64(x) swap64(x)
#define be16toh(x) swap16(x)
#define be32toh(x) swap32(x)
#define be64toh(x) swap64(x)
#define betoh16(x) swap16(x)
#define betoh32(x) swap32(x)
#define betoh64(x) swap64(x)
#define htons(x) swap16(x)
#define htonl(x) swap32(x)
#define ntohs(x) swap16(x)
#define ntohl(x) swap32(x)

struct timeval {
	time_t tv_sec;
	suseconds_t tv_usec;
};

struct timespec {
	time_t tv_sec;
	long tv_nsec;
};

#define timersub(a, b, r)                                 \
	do {                                              \
		(r)->tv_sec = (a)->tv_sec - (b)->tv_sec;  \
		(r)->tv_usec = (a)->tv_usec - (b)->tv_usec; \
		if ((r)->tv_usec < 0) {                   \
			(r)->tv_sec--;                    \
			(r)->tv_usec += 1000000;          \
		}                                         \
	} while (0)

static inline uint64_t SEC_TO_NSEC(uint64_t seconds)
{
	return seconds > UINT64_MAX / 1000000000ULL ? UINT64_MAX : seconds * 1000000000ULL;
}

static inline uint64_t MSEC_TO_NSEC(uint64_t milliseconds)
{
	return milliseconds > UINT64_MAX / 1000000ULL ? UINT64_MAX : milliseconds * 1000000ULL;
}

#define INFSLP UINT64_MAX
#define PWAIT 32
#define PCATCH 0x100

#define M_WAITOK 0x0001
#define M_NOWAIT 0x0002
#define M_CANFAIL 0x0004
#define M_ZERO 0x0008
#define M_DEVBUF 2
#define M_PCB 4
#define M_TEMP 127

#define LOG_WARNING 4
#define DLT_IEEE802_11 105
#define DLT_IEEE802_11_RADIO 127

#define IPL_NONE 0
#define IPL_SOFTNET 3
#define IPL_NET 6
#define IPL_MPSAFE 0x100

struct mutex {
	void *mtx_owner;
	int mtx_ipl;
};
#define MUTEX_INITIALIZER(ipl) { NULL, (ipl) }

struct rwlock {
	void *rwl_owner;
	const char *rwl_name;
};
#define RW_WRITE 0x0001
#define RW_READ 0x0002
#define RW_INTR 0x0010
#define RW_NOSLEEP 0x0040

struct cpumem;
struct proc {
	int p_unused;
};

extern struct proc *curproc;
extern int ticks, hz;

void *memcpy(void *, const void *, size_t);
void *memmove(void *, const void *, size_t);
void *memset(void *, int, size_t);
int memcmp(const void *, const void *, size_t);
int bcmp(const void *, const void *, size_t);
void bcopy(const void *, void *, size_t);
void bzero(void *, size_t);
void explicit_bzero(void *, size_t);
int timingsafe_bcmp(const void *, const void *, size_t);
int ffs(int);
int fls(int);
int strcmp(const char *, const char *);
int strncmp(const char *, const char *, size_t);
const void *bsearch(const void *, const void *, size_t, size_t, int (*)(const void *, const void *))
    __asm("_qwzk_bsearch");
size_t strlen(const char *);
size_t strnlen(const char *, size_t);
size_t strlcpy(char *, const char *, size_t);
int snprintf(char *, size_t, const char *, ...);
int printf(const char *, ...);
void log(int, const char *, ...);
void panic(const char *, ...) __dead;

static inline int abs(int value)
{
	return value < 0 ? -value : value;
}

static inline u_int min(u_int a, u_int b)
{
	return a < b ? a : b;
}

static inline u_int max(u_int a, u_int b)
{
	return a > b ? a : b;
}

uint32_t arc4random(void);
uint32_t arc4random_uniform(uint32_t);
void arc4random_buf(void *, size_t);

void *malloc(size_t, int, int);
void *mallocarray(size_t, size_t, int, int);
void free(void *, int, size_t);

int tsleep_nsec(const volatile void *, int, const char *, uint64_t);
void wakeup(const volatile void *);
void delay(u_int);
#define DELAY(n) delay(n)

time_t getuptime(void);
uint64_t getnsecuptime(void);
void getmicrouptime(struct timeval *);
int ratecheck(struct timeval *, const struct timeval *);
int ppsratecheck(struct timeval *, int *, int);

int splnet(void);
void splx(int);
void splassert(int);

void rw_init(struct rwlock *, const char *);
int rw_enter(struct rwlock *, int);
void rw_enter_write(struct rwlock *);
void rw_exit(struct rwlock *);
void rw_assert_wrlock(struct rwlock *);

int copyin(const void *, void *, size_t);
int copyout(const void *, void *, size_t);
int suser(struct proc *);
void counters_inc(struct cpumem *, unsigned int);
