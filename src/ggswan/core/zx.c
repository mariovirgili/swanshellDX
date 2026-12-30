// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * zxswan: the ZX Spectrum 48K, the machine around the Z80 (core/z80.c).
 *
 * Memory: 0000h-3FFFh the ROM (the user's, read from the card), 4000h-
 * FFFFh 48 KiB of RAM, the picture at 4000h-57FFh (bitmap) and 5800h-
 * 5AFFh (attributes). One 64 KiB array, as the SF-7000's (sfswan).
 *
 * Ports (the whole 16 bits: z80.h Z80_PORT under GGSWAN_ZX):
 * - even ports, the ULA. OUT: bits 0-2 the border, bit 3 MIC, bit 4 the
 *   speaker. IN: bits 0-4 the keyboard's half rows selected by A8-A15
 *   (a 0 selects a row; the rows ANDed), bit 6 EAR (no tape: as an issue
 *   3 machine, the speaker's bit as written), bits 5 and 7 1.
 * - A5 = 0 (and A0 = 1: 1Fh), the Kempston joystick: active high.
 * - any other odd port: what the ULA reads at that T-state ("floating
 *   bus"): the picture's bytes while it draws them, FFh elsewhere.
 *
 * Timing: 224 T-states a line, 312 lines; INT low for 32 T-states at the
 * frame's start (IM 1, IM 2 with FFh on the bus: z80.c). No contended
 * memory (the ULA's wait states): programs run a little faster than on
 * a Spectrum (some 5-15% of their time in RAM at 4000h-7FFFh).
 */
#ifdef GGSWAN_ZX
#include <string.h>
#include "z80.h"
#include "zx.h"
#ifdef GGSWAN_SF7000
#include "sf7000.h"   // (the WonderSwan's build: the recompiler's code map)
#include "../drc/drc.h"
#endif

zx_t zx;
uint16_t zx_e2;
uint8_t ZXFAR *zx_mem;
static const uint8_t ZXFAR *zx_rom;

// the current slice of z80_run: its start in the frame and its length
// (not static from patch 576: the recompiler's routine for the floating
// bus works the time out from them as zx_now does, drc_rt.c put_zxfb)
uint32_t zx_slice_start;
int32_t zx_slice_len;

uint32_t zx_now(void) {
    int32_t left = gg_cpu_left ? gg_cpu_left() : z80.cycles;
    return zx_slice_start + (uint32_t) (zx_slice_len - left);
}

__attribute__((weak)) void zx_platform_screen_write(uint16_t a) {
    (void) a;
}

void zx_init(uint8_t ZXFAR *mem64k, const uint8_t ZXFAR *rom16k) {
    zx_mem = mem64k;
    zx_rom = rom16k;
}

void zx_reset(void) {
    // (no ROM given: the one in 0000h-3FFFh already, never written)
    if (zx_rom)
        for (uint16_t a = 0; a < 0x4000; a++)
            zx_mem[a] = zx_rom[a];
    for (uint16_t a = 0x4000; a; a++)
        zx_mem[a] = 0;
    memset(&zx, 0, sizeof(zx));
    memset(zx.keys, 0x1F, sizeof(zx.keys));
    z80_reset();
}

/* === Memory === */

uint8_t z80_read(uint16_t a) {
    return zx_mem[a];
}

void z80_write(uint16_t a, uint8_t v) {
    if (a < 0x4000)
        return;                         // (the ROM)
    // (a byte it has already: nothing changes. For the picture its cell
    // is left as it is, patch 548; for translated code it is not a write
    // over it - patch 565: Atic Atac stores a NOP on the NOP in its
    // sprites' loops at every sprite, and each was the interpreter's for
    // good after the first)
    if (zx_mem[a] == v)
        return;
    zx_mem[a] = v;
    if (a < 0x5B00)
        zx_platform_screen_write(a);
#ifdef GGSWAN_SF7000
    // (the picture's too: code may be run from there)
    if (sf_cmap && sf_cmap[a >> SF_CMAP_SHIFT])
        gg_platform_code_write(a);   // (translated code there: written?)
#endif
}

/* === Ports === */

// the ULA's fetches in a line of the picture: in each 8 T-states,
// bitmap, attribute, bitmap + 1, attribute + 1, then 4 idle
static uint8_t floating_bus(void) {
    uint32_t t = zx_now();
    if (t < ZX_TOP_T)
        return 0xFF;
    t -= ZX_TOP_T;
    uint16_t line = (uint16_t) (t / ZX_LINE_T);
    uint16_t x = (uint16_t) (t % ZX_LINE_T);
    if (line >= 192 || x >= 128)
        return 0xFF;
    uint8_t k = x & 7;
    if (k >= 4)
        return 0xFF;
    uint8_t col = (uint8_t) ((x >> 3) * 2 + (k >> 1));
    if (k & 1)
        return zx_mem[0x5800 + (line >> 3) * 32 + col];
    return zx_mem[0x4000 | ((line & 0xC0) << 5) | ((line & 7) << 8) | ((line & 0x38) << 2) | col];
}

/*
 * A wait for the picture on the floating bus: IN A,(C) (C odd, B's bit 5
 * set: no Kempston), INC A, JR Z back to it (before it at most a DI, NOPs
 * and LD BC,nn). It turns until the ULA fetches a byte other than FFh,
 * some 500 times a frame from the frame's start to the picture's first
 * line; on the WonderSwan each turn an interpreted step. Arkanoid does it
 * every frame (8493h). The T-states of the turns until the next fetch
 * (the line's start, or its next 8 T-states) are given back here, whole
 * turns of the loop, for the caller to count as run: the IN then reads
 * what it would have read; no more than `left` (less 64) allows. 0: not
 * such a wait, or not now.
 */
int32_t zx_float_skip(uint16_t pc, int32_t left) {
    const uint8_t ZXFAR *m = zx_mem;
    if (m[pc] != 0xED || m[(uint16_t) (pc + 1)] != 0x78 || m[(uint16_t) (pc + 2)] != 0x3C
        || m[(uint16_t) (pc + 3)] != 0x28)
        return 0;
    uint16_t target = (uint16_t) (pc + 5 + (int8_t) m[(uint16_t) (pc + 4)]);
    if ((uint16_t) (pc - target) > 8)
        return 0;
    uint16_t turn = 12 + 4 + 12;
    for (uint16_t a = target; a != pc; ) {
        uint8_t op = m[a];
        if (op == 0xF3 || op == 0x00) { turn += 4; a++; }
        else if (op == 0x01) { turn += 10; a += 3; }
        else return 0;
        if ((uint16_t) (a - target) > (uint16_t) (pc - target))
            return 0;
    }
    uint8_t c = z80.c;
    if (!(c & 1) || !(c & 0x20) || floating_bus() != 0xFF)
        return 0;
    uint32_t t = zx_now(), wait;
    if (t < ZX_TOP_T) {
        wait = ZX_TOP_T - t;
    } else {
        uint32_t d = t - ZX_TOP_T;
        uint16_t line = (uint16_t) (d / ZX_LINE_T), x = (uint16_t) (d % ZX_LINE_T);
        // (after the picture: until the next frame's, as far as this
        // run goes - an interrupt, when enabled, comes at its end)
        wait = line >= 192 ? 0x7FFFFFFFu : x >= 128 ? ZX_LINE_T - x : 8 - (x & 7);
    }
    if (left < 64 + (int32_t) turn)
        return 0;
    if (wait > (uint32_t) (left - 64))
        wait = (uint32_t) (left - 64);
    return (int32_t) ((wait / turn) * turn);
}

uint8_t z80_in(z80_port_t port) {
    if (!(port & 1)) {
        uint8_t v = 0x1F;
        uint8_t hi = (uint8_t) (port >> 8);
        for (uint8_t r = 0; r < 8; r++)
            if (!(hi & (1u << r)))
                v &= zx.keys[r];
        return (uint8_t) (v | 0xA0 | (zx.ear ? 0x40 : 0));
    }
    if (!(port & 0x20))
        return zx.kempston;
    return floating_bus();
}

void z80_out(z80_port_t port, uint8_t v) {
    if (port & 1)
        return;
    zx.fe = v;
    zx.border = v & 7;
    zx.mic = (v >> 3) & 1;
    uint8_t ear = (v >> 4) & 1;
    if (ear != zx.ear) {
        if (zx.beep_n < ZX_BEEP_MAX)
            zx.beep_t[zx.beep_n++] = (uint16_t) (zx_now() >> 2);
        zx.ear = ear;
    }
}

/* === The frame === */

static void run_to(uint32_t t) {
    if (t <= zx.frame_t)
        return;
    zx_slice_start = zx.frame_t;
    zx_slice_len = (int32_t) (t - zx.frame_t);
    zx_e2 = (uint16_t) (t >> 1);
    // (z80_run returns the cycles left: 0 or less, the last instruction's
    // overrun, carried on)
    int32_t left = gg_cpu_run(zx_slice_len);
    zx.frame_t = (uint32_t) ((int32_t) t - left);
    zx_slice_len = 0;
    z80.cycles = 0;
}

void zx_run_frame(void) {
    zx.beep_n = 0;
    zx.beep_start = zx.ear;
    // (frame_t carries the last instruction's overrun into this frame)
    z80.irq = 1;
    // (patch 591) The INT line is low for 32 T-states and the Z80 looks
    // at it at every instruction's end: no instruction is that long, so
    // with the interrupts on a frame's interrupt is never lost. The
    // recompiler runs a block at a time, though, and the block that ended
    // the last frame can have gone further past its end than 32 T-states:
    // run_to(ZX_INT_T) then had nothing to run, and the interrupt was
    // never looked at. A wait loop of 37 T-states a turn lost 5 in 37
    // (Bruce Lee RX: 53 of 419 frames), a loop of 270 lost 9 in 10 -
    // every one a frame the game stood still for. The processor is now
    // entered for one T-state then: with the interrupts on it takes the
    // interrupt before anything else (drc_z80_run looks before the next
    // block; z80_run before the next instruction), late by what the block
    // overran, as it has always been late by an overrun under 32. With
    // them off it runs a block, or an instruction, as it does below.
    run_to(zx.frame_t < ZX_INT_T ? ZX_INT_T : zx.frame_t + 1);
    z80.irq = 0;
    // (in three: the recompiler's count of the cycles left, a 16-bit
    // one, is then the T-state's distance from the slice's end; drc.c.
    // Patch 594: the second ends where the picture is taken, zx.h - they
    // were thirds of the frame)
    run_to(ZX_PIC_T / 2);
    run_to(ZX_PIC_T);
    zx_platform_picture();
    run_to(ZX_FRAME_T);
    zx.frame_t -= ZX_FRAME_T;
    zx.border = zx.fe & 7;   // (the recompiler writes zx.fe only)
    zx.frame++;
    if (!(zx.frame & 15))
        zx.flash ^= 1;
}

/* === The keyboard === */

void zx_key(uint8_t row, uint8_t bit, uint8_t down) {
    if (row > 7 || bit > 4)
        return;
    if (down)
        zx.keys[row] &= (uint8_t) ~(1u << bit);
    else
        zx.keys[row] |= (uint8_t) (1u << bit);
}

// the half rows, from A8 (row 0) to A15 (row 7), bit 0 first
static const char key_rows[8][5] = {
    { 1, 'Z', 'X', 'C', 'V' },          // (1: CAPS SHIFT)
    { 'A', 'S', 'D', 'F', 'G' },
    { 'Q', 'W', 'E', 'R', 'T' },
    { '1', '2', '3', '4', '5' },
    { '0', '9', '8', '7', '6' },
    { 'P', 'O', 'I', 'U', 'Y' },
    { '\n', 'L', 'K', 'J', 'H' },
    { ' ', 2, 'M', 'N', 'B' },          // (2: SYMBOL SHIFT)
};
// with SYMBOL SHIFT: the character and the key
static const char sym_keys[][2] = {
    { '!', '1' }, { '@', '2' }, { '#', '3' }, { '$', '4' }, { '%', '5' },
    { '&', '6' }, { '\'', '7' }, { '(', '8' }, { ')', '9' }, { '_', '0' },
    { '<', 'R' }, { '>', 'T' }, { ';', 'O' }, { '"', 'P' }, { '^', 'H' },
    { '-', 'J' }, { '+', 'K' }, { '=', 'L' }, { ':', 'Z' }, { '?', 'C' },
    { '/', 'V' }, { '*', 'B' }, { ',', 'N' }, { '.', 'M' },
};

static uint8_t find_key(char c, uint8_t *row, uint8_t *bit) {
    for (uint8_t r = 0; r < 8; r++)
        for (uint8_t b = 0; b < 5; b++)
            if (key_rows[r][b] == c) {
                *row = r;
                *bit = b;
                return 1;
            }
    return 0;
}

uint8_t zx_char_key(char c, uint8_t *row, uint8_t *bit, uint8_t *shift) {
    *shift = 0;
    if (c >= 'a' && c <= 'z')
        c = (char) (c - 'a' + 'A');
    else if (c >= 'A' && c <= 'Z')
        *shift = 1;
    if (find_key(c, row, bit))
        return 1;
    for (uint8_t i = 0; i < sizeof(sym_keys) / sizeof(sym_keys[0]); i++)
        if (sym_keys[i][0] == c) {
            *shift = 2;
            return find_key(sym_keys[i][1], row, bit);
        }
    return 0;
}

/* === The tape === */

uint32_t zx_tape_size, zx_tape_pos;

void zx_tape_set(uint32_t size) {
    zx_tape_size = size;
    zx_tape_pos = 0;
}

// LD-BYTES: A the flag wanted, carry LOAD (else VERIFY), IX where, DE how
// many. The next block's bytes in (through z80_write: the picture's
// cells, code written over), then on to SA/LD-RET (053Fh: the border,
// EI, the BREAK test) as the ROM's loader returns there; carry set if all
// of it came in with a good checksum. Past the tape's end: none, carry
// clear (the program's own message, or LOAD again)
void zx_tape_trap(void) {
    uint8_t ok = 0;
    if (z80.pc == 0x0558) {
        // (0556h's INC D and EX AF,AF' done: the flag and carry in AF')
        uint8_t a = z80.a, f = z80.f;
        z80.a = z80.a_; z80.f = z80.f_;
        z80.a_ = a; z80.f_ = f;
        z80.d--;
    }
    if (zx_tape_pos + 2 <= zx_tape_size) {
        uint16_t len = (uint16_t) (zx_platform_tape_byte(zx_tape_pos)
                                   | zx_platform_tape_byte(zx_tape_pos + 1) << 8);
        uint32_t b = zx_tape_pos + 2;
        if (len > zx_tape_size - b) {
            // Incomplete block: consume the tail without reporting LOAD success.
            zx_tape_pos = zx_tape_size;
            len = 0;
        } else {
            zx_tape_pos = b + len;
        }
        uint16_t de = (uint16_t) (z80.d << 8 | z80.e), ix = (uint16_t) (z80.ixh << 8 | z80.ixl);
        if (len >= 2 && zx_platform_tape_byte(b) == z80.a) {
            uint16_t n = (uint16_t) (len - 2) < de ? (uint16_t) (len - 2) : de;
            uint8_t sum = z80.a;  // flag byte matched above
            uint8_t load = z80.f & 1;
            uint8_t same = 1;
            for (uint16_t k = 0; k < n; k++) {
                uint8_t v = zx_platform_tape_byte(b + 1 + k);
                sum ^= v;
                if (load) z80_write((uint16_t) (ix + k), v);
                else if (z80_read((uint16_t) (ix + k)) != v) same = 0;
            }
            // Include the remaining data and the checksum, even for short DE.
            for (uint16_t k = n + 1u; k < len; k++)
                sum ^= zx_platform_tape_byte(b + k);
            ix = (uint16_t) (ix + n);
            de = (uint16_t) (de - n);
            ok = de == 0 && sum == 0 && same;
        }
        z80.d = (uint8_t) (de >> 8); z80.e = (uint8_t) de;
        z80.ixh = (uint8_t) (ix >> 8); z80.ixl = (uint8_t) ix;
    }
    z80.f = (uint8_t) ((z80.f & ~1) | ok);
    z80.pc = 0x053F;
}

/* === Snapshots === */

static void set_af(uint8_t *a, uint8_t *f, const uint8_t ZXFAR *p) {
    *f = p[0];
    *a = p[1];
}

// .SNA (48K): 27 bytes of registers, then 4000h-FFFFh; PC on the stack
const char *zx_load_sna(const uint8_t ZXFAR *d, uint32_t n) {
    if (n != 27 + 0xC000)
        return "not a 48K .SNA (49,179 bytes)";
    zx_reset();
    for (uint16_t k = 0; k < 0xC000; k++) zx_mem[0x4000 + k] = d[27 + k];
    z80.i = d[0];
    z80.l_ = d[1]; z80.h_ = d[2];
    z80.e_ = d[3]; z80.d_ = d[4];
    z80.c_ = d[5]; z80.b_ = d[6];
    set_af(&z80.a_, &z80.f_, d + 7);
    z80.l = d[9]; z80.h = d[10];
    z80.e = d[11]; z80.d = d[12];
    z80.c = d[13]; z80.b = d[14];
    z80.iyl = d[15]; z80.iyh = d[16];
    z80.ixl = d[17]; z80.ixh = d[18];
    z80.iff1 = z80.iff2 = (d[19] >> 2) & 1;
    z80.r = d[20];
    set_af(&z80.a, &z80.f, d + 21);
    uint16_t sp = (uint16_t) (d[23] | d[24] << 8);
    z80.im = d[25] & 3;
    zx.border = d[26] & 7;
    zx.fe = zx.border;   // (zx_run_frame takes the border from zx.fe: black after a frame, until patch 560)
    // (RETN: the PC from the stack)
    z80.pc = (uint16_t) (zx_mem[sp] | zx_mem[(uint16_t) (sp + 1)] << 8);
    z80.sp = (uint16_t) (sp + 2);
    return 0;
}

// a .Z80 block: n bytes (compressed with ED ED count byte) to len bytes.
// (16-bit counts: gcc-ia16 made a far pointer plus a 32-bit index a
// 32-bit sum, its carry into the segment - dst[o++] wrote 16 bytes on,
// the snapshots' screens came out torn on the WonderSwan)
static const char *z80_unpack(const uint8_t ZXFAR *s, uint16_t n, uint8_t ZXFAR *dst, uint16_t len) {
    uint16_t i = 0, o = 0;
    while (i < n && o < len) {
        if ((uint16_t) (n - i) > 3 && s[i] == 0xED && s[i + 1] == 0xED) {
            uint8_t c = s[i + 2], v = s[i + 3];
            i += 4;
            while (c-- && o < len)
                dst[o++] = v;
        } else {
            dst[o++] = s[i++];
        }
    }
    return o == len ? 0 : "a block shorter than its memory";
}

const char *zx_load_z80(const uint8_t ZXFAR *d, uint32_t n32) {
    if (n32 < 30)
        return "too short for a .Z80";
    if (n32 > 0xFFFF)
        return "too long for a 48K .Z80";
    uint16_t n = (uint16_t) n32;
    zx_reset();
    z80.a = d[0]; z80.f = d[1];
    z80.c = d[2]; z80.b = d[3];
    z80.l = d[4]; z80.h = d[5];
    uint16_t pc = (uint16_t) (d[6] | d[7] << 8);
    z80.sp = (uint16_t) (d[8] | d[9] << 8);
    z80.i = d[10];
    uint8_t b12 = d[12] == 0xFF ? 1 : d[12];
    z80.r = (uint8_t) ((d[11] & 0x7F) | ((b12 & 1) << 7));
    zx.border = (b12 >> 1) & 7;
    zx.fe = zx.border;   // (as zx_load_sna)
    z80.e = d[13]; z80.d = d[14];
    z80.c_ = d[15]; z80.b_ = d[16];
    z80.e_ = d[17]; z80.d_ = d[18];
    z80.l_ = d[19]; z80.h_ = d[20];
    z80.a_ = d[21]; z80.f_ = d[22];
    z80.iyl = d[23]; z80.iyh = d[24];
    z80.ixl = d[25]; z80.ixh = d[26];
    z80.iff1 = d[27] ? 1 : 0;
    z80.iff2 = d[28] ? 1 : 0;
    z80.im = d[29] & 3;
    if (pc) {
        // version 1: 48K, 4000h-FFFFh (compressed: bit 5, an end mark)
        z80.pc = pc;
        if (b12 & 0x20)
            return z80_unpack(d + 30, (uint16_t) (n - 30), zx_mem + 0x4000, 0xC000);
        if (n < 30 + 0xC000)
            return "a version 1 .Z80 too short";
        for (uint16_t k = 0; k < 0xC000; k++) zx_mem[0x4000 + k] = d[30 + k];
        return 0;
    }
    // versions 2 and 3: a longer header, then blocks of 16 KiB
    if (n < 35)
        return "too short for a .Z80";
    uint16_t hl = (uint16_t) (d[30] | d[31] << 8);
    if (hl < 3 || (uint32_t) 32u + hl > n)
        return "invalid .Z80 extended header length";
    uint8_t hw = d[34];
    z80.pc = (uint16_t) (d[32] | d[33] << 8);
    // (48K: 0, 1 for version 2; 0, 1, 3 for version 3)
    if (!(hw == 0 || hw == 1 || (hl != 23 && hw == 3)))
        return "a 128K (or other machine) snapshot: not yet";
    uint16_t i = (uint16_t) (32u + hl);
    uint8_t got = 0;
    while ((uint16_t) (n - i) >= 3) {
        uint16_t len = (uint16_t) (d[i] | d[i + 1] << 8);
        uint8_t page = d[i + 2];
        i += 3;
        uint16_t at = page == 8 ? 0x4000 : page == 4 ? 0x8000 : page == 5 ? 0xC000 : 0;
        uint16_t size = len == 0xFFFF ? 0x4000 : len;
        if (size > (uint16_t) (n - i))
            return "a block past the file's end";
        if (at) {
            const char *e = 0;
            if (len == 0xFFFF)
                for (uint16_t k = 0; k < 0x4000; k++) zx_mem[at + k] = d[i + k];
            else
                e = z80_unpack(d + i, size, zx_mem + at, 0x4000);
            if (e)
                return e;
            got |= (uint8_t) (1u << (at >> 14));
        }
        i += size;
    }
    return got == (2 | 4 | 8) ? 0 : "a page of the 48K missing";
}
#endif   // GGSWAN_ZX
