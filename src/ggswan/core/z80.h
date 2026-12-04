/**
 * ggswan - Game Gear emulator for the WonderSwan (nileswan)
 * Z80 interpreter core. Portable C: builds with host gcc (tests) and with
 * gcc-ia16 (Wonderful toolchain).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef GGSWAN_Z80_H_
#define GGSWAN_Z80_H_

#include <stdint.h>

typedef struct {
    // Pairs are stored low byte first (c before b...), so that the
    // recompiler can store and load them as 16-bit words (x86 is little
    // endian). A comes before F for the same reason (AL = A, AH = F).
    uint8_t a, f, c, b, e, d, l, h;
    uint8_t a_, f_, c_, b_, e_, d_, l_, h_;
    uint8_t ixl, ixh, iyl, iyh;
    uint16_t sp, pc;
    uint8_t i, r;
    uint8_t iff1, iff2, im;
    uint8_t halted;
    uint8_t ei_pending;  // EI: interrupts accepted after the next instruction
    uint8_t irq;         // level of the INT line (set by the machine)
    int32_t cycles;      // cycles left in the current z80_run() slice
} z80_t;

extern z80_t z80;

#define Z80_FLAG_C 0x01
#define Z80_FLAG_N 0x02
#define Z80_FLAG_P 0x04
#define Z80_FLAG_V 0x04
#define Z80_FLAG_3 0x08
#define Z80_FLAG_H 0x10
#define Z80_FLAG_5 0x20
#define Z80_FLAG_Z 0x40
#define Z80_FLAG_S 0x80

void z80_init(void);
void z80_reset(void);
/// Run for (about) the given number of cycles; returns the overrun (<= 0
/// means not all of them were used, > 0 means more were used).
int32_t z80_run(int32_t cycles);
/// Run one instruction (or take an interrupt), subtracting its cycles
void z80_step(void);
/// Set to make z80_run() return early (timing changed: see gg.c)
extern volatile uint8_t z80_break;
/// Non-maskable interrupt.
void z80_nmi(void);
#ifdef GGSWAN_COLECO
/// Non-maskable interrupt pending (rising edge from the VDP)
extern uint8_t z80_nmi_pending;
#endif

// Provided by the machine:
uint8_t z80_read(uint16_t addr);
void z80_write(uint16_t addr, uint8_t value);
// (zxswan: the whole 16-bit port, B or A on the high lines, as the
// Spectrum's ULA and keyboard decode them; the others: the low byte)
#ifdef GGSWAN_ZX
typedef uint16_t z80_port_t;
#define Z80_PORT(hi, lo) ((uint16_t) (((uint16_t) (hi) << 8) | (uint8_t) (lo)))
#else
typedef uint8_t z80_port_t;
#define Z80_PORT(hi, lo) ((uint8_t) (lo))
#endif
uint8_t z80_in(z80_port_t port);
void z80_out(z80_port_t port, uint8_t value);

#endif
