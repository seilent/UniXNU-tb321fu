// SPDX-License-Identifier: BSD-2-Clause
#include "../overlay/Platforms/Lenovo/tb321fuPkg/Include/DeadManShared.h"

#define GUNYAH_WDT_CONTROL   0x86000005
#define GUNYAH_WDT_SET_TIME  0x86000008

_Head:
  adr   x1, _Payload
  b     _Start

#if REQUIRES_KERNEL_HEADER == 1
_StackBase:
  .quad FD_BASE
_StackSize:
  .quad FD_SIZE + (_Payload - _Head)
  .quad 0
  .quad 0
  .quad 0
  .quad 0
  .ascii "ARM\x64"
  .long 0
#endif

_Start:
  mov   x19, x0
  mov   x20, x1
  mov   x21, xzr
  mov   x24, xzr
  ldr   x0, =DEAD_MAN_SCM_IO_READ
  mov   x1, #1
  ldr   x2, =DEAD_MAN_DLOAD_ADDR
  smc   #0
  orr   x21, x21, x0
  mov   w23, w1
  cbnz  w0, _SdiOff
  mov   w4, #DEAD_MAN_DLOAD_MASK
  bic   w3, w1, w4
  cmp   w3, w1
  b.eq  _SdiOff
  ldr   x0, =DEAD_MAN_SCM_IO_WRITE
  mov   x1, #2
  ldr   x2, =DEAD_MAN_DLOAD_ADDR
  smc   #0
  orr   x21, x21, x0

_SdiOff:
  ldr   x0, =DEAD_MAN_SCM_SDI_CONFIG
  mov   x6, xzr
  mov   x22, #16

_SdiLoop:
  mov   x1, #2
  mov   x2, #1
  mov   x3, xzr
  mov   x4, xzr
  mov   x5, xzr
  mov   x7, xzr
  smc   #0
  cmp   x0, #DEAD_MAN_SCM_INTERRUPTED
  b.ne  _Arm
  subs  x22, x22, #1
  b.ne  _SdiLoop

_Arm:
  mov   x25, x0
  ldr   x0, =GUNYAH_WDT_CONTROL
  mov   x1, #2
  mov   x2, xzr
  smc   #0
  ldr   x0, =GUNYAH_WDT_SET_TIME
  mov   x1, #DEAD_MAN_SHIM_TIMEOUT_MS
  mov   x2, #DEAD_MAN_SHIM_TIMEOUT_MS
  smc   #0
  orr   x24, x24, x0
  ldr   x0, =GUNYAH_WDT_CONTROL
  mov   x1, #3
  mov   x2, xzr
  smc   #0
  orr   x24, x24, x0
  mov   x0, #DEAD_MAN_BAND_SHIM_ARM
  ldr   w1, =DEAD_MAN_BAND_GREEN
  ldr   w2, =DEAD_MAN_BAND_ORANGE
  orr   w3, w21, w25
  cmp   w3, #0
  csel  w1, w1, w2, eq
  ldr   w2, =DEAD_MAN_BAND_RED
  cmp   w24, #0
  csel  w1, w1, w2, eq
  bl    _Band

  mov   x4, x20
  ldr   x5, =FD_BASE
  cmp   x4, x5
  beq   _Entry
  ldr   x6, =FD_SIZE

_CopyLoop:
  ldp   x2, x3, [x4], #16
  stp   x2, x3, [x5], #16
  subs  x6, x6, #16
  b.ne  _CopyLoop
  mov   x0, #DEAD_MAN_BAND_SHIM_COPY
  ldr   w1, =DEAD_MAN_BAND_BLUE
  bl    _Band
  ldr   x5, =FD_BASE

_Entry:
  dsb   sy
  mrs   x9, ctr_el0
  ubfx  x9, x9, #16, #4
  mov   x10, #4
  lsl   x9, x10, x9
  sub   x10, x9, #1
  bic   x8, x5, x10
  ldr   x7, =FD_SIZE
  add   x7, x5, x7

_CleanLoop:
  dc    cvac, x8
  add   x8, x8, x9
  cmp   x8, x7
  b.lo  _CleanLoop
  dsb   sy
  ic    iallu
  dsb   sy
  isb
  mov   x0, x19
  br    x5

_Band:
  ldr   x10, =DEAD_MAN_BAND_BASE
  ldr   x11, =DEAD_MAN_BAND_BYTES
  madd  x10, x0, x11, x10
  add   x11, x10, x11

_BandLoop:
  stp   w1, w1, [x10], #8
  cmp   x10, x11
  b.lo  _BandLoop
  dsb   sy
  ret

.text
.ltorg
.align 4

_Payload:
