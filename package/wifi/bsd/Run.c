// SPDX-License-Identifier: MIT
#include <sys/param.h>
#include <sys/socket.h>
#include <sys/device.h>
#include <sys/mbuf.h>
#include <sys/refcnt.h>
#include <sys/task.h>
#include <sys/timeout.h>
#include <machine/bus.h>
#include <net/if.h>
#include <net/if_var.h>
#include <net/if_media.h>
#include <net/route.h>
#include <netinet/in.h>
#include <netinet/if_ether.h>
#include <dev/pci/pcivar.h>

struct proc *curproc;
int ticks, hz = 100;
struct taskq *const systq = NULL;
struct taskq *const systqmp = NULL;
void panic(const char *format, ...) { for (;;) { } }
int tsleep_nsec(const volatile void *channel, int priority, const char *name, uint64_t ns) { return 0; }
void wakeup(const volatile void *channel) { }
void delay(u_int us) { }
time_t getuptime(void) { return 0; }
uint64_t getnsecuptime(void) { return 0; }
void getmicrouptime(struct timeval *now) { }
int ratecheck(struct timeval *last, const struct timeval *interval) { return 0; }
int ppsratecheck(struct timeval *last, int *count, int most) { return 0; }
int splnet(void) { return 0; }
void splx(int level) { }
void splassert(int level) { }
void rw_init(struct rwlock *lock, const char *name) { }
int rw_enter(struct rwlock *lock, int flags) { return 0; }
void rw_enter_write(struct rwlock *lock) { }
void rw_exit(struct rwlock *lock) { }
void rw_assert_wrlock(struct rwlock *lock) { }
void refcnt_init(struct refcnt *r) { }
void refcnt_take(struct refcnt *r) { }
int refcnt_rele(struct refcnt *r) { return 0; }
void refcnt_rele_wake(struct refcnt *r) { }
void refcnt_finalize(struct refcnt *r, const char *name) { }
struct taskq *taskq_create(const char *name, unsigned int threads, int ipl, unsigned int flags) { return NULL; }
void task_set(struct task *t, void (*function)(void *), void *argument) { }
int task_add(struct taskq *q, struct task *t) { return 0; }
int task_del(struct taskq *q, struct task *t) { return 0; }
void timeout_set(struct timeout *t, void (*function)(void *), void *argument) { }
void timeout_set_proc(struct timeout *t, void (*function)(void *), void *argument) { }
int timeout_add(struct timeout *t, int count) { return 0; }
int timeout_add_sec(struct timeout *t, int count) { return 0; }
int timeout_add_msec(struct timeout *t, uint64_t count) { return 0; }
int timeout_add_usec(struct timeout *t, uint64_t count) { return 0; }
int timeout_del(struct timeout *t) { return 0; }
void config_mountroot(struct device *device, void (*function)(struct device *)) { }
