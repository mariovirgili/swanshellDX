// SPDX-License-Identifier: GPL-3.0-or-later
// zxswan: the ZX Spectrum 48K (core/zx.c). Its ROM is the user's
// (/NILESWAN/SPEC48.ROM on the card): never in this repository.
#ifndef GGSWAN_ZX_H_
#define GGSWAN_ZX_H_

#include <stdint.h>

#ifdef __ia16__
#define ZXFAR __far
#else
#define ZXFAR
#endif

// T-states: 224 a line, 312 lines a frame (64 above the picture, 192 of
// it, 56 below), 50.08 frames a second at 3.5 MHz
#define ZX_LINE_T 224u
#define ZX_LINES 312u
#define ZX_FRAME_T 69888u
#define ZX_TOP_T 14336u          // the picture's first line (64 x 224)
#define ZX_INT_T 32u             // the INT line held low this long at the frame's start

// the beeper (OUT FEh bit 4): its changes in a frame, with their T-state
#define ZX_BEEP_MAX 512

typedef struct {
    uint8_t border;              // 0-7 (OUT FEh bits 0-2)
    uint8_t ear;                 // OUT FEh bit 4 (the speaker)
    uint8_t mic;                 // OUT FEh bit 3
    uint8_t keys[8];             // the half rows (port FEh, A8-A15): bit 0-4, 0 pressed
    uint8_t kempston;            // port 1Fh: 0 right, 1 left, 2 down, 3 up, 4 fire (1 pressed)
    uint8_t flash;               // the FLASH attribute's phase (16 frames each)
    uint32_t frame;              // frames run
    uint16_t beep_n;             // the beeper's changes this frame
    uint8_t beep_start;          // the speaker's level at the frame's start
    uint16_t beep_t[ZX_BEEP_MAX / 64 * 64];   // (their T-states / 4: 0-17471)
    uint32_t frame_t;            // T-states run in this frame so far (zx_now)
    uint8_t fe;                  // the last byte written to the ULA (OUT FEh)
} zx_t;

extern zx_t zx;
// the end of the CPU's slice running, in T-states / 2 (the recompiler's
// OUT (FEh),A: the beeper's T-state, drc.c)
extern uint16_t zx_e2;
extern uint32_t zx_slice_start;   // (zx.c: the slice being run, for zx_now)
extern int32_t zx_slice_len;
// the Z80's 64 KiB: 0000h-3FFFh the ROM (writes ignored), 4000h-FFFFh RAM
extern uint8_t ZXFAR *zx_mem;

/// rom16k: copied into the memory by zx_reset; 0: the one there kept
void zx_init(uint8_t ZXFAR *mem64k, const uint8_t ZXFAR *rom16k);
/// T-states to count as run before the IN of a wait for the picture on
/// the floating bus at pc (IN A,(C); INC A; JR Z back), at most left - 64:
/// 0: none
int32_t zx_float_skip(uint16_t pc, int32_t left);
void zx_reset(void);
/// One frame: the interrupt at its start, 69,888 T-states (zx.frame_t)
void zx_run_frame(void);
/// The T-state of the frame the Z80 is at (for ports read or written)
uint32_t zx_now(void);
/// Snapshots: 0 if loaded, else what is wrong with the file
const char *zx_load_sna(const uint8_t ZXFAR *d, uint32_t n);
const char *zx_load_z80(const uint8_t ZXFAR *d, uint32_t n);
/// The keys of the Spectrum's keyboard: row 0-7 (the port's A8-A15), bit 0-4
void zx_key(uint8_t row, uint8_t bit, uint8_t down);
/// A character typed (letters, digits, space, Enter '\n'): its row and bit
/// (with CAPS SHIFT or SYMBOL SHIFT: *shift 1 or 2); 0 if none
uint8_t zx_char_key(char c, uint8_t *row, uint8_t *bit, uint8_t *shift);

/// The tape (.TAP: blocks of 2 bytes of length, then flag, data,
/// checksum), size bytes read through zx_platform_tape_byte; 0: none.
/// The ROM's loader, LD-BYTES (0556h, or 0558h for a loader that did its
/// first two instructions itself), then takes the next block at once:
/// zx_tape_trap, called by the CPU's runner when the PC is there
void zx_tape_set(uint32_t size);
extern uint32_t zx_tape_size, zx_tape_pos;
#define ZX_TAPE_TRAP(pc) (zx_tape_size && ((pc) == 0x0556 || (pc) == 0x0558))
void zx_tape_trap(void);
uint8_t zx_platform_tape_byte(uint32_t pos);

// (provided by the platform: a write to 4000h-5AFFh, the picture; may be
// empty)
void zx_platform_screen_write(uint16_t a);
/// (patch 594) The moment of the frame the picture is taken at: the beam
/// has come to character row 20, 50,176 T-states into the frame (zx.c
/// zx_run_frame). A television draws each line at its own time and games
/// know it: Arkanoid rubs its bat out once the beam has gone past and
/// draws it again before the beam is back, so that at the frame's end,
/// where the picture was taken until now, the bat is half there in two
/// frames of five. Three quarters down the picture what is drawn right
/// after the interrupt is done, and what waits for the beam to pass has
/// not begun.
#define ZX_PIC_T (ZX_TOP_T + 224u * 8u * 20u)
void zx_platform_picture(void);
// (the CPU: gg.c's, the interpreter's z80_run or the recompiler's, and
// the cycles it has left while it runs; the PC tools set them)
extern int32_t (*gg_cpu_run)(int32_t cycles);
extern int32_t (*gg_cpu_left)(void);

#endif
