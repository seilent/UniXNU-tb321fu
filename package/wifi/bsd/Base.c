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
#include "Shim.h"

int bcmp(const void *a, const void *b, size_t n) { return 0; }
void bcopy(const void *from, void *to, size_t n) { }
void explicit_bzero(void *p, size_t n) { }
int timingsafe_bcmp(const void *a, const void *b, size_t n) { return 0; }
int ffs(int value) { return 0; }
int fls(int value) { return 0; }
int strcmp(const char *a, const char *b) { return 0; }
int strncmp(const char *a, const char *b, size_t n) { return 0; }
size_t strlen(const char *s) { return 0; }
size_t strnlen(const char *s, size_t n) { return 0; }
size_t strlcpy(char *to, const char *from, size_t n) { return 0; }
int snprintf(char *to, size_t n, const char *format, ...) { return 0; }
int printf(const char *format, ...) { return 0; }
void log(int level, const char *format, ...) { }
uint32_t arc4random(void) { return 0; }
uint32_t arc4random_uniform(uint32_t bound) { return 0; }
void arc4random_buf(void *p, size_t n) { }
void *malloc(size_t size, int type, int flags) { return NULL; }
void *mallocarray(size_t count, size_t size, int type, int flags) { return NULL; }
void free(void *p, int type, size_t size) { }
int copyin(const void *from, void *to, size_t n) { return 0; }
int copyout(const void *from, void *to, size_t n) { return 0; }
int suser(struct proc *p) { return 0; }
int loadfirmware(const char *name, u_char **data, size_t *size) { return 0; }
bool wifiFirmwareRead(void) { return false; }
void wifiFirmwareDrop(void) { }
void wifiAddress(uint8_t address[6]) { }
