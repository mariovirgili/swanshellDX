/**
 * ggswan - Game Gear emulator for the WonderSwan (nileswan)
 * Recompiler runtime: block cache, dispatcher, helper routine.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Translated code lives in DRC_CODE_BANKS PSRAM banks of 64 KiB, executed
 * through the linear ROM area at segments DRC_CODE_SEG, + 1000h... and
 * written through the RAM window (flash enabled). Each starts with two stubs:
 *   EXIT   (offset 0):    store AX CX DX BX BP into z80, reason = 0, RETF
 *   HELPER (offset 0x20): pop the return address into drc_st.resume, store
 *                         the registers, reason = 1, RETF
 * drc_enter() (drc_asm.s) loads the registers from z80 and far-calls a
 * block; the stubs return to it.
 */

#include <stddef.h>
#include <stdint.h>
#include <string.h>
#ifdef GGSWAN_HOST
#include <stdio.h>
#include <stdlib.h>
#include "wsshim.h"
#else
#include <ws.h>
#define IRAM(a) ((uint8_t*) (a))
#endif
#include "gg.h"
#ifdef GGSWAN_MSX
#include "msx.h"
#include "../drc/msx_link_fast.h"
#endif
#include "z80.h"
#ifdef GGSWAN_ZX
#include "zx.h"
#endif
#include "../drc/drc.h"
#include "drc_rt.h"

drc_state_t drc_st;
#ifdef GGSWAN_HOST
// (the PC tests mirror it at HOST_ST_ADDR, see drc_rt.h)
_Static_assert(sizeof(drc_state_t) <= HOST_ST_END - HOST_ST_ADDR, "drc_state_t too big");
_Static_assert(sizeof(z80_t) <= HOST_VDP_ADDR - HOST_Z80_ADDR, "z80_t too big");
_Static_assert(sizeof(gg_vdp_t) <= HOST_ST_ADDR - HOST_VDP_ADDR, "gg_vdp_t too big");
#endif
uint16_t drc_entry[2];   // far pointer used by drc_enter: offset, segment

#define STUB_EXIT   0x0000
#define STUB_EXIT_LNK 0x0008   // msxswan: the exits' short form (drc.c exit_x), 18 bytes
#define STUB_HELPER 0x0020
#define STUB_EXIT_NL  0x002C   // (after HELPER's 12 bytes), 18 bytes
#define STUB_DYN    0x0040
#define STUB_CLS    0x0DA0   // a VRAM byte outside tile data (drc.c)
#define STUB_NTW    0x1010   // OUTI / OUTI to a name table entry (drc.c)
#define STUB_TROW   0x0E90   // OUTI x 3 / OUT (BEh),A: a tile row (drc.c)
#define STUB_CRAM   0x01E0   // a byte to CRAM
#define STUB_OUTI   0x0240   // (OUTD: + DRC_OUTD_DELTA)
#if defined(GGSWAN_MSX)
#define STUB_LDI    0x05C0   // (LDD: + DRC_LDD_DELTA; msxswan: its low RAM path)
#elif defined(GGSWAN_SG1000)
#define STUB_LDI    0x0600   // (LDD: + DRC_LDD_DELTA)
#else
#define STUB_LDI    0x1220   // (LDD: + DRC_LDD_DELTA; GG/SMS: word-copy + LDD fast)
#define STUB_NT_RUN 0x1440   // batch name table run (put_nt_run)
#endif
#define STUB_HCALL  0x0730   // helpers called without leaving the block
#define STUB_LINE   0x0780   // the exits' common part, the line routine
#define STUB_CTL    0x0920   // OUT (BFh),A
#define STUB_ZXFB   STUB_CTL // zxswan: a read of the floating bus (put_zxfb; no SG-1000 build calls CTL's)
#define STUB_MAP    0x0B80   // a bank change of slot 1 or 2 (put_map)
#ifdef GGSWAN_SG1000
#define STUB_VCNT   0x0BF8   // IN A,(7Eh) (drc_emit_vcnt_stub)
#define STUB_VCNT_END STUB_PAIRS
#else
// (ggswan, smsswan: longer, in the room between OUTI's routine, which ends
// by 0610h there, and HCALL: LDI's is at 1220h in these builds)
#define STUB_VCNT   0x0640   // IN A,(7Eh) (drc_emit_vcnt_stub)
#define STUB_VCNT_END STUB_HCALL
#endif
#define STUB_MAP_END 0x0BF8  // (put_map's routines end by here)
#define STUB_PAIRS  0x0C48   // OUTI / OUTI / DEC L x 4 repeated (drc.c)
#define STUB_NT     0x0D20   // a name table byte (put_nt)
#define STUB_VWAIT  0x1110   // IN A,(7Eh) / CP n|AND A|OR A / JR|JP cc back (drc.c)
// (the VWAIT stub is 10Dh bytes since patch 253; only the host build checks
// that the stubs fit)
#ifdef GGSWAN_SG1000
#define CACHE_START 0x1220
#else
#define CACHE_START 0x1540
#endif
// translation buffer in free IRAM (between the font tiles and the mask tile)
#ifdef GGSWAN_SG1000
// sgswan: A600h-BEFFh are tiles there (main.c, sg_video.inc: the Game
// Gear's VRAM is not the WS's tiles, which leaves only what the screen
// needs of them): the buffer at C000h-D8FFh, the L0 cache after the flag
// tables, half the size (256 entries)
#define BUF_ADDR    0xC000
#define L0_ADDR     0xF200
#define L0_SIZE     0x0800
#else
#define BUF_ADDR    0xA600
/// DYN L0 cache: 512 direct-mapped entries of 8 bytes in free IRAM (in the
/// WS Color 4bpp mode C000-FDFF is free): Z80 pc (FFFF: empty), bank,
/// -, offset, segment of the block
#define L0_ADDR     0xD000
#define L0_SIZE     0x1000
#endif
/// block table key of the code in work RAM (banks are below 64)
#define RAM_KEY     0xFE
/// the L0 entry of Z80 address pc (the bank is in the entry): DYN and the
/// dispatcher index it the same way
#define L0_MASK     (L0_SIZE - 8)
#define L0_ENTRY(pc) (L0_ADDR + (((pc) << 3) & L0_MASK))
#define BUF_SIZE    0x1900
#ifdef GGSWAN_ZX
_Static_assert(BUF_ADDR == ZX_ST_BUF_ADDR && BUF_SIZE >= 512, "zxswan: the state's piece is the translator's buffer");
#endif

/*
 * Block table: hash of (Z80 address, ROM bank) -> code offset, 8192
 * entries in the PSRAM bank after the code cache, read through the linear
 * area (segment DRC_TABLE_SEG) and written through the RAM window:
 *   0000h: Z80 address (words)   4000h: code offset (words, 0 = empty)
 *   8000h: ROM bank (bytes)     A000h: code bank (bytes)
 */
#define HASH_SIZE 8192
#define T_PC   0x0000
#define T_OFF  0x4000
#define T_BANK 0x8000
#define T_CODE 0xA000
#define DRC_NOT_TRANSLATED 1   // (code offsets are even)

static uint16_t code_bank;   // first PSRAM bank of the code cache
static uint8_t cache_bank;   // code bank being filled (0..DRC_CODE_BANKS-1)
static uint16_t cache_top;
static uint8_t victim;
static uint16_t pending_link, pending_seg;   // exit to link to the next block
#ifdef GGSWAN_MSX
// SP in low RAM: MSX_LOW_KEY on the keys (msx_low_set); _off: never (a test)
uint8_t drc_msx_low, drc_msx_low_off;
// (patch 595) blocks for SP anywhere (drc.h MSX_ANY_KEY); _off: none (a
// test). MSX_ANY_ON: this cartridge has them - its keys leave the bit
// free, page 3 is the RAM; MSX_ANY_HERE: and pc is its code
uint8_t drc_msx_any_off;
#define MSX_ANY_ON() (!drc_msx_any_off && !drc_no_fast && msx.p3_ram && msx.rom_banks8 < MSX_ANY_KEYS - 1)
#define MSX_ANY_HERE(pc) ((uint16_t) ((pc) - 0x4000u) < 0x8000u && drc_st.msx_keys[(pc) >> 13] < 0xFD && MSX_ANY_ON())
#endif
static uint16_t run_pc;   // pc when drc_z80_run last returned
static drc_env_t env;
uint32_t drc_stat_blocks, drc_stat_flushes, drc_stat_interp, drc_stat_irq;
uint16_t drc_diag_irq_line;   // (diagnostics: the line of the last interrupt taken in C)
uint16_t drc_last_interp_pc;
uint16_t drc_step_pc[DRC_STEP_PCS], drc_step_n[DRC_STEP_PCS];
static void step_note(uint16_t pc) {
    uint8_t low = 0;
    for (uint8_t i = 0; i < DRC_STEP_PCS; i++) {
        if (drc_step_n[i] && drc_step_pc[i] == pc) {
            if (drc_step_n[i] != 0xFFFF) drc_step_n[i]++;
            return;
        }
        if (drc_step_n[i] < drc_step_n[low]) low = i;
    }
    drc_step_pc[low] = pc;
    if (drc_step_n[low] != 0xFFFF) drc_step_n[low]++;
}
uint16_t drc_last_tr_pc;   // (diagnostics: the last block translated)
/// far address of drc_helper_tramp (drc_asm.s fills it in), called by the
/// HCALL stub
uint16_t drc_tramp[2];

// Write to PSRAM bank code_bank + which through the RAM window
static void psram_write(uint8_t which, uint16_t off, const uint8_t *src, uint16_t len) {
    outportb(WS_CART_BANK_FLASH_PORT, WS_CART_BANK_FLASH_ENABLE);
    outportw(WS_CART_EXTBANK_RAM_PORT, code_bank + which);
    uint8_t __far *dst = MK_FP(0x1000, off);
    if (src) {
        // (in pieces: see l0_clear; a long block or the routines of a code
        // bank are 4 KiB and more)
        while (len > 256) {
            _fmemcpy(dst, src, 256);
            dst += 256;
            src += 256;
            len -= 256;
        }
        _fmemcpy(dst, src, len);
    } else {
        for (uint16_t i = 0; i < len; i++)
            dst[i] = 0;
    }
    ws_ram_window_restore();   // back to Game Gear slot 2 (main.c)
}

uint16_t drc_code_bank(void) { return code_bank; }

// a block table entry (code == 0xFF: leave T_CODE alone), in one window
// switch instead of one per field
static void table_put(uint16_t h, uint16_t pc, uint16_t off, uint8_t bank, uint8_t code) {
    outportb(WS_CART_BANK_FLASH_PORT, WS_CART_BANK_FLASH_ENABLE);
    outportw(WS_CART_EXTBANK_RAM_PORT, code_bank + DRC_CODE_BANKS);
    uint16_t __far *w = MK_FP(0x1000, 0);
    uint8_t __far *b = MK_FP(0x1000, 0);
    w[(T_PC / 2) + h] = pc;
    w[(T_OFF / 2) + h] = off;
    b[T_BANK + h] = bank;
    if (code != 0xFF)
        b[T_CODE + h] = code;
    ws_ram_window_restore();   // back to Game Gear slot 2 (main.c)
}

static void code_write(uint16_t off, const uint8_t *src, uint16_t len) {
    psram_write(cache_bank, off, src, len);
#ifdef GGSWAN_HOST
    host_code_changed();
#endif
}

// point the JMP at link (code bank of segment seg) at offset target
// point the jump at link (in code segment seg) at target_seg:target; a
// guarded exit (to another slot) also gets the bank it is valid for
static void link_patch(uint16_t seg, uint16_t link, uint16_t target_seg, uint16_t target,
                       uint8_t guard, uint8_t bank) {
    if (!guard && target_seg == seg) {
        int16_t near8 = (int16_t) (target - link);
        const uint8_t __far *g = MK_FP(seg, link - 2);
        if (g[0] == 0x7E && near8 >= -128 && near8 <= 127) {
            uint8_t j4[4] = { 0x7F, (uint8_t) near8, 0xEB, 0x03 };
            outportb(WS_CART_BANK_FLASH_PORT, WS_CART_BANK_FLASH_ENABLE);
            outportw(WS_CART_EXTBANK_RAM_PORT, code_bank + ((seg - DRC_CODE_SEG) >> 12));
            uint8_t __far *dst = MK_FP(0x1000, link - 2);
            for (uint8_t i = 0; i < 4; i++)
                dst[i] = j4[i];
            ws_ram_window_restore();
#ifdef GGSWAN_HOST
            host_code_changed();
#endif
            return;
        }
    }
    uint8_t j[5];
    if (target_seg == seg) {
        uint16_t rel = target - (link + 3);
        j[0] = 0xE9; j[1] = rel; j[2] = rel >> 8; j[3] = 0x90; j[4] = 0x90;
    } else {
        j[0] = 0xEA; j[1] = target; j[2] = target >> 8; j[3] = target_seg; j[4] = target_seg >> 8;
    }
    // (one window switch for the jump and the guard byte)
    outportb(WS_CART_BANK_FLASH_PORT, WS_CART_BANK_FLASH_ENABLE);
    outportw(WS_CART_EXTBANK_RAM_PORT, code_bank + ((seg - DRC_CODE_SEG) >> 12));
    uint8_t __far *dst = MK_FP(0x1000, link);
    for (uint8_t i = 0; i < 5; i++)
        dst[i] = j[i];
    if (guard)
        dst[-3] = bank;
    ws_ram_window_restore();
#ifdef GGSWAN_HOST
    host_code_changed();
#endif
}

// a DYN exit with a 4-way PIC (drc.c, exit_reg) whose unlinked way jump is
// at link: follow L_k (EB rel8) -> X_k (mov [link], L_k) -> X_IC (mov [ic]),
// patch cmp reg, pc; jne W_{k+1} [and optional bank check] + link_patch (or
// EB skip to W_{k+1} on !ok); returns 0 if link is not a PIC way
static uint8_t ic_link(uint16_t seg, uint16_t link, uint16_t pc, uint16_t target_seg,
                       uint16_t target, uint8_t bank) {
    const uint8_t __far *p = MK_FP(seg, link);
    if (p[0] != 0xEB || p[1] >= 0x80)
        return 0;
    uint16_t xoff = (uint16_t) (link + 2 + p[1]);
    const uint8_t __far *x = MK_FP(seg, xoff);
    uint16_t lk = env.state_addr + offsetof(drc_state_t, link);
    if (x[0] != 0xC7 || x[1] != 0x06 || x[2] != (uint8_t) lk || x[3] != (uint8_t) (lk >> 8))
        return 0;
    uint16_t ic_off = (x[6] == 0xEB && x[7] < 0x80)
        ? (uint16_t) (xoff + 8 + x[7]) : (uint16_t) (xoff + 6);
    const uint8_t __far *icp = MK_FP(seg, ic_off);
    uint16_t ic = env.state_addr + offsetof(drc_state_t, ic);
    if (icp[0] != 0xC6 || icp[1] != 0x06 || icp[2] != (uint8_t) ic || icp[3] != (uint8_t) (ic >> 8))
        return 0;
    __attribute__((unused)) uint8_t slot = icp[4] - 1;
#ifdef GGSWAN_SF7000
    uint8_t lform = 0;
    uint8_t ok = 1;
    uint8_t needs_bank = 0;
    (void) bank;
#elif defined(GGSWAN_MSX)
    uint8_t lform = 1;
    uint8_t ok = (pc < 0xC000 && bank < 0xFD);
    uint8_t needs_bank = ok;
#elif defined(GGSWAN_COLECO)
    uint8_t lform = env.cv_megacart && slot < 3;
    uint8_t ok = (pc < 0x2000 || pc >= 0x8000);
    uint8_t needs_bank = lform && ok && pc >= 0xC000;
#else
    uint8_t lform = (slot == 0);
    uint8_t ok = lform ? (pc < 0x8000) : (pc < 0xC000 && ((pc >> 14) == 0 || (pc >> 14) == slot));
    uint8_t needs_bank = lform && ok && pc >= 0x4000;
#endif
    uint16_t cmp_off = lform ? (uint16_t) (link - 13) : (uint16_t) (link - 6);
    const uint8_t __far *c = MK_FP(seg, cmp_off);
    if (c[0] != 0x39)
        return 0;
    uint8_t reg16 = c[1] & 7;
    outportb(WS_CART_BANK_FLASH_PORT, WS_CART_BANK_FLASH_ENABLE);
    outportw(WS_CART_EXTBANK_RAM_PORT, code_bank + ((seg - DRC_CODE_SEG) >> 12));
    uint8_t __far *dst = MK_FP(0x1000, cmp_off);
    if (ok) {
        uint8_t cmp[6] = {
            0x81, (uint8_t) (0xF8 | reg16), (uint8_t) pc, (uint8_t) (pc >> 8),
            0x75, (uint8_t) (lform ? 12 : 5)             // jne W_{k+1}
        };
        for (uint8_t i = 0; i < 6; i++)
            dst[i] = cmp[i];
#ifdef GGSWAN_MSX
        if (needs_bank) {
            // msxswan: check the target's 8 KiB page key (msx_keys[pc >> 13]);
            // jne +5 skips 5B L_k to W_{k+1}
            uint16_t km = env.state_addr + offsetof(drc_state_t, msx_keys) + (pc >> 13);
            uint8_t chk[7] = { 0x80, 0x3E, (uint8_t) km, (uint8_t) (km >> 8), bank, 0x75, 5 };
            uint8_t __far *gd = MK_FP(0x1000, link - 7);
            for (uint8_t i = 0; i < 7; i++)
                gd[i] = chk[i];
        }
#elif defined(GGSWAN_COLECO)
        if (needs_bank) {
            // MegaCart: check C000h-FFFFh bank (keys[0]); jne +5 skips 5B L_k to W_{k+1}
            uint16_t k0 = env.state_addr + offsetof(drc_state_t, keys);
            uint8_t chk[7] = { 0x80, 0x3E, (uint8_t) k0, (uint8_t) (k0 >> 8), bank, 0x75, 5 };
            uint8_t __far *gd = MK_FP(0x1000, link - 7);
            for (uint8_t i = 0; i < 7; i++)
                gd[i] = chk[i];
        }
#elif !defined(GGSWAN_SF7000)
        if (needs_bank) {
            // slot 0 -> slot 1: check keys[2]; jne +5 skips 5B L_k to W_{k+1}
            uint16_t k2 = env.state_addr + offsetof(drc_state_t, keys) + 2;
            uint8_t chk[7] = { 0x80, 0x3E, (uint8_t) k2, (uint8_t) (k2 >> 8), bank, 0x75, 5 };
            uint8_t __far *gd = MK_FP(0x1000, link - 7);
            for (uint8_t i = 0; i < 7; i++)
                gd[i] = chk[i];
        }
#endif
    } else {
        // Unlinkable target: skip this way to W_{k+1} (leaves later ways open)
        dst[0] = 0xEB;
        dst[1] = lform ? 16 : 9;
    }
    ws_ram_window_restore();
#ifdef GGSWAN_HOST
    host_code_changed();
#endif
    if (ok) {
        // When lform needs no bank check, patch directly at link - 7 (eliminates EB 05)
        uint16_t patch_at = (lform && !needs_bank) ? (uint16_t) (link - 7) : link;
        link_patch(seg, patch_at, target_seg, target, 0, 0);
    }
    return 1;
}

static uint8_t *put_store_regs(uint8_t *p) {
    uint16_t z = env.z80_addr;
    *p++ = 0xA3; *p++ = z; *p++ = z >> 8;                                   // mov [a], ax
    *p++ = 0x89; *p++ = 0x0E; *p++ = (z + 2); *p++ = (z + 2) >> 8;          // mov [c], cx
    *p++ = 0x89; *p++ = 0x16; *p++ = (z + 4); *p++ = (z + 4) >> 8;          // mov [e], dx
    *p++ = 0x89; *p++ = 0x1E; *p++ = (z + 6); *p++ = (z + 6) >> 8;          // mov [l], bx
    uint16_t sp = z + offsetof(z80_t, sp);
    *p++ = 0x89; *p++ = 0x2E; *p++ = sp; *p++ = sp >> 8;                    // mov [sp], bp
    return p;
}

/*
 * LINE (at STUB_LINE; EXIT jumps here): the common part of the exits, and
 * before it the line routine. A block that ran out of cycles at the start
 * of the line of the next line interrupt (the common case in games with
 * line interrupts on many lines: Super Monaco GP on every line, Sonic
 * Spinball every 8) does not go back to C:
 * the line starts here (as gg_fast_line), the interrupt is taken (IM 1, as
 * the dispatcher) and the code goes on at the block of 0038h, or through
 * DYN at pc if the Z80 does not take it now. Anything else: the usual exit
 * (registers stored, back to drc_enter). The same conditions and the same
 * results as drc_fast_reentry (C), with the Z80 registers still in the x86
 * ones. Returns the offset of the common part (for HELPER).
 */
#ifdef GGSWAN_SG1000
// (the TMS9918A's builds: no line interrupt, fl_off is always 1 there and
// nothing past the first checks ever runs; the routine as it was)
static uint16_t put_line(uint8_t *stub) {
    uint8_t *p = stub + STUB_LINE;
    uint16_t a;
#define PB(x) (*p++ = (x))
#define PW(x) (a = (x), *p++ = a, *p++ = a >> 8)
#define S_(f) ((uint16_t) (env.state_addr + offsetof(drc_state_t, f)))
#define Z_(f) ((uint16_t) (env.z80_addr + offsetof(z80_t, f)))
#define V_(f) ((uint16_t) (env.vdp_addr + offsetof(gg_vdp_t, f)))
    uint8_t *bail[4]; uint8_t nb = 0;
    uint8_t *common, *tramp;
    // a conditional jump to common: backwards, through a "jmp common" put
    // in reach when common is too far
#define BAIL(op) do { \
        if (p + 2 - tramp > 120) { \
            uint16_t r_ = (uint16_t) (common - (p + 5)); \
            PB(0xEB); PB(3); tramp = p; PB(0xE9); PW(r_); \
        } \
        uint8_t b_ = (uint8_t) (tramp - (p + 2)); \
        PB(op); PB(b_); \
    } while (0)
    // EXIT2: out of cycles, line routine on?
    PB(0x83); PB(0x3E); PW(S_(cycles)); PB(0);       // cmp word [cycles], 0
    PB(0x7F); bail[nb++] = p++;                      // jg common
    PB(0x80); PB(0x3E); PW(S_(fl_off)); PB(0);       // cmp byte [fl_off], 0
    PB(0x74); uint8_t *to_line = p++;                // je LINE
    common = tramp = p;
    for (uint8_t i = 0; i < nb; i++) *bail[i] = (uint8_t) (common - (bail[i] + 1));
    p = put_store_regs(p);
    uint16_t cur_seg = S_(cur_seg);
    PB(0x8C); PB(0x0E); PW(cur_seg);                 // mov [cur_seg], cs
    PB(0xCB);                                        // retf
    *to_line = (uint8_t) (p - (to_line + 1));
    // LINE: the checks (nothing changed yet)
    PB(0x80); PB(0x3E); PW(S_(ram_fail)); PB(0);     // cmp byte [ram_fail], 0
    BAIL(0x75);                                      // jne common
    PB(0x8B); PB(0x36); PW(S_(cycles));              // mov si, [cycles]
    PB(0x03); PB(0x36); PW(S_(left_base));           // add si, [left_base] (left)
    PB(0x83); PB(0xFE); PB(0x00);                    // cmp si, 0
    BAIL(0x7F);                                      // jg common
    PB(0x81); PB(0xFE); PW((uint16_t) -GG_CYCLES_PER_LINE);   // cmp si, -228
    BAIL(0x7E);                                      // jle common
    PB(0xF6); PB(0x06); PW(V_(reg)); PB(0x10);       // test byte [reg0], 10h
    BAIL(0x74);                                      // jz common (no line interrupt)
    // (the interrupt's line: started + line_counter, where the counter
    // reaches zero; the lines before it start here too, nothing happens
    // on them: a wait loop ends its run early, lines before)
    PB(0x8B); PB(0x36); PW(V_(started));             // mov si, [started]
    PB(0x85); PB(0xF6);                              // test si, si
    BAIL(0x74);                                      // jz common (line 0)
    PB(0x8B); PB(0x3E); PW(V_(reg) + 10);            // mov di, [reg10]
    PB(0x81); PB(0xE7); PW(0x00FF);                  // and di, FFh (r)
    PB(0x81); PB(0xFF); PW(128);                     // cmp di, 128
    BAIL(0x73);                                      // jae common
    PB(0x01); PB(0xF7);                              // add di, si
    PB(0x47);                                        // inc di
    PB(0x50);                                        // push ax
    PB(0xA0); PW(V_(line_counter));                  // mov al, [line_counter]
    PB(0x30); PB(0xE4);                              // xor ah, ah
    PB(0x01); PB(0xC7);                              // add di, ax (e + r + 1)
    PB(0xB4); PB(GG_CYCLES_PER_LINE);                // mov ah, 228
    PB(0xF6); PB(0xE4);                              // mul ah (line_counter * 228)
    PB(0x03); PB(0x06); PW(V_(line_pos));            // add ax, [line_pos] (e * 228)
    PB(0x89); PB(0xC6);                              // mov si, ax
    PB(0x58);                                        // pop ax
#ifdef GGSWAN_SMS
    PB(0x3B); PB(0x3E); PW(V_(present_m1));          // cmp di, [present - 1] (191 or 223)
#else
    PB(0x81); PB(0xFF); PW(GG_PRESENT_LINE - 1);     // cmp di, 167
#endif
    BAIL(0x73);                                      // jae common (next not in the view)
    PB(0x83); PB(0x3E); PW(V_(frame_given) + 2); PB(0);   // cmp word [frame_given + 2], 0
    BAIL(0x75);                                      // jne common
    PB(0x3B); PB(0x36); PW(V_(frame_given));         // cmp si, [frame_given] (e * 228)
    BAIL(0x75);                                      // jne common
    PB(0x80); PB(0x3E); PW(Z_(ei_pending)); PB(0);   // cmp byte [ei_pending], 0
    BAIL(0x75);                                      // jne common
    PB(0x80); PB(0x3E); PW(Z_(halted)); PB(0);       // cmp byte [halted], 0
    BAIL(0x75);                                      // jne common
    PB(0x80); PB(0x3E); PW(Z_(iff1)); PB(0);         // cmp byte [iff1], 0
    PB(0x74); uint8_t *no_irq = p++;                 // je NOIRQ
    PB(0x80); PB(0x3E); PW(Z_(im)); PB(2);           // cmp byte [im], 2
    BAIL(0x74);                                      // je common
    PB(0x8D); PB(0x7E); PB(0xFE);                    // lea di, [bp - 2]
#ifdef GGSWAN_MSX
    // (msxswan: never here, the dispatcher takes it: the stack is at
    // E000h-FFFFh, or in low RAM, not [bp + ram_delta])
    PB(0x81); PB(0xFF); PW(0xFFFF);                  // cmp di, FFFFh
    BAIL(0x72);                                      // jb common
    PB(0x81); PB(0xFF); PW(0x0000);                  // cmp di, 0
    BAIL(0x73);                                      // jae common
#else
    PB(0x81); PB(0xFF); PW(0xC000);                  // cmp di, C000h
    BAIL(0x72);                                      // jb common
    PB(0x81); PB(0xFF); PW(0xDFFF);                  // cmp di, DFFFh
    BAIL(0x73);                                      // jae common
#endif
    // start the line, take the interrupt
    PB(0xE8); uint8_t *call1 = p; PW(0);             // call START
    PB(0xC6); PB(0x06); PW(Z_(iff1)); PB(0);         // iff1 = 0
    PB(0xC6); PB(0x06); PW(Z_(iff2)); PB(0);         // iff2 = 0
    PB(0x50);                                        // push ax
    PB(0xA0); PW(Z_(r));                             // mov al, [r]
    PB(0x88); PB(0xC4);                              // mov ah, al
    PB(0xFE); PB(0xC0);                              // inc al
    PB(0x25); PW(0x807F);                            // and ax, 807Fh
    PB(0x08); PB(0xE0);                              // or al, ah
    PB(0xA2); PW(Z_(r));                             // mov [r], al
    PB(0x8D); PB(0x6E); PB(0xFE);                    // lea bp, [bp - 2]
    PB(0x8B); PB(0x36); PW(Z_(pc));                  // mov si, [pc]
    PB(0x89); PB(0xB6); PW((uint16_t) env.ram_delta);   // mov [bp + RAM], si (push pc)
    PB(0xC7); PB(0x06); PW(Z_(pc)); PW(0x0038);      // pc = 0038h
    PB(0x83); PB(0x2E); PW(S_(cycles)); PB(13);      // sub word [cycles], 13
#ifndef GGSWAN_HOST
    PB(0x83); PB(0x06); PW((uint16_t) &drc_stat_irq); PB(1);          // add word [stat_irq], 1
    PB(0x83); PB(0x16); PW((uint16_t) &drc_stat_irq + 2); PB(0);      // adc word [stat_irq + 2], 0
#endif
    // the block at 0038h, if known for this slot 0 bank; else DYN
    PB(0x83); PB(0x3E); PW(S_(fast38) + 2); PB(0);   // cmp word [fast38 + 2], 0
    PB(0x74); uint8_t *to_dyn1 = p++;                // je DYN
    PB(0xA0); PW(S_(keys) + 1);                      // mov al, [keys + 1] (slot 0)
    PB(0x3A); PB(0x06); PW(S_(fast38_bank));         // cmp al, [fast38_bank]
    PB(0x58);                                        // pop ax
    PB(0x75); uint8_t *to_dyn2 = p++;                // jne DYN
    PB(0xFF); PB(0x2E); PW(S_(fast38));              // jmp far [fast38]
    // NOIRQ: start the line, on at pc through DYN
    *no_irq = (uint8_t) (p - (no_irq + 1));
    PB(0xE8); uint8_t *call2 = p; PW(0);             // call START
    PB(0x50);                                        // push ax (as above)
    *to_dyn1 = (uint8_t) (p - (to_dyn1 + 1));        // (DYN with ax pushed)
    PB(0x58);                                        // pop ax
    *to_dyn2 = (uint8_t) (p - (to_dyn2 + 1));
    {
        uint16_t r_ = (uint16_t) (env.dyn_off - (uint16_t) (p + 3 - stub));
        PB(0xE9); PW(r_);                            // jmp DYN
    }
    // START: the line starts (as gg_fast_line); SI, DI only
    uint8_t *start = p;
    {
        uint16_t r1 = (uint16_t) (start - (call1 + 2)), r2 = (uint16_t) (start - (call2 + 2));
        call1[0] = (uint8_t) r1; call1[1] = (uint8_t) (r1 >> 8);
        call2[0] = (uint8_t) r2; call2[1] = (uint8_t) (r2 >> 8);
    }
    PB(0xC6); PB(0x06); PW(V_(line_pending)); PB(1); // line_pending = 1
    PB(0x8B); PB(0x36); PW(V_(reg) + 10);            // mov si, [reg10]
    PB(0x81); PB(0xE6); PW(0x00FF);                  // and si, FFh (r)
    PB(0x50);                                        // push ax
    PB(0xA0); PW(V_(line_counter));                  // mov al, [line_counter]
    PB(0x30); PB(0xE4);                              // xor ah, ah
    PB(0x03); PB(0x06); PW(V_(started));             // add ax, [started] (e)
    PB(0xA3); PW(V_(vcounter));                      // mov [vcounter], ax
    PB(0x40);                                        // inc ax
    PB(0xA3); PW(V_(started));                       // mov [started], ax
    PB(0xA1); PW(V_(frame_given));                   // mov ax, [frame_given] (e * 228)
    PB(0x05); PW(GG_CYCLES_PER_LINE);                // add ax, 228
    PB(0xA3); PW(V_(line_pos));                      // mov [line_pos], ax
    PB(0xA0); PW(V_(reg) + 10);                      // mov al, [reg10]
    PB(0xA2); PW(V_(line_counter));                  // mov [line_counter], al
    PB(0x58);                                        // pop ax
    PB(0xC6); PB(0x06); PW(Z_(irq)); PB(1);          // irq = 1 (update_irq: line, on)
    // want = (r + 1) * 228 = 256x + 4x - 32x
    PB(0x46);                                        // inc si (x)
    PB(0x89); PB(0xF7);                              // mov di, si
    PB(0xC1); PB(0xE6); PB(0x08);                    // shl si, 8
    PB(0xC1); PB(0xE7); PB(0x02);                    // shl di, 2
    PB(0x01); PB(0xFE);                              // add si, di
    PB(0xC1); PB(0xE7); PB(0x03);                    // shl di, 3
    PB(0x29); PB(0xFE);                              // sub si, di
    PB(0x01); PB(0x36); PW(V_(frame_given));         // add [frame_given], si
    PB(0x83); PB(0x16); PW(V_(frame_given) + 2); PB(0);   // adc word [frame_given + 2], 0
    // (the cycles run past the start of the line are not counted: left =
    // want, as gg_fast_line; see event_step in gg.c)
    PB(0x8B); PB(0x3E); PW(S_(left_base));           // mov di, [left_base]
    PB(0x03); PB(0x3E); PW(S_(cycles));              // add di, [cycles] (left, 0 or less)
    PB(0x29); PB(0x3E); PW(V_(irq_debt));            // sub [irq_debt], di
    PB(0x8B); PB(0x3E); PW(S_(left_base));           // mov di, [left_base]
    PB(0xF7); PB(0xDF);                              // neg di
    PB(0x01); PB(0xF7);                              // add di, si
    PB(0x89); PB(0x3E); PW(S_(cycles));              // mov [cycles], di (left = want)
    PB(0xC7); PB(0x06); PW(S_(link)); PW(0);         // link = 0
    PB(0xC3);                                        // ret
#ifdef GGSWAN_HOST
    if (p > stub + STUB_CTL) { printf("LINE stub too long\n"); exit(1); }
    if (getenv("GGSWAN_STUBS")) printf("LINE stub %X bytes\n", (unsigned) (p - stub - STUB_LINE));
#endif
#undef PB
#undef PW
#undef S_
#undef Z_
#undef V_
#undef BAIL
    return (uint16_t) (common - stub);
}
#else
/*
 * The same routine for ggswan and smsswan, shorter. (The one above took
 * 307 cycles for each line interrupt, by the cycle model on OutRun: 63 of
 * them a frame, a seventh of the frame.) The same conditions lead to the
 * same three ends - the usual exit, the line started with no interrupt,
 * the line started and the interrupt taken - and the same values are
 * stored. What is not the same:
 *   - the common exit comes first and the routine's entry after it (EXIT
 *     jumps to *entry): a line interrupt's way has no jump over the common
 *     exit, nor over a "jmp common" put within reach of the checks. The
 *     checks made once AX is pushed leave through bailp, further down;
 *   - "cycles above 0" is tested in SI, where the cycles left are then
 *     worked out; left in -227..0 is one comparison (left + 227 below
 *     228); halted and ei_pending are compared as one word; SP - 2 in
 *     C000h-DFFEh is one comparison, made in BP itself, which is then
 *     the new SP (the LEA that puts C000h back leaves the flags alone);
 *   - line_counter * 228 and (r + 1) * 228 are an IMUL each (3 cycles;
 *     the second was seven instructions of shifts), in AX, pushed once
 *     for the whole routine (three times before);
 *   - the line's start, a subroutine before (START), is in line on both
 *     ways (put_line_start) and goes on from what the checks left in the
 *     registers; the interrupt's 13 cycles are taken off before the
 *     cycles are stored; IFF1 and IFF2 are cleared as one word.
 * host/linetest.py makes a test cartridge for it.
 */
#define PB(x) (*p++ = (x))
#define PW(x) (a = (x), *p++ = a, *p++ = a >> 8)
#define S_(f) ((uint16_t) (env.state_addr + offsetof(drc_state_t, f)))
#define Z_(f) ((uint16_t) (env.z80_addr + offsetof(z80_t, f)))
#define V_(f) ((uint16_t) (env.vdp_addr + offsetof(gg_vdp_t, f)))
// the line starts (as gg_fast_line). In: SI = left, DI = e (started +
// line_counter), AX = e + r (smsswan: e + r + 1); irq: the interrupt is
// taken too (its 13 cycles). AX, SI, DI used.
static uint8_t *put_line_start(uint8_t *p, uint8_t irq) {
    uint16_t a;
    PB(0x89); PB(0x3E); PW(V_(vcounter));            // mov [vcounter], di (e)
    PB(0x29); PB(0xF8);                              // sub ax, di (r; smsswan: r + 1)
    PB(0x47);                                        // inc di
    PB(0x89); PB(0x3E); PW(V_(started));             // mov [started], di (e + 1)
#ifdef GGSWAN_SMS
    PB(0x48);                                        // dec ax (r)
#endif
    PB(0xA2); PW(V_(line_counter));                  // mov [line_counter], al (r)
    PB(0x40);                                        // inc ax (r + 1)
    PB(0xC6); PB(0x06); PW(V_(line_pending)); PB(1); // line_pending = 1
    PB(0xC6); PB(0x06); PW(Z_(irq)); PB(1);          // irq = 1 (update_irq: line, on)
    PB(0x69); PB(0xC0); PW(GG_CYCLES_PER_LINE);      // imul ax, ax, 228 (want: r < 128, it fits)
    PB(0x8B); PB(0x3E); PW(V_(frame_given));         // mov di, [frame_given] (e * 228)
    PB(0x81); PB(0xC7); PW(GG_CYCLES_PER_LINE);      // add di, 228
    PB(0x89); PB(0x3E); PW(V_(line_pos));            // mov [line_pos], di
    // (no carry to frame_given's high word, 0 here: the sum is the start
    // of line e + r + 1, the 224th at most - 51,072)
    PB(0x01); PB(0x06); PW(V_(frame_given));         // add [frame_given], ax
    // (the cycles run past the start of the line are not counted: left =
    // want, as gg_fast_line; see event_step in gg.c)
    PB(0x29); PB(0x36); PW(V_(irq_debt));            // sub [irq_debt], si (left, 0 or less)
    PB(0x2B); PB(0x06); PW(S_(left_base));           // sub ax, [left_base]
    if (irq) { PB(0x2D); PW(13); }                   // sub ax, 13 (the interrupt)
    PB(0xA3); PW(S_(cycles));                        // mov [cycles], ax (left = want)
    PB(0xC7); PB(0x06); PW(S_(link)); PW(0);         // link = 0
    return p;
}

static uint16_t put_line(uint8_t *stub, uint16_t *entry) {
    uint8_t *p = stub + STUB_LINE;
    uint16_t a;
    // common: the usual exit
    uint8_t *common = p;
    p = put_store_regs(p);
    PB(0x8C); PB(0x0E); PW(S_(cur_seg));             // mov [cur_seg], cs
    PB(0xCB);                                        // retf
    // a conditional jump back to common / forward, landed later
#ifdef GGSWAN_HOST
#define BACK(op, to) do { if (p + 2 - (to) > 128) { printf("LINE stub: a jump back too long\n"); exit(1); } \
        uint8_t r_ = (uint8_t) ((to) - (p + 2)); PB(op); PB(r_); } while (0)
#define LAND(j) do { if (p - ((j) + 1) > 127) { printf("LINE stub: a jump too long\n"); exit(1); } \
        *(j) = (uint8_t) (p - ((j) + 1)); } while (0)
#else
#define BACK(op, to) do { uint8_t r_ = (uint8_t) ((to) - (p + 2)); PB(op); PB(r_); } while (0)
#define LAND(j) (*(j) = (uint8_t) (p - ((j) + 1)))
#endif
#define BAIL(op) BACK(op, common)
    // LATE (patch 558; before the entry, off its way): the event's line
    // began 228 cycles ago or more - a block, or the game's own handler
    // with its interrupts off, ran on past the next line's start (Super
    // Monaco GP II's road, an interrupt on every line: 6 of them a
    // frame). The dispatcher goes back to the start of the interrupt's
    // line then (gg.c, event_step_slow: the cycles run over are not
    // counted) when the Z80 takes the interrupt and none is waiting; the
    // same here, for up to 16 lines. Anything else: the usual exit.
    uint8_t *late = p;
    PB(0x85); PB(0xF6);                              // test si, si
    BAIL(0x7F);                                      // jg common (left above 0)
    PB(0x81); PB(0xFE); PW((uint16_t) (0u - 16u * GG_CYCLES_PER_LINE));   // cmp si, -3648
    BAIL(0x7C);                                      // jl common
    PB(0x80); PB(0x3E); PW(Z_(iff1)); PB(0);         // cmp byte [iff1], 0
    BAIL(0x74);                                      // je common
    PB(0x80); PB(0x3E); PW(V_(line_pending)); PB(0); // cmp byte [line_pending], 0
    BAIL(0x75);                                      // jne common
    PB(0xEB); uint8_t *late_ok = p++;                // jmp ok
    // the entry (EXIT2): out of cycles, line routine on, and the checks
    // (nothing changed yet)
    *entry = (uint16_t) (p - stub);
    PB(0x8B); PB(0x36); PW(S_(cycles));              // mov si, [cycles]
    PB(0x85); PB(0xF6);                              // test si, si
    BAIL(0x7F);                                      // jg common
    PB(0x80); PB(0x3E); PW(S_(fl_off)); PB(0);       // cmp byte [fl_off], 0
    BAIL(0x75);                                      // jne common
    // (ram_fail: its exit goes straight to the common part since patch
    // 555 - drc.c, env.exit_c_off - and is never here)
    PB(0x03); PB(0x36); PW(S_(left_base));           // add si, [left_base] (left)
    PB(0x8D); PB(0xBC); PW(GG_CYCLES_PER_LINE - 1);  // lea di, [si + 227]
    PB(0x81); PB(0xFF); PW(GG_CYCLES_PER_LINE);      // cmp di, 228
    BACK(0x73, late);                                // jae late (left above 0, or -228 and below)
    LAND(late_ok);                                   // ok:
    PB(0xF6); PB(0x06); PW(V_(reg)); PB(0x10);       // test byte [reg0], 10h
    BAIL(0x74);                                      // jz common (no line interrupt)
    PB(0x83); PB(0x3E); PW(V_(frame_given) + 2); PB(0);   // cmp word [frame_given + 2], 0
    BAIL(0x75);                                      // jne common
    PB(0x83); PB(0x3E); PW(Z_(halted)); PB(0);       // cmp word [halted], 0 (and ei_pending)
    BAIL(0x75);                                      // jne common
    // (the interrupt's line: started + line_counter, where the counter
    // reaches zero; the lines before it start here too, nothing happens
    // on them: a wait loop ends its run early, lines before)
    PB(0x8B); PB(0x3E); PW(V_(started));             // mov di, [started]
    PB(0x85); PB(0xFF);                              // test di, di
    BAIL(0x74);                                      // jz common (line 0)
    // (AX too from here: the ways out pop it)
    PB(0x50);                                        // push ax
    PB(0xA0); PW(V_(line_counter));                  // mov al, [line_counter]
    PB(0x30); PB(0xE4);                              // xor ah, ah
    PB(0x01); PB(0xC7);                              // add di, ax (e)
    PB(0x69); PB(0xC0); PW(GG_CYCLES_PER_LINE);      // imul ax, ax, 228 (line_counter * 228)
    PB(0x03); PB(0x06); PW(V_(line_pos));            // add ax, [line_pos] (e * 228)
    PB(0x3B); PB(0x06); PW(V_(frame_given));         // cmp ax, [frame_given]
    PB(0x75); uint8_t *b1 = p++;                     // jne bailp
    PB(0xA0); PW(V_(reg) + 10);                      // mov al, [reg10] (r)
    PB(0x30); PB(0xE4);                              // xor ah, ah
    PB(0x3C); PB(0x80);                              // cmp al, 128
    PB(0x73); uint8_t *b2 = p++;                     // jae bailp
    PB(0x01); PB(0xF8);                              // add ax, di (e + r)
#ifdef GGSWAN_SMS
    PB(0x40);                                        // inc ax
    PB(0x3B); PB(0x06); PW(V_(present_m1));          // cmp ax, [present - 1] (191 or 223)
#else
    PB(0x3D); PW(GG_PRESENT_LINE - 2);               // cmp ax, 166 (e + r + 1 against 167)
#endif
    PB(0x73); uint8_t *b3 = p++;                     // jae EDGE (the next one in the last two lines, or past them)
    PB(0x80); PB(0x3E); PW(Z_(iff1)); PB(0);         // cmp byte [iff1], 0
    PB(0x75); uint8_t *to_irq = p++;                 // jne IRQ
    // NOIRQ: start the line, on at pc through DYN
    p = put_line_start(p, 0);
    PB(0x58);                                        // pop ax
    {
        uint16_t r_ = (uint16_t) (env.dyn_off - (uint16_t) (p + 3 - stub));
        PB(0xE9); PW(r_);                            // jmp DYN
    }
    // the ways out once AX is pushed, and once BP is moved
    uint8_t *bail_sp = p;
    PB(0x8D); PB(0x6E); PB(0x02);                    // bail_sp: lea bp, [bp + 2]
    uint8_t *bailp = p;
    LAND(b1); LAND(b2);
    PB(0x58);                                        // bailp: pop ax
    {
        uint16_t r_ = (uint16_t) (common - (p + 3));
        PB(0xE9); PW(r_);                            // jmp common
    }
    // EDGE (patch 559; off the way of the other lines): the next
    // interrupt is on one of the last two lines before the frame is
    // presented, or on that line - which is the next event then whatever
    // the counter says (gg.c, next_event), r + 1 lines on as here. Taken
    // when the Z80 takes the interrupt and none is waiting: the case
    // where the dispatcher does what this routine does with the cycles
    // run past the line's start (event_step_slow: not counted); in the
    // others it counts them, so they stay its own. OutRun's interrupts
    // of lines 190 and 191 went through C every frame.
    LAND(b3);
#ifdef GGSWAN_SMS
    PB(0x3B); PB(0x06); PW(V_(present_p1));          // cmp ax, [present + 1] (193 or 225)
#else
    PB(0x3D); PW(GG_PRESENT_LINE);                   // cmp ax, 168 (e + r + 1 against 169)
#endif
    BACK(0x73, bailp);                               // jae bailp (next past the frame's presenting)
    PB(0x80); PB(0x3E); PW(V_(line_pending)); PB(0); // cmp byte [line_pending], 0
    BACK(0x75, bailp);                               // jne bailp
    PB(0x80); PB(0x3E); PW(Z_(iff1)); PB(0);         // cmp byte [iff1], 0
    BACK(0x74, bailp);                               // je bailp
    // (on into IRQ)
    // IRQ: IM 1 with the stack in work RAM only; then start the line,
    // take the interrupt
    LAND(to_irq);
    PB(0x80); PB(0x3E); PW(Z_(im)); PB(2);           // cmp byte [im], 2
    BACK(0x74, bailp);                               // je bailp
    PB(0x8D); PB(0xAE); PW((uint16_t) (0u - 0xC002u));   // lea bp, [bp - C002h]
    PB(0x81); PB(0xFD); PW(0x1FFF);                  // cmp bp, 1FFFh (SP - 2 in C000h-DFFEh)
    PB(0x8D); PB(0xAE); PW(0xC000);                  // lea bp, [bp + C000h] (SP - 2; the flags stay)
    BACK(0x73, bail_sp);                             // jae bail_sp
    p = put_line_start(p, 1);
    PB(0xC7); PB(0x06); PW(Z_(iff1)); PW(0);         // iff1 = iff2 = 0
    PB(0xA0); PW(Z_(r));                             // mov al, [r]
    PB(0x88); PB(0xC4);                              // mov ah, al
    PB(0xFE); PB(0xC0);                              // inc al
    PB(0x25); PW(0x807F);                            // and ax, 807Fh
    PB(0x08); PB(0xE0);                              // or al, ah
    PB(0xA2); PW(Z_(r));                             // mov [r], al
    PB(0x8B); PB(0x36); PW(Z_(pc));                  // mov si, [pc]
    PB(0x89); PB(0xB6); PW((uint16_t) env.ram_delta);   // mov [bp + RAM], si (push pc)
    PB(0xC7); PB(0x06); PW(Z_(pc)); PW(0x0038);      // pc = 0038h
#ifndef GGSWAN_HOST
    PB(0x83); PB(0x06); PW((uint16_t) &drc_stat_irq); PB(1);          // add word [stat_irq], 1
    PB(0x83); PB(0x16); PW((uint16_t) &drc_stat_irq + 2); PB(0);      // adc word [stat_irq + 2], 0
#endif
    // the block at 0038h, if known for this slot 0 bank; else DYN
    PB(0x83); PB(0x3E); PW(S_(fast38) + 2); PB(0);   // cmp word [fast38 + 2], 0
    PB(0x74); uint8_t *to_dyn1 = p++;                // je DYN
    PB(0xA0); PW(S_(keys) + 1);                      // mov al, [keys + 1] (slot 0)
    PB(0x3A); PB(0x06); PW(S_(fast38_bank));         // cmp al, [fast38_bank]
    PB(0x58);                                        // pop ax
    PB(0x75); uint8_t *to_dyn2 = p++;                // jne DYN
    PB(0xFF); PB(0x2E); PW(S_(fast38));              // jmp far [fast38]
    LAND(to_dyn1);                                   // (DYN with ax pushed)
    PB(0x58);                                        // pop ax
    LAND(to_dyn2);
    {
        uint16_t r_ = (uint16_t) (env.dyn_off - (uint16_t) (p + 3 - stub));
        PB(0xE9); PW(r_);                            // jmp DYN
    }
#ifdef GGSWAN_HOST
    // (10 bytes more on the WonderSwan: the interrupts' count)
    if (p + 10 > stub + STUB_CTL) { printf("LINE stub too long\n"); exit(1); }
    if (getenv("GGSWAN_STUBS")) printf("LINE stub %X bytes\n", (unsigned) (p - stub - STUB_LINE));
#endif
#undef BAIL
#undef BACK
#undef LAND
    return (uint16_t) (common - stub);
}
#undef PB
#undef PW
#undef S_
#undef Z_
#undef V_
#endif

/*
 * DYN: the exit of a block whose next address is only known at run time
 * (RET, JP (HL)...): z80.pc is set, the cycles subtracted. Looks the block
 * up in the table (the same hash and 4-way set as drc_z80_run) and jumps
 * to it if it is in this code bank; otherwise exits to the runtime.
 */
static uint16_t put_dyn(uint8_t *stub, uint8_t bank_index) {
    uint8_t *p = stub + STUB_DYN;
    uint16_t a;
#define PB(x) (*p++ = (x))
#define PW(x) (a = (x), *p++ = a, *p++ = a >> 8)
#define REL8(target) ((uint8_t) ((target) - (p + 1)))
#define PREL(target) do { uint8_t r_ = REL8(target); PB(r_); } while (0)
    uint16_t cyc = env.state_addr + offsetof(drc_state_t, cycles);
    uint16_t pc = env.z80_addr + offsetof(z80_t, pc);
    uint16_t keys = env.state_addr + offsetof(drc_state_t, keys);
    uint16_t tseg = env.state_addr + offsetof(drc_state_t, table_seg);
    uint16_t nolink = env.state_addr + offsetof(drc_state_t, nolink);
    uint16_t link = env.state_addr + offsetof(drc_state_t, link);
    uint16_t far_off = env.state_addr + offsetof(drc_state_t, far_off);
    uint16_t l0_slot = env.state_addr + offsetof(drc_state_t, l0_slot);
    uint8_t *found[4];
    (void) bank_index;
    // (the exits first, so that the short jumps to them go backwards)
    uint8_t *miss = p;
    PB(0x5B); PB(0x58);                              // MISS: pop bx; pop ax
    uint8_t *exit0 = p;
    PB(0xC7); PB(0x06); PW(link); PW(0);             // EXIT0: link = 0
    PB(0xE9); PW(STUB_EXIT - ((uint16_t) (p - stub) + 2));   // jmp EXIT
    uint16_t entry = (uint16_t) (p - stub);
    PB(0x83); PB(0x3E); PW(cyc); PB(0);              // cmp word [cycles], 0
    PB(0x7E); PREL(exit0);                       // jle EXIT0
    // (no links, a diagnostics option: always back to the runtime; the
    // stubs are made again when it is set, drc_rt_set_no_links)
    if (drc_no_links) { PB(0xEB); PREL(exit0); }     // jmp EXIT0
    (void) nolink;
    uint8_t *after_cyc = p;
    PB(0x50); PB(0x53);                              // push ax; push bx
    PB(0xA1); PW(pc);                                // mov ax, [pc]
#ifdef GGSWAN_MSX
    // MSX1: ROM/cartridge code in 0000h-BFFFh uses msx_keys[pc >> 13] (< FDh);
    // work RAM in E000h-FFBFh uses RAM_KEY (FEh); C000h-DFFFh, FFC0h-FFFFh,
    // empty (FDh) and low RAM (FFh) miss to the interpreter
    (void) keys;
    uint16_t mkeys = env.state_addr + offsetof(drc_state_t, msx_keys);
    PB(0x3D); PW(0xC000);                            // cmp ax, C000h
    PB(0x72); uint8_t *m_rom = p++;                  // jb m_rom
    PB(0x3D); PW(0xE000);                            // cmp ax, E000h
    PB(0x72); PREL(miss);                            // jb MISS (C000h-DFFFh)
    PB(0x3D); PW(0xFFC0);                            // cmp ax, FFC0h
    PB(0x73); PREL(miss);                            // jae MISS (FFC0h-FFFFh)
    // (RAM_KEY; FDh while SP is in low RAM: none, the interpreter's)
    PB(0x8A); PB(0x1E); PW(env.state_addr + offsetof(drc_state_t, rec_pad) + MSX_RAM_KEY_PAD);   // mov bl, [ram key]
    PB(0xEB); uint8_t *m_have = p++;                 // jmp m_have
    *m_rom = (uint8_t) (p - m_rom - 1);
    PB(0x89); PB(0xC6);                              // mov si, ax
    PB(0xC1); PB(0xC6); PB(0x03);                    // rol si, 3
    PB(0x83); PB(0xE6); PB(0x07);                    // and si, 7
    PB(0x8A); PB(0x9C); PW(mkeys);                   // mov bl, [si + msx_keys]
    PB(0x80); PB(0xFB); PB(0xFD);                    // cmp bl, FDh
    PB(0x73); PREL(miss);                            // jae MISS
    *m_have = (uint8_t) (p - m_have - 1);
#elif defined(GGSWAN_SF7000)
    // (sfswan: any address, one key)
    (void) keys; (void) miss;
    PB(0x30); PB(0xDB);                              // xor bl, bl
#elif defined(GGSWAN_COLECO)
    // ColecoVision: BIOS (0000h-1FFFh) and fixed ROM (8000h-BFFFh) use key 0;
    // C000h-FFFFh uses keys[0] (0 for 32 KiB, cv_bank + 1 for MegaCart);
    // expansion (2000h-5FFFh) and RAM (6000h-7FFFh) miss to the interpreter
    PB(0x30); PB(0xDB);                              // xor bl, bl
    PB(0x3D); PW(0x2000);                            // cmp ax, 2000h
    PB(0x72); uint8_t *cv_ok1 = p++;                 // jb ok (BIOS)
    PB(0x3D); PW(0x8000);                            // cmp ax, 8000h
    PB(0x72); PREL(miss);                            // jb MISS (2000h-7FFFh)
    PB(0x3D); PW(0xC000);                            // cmp ax, C000h
    PB(0x72); uint8_t *cv_ok2 = p++;                 // jb ok (fixed ROM)
    PB(0x8A); PB(0x1E); PW(keys);                    // mov bl, [keys]
    *cv_ok1 = (uint8_t) (p - cv_ok1 - 1);
    *cv_ok2 = (uint8_t) (p - cv_ok2 - 1);
#else
    PB(0x3D); PW(0xC000);                            // cmp ax, C000h
    PB(0x72); uint8_t *rom = p++;                    // jb rom
    // work RAM: its blocks check their own bytes (key RAM_KEY)
    PB(0x3D); PW(0xDFC0);                            // cmp ax, DFC0h
    PB(0x73); PREL(miss);                        // jae MISS
    PB(0xB3); PB(RAM_KEY);                           // mov bl, RAM_KEY
    PB(0xEB); uint8_t *have = p++;                   // jmp have
    *rom = (uint8_t) (p - rom - 1);
    PB(0x3D); PW(0x8000);                            // cmp ax, 8000h
    PB(0x72); PB(0x07);                              // jb +7
    PB(0xF6); PB(0x06); PW(keys); PB(0x08);          // test byte [keys], 8
    PB(0x75); PREL(miss);                        // jnz MISS (cartridge RAM)
    PB(0x89); PB(0xC6);                              // mov si, ax
    PB(0xC1); PB(0xC6); PB(0x02);                    // rol si, 2
    PB(0x83); PB(0xE6); PB(0x03);                    // and si, 3
    PB(0x8A); PB(0x9C); PW(keys + 1);                // mov bl, [si + keys + 1]
    *have = (uint8_t) (p - have - 1);
#endif
    // L0 first: entry (pc << 3) & FF8h (L0_ENTRY)
    PB(0x89); PB(0xC6);                              // mov si, ax
    PB(0xC1); PB(0xE6); PB(0x03);                    // shl si, 3
    PB(0x81); PB(0xE6); PW(L0_MASK);                 // and si, FF8h
    PB(0x3B); PB(0x84); PW(L0_ADDR);                 // cmp ax, [si + L0]
    PB(0x75); uint8_t *l0miss1 = p++;                // jne
    PB(0x3A); PB(0x9C); PW(L0_ADDR + 2);             // cmp bl, [si + L0 + 2]
    PB(0x75); uint8_t *l0miss2 = p++;                // jne
    PB(0x5B); PB(0x58);                              // pop bx; pop ax
    PB(0xFF); PB(0xAC); PW(L0_ADDR + 4);             // jmp far [si + L0 + 4]
    *l0miss1 = (uint8_t) (p - l0miss1 - 1);
    *l0miss2 = (uint8_t) (p - l0miss2 - 1);
    PB(0x89); PB(0x36); PW(l0_slot);                 // mov [l0_slot], si
    // the block table: hash and 4-way set as drc_z80_run
    PB(0x89); PB(0xDF);                              // mov di, bx
    PB(0x81); PB(0xE7); PW(0x00FF);                  // and di, 00FFh
    PB(0xC1); PB(0xE7); PB(0x05);                    // shl di, 5
    PB(0x31); PB(0xC7);                              // xor di, ax
    PB(0x89); PB(0xC6);                              // mov si, ax
    PB(0xC1); PB(0xEE); PB(0x09);                    // shr si, 9
    PB(0x31); PB(0xF7);                              // xor di, si
    PB(0x81); PB(0xE7); PW((HASH_SIZE - 1) & ~3);    // and di, set mask
    PB(0x8E); PB(0x06); PW(tseg);                    // mov es, [table_seg]
    for (uint8_t way = 0; way < 4; way++) {
        uint8_t *next[2];
        PB(0x89); PB(0xFE);                          // mov si, di
        PB(0xD1); PB(0xE6);                          // shl si, 1
        PB(0x26); PB(0x3B); PB(0x04);                // cmp ax, es:[si]        (T_PC)
        PB(0x75); next[0] = p++;
        PB(0x26); PB(0x3A); PB(0x9D); PW(T_BANK);    // cmp bl, es:[di + T_BANK]
        PB(0x75); next[1] = p++;
        PB(0x26); PB(0x8B); PB(0xB4); PW(T_OFF);     // mov si, es:[si + T_OFF]
        PB(0x83); PB(0xFE); PB(0x01);                // cmp si, 1
        PB(0x77); found[way] = p++;                  // ja FOUND
        for (uint8_t k = 0; k < 2; k++) *next[k] = (uint8_t) (p - next[k] - 1);
        PB(0x47);                                    // inc di
    }
    PB(0xE9); PW((uint16_t) (miss - stub) - ((uint16_t) (p - stub) + 2));   // jmp MISS
    // FOUND: SI = offset, DI = entry; jump far to its code bank
    for (uint8_t way = 0; way < 4; way++) *found[way] = (uint8_t) (p - found[way] - 1);
    PB(0x89); PB(0x36); PW(far_off);                 // mov [far_off], si
    PB(0x8A); PB(0xFB);                              // mov bh, bl (bank)
    PB(0x26); PB(0x8A); PB(0x9D); PW(T_CODE);        // mov bl, es:[di + T_CODE]
    PB(0x8B); PB(0x3E); PW(l0_slot);                 // mov di, [l0_slot]
    PB(0x89); PB(0x85); PW(L0_ADDR);                 // mov [di + L0], ax (pc)
    PB(0x88); PB(0xBD); PW(L0_ADDR + 2);             // mov [di + L0 + 2], bh (bank)
    PB(0x89); PB(0xB5); PW(L0_ADDR + 4);             // mov [di + L0 + 4], si (offset)
    PB(0x88); PB(0xDF);                              // mov bh, bl
    PB(0xC0); PB(0xE7); PB(0x04);                    // shl bh, 4
    PB(0x80); PB(0xC7); PB(DRC_CODE_SEG >> 8);       // add bh, code segment
    PB(0x30); PB(0xDB);                              // xor bl, bl
    PB(0x89); PB(0x1E); PW(far_off + 2);             // mov [far_seg], bx
    PB(0x89); PB(0x9D); PW(L0_ADDR + 6);             // mov [di + L0 + 6], bx (segment)
#ifdef GGSWAN_SF7000
    // (ES was the table's: the memory's again for the block)
    PB(0x8E); PB(0x06); PW(env.state_addr + offsetof(drc_state_t, segtab));   // mov es, [segtab]
#endif
    PB(0x5B); PB(0x58);                              // pop bx; pop ax
    PB(0xFF); PB(0x2E); PW(far_off);                 // jmp far [far_off]

    // Fast L0-only entry (SI = target PC, [cycles] > 0 already checked):
    // worst-case total put_dyn size: SF 284B, CV 309B, GG/SMS/SG 360B <= 416B (STUB_CRAM - STUB_DYN)
    uint16_t fast_entry = (uint16_t) (p - stub);
    if (drc_no_links) {
        PB(0x89); PB(0x36); PW(pc);                  // mov [z80.pc], si
        PB(0xE9); PW((uint16_t) (exit0 - stub) - ((uint16_t) (p - stub) + 2));
    } else {
        uint8_t *fmiss[5];
        uint8_t nf = 0;
        PB(0x89); PB(0xF7);                          // mov di, si
        PB(0x01); PB(0xFF);                          // add di, di
        PB(0x01); PB(0xFF);                          // add di, di
        PB(0x01); PB(0xFF);                          // add di, di
        PB(0x81); PB(0xE7); PW(L0_MASK);             // and di, L0_MASK
        PB(0x3B); PB(0xB5); PW(L0_ADDR);             // cmp si, [di + L0]
        PB(0x75); fmiss[nf++] = p++;                 // jne fast_miss
#ifdef GGSWAN_SF7000
        PB(0x80); PB(0xBD); PW(L0_ADDR + 2); PB(0);  // cmp byte [di + L0 + 2], 0 (rejects empty FFh)
        PB(0x75); fmiss[nf++] = p++;                 // jne fast_miss
        PB(0xFF); PB(0xAD); PW(L0_ADDR + 4);         // jmp far [di + L0 + 4]
#elif defined(GGSWAN_COLECO)
        // BIOS (0000-1FFF) and fixed ROM (8000-BFFF) never change bank and cannot match 2000-7FFF/FFFF
        PB(0x81); PB(0xFE); PW(0xC000);              // cmp si, C000h
        PB(0x72); uint8_t *fgo = p++;                // jb fast_go
        PB(0x50);                                    // push ax
        PB(0xA0); PW(keys);                          // mov al, [keys] (0 for 32K, cv_bank+1 MegaCart)
        PB(0x3A); PB(0x85); PW(L0_ADDR + 2);         // cmp al, [di + L0 + 2] (rejects empty FFh)
        PB(0x58);                                    // pop ax (preserves flags)
        PB(0x75); fmiss[nf++] = p++;                 // jne fast_miss
        *fgo = (uint8_t) (p - fgo - 1);
        PB(0xFF); PB(0xAD); PW(L0_ADDR + 4);         // jmp far [di + L0 + 4]
#elif defined(GGSWAN_MSX)
        // msxswan: the key of the target's 8 KiB page, as the slow part
        // (it took the Game Gear's: below 4000h no key looked at - a slot
        // change, SP in low RAM, MSX_LOW_KEY - and keys[2], keys[3], 0
        // here, for the cartridge: each one missed, the lookup twice);
        // RAM (C000h-FFFFh): the slow part
        PB(0x81); PB(0xFE); PW(0xC000);              // cmp si, C000h
        PB(0x73); fmiss[nf++] = p++;                 // jae fast_miss
        PB(0x53);                                    // push bx
        PB(0x89); PB(0xF3);                          // mov bx, si
        PB(0xC1); PB(0xC3); PB(0x03);                // rol bx, 3
        PB(0x83); PB(0xE3); PB(0x07);                // and bx, 7
        PB(0x8A); PB(0x9F); PW(mkeys);               // mov bl, [bx + msx_keys]
        PB(0x3A); PB(0x9D); PW(L0_ADDR + 2);         // cmp bl, [di + L0 + 2]
        PB(0x5B);                                    // pop bx (the flags kept)
        PB(0x75); fmiss[nf++] = p++;                 // jne fast_miss
        PB(0xFF); PB(0xAD); PW(L0_ADDR + 4);         // jmp far [di + L0 + 4]
#else
        // Slot 0 (<4000h) never changes bank without flush() -> l0_clear()
        PB(0x81); PB(0xFE); PW(0x4000);              // cmp si, 4000h
        PB(0x72); uint8_t *fgo = p++;                // jb fast_go
        PB(0x81); PB(0xFE); PW(0x8000);              // cmp si, 8000h
        PB(0x73); uint8_t *fhi = p++;                // jae fast_hi
        PB(0x50);                                    // push ax
        PB(0xA0); PW(keys + 2);                      // mov al, [keys + 2] (slot 1 bank)
        PB(0x3A); PB(0x85); PW(L0_ADDR + 2);         // cmp al, [di + L0 + 2]
        PB(0x58);                                    // pop ax
        PB(0x75); fmiss[nf++] = p++;                 // jne fast_miss
        *fgo = (uint8_t) (p - fgo - 1);
        PB(0xFF); PB(0xAD); PW(L0_ADDR + 4);         // jmp far [di + L0 + 4]
        *fhi = (uint8_t) (p - fhi - 1);
        PB(0x81); PB(0xFE); PW(0xC000);              // cmp si, C000h
        PB(0x73); fmiss[nf++] = p++;                 // jae fast_miss (work RAM -> slow path)
        PB(0xF6); PB(0x06); PW(keys); PB(0x08);      // test byte [keys], 8 (cart RAM)
        PB(0x75); fmiss[nf++] = p++;                 // jnz fast_miss
        PB(0x50);                                    // push ax
        PB(0xA0); PW(keys + 3);                      // mov al, [keys + 3] (slot 2 bank)
        PB(0x3A); PB(0x85); PW(L0_ADDR + 2);         // cmp al, [di + L0 + 2]
        PB(0x58);                                    // pop ax
        PB(0x75); fmiss[nf++] = p++;                 // jne fast_miss
        PB(0xFF); PB(0xAD); PW(L0_ADDR + 4);         // jmp far [di + L0 + 4]
#endif
        for (uint8_t i = 0; i < nf; i++)
            *fmiss[i] = (uint8_t) (p - fmiss[i] - 1);
        PB(0x89); PB(0x36); PW(pc);                  // fast_miss: mov [z80.pc], si
        PB(0xE9); PW((uint16_t) (after_cyc - stub) - ((uint16_t) (p - stub) + 2));
    }
    env.dyn_fast_off = fast_entry;
#undef PB
#undef PW
#undef REL8
#undef PREL
#ifdef GGSWAN_HOST
    if (p > stub + STUB_CRAM) { printf("DYN stub too long\n"); exit(1); }
#endif
    return entry;
}

/*
 * NT: after a name table byte was written (SI = its VRAM address), puts the
 * converted entry into the WS screen map, like map_put() in main.c: Game
 * Gear row r appears at WS rows (v & 31) for v = r, r + 28, r + 56 within
 * map_top .. map_top + 31. Keeps every register except the x86 flags.
 */
static uint16_t put_nt(uint8_t *stub, uint16_t at) {
    uint8_t *p = stub + at;
    uint16_t a;
#define PB(x) (*p++ = (x))
#define PW(x) (a = (x), *p++ = a, *p++ = a >> 8)
    uint16_t map1 = ws_map1_iram();
    uint16_t nt = env.state_addr + offsetof(drc_state_t, nt_base);
    uint16_t rows = env.state_addr + offsetof(drc_state_t, nt_rows);
    uint16_t map2 = ws_map2_iram();
    uint16_t prio = env.state_addr + offsetof(drc_state_t, prio_on);
    PB(0x50); PB(0x53); PB(0x51); PB(0x52); PB(0x57);   // push ax bx cx dx di
    PB(0x89); PB(0xF3);                                  // mov bx, si
    PB(0x81); PB(0xE3); PW(0x3FFE);                      // and bx, 3FFEh
    PB(0x8B); PB(0x87); PW(env.vram_addr);               // mov ax, [bx + vram]
    PB(0x89); PB(0xC2);                                  // mov dx, ax
    PB(0x81); PB(0xE2); PW(0x01FF);                      // and dx, 1FFh
    // palette, h flip, v flip: bits 11, 9, 10 -> a table of 8
    PB(0x89); PB(0xC3);                                  // mov bx, ax
    PB(0xC1); PB(0xEB); PB(0x08);                        // shr bx, 8
    PB(0x88); PB(0xD9);                                  // mov cl, bl (bit 4: priority)
    PB(0x83); PB(0xE3); PB(0x0E);                        // and bx, 0Eh
    PB(0x0B); PB(0x97); PW(env.state_addr + offsetof(drc_state_t, nt_flags));   // or dx, [bx + nt_flags]
    // screen 2: the entry if it has priority, else the empty tile
    PB(0xF6); PB(0xC1); PB(0x10);                        // test cl, 10h
    PB(0xB9); PW(WS_PRIO_BLANK);                         // mov cx, blank
    PB(0x74); PB(0x02);                                  // jz +2
    PB(0x89); PB(0xD1);                                  // mov cx, dx
    PB(0x89); PB(0xF0);                                  // mov ax, si
    PB(0x2B); PB(0x06); PW(nt);                          // sub ax, [nt_base]
    PB(0x89); PB(0xC3);                                  // mov bx, ax
    PB(0x83); PB(0xE3); PB(0x3E);                        // and bx, 3Eh (column * 2)
    PB(0xC1); PB(0xE8); PB(0x05);                        // shr ax, 5
    PB(0x24); PB(0xFE);                                  // and al, FEh (row * 2)
    for (uint8_t i = 0; i < 2; i++) {
        PB(0x89); PB(0xC7);                              // mov di, ax
        PB(0x8B); PB(0xBD); PW(rows + i * 2 * DRC_NT_ROWS);   // mov di, [di + rows]
        PB(0x83); PB(0xFF); PB(0xFF);                    // cmp di, -1
        PB(0x74); PB(0x0F);                              // je +15 (none)
        PB(0x89); PB(0x91); PW(map1);                    // mov [bx + di + map1], dx
        PB(0x80); PB(0x3E); PW(prio); PB(0);             // cmp byte [prio_on], 0
        PB(0x74); PB(0x04);                              // je +4
        PB(0x89); PB(0x89); PW(map2);                    // mov [bx + di + map2], cx
    }
    PB(0x5F); PB(0x5A); PB(0x59); PB(0x5B); PB(0x58);   // pop di dx cx bx ax
    PB(0xC3);                                            // ret
#undef PB
#undef PW
    return (uint16_t) (p - stub);
}

#ifndef GGSWAN_SG1000
/*
 * Batch Name Table run (at STUB_NT_RUN, called from STUB_OUTI on live NT
 * writes): ES:BX = source bytes (inside one 8 KiB page), SI = VRAM start,
 * DI = k bytes, CX = Z80 BC, AL = Z80 A (preserved). When SI and DI are even,
 * updates VRAM word-by-word (skipping unchanged words), caches nt_rows[] per
 * 64-byte row, and updates WS map1/map2 without per-word put_nt calls.
 * Returns CF = 0 with BX += k, B -= k, AH = last byte, read_buffer, addr,
 * latch_full updated; or CF = 1 (nothing changed) if SI or DI is odd.
 */
static uint16_t put_nt_run(uint8_t *stub, uint16_t at) {
    uint8_t *p = stub + at;
    uint16_t a;
#define PB(x) (*p++ = (x))
#define PW(x) (a = (x), *p++ = a, *p++ = a >> 8)
#define V_(f) ((uint16_t) (env.vdp_addr + offsetof(gg_vdp_t, f)))
#define S_(f) ((uint16_t) (env.state_addr + offsetof(drc_state_t, f)))
    uint16_t map1 = ws_map1_iram();
    uint16_t map2 = ws_map2_iram();
    uint16_t nt = S_(nt_base);
    uint16_t rows = S_(nt_rows);
    uint16_t ntf = S_(nt_flags);
    uint16_t prio = S_(prio_on);
    uint16_t arg = S_(arg);
    PB(0xF7); PB(0xC6); PW(0x0001);                  // test si, 1
    PB(0x75); uint8_t *f1 = p++;                     // jnz fail
    PB(0xF7); PB(0xC7); PW(0x0001);                  // test di, 1
    PB(0x74); uint8_t *ok = p++;                     // jz ok
    *f1 = (uint8_t) (p - (f1 + 1));
    PB(0xF9); PB(0xC3);                              // fail: stc; ret
    *ok = (uint8_t) (p - (ok + 1));
    PB(0x89); PB(0xFA);                              // mov dx, di (k)
    PB(0x28); PB(0xD5);                              // sub ch, dl (B -= k)
    PB(0x50); PB(0x51); PB(0x55);                    // push ax (AL), cx (BC), bp
    PB(0x89); PB(0xF9);                              // mov cx, di
    PB(0xD1); PB(0xE9);                              // shr cx, 1 (words = k / 2)
    uint8_t *reload = p;
    PB(0x89); PB(0xF0);                              // reload: mov ax, si
    PB(0x2B); PB(0x06); PW(nt);                      // sub ax, [nt_base]
    PB(0x89); PB(0xC5);                              // mov bp, ax
    PB(0x83); PB(0xE5); PB(0x3E);                    // and bp, 3Eh (col * 2)
    PB(0xC1); PB(0xE8); PB(0x05);                    // shr ax, 5
    PB(0x25); PW(0x00FE);                            // and ax, 00FEh (row * 2)
    PB(0x89); PB(0xC7);                              // mov di, ax
    PB(0x8B); PB(0x85); PW(rows + 2 * DRC_NT_ROWS);  // mov ax, [di + rows_2nd]
    PB(0xA3); PW(arg);                               // mov [arg], ax (r1)
    PB(0x8B); PB(0xBD); PW(rows);                    // mov di, [di + rows_1st] (r0)
    uint8_t *wloop = p;
    PB(0x26); PB(0x8B); PB(0x07);                    // wloop: mov ax, es:[bx]
    PB(0x83); PB(0xC3); PB(0x02);                    // add bx, 2
    PB(0x3B); PB(0x84); PW(env.vram_addr);           // cmp ax, [si + vram]
    PB(0x74); uint8_t *same = p++;                   // je wnext (unchanged!)
    PB(0x89); PB(0x84); PW(env.vram_addr);           // mov [si + vram], ax
    PB(0xFF); PB(0x06); PW(S_(nt_chg));              // inc word [nt_chg] (main.c: nt_defer_frame)
    PB(0x89); PB(0xC2);                              // mov dx, ax
    PB(0x81); PB(0xE2); PW(0x01FF);                  // and dx, 1FFh (tile)
    PB(0x53);                                        // push bx
    PB(0x89); PB(0xC3);                              // mov bx, ax
    PB(0xC1); PB(0xEB); PB(0x08);                    // shr bx, 8
    PB(0x88); PB(0xDC);                              // mov ah, bl (bit 4: prio)
    PB(0x83); PB(0xE3); PB(0x0E);                    // and bx, 0Eh
    PB(0x0B); PB(0x97); PW(ntf);                     // or dx, [bx + nt_flags]
    PB(0x5B);                                        // pop bx
    PB(0x83); PB(0xFF); PB(0xFF);                    // cmp di, -1
    PB(0x74); uint8_t *s_r0 = p++;                   // je chk_r1
    PB(0x89); PB(0x93); PW(map1);                    // mov [bp + di + map1], dx
    *s_r0 = (uint8_t) (p - (s_r0 + 1));
    PB(0x83); PB(0x3E); PW(arg); PB(0xFF);           // chk_r1: cmp word [arg], -1
    PB(0x74); uint8_t *s_r1 = p++;                   // je chk_prio
    PB(0x57);                                        // push di
    PB(0x8B); PB(0x3E); PW(arg);                     // mov di, [arg]
    PB(0x89); PB(0x93); PW(map1);                    // mov [bp + di + map1], dx
    PB(0x5F);                                        // pop di
    *s_r1 = (uint8_t) (p - (s_r1 + 1));
    PB(0x80); PB(0x3E); PW(prio); PB(0x00);          // chk_prio: cmp byte [prio_on], 0
    PB(0x74); uint8_t *no_p = p++;                   // je wnext
    PB(0xF6); PB(0xC4); PB(0x10);                    // test ah, 10h
    PB(0xB8); PW(WS_PRIO_BLANK);                     // mov ax, WS_PRIO_BLANK
    PB(0x74); PB(0x02);                              // jz +2
    PB(0x89); PB(0xD0);                              // mov ax, dx
    PB(0x83); PB(0xFF); PB(0xFF);                    // cmp di, -1
    PB(0x74); uint8_t *p_r0 = p++;                   // je p_r1
    PB(0x89); PB(0x83); PW(map2);                    // mov [bp + di + map2], ax
    *p_r0 = (uint8_t) (p - (p_r0 + 1));
    PB(0x83); PB(0x3E); PW(arg); PB(0xFF);           // p_r1: cmp word [arg], -1
    PB(0x74); uint8_t *p_r1 = p++;                   // je wnext
    PB(0x57);                                        // push di
    PB(0x8B); PB(0x3E); PW(arg);                     // mov di, [arg]
    PB(0x89); PB(0x83); PW(map2);                    // mov [bp + di + map2], ax
    PB(0x5F);                                        // pop di
#ifdef GGSWAN_HOST
    if (p - (same + 1) > 127) { printf("NT_RUN short jump too far\n"); exit(1); }
#endif
    *same = (uint8_t) (p - (same + 1));
    *no_p = (uint8_t) (p - (no_p + 1));
    *p_r1 = (uint8_t) (p - (p_r1 + 1));
    PB(0x83); PB(0xC6); PB(0x02);                    // wnext: add si, 2
    PB(0x49);                                        // dec cx
    PB(0x74); uint8_t *done = p++;                   // jz wdone
    PB(0x83); PB(0xC5); PB(0x02);                    // add bp, 2
    PB(0x83); PB(0xFD); PB(0x40);                    // cmp bp, 64
    {
        int16_t rw = (int16_t) (wloop - (p + 2));
        if (rw >= -128) {
            PB(0x72); PB((uint8_t) rw);              // jb wloop
        } else {
            PB(0x73); PB(3);                         // jae +3
            PB(0xE9);
            uint16_t rwn = (uint16_t) (wloop - (p + 2));
            PW(rwn);                                 // jmp wloop
        }
        PB(0xE9);
        uint16_t rrn = (uint16_t) (reload - (p + 2));
        PW(rrn);                                     // jmp reload
    }
    *done = (uint8_t) (p - (done + 1));
    PB(0x81); PB(0xE6); PW(0x3FFF);                  // wdone: and si, 3FFFh
    PB(0x89); PB(0x36); PW(V_(addr));                // mov [addr], si
    PB(0xC6); PB(0x06); PW(V_(latch_full)); PB(0);   // mov byte [latch_full], 0
    PB(0x5D); PB(0x59); PB(0x58);                    // pop bp, cx, ax (AL restored!)
    PB(0x26); PB(0x8A); PB(0x67); PB(0xFF);          // mov ah, es:[bx - 1] (last byte)
    PB(0x88); PB(0x26); PW(V_(read_buffer));         // mov [read_buffer], ah
    PB(0xF8); PB(0xC3);                              // clc; ret
#undef PB
#undef PW
#undef V_
#undef S_
    return (uint16_t) (p - stub);
}
#endif

/*
 * CRAM (at STUB_CRAM): a byte (in val) written to the VDP data port with
 * code 3, as vdp_write_data and gg_platform_cram_write: the even byte is
 * latched, the odd one writes the color (Game Gear ----BBBBGGGGRRRR) and
 * its WS copy (----RRRRGGGGBBBB) in drc_st.pal, which goes to the WS's
 * palettes with the frame (main.c: pal_present). Read buffer, address + 1,
 * latch. Uses SI.
 */
static uint16_t put_cram(uint8_t *stub, uint16_t at) {
    uint8_t *p = stub + at;
    uint16_t a;
#define PB(x) (*p++ = (x))
#define PW(x) (a = (x), *p++ = a, *p++ = a >> 8)
#define V_(f) ((uint16_t) (env.vdp_addr + offsetof(gg_vdp_t, f)))
#define S_(f) ((uint16_t) (env.state_addr + offsetof(drc_state_t, f)))
#ifndef GGSWAN_SG1000
// the WS color in AX to color BX / 2 of drc_st.pal
#define PAL_STORE() do { \
    PB(0x89); PB(0x87); PW(S_(pal));                     /* mov [bx + pal], ax */ \
    PB(0xC6); PB(0x06); PW(S_(pal_dirty)); PB(1);        /* mov byte [pal_dirty], 1 */ \
    } while (0)
#else
// (sgswan: the TMS9918A has no color RAM, the routine is never called)
#define PAL_STORE() do { \
    PB(0x89); PB(0x87); PW(0xFE00);                      /* mov [bx + FE00h], ax */ \
    PB(0x80); PB(0xFB); PB(0x20);                        /* cmp bl, 20h */ \
    PB(0x72); PB(0x04);                                  /* jb +4 */ \
    PB(0x89); PB(0x87); PW(0xFEE0);                      /* mov [bx + FEE0h], ax */ \
    } while (0)
#endif
    uint16_t val = env.state_addr + offsetof(drc_state_t, val);
    PB(0x50); PB(0x53);                                  // push ax; push bx
    PB(0xA0); PW(val);                                   // mov al, [val]
    PB(0xA2); PW(V_(read_buffer));                       // mov [read_buffer], al
    PB(0xC6); PB(0x06); PW(V_(latch_full)); PB(0);       // mov byte [latch_full], 0
    PB(0x8B); PB(0x1E); PW(V_(addr));                    // mov bx, [addr]
    PB(0x8D); PB(0x77); PB(0x01);                        // lea si, [bx + 1]
    PB(0x81); PB(0xE6); PW(0x3FFF);                      // and si, 3FFFh
    PB(0x89); PB(0x36); PW(V_(addr));                    // mov [addr], si
#ifdef GGSWAN_SMS
    // smsswan: one byte a color (--BBGGRR), its WS color from the table
    // of 64 at WS_CRAM_TABLE (main.c video_init)
    PB(0x83); PB(0xE3); PB(0x1F);                        // and bx, 1Fh
    PB(0x24); PB(0x3F);                                  // and al, 3Fh
    PB(0x88); PB(0x87); PW(V_(cram));                    // mov [bx + cram], al
    PB(0x30); PB(0xE4);                                  // xor ah, ah
    PB(0x89); PB(0xC6);                                  // mov si, ax
    PB(0x01); PB(0xF6);                                  // add si, si
    PB(0x8B); PB(0x84); PW(WS_CRAM_TABLE);               // mov ax, [si + table]
    PB(0x01); PB(0xDB);                                  // add bx, bx
    PAL_STORE();
    PB(0x5B); PB(0x58); PB(0xC3);                        // pop bx; pop ax; ret
#else
    PB(0x83); PB(0xE3); PB(0x3F);                        // and bx, 3Fh
    PB(0xF6); PB(0xC3); PB(0x01);                        // test bl, 1
    PB(0x75); PB(0x06);                                  // jnz odd
    PB(0xA2); PW(V_(cram_latch));                        // mov [cram_latch], al
    PB(0x5B); PB(0x58); PB(0xC3);                        // pop bx; pop ax; ret
    // odd:
    PB(0x24); PB(0x0F);                                  // and al, 0Fh
    PB(0x8A); PB(0x26); PW(V_(cram_latch));              // mov ah, [cram_latch]
    PB(0x88); PB(0xA7); PW(V_(cram) - 1);                // mov [bx + cram - 1], ah
    PB(0x88); PB(0x87); PW(V_(cram));                    // mov [bx + cram], al
    PB(0x89); PB(0xC6);                                  // mov si, ax
    PB(0x25); PW(0x0F0F);                                // and ax, 0F0Fh (R, B)
    PB(0x81); PB(0xE6); PW(0xF000);                      // and si, F000h (G)
    PB(0xC1); PB(0xEE); PB(0x08);                        // shr si, 8
    PB(0x09); PB(0xF0);                                  // or ax, si
    PB(0x80); PB(0xE3); PB(0x3E);                        // and bl, 3Eh (color * 2)
    PAL_STORE();
    PB(0x5B); PB(0x58); PB(0xC3);                        // pop bx; pop ax; ret
#endif
#undef PB
#undef PW
#undef V_
#undef S_
#undef PAL_STORE
    return (uint16_t) (p - stub);
}

/*
 * LD (FFFE),A / LD (FFFF),A from a block outside that slot (drc.c): the
 * new bank in [val]. The RAM mirror, the block table key, the WS window
 * (ROM window 1 for slot 1, the RAM window on PSRAM for slot 2: as
 * main.c's gg_platform_bank, GG_PSRAM_FIRST_BANK 0), the segments of the
 * generated code; map_pend tells the C side (drc_map_sync: gg.mapper,
 * gg_slot) to catch up. Slot 2 with the cartridge RAM enabled (keys[0]):
 * carry set, the helper. A helper each was ~10 a frame in Sonic, ~6 in
 * Super Monaco GP II (FFFF). Returns the end.
 */
static uint16_t put_map(uint8_t *stub, uint16_t at, uint16_t *map2, uint8_t cm) {
    uint8_t *p = stub + at;
    uint16_t a;
#define PB(x) (*p++ = (x))
#define PW(x) (a = (x), *p++ = a, *p++ = a >> 8)
#define S_(f) ((uint16_t) (env.state_addr + offsetof(drc_state_t, f)))
    for (uint8_t slot = 1; slot <= 2; slot++) {
        if (slot == 2) {
            *map2 = (uint16_t) (p - stub);
            PB(0x80); PB(0x3E); PW(S_(keys)); PB(0);         // cmp byte [keys], 0
            PB(0x74); PB(0x02);                              // je +2
            PB(0xF9); PB(0xC3);                              // stc; ret
        }
        PB(0x50);                                            // push ax
        PB(0xA0); PW(S_(val));                               // mov al, [val]
        if (cm) {
            PB(0xA2); PW(S_(map_val) + slot - 1);            // mov [map_val + slot - 1], al
        } else {
            PB(0xA2); PW((uint16_t) (0x1FFD + slot + 0xC000 + env.ram_delta));   // mirror
        }
        PB(0x80); PB(0x0E); PW(S_(map_pend)); PB(slot == 1 ? 4 : 8);   // or byte [map_pend], bit
        PB(0x22); PB(0x06); PW(S_(rom_mask));                // and al, [rom_mask]
        PB(0xA2); PW(S_(keys) + 1 + slot);                   // mov [keys + 1 + slot], al
        PB(0x88); PB(0xC4);                                  // mov ah, al
        PB(0xC0); PB(0xE8); PB(0x02);                        // shr al, 2
        PB(0x86); PB(0xE0);                                  // xchg ah, al
        PB(0x50);                                            // push ax (AH: WS bank)
        PB(0x24); PB(0x03);                                  // and al, 3
        PB(0xC0); PB(0xE0); PB(0x02);                        // shl al, 2
        PB(0x88); PB(0xC4);                                  // mov ah, al
        PB(0x30); PB(0xC0);                                  // xor al, al (AX: offset / 16)
        PB(0x05); PW(slot == 1 ? 0x3000 - 0x400 : 0x1000 - 0x800);   // add ax, window - slot
        PB(0xA3); PW(S_(segtab) + slot * 4);                 // mov [segtab + 2 * slot * 2], ax
        PB(0xA3); PW(S_(segtab) + slot * 4 + 2);
        PB(0x58);                                            // pop ax
        PB(0x88); PB(0xE0);                                  // mov al, ah
        PB(0x30); PB(0xE4);                                  // xor ah, ah
        // out ROM1 / RAM bank port, ax (16 bits: D4h / D0h on the WS;
        // patch 74 wrote C3h / C1h, the PC tests' ports, which on the WS
        // are the 8-bit ports and also wrote C4h / C2h: ROM0, slot 0's
        // window, set to 0 at each slot 2 change)
        PB(0xE7); PB(slot == 1 ? WS_CART_EXTBANK_ROM1_PORT : WS_CART_EXTBANK_RAM_PORT);
        PB(0x58);                                            // pop ax
        PB(0xF8); PB(0xC3);                                  // clc; ret
    }
#undef PB
#undef PW
#undef S_
    return (uint16_t) (p - stub);
}

// the mapper routines (put_map), once the ROM size is known (gg_init):
// only with a power of 2 banks (bank % banks as a mask), not with X4
static uint16_t map2_at;
void drc_rt_rom_banks(uint16_t b) {
    drc_st.rom_mask = (uint8_t) (b - 1);
    // (not with a Codemasters cartridge, whose banks are written at 0000h,
    // 4000h and 8000h: FFFEh and FFFFh are plain RAM there, and these
    // routines would map a bank for a byte stored in them)
    env.codemasters = gg.codemasters;
#ifdef GGSWAN_COLECO
    env.cv_megacart = b > 2;
    drc_st.keys[0] = env.cv_megacart ? (uint8_t) (gg.cv_bank + 1) : 0;
    if (env.cv_megacart) {
        uint16_t *st = (uint16_t*) IRAM(0x8800);
        uint16_t seg = (uint16_t) (0x2400u + ((uint16_t) (gg.cv_bank & 3) << 10));
        for (uint8_t p = 48; p < 64; p++)
            st[p] = seg;
    }
#endif
    if (!drc_no_fast && b && b <= 256 && !(b & (b - 1))
#ifdef GGSWAN_SG1000
        && 0   // (no mapper: FFFCh-FFFFh are RAM)
#endif
#ifdef GGSWAN_HOST
        && !getenv("GGSWAN_NOMAP")
#endif
        ) {
#ifdef GGSWAN_SMS
        if (gg.codemasters) {
            // rewrite STUB_MAP across the code banks so it saves into
            // drc_st.map_val instead of Sega's work RAM mirror (FFFE/FFFF)
            uint8_t *stub = (uint8_t*) IRAM(BUF_ADDR);
            uint16_t map_end = put_map(stub, STUB_MAP, &map2_at, 1);
            for (uint8_t i = 0; i < DRC_CACHE_BANKS; i++)
                psram_write(i, STUB_MAP, stub + STUB_MAP, map_end - STUB_MAP);
        }
#endif
        env.map1_off = STUB_MAP;
        env.map2_off = map2_at;
    }
}

// the C side of the mapper routines' bank changes (put_map): at every
// return from the generated code to C, before anything reads gg.mapper or
// gg_slot
static void drc_map_sync(void) {
    uint8_t p = drc_st.map_pend;
    if (!p)
        return;
    drc_st.map_pend = 0;
#ifdef GGSWAN_MSX
    // (bits 0-3: MegaROM bank registers written by the generated code, drc.c
    // write_const: the mapper's C state the same now; the segments and
    // keys are already these)
    for (uint8_t s = 0; s < 4; s++) {
        if (!(p & (1u << s)))
            continue;
        uint16_t a = msx.mapper == MSX_MAP_KONAMI_SCC ? (uint16_t) (0x5000u + ((uint16_t) s << 13))
            : msx.mapper == MSX_MAP_KONAMI ? (uint16_t) (0x4000u + ((uint16_t) s << 13))
            : (uint16_t) (0x6000u + ((uint16_t) s << 11));   // (ASCII8: 6000h-7800h; ASCII16: 6000h, 7000h)
        z80_write(a, drc_st.rec_pad[4 + s]);
    }
    if (p & 0x10)
        msx_psg_r15_set(drc_st.msx_psg_r15);   // (OUT (A1h),A to R15: drc.c)
    return;
#endif
#ifdef GGSWAN_SMS
    if (gg.codemasters) {
        if (p & 4) z80_write(0x4000, drc_st.map_val[0]);
        if (p & 8) z80_write(0x8000, drc_st.map_val[1]);
        return;
    }
#endif
    if (p & 4)
        z80_write(0xFFFE, gg_ram[0x1FFE]);
    if (p & 8)
        z80_write(0xFFFF, gg_ram[0x1FFF]);
}

// the block at 0038h (IM 1 interrupts), for the line routine and
// drc_fast_reentry: drc_st.fast38 (offset, segment: 0 unknown), fast38_bank
#define fast38_off drc_st.fast38[0]
#define fast38_seg drc_st.fast38[1]
#define fast38_bank drc_st.fast38_bank

/*
 * The L0 cache emptied, in pieces. One REP STOSW over its 4 KiB is 6000
 * cycles, 24 WS lines, and Mednafen's V30MZ (nileswan-medem) runs a REP to
 * its end before it takes an interrupt (the real CPU takes it between two
 * turns): the line interrupt at the end of the WS screen came that late,
 * the new scroll written well into the next screen, its top with the old
 * one (Shinobi's fence, vertical bars, broken in two for a frame).
 */
static void l0_clear(void) {
    for (uint16_t a = 0; a < L0_SIZE; a += 256)
        memset(IRAM(L0_ADDR + a), 0xFF, 256);
}

#ifdef GGSWAN_SF7000
#include "sf7000.h"
/*
 * sfswan: where translated code came from (drc.c: FLAT). sf_mark is the
 * translator's, for every instruction of a block: a byte of the code map
 * for its 16 bytes (the internal RAM: translated code looks there before
 * it writes), a bit for each of its bytes (the tables' bank: the RAM
 * window moved there to set them, the ROM's first window to read them).
 * z80_write (gg.c) calls gg_platform_code_write for a write where the map
 * says code: if a byte of an instruction was written, all the blocks are
 * thrown away (when the block running ends: drc_helper), and both maps
 * with them.
 */
#define sf_cmap_ptr ((uint8_t*) IRAM(SF_CMAP_ADDR))
static void sf_mark(uint16_t pc, uint16_t len) {
    outportw(WS_CART_EXTBANK_RAM_PORT, SF_VRAM_BANK);
    {
        uint8_t __far *bits = MK_FP(0x1000, SF_CBITS_OFF);
        for (uint16_t a = pc; len--; a++) {
            sf_cmap_ptr[a >> SF_CMAP_SHIFT] = 1;
            bits[a >> 3] |= (uint8_t) (1 << (a & 7));
        }
    }
    ws_ram_window_restore();
}

/*
 * A byte of a translated instruction written: the blocks go (the one
 * running stops there: drc_helper), and the byte is remembered for good,
 * a bit for each byte after the others' in the tables' bank and a byte
 * for each 256 in the internal RAM: an instruction with such a byte is
 * the interpreter's from now on (sf_smc, the translator's question; drc.c
 * says why).
 */
#define sf_smc_page ((uint8_t*) IRAM(SF_SMC_PAGE_ADDR))
uint16_t sf_smc_count;   // (diagnostics: how many bytes)
void gg_platform_code_write(uint16_t a) {
    const uint8_t __far *bits = MK_FP(0x2000, SF_CBITS_OFF);
    if (bits[a >> 3] & (1 << (a & 7))) {
        drc_flush_request = 1;
        outportw(WS_CART_EXTBANK_RAM_PORT, SF_VRAM_BANK);
        ((uint8_t __far*) MK_FP(0x1000, SF_SMCBITS_OFF))[a >> 3] |= (uint8_t) (1 << (a & 7));
        ws_ram_window_restore();
        sf_smc_page[a >> 8] = 1;
        sf_smc_count++;
#ifdef GGSWAN_HOST
        if (getenv("SF_SMC")) fprintf(stderr, "code written at %04X (pc %04X, block %04X)\n", a, z80.pc, drc_last_tr_pc);
#endif
    }
}

static uint8_t sf_smc(uint16_t pc, uint16_t len) {
    uint16_t end = pc + len - 1;
    if (!sf_smc_page[pc >> 8] && !sf_smc_page[end >> 8])
        return 0;
    const uint8_t __far *bits = MK_FP(0x2000, SF_SMCBITS_OFF);
    for (uint16_t a = pc; len--; a++)
        if (bits[a >> 3] & (1 << (a & 7)))
            return 1;
    return 0;
}

static void sf_maps_clear(void) {
    memset(sf_cmap_ptr, 0, 0x10000u >> SF_CMAP_SHIFT);
#ifdef GGSWAN_ZX
    // (zxswan: the ROM, 0000h-3FFFh, always marked: a write there goes to
    // z80_write, which leaves it as it is; the picture, 4000h-5AFFh, 2: a
    // byte stored there by translated code is stored and its cell marked
    // in place, drc.c flat_write; anything else, z80_write. Code
    // translated there makes it 1, sf_mark)
    memset(sf_cmap_ptr, 1, 0x4000u >> SF_CMAP_SHIFT);
    memset(sf_cmap_ptr + (0x4000u >> SF_CMAP_SHIFT), 2, 0x1B00u >> SF_CMAP_SHIFT);
#endif
    // (the PSRAM in the RAM window, said here: see drc_rt_init)
    outportb(WS_CART_BANK_FLASH_PORT, WS_CART_BANK_FLASH_ENABLE);
    outportw(WS_CART_EXTBANK_RAM_PORT, SF_VRAM_BANK);
    _fmemset(MK_FP(0x1000, SF_CBITS_OFF), 0, 0x2000);
    ws_ram_window_restore();
}
#endif

static void flush(void) {
    pending_link = 0;
    fast38_seg = 0;
#ifdef GGSWAN_MSX
    drc_st.rec_pad[MSX_ANY_PAD] = 0;   // (the exit that asked is gone with its link)
#endif
#ifdef GGSWAN_SF7000
    sf_maps_clear();
#endif
    l0_clear();
    psram_write(DRC_CODE_BANKS, T_OFF, NULL, HASH_SIZE * 2);
    cache_bank = 0;
    cache_top = CACHE_START;
    drc_stat_flushes++;
}

// diagnostics: switch off parts of the block building (before the first
// translation)
static uint8_t known_start(uint16_t pc);

void drc_rt_options(uint8_t no_trace, uint8_t no_inline) {
    env.no_trace = no_trace;
    env.no_inline = no_inline;
}

// diagnostics/measurement: long blocks do not stop at blocks already
// translated (patch 101 off)
void drc_rt_known_starts(uint8_t on) {
    env.known_start = on ? known_start : 0;
}

#ifdef GGSWAN_SG1000
static uint16_t sg_at[6];   // (the offsets of drc_emit_sg_stubs' routines)
#endif
#if defined(GGSWAN_ZX) && !defined(GGSWAN_HOST)
/*
 * zxswan (patch 576): IN r,(C) from the floating bus, for translated code
 * (drc.c, the call's place): AL the byte the ULA is fetching at this
 * T-state, FFh when it fetches none, carry clear; carry set: not worked
 * out here (the block's cycles are being counted from another start
 * after a write over code: drc_cycles_left's "remapped"), the helper
 * then. The same sums as zx.c's zx_now and floating_bus with
 * drc_cycles_left inside a block, in the registers translated code has
 * free (AX - A is on the stack there - SI, DI; BX, CX, DX kept; DS the
 * C data, ES the Spectrum's memory):
 *   t = zx_slice_start + zx_slice_len - z80.cycles + block_start
 *       - drc_st.cycles, less the 14,336 T-states before the picture;
 *   out of 0-43,007 (192 lines of 224): FFh;
 *   line = t / 224, x = t % 224 (one DIV by the byte at the routine's
 *   end); x from 128 on, or the second half of its 8 T-states: FFh;
 *   else the bitmap's byte or the attribute's (x's bit 0) of column
 *   (x >> 2) | ((x >> 1) & 1).
 * Written with the assembler (182 bytes) and kept as its bytes; the ten
 * addresses are put in below. It was the helper each time: the stub,
 * drc_helper, z80_in and floating_bus in C with two 32-bit divisions,
 * 600 cycles for Arkanoid's sound routine 90 times a frame (84AEh).
 */
static int16_t block_start;
static uint8_t remapped;
static void put_zxfb(uint8_t *p) {
    static const uint8_t __far code[] = {
        0x80, 0x3E, 0x00, 0x00, 0x00, 0x74, 0x03, 0xE9, 0xA9, 0x00, 0x8B, 0x36, 0x00, 0x00, 0x8B, 0x3E,
        0x00, 0x00, 0x03, 0x36, 0x00, 0x00, 0x13, 0x3E, 0x00, 0x00, 0x2B, 0x36, 0x00, 0x00, 0x1B, 0x3E,
        0x00, 0x00, 0xA1, 0x00, 0x00, 0x01, 0xC6, 0x83, 0xD7, 0x00, 0x09, 0xC0, 0x79, 0x01, 0x4F, 0xA1,
        0x00, 0x00, 0x29, 0xC6, 0x83, 0xDF, 0x00, 0x09, 0xC0, 0x79, 0x01, 0x47, 0x81, 0xEE, 0x00, 0x38,
        0x83, 0xDF, 0x00, 0x75, 0x6A, 0x81, 0xFE, 0x00, 0xA8, 0x73, 0x64, 0x89, 0xF0, 0x2E, 0xF6, 0x36,
        0x00, 0x00, 0x80, 0xFC, 0x80, 0x73, 0x58, 0xF6, 0xC4, 0x04, 0x75, 0x53, 0x89, 0xC6, 0x88, 0xE0,
        0x30, 0xE4, 0x89, 0xC7, 0xC1, 0xE8, 0x02, 0xD1, 0xEF, 0x83, 0xE7, 0x01, 0x09, 0xC7, 0x89, 0xF0,
        0xF6, 0xC4, 0x01, 0x75, 0x28, 0x30, 0xE4, 0x89, 0xC6, 0x83, 0xE6, 0x38, 0xC1, 0xE6, 0x02, 0x09,
        0xF7, 0x89, 0xC6, 0x81, 0xE6, 0xC0, 0x00, 0xC1, 0xE6, 0x05, 0x09, 0xF7, 0x24, 0x07, 0x88, 0xC4,
        0x30, 0xC0, 0x09, 0xC7, 0x81, 0xCF, 0x00, 0x40, 0x26, 0x8A, 0x05, 0xF8, 0xC3, 0x30, 0xE4, 0x24,
        0xF8, 0xC1, 0xE0, 0x02, 0x01, 0xC7, 0x81, 0xC7, 0x00, 0x58, 0x26, 0x8A, 0x05, 0xF8, 0xC3, 0xB0,
        0xFF, 0xF8, 0xC3, 0xF9, 0xC3, 0xE0,
    };
    _Static_assert(sizeof(code) == 0xB6, "put_zxfb");
    _fmemcpy(p, code, sizeof(code));
#define ZXFB_W(off, v) do { uint16_t w_ = (uint16_t) (v); p[off] = (uint8_t) w_; p[(off) + 1] = (uint8_t) (w_ >> 8); } while (0)
    ZXFB_W(0x02, (uint16_t) &remapped);              // cmp byte [remapped], 0
    ZXFB_W(0x0C, (uint16_t) &zx_slice_start);        // mov si, [..] / mov di, [.. + 2]
    ZXFB_W(0x10, (uint16_t) &zx_slice_start + 2);
    ZXFB_W(0x14, (uint16_t) &zx_slice_len);          // add si, [..] / adc di, [.. + 2]
    ZXFB_W(0x18, (uint16_t) &zx_slice_len + 2);
    ZXFB_W(0x1C, (uint16_t) &z80.cycles);            // sub si, [..] / sbb di, [.. + 2]
    ZXFB_W(0x20, (uint16_t) &z80.cycles + 2);
    ZXFB_W(0x23, (uint16_t) &block_start);           // mov ax, [block_start]: + its sign's word
    ZXFB_W(0x30, (uint16_t) &drc_st.cycles);         // mov ax, [cycles]: - its sign's word
    ZXFB_W(0x50, STUB_ZXFB + 0xB5);                  // div byte cs:[the 224 at the end]
#undef ZXFB_W
}
#endif

void drc_rt_init(uint16_t bank) {
    code_bank = bank;
#ifdef GGSWAN_HOST
    env.z80_addr = HOST_Z80_ADDR;
    env.state_addr = HOST_ST_ADDR;
    env.vdp_addr = HOST_VDP_ADDR;
#else
    env.z80_addr = (uint16_t) &z80;
    env.state_addr = (uint16_t) &drc_st;
    env.vdp_addr = (uint16_t) &gg.vdp;
#endif
    env.vram_addr = 0x4000;   // Game Gear VRAM = WS tiles (main.c)
    env.exit_off = STUB_EXIT;
    // the name table routine's table (as conv_entry, main.c)
    for (uint8_t i = 0; i < 8; i++)
        drc_st.nt_flags[i] = (i & 1 ? 0x4000 : 0) | (i & 2 ? 0x8000 : 0) | (i & 4 ? 0x0200 : 0);
#ifdef GGSWAN_MSX
    drc_st.rec_pad[MSX_RAM_KEY_PAD] = drc_msx_low ? 0xFD : RAM_KEY;   // (DYN: msx_low_set)
#endif
    env.no_fast = drc_no_fast;
    // (not with X4, nor without links: the self-check compares F whole)
    env.flag_need = !drc_no_fast && !drc_no_links;
#ifdef GGSWAN_HOST
    if (drc_flags_all) env.flag_need = 0;   // (drcsys.py --flags-all)
#endif
    env.cram_off = drc_no_fast ? 0 : STUB_CRAM;   // (X4: CRAM through the helper)
    env.cls_off = drc_no_fast ? 0 : STUB_CLS;
    env.psg_queue = !drc_no_fast;
    env.pad_in = !drc_no_fast;     // (X4: inline, no deferred tile writes)
    // following JP/JR inside a block is off by default: it breaks the
    // scroll and the status bar of Wonder Boy III on the WonderSwan (not
    // on the PC tests, cause not found) and gained under 1%
    env.no_trace = 1;
    env.known_start = known_start;
    drc_st.table_seg = DRC_TABLE_SEG;
    env.ram_delta = 0x8000 - 0xC000;   // Game Gear RAM at IRAM 8000h
    env.ram_base = 0xC000;
    env.ram_win_size = 0x2000;
    env.ram_read_win = 0x4000;
    env.ram_mask = 0x1FFF;
    env.ram_iram = 0x8000;
    env.segtab_addr = env.state_addr + offsetof(drc_state_t, segtab);
    env.segtab_1k = 0;
    env.rom_wr_ignore = 0;
    env.psg_lo = 0x40;
    env.psg_hi = 0x7F;
    env.vdp_pmask = 0xC0;
    env.vdp_pval = 0x80;
#ifdef GGSWAN_MSX
    // MSX1: E000h-FFFFh of Slot 3 RAM in IRAM 8000h-9FFFh; VDP on 98h/99h
    env.ram_delta = (int16_t) (0x8000 - 0xE000);
    env.ram_base = 0xE000;
    env.ram_win_size = 0x2000;
    env.ram_read_win = 0x2000;
    env.ram_mask = 0x1FFF;
    env.ram_iram = 0x8000;
    env.pad_in = 0;
    env.psg_queue = 0;
    env.psg_lo = 0;
    env.psg_hi = 0;
    env.vdp_pmask = 0xFE;
    env.vdp_pval = 0x98;
#ifdef GGSWAN_HOST
    env.msx_vseg = 0x2000;
    env.msx_vbank = 0xFFFF;
    env.msx_rbank = MSX_RAM_BANK;
    env.msx_tmp_addr = 0;
#else
    env.msx_vseg = 0x2000;
    env.msx_vbank = MSX_BIOS_BANK;
    env.msx_rbank = MSX_RAM_BANK;
    env.msx_tmp_addr = MSX_TMP_ADDR;
#endif
    env.msx_hle = 0;
#endif
#ifdef GGSWAN_COLECO
    // ColecoVision: 1 KiB RAM mirrored across 6000h-7FFFh (IRAM 8000h-83FFh),
    // 1 KiB open bus FFh at 8400h-87FFh, 64x1 KiB segtab at 8800h-887Fh
    env.ram_delta = 0x8000 - 0x6000;
    env.ram_base = 0x6000;
    env.ram_win_size = 0x2000;
    env.ram_read_win = 0x2000;
    env.ram_mask = 0x03FF;
    env.ram_iram = 0x8000;
    env.segtab_addr = 0x8800;
    env.segtab_1k = 1;
    env.rom_wr_ignore = 1;
    env.pad_in = 0;
    env.psg_lo = 0xE0;
    env.psg_hi = 0xFF;
    env.vdp_pmask = 0xE0;
    env.vdp_pval = 0xA0;
    env.cv_megacart = gg.rom_banks > 2;
#ifdef GGSWAN_HOST
    if (getenv("CV_NO_HLE")) drc_cv_hle = 0;
#endif
    env.cv_hle = drc_cv_hle && !drc_cv_bios_own;
    drc_st.keys[0] = env.cv_megacart ? (uint8_t) (gg.cv_bank + 1) : 0;
    memset(IRAM(0x8400), 0xFF, 0x0400);
    {
        uint16_t *st = (uint16_t*) IRAM(0x8800);
        for (uint8_t p = 0; p < 8; p++)
            st[p] = 0x2000;                                                // 0000h-1FFFh BIOS (ROM0)
        for (uint8_t p = 8; p < 24; p++)
            st[p] = (uint16_t) ((0x8400u - ((uint16_t) p << 10)) >> 4);    // 2000h-5FFFh open bus
        for (uint8_t p = 24; p < 32; p++)
            st[p] = (uint16_t) ((0x8000u - ((uint16_t) p << 10)) >> 4);    // 6000h-7FFFh 1 KiB RAM
        for (uint8_t p = 32; p < 48; p++)
            st[p] = 0x1C00;                                                // 8000h-BFFFh ROM (ROM0 + 4000h)
        uint16_t hi = env.cv_megacart
            ? (uint16_t) (0x2400u + ((uint16_t) (gg.cv_bank & 3) << 10))
            : 0x1C00u;
        for (uint8_t p = 48; p < 64; p++)
            st[p] = hi;                                                    // C000h-FFFFh ROM / MegaCart
    }
#endif
#ifdef GGSWAN_SF7000
    // sfswan: the memory is one segment, the RAM window (drc.c: FLAT)
    env.flat = 1;
    env.ram_delta = 0;
    env.cmap = SF_CMAP_ADDR;
    env.mark = sf_mark;
    env.smc = sf_smc;
    env.pad_in = 0;   // (ports C0h-FFh: the keyboard, the disk: all by the helper)
    env.sf_vseg = 0x2000;
    env.sf_rbank = SF_RAM_BANK;
#ifdef GGSWAN_HOST
    env.sf_vbank = 0xFFFF;   // (the PC tools: no bank to move)
#else
    env.sf_vbank = SF_VRAM_BANK;
#endif
    sf_cmap = sf_cmap_ptr;
#if defined(GGSWAN_ZX) && !defined(GGSWAN_HOST)
    env.zxfb_off = drc_no_fast ? 0 : STUB_ZXFB;
#endif
    // (nothing seen written yet. Patch 570: the PSRAM in the RAM window
    // said here. This runs before video_init, which is where the window
    // is put on the PSRAM for good - main() has it on the cartridge's
    // SRAM until then - so the two bitmaps were cleared in the SRAM's
    // second bank, 4000h-7FFFh of it, and the PSRAM's kept what the
    // program before had left there: on the console any instruction of
    // a page with one written byte could come out as written, an
    // interpreted step each time it ran, a different set every start -
    // Sabre Wulf and Atic Atac at 2 to 4 frames a second, half the time
    // in steps. The simulator's PSRAM starts as zeros: nothing there)
    memset(sf_smc_page, 0, 256);
    outportb(WS_CART_BANK_FLASH_PORT, WS_CART_BANK_FLASH_ENABLE);
    outportw(WS_CART_EXTBANK_RAM_PORT, SF_VRAM_BANK);
    _fmemset(MK_FP(0x1000, SF_SMCBITS_OFF), 0, 0x2000);
    ws_ram_window_restore();
    sf_smc_count = 0;
#endif

    for (cache_bank = 0; cache_bank < DRC_CACHE_BANKS; cache_bank++) {
        uint8_t *stub = (uint8_t*) IRAM(BUF_ADDR);   // (translation buffer)
        memset(stub, 0xCC, CACHE_START);
        env.dyn_off = put_dyn(stub, cache_bank);   // (the same in every bank)
        uint16_t reason = env.state_addr + offsetof(drc_state_t, reason);
        uint16_t resume = env.state_addr + offsetof(drc_state_t, resume);
        uint8_t *p = stub + STUB_EXIT;
        *p++ = 0xC6; *p++ = 0x06; *p++ = reason; *p++ = reason >> 8; *p++ = 0;   // reason = 0
#ifdef GGSWAN_SG1000
        *p++ = 0xE9; *p++ = (uint8_t) (STUB_LINE - (STUB_EXIT + 8));            // jmp LINE stub
        *p++ = (uint8_t) ((STUB_LINE - (STUB_EXIT + 8)) >> 8);
        uint16_t common = put_line(stub);
#else
        // (ggswan, smsswan: the routine's entry comes after its common part)
        uint16_t line_entry;
        uint16_t common = put_line(stub, &line_entry);
        env.exit_c_off = common;
        *p++ = 0xE9; *p++ = (uint8_t) (line_entry - (STUB_EXIT + 8));           // jmp LINE stub
        *p++ = (uint8_t) ((line_entry - (STUB_EXIT + 8)) >> 8);
#endif
#ifdef GGSWAN_MSX
        {
            // the exits' short form (drc.c exit_x): call here / dw target,
            // in the free bytes after EXIT and after HELPER
            uint16_t zpc = env.z80_addr + offsetof(z80_t, pc);
            uint16_t lnk = env.state_addr + offsetof(drc_state_t, link);
            for (uint8_t k = 0; k < 2; k++) {
                uint16_t at = k ? STUB_EXIT_NL : STUB_EXIT_LNK;
                p = stub + at;
                *p++ = 0x5E;                                                     // pop si (the dw)
                *p++ = 0x2E; *p++ = 0x8B; *p++ = 0x3C;                           // mov di, cs:[si]
                *p++ = 0x89; *p++ = 0x3E; *p++ = zpc; *p++ = zpc >> 8;           // mov [pc], di
                if (!k) {
                    *p++ = 0x8D; *p++ = 0x74; *p++ = 0xF8;                       // lea si, [si - 8] (L)
                    *p++ = 0x89; *p++ = 0x36; *p++ = lnk; *p++ = lnk >> 8;       // mov [link], si
                } else {
                    *p++ = 0xC7; *p++ = 0x06; *p++ = lnk; *p++ = lnk >> 8; *p++ = 0; *p++ = 0;   // mov word [link], 0
                }
                uint16_t rel = STUB_EXIT - (uint16_t) (p + 3 - stub);
                *p++ = 0xE9; *p++ = (uint8_t) rel; *p++ = (uint8_t) (rel >> 8);  // jmp EXIT
            }
            env.exit_lnk_off = STUB_EXIT_LNK;
            env.exit_nl_off = STUB_EXIT_NL;
        }
#endif
        p = stub + STUB_HELPER;
        *p++ = 0x8F; *p++ = 0x06; *p++ = resume; *p++ = resume >> 8;             // pop [resume]
        *p++ = 0xC6; *p++ = 0x06; *p++ = reason; *p++ = reason >> 8; *p++ = 1;   // reason = 1
        {
            uint16_t rel = common - (uint16_t) (p + 3 - stub);
            *p++ = 0xE9; *p++ = (uint8_t) rel; *p++ = (uint8_t) (rel >> 8);     // jmp common
        }
        // HCALL: store the registers, call the helper, load them, return
        p = put_store_regs(stub + STUB_HCALL);
#ifdef GGSWAN_HOST
        *p++ = 0xCD; *p++ = 0x80;                                                // int 80h (drcsys.py)
#else
        *p++ = 0xFF; *p++ = 0x1E; *p++ = (uint16_t) drc_tramp; *p++ = (uint16_t) drc_tramp >> 8;   // call far [drc_tramp]
#endif
        {
            uint16_t z = env.z80_addr, sp = z + offsetof(z80_t, sp);
            *p++ = 0xA1; *p++ = z; *p++ = z >> 8;                                // mov ax, [a]
            *p++ = 0x8B; *p++ = 0x0E; *p++ = z + 2; *p++ = (z + 2) >> 8;         // mov cx, [c]
            *p++ = 0x8B; *p++ = 0x16; *p++ = z + 4; *p++ = (z + 4) >> 8;         // mov dx, [e]
            *p++ = 0x8B; *p++ = 0x1E; *p++ = z + 6; *p++ = (z + 6) >> 8;         // mov bx, [l]
            *p++ = 0x8B; *p++ = 0x2E; *p++ = sp; *p++ = sp >> 8;                 // mov bp, [sp]
#if defined(GGSWAN_SF7000) || defined(GGSWAN_COLECO)
            {
                // sfswan: the helper found code written (drc_st.pad2): not
                // back into the block, which may be what was written, but
                // out by the exit, with the Z80's pc as the block left it
                // before the call (drc.c: flat_pc) or the step moved it
                uint16_t ab = env.state_addr + offsetof(drc_state_t, pad2);
                uint16_t lk = env.state_addr + offsetof(drc_state_t, link);
                *p++ = 0x80; *p++ = 0x3E; *p++ = ab; *p++ = ab >> 8; *p++ = 0;   // cmp byte [pad2], 0
                *p++ = 0x74; *p++ = 17;                                          // je ret
                *p++ = 0xC6; *p++ = 0x06; *p++ = ab; *p++ = ab >> 8; *p++ = 0;   // mov byte [pad2], 0
                *p++ = 0x83; *p++ = 0xC4; *p++ = 0x02;                           // add sp, 2
                *p++ = 0xC7; *p++ = 0x06; *p++ = lk; *p++ = lk >> 8; *p++ = 0; *p++ = 0;   // link = 0
                uint16_t rel = STUB_EXIT - (uint16_t) (p + 3 - stub);
                *p++ = 0xE9; *p++ = (uint8_t) rel; *p++ = (uint8_t) (rel >> 8);  // jmp EXIT
            }
#endif
            *p++ = 0xC3;                                                         // ret
        }
#ifdef GGSWAN_HOST
        if (p > stub + STUB_LINE) { printf("HCALL stub too long\n"); exit(1); }
#endif
        env.helper_off = STUB_HCALL;
        env.ram_blocks = 1;
        env.ctl_off = STUB_CTL;
        uint16_t l5 = drc_emit_ctl_stub(&env, stub + STUB_CTL, STUB_CTL);
        env.ctl2_off = STUB_CTL + drc_ctl_second;
#ifdef GGSWAN_HOST
        if (STUB_CTL + l5 > CACHE_START) { printf("CTL stub too long\n"); exit(1); }
        if (getenv("GGSWAN_STUBS")) printf("CTL stub %X bytes\n", l5);
#else
        (void) l5;
#endif
        env.nt_stub_off = STUB_NT;
        uint16_t end = put_nt(stub, STUB_NT);
#ifdef GGSWAN_HOST
        if (end > CACHE_START) { printf("NT stub: no room (%X)\n", end); exit(1); }
#endif
#ifndef GGSWAN_SG1000
        env.nt_run_off = drc_no_fast ? 0 : STUB_NT_RUN;
        {
            uint16_t nt_run_end = put_nt_run(stub, STUB_NT_RUN);
#ifdef GGSWAN_HOST
            if (nt_run_end > CACHE_START) { printf("NT_RUN stub: no room (%X)\n", nt_run_end); exit(1); }
            if (getenv("GGSWAN_STUBS")) printf("NT_RUN end %X\n", nt_run_end);
#else
            (void) nt_run_end;
#endif
        }
#endif
        uint16_t l6 = drc_emit_cls_stub(&env, stub + STUB_CLS, STUB_CLS);
#ifdef GGSWAN_HOST
        if (STUB_CTL + l5 > STUB_MAP || end > STUB_CLS || STUB_CLS + l6 > STUB_TROW) { printf("CLS stub: no room\n"); exit(1); }
        if (getenv("GGSWAN_STUBS")) printf("CLS stub %X bytes\n", l6);
#else
        (void) l6;
#endif
        uint16_t cram_end = put_cram(stub, STUB_CRAM);
        {
            uint16_t map_end = put_map(stub, STUB_MAP, &map2_at, 0);
#ifdef GGSWAN_HOST
            if (map_end > STUB_MAP_END) { printf("MAP stub: no room (%X)\n", map_end); exit(1); }
            if (getenv("GGSWAN_STUBS")) printf("MAP stubs end %X\n", map_end);
#else
            (void) map_end;
#endif
            uint16_t l7 = drc_emit_vcnt_stub(&env, stub + STUB_VCNT, STUB_VCNT);
#ifdef GGSWAN_HOST
            if (STUB_VCNT + l7 > STUB_VCNT_END) { printf("VCNT stub: no room (%X)\n", l7); exit(1); }
#ifndef GGSWAN_SG1000
            if (getenv("GGSWAN_STUBS")) printf("VCNT stub %X bytes at %X\n", l7, STUB_VCNT);
#endif
#else
            (void) l7;
#endif
            if (!drc_no_fast)
                env.vcnt_off = STUB_VCNT;
        }
        env.outi_off = STUB_OUTI;
        uint16_t outi1 = 0;
        uint16_t l1 = drc_emit_run_stub(&env, stub + STUB_OUTI, STUB_OUTI, 0, drc_no_fast ? 0 : &outi1);
        uint16_t l2 = drc_emit_run_stub(&env, stub + STUB_OUTI + DRC_OUTD_DELTA, STUB_OUTI + DRC_OUTD_DELTA, 1, 0);
        env.outi1_off = outi1;
        env.pairs_off = 0;
        env.ntw_off = 0;
        env.ntwa_off = 0;
        env.trow_off = 0;
        env.vwait_off = 0;
        if (!drc_no_fast) {
            uint16_t ntwa = 0;
            uint16_t l9 = drc_emit_ntw_stub(&env, stub + STUB_NTW, STUB_NTW, &ntwa);
#ifdef GGSWAN_HOST
            if (STUB_NTW + l9 > STUB_VWAIT) { printf("NTW stub: no room (%X)\n", l9); exit(1); }
            if (getenv("GGSWAN_STUBS")) printf("NTW stub %X bytes\n", l9);
#else
            (void) l9;
#endif
            env.ntw_off = STUB_NTW + DRC_NTW_ENTRY;
            env.ntwa_off = ntwa;
            env.trow_off = 0;
            if (env.cls_off) {
                uint16_t l10 = drc_emit_trow_stub(&env, stub + STUB_TROW, STUB_TROW);
#ifdef GGSWAN_HOST
                if (STUB_TROW + l10 > CACHE_START) { printf("TROW stub: no room (%X)\n", l10); exit(1); }
                if (getenv("GGSWAN_STUBS")) printf("TROW stub %X bytes\n", l10);
#else
                (void) l10;
#endif
                env.trow_off = STUB_TROW + DRC_TROW_ENTRY;
            }
            uint16_t l8 = drc_emit_pairs_stub(&env, stub + STUB_PAIRS, STUB_PAIRS);
#ifdef GGSWAN_HOST
            if (STUB_PAIRS + l8 > CACHE_START) { printf("PAIRS stub: no room (%X)\n", l8); exit(1); }
            if (getenv("GGSWAN_STUBS")) printf("PAIRS stub %X bytes\n", l8);
#else
            (void) l8;
#endif
            env.pairs_off = STUB_PAIRS + DRC_PAIRS_ENTRY;
            uint16_t l11 = drc_emit_vwait_stub(&env, stub + STUB_VWAIT, STUB_VWAIT);
#ifdef GGSWAN_HOST
            if (STUB_VWAIT + l11 > CACHE_START) { printf("VWAIT stub: no room (%X)\n", l11); exit(1); }
            if (getenv("GGSWAN_STUBS")) printf("VWAIT stub %X bytes\n", l11);
#else
            (void) l11;
#endif
            env.vwait_off = STUB_VWAIT;
        }
        env.ldi_off = STUB_LDI;
        uint16_t l3 = drc_emit_ldi_stub(&env, stub + STUB_LDI, STUB_LDI, 0);
        uint16_t l4 = drc_emit_ldi_stub(&env, stub + STUB_LDI + DRC_LDD_DELTA, STUB_LDI + DRC_LDD_DELTA, 1);
#ifdef GGSWAN_HOST
        if (getenv("GGSWAN_STUBS")) printf("stubs: NT end %X, CRAM end %X, OUTI %X, OUTD %X, LDI %X, LDD %X\n", end, cram_end, l1, l2, l3, l4);
#ifdef GGSWAN_SG1000
        if (cram_end > STUB_OUTI || STUB_OUTI + l1 > STUB_LDI || STUB_OUTI + DRC_OUTD_DELTA < STUB_TROW + 0xE0
            || STUB_OUTI + DRC_OUTD_DELTA + l2 > STUB_NTW
            || l3 > DRC_LDD_DELTA || STUB_LDI + DRC_LDD_DELTA + l4 > STUB_HCALL) { printf("stubs too long\n"); exit(1); }
#else
        if (cram_end > STUB_OUTI || STUB_OUTI + l1 > STUB_VCNT || STUB_OUTI + DRC_OUTD_DELTA < STUB_TROW + 0xE0
            || STUB_OUTI + DRC_OUTD_DELTA + l2 > STUB_NTW
            || l3 > DRC_LDD_DELTA || STUB_LDI + DRC_LDD_DELTA + l4 > STUB_NT_RUN) { printf("stubs too long\n"); exit(1); }
#endif
#else
        (void) end; (void) cram_end; (void) l1; (void) l2; (void) l3; (void) l4;
#endif
#ifdef GGSWAN_SG1000
        // sgswan: its own routines for the ports and bulk VRAM runs, in the
        // unused GG/SMS stub space (STUB_VCNT..CACHE_START, 1576 bytes)
        {
            env.sg_vdp = env.vdp_addr;
            uint16_t ls = drc_emit_sg_stubs(&env, stub + STUB_VCNT, STUB_VCNT, sg_at);
#ifdef GGSWAN_HOST
            if (STUB_VCNT + ls > CACHE_START) { printf("SG stubs: no room (%X)\n", ls); exit(1); }
            if (getenv("GGSWAN_STUBS")) printf("SG stubs %X bytes (end %X)\n", ls, STUB_VCNT + ls);
#else
            (void) ls;
#endif
        }
#endif
#if defined(GGSWAN_ZX) && !defined(GGSWAN_HOST)
        put_zxfb(stub + STUB_ZXFB);
        {
            // (patch 590: the LDI routine's run into the picture, after
            // it: 115 bytes, over what is left of the SG-1000's routine
            // for the VDP's control port, which no zxswan block calls)
            _Static_assert(DRC_ZX_LDPIC >= STUB_ZXFB + 0xB6 && DRC_ZX_LDPIC + 0x80 <= STUB_MAP, "zxswan: LDPIC's place");
            uint16_t lp = drc_emit_zx_ldpic(&env, stub + DRC_ZX_LDPIC, DRC_ZX_LDPIC);
            (void) lp;
        }
#endif
        code_write(0, stub, CACHE_START);
    }
#ifdef GGSWAN_SG1000
    // sgswan: the routines above are for the Game Gear's VDP, whose VRAM
    // is the WS's tiles. The TMS9918A's is not (main.c, sg_video.inc):
    // its ports go to z80_out and z80_in, runs of OUTI to the interpreter
    env.vdp_addr = 0;
    env.ctl_off = 0;
    env.ctl2_off = 0;
    env.cram_off = 0;
    env.cls_off = 0;
    env.nt_stub_off = 0;
    env.nt_run_off = 0;
    env.vcnt_off = 0;
    env.vwait_off = 0;
    env.outi_off = 0;
    env.outi1_off = 0;
    env.pairs_off = 0;
    env.ntw_off = 0;
    env.ntwa_off = 0;
    env.trow_off = 0;
#ifdef GGSWAN_COLECO
    env.ram_blocks = 0;   // work RAM stays interpreted
#endif
    // (GGSWAN_SG_NOSTUBS: a build for the tests, every port by the helper)
#if !defined(GGSWAN_SG_NOSTUBS) && !defined(GGSWAN_ZX)   // (zxswan: no TMS9918A)
    if (!drc_no_fast)
#else
    if (0)
#endif
    {
        env.sg_out_off = sg_at[0];
        env.sg_in_off = sg_at[1];
        env.sg_st_off = sg_at[2];
        env.sg_ctl_off = sg_at[3];
        env.sg_out_run_off = sg_at[4];
        env.sg_fill_run_off = sg_at[5];
    }
#endif
    drc_st.segtab[6] = (uint16_t) (0x0800 - 0x0C00);
    drc_st.segtab[7] = (uint16_t) (0x0800 - 0x0E00);
#ifdef GGSWAN_SF7000
    for (uint8_t i = 0; i < 8; i++)
        drc_st.segtab[i] = 0x1000;
    memset(drc_st.keys, 0, sizeof(drc_st.keys));
#elif defined(GGSWAN_MSX)
    gg_platform_msx_map();
#endif
    flush();
}

/*
 * A state brought back (main.c state_load, patch 320): what was translated
 * stays. The blocks are the ROM's, found by address and bank, and those in
 * RAM check their bytes each time they run; but the internal RAM the state
 * writes back has this file's variables as they were then (where the cache
 * is filled, the pending link, the block at 0038h) and the L0 cache with
 * code offsets of that time. Those are put back as they are now, the L0
 * cache emptied. Before patch 320 everything was translated again (GG
 * Aleste 3: its .dyn's 1800 blocks, translated at the start, lost at the
 * first state brought back). The cache is emptied all the same if the
 * state has another bank in slot 0, where blocks are reached without the
 * bank's check (ggswan, smsswan: gg_platform_bank), or, sgswan and cvswan,
 * another bank anywhere.
 */
void drc_keep_get(drc_keep_t *k) {
    k->top = cache_top;
    k->bank = cache_bank;
    k->victim = victim;
    k->blocks = drc_stat_blocks;
    k->flushes = drc_stat_flushes;
    for (uint8_t i = 0; i < 4; i++) k->keys[i] = drc_st.keys[i];
#ifdef GGSWAN_COLECO
    k->hle = env.cv_hle;
#endif
}
void drc_keep_put(const drc_keep_t *k) {
    cache_top = k->top;
    cache_bank = k->bank;
    victim = k->victim;
    drc_stat_blocks = k->blocks;
    drc_stat_flushes = k->flushes;
    pending_link = 0;
    fast38_seg = 0;
    drc_st.link = 0;
    l0_clear();
#if defined(GGSWAN_SG1000) || defined(GGSWAN_COLECO)
    for (uint8_t i = 0; i < 4; i++)
        if (drc_st.keys[i] != k->keys[i]) drc_flush_request = 1;
#ifdef GGSWAN_COLECO
    // (the blocks made with the BIOS's native routines on or off, and
    // the state's setting is the other)
    if (env.cv_hle != k->hle)
        drc_flush_request = 1;
#endif
#else
    if (drc_st.keys[1] != k->keys[1]) drc_flush_request = 1;
#endif
}

void drc_rt_set_no_links(uint8_t on) {
    drc_no_links = on;
    drc_rt_init(code_bank);   // (DYN without links)
}

static inline uint8_t bank_key(uint16_t pc) {
#ifdef GGSWAN_MSX
    return (pc >= 0xE000 && pc < 0xFFC0) ? RAM_KEY : drc_st.msx_keys[pc >> 13];
#elif defined(GGSWAN_SF7000)
    (void) pc;
    return 0;   // (one memory)
#elif defined(GGSWAN_COLECO)
    return pc >= 0xC000 ? drc_st.keys[0] : 0;
#else
    return drc_st.keys[1 + (pc >> 14)];
#endif
}

static inline uint16_t hash(uint16_t pc, uint8_t bank) {
    return (pc ^ (pc >> 9) ^ ((uint16_t) bank << 5)) & (HASH_SIZE - 1);
}

// (drc_env_t known_start: the translator asks while it decodes a long
// block, the same table lookup as drc_z80_run)
static uint8_t known_start(uint16_t pc) {
    uint8_t bank = bank_key(pc);
#if defined(GGSWAN_MSX) && defined(MSX_KNOWN_L0)
    if (msx_known_l0((const uint16_t*) IRAM(L0_ENTRY(pc)), pc, bank))
        return 1;
#endif
    uint16_t h = hash(pc, bank) & ~3;
    const uint16_t __far *tw = MK_FP(DRC_TABLE_SEG, 0);
    const uint8_t __far *tb = (const uint8_t __far*) tw;
    for (uint8_t i = 0; i < 4; i++, h++) {
        uint16_t off = tw[(T_OFF / 2) + h];
        if (off && off != DRC_NOT_TRANSLATED && tw[(T_PC / 2) + h] == pc && tb[T_BANK + h] == bank)
            return 1;
    }
    return 0;
}

#ifdef GGSWAN_COLECO
static uint8_t cv_writer_looked;
static uint16_t cv_writer_find(void);
#endif
static uint16_t translate(uint16_t pc, uint8_t bank, uint16_t h) {
    prof_phase = PROF_TRANSLATE;
    drc_last_tr_pc = pc;
    if (cache_top > 0xFFF0 - BUF_SIZE) {
        // this bank is full: the next one, or start again
        if (++cache_bank < DRC_CACHE_BANKS)
            cache_top = CACHE_START;
        else
            flush();
    }
    drc_result_t r;
    uint8_t *buf = (uint8_t*) IRAM(BUF_ADDR);
#ifdef GGSWAN_COLECO
    // (once, with the BIOS in its place: before the first block is made)
    if (!cv_writer_looked) {
        cv_writer_looked = 1;
        env.cv_writer = drc_cv_bios_own ? 0 : cv_writer_find();
    }
#endif
#ifdef GGSWAN_MSX
#ifdef MSX_HLE_EXPERIMENTAL
    env.msx_hle = (drc_msx_hle && !drc_msx_bios_own && bank == 0) ? 1 : 0;
#else
    env.msx_hle = 0;
#endif
    {
        uint8_t n = msx.rom_banks8;
        uint8_t lin = n >= 2 && !(n & (n - 1u)) && n <= MSX_LIN_BANKS * 8;
        env.msx_map_lin = !lin ? 0
            : msx.mapper == MSX_MAP_KONAMI_SCC ? MSX_LIN_SCC
            : msx.mapper == MSX_MAP_KONAMI ? MSX_LIN_KONAMI
            : msx.mapper == MSX_MAP_ASCII8 ? MSX_LIN_ASCII8
            : msx.mapper == MSX_MAP_ASCII16 ? MSX_LIN_ASCII16 : 0;
        env.msx_bank_mask = (uint8_t) (n - 1u);
        env.msx_bank_base = n > 8 ? MSX_LIN_SEG : 0x3000u;
        // (a key with MSX_LOW_KEY: a block for SP in low RAM)
        env.msx_low = (bank & MSX_LOW_KEY) && bank < 0xFD;
        // (and one with MSX_ANY_KEY: a block for SP anywhere, patch 595)
        env.any_on = MSX_ANY_ON();
        env.sp_any = env.any_on && (bank & MSX_ANY_KEY) && bank < 0xFD;
    }
#endif
    if (!drc_translate(&env, pc, buf, cache_top, BUF_SIZE, &r)) {
        // remember that this one is left to the interpreter
        table_put(h, pc, DRC_NOT_TRANSLATED, bank, 0xFF);
        return DRC_NOT_TRANSLATED;
    }
    code_write(cache_top, buf, r.length);
    uint16_t off = (uint16_t) (cache_top + r.entry);   // (4: see drc.c sp_fast)
    cache_top = (cache_top + r.length + 1) & ~1;
    table_put(h, pc, off, bank, cache_bank);
#ifdef GGSWAN_HOST
    {
        const uint16_t __far *tw = MK_FP(DRC_TABLE_SEG, 0);
        if (tw[(T_OFF / 2) + h] != off || tw[(T_PC / 2) + h] != pc)
            host_trace(0xBAD0, h >> 8, off);
    }
#endif
    drc_stat_blocks++;
#ifdef GGSWAN_HOST
    host_translated(pc, r.length, r.z80_instr);
    if (getenv("GGSWAN_TRLOG")) printf("TRBLK %u %u %u %u\n", (unsigned) ((DRC_CODE_SEG + cache_bank * 0x1000u) * 16u + off), (unsigned) r.z80_instr, (unsigned) r.length, (unsigned) gg.frame);
#endif
    return off;
}

#ifndef GGSWAN_SF7000
/*
 * .dyn (main.c): the blocks a game has had translated, by their start and
 * bank, kept in a file next to the ROM and translated again when it
 * starts: the first time the game gets to a place (a level's start), it
 * does not stop for them (Donkey Kong: about 1/3 s at 5-10 times a frame's
 * cycles). The translation is the same as when the game gets there.
 *
 * drc_dyn_pre: the block at pc translated now, when its bank is the one
 * mapped (bank: its key; ggswan, smsswan: or it can be mapped for the
 * time, slots 1 and 2), it is not code in RAM, not there already, its
 * set of the table has room (none put out) and the cache's last bank is
 * not reached (left to the game). 1: there now.
 */
uint8_t drc_dyn_pre(uint16_t pc, uint8_t bank) {
    if (drc_flush_request) {
        drc_flush_request = 0;
        flush();
    }
#ifdef GGSWAN_COLECO
    if (pc >= 0x2000 && pc < 0x8000)
        return 0;
#else
    if (pc >= 0xC000 || (pc >= 0x8000 && (drc_st.keys[0] & 0x08)))
        return 0;
#endif
#ifdef GGSWAN_MSX
    // (msxswan: with 3 code banks of 4 filled at the start, Salamander's
    // play flushed the cache sooner than without its .dyn: 2 of them, of
    // the 5 there are since patch 337)
    if (cache_bank >= 2)
#else
    if (cache_bank >= DRC_CACHE_BANKS - 1)
#endif
        return 0;
    uint8_t slot = (uint8_t) (pc >> 14), moved = 0, r;
    if (bank_key(pc) != bank) {
#if defined(GGSWAN_MSX)
        // (msxswan: the .dyn is read while C-BIOS starts, every page on
        // its slot: a cartridge block translated with its bank on its
        // page for the time, msx_dyn_map, up to 128 KiB)
        if (pc >= 0xC000 || !bank || bank >= 0xFD || (bank & MSX_LOW_KEY)
            || (MSX_ANY_ON() && (bank & MSX_ANY_KEY))
            || !msx_dyn_map((uint8_t) (pc >> 13), (uint8_t) (bank - 1), 1))
            return 0;
        moved = 1;
#elif defined(GGSWAN_COLECO) || defined(GGSWAN_SG1000)
        return 0;
#else
        // Game Gear / Master System: a block of a bank not mapped now, in
        // slot 1 or 2, translated with its bank mapped there for the time
        // (slot 0: a change empties the cache, main.c gg_platform_bank)
        if (slot == 0 || bank >= gg.rom_banks)
            return 0;
        gg_slot[slot] = gg_platform_bank(slot, bank);
        moved = 1;
#endif
    }
    const uint16_t __far *tw = MK_FP(DRC_TABLE_SEG, 0);
    const uint8_t __far *tb = (const uint8_t __far*) tw;
    uint16_t h0 = hash(pc, bank) & ~3, h;
    for (h = h0; h < h0 + 4; h++)
        if (tw[(T_OFF / 2) + h] && tw[(T_PC / 2) + h] == pc && tb[T_BANK + h] == bank)
            break;
    if (h < h0 + 4) {
        r = 1;
    } else {
        for (h = h0; h < h0 + 4 && tw[(T_OFF / 2) + h]; h++) {}
        r = h < h0 + 4 && translate(pc, bank, h) != DRC_NOT_TRANSLATED;
    }
#if defined(GGSWAN_MSX)
    (void) slot;
    if (moved)
        msx_dyn_map((uint8_t) (pc >> 13), 0, 0);
#elif !defined(GGSWAN_COLECO) && !defined(GGSWAN_SG1000)
    if (moved) {
        // the game's bank back (as gg.c map_slot)
        uint16_t b = gg.mapper[1 + slot];
        if (gg.rom_banks)
            b %= gg.rom_banks;
        gg_slot[slot] = gg_platform_bank(slot, b);
    }
#else
    (void) slot; (void) moved;
#endif
    return r;
}

#if DRC_CHECK_BANK
/*
 * (patch 556) The .dyn's blocks that wait: with OPTIONS > DYN IN PLAY the
 * plugin translates the first of them at the start and the others one at a
 * time in play, in the frames that have time to spare (main.c). They wait
 * here, 3 bytes each as in the file, in the PSRAM bank of the self-check's
 * copy (CHECK_SEG, read through the linear area): free while the check is
 * off, and with the check on nothing waits (drc_dynq_step). msxswan has no
 * such bank and reads its .dyn while C-BIOS starts: all at the start.
 */
#define DYNQ_SEG (DRC_TABLE_SEG + 0x1000)
#define DYNQ_MAX 21000
// (patch 566) After the list in its bank, a bit for each entry of the
// blocks' table: set by the first step of the list that sees the entry's
// block translated - by itself, or by the game before the list got to it.
// drc_dynq_there counts them, so a block that is twice in the list (in the
// game's file and in /NILESWAN/DYN's) counts once, and main.c can tell
// "every block translated since the start was one of the .dyn's" (nothing
// to add to the file) from the two counts alone. A bit left set by a block
// that the table has since put out only makes the count short: the file is
// then read as before. Never cleared in play (a flush leaves them: what is
// translated again after it is counted by nobody). When the file is
// written with the list not yet at its end, every block there is becomes
// one of the file's: drc_dynq_saved sets the bits of them all, so that the
// steps still to come count only what is translated after it.
#define DYNQ_BITS 0xFC00u
_Static_assert((uint32_t) DYNQ_MAX * 3 <= DYNQ_BITS && HASH_SIZE / 8 <= 0x10000ul - DYNQ_BITS,
               ".dyn: the list and its bits in one bank");
uint16_t drc_dynq_n, drc_dynq_i;
uint16_t drc_dynq_sp;   // (sgswan, cvswan: the SP its blocks are translated for, drc_sp_hint)
uint16_t drc_dynq_there;
void drc_dynq_reset(void) {
    drc_dynq_n = drc_dynq_i = drc_dynq_sp = 0;
    if (!drc_check)   // (the bank is the check's copy with it on: nothing waits)
        psram_write(DRC_CODE_BANKS + 1, DYNQ_BITS, NULL, HASH_SIZE / 8);
}
void drc_dynq_saved(void) {
    if (drc_check || drc_dynq_i >= drc_dynq_n)
        return;
    const uint16_t __far *tw = MK_FP(DRC_TABLE_SEG, 0);
    uint8_t b[32];
    for (uint16_t h = 0; h < HASH_SIZE; h += 256) {
        memset(b, 0, sizeof(b));
        for (uint16_t k = 0; k < 256; k++)
            if (tw[(T_OFF / 2) + h + k])
                b[k >> 3] |= (uint8_t) (1 << (k & 7));
        psram_write(DRC_CODE_BANKS + 1, DYNQ_BITS + (h >> 3), b, sizeof(b));
    }
}
void drc_dynq_add(const uint8_t *b, uint16_t k) {
    if (k > DYNQ_MAX - drc_dynq_n)
        k = DYNQ_MAX - drc_dynq_n;
    if (!k) return;
    psram_write(DRC_CODE_BANKS + 1, drc_dynq_n * 3, b, k * 3);
    drc_dynq_n += k;
}
// the next of them translated (if the cache has none for it yet); 1: more wait
uint8_t drc_dynq_step(void) {
    if (drc_dynq_i >= drc_dynq_n) return 0;
    // (the check's copy would be written over them; and what a .dyn may
    // fill of the cache, as drc_dyn_pre: nothing more to do past it)
    if (drc_check || cache_bank >= DRC_CACHE_BANKS - 1) {
        drc_dynq_i = drc_dynq_n;
        return 0;
    }
    const uint8_t __far *r = MK_FP(DYNQ_SEG, drc_dynq_i * 3);
    uint16_t pc = (uint16_t) (r[0] | (r[1] << 8));
    uint8_t bank = r[2];
    drc_dynq_i++;
#if defined(GGSWAN_COLECO) || defined(GGSWAN_SG1000)
    drc_sp_hint = drc_dynq_sp;
#endif
    if (drc_dyn_pre(pc, bank)) {
        // (patch 566: there now - its entry's bit, counted when it was 0)
        const uint16_t __far *tw = MK_FP(DRC_TABLE_SEG, 0);
        const uint8_t __far *tb = (const uint8_t __far*) tw;
        uint16_t h0 = hash(pc, bank) & ~3, h;
        for (h = h0; h < h0 + 4; h++)
            if (tw[(T_OFF / 2) + h] && tw[(T_PC / 2) + h] == pc && tb[T_BANK + h] == bank)
                break;
        if (h < h0 + 4 && tw[(T_OFF / 2) + h] != DRC_NOT_TRANSLATED) {
            uint8_t v = *(const uint8_t __far*) MK_FP(DYNQ_SEG, DYNQ_BITS + (h >> 3));
            uint8_t m = (uint8_t) (1 << (h & 7));
            if (!(v & m)) {
                v |= m;
                psram_write(DRC_CODE_BANKS + 1, DYNQ_BITS + (h >> 3), &v, 1);
                drc_dynq_there++;
            }
        }
    }
#if defined(GGSWAN_COLECO) || defined(GGSWAN_SG1000)
    drc_sp_hint = 0;
#endif
    return drc_dynq_i < drc_dynq_n;
}
#endif

/*
 * The blocks translated that a game's .dyn does not have yet, for main.c
 * dyn_save. drc_dyn_begin: a bit for each table entry in the translation
 * buffer's IRAM (no translation while a file is written), all 0;
 * drc_dyn_mark sets those of the blocks the files have; drc_dyn_sort then
 * puts the others in the order they were translated (code bank, offset
 * in it: the cache is filled in order), so that at the next start they
 * are translated in the same order: a long block stops where one already
 * translated starts (drc.c known_start), and in another order some would
 * end elsewhere. Their table entries after the bits, counted by the KiB
 * of code they are in (the counts at the buffer's end) and sorted inside
 * it. How many: 0, nothing to write; dyn_sorted = 0 if they do not fit
 * (drc_dyn_list then goes in the table's order).
 * (Patch 596: until then every block was sorted first and the files'
 * marked after, at each exit that had a block translated. In the
 * simulator L'Abbaye des Morts, some 400 blocks made again since a state
 * was brought back and all of them in its file, took 0.77 s to find
 * none new; 0.16 s this way.)
 */
#define DYN_BUCKETS (DRC_CODE_BANKS * 64)
#define DYN_HEAD (HASH_SIZE / 8)   // (a bit a table entry)
#define DYN_MAX ((BUF_SIZE - DYN_HEAD - DYN_BUCKETS * 2) / 2)
_Static_assert(DYN_HEAD + DYN_BUCKETS * 2 + 1024 <= BUF_SIZE && !(DYN_HEAD & 1), ".dyn: the buffer");
static uint16_t dyn_sorted;
static uint8_t dyn_entry(const uint16_t __far *tw, uint16_t h) {
    uint16_t off = tw[(T_OFF / 2) + h];
    uint8_t bank = ((const uint8_t __far*) tw)[T_BANK + h];
#ifdef GGSWAN_MSX
    // (nor the blocks for SP in low RAM: made again when SP gets there;
    // nor those for SP anywhere)
    if ((bank & (MSX_LOW_KEY | MSX_ANY_KEY)) && bank < 0xFD
            && ((bank & MSX_LOW_KEY) || MSX_ANY_ON()))
        return 0;
#endif
    return off && off != DRC_NOT_TRANSLATED && bank != RAM_KEY;
}
static uint32_t dyn_key(const uint16_t __far *tw, uint16_t h) {
    return ((uint32_t) ((const uint8_t __far*) tw)[T_CODE + h] << 16) | tw[(T_OFF / 2) + h];
}
void drc_dyn_begin(void) {
    dyn_sorted = 0;
    memset((uint8_t*) IRAM(BUF_ADDR), 0, DYN_HEAD);
}
uint16_t drc_dyn_sort(void) {
    const uint16_t __far *tw = MK_FP(DRC_TABLE_SEG, 0);
    const uint8_t __far *tb = (const uint8_t __far*) tw;
    const uint8_t *bits = (const uint8_t*) IRAM(BUF_ADDR);
    uint16_t *ix = (uint16_t*) IRAM(BUF_ADDR + DYN_HEAD);
    uint16_t *cnt = (uint16_t*) IRAM(BUF_ADDR + BUF_SIZE - DYN_BUCKETS * 2);
    uint16_t n = 0, h, i;
    dyn_sorted = 0;
    memset(cnt, 0, DYN_BUCKETS * 2);
    // (most entries are empty: the offset first, one read for those)
    for (h = 0; h < HASH_SIZE; h++) {
        uint16_t off = tw[(T_OFF / 2) + h];
        if (off && !((bits[h >> 3] >> (h & 7)) & 1) && dyn_entry(tw, h)) {
            n++;
            cnt[tb[T_CODE + h] * 64 + (off >> 10)]++;
        }
    }
    if (!n || n > DYN_MAX)
        return n;
    for (i = 0, h = 0; i < DYN_BUCKETS; i++) {   // (counts -> first place)
        uint16_t c = cnt[i];
        cnt[i] = h;
        h += c;
    }
    for (h = 0; h < HASH_SIZE; h++) {
        uint16_t off = tw[(T_OFF / 2) + h];
        if (off && !((bits[h >> 3] >> (h & 7)) & 1) && dyn_entry(tw, h))
            ix[cnt[tb[T_CODE + h] * 64 + (off >> 10)]++] = h;
    }
    for (i = 1; i < n; i++) {   // (only inside a KiB: a few each)
        uint16_t e = ix[i], j = i;
        uint32_t k = dyn_key(tw, e);
        while (j && dyn_key(tw, ix[j - 1]) > k) {
            ix[j] = ix[j - 1];
            j--;
        }
        ix[j] = e;
    }
    dyn_sorted = n;
    return n;
}
// drc_dyn_mark: the block at pc of bank is in the file already
void drc_dyn_mark(uint16_t pc, uint8_t bank) {
    const uint16_t __far *tw = MK_FP(DRC_TABLE_SEG, 0);
    const uint8_t __far *tb = (const uint8_t __far*) tw;
    uint8_t *bits = (uint8_t*) IRAM(BUF_ADDR);
    uint16_t h0 = hash(pc, bank) & ~3;
    for (uint16_t h = h0; h < h0 + 4; h++)
        if (tw[(T_PC / 2) + h] == pc && tb[T_BANK + h] == bank && dyn_entry(tw, h))
            bits[h >> 3] |= (uint8_t) (1 << (h & 7));
}

// drc_dyn_list: the translated blocks from *pos on (drc_dyn_sort's order,
// else the table's) that are not marked, 3 bytes each (start low, high,
// bank) into out, up to max; how many
uint16_t drc_dyn_list(uint16_t *pos, uint8_t *out, uint16_t max) {
    const uint16_t __far *tw = MK_FP(DRC_TABLE_SEG, 0);
    const uint8_t __far *tb = (const uint8_t __far*) tw;
    const uint8_t *bits = (const uint8_t*) IRAM(BUF_ADDR);
    const uint16_t *ix = (const uint16_t*) IRAM(BUF_ADDR) + DYN_HEAD / 2;
    uint16_t n = 0, h = *pos;
    for (; (dyn_sorted ? h < dyn_sorted : h < HASH_SIZE) && n < max; h++) {
        uint16_t e = dyn_sorted ? ix[h] : h;
        if (!dyn_entry(tw, e) || (bits[e >> 3] & (1 << (e & 7))))
            continue;
        uint16_t pc = tw[(T_PC / 2) + e];
        *out++ = (uint8_t) pc;
        *out++ = (uint8_t) (pc >> 8);
        *out++ = tb[T_BANK + e];
        n++;
    }
    *pos = h;
    return n;
}
#ifdef GGSWAN_HOST
// (host/z80dyn.py: how far the code cache is filled, the bank in the high
// word and the place in it; and what one bank holds)
uint32_t drc_rt_cache_pos(void) { return ((uint32_t) cache_bank << 16) | cache_top; }
uint32_t drc_rt_cache_room(void) { return ((uint32_t) DRC_CACHE_BANKS << 16) | (uint16_t) (0xFFF0 - BUF_SIZE - CACHE_START); }
#endif
#endif

#ifdef GGSWAN_MSX
static inline void msx_drc_sync_out(void) {
    msx.ppi_c = drc_st.msx_ppi_c;
    msx.psg_idx = drc_st.msx_psg_idx & 0x0F;
}
static inline uint8_t msx_joy1_byte(void) {
    uint8_t v = 0xFF;
    if (gg.keys & GG_KEY_UP)    v &= ~0x01;
    if (gg.keys & GG_KEY_DOWN)  v &= ~0x02;
    if (gg.keys & GG_KEY_LEFT)  v &= ~0x04;
    if (gg.keys & GG_KEY_RIGHT) v &= ~0x08;
    if (gg.keys & GG_KEY_1)     v &= ~0x10;
    if (gg.keys & GG_KEY_2)     v &= ~0x20;
    return v;
}
static inline void msx_drc_sync_in(void) {
    drc_st.msx_ppi_a = msx.ppi_a;
    drc_st.msx_ppi_c = msx.ppi_c;
    drc_st.msx_psg_idx = msx.psg_idx;
    memcpy(drc_st.msx_key_row, msx.key_row, MSX_KEY_ROWS);
    memcpy(drc_st.msx_psg_reg, msx.psg_reg, 14);
    drc_st.msx_joy_in = msx_joy1_byte();
    drc_st.msx_psg_r15 = msx.psg_reg[15];
}
static inline void msx_drc_sync_helper_in(uint16_t psg_before) {
    drc_st.msx_ppi_a = msx.ppi_a;
    drc_st.msx_ppi_c = msx.ppi_c;
    drc_st.msx_psg_idx = msx.psg_idx;
    if (drc_st.op == DRC_H_OUT && (uint8_t) drc_st.arg == 0xA1) {
        uint8_t r = msx.psg_idx & 0x0F;
        if (r < 14)
            drc_st.msx_psg_reg[r] = msx.psg_reg[r];
        else if (r == 15)
            drc_st.msx_psg_r15 = msx.psg_reg[15];
    } else if (psg_before != msx_psg_revision || drc_st.op == DRC_H_MSX_HLE) {
        /* OUTI_RUN/OUTD_RUN can write A1 repeatedly, too. Never leave a
         * stale PSG mirror just because the operation is not DRC_H_STEP. */
        memcpy(drc_st.msx_psg_reg, msx.psg_reg, 14);
        drc_st.msx_psg_r15 = msx.psg_reg[15];
    }
}
#endif

#if defined(GGSWAN_MSX) && defined(MSX_RAM_COPY_SLICE)
#include "msx_ram_slice.inc"
#endif
#if defined(GGSWAN_MSX) && (defined(MSX_COUNT_LOOP_SLICE) || defined(MSX_RAM_SCAN_SLICE))
#include "msx_loop_slice.inc"
#endif
// one instruction (or an interrupt) with the interpreter
#ifdef GGSWAN_MSX
/*
 * C-BIOS's RAM test (drc_msx_ramtest_at: 0A2Ah in 0.32, 0A2Fh in 0.33; not
 * with the user's own BIOS), the pages that pass it
 * at once. It runs before the RAM is found (the stack is not in it): on
 * the interpreter, a turn at a time, 5376 of its turns cost about 13
 * seconds on the WonderSwan at the start. Its loop:
 *   0A2A ld a,0Fh / ld (hl),a / cp (hl) / jr nz,0A38h
 *   0A30 cpl / ld (hl),a / cp (hl) / jr nz,0A38h / dec h / jr 0A2Ah
 * The same reads and writes as the interpreter's, in its order; a page
 * that does not pass is left where its first or second cp (hl) is next
 * (flags dead there: cp sets them all), the interpreter does the rest.
 * 69 cycles and 10 instructions (R) a page; always some cycles left.
 */
static const uint8_t __far msx_ramtest_code[14] = {
    0x3E, 0x0F, 0x77, 0xBE, 0x20, 0x08, 0x2F, 0x77, 0xBE, 0x20, 0x03, 0x25, 0x18, 0xF2
};
static uint8_t msx_ramtest(void) {
    if (z80.pc != drc_msx_ramtest_at || !drc_msx_ramtest_at || drc_msx_bios_own || drc_check || z80.iff1 || z80.ei_pending
            || z80.halted || z80_break || (msx.ppi_a & 3) || z80.cycles <= 69 * 2)
        return 0;
    for (uint8_t i = 0; i < 14; i++)
        if (z80_read((uint16_t) (drc_msx_ramtest_at + i)) != msx_ramtest_code[i])
            return 0;
    uint16_t m1 = 0;
    for (;;) {
        uint16_t hl = (uint16_t) ((z80.h << 8) | z80.l);
        if (z80.cycles <= 69 + 1)
            break;
        z80_write(hl, 0x0F);
        if (z80_read(hl) != 0x0F) {
            z80.a = 0x0F;
            z80.pc = (uint16_t) (drc_msx_ramtest_at + 3);
            z80.cycles -= 7 + 7;
            m1 += 2;
            break;
        }
        z80_write(hl, 0xF0);
        if (z80_read(hl) != 0xF0) {
            z80.a = 0xF0;
            z80.f = 0x72;   // (cp equal, then cpl)
            z80.pc = (uint16_t) (drc_msx_ramtest_at + 8);
            z80.cycles -= 7 + 7 + 7 + 7 + 4 + 7;
            m1 += 6;
            break;
        }
        uint8_t h = (uint8_t) (z80.h - 1);
        z80.h = h;
        z80.a = 0xF0;
        z80.f = (uint8_t) (0x02 | (h & 0xA8) | (h ? 0 : 0x40) | ((h & 0x0F) == 0x0F ? 0x10 : 0)
                           | (h == 0x7F ? 0x04 : 0));
        z80.cycles -= 69;
        m1 += 10;
    }
    z80.r = (uint8_t) ((z80.r & 0x80) | ((z80.r + m1) & 0x7F));
    return 1;
}
#endif

#ifdef GGSWAN_COLECO
// the controllers' mode: drc_st.cv_ctrl while translated code runs (its
// OUT 80h, C0h), gg.cv_ctrl_mode for C (z80_in, z80_out, the interpreter)
static inline void cv_drc_sync_out(void) {
    gg.cv_ctrl_mode = drc_st.cv_ctrl;
}
static inline void cv_drc_sync_in(void) {
    drc_st.cv_ctrl = gg.cv_ctrl_mode ? 1 : 0;
    drc_st.cv_ctrl_hi = 0;
}
// (at a run's start: the keys change between frames)
static void cv_drc_inputs(void) {
    uint8_t m = gg.cv_ctrl_mode;
    gg.cv_ctrl_mode = 0;
    drc_st.cv_in[0] = z80_in(0xFC);
    gg.cv_ctrl_mode = 1;
    drc_st.cv_in[1] = z80_in(0xFC);
    gg.cv_ctrl_mode = m;
    cv_drc_sync_in();
}
#endif

#ifdef GGSWAN_ZX
/*
 * zxswan: LDIR / LDDR at pc (or LDI / LDD: one turn), its turns here as
 * z80.c does them (z80_write's
 * work for each byte, inline: the ROM left alone, the picture's cells marked, written
 * code seen) without a step's fetch and decode each turn: as many as the
 * cycles left allow, or up to a write over translated code (a flush).
 * Back to the Skool scrolls its picture with LDIRs of 31 bytes, some 2400
 * turns a frame, each an interpreted step; Batman its picture with runs
 * of 128 LDIs, an interpreted step of each. 0: not one of them.
 */
static uint8_t zx_block_copy(uint16_t pc, uint8_t count) {
    if (zx_mem[pc] != 0xED)
        return 0;
    uint8_t op = zx_mem[(uint16_t) (pc + 1)];
    if ((op & 0xE7) != 0xA0)
        return 0;   // (LDI A0h, LDD A8h, LDIR B0h, LDDR B8h)
    int16_t step = op & 8 ? -1 : 1;
    uint16_t hl = (uint16_t) (z80.h << 8 | z80.l), de = (uint16_t) (z80.d << 8 | z80.e);
    uint16_t bc = (uint16_t) (z80.b << 8 | z80.c);
    // the turns, worked out first: LDI/LDD count of them; LDIR/LDDR BC's
    // (0: 65536), or as many as begin while cycles are left (at least one)
    uint32_t turns;
    uint8_t done = 1;
    if (!(op & 0x10)) {
        turns = count;
    } else {
        turns = bc ? bc : 0x10000ul;
        int32_t c = z80.cycles;
        uint32_t fit = c > 0 ? (uint32_t) ((c + 20) / 21) : 1;
        if (fit < turns) {
            turns = fit;
            done = 0;
        }
    }
    uint32_t n = 0;
    uint8_t v = 0, scr = 0;
    const uint8_t *cmap = sf_cmap_ptr;
    uint8_t *dirty = (uint8_t*) ZX_DIRTY_ADDR;
    uint8_t __far *mem = zx_mem;
    while (n < turns) {
        // (z80_write, inline: the ROM's bytes not written, the picture's
        // cells marked as zx_video.inc does, code there seen: then the
        // copy stops after that byte, for the flush)
        v = mem[hl];
        n++;
        // (a byte it has already: nothing to do - the picture's cell left
        // as it is, patch 548; no write over code, patch 565)
        if (de >= 0x4000 && mem[de] != v) {
            mem[de] = v;
            if (de < 0x5B00) {
                dirty[de >= 0x5800 ? de - 0x5800 : (((de & 0x1800) >> 3) | (de & 0xFF))] = 1;
                scr = 1;
            }
            if (cmap[de >> SF_CMAP_SHIFT] == 1) {
                gg_platform_code_write(de);
                if (drc_flush_request && (op & 0x10) && n < turns) {
                    hl += step; de += step;
                    done = 0;
                    break;
                }
            }
        }
        hl += step; de += step;
    }
    if (scr)
        *(volatile uint8_t*) ZX_ANY_ADDR = 1;
    bc = (uint16_t) (bc - n);
    if (!(op & 0x10)) {
        z80.cycles -= (int32_t) (16 * n);
        z80.pc = (uint16_t) (pc + 2 * n);
    } else if (done) {
        z80.cycles -= (int32_t) (21 * (n - 1) + 16);
        z80.pc = (uint16_t) (pc + 2);
    } else {
        z80.cycles -= (int32_t) (21 * n);
    }
    z80.h = (uint8_t) (hl >> 8); z80.l = (uint8_t) hl;
    z80.d = (uint8_t) (de >> 8); z80.e = (uint8_t) de;
    z80.b = (uint8_t) (bc >> 8); z80.c = (uint8_t) bc;
    uint8_t s = (uint8_t) (v + z80.a);
    z80.f = (uint8_t) ((z80.f & (Z80_FLAG_S | Z80_FLAG_Z | Z80_FLAG_C)) | (bc ? Z80_FLAG_V : 0)
                       | (s & Z80_FLAG_3) | ((s & 0x02) << 4));
    z80.r = (uint8_t) ((z80.r & 0x80) | ((z80.r + 2 * n) & 0x7F));
    return 1;
}
#endif

static void interp_one(void) {
    prof_phase = PROF_INTERP;
#ifdef GGSWAN_COLECO
    cv_drc_sync_out();
#endif
#ifdef GGSWAN_MSX
    msx_drc_sync_out();
    uint16_t psg_before = msx_psg_revision;
#ifdef MSX_RAM_SCAN_SLICE
    if (!drc_no_fast && !drc_check && !drc_flush_request && !drc_msx_hle && msx_ram_scan_slice()) {
        prof_phase = PROF_DISPATCH;
        drc_stat_interp++;
        return;
    }
#endif
#ifdef MSX_RAM_COPY_SLICE
    if (!drc_no_fast && !drc_check && !drc_flush_request && msx_ram_slice()) {
        prof_phase = PROF_DISPATCH;
        drc_stat_interp++; /* one runtime dispatch, not individual Z80 turns */
        return; /* no I/O or slot changes; mirrors already synchronized */
    }
#endif
#endif
#ifdef GGSWAN_MSX
    if (!msx_ramtest())
#endif
    z80_step();
#ifdef GGSWAN_COLECO
    cv_drc_sync_in();
#endif
#ifdef GGSWAN_MSX
    /* Input is sampled once per run; a Z80 instruction cannot modify it.
     * Scalar latches must still be copied after every interpreted step. */
    drc_st.msx_ppi_a = msx.ppi_a;
    drc_st.msx_ppi_c = msx.ppi_c;
    drc_st.msx_psg_idx = msx.psg_idx;
    if (psg_before != msx_psg_revision) {
        memcpy(drc_st.msx_psg_reg, msx.psg_reg, 14);
        drc_st.msx_psg_r15 = msx.psg_reg[15];
    }
#endif
#ifdef GGSWAN_COLECO
    if (env.cv_megacart && drc_st.keys[0] != (uint8_t) (gg.cv_bank + 1)) {
        drc_st.keys[0] = (uint8_t) (gg.cv_bank + 1);
#ifdef GGSWAN_HOST
        uint16_t *st = (uint16_t*) IRAM(0x8800);
        uint16_t seg = (uint16_t) (0x2400u + ((uint16_t) (gg.cv_bank & 3) << 10));
        for (uint8_t p = 48; p < 64; p++)
            st[p] = seg;
#endif
    }
#endif
    prof_phase = PROF_DISPATCH;
    drc_stat_interp++;
}

// While a block runs, z80.cycles still holds the cycles left when it
// started; the block counts down drc_st.cycles from block_start.
static int16_t block_start;
static uint8_t in_block;

static int16_t remap_saved;   // cycles left when the mapping changed
static uint8_t remapped;
/*
 * After a mapping change, or when the timing is to be planned again
 * (z80_break), the block counts down from DRC_REMAP_CYC, below 0, so that
 * its next exit is not linked and comes back to C. It was -30000 up to
 * patch 532: what the block took before that exit had only to pass 2,768
 * cycles (the OUTI routine takes 16 a byte at once, 4,096 for 256) and the
 * 16-bit count was positive again - the exits stayed linked for another
 * 32,767 cycles, with no line or frame event in them. OutRun's frame
 * interrupt writes the VDP's register 10 early: in the frame looked at
 * (157 with drcsys.py's keys) the game ran 35,535 cycles on from that
 * write, 20,000 past the frame's end, its wait for the V counter reading
 * FFh 388 times. -8192 leaves the block 24,576 cycles (and 8,192 to
 * whatever gives cycles back to the count in between).
 */
#define DRC_REMAP_CYC (-8192)
int32_t drc_cycles_left(void) {
    if (!in_block)
        return z80.cycles;
    // after a mapping change the block counts down from DRC_REMAP_CYC (to
    // stop at its end): the real count is remap_saved, less what ran since;
    // in 32 bits (block_start - cycles passes the 16-bit int: Sonic's
    // scroll write after its register 1 write gave line 106, not 193)
    int16_t c = remapped ? (int16_t) (remap_saved + (drc_st.cycles - DRC_REMAP_CYC)) : drc_st.cycles;
    return z80.cycles - ((int32_t) block_start - c);
}

#ifdef GGSWAN_SF7000
// sfswan: port A of the SF-7000's 8255 for translated code (drc.c, IN
// A,(E4h)): its value in drc_st.keys_in[1] while keys_in[0] says that
// the cycles the block has left can not change it. Worked out when a
// block is entered, and again after a helper that touched the 8255 or
// the controller (ports E0h-E7h) or ran instructions.
static void sf_port_a_plan(int16_t cycles) {
#ifdef GGSWAN_ZX
    (void) cycles;   // (zxswan: no 8255; IN A,(E4h) is the ULA's)
    return;
#endif
    uint8_t v = 0;
    // (a block ends at an exit: some more than what it was given)
    drc_st.keys_in[0] = sf_port_a_steady((uint32_t) (cycles > 0 ? cycles : 0) + 2000, &v);
    drc_st.keys_in[1] = v;
}
#endif

// The helper routine's C side: the registers are in z80
static void drc_helper_op(void);
#ifdef GGSWAN_SF7000
// (sfswan: code was written over, or the IPL came or went: the block
// running goes back to the runtime at its end, as after a mapper write)
#define SF_FLUSH drc_flush_request
#else
#define SF_FLUSH 0
#endif
uint8_t drc_flush_request;
#ifdef GGSWAN_COLECO
// cvswan: BIOS entries done natively (drc.h cv_hle_entry, cv_hle.inc)
#ifndef CV_HLE_DEFAULT
#define CV_HLE_DEFAULT 1
#endif
uint8_t drc_cv_hle = CV_HLE_DEFAULT;
// 1: the console's own BIOS (COLECO.ROM): its code, not the native
// routines (they are checked against the built-in BIOS only)
uint8_t drc_cv_bios_own;
void drc_rt_set_cv_hle(uint8_t on) {
    drc_cv_hle = on ? 1 : 0;
    env.cv_hle = drc_cv_hle && !drc_cv_bios_own;
    drc_flush_request = 1;   // (the blocks made the other way: gone)
}
#endif
volatile uint8_t prof_phase;
uint8_t drc_no_links;
uint8_t drc_no_fast;
#ifdef GGSWAN_HOST
uint8_t drc_flags_all;   // (the PC tests: every exit builds all the flags, as before patch 524)
#endif

uint32_t drc_stat_helper[5], drc_stat_dispatch, drc_stat_nolink;
uint32_t drc_stat_quick;   // (dispatches by drc_fast_reentry from L0)
uint16_t drc_stat_op[16];   // helper calls by DRC_H_* (diagnostics)
uint16_t drc_stat_op_lines[16];   // ...and the WS lines they took
static void drc_helper_body(void);
#ifdef GGSWAN_COLECO
#include "cv_hle.inc"
/*
 * The built-in BIOS's WRITER, for cv_hle.inc's native loop (patch 597):
 * the address in it where an object is taken from the queue, or 0. The
 * native code stands for these bytes and no others - their T-states,
 * the addresses their CALLs leave on the stack - so the three pieces
 * (WRITER to the end of the sprites' code, q_next, put_cx) are checked
 * by a sum: a BIOS assembled again with any of them changed runs as Z80
 * code, as COLECO.ROM does, until the sums here and cv_hle.inc follow.
 */
static uint16_t cv_sum(uint16_t a, uint8_t n) {
    uint16_t s = 0;
    while (n--)
        s = (uint16_t) (((s << 1) | (s >> 15)) ^ gg_slot[0][a++]);
    return s;
}
static uint16_t cv_writer_find(void) {
    const uint8_t GGFAR *b = gg_slot[0];
    cvw_writer = 0;
    if (b[0x1FE8] != 0xC3) return 0;
    uint16_t wr = (uint16_t) (b[0x1FE9] | (b[0x1FEA] << 8));
    if (wr > 0x1E00u || b[wr + 22] != 0xCD || b[wr + 34] != 0xCD || b[wr + 69] != 0xCA) return 0;
    uint16_t qn = (uint16_t) (b[wr + 23] | (b[wr + 24] << 8));
    uint16_t cx = (uint16_t) (b[wr + 70] | (b[wr + 71] << 8));
    if (qn > 0x1F00u || cx > 0x1F00u || (uint16_t) (b[wr + 35] | (b[wr + 36] << 8)) != (uint16_t) (wr + 44))
        return 0;
    if (cv_sum(wr, 0xE5) != 0x11CDu || cv_sum(qn, 0x0D) != 0xE50Bu || cv_sum(cx, 0x77) != 0xEAC0u)
        return 0;
    cvw_writer = wr;
    cvw_put_cx = cx;
    return (uint16_t) (wr + 13);
}
#endif
#ifdef GGSWAN_MSX
uint8_t drc_msx_hle = 0;
uint8_t drc_msx_scc_interp = 0;
uint8_t drc_msx_bios_own;
// where C-BIOS's RAM test is (main.c finds it by its bytes; 0: none)
uint16_t drc_msx_ramtest_at = 0x0A2A;
void drc_rt_set_msx_hle(uint8_t on) {
#ifdef MSX_HLE_EXPERIMENTAL
    drc_msx_hle = on ? 1 : 0;
#else
    (void) on;
    drc_msx_hle = 0;
#endif
    drc_flush_request = 1;
}
#include "msx_hle.inc"
#ifdef MSX_BIOS_FILL_SLICE
#include "msx_fill_slice.inc"
#endif
#ifdef MSX_BIOS_COPY_SLICE
#include "msx_copy_slice.inc"
#endif
#endif

/*
 * A block IN A,(7Eh) / CP n / JR cc back to it (drc.c): a wait for a line.
 * Each turn takes 30 cycles (11 + 7 + 12) and ends the block's run when
 * the cycles left reach 0. The turns whose V counter would keep it going
 * are taken off here at once (as many as the cycles allow, as the block
 * would have run them): then the block reads the counter as usual. The V
 * counter as the routine computes it (drc_emit_vcnt_stub). arg: n, the
 * JR's condition (0 NZ, 1 Z, 2 NC, 3 C) << 8.
 */
static void vwait(uint16_t arg) {
    int16_t cyc = drc_st.cycles;
    if (remapped || drc_st.fl_off || cyc <= 0 || (gg.vdp.frame_given >> 16))
        return;   // (as the routine: the helper's way)
    uint8_t n = arg, cc = arg >> 8;
    uint16_t kmax = (uint16_t) (cyc - 1) / 30;   // turns that leave cycles > 0
    uint16_t fg = (uint16_t) gg.vdp.frame_given;
    uint16_t k = 0;
    for (;;) {
        int16_t di = drc_st.left_base + (int16_t) (cyc - 30 * k);
        uint16_t pos = di <= 0 ? fg - di : ((uint16_t) di > fg ? 0 : fg - di);
        uint16_t line = pos / GG_CYCLES_PER_LINE;
        if (line > GG_LINES - 1)
            line = GG_LINES - 1;
#ifdef GGSWAN_SMS
        uint8_t vc = line > gg.vdp.vcnt_max ? line - 6 : line;
#else
        uint8_t vc = line > 0xDA ? line - 6 : line;
#endif
        uint8_t again = cc == 0 ? vc != n : cc == 1 ? vc == n : cc == 2 ? vc >= n : vc < n;
        if (!again || (di > 0 && (uint16_t) di > fg))
            break;
        if (line >= GG_LINES - 1) {
            k = kmax;
            break;
        }
        // the first turn on the next line
        uint16_t kk = k + ((line + 1) * GG_CYCLES_PER_LINE - pos + 29) / 30;
        if (kk > kmax) {
            k = kmax;
            break;
        }
        k = kk;
    }
    drc_st.cycles = cyc - 30 * k;
}

static void drc_helper(void) {
    uint8_t op = drc_st.op & 15;
    uint8_t l0 = inportb(WS_DISPLAY_LINE_PORT);
    drc_helper_body();
    uint8_t l1 = inportb(WS_DISPLAY_LINE_PORT);
    drc_stat_op[op]++;
    drc_stat_op_lines[op] += (uint8_t) (l1 >= l0 ? l1 - l0 : l1 + 159 - l0);
}
static void drc_helper_body(void) {
    drc_map_sync();
    if (drc_st.op == DRC_H_SYNC) {
        // deferred tile writes (main.c): nothing else changes. A full log
        // (the routines' retry): all of it; a VRAM read (prefetch or data
        // port, at addr): only that address. (Profiled as PO, the helpers:
        // VI is only the end of the frame, video_present)
        prof_phase = PROF_HELPER;
        if ((uint16_t) (drc_st.log_end - drc_st.log_top) < 260)
            gg_platform_vram_sync();
        else
            gg_platform_vram_sync_at(gg.vdp.addr & 0x3FFF);
        return;
    }
    if (drc_st.op == DRC_H_VWAIT) {
        prof_phase = PROF_HELPER;
        vwait(drc_st.arg);
        return;
    }
#ifdef GGSWAN_COLECO
    if (drc_st.op == DRC_H_CV_HLE) {
        // a BIOS routine done natively: no I/O, no mapping change; the
        // interrupt and the end of the cycles are for the block's exit
        prof_phase = PROF_HELPER;
        cv_hle(drc_st.arg);
        return;
    }
#endif
#ifdef GGSWAN_SG_STAT_LAZY
    if (drc_st.op == DRC_H_SG_STAT) {
        // a routine that reads the status for its callers, about to
        // return to a place not among the ones known (drc.c,
        // emit_stat_ask; val 0): shown not to look at the status' sprite
        // bits whoever called it, it is one of them from now on; shown so
        // for its callers of now, it asks again the next time; else those
        // bits are worked out from this read on (gg.c). val 1: a read
        // whose code hands the status on to its caller - arg is the place
        // after it, and it asks every time
        prof_phase = PROF_HELPER;
        if (!gg.coll_used) {
            static uint8_t at;
            uint8_t always;
            // (the stub left the Z80's SP in z80.sp: val 0, the routine's return address is still on the stack)
            if (!sg_status_unused_now(drc_st.arg, (uint16_t) (z80.sp + (drc_st.val ? 0 : 2)), &always)) {
                sg_status_wanted();
            } else if (always && !drc_st.val) {
                // (the first: all six, which have no place yet)
                uint8_t first = !drc_st.rec_pad[DRC_ST_WANT_PAD];
                if (first)
                    at = 0;
                do {
                    uint8_t *ok = drc_st.rec_pad + DRC_ST_OK_PAD + 2 * at;
                    ok[0] = (uint8_t) drc_st.arg; ok[1] = (uint8_t) (drc_st.arg >> 8);
                    if (++at == DRC_ST_OK_N) at = 0;
                } while (first && at);
                drc_st.rec_pad[DRC_ST_WANT_PAD] = 2;
            }
        }
        if (gg.coll_used)
            drc_st.rec_pad[DRC_ST_WANT_PAD] = 1;
        return;
    }
#endif
#ifdef GGSWAN_MSX
    if (drc_st.op == DRC_H_MSX_HLE) {
        prof_phase = PROF_HELPER;
        msx_drc_sync_out();
        msx_hle(drc_st.arg);
        msx_drc_sync_helper_in(msx_psg_revision);
        return;
    }
#endif
    if (drc_st.op == DRC_H_PSG) {
        // the PSG queue full (main.c)
        prof_phase = PROF_HELPER;
        gg_platform_psg_flush();
        return;
    }
    if (drc_st.op == DRC_H_OUT || drc_st.op == DRC_H_IN) {
        // ports: they never change the mapping, only the timing plan
        // (z80_break): no mapper snapshot (MSX1: PPI A8h changes slots)
        drc_stat_helper[drc_st.op]++;
        prof_phase = PROF_HELPER;
#ifdef GGSWAN_MSX
        uint8_t msx_seq = msx.map_seq;
        uint16_t psg_before = msx_psg_revision;
        msx_drc_sync_out();
#endif
#ifdef GGSWAN_COLECO
        cv_drc_sync_out();
#endif
        drc_helper_op();
#ifdef GGSWAN_COLECO
        cv_drc_sync_in();
#endif
#ifdef GGSWAN_MSX
        msx_drc_sync_helper_in(psg_before);
#endif
#ifdef GGSWAN_SF7000
        if ((uint8_t) drc_st.arg >= 0xE0)
            sf_port_a_plan(remapped ? 0 : drc_st.cycles);
#endif
#ifdef GGSWAN_COLECO
        if (z80_nmi_pending && drc_st.op == DRC_H_OUT) {
            drc_st.cycles -= (int16_t) (drc_st.rec_pad[0] | (drc_st.rec_pad[1] << 8));
            drc_st.pad2 = 1;
        }
#endif
        if (z80_break || drc_flush_request)
            drc_st.fl_off = 1;
        if (!remapped && (z80_break || SF_FLUSH
#ifdef GGSWAN_MSX
            || msx_seq != msx.map_seq
#endif
            )) {
            remapped = 1;
            remap_saved = drc_st.cycles;
            drc_st.cycles = DRC_REMAP_CYC;
            drc_st.fl_off = 1;   // (the generated routines: C, which knows)
        }
        return;
    }
    drc_stat_helper[drc_st.op == DRC_H_WRITE_MAP ? DRC_H_WRITE
                    : drc_st.op >= DRC_H_OUTI_RUN ? DRC_H_OUT : drc_st.op]++;
    prof_phase = drc_st.op == DRC_H_STEP ? PROF_STEP : PROF_HELPER;
    uint8_t m0 = gg.mapper[0], m1 = gg.mapper[1], m2 = gg.mapper[2], m3 = gg.mapper[3];
    uint8_t safe = drc_st.op == DRC_H_WRITE_MAP;
#ifdef GGSWAN_COLECO
    uint8_t cb = gg.cv_bank;
#endif
#ifdef GGSWAN_MSX
    uint8_t msx_seq = msx.map_seq;
    uint16_t psg_before = msx_psg_revision;
    msx_drc_sync_out();
    msx_map_pages = 0;
#endif
#ifdef GGSWAN_COLECO
    cv_drc_sync_out();
#endif
    drc_helper_op();
#ifdef GGSWAN_COLECO
    cv_drc_sync_in();
#endif
#ifdef GGSWAN_MSX
    /*
     * A bank switch by a write (cart_write: the pages it changed) of
     * pages other than the block's (rec_pad[0], drc.c helper): the run
     * goes on. Its links to other pages check their page's key (guarded,
     * the DYN and inline cache lookups too), those in the block's page
     * are to blocks of the bank still there; segtab and msx_keys are
     * the new ones already (gg_platform_msx_map_page), and ES for HL is
     * loaded again after the helper. (Salamander: some 30 a frame.)
     */
    if (msx_seq != msx.map_seq && drc_st.op == DRC_H_WRITE
        && !(msx_map_pages & (uint8_t) (1u << (drc_st.rec_pad[0] & 7))))
        msx_seq = msx.map_seq;
#endif
#ifdef GGSWAN_MSX
    msx_drc_sync_helper_in(psg_before);
#endif
#ifdef GGSWAN_COLECO
    if (cb != gg.cv_bank) {
        drc_st.keys[0] = (uint8_t) (gg.cv_bank + 1);
#ifdef GGSWAN_HOST
        uint16_t *st = (uint16_t*) IRAM(0x8800);
        uint16_t seg = (uint16_t) (0x2400u + ((uint16_t) (gg.cv_bank & 3) << 10));
        for (uint8_t p = 48; p < 64; p++)
            st[p] = seg;
#endif
    }
#endif
    if (z80_break || drc_flush_request)
        drc_st.fl_off = 1;   // (the line routine: back to C now)
#ifdef GGSWAN_SF7000
    // (code written over by this write or step: the block stops here)
    if (drc_flush_request && (drc_st.op == DRC_H_WRITE || drc_st.op == DRC_H_STEP))
        drc_st.pad2 = 1;
    if (drc_st.op == DRC_H_STEP || drc_st.op == DRC_H_OUTI_RUN || drc_st.op == DRC_H_OUTD_RUN)
        sf_port_a_plan(remapped ? 0 : drc_st.cycles);
#endif
#ifdef GGSWAN_COLECO
    if (z80_nmi_pending && drc_st.op == DRC_H_STEP) {
        drc_st.cycles -= (int16_t) (drc_st.rec_pad[0] | (drc_st.rec_pad[1] << 8));
        drc_st.pad2 = 1;
    }
#endif
    if (!remapped && (z80_break || SF_FLUSH || m1 != gg.mapper[1]
#ifdef GGSWAN_COLECO
                      || cb != gg.cv_bank
#endif
#ifdef GGSWAN_MSX
                      || msx_seq != msx.map_seq
#endif
                      || (!safe && (m0 != gg.mapper[0] || m2 != gg.mapper[2] || m3 != gg.mapper[3])))) {
        // the mapping changed: the rest of the block must not follow links
        // to blocks translated for the old mapping (cycles <= 0 stops them);
        // or the timing must be planned again (z80_break): stop too
        remapped = 1;
        remap_saved = drc_st.cycles;
        drc_st.cycles = DRC_REMAP_CYC;
        drc_st.fl_off = 1;   // (the generated routines: C, which knows)
    }
}

// the helper stub calls this (through drc_helper_tramp, drc_asm.s)
void drc_helper_direct(void) {
    drc_helper();
    prof_phase = PROF_CODE;
}

static void drc_helper_op(void) {
    switch (drc_st.op) {
#ifdef GGSWAN_COLECO
    case DRC_H_CV_BANK:
        drc_st.val = z80_read(drc_st.arg);
        break;
#endif
    case DRC_H_WRITE: case DRC_H_WRITE_MAP:
        z80_write(drc_st.arg, drc_st.val); break;
    case DRC_H_OUT:
#ifdef GGSWAN_HOST
        { extern uint32_t hs_out[256]; hs_out[drc_st.arg & 255]++; }
#endif
        z80_out(drc_st.arg, drc_st.val); break;
    case DRC_H_OUTI_RUN: case DRC_H_OUTD_RUN: {
        // the OUTIs the routine left (palette, other ports): straight in C,
        // not instruction by instruction; flags as the routine's
        uint16_t hl = (z80.h << 8) | z80.l;
        int8_t d = drc_st.op == DRC_H_OUTI_RUN ? 1 : -1;
        uint8_t n = drc_st.val, v = 0;
        drc_st.cycles -= 16 * n;   // (the routine gave them back)
        while (n--) {
            v = z80_read(hl);
            hl += d;
            z80.b--;
            z80_out(Z80_PORT(z80.b, z80.c), v);
        }
        z80.h = hl >> 8; z80.l = hl;
        z80.f = (z80.b & 0x80) | (z80.b ? 0 : 0x40) | ((v & 0x80) ? 0x02 : 0);
        break;
    }
    case DRC_H_IN:
#ifdef GGSWAN_HOST
        { extern uint32_t hs_in[256]; hs_in[drc_st.arg & 255]++; }
#endif
#ifdef GGSWAN_SG_STAT_LAZY
        // (a status read here was looked at when its block was translated: drc.c, sg_stat_decoded)
        sg_stat_from_drc = 1;
        drc_st.val = z80_in(drc_st.arg);
        sg_stat_from_drc = 0;
        break;
#else
        drc_st.val = z80_in(drc_st.arg); break;
#endif
#ifdef GGSWAN_SF7000
    case DRC_H_SF_FDC: {
        // Disk BASIC reading a sector: each turn of its loop, two helpers
        // (IN from E0h, the INI from E1h) for a byte; while the uPD765
        // gives its sector (status F0h: RLCA's carry, AND E not 0), a turn
        // is 59 cycles, R 8, (HL) the byte, HL + 1, B - 1. The last turn
        // (B 1 to 0, the flags of INI) and anything else to the block
        if (z80.c != 0xE1 || !(z80.e & 0xE1))
            break;
        int32_t left = drc_cycles_left();
        if (left < 2 * 59)
            break;
        uint16_t k = z80.b ? (uint16_t) (z80.b - 1) : 255;
        if ((uint32_t) k * 59 > (uint32_t) (left - 59 - 1))
            k = (uint16_t) ((left - 59 - 1) / 59);
        uint16_t hl = ((uint16_t) z80.h << 8) | z80.l;
        // (not over translated code: z80_write would throw blocks away,
        // this one among them)
        for (uint16_t a = hl & 0xFFF0u; k && (uint16_t) (a - (hl & 0xFFF0u)) < k + 16; a += 16)
            if (sf_cmap[a >> SF_CMAP_SHIFT])
                k = 0;
        uint16_t n = sf_fdc_read_run(hl, k);
        if (!n)
            break;
        hl += n;
        z80.h = hl >> 8; z80.l = (uint8_t) hl;
        z80.b -= (uint8_t) n;
        z80.r = (uint8_t) ((z80.r & 0x80u) | ((z80.r + 8u * n) & 0x7Fu));
        drc_st.cycles -= (int16_t) (59u * n);
        break;
    }
#endif
    case DRC_H_STEP: {
        step_note(drc_st.arg);
        // the interpreter counts down the real cycles left in z80.cycles
        int32_t block_left = z80.cycles;
        int32_t before = drc_cycles_left();
        z80.cycles = before;
        in_block = 0;
        uint8_t irq = z80.irq;
        z80.irq = 0;
        uint8_t n = drc_st.val ? drc_st.val : 1;
        z80.pc = drc_st.arg;
#ifdef GGSWAN_HOST
        host_step(drc_st.arg);
#endif
#ifdef GGSWAN_COLECO
        uint8_t nmi = z80_nmi_pending;
        z80_nmi_pending = 0;
        while (n--) {
            uint16_t p = z80.pc;
            do { z80_step(); } while (z80.pc == p && !z80_nmi_pending);
            if (z80_nmi_pending)
                break;
        }
        if (nmi)
            z80_nmi_pending = 1;
#elif defined(GGSWAN_MSX)
        // (a repeating one stops where the run's cycles are over, its
        // block going on at z80.pc: drc.c LDIR)
        while (n--) {
            uint16_t p = z80.pc;
            do { z80_step(); } while (z80.pc == p && z80.cycles > 0);
            if (z80.pc == p)
                break;
        }
#else
#ifdef GGSWAN_ZX
        {
            // (zxswan: a wait for the picture on the floating bus, its
            // turns until the next fetch counted at once: zx.c)
            z80.cycles -= zx_float_skip(z80.pc, z80.cycles);
        }
        // (LDIR, LDDR: their turns at once, as the dispatcher's,
        // zx_block_copy - Back to the Skool's in its blocks; a run of LDI
        // or LDD, drc.c, all of it - Batman's 64 at a time)
        if (n > 1 && !(zx_mem[(uint16_t) (z80.pc + 1)] & 0x10) && zx_block_copy(z80.pc, n))
            n = 0;
        while (n--) {
            uint16_t p = z80.pc;
            do {
                if (!zx_block_copy(p, 1))
                    z80_step();
            } while (z80.pc == p);
        }
#else
        while (n--) {
            uint16_t p = z80.pc;
            do { z80_step(); } while (z80.pc == p);   // (repeating ones)
        }
#endif
#endif
        z80.irq = irq;
        {
            // (in 32 bits, patch 560: a repeating instruction run here
            // to its end - an LDIR of 1,561 bytes - takes 32,768 cycles
            // and more, and only the low 16 bits of that were taken; or
            // the run's count went below -32,768 and came back positive.
            // What the count cannot hold comes off the frame's own.)
            int32_t c = (int32_t) drc_st.cycles - (before - z80.cycles);
            z80.cycles = block_left;
            if (c < -30000) {
                z80.cycles -= -30000 - c;
                c = -30000;
            }
            drc_st.cycles = (int16_t) c;
        }
        in_block = 1;
        break;
    }
    }
}

/// Check that every PSRAM bank used is the one seen through the linear
/// area: returns 0, or 1 + the index of the first bad bank.
uint8_t drc_rt_test_banks(void) {
    for (uint8_t i = 0; i <= DRC_CODE_BANKS + DRC_CHECK_BANK; i++) {
        uint8_t pattern[2] = { 0x5A, i };
        psram_write(i, 0xFFF0, pattern, 2);
        const uint8_t __far *p = MK_FP(DRC_CODE_SEG + ((uint16_t) i << 12), 0xFFF0);
        if (p[0] != 0x5A || p[1] != i)
            return i + 1;
        // (the EXIT stub starts with mov byte [reason], 0: C6h)
        if (i < DRC_CACHE_BANKS && *((const uint8_t __far*) MK_FP(DRC_CODE_SEG + ((uint16_t) i << 12), 0)) != 0xC6)
            return i + 1;
    }
    return 0;
}

/* === Benchmark (diagnostics): IRAM against the PSRAM code cache === */

#ifndef GGSWAN_HOST

// the bodies: a mix like translated code (add bx,dx; mov al,[bx];
// mov [E7F0h],al; sub word [E7F2h],5; jle $+2; mov ah,al), a chain of
// short jumps, a chain of near jumps
static const uint8_t bench_mix[] = { 0x01, 0xD3, 0x8A, 0x07, 0xA2, 0xF0, 0xE7,
    0x83, 0x2E, 0xF2, 0xE7, 0x05, 0x7E, 0x00, 0x88, 0xC4 };
static const uint8_t bench_jmp8[] = { 0xEB, 0x00 };
static const uint8_t bench_jmp16[] = { 0xE9, 0x00, 0x00 };

#define BENCH_IRAM 0xE400u    // (free IRAM: E400h-E7FFh)
#define BENCH_OFF 0xF000u     // in code bank 0

static uint16_t bench_build(uint8_t *b, const uint8_t *body, uint8_t len, uint8_t copies, uint16_t n) {
    uint8_t *p = b;
    *p++ = 0x50; *p++ = 0x53; *p++ = 0x51; *p++ = 0x52;   // push ax, bx, cx, dx
    *p++ = 0xB9; *p++ = n; *p++ = n >> 8;                 // mov cx, n
    uint8_t *loop = p;
    for (uint8_t i = 0; i < copies; i++)
        for (uint8_t j = 0; j < len; j++)
            *p++ = body[j];
    *p++ = 0x49;                                          // dec cx
    *p++ = 0x74; *p++ = 3;                                // jz done
    uint16_t rel = (uint16_t) (loop - (p + 3));
    *p++ = 0xE9; *p++ = rel; *p++ = rel >> 8;             // jmp loop
    *p++ = 0x5A; *p++ = 0x59; *p++ = 0x5B; *p++ = 0x58;   // done: pop...
    *p++ = 0xCB;                                          // retf
    return (uint16_t) (p - b);
}

static uint16_t bench_time(uint16_t seg, uint16_t off) {
    uint16_t fp[2] = { off, seg };
    ia16_disable_irq();
    outportb(WS_TIMER_CTRL_PORT, WS_TIMER_CTRL_HBL_DISABLE);
    outportw(WS_TIMER_HBL_RELOAD_PORT, 0xFFFF);   // (also sets the counter)
    outportb(WS_TIMER_CTRL_PORT, WS_TIMER_CTRL_HBL_ONESHOT);
    __asm__ volatile ("lcall *%0" : : "m" (fp) : "ax", "bx", "cx", "dx", "memory");
    uint16_t left = inportw(WS_TIMER_HBL_COUNTER_PORT);
    outportb(WS_TIMER_CTRL_PORT, WS_TIMER_CTRL_HBL_DISABLE);
    ia16_enable_irq();
    return 0xFFFF - left;
}

/// Run the same code from IRAM and from the PSRAM code cache: out[2 * i]
/// and out[2 * i + 1] are the lines (256 cycles each) for test i (0: mix
/// like translated code, 1: short jumps, 2: near jumps). Call before
/// translating anything (it uses code bank 0 at F000h).
void drc_rt_bench(uint16_t *out) {
    static uint8_t b[300];
    static const struct { const uint8_t *body; uint8_t len, copies; uint16_t n; } t[3] = {
        { bench_mix, sizeof(bench_mix), 16, 8000 },
        { bench_jmp8, sizeof(bench_jmp8), 64, 8000 },
        { bench_jmp16, sizeof(bench_jmp16), 64, 8000 },
    };
    for (uint8_t i = 0; i < 3; i++) {
        uint16_t len = bench_build(b, t[i].body, t[i].len, t[i].copies, t[i].n);
        memcpy((uint8_t*) BENCH_IRAM, b, len);
        psram_write(0, BENCH_OFF, b, len);
        out[2 * i] = bench_time(0x0000, BENCH_IRAM);
        out[2 * i + 1] = bench_time(DRC_CODE_SEG, BENCH_OFF);
    }
    // (also at IRAM E7E0h, after the marker 'BENC', for a debugger)
    uint16_t *r = (uint16_t*) 0xE7E0;
    r[0] = 0x4542; r[1] = 0x434E;
    for (uint8_t i = 0; i < 6; i++)
        r[2 + i] = out[i];
}

#ifdef DRC_BENCH_FULL
// The long bench (ggswan, X3 held at the start; patch 520): what the
// instructions of today's translated code cost on the console, to set the
// simulator's cycles by (host/v30mz_timer.py, wsrun.py's cost_hw).
// host/benchmodel.py reads this table, builds the same loops and gives what
// each of the two says, next to the console's lines.
//
// A test is a body copied `copies` times in a loop that runs DRC_BENCH_N
// times with the interrupts off, in the internal RAM, timed in lines by the
// HBlank timer as bench_time does: lines * 256 / DRC_BENCH_N = copies * the
// body's cycles + the loop's own (dec cx; jz; jmp near - the test EMPTY).
// The loop starts at an even address (E422h). In it: BX = SI = BP = E7E0h
// and DI = E7C0h - the scratch, IRAM E7C0h-E7FFh, cleared before each test -
// AX = DX = 0, DS = SS = the internal RAM, ES by the test (0: the internal
// RAM, 1: the cartridge's RAM window, 1000h, 2: its ROM window 0, 2000h,
// 3: the linear area, DRC_CODE_SEG; read only). A body leaves the stack, CX
// and the direction flag as it found them, and writes to the scratch alone.
#define BENCH_BODY 24
#define BENCH_SCRATCH 0xE7C0u
#define BENCH_RETF 0xE7FEu     // a retf, in the scratch's last bytes (no test writes there)
typedef struct {
    char name[DRC_BENCH_NAME];
    uint8_t es, copies, len;
    uint8_t body[BENCH_BODY];
} bench_test_t;
#define T(nm, es, copies, ...) { nm, es, copies, sizeof((uint8_t[]) { __VA_ARGS__ }), { __VA_ARGS__ } },
static const bench_test_t __far bench_tests[] = {
    T("EMPTY",  0,   0, 0x90)                                   // the loop alone
    // registers
    T("NOP",    0, 128, 0x90)
    T("MOVRR",  0,  64, 0x89, 0xD8)                             // mov ax, bx
    T("MOVR8",  0,  64, 0x88, 0xC4)                             // mov ah, al
    T("MOVI8",  0,  64, 0xB0, 0x12)                             // mov al, 12h
    T("MOVI16", 0,  64, 0xB8, 0x34, 0x12)                       // mov ax, 1234h
    T("ADDRR",  0,  64, 0x01, 0xD8)                             // add ax, bx
    T("ADDRI8", 0,  64, 0x83, 0xC0, 0x01)                       // add ax, 1
    T("CMPRI8", 0,  64, 0x3C, 0x05)                             // cmp al, 5
    T("CMPR16", 0,  64, 0x81, 0xFF, 0x00, 0x20)                 // cmp di, 2000h
    T("ANDR16", 0,  64, 0x81, 0xE7, 0xFF, 0x03)                 // and di, 3FFh
    T("ANDRI8", 0,  64, 0x80, 0xE4, 0xC5)                       // and ah, C5h
    T("INCR16", 0, 128, 0x40)                                   // inc ax
    T("INCR8",  0,  64, 0xFE, 0xC0)                             // inc al
    T("XCHG8",  0,  64, 0x86, 0xE0)                             // xchg ah, al
    T("CBW",    0, 128, 0x98)
    T("LAHF",   0, 128, 0x9F)
    T("SAHF",   0, 128, 0x9E)
    T("SHL1",   0,  64, 0xD1, 0xE0)                             // shl ax, 1
    T("SHL4",   0,  64, 0xC1, 0xE0, 0x04)                       // shl ax, 4
    T("ROL4",   0,  64, 0xC1, 0xC6, 0x04)                       // rol si, 4
    T("ROL7",   0,  64, 0xC1, 0xC7, 0x07)                       // rol di, 7
    T("MUL8",   0,  64, 0xF6, 0xE3)                             // mul bl
    T("LEA8",   0,  64, 0x8D, 0x47, 0x01)                       // lea ax, [bx + 1]
    T("LEA16",  0,  64, 0x8D, 0xBC, 0x00, 0x20)                 // lea di, [si + 2000h]
    T("LEABP",  0,  32, 0x8D, 0x6E, 0xFE, 0x8D, 0x6E, 0x02)     // lea bp, [bp - 2]; lea bp, [bp + 2]
    // a byte or a word read
    T("RDB",    0,  64, 0x8A, 0x07)                             // mov al, [bx]
    T("RDBD8",  0,  64, 0x8A, 0x47, 0x01)                       // mov al, [bx + 1]
    T("RDBD16", 0,  64, 0x8A, 0x85, 0x00, 0x00)                 // mov al, [di + 0000h]
    T("RDBX",   0,  64, 0x8A, 0x00)                             // mov al, [bx + si]
    T("RDBSS",  0,  64, 0x8A, 0x46, 0x00)                       // mov al, [bp + 0]
    T("RDBM",   0,  64, 0xA0, 0xE0, 0xE7)                       // mov al, [E7E0h]
    T("XLAT",   0, 128, 0xD7)                                   // xlat
    T("RDW",    0,  64, 0x8B, 0x07)                             // mov ax, [bx]
    T("RDWO",   0,  64, 0x8B, 0x47, 0x01)                       // mov ax, [bx + 1]: the word at an odd address
    T("RDWM",   0,  64, 0x8B, 0x36, 0xE0, 0xE7)                 // mov si, [E7E0h]
    T("RDWMO",  0,  64, 0x8B, 0x36, 0xE1, 0xE7)                 // mov si, [E7E1h]
    T("RDWBP",  0,  64, 0x8B, 0xB6, 0x00, 0x00)                 // mov si, [bp + 0000h]
    T("RDWBPO", 0,  64, 0x8B, 0xB6, 0x01, 0x00)                 // mov si, [bp + 0001h]
    // written
    T("WRB",    0,  64, 0x88, 0x07)                             // mov [bx], al
    T("WRBM",   0,  64, 0xA2, 0xE0, 0xE7)                       // mov [E7E0h], al
    T("WRW",    0,  64, 0x89, 0x07)                             // mov [bx], ax
    T("WRWO",   0,  64, 0x89, 0x47, 0x01)                       // mov [bx + 1], ax
    T("WRWM",   0,  64, 0xA3, 0xE0, 0xE7)                       // mov [E7E0h], ax
    T("WRWBP",  0,  64, 0x89, 0x86, 0x00, 0x00)                 // mov [bp + 0000h], ax
    T("WRWBPO", 0,  64, 0x89, 0x86, 0x01, 0x00)                 // mov [bp + 0001h], ax
    T("WRIB",   0,  32, 0xC6, 0x06, 0xE0, 0xE7, 0x01)           // mov byte [E7E0h], 1
    T("WRIW",   0,  32, 0xC7, 0x06, 0xE0, 0xE7, 0x34, 0x12)     // mov word [E7E0h], 1234h
    T("WRIWBP", 0,  32, 0xC7, 0x86, 0x00, 0x00, 0x89, 0x99)     // mov word [bp + 0000h], 9989h
    T("WRIWBO", 0,  32, 0xC7, 0x86, 0x01, 0x00, 0x89, 0x99)     // mov word [bp + 0001h], 9989h
    // read and used, read and written
    T("ADDRM",  0,  64, 0x02, 0x07)                             // add al, [bx]
    T("CMPRM",  0,  64, 0x3B, 0x36, 0xE0, 0xE7)                 // cmp si, [E7E0h]
    T("CMPMIB", 0,  32, 0x80, 0x3E, 0xE0, 0xE7, 0x03)           // cmp byte [E7E0h], 3
    T("CMPMIW", 0,  32, 0x81, 0x3E, 0xE0, 0xE7, 0x34, 0x12)     // cmp word [E7E0h], 1234h
    T("TSTMIB", 0,  32, 0xF6, 0x06, 0xE0, 0xE7, 0x0B)           // test byte [E7E0h], 0Bh
    T("ADDMR",  0,  64, 0x00, 0x07)                             // add [bx], al
    T("ADDMRW", 0,  64, 0x01, 0x07)                             // add [bx], ax
    T("ADDMW",  0,  64, 0x01, 0x0E, 0xE2, 0xE7)                 // add [E7E2h], cx
    T("INCMB",  0,  64, 0xFE, 0x06, 0xE0, 0xE7)                 // inc byte [E7E0h]
    T("INCMW",  0,  64, 0xFF, 0x06, 0xE0, 0xE7)                 // inc word [E7E0h]
    T("SUBMIW", 0,  32, 0x83, 0x2E, 0xE2, 0xE7, 0x05)           // sub word [E7E2h], 5
    T("ORMIB",  0,  32, 0x80, 0x0E, 0xE0, 0xE7, 0x01)           // or byte [E7E0h], 1
    // the segment registers, and what is read through ES
    T("MOVESR", 0,  64, 0x8E, 0xC0)                             // mov es, ax
    T("MOVESM", 0,  64, 0x8E, 0x06, 0xE4, 0xE7)                 // mov es, [E7E4h]
    T("PSHPES", 0,  64, 0x06, 0x07)                             // push es; pop es
    T("LESBP",  0,  64, 0xC4, 0x5E, 0x00)                       // les bx, [bp + 0]
    T("SSRDB",  0,  64, 0x36, 0x8A, 0x07)                       // mov al, ss:[bx]
    T("ESRDB0", 0,  64, 0x26, 0x8A, 0x07)                       // mov al, es:[bx]: the internal RAM
    T("ESRDB1", 1,  64, 0x26, 0x8A, 0x07)                       // the cartridge's RAM window
    T("ESRDB2", 2,  64, 0x26, 0x8A, 0x07)                       // its ROM window 0
    T("ESRDB3", 3,  64, 0x26, 0x8A, 0x07)                       // the linear area
    T("ESRDW2", 2,  64, 0x26, 0x8B, 0x07)                       // mov ax, es:[bx]: the ROM window 0
    T("ESRDW3", 3,  64, 0x26, 0x8B, 0x07)                       // the linear area
    T("ESWRB0", 0,  64, 0x26, 0x88, 0x07)                       // mov es:[bx], al: the internal RAM
    // the stack
    T("PSHPOP", 0,  64, 0x50, 0x58)                             // push ax; pop ax
    T("PUSHA",  0,  64, 0x60, 0x61)                             // pusha; popa
    T("PUSHF",  0,  64, 0x9C, 0x9D)                             // pushf; popf
    T("FRAME",  0,  64, 0x55, 0x89, 0xE5, 0x5D)                 // push bp; mov bp, sp; pop bp
    T("CALLR",  0,  32, 0xE8, 0x02, 0x00, 0xEB, 0x01, 0xC3)     // call f; jmp over; f: ret
    T("CALLF",  0,  32, 0x0E, 0xE8, 0x02, 0x00, 0xEB, 0x01, 0xCB)   // push cs; call f; jmp over; f: retf
    // jumps (bodies of four bytes: where each lands is the same in every copy)
    T("CLC",    0, 128, 0xF8)
    T("JNT",    0,  64, 0x90, 0xF8, 0x72, 0x00)                 // nop; clc; jc: not taken
    T("JTE",    0,  64, 0x90, 0xF9, 0x72, 0x00)                 // nop; stc; jc: taken, to an even address
    T("JTO",    0,  64, 0xF9, 0x72, 0x00, 0x90)                 // stc; jc: taken, to an odd address; nop
    T("JMP8E",  0,  64, 0xEB, 0x02, 0x90, 0x90)                 // jmp short to an even address
    T("JMP8O",  0,  64, 0xEB, 0x01, 0x90, 0x90)                 // jmp short to an odd address; nop
    T("JMP16E", 0,  64, 0xE9, 0x01, 0x00, 0x90)                 // jmp near to an even address
    T("JMP16O", 0,  64, 0xE9, 0x00, 0x00, 0x90)                 // jmp near to an odd address; nop
    // the string instructions (STR0, STR1: what is around them)
    T("STR0",   0,  16, 0x51, 0xB9, 0x10, 0x00, 0xBE, 0xE0, 0xE7, 0xBF, 0xC0, 0xE7, 0x59)               // push cx; mov cx, 16; mov si, E7E0h; mov di, E7C0h; pop cx
    T("MOVSB",  0,  16, 0x51, 0xB9, 0x10, 0x00, 0xBE, 0xE0, 0xE7, 0xBF, 0xC0, 0xE7, 0xF3, 0xA4, 0x59)   // ... rep movsb before the pop: 16 bytes
    T("MOVSW",  0,  16, 0x51, 0xB9, 0x08, 0x00, 0xBE, 0xE0, 0xE7, 0xBF, 0xC0, 0xE7, 0xF3, 0xA5, 0x59)   // rep movsw: 8 words
    T("STOSB",  0,  16, 0x51, 0xB9, 0x10, 0x00, 0xBE, 0xE0, 0xE7, 0xBF, 0xC0, 0xE7, 0xF3, 0xAA, 0x59)   // rep stosb: 16 bytes
    T("STOSW",  0,  16, 0x51, 0xB9, 0x08, 0x00, 0xBE, 0xE0, 0xE7, 0xBF, 0xC0, 0xE7, 0xF3, 0xAB, 0x59)   // rep stosw: 8 words
    T("STR1",   0,  32, 0xBE, 0xE0, 0xE7, 0xBF, 0xC0, 0xE7, 0x90)   // mov si, E7E0h; mov di, E7C0h; nop
    T("MOVSB1", 0,  32, 0xBE, 0xE0, 0xE7, 0xBF, 0xC0, 0xE7, 0xA4)   // ... movsb
    T("LODSB1", 0,  32, 0xBE, 0xE0, 0xE7, 0xBF, 0xC0, 0xE7, 0xAC)   // ... lodsb
    T("STOSB1", 0,  32, 0xBE, 0xE0, 0xE7, 0xBF, 0xC0, 0xE7, 0xAA)   // ... stosb
    // a port
    T("INLINE", 0,  64, 0xE4, 0x02)                             // in al, 02h
    // as the translator writes them. MIX: patch 162's (add bx, dx; mov al,
    // [bx]; mov [E7F0h], al; sub word [E7F2h], 5; jle; mov ah, al). ORLAHF:
    // the flags of a byte (or al, al; lahf; and ah, C5h). ZRD: a byte of the
    // Z80's memory by the table of its pages (mov si, bx; rol si, 4; and si,
    // 0Eh; mov es, [si + table]; mov al, es:[bx]). ZRDF: one of its RAM (lea
    // di, [si + 2000h]; cmp di, 2000h; jae; and di, 3FFh; mov al, [di +
    // E400h]). ZRDS: the way round that one (push es; mov di, si; rol di, 7;
    // and di, 7Eh; mov es, [di + table]; mov al, es:[si]; pop es). ZPUSH: a
    // PUSH (lea bp, [bp - 2]; mov [bp + 0000h], ax; lea bp, [bp + 2] to come
    // back), ZPUSHO: at an odd address, as the ColecoVision's stack is.
    // ZCALL: a CALL and its RET (lea bp, [bp - 2]; mov word [bp + 0000h],
    // 9989h; mov si, [bp + 0000h]; lea bp, [bp + 2]; cmp si, 9989h; je),
    // ZCALLO: at an odd address. CYCLE: the cycles counted at a block's end
    // (mov word [E7E2h], 4000h for it not to run out; sub word [E7E2h], 7Bh;
    // jle).
    T("MIX",    0,  16, 0x01, 0xD3, 0x8A, 0x07, 0xA2, 0xF0, 0xE7, 0x83, 0x2E, 0xF2, 0xE7, 0x05, 0x7E, 0x00, 0x88, 0xC4)
    T("ORLAHF", 0,  32, 0x08, 0xC0, 0x9F, 0x80, 0xE4, 0xC5)
    T("ZRD",    0,  16, 0x89, 0xDE, 0xC1, 0xC6, 0x04, 0x83, 0xE6, 0x0E, 0x8E, 0x84, 0xD6, 0xE7, 0x26, 0x8A, 0x07)
    T("ZRDF",   0,  16, 0x8D, 0xBC, 0x00, 0x20, 0x81, 0xFF, 0x00, 0x20, 0x73, 0x00, 0x81, 0xE7, 0xFF, 0x03, 0x8A, 0x85, 0x00, 0xE4)
    T("ZRDS",   0,  16, 0x06, 0x89, 0xF7, 0xC1, 0xC7, 0x07, 0x83, 0xE7, 0x7E, 0x8E, 0x85, 0x72, 0xE7, 0x26, 0x8A, 0x04, 0x07)
    T("ZPUSH",  0,  16, 0x8D, 0x6E, 0xFE, 0x89, 0x86, 0x00, 0x00, 0x8D, 0x6E, 0x02)
    T("ZPUSHO", 0,  16, 0x8D, 0x6E, 0xFE, 0x89, 0x86, 0x01, 0x00, 0x8D, 0x6E, 0x02)
    T("ZCALL",  0,  16, 0x8D, 0x6E, 0xFE, 0xC7, 0x86, 0x00, 0x00, 0x89, 0x99, 0x8B, 0xB6, 0x00, 0x00, 0x8D, 0x6E, 0x02, 0x81, 0xFE, 0x89, 0x99, 0x74, 0x00)
    T("ZCALLO", 0,  16, 0x8D, 0x6E, 0xFE, 0xC7, 0x86, 0x01, 0x00, 0x89, 0x99, 0x8B, 0xB6, 0x01, 0x00, 0x8D, 0x6E, 0x02, 0x81, 0xFE, 0x89, 0x99, 0x74, 0x00)
    T("CYCLE",  0,  16, 0xC7, 0x06, 0xE2, 0xE7, 0x00, 0x40, 0x83, 0x2E, 0xE2, 0xE7, 0x7B, 0x7E, 0x00)
    // The second round (patch 522): what the first did not have, and what the
    // model fitted to it (host/v30mz_timer.py) leaves open.
    // Jumps and calls through a register and through memory, far ones, IRET.
    // "call +0; pop ax; add ax, n" is the address a body needs, as each copy
    // is at its own: CALLPO is that alone.
    T("CALLPO", 0,  32, 0xE8, 0x00, 0x00, 0x58, 0x83, 0xC0, 0x06, 0x90, 0x90)
    T("JMPR",   0,  32, 0xE8, 0x00, 0x00, 0x58, 0x83, 0xC0, 0x06, 0xFF, 0xE0)                 // ... jmp ax
    T("JMPMB",  0,  32, 0xE8, 0x00, 0x00, 0x58, 0x83, 0xC0, 0x0B, 0xA3, 0xE4, 0xE7, 0x90, 0x90, 0x90, 0x90)
    T("JMPM",   0,  32, 0xE8, 0x00, 0x00, 0x58, 0x83, 0xC0, 0x0B, 0xA3, 0xE4, 0xE7, 0xFF, 0x26, 0xE4, 0xE7)   // ... jmp [m]
    T("JMPFM",  0,  32, 0xE8, 0x00, 0x00, 0x58, 0x83, 0xC0, 0x0B, 0xA3, 0xE4, 0xE7, 0xFF, 0x2E, 0xE4, 0xE7)   // ... jmp far [m]
    T("CALLRI", 0,  32, 0xE8, 0x00, 0x00, 0x58, 0x83, 0xC0, 0x08, 0xFF, 0xD0, 0xEB, 0x01, 0xC3)   // ... call ax; jmp over; ret
    T("LCALL",  0,  64, 0x9A, 0xFE, 0xE7, 0x00, 0x00)               // call far 0000:E7FEh, a retf
    T("LCALLM", 0,  32, 0xC7, 0x06, 0xE4, 0xE7, 0xFE, 0xE7, 0xFF, 0x1E, 0xE4, 0xE7)   // mov word [m], E7FEh; call far [m]
    T("RETFX",  0,  32, 0x0E, 0xE8, 0x00, 0x00, 0x89, 0xE5, 0x83, 0x46, 0x00, 0x07, 0xCB)   // push cs; call +0; mov bp, sp; add word [bp], 7; retf
    T("IRET",   0,  32, 0x9C, 0x0E, 0xE8, 0x00, 0x00, 0x89, 0xE5, 0x83, 0x46, 0x00, 0x07, 0xCF)   // pushf; the same; iret
    T("LOOPB",  0,  32, 0x51, 0xB9, 0x08, 0x00, 0x90, 0x90, 0x59)
    T("LOOP",   0,  32, 0x51, 0xB9, 0x08, 0x00, 0xE2, 0xFE, 0x59)   // push cx; mov cx, 8; loop to itself; pop cx
    T("JCXZN",  0,  64, 0xE3, 0x00)                                 // jcxz: not taken
    // More kinds of instruction
    T("LODSW1", 0,  32, 0xBE, 0xE0, 0xE7, 0xBF, 0xC0, 0xE7, 0xAD)
    T("STOSW1", 0,  32, 0xBE, 0xE0, 0xE7, 0xBF, 0xC0, 0xE7, 0xAB)
    T("MOVSW1", 0,  32, 0xBE, 0xE0, 0xE7, 0xBF, 0xC0, 0xE7, 0xA5)
    T("ADC",    0,  64, 0x11, 0xD8)                                 // adc ax, bx
    T("NEG",    0,  64, 0xF7, 0xD8)                                 // neg ax
    T("TESTRI", 0,  64, 0xF7, 0xC0, 0x34, 0x12)                     // test ax, 1234h (F7 /0)
    T("TESTAI", 0,  64, 0xA9, 0x34, 0x12)                           // test ax, 1234h (A9)
    T("IMUL3",  0,  64, 0x6B, 0xC0, 0x05)                           // imul ax, ax, 5
    T("MUL16",  0,  64, 0xF7, 0xE3)                                 // mul bx
    T("DIV8",   0,  64, 0xF6, 0xF3)                                 // div bl (0 / E0h)
    T("AAM",    0,  64, 0xD4, 0x0A)
    T("DAA",    0, 128, 0x27)
    T("CWD",    0, 128, 0x99)
    T("CMC",    0, 128, 0xF5)
    T("CLI",    0, 128, 0xFA)                                       // (they are off already)
    T("STDCLD", 0,  64, 0xFD, 0xFC)
    T("SHLCLB", 0,  32, 0x51, 0xB1, 0x04, 0x90, 0x90, 0x59)
    T("SHLCL",  0,  32, 0x51, 0xB1, 0x04, 0xD3, 0xE0, 0x59)         // push cx; mov cl, 4; shl ax, cl; pop cx
    T("XCHGAX", 0,  64, 0x93, 0x93)                                 // xchg ax, bx, twice
    T("PUSHI",  0,  64, 0x68, 0x34, 0x12, 0x58)                     // push 1234h; pop ax
    T("PUSHM",  0,  32, 0xFF, 0x36, 0xE4, 0xE7, 0x8F, 0x06, 0xE6, 0xE7)   // push word [m]; pop word [m]
    T("ENTER",  0,  64, 0xC8, 0x04, 0x00, 0x00, 0xC9)               // enter 4, 0; leave
    T("MOVRS",  0,  64, 0x8C, 0xC0)                                 // mov ax, es
    T("MOVMS",  0,  64, 0x8C, 0x06, 0xE4, 0xE7)                     // mov [m], es
    T("XCHGM",  0,  64, 0x86, 0x07)                                 // xchg al, [bx]
    T("INCRW",  0,  64, 0xFF, 0xC0)                                 // inc ax (FF /0)
    // Addresses with two registers (BX + SI: CFC0h, read only)
    T("RDWX",   0,  64, 0x8B, 0x00)                                 // mov ax, [bx + si]
    T("LEAX",   0,  64, 0x8D, 0x00)                                 // lea ax, [bx + si]
    T("RDBXD",  0,  64, 0x8A, 0x40, 0x01)                           // mov al, [bx + si + 1]
    T("RDBPS",  0,  64, 0x8A, 0x02)                                 // mov al, [bp + si]
    T("ADDX",   0,  64, 0x02, 0x00)                                 // add al, [bx + si]
    T("WRBX1",  0,  32, 0x31, 0xF6, 0x88, 0x07, 0xBE, 0xE0, 0xE7)   // xor si, si; mov [bx], al; mov si, E7E0h
    T("WRBX2",  0,  32, 0x31, 0xF6, 0x88, 0x00, 0xBE, 0xE0, 0xE7)   // ... mov [bx + si], al ...
    T("ESRDW1", 1,  64, 0x26, 0x8B, 0x07)                           // a word from the cartridge's RAM window
    // What a prefix, a memory operand and the rest cost the execution, with
    // two LAHF after each so that the bus is not what is waited for
    T("REGLL",  0,  64, 0x88, 0xC4, 0x9F, 0x9F)                     // mov ah, al; lahf; lahf
    T("PFXRR",  0,  64, 0x26, 0x88, 0xC4)                           // es: mov ah, al
    T("MEMLL",  0,  64, 0x8A, 0x07, 0x9F, 0x9F)                     // mov al, [bx]; ...
    T("PFXLL",  0,  32, 0x26, 0x8A, 0x07, 0x9F, 0x9F)               // mov al, es:[bx]; ...
    T("WRLL",   0,  64, 0x88, 0x07, 0x9F, 0x9F)                     // mov [bx], al; ...
    T("RMWLL",  0,  64, 0x00, 0x07, 0x9F, 0x9F)                     // add [bx], al; ...
    T("EA2LL",  0,  64, 0x8A, 0x00, 0x9F, 0x9F)                     // mov al, [bx + si]; ...
    T("SRMLL",  0,  32, 0x8E, 0x06, 0xE4, 0xE7, 0x9F, 0x9F)         // mov es, [m]; ...
    // What a jump lands on: jmp to the next instruction, then that
    T("LADD",   0,  64, 0xEB, 0x00, 0x01, 0xD8)                     // add ax, bx
    T("LADD2",  0,  32, 0xEB, 0x00, 0x01, 0xD8, 0x01, 0xD8)
    T("LINC",   0,  64, 0xEB, 0x00, 0x40, 0x40)                     // inc ax; inc ax
    T("LLAHF",  0,  64, 0xEB, 0x00, 0x9F, 0x90)                     // lahf; nop
    T("LMOVM",  0,  64, 0xEB, 0x00, 0x8B, 0x07)                     // mov ax, [bx]
    T("L3B",    0,  32, 0xEB, 0x00, 0xB8, 0x34, 0x12, 0x90)         // mov ax, 1234h; nop
    T("L4B",    0,  32, 0xEB, 0x00, 0x81, 0xF8, 0x34, 0x12)         // cmp ax, 1234h
    T("LODD",   0,  32, 0xEB, 0x01, 0x90, 0x01, 0xD8, 0x90)         // to an odd address: add ax, bx; nop
    T("LODD4",  0,  32, 0xEB, 0x01, 0x90, 0x81, 0xF8, 0x34, 0x12, 0x90)   // to an odd address: cmp ax, 1234h; nop
    // Conditional jumps after what translated code has before them
    T("JCMPT",  0,  64, 0x39, 0xC0, 0x74, 0x00)                     // cmp ax, ax; je: taken
    T("JCMPN",  0,  64, 0x39, 0xC0, 0x75, 0x00)                     // cmp ax, ax; jne: not taken
    T("JCMPN3", 0,  32, 0x39, 0xC0, 0x75, 0x00, 0x01, 0xD8, 0x01, 0xD8)   // ... add ax, bx; add ax, bx
    T("JNTQ",   0,  32, 0x08, 0xC0, 0x9F, 0x9F, 0x75, 0x00)         // or al, al; lahf; lahf; jne: not taken, the queue full
    T("JSAHT",  0,  32, 0xB4, 0x40, 0x9E, 0x74, 0x00)               // mov ah, 40h; sahf; je: taken
    T("JSAHN",  0,  32, 0xB4, 0x00, 0x9E, 0x74, 0x00)               // mov ah, 0; sahf; je: not taken
    T("ZRDFT",  0,  32, 0x8D, 0xBC, 0x00, 0xA0, 0x81, 0xFF, 0x00, 0x20, 0x73, 0x00)   // lea di, [si + A000h]; cmp di, 2000h; jae: taken
    // REP with no turn, one and two
    T("REP0",   0,  32, 0x51, 0x31, 0xC9, 0xF3, 0xA4, 0x59)         // push cx; xor cx, cx; rep movsb; pop cx
    T("STOS1R", 0,  32, 0x51, 0xB9, 0x01, 0x00, 0xBF, 0xC0, 0xE7, 0xF3, 0xAA, 0x59)
    T("STOS2R", 0,  32, 0x51, 0xB9, 0x02, 0x00, 0xBF, 0xC0, 0xE7, 0xF3, 0xAA, 0x59)
};
#undef T
#define BENCH_TESTS (sizeof(bench_tests) / sizeof(bench_tests[0]))
_Static_assert(BENCH_TESTS <= DRC_BENCH_MAX, "DRC_BENCH_MAX is too small");

void drc_rt_bench_test(uint8_t i, char *name, uint8_t *es, uint8_t *copies, uint8_t *len) {
    const bench_test_t __far *t = &bench_tests[i];
    for (uint8_t k = 0; k < DRC_BENCH_NAME; k++)
        name[k] = t->name[k];
    *es = t->es;
    *copies = t->copies;
    *len = t->len;
}

uint8_t drc_rt_bench_full(uint16_t *out) {
    static const uint16_t es_seg[4] = { 0x0000, 0x1000, 0x2000, DRC_CODE_SEG };
    for (uint8_t i = 0; i < BENCH_TESTS; i++) {
        const bench_test_t __far *t = &bench_tests[i];
        uint8_t *p = (uint8_t*) BENCH_IRAM;
        uint16_t seg = es_seg[t->es & 3];
        out[i] = 0;
        // (the bodies and the loop's end stay under the scratch)
        if ((uint16_t) t->copies * t->len > BENCH_SCRATCH - BENCH_IRAM - 34 - 15)
            continue;
        *p++ = 0x50; *p++ = 0x53; *p++ = 0x51; *p++ = 0x52;   // push ax, bx, cx, dx
        *p++ = 0x56; *p++ = 0x57; *p++ = 0x55; *p++ = 0x06;   // push si, di, bp, es
        *p++ = 0xB8; *p++ = (uint8_t) seg; *p++ = seg >> 8;   // mov ax, the test's ES
        *p++ = 0x8E; *p++ = 0xC0;                             // mov es, ax
        *p++ = 0xBB; *p++ = 0xE0; *p++ = 0xE7;                // mov bx, E7E0h
        *p++ = 0xBE; *p++ = 0xE0; *p++ = 0xE7;                // mov si, E7E0h
        *p++ = 0xBF; *p++ = 0xC0; *p++ = 0xE7;                // mov di, E7C0h
        *p++ = 0xBD; *p++ = 0xE0; *p++ = 0xE7;                // mov bp, E7E0h
        *p++ = 0x31; *p++ = 0xC0;                             // xor ax, ax
        *p++ = 0x31; *p++ = 0xD2;                             // xor dx, dx
        *p++ = 0xFC;                                          // cld
        *p++ = 0x90;                                          // (the loop at an even address)
        *p++ = 0xB9; *p++ = (uint8_t) DRC_BENCH_N; *p++ = DRC_BENCH_N >> 8;   // mov cx, the turns
        uint8_t *loop = p;
        for (uint8_t c = 0; c < t->copies; c++)
            for (uint8_t j = 0; j < t->len; j++)
                *p++ = t->body[j];
        *p++ = 0x49;                                          // dec cx
        *p++ = 0x74; *p++ = 3;                                // jz done
        uint16_t rel = (uint16_t) (loop - (p + 3));
        *p++ = 0xE9; *p++ = (uint8_t) rel; *p++ = rel >> 8;   // jmp loop
        *p++ = 0x07; *p++ = 0x5D; *p++ = 0x5F; *p++ = 0x5E;   // done: pop es, bp, di, si
        *p++ = 0x5A; *p++ = 0x59; *p++ = 0x5B; *p++ = 0x58;   // pop dx, cx, bx, ax
        *p++ = 0xCB;                                          // retf
        memset((uint8_t*) BENCH_SCRATCH, 0, 64);
        *(uint8_t*) BENCH_RETF = 0xCB;                        // (what LCALL and LCALLM call)
        out[i] = bench_time(0x0000, BENCH_IRAM);
    }
    return BENCH_TESTS;
}
#endif
#endif

/* === Self-check (diagnostics): every block is also run by the interpreter === */

uint8_t drc_check;
static z80_t check_z;
static gg_vdp_t check_vdp;   // (the VDP ports are partly handled natively)
#ifdef GGSWAN_COLECO
static uint8_t check_nmi;
#endif

#define CHECK_SEG (DRC_TABLE_SEG + 0x1000)   // PSRAM bank code_bank + DRC_CODE_BANKS + 1
#ifdef GGSWAN_COLECO
#define CHECK_RAM_SIZE 0x0400u
#else
#define CHECK_RAM_SIZE 0x2000u
#endif

static uint16_t ram_sum(void) {
    const uint8_t *p = (const uint8_t*) IRAM(0x8000);
    uint16_t s = 0;
    for (uint16_t i = 0; i < CHECK_RAM_SIZE; i++)
        s = (uint16_t) ((s << 1) | (s >> 15)) + p[i];
    return s;
}

// (msxswan: no bank for the copy, DRC_CHECK_BANK 0: drc_check never set,
// main.c, drcsys.c)
static void check_begin(void) {
    check_z = z80;
    check_vdp = gg.vdp;
#ifdef GGSWAN_COLECO
    check_nmi = z80_nmi_pending;
#endif
    psram_write(DRC_CODE_BANKS + 1, 0, (const uint8_t*) IRAM(0x8000), CHECK_RAM_SIZE);
}

// after a block: run the interpreter from the saved state and compare
static void check_end(uint16_t pc, int16_t used) {
    z80_t d = z80;
    uint16_t sum_d = ram_sum();
    int32_t left = z80.cycles;
    // back to the state before the block
    z80 = check_z;
    gg.vdp = check_vdp;
    const uint8_t __far *src = MK_FP(CHECK_SEG, 0);
    uint8_t *dst = (uint8_t*) IRAM(0x8000);
    for (uint16_t i = 0; i < CHECK_RAM_SIZE; i++)
        dst[i] = src[i];
    uint8_t irq = z80.irq;
    z80.irq = 0;
#ifdef GGSWAN_COLECO
    uint8_t nmi = z80_nmi_pending;
    z80_nmi_pending = 0;
#endif
    int16_t c = 0;
    uint16_t steps = 0;
    while (1) {
        uint8_t f0 = z80.f, op0 = z80_read(z80.pc);
        z80.cycles = 0;
        z80_step();
        c += (int16_t) -z80.cycles;
        steps++;
        // (the recompiler leaves the undocumented bits 3 and 5 of F at 0)
        if (z80.f != f0 && op0 != 0xF1 && op0 != 0x08)
            z80.f &= 0xD7;
        if ((z80.pc == d.pc && c >= used) || c > used + 100 || steps > 20000)
            break;
    }
    z80.irq = irq;
#ifdef GGSWAN_COLECO
    z80_nmi_pending = nmi;
#endif
    uint16_t sum_r = ram_sum();
    // (a wait loop ends the run at once: the interpreter spins until the
    // cycles run out, a few more)
    if (d.pc == pc && c > used && c < used + 30)
        c = used;
    if (z80.pc != d.pc || c != used || z80.a != d.a || (z80.f & 0xD7) != (d.f & 0xD7)
        || z80.b != d.b || z80.c != d.c || z80.d != d.d || z80.e != d.e
        || z80.h != d.h || z80.l != d.l || z80.sp != d.sp
        || z80.ixl != d.ixl || z80.ixh != d.ixh || z80.iyl != d.iyl || z80.iyh != d.iyh
        || sum_r != sum_d)
        drc_check_failed(pc, &check_z, &d, &z80, used, c, sum_d, sum_r);
    z80.cycles = left;
}

/*
 * Called by drc_enter each time the translated code returns: the most
 * common reason in games with line interrupts (Super Monaco GP: on every
 * line) is a block that ran out of cycles at the start of the line of the
 * next interrupt. Then the line starts here (gg_fast_line), the interrupt
 * is taken at once if the Z80 accepts it, and drc_enter goes on with the
 * block at 0038h (or, through DYN, with the block at pc), without the
 * dispatcher and the frame loop. Returns 1 with drc_entry set, 0 when
 * anything differs (the dispatcher does it all as usual).
 */
/// The stack where the translated code reaches it in place (drc.c,
/// sp_loaded_exit): anywhere else, the interpreter
#ifdef GGSWAN_SF7000
// (sfswan: the stack is reached wherever it is, and no look at the code
// map for what goes on it)
#ifdef GGSWAN_ZX
// (zxswan: the stack in the picture - routines that draw with PUSH: the
// interpreter, whose writes mark the cells; drc.c's PUSH stores in place)
#define SP_OK(sp) ((uint16_t) ((sp) - 0x4000u) > 0x1B01u)
#define STACK_OK(sp) ((uint16_t) ((sp) - 0x4000u) >= 0x1B00u)   // (sp: where the PC goes)
#else
#define SP_OK(sp) 1
#define STACK_OK(sp) 1
#endif
#define PUSH_PC(sp) do { sf_ram[sp] = (uint8_t) z80.pc; sf_ram[(uint16_t) ((sp) + 1)] = z80.pc >> 8; } while (0)
#elif defined(GGSWAN_MSX)
#define SP_OK(sp) (msx.p3_ram && (uint16_t) ((sp) - 0xE002u) <= 0x1FFCu)
#define STACK_OK(sp) (msx.p3_ram && (sp) >= 0xE000 && (sp) < 0xFFFF)
#define PUSH_PC(sp) do { gg_ram[(sp) & 0x1FFF] = (uint8_t) z80.pc; gg_ram[((sp) + 1) & 0x1FFF] = z80.pc >> 8; } while (0)
/*
 * SP in low RAM (drc.h MSX_LOW_KEY): page 6 RAM and SP in MSX_LOW_LO..
 * MSX_LOW_HI, a cartridge whose keys stay below MSX_LOW_KEYS. drc_msx_low
 * (MSX_LOW_KEY or 0) is set by the dispatcher only (msx_low_set), the BIOS
 * and cartridge keys with it, before any lookup: the blocks found, linked
 * and reached by DYN are those made for where SP is. The fast paths
 * (drc_lookup_asm, drc_fast_reentry) are for the ordinary stack only.
 */
#define SP_LOW_OK(sp) (!drc_msx_low_off && drc_st.msx_keys[6] == 0xFF && MSX_SP_LOW(sp) \
                       && msx.rom_banks8 < MSX_LOW_KEYS - 1)
#define SP_FAST(sp) (SP_OK(sp) && !drc_msx_low)
// (the blocks the keys are for now - the ordinary ones, or the low RAM's -
// are right for SP: after patch 595 drc_msx_low stays while SP is
// anywhere else, so "low" no longer says where SP is)
#define MSX_SP_HERE(sp) (drc_msx_low ? SP_LOW_OK(sp) : SP_OK(sp))
static void msx_low_set(uint8_t low) {
    drc_msx_low = low;
    for (uint8_t p = 0; p < 8; p++) {
        uint8_t k = drc_st.msx_keys[p];
        if (k < 0xFD)
            drc_st.msx_keys[p] = (uint8_t) ((k & (uint8_t) ~MSX_LOW_KEY) | low);
    }
    drc_st.rec_pad[MSX_RAM_KEY_PAD] = low ? 0xFD : RAM_KEY;
    pending_link = 0;
}
#elif defined(GGSWAN_COLECO)
#define SP_OK(sp) ((uint16_t) ((sp) - 0x6002u) <= 0x1FFEu)
#define STACK_OK(sp) ((sp) >= 0x6000 && (sp) < 0x8000)
#define PUSH_PC(sp) do { gg_ram[(sp) & 0x03FF] = (uint8_t) z80.pc; gg_ram[((sp) + 1) & 0x03FF] = z80.pc >> 8; } while (0)
#else
#define SP_OK(sp) ((uint16_t) ((sp) - 0xC002u) <= 0x1FFEu)
#define STACK_OK(sp) ((sp) >= 0xC000 && (sp) < 0xDFFF)
#define PUSH_PC(sp) do { gg_ram[(sp) & 0x1FFF] = (uint8_t) z80.pc; gg_ram[((sp) + 1) & 0x1FFF] = z80.pc >> 8; } while (0)
#endif
#ifndef SP_FAST
#define SP_FAST(sp) SP_OK(sp)
#endif
/*
 * (patch 589) After an instruction that drc_z80_run gave the interpreter
 * because the stack is out of the work RAM: 1 while the next one is the
 * interpreter's too for that reason, and nothing has come up that the top
 * of drc_z80_run's loop acts on before it looks at SP - the cycles out or
 * the timing to plan again, HALT, an interrupt to take or the instruction
 * after EI, a flush asked for, and each plugin's own: ColecoVision's NMI,
 * the Spectrum's tape trap, msxswan's stack in low RAM (the top changes
 * the keys for it) and its BIOS (the RAM test and the loops done at once
 * there are looked for at the top). The instructions go on in a loop of
 * their own then, drc_z80_run's SP_OUT_ON, with no way round through the
 * top for each one - the fast look-up, which fails, and all its tests.
 * L'Abbaye des Morts (MSX) takes a word of a table in the cartridge with
 * LD SP,7096h / POP and runs on for 20 instructions before it gives SP
 * back, each frame: Gio's profiles of patch 586 have 13 to 16 samples of
 * 75 in the dispatcher and 15 to 17 in the interpreter for them.
 */
#if defined(GGSWAN_SF7000) && !defined(GGSWAN_ZX)
#define SP_OUT_HERE() 0
#elif defined(GGSWAN_ZX)
#define SP_OUT_HERE() (!SP_OK(z80.sp) && !ZX_TAPE_TRAP(z80.pc))
#elif defined(GGSWAN_MSX)
#define SP_OUT_HERE() (z80.pc >= 0x4000u && !SP_OK(z80.sp) && !SP_LOW_OK(z80.sp))
#elif defined(GGSWAN_COLECO)
#define SP_OUT_HERE() (!SP_OK(z80.sp) && !z80_nmi_pending)
#else
#define SP_OUT_HERE() (!SP_OK(z80.sp))
#endif
#define SP_OUT_ON() (z80.cycles > 0 && !z80_break && !z80.halted && !(z80.irq && z80.iff1) && !z80.ei_pending \
                     && !drc_flush_request && SP_OUT_HERE())

#ifndef GGSWAN_HOST
_Static_assert(HASH_SIZE == 8192 && T_PC == 0 && T_OFF == 0x4000
               && T_BANK == 0x8000 && T_CODE == 0xA000, "G3 asm: table layout");
_Static_assert(DRC_TABLE_SEG == DRC_TABLE_SEG_N && (DRC_CODE_SEG >> 8) == DRC_CODE_SEG_HI, "G3 asm: segments");
_Static_assert(RAM_KEY == 0xFE && DRC_NOT_TRANSLATED == 1, "G3 asm: keys");
_Static_assert(PROF_CODE == 1 && PROF_DISPATCH == 2, "G3 asm: prof_phase");
#ifdef GGSWAN_SG1000
_Static_assert(L0_ADDR == 0xF200 && L0_MASK == 0x07F8, "G3 asm: L0 constants");
#define DRC_L0_ADDR_S "0xF200"
#define DRC_L0_P2_S   "0xF202"
#define DRC_L0_P3_S   "0xF203"
#define DRC_L0_P4_S   "0xF204"
#define DRC_L0_P6_S   "0xF206"
#define DRC_L0_MASK_S "$0x07F8"
#else
_Static_assert(L0_ADDR == 0xD000 && L0_MASK == 0x0FF8, "G3 asm: L0 constants");
#define DRC_L0_ADDR_S "0xD000"
#define DRC_L0_P2_S   "0xD002"
#define DRC_L0_P3_S   "0xD003"
#define DRC_L0_P4_S   "0xD004"
#define DRC_L0_P6_S   "0xD006"
#define DRC_L0_MASK_S "$0x0FF8"
#endif

// V30MZ fast path for drc_fast_reentry() when drc_st.cycles > 0.
// All variables addressed via absolute symbols ("i" / %c) and all modified
// registers listed in clobbers (no hidden base-register aliasing).
// Returns 1 on L0 hit (drc_entry[0..1] filled), 0 on miss/exit, 2 if map_pend != 0.
static __attribute__((noinline)) uint8_t drc_fast_reentry_l0_asm(void) {
    uint8_t ret;
    __asm__ volatile (
        "movb %c[reason], %%al\n\t"
        "orb %c[no_fast], %%al\n\t"
        "orb %c[chk], %%al\n\t"
        "orb %c[brk], %%al\n\t"
        "orb %c[flreq], %%al\n\t"
        "orb %c[ram_fail], %%al\n\t"
        "orb %c[rem], %%al\n\t"
        "orb %c[z_eip], %%al\n\t"
        "orb %c[z_hlt], %%al\n\t"
#ifdef GGSWAN_COLECO
        "orb %c[nmi], %%al\n\t"
#endif
        "jnz 8f\n\t"
        "cmpb $0, %c[mpend]\n\t"
        "jne 7f\n\t"
        "cmpb $0, %c[z_irq]\n\t"
        "jnz 10f\n\t"
    "1:\n\t"
#ifdef GGSWAN_MSX
        "cmpb $0, %c[p3ram]\n\t"
        "je 8f\n\t"
        "cmpb $0, %c[mlow]\n\t"
        "jne 8f\n\t"
        // (patch 595: an exit that asks for a block for SP anywhere - drc_z80_run's)
        "cmpb $0, %c[anyp]\n\t"
        "jne 8f\n\t"
        "movw %c[z_sp], %%ax\n\t"
        "subw $0xE002, %%ax\n\t"
        "cmpw $0x1FFC, %%ax\n\t"
        "ja 8f\n\t"
#elif defined(GGSWAN_COLECO)
        "movw %c[z_sp], %%ax\n\t"
        "subw $0x6002, %%ax\n\t"
        "cmpw $0x1FFE, %%ax\n\t"
        "ja 8f\n\t"
#elif defined(GGSWAN_ZX)
        // (zxswan: no translated code with the stack in the picture, as
        // SP_OK: its PUSH would not mark the cells - patch 562)
        "movw %c[z_sp], %%ax\n\t"
        "subw $0x4000, %%ax\n\t"
        "cmpw $0x1B01, %%ax\n\t"
        "jbe 8f\n\t"
#elif !defined(GGSWAN_SF7000)
        "movw %c[z_sp], %%ax\n\t"
        "subw $0xC002, %%ax\n\t"
        "cmpw $0x1FFE, %%ax\n\t"
        "ja 8f\n\t"
#endif
        "movw %c[link], %%bx\n\t"
        "testw %%bx, %%bx\n\t"
        "jnz 11f\n\t"
    "3:\n\t"
        "movw %c[z_pc], %%ax\n\t"
#ifdef GGSWAN_MSX
        "cmpw $0xC000, %%ax\n\t"
        "jae 8f\n\t"
        "movw %%ax, %%bx\n\t"
        "rolw $3, %%bx\n\t"
        "andw $7, %%bx\n\t"
        "movb %c[mkeys](%%bx), %%dl\n\t"
        "cmpb $0xFD, %%dl\n\t"
        "jae 8f\n\t"
#elif defined(GGSWAN_SF7000)
        "xorb %%dl, %%dl\n\t"
#elif defined(GGSWAN_COLECO)
        "xorb %%dl, %%dl\n\t"
        "cmpw $0x2000, %%ax\n\t"
        "jb 4f\n\t"
        "cmpw $0x8000, %%ax\n\t"
        "jb 8f\n\t"
        "cmpw $0xC000, %%ax\n\t"
        "jb 4f\n\t"
        "movb %c[keys], %%dl\n\t"
    "4:\n\t"
#else
        "cmpw $0x8000, %%ax\n\t"
        "jae 12f\n\t"
    "4:\n\t"
        "movw %%ax, %%bx\n\t"
        "rolw $2, %%bx\n\t"
        "andw $3, %%bx\n\t"
        "movb %c[keys]+1(%%bx), %%dl\n\t"
#endif
        "movw %%ax, %%bx\n\t"
        "shlw $3, %%bx\n\t"
        "andw " DRC_L0_MASK_S ", %%bx\n\t"
        "cmpw %%ax, " DRC_L0_ADDR_S "(%%bx)\n\t"
        "jne 8f\n\t"
        "cmpb %%dl, " DRC_L0_P2_S "(%%bx)\n\t"
        "jne 8f\n\t"
        "movw " DRC_L0_P4_S "(%%bx), %%ax\n\t"
        "movw %%ax, %c[ent]\n\t"
        "movw " DRC_L0_P6_S "(%%bx), %%ax\n\t"
        "movw %%ax, %c[ent]+2\n\t"
        "movb $1, %%al\n\t"
        "jmp 9f\n\t"

    "8:\n\t"
        "xorb %%al, %%al\n\t"
        "jmp 9f\n\t"
    "7:\n\t"
        "movb $2, %%al\n\t"
        "jmp 9f\n\t"

    "10:\n\t"
        "cmpb $0, %c[z_iff1]\n\t"
        "jnz 8b\n\t"
        "jmp 1b\n\t"
    "11:\n\t"
        "cmpb $0, %c[no_links]\n\t"
        "jnz 8b\n\t"
        "pushw %%es\n\t"
        "movw %c[cseg], %%ax\n\t"
        "movw %%ax, %%es\n\t"
        "cmpb $0x75, %%es:-2(%%bx)\n\t"
        "jne 13f\n\t"
        "cmpb $0xFF, %%es:-3(%%bx)\n\t"
        "je 13f\n\t"
        "popw %%es\n\t"
        "jmp 3b\n\t"
    "13:\n\t"
        "popw %%es\n\t"
        "jmp 8b\n\t"
#if !defined(GGSWAN_SF7000) && !defined(GGSWAN_COLECO) && !defined(GGSWAN_MSX)
    "12:\n\t"
        "cmpw $0xC000, %%ax\n\t"
        "jae 8b\n\t"
        "testb $0x08, %c[keys]\n\t"
        "jnz 8b\n\t"
        "jmp 4b\n\t"
#endif
    "9:\n\t"
        : [ret] "=a" (ret)
        : [reason] "i" (&drc_st.reason),
          [no_fast] "i" (&drc_no_fast),
          [chk] "i" (&drc_check),
          [brk] "i" (&z80_break),
          [flreq] "i" (&drc_flush_request),
          [ram_fail] "i" (&drc_st.ram_fail),
          [rem] "i" (&remapped),
          [z_eip] "i" (&z80.ei_pending),
          [z_hlt] "i" (&z80.halted),
          [mpend] "i" (&drc_st.map_pend),
          [z_irq] "i" (&z80.irq),
          [z_iff1] "i" (&z80.iff1),
          [link] "i" (&drc_st.link),
          [no_links] "i" (&drc_no_links),
          [cseg] "i" (&drc_st.cur_seg),
          [z_pc] "i" (&z80.pc),
#ifdef GGSWAN_MSX
          [p3ram] "i" (&msx.p3_ram),
          [mlow] "i" (&drc_msx_low),
          [anyp] "i" (&drc_st.rec_pad[MSX_ANY_PAD]),
          [z_sp] "i" (&z80.sp),
          [mkeys] "i" (drc_st.msx_keys),
#elif defined(GGSWAN_COLECO)
          [nmi] "i" (&z80_nmi_pending),
          [z_sp] "i" (&z80.sp),
          [keys] "i" (drc_st.keys),
#elif defined(GGSWAN_ZX)
          [z_sp] "i" (&z80.sp),
#elif !defined(GGSWAN_SF7000)
          [z_sp] "i" (&z80.sp),
          [keys] "i" (drc_st.keys),
#endif
          [ent] "i" (drc_entry)
        : "bx", "dx", "cc", "memory"
    );
    return ret;
}

// V30MZ fast lookup for drc_z80_run() when z80.cycles > 0 && !z80_break.
// Checks rare states, pending_link (already linked = no-op), L0 hit, then 4-way
// PSRAM table scan. Updates drc_entry[1], L0, fast38, clears ei_pending and
// pending_link. Returns block offset (>= CACHE_START) or 0 to fall back to C.
static __attribute__((noinline)) uint16_t drc_lookup_asm(void) {
    uint16_t ret;
    __asm__ volatile (
        "movb %c[flreq], %%al\n\t"
        "orb %c[z_hlt], %%al\n\t"
        "orb %c[chk], %%al\n\t"
#ifdef GGSWAN_SF7000
        "orb %c[sf_rom], %%al\n\t"
#endif
#ifdef GGSWAN_COLECO
        "orb %c[nmi], %%al\n\t"
#endif
        "jnz 8f\n\t"
        "cmpb $0, %c[z_irq]\n\t"
        "jnz 9f\n\t"
    "1:\n\t"
#ifdef GGSWAN_MSX
        "cmpb $0, %c[p3ram]\n\t"
        "je 8f\n\t"
        "cmpb $0, %c[mlow]\n\t"
        "jne 8f\n\t"
        "movw %c[z_sp], %%ax\n\t"
        "subw $0xE002, %%ax\n\t"
        "cmpw $0x1FFC, %%ax\n\t"
        "ja 8f\n\t"
#elif defined(GGSWAN_COLECO)
        "movw %c[z_sp], %%ax\n\t"
        "subw $0x6002, %%ax\n\t"
        "cmpw $0x1FFE, %%ax\n\t"
        "ja 8f\n\t"
#elif defined(GGSWAN_ZX)
        // (zxswan: no translated code with the stack in the picture, as
        // SP_OK: its PUSH would not mark the cells - patch 562)
        "movw %c[z_sp], %%ax\n\t"
        "subw $0x4000, %%ax\n\t"
        "cmpw $0x1B01, %%ax\n\t"
        "jbe 8f\n\t"
#elif !defined(GGSWAN_SF7000)
        "movw %c[z_sp], %%ax\n\t"
        "subw $0xC002, %%ax\n\t"
        "cmpw $0x1FFE, %%ax\n\t"
        "ja 8f\n\t"
#endif
        "movw %c[plink], %%bx\n\t"
        "testw %%bx, %%bx\n\t"
        "jnz 10f\n\t"
    "2:\n\t"
        "movw %c[z_pc], %%ax\n\t"
#ifdef GGSWAN_MSX
        "cmpw $0xC000, %%ax\n\t"
        "jae 19f\n\t"
        "movw %%ax, %%bx\n\t"
        "rolw $3, %%bx\n\t"
        "andw $7, %%bx\n\t"
        "movb %c[mkeys](%%bx), %%dl\n\t"
        "cmpb $0xFD, %%dl\n\t"
        "jae 8f\n\t"
    "4:\n\t"
#elif defined(GGSWAN_SF7000)
        "xorb %%dl, %%dl\n\t"
#elif defined(GGSWAN_COLECO)
        "xorb %%dl, %%dl\n\t"
        "cmpw $0x2000, %%ax\n\t"
        "jb 4f\n\t"
        "cmpw $0x8000, %%ax\n\t"
        "jb 8f\n\t"
        "cmpw $0xC000, %%ax\n\t"
        "jb 4f\n\t"
        "movb %c[keys], %%dl\n\t"
    "4:\n\t"
#else
        "cmpw $0x8000, %%ax\n\t"
        "jae 19f\n\t"
    "3:\n\t"
        "movw %%ax, %%bx\n\t"
        "rolw $2, %%bx\n\t"
        "andw $3, %%bx\n\t"
        "movb %c[keys]+1(%%bx), %%dl\n\t"
    "4:\n\t"
#endif
        "movw %%ax, %%bx\n\t"
        "shlw $3, %%bx\n\t"
        "andw " DRC_L0_MASK_S ", %%bx\n\t"
        "cmpw %%ax, " DRC_L0_ADDR_S "(%%bx)\n\t"
        "jne 29f\n\t"
        "cmpb %%dl, " DRC_L0_P2_S "(%%bx)\n\t"
        "jne 29f\n\t"
        "movw " DRC_L0_P4_S "(%%bx), %%si\n\t"
        "movw " DRC_L0_P6_S "(%%bx), %%cx\n\t"
        "movw %%cx, %c[ent]+2\n\t"
    "5:\n\t"
        "movb $0, %c[z_eip]\n\t"
        "movw $0, %c[plink]\n\t"
        "cmpw $0x0038, %%ax\n\t"
        "je 25f\n\t"
    "6:\n\t"
        "movw %%si, %%ax\n\t"
        "jmp 99f\n\t"

    "8:\n\t"
        "xorw %%ax, %%ax\n\t"
        "jmp 99f\n\t"
    "29:\n\t"
        "jmp 20f\n\t"
#ifdef GGSWAN_MSX
    "19:\n\t"
        "cmpw $0xE000, %%ax\n\t"
        "jb 8b\n\t"
        "cmpw $0xFFC0, %%ax\n\t"
        "jae 8b\n\t"
        "movb $0xFE, %%dl\n\t"
        "jmp 4b\n\t"
#elif !defined(GGSWAN_SF7000) && !defined(GGSWAN_COLECO)
    "19:\n\t"
        "jmp 12f\n\t"
#endif
    "9:\n\t"
        "cmpb $0, %c[z_iff1]\n\t"
        "jnz 8b\n\t"
        "jmp 1b\n\t"
    "10:\n\t"
        "cmpb $0, %c[no_links]\n\t"
        "jz 14f\n\t"
        "jmp 2b\n\t"
    "14:\n\t"
        "pushw %%es\n\t"
        "movw %c[pseg], %%ax\n\t"
        "movw %%ax, %%es\n\t"
        "movb %%es:-2(%%bx), %%al\n\t"
        "cmpb $0x75, %%al\n\t"
        "je 11f\n\t"
        "cmpb $0x90, %%al\n\t"          /* (a way of an inline cache: C links it) */
        "je 11f\n\t"
        "cmpb $0x7E, %%al\n\t"
        "jne 15f\n\t"
        "cmpb $0xEB, %%es:(%%bx)\n\t"
        "je 11f\n\t"
    "15:\n\t"
        "popw %%es\n\t"
        "jmp 2b\n\t"
    "11:\n\t"
        "popw %%es\n\t"
        "jmp 8b\n\t"
    "25:\n\t"
        "movw %%si, %c[f38]\n\t"
        "movw %%cx, %c[f38]+2\n\t"
        "movb %%dl, %c[f38_b]\n\t"
        "jmp 6b\n\t"
#if !defined(GGSWAN_SF7000) && !defined(GGSWAN_COLECO) && !defined(GGSWAN_MSX)
    "12:\n\t"
        "cmpw $0xC000, %%ax\n\t"
        "jae 13f\n\t"
        "testb $0x08, %c[keys]\n\t"
        "jnz 8b\n\t"
        "jmp 3b\n\t"
    "13:\n\t"
        "cmpw $0xDFC0, %%ax\n\t"
        "jae 8b\n\t"
        "movb $0xFE, %%dl\n\t"
        "jmp 4b\n\t"
#endif
    "20:\n\t"                                  /* L0 miss: 4-way PSRAM scan (AX=pc, DL=bank) */
        "movb %%dl, %%bl\n\t"
        "xorb %%bh, %%bh\n\t"
        "shlw $5, %%bx\n\t"
        "xorw %%ax, %%bx\n\t"
        "movw %%ax, %%si\n\t"
        "shrw $9, %%si\n\t"
        "xorw %%si, %%bx\n\t"
        "andw $0x1FFC, %%bx\n\t"
        "pushw %%es\n\t"
        "movw $" DRC_TABLE_SEG_S ", %%di\n\t"
        "movw %%di, %%es\n\t"
        "movw %%bx, %%si\n\t"
        "shlw $1, %%si\n\t"
        "movw $4, %%cx\n\t"
    "21:\n\t"
        "movw %%es:0x4000(%%si), %%di\n\t"
        "testw %%di, %%di\n\t"
        "jz 22f\n\t"
        "cmpw %%ax, %%es:(%%si)\n\t"
        "jne 22f\n\t"
        "cmpb %%dl, %%es:0x8000(%%bx)\n\t"
        "je 23f\n\t"
    "22:\n\t"
        "incw %%bx\n\t"
        "addw $2, %%si\n\t"
        "loop 21b\n\t"
        "popw %%es\n\t"
        "jmp 8b\n\t"
    "23:\n\t"
        "cmpw $1, %%di\n\t"
        "jne 24f\n\t"
        "popw %%es\n\t"
        "jmp 8b\n\t"
    "24:\n\t"
        "movb %%es:0xA000(%%bx), %%ch\n\t"
        "popw %%es\n\t"
        "shlb $4, %%ch\n\t"
        "addb $" DRC_CODE_SEG_HI_S ", %%ch\n\t"
        "xorb %%cl, %%cl\n\t"
        "movw %%cx, %c[ent]+2\n\t"
        "movw %%ax, %%bx\n\t"
        "shlw $3, %%bx\n\t"
        "andw " DRC_L0_MASK_S ", %%bx\n\t"
        "movw %%ax, " DRC_L0_ADDR_S "(%%bx)\n\t"
        "movb %%dl, " DRC_L0_P2_S "(%%bx)\n\t"
        "movb $0, " DRC_L0_P3_S "(%%bx)\n\t"
        "movw %%di, " DRC_L0_P4_S "(%%bx)\n\t"
        "movw %%cx, " DRC_L0_P6_S "(%%bx)\n\t"
        "movw %%di, %%si\n\t"
        "jmp 5b\n\t"
    "99:\n\t"
        : [ret] "=a" (ret)
        : [flreq] "i" (&drc_flush_request),
          [z_hlt] "i" (&z80.halted),
          [chk] "i" (&drc_check),
          [z_irq] "i" (&z80.irq),
          [z_iff1] "i" (&z80.iff1),
          [z_pc] "i" (&z80.pc),
          [plink] "i" (&pending_link),
          [pseg] "i" (&pending_seg),
          [no_links] "i" (&drc_no_links),
          [z_eip] "i" (&z80.ei_pending),
          [ent] "i" (drc_entry),
          [f38] "i" (drc_st.fast38),
          [f38_b] "i" (&fast38_bank)
#ifdef GGSWAN_MSX
          , [p3ram] "i" (&msx.p3_ram),
          [mlow] "i" (&drc_msx_low),
          [z_sp] "i" (&z80.sp),
          [mkeys] "i" (drc_st.msx_keys)
#elif defined(GGSWAN_SF7000)
          , [sf_rom] "i" (&sf.rom_on)
#ifdef GGSWAN_ZX
          , [z_sp] "i" (&z80.sp)
#endif
#elif defined(GGSWAN_COLECO)
          , [nmi] "i" (&z80_nmi_pending),
          [z_sp] "i" (&z80.sp),
          [keys] "i" (drc_st.keys)
#else
          , [z_sp] "i" (&z80.sp),
          [keys] "i" (drc_st.keys)
#endif
        : "bx", "cx", "dx", "si", "di", "cc", "memory"
    );
    return ret;
}

// V30MZ pre-block cycle/state setup when z80.cycles > 0 and drc_check/z80_break/flush are 0.
static inline __attribute__((always_inline)) void drc_enter_setup_asm(void) {
    __asm__ volatile (
        "movw %c[z_cyc], %%ax\n\t"
        "movw %c[z_cyc]+2, %%dx\n\t"
        "testw %%dx, %%dx\n\t"
        "jnz 1f\n\t"
        "cmpw $30000, %%ax\n\t"
        "ja 1f\n\t"
        "movw %%ax, %c[st_cyc]\n\t"
        "movw %%ax, %c[bstart]\n\t"
        "movw $0, %c[lbase]\n\t"
#ifdef GGSWAN_SG1000
        "movb $1, %c[fl_off]\n\t"
#else
        "movb %c[no_fast], %%al\n\t"
        "orb %c[ev_line], %%al\n\t"
        "negb %%al\n\t"
        "sbbb %%al, %%al\n\t"
        "negb %%al\n\t"
        "movb %%al, %c[fl_off]\n\t"
#endif
        "jmp 2f\n\t"
    "1:\n\t"
        "movw $30000, %c[st_cyc]\n\t"
        "movw $30000, %c[bstart]\n\t"
        "subw $30000, %%ax\n\t"
        "sbbw $0, %%dx\n\t"
        "movw %%ax, %c[lbase]\n\t"
#ifdef GGSWAN_SG1000
        "movb $1, %c[fl_off]\n\t"
#else
        "testw %%dx, %%dx\n\t"
        "jnz 3f\n\t"
        "cmpw $30000, %%ax\n\t"
        "ja 3f\n\t"
        "movb %c[no_fast], %%al\n\t"
        "orb %c[ev_line], %%al\n\t"
        "negb %%al\n\t"
        "sbbb %%al, %%al\n\t"
        "negb %%al\n\t"
        "movb %%al, %c[fl_off]\n\t"
        "jmp 2f\n\t"
    "3:\n\t"
        "movb $1, %c[fl_off]\n\t"
#endif
    "2:\n\t"
        "movb $1, %c[in_blk]\n\t"
        "movb $1, %c[prof]\n\t"
        :
        : [z_cyc] "i" (&z80.cycles),
          [st_cyc] "i" (&drc_st.cycles),
          [bstart] "i" (&block_start),
          [lbase] "i" (&drc_st.left_base),
          [fl_off] "i" (&drc_st.fl_off),
          [in_blk] "i" (&in_block),
          [prof] "i" (&prof_phase)
#ifndef GGSWAN_SG1000
          , [no_fast] "i" (&drc_no_fast),
          [ev_line] "i" (&gg_every_line)
#endif
        : "ax", "dx", "cc", "memory"
    );
}

// V30MZ fast post-block accounting after drc_enter().
// Returns 1 if handled (common case), 0 to fall back to C slow path.
static __attribute__((noinline)) uint8_t drc_dispatch_post_asm(void) {
    uint8_t ret;
    __asm__ volatile (
        "movb %c[reason], %%al\n\t"
        "orb %c[mpend], %%al\n\t"
        "orb %c[ram_fail], %%al\n\t"
        "orb %c[rem], %%al\n\t"
        "orb %c[chk], %%al\n\t"
        "jnz 8f\n\t"
        "movw %c[cseg], %%dx\n\t"
        "movw %%dx, %c[ent]+2\n\t"
        "movb $2, %c[prof]\n\t"
        "movb $0, %c[in_blk]\n\t"
        "movw %c[link], %%ax\n\t"
        "testw %%ax, %%ax\n\t"
        "jz 1f\n\t"
        "movw %%ax, %c[plink]\n\t"
        "movw %%dx, %c[pseg]\n\t"
    "2:\n\t"
        "addw $1, %c[s_disp]\n\t"
        "adcw $0, %c[s_disp]+2\n\t"
        // (z80.cycles -= block_start - drc_st.cycles, each of the two
        // widened first: their difference in 16 bits passes 32,767 when
        // a run that began at 30,000 ends below -2,767, and the frame
        // got 65,536 cycles - patch 560; drc_z80_run's line the same)
        "movw %c[bstart], %%ax\n\t"
        "cwd\n\t"
        "subw %%ax, %c[z_cyc]\n\t"
        "sbbw %%dx, %c[z_cyc]+2\n\t"
        "movw %c[st_cyc], %%ax\n\t"
        "cwd\n\t"
        "addw %%ax, %c[z_cyc]\n\t"
        "adcw %%dx, %c[z_cyc]+2\n\t"
        "movb $1, %%al\n\t"
        "jmp 9f\n\t"
    "1:\n\t"
        "addw $1, %c[s_nolk]\n\t"
        "adcw $0, %c[s_nolk]+2\n\t"
        "jmp 2b\n\t"
    "8:\n\t"
        "xorb %%al, %%al\n\t"
    "9:\n\t"
        : [ret] "=a" (ret)
        : [reason] "i" (&drc_st.reason),
          [mpend] "i" (&drc_st.map_pend),
          [ram_fail] "i" (&drc_st.ram_fail),
          [rem] "i" (&remapped),
          [chk] "i" (&drc_check),
          [cseg] "i" (&drc_st.cur_seg),
          [link] "i" (&drc_st.link),
          [bstart] "i" (&block_start),
          [st_cyc] "i" (&drc_st.cycles),
          [ent] "i" (drc_entry),
          [prof] "i" (&prof_phase),
          [in_blk] "i" (&in_block),
          [plink] "i" (&pending_link),
          [pseg] "i" (&pending_seg),
          [s_nolk] "i" (&drc_stat_nolink),
          [s_disp] "i" (&drc_stat_dispatch),
          [z_cyc] "i" (&z80.cycles)
        : "dx", "cc", "memory"
    );
    return ret;
}

static __attribute__((noinline)) uint8_t drc_fast_reentry_slow(void) {
#else
uint8_t drc_fast_reentry(void) {
#endif
#ifdef GGSWAN_SF7000
    if (sf.rom_on)
        return 0;   // (the IPL: the interpreter's)
#endif
    drc_map_sync();
#ifdef GGSWAN_MSX
    // (patch 595: an exit that asks for a block made for SP anywhere,
    // drc.h MSX_ANY_KEY - drc_z80_run finds it, and takes the request)
    if (drc_st.rec_pad[MSX_ANY_PAD])
        return 0;
#endif
    // A block that ended at an exit that can not be linked (RET, JP (HL),
    // another slot...) with cycles left and nothing waiting: the next
    // block from the L0 cache, without going back to drc_z80_run. Each
    // trip there cost a few hundred cycles (Aladdin ~20 a frame, DI 13-16%
    // on the device build run in Unicorn, wsrun.py). The block goes on
    // counting from the same start (drc_st.cycles, block_start, left_base
    // as they are), as one long block would. Not taken: exits that can be
    // linked (the dispatcher links them), RAM code, an L0 miss, and all
    // that drc_z80_run handles (interrupts, events, breaks, flushes).
    // (a guarded exit, linked already for another bank of its slot, that
    // found the slot on a different one: counts as one that can not be
    // linked. The dispatcher patched it to the current bank each time,
    // Aladdin's ~9 a frame: two banks taking turns)
    uint16_t link = drc_st.link;
    if (link && !drc_no_links) {
        const uint8_t __far *g = MK_FP(drc_st.cur_seg, link - 3);
        if (g[1] == 0x75 && g[0] != 0xFF)
            link = 0;
    }
    if (drc_st.cycles > 0 && !drc_st.reason && !link && !drc_no_fast && !drc_check
        && !z80_break && !drc_flush_request && !drc_st.ram_fail && !remapped
        && !z80.ei_pending && !z80.halted && !(z80.irq && z80.iff1) && SP_FAST(z80.sp)
#ifdef GGSWAN_COLECO
        && !z80_nmi_pending
#endif
       ) {
        uint16_t pc = z80.pc;
#ifdef GGSWAN_MSX
        if (pc < 0xC000 && drc_st.msx_keys[pc >> 13] < 0xFD) {
#elif defined(GGSWAN_SF7000)
        {
#elif defined(GGSWAN_COLECO)
        if (pc < 0x2000 || pc >= 0x8000) {
#else
        if (pc < 0x8000 || (pc < 0xC000 && !(drc_st.keys[0] & 0x08))) {
#endif
            uint8_t bank = bank_key(pc);
            const uint16_t *l0 = (const uint16_t*) IRAM(L0_ENTRY(pc));
            if (l0[0] == pc && (uint8_t) l0[1] == bank) {
                drc_entry[0] = l0[2];
                drc_entry[1] = l0[3];
                drc_stat_dispatch++;
                drc_stat_nolink++;
                drc_stat_quick++;
                return 1;
            }
        }
    }
    if (drc_no_fast || drc_st.reason || drc_st.cycles > 0 || drc_check || z80_break
        || drc_flush_request || drc_st.ram_fail || remapped
        || z80.ei_pending || z80.halted || !SP_FAST(z80.sp))
        return 0;
    // an interrupt accepted at once: IM 1 with the stack in work RAM only
    uint16_t sp = z80.sp - 2;
    uint8_t take = z80.iff1;
    if (take && (z80.im == 2 || !STACK_OK(sp)))
        return 0;
    int32_t left = drc_cycles_left();
    if (left > 0 || left <= -GG_CYCLES_PER_LINE)
        return 0;
    prof_phase = PROF_DISPATCH;
    int16_t want = gg_fast_line((int16_t) left);
    if (!want) {
        prof_phase = PROF_CODE;
        return 0;
    }
    // (the line interrupt is now requested: z80.irq)
    drc_st.cycles += want;
#ifdef GGSWAN_SF7000
    sf_port_a_plan(drc_st.cycles);
#endif
    drc_st.link = 0;
    // on through DYN (it looks the block of pc up, or exits to the
    // dispatcher): the same in every code bank
    drc_entry[0] = env.dyn_off;
    drc_entry[1] = DRC_CODE_SEG;
    if (take) {
        // IM 1, the same as the dispatcher
        z80.iff1 = z80.iff2 = 0;
        z80.r = (z80.r & 0x80) | ((z80.r + 1) & 0x7F);
        z80.sp = sp;
        PUSH_PC(sp);
        z80.pc = 0x38;
        drc_st.cycles -= 13;
        drc_stat_irq++;
        if (fast38_seg && fast38_bank == bank_key(0x38)) {
            drc_entry[0] = fast38_off;
            drc_entry[1] = fast38_seg;
        }
    }
    prof_phase = PROF_CODE;
    return 1;
}

#ifndef GGSWAN_HOST
uint8_t drc_fast_reentry(void) {
#ifdef GGSWAN_SF7000
    if (sf.rom_on)
        return 0;
#endif
    if (drc_st.cycles <= 0) {
#ifndef GGSWAN_SG1000
        // When !fl_off, STUB_LINE already ran the exact same fast-line check and bailed.
        if (drc_st.fl_off && !drc_no_fast && !drc_st.reason && !drc_check
            && !z80_break && !drc_flush_request && !drc_st.ram_fail && !remapped)
            return drc_fast_reentry_slow();
#endif
        return 0;
    }
    uint8_t r = drc_fast_reentry_l0_asm();
    if (r == 1) {
        drc_stat_dispatch++;
        drc_stat_nolink++;
        drc_stat_quick++;
        return 1;
    }
    return r == 2 ? drc_fast_reentry_slow() : 0;
}
#endif

int32_t drc_z80_run(int32_t cycles) {
#ifdef GGSWAN_HOST
    { extern void host_late_commit(void); host_late_commit(); }
#endif
    prof_phase = PROF_DISPATCH;
    z80.cycles += cycles;
#ifdef GGSWAN_SG_STAT_LAZY
    // (the status' sprite bits wanted from now on, gg.c: the blocks of
    // the routines that read it stop asking - drc.c, emit_stat_ask)
    if (gg.coll_used)
        drc_st.rec_pad[DRC_ST_WANT_PAD] = 1;
#endif
    // (pc changed outside: smsswan's Pause, a non-maskable interrupt
    // between two frames; the last block's exit must not be linked to it)
    if (z80.pc != run_pc)
        pending_link = 0;
    drc_st.nolink = drc_no_links;
    // IN from 00h and DCh in the generated code (z80_in's values)
    drc_st.keys_in[0] = ((gg.keys & GG_KEY_START) ? 0x00 : 0x80) | 0x40;
    drc_st.keys_in[1] = ~(gg.keys & 0x3F);
#ifdef GGSWAN_MSX
    msx_drc_sync_in();
#endif
#ifdef GGSWAN_COLECO
    cv_drc_inputs();
#endif
    const uint16_t __far *const tw = MK_FP(DRC_TABLE_SEG, 0);
    const uint8_t __far *const tb = (const uint8_t __far*) tw;
    for (;;) {
#ifdef GGSWAN_MSX
        /* SCC overlays are not represented by the DRC's 8K segment table:
         * a read of the SCC's registers (9800h-98FFh with bank 3Fh at
         * 9000h) by translated code sees the ROM bank. Writes go to the
         * helper (z80_write), the bank switches end their block. Konami's
         * games do not read the registers back (Parodius, Salamander: the
         * same screens as the interpreter), so they are translated; with
         * drc_msx_scc_interp set, the whole run is interpreted instead. */
        if (msx.mapper == MSX_MAP_KONAMI_SCC && drc_msx_scc_interp && z80.cycles > 0 && !z80_break) {
            pending_link = 0;
            prof_phase = PROF_INTERP;
            z80_run(0);
            msx_drc_sync_in();
            continue;
        }
#ifdef MSX_COUNT_LOOP_SLICE
        /* Opportunistic only: do not disable direct links or force T_STOP.
         * Bypass no native/HLE code when diagnostics or experimental HLE run. */
        if (!drc_no_fast && !drc_check && !drc_flush_request && !drc_msx_hle
            && msx_count_loop_slice()) {
            pending_link = 0;
            prof_phase = PROF_INTERP;
            continue;
        }
#endif
#ifdef MSX_BIOS_FILL_SLICE
        if (z80.pc == 0x0271u && !drc_no_fast && !drc_check && !drc_flush_request
            && msx_fill_slice()) {
            pending_link = 0;
            prof_phase = PROF_INTERP;
            continue;
        }
#endif
#ifdef MSX_BIOS_COPY_SLICE
        if ((z80.pc == 0x0286u || z80.pc == 0x029Cu) && !drc_no_fast && !drc_check && !drc_flush_request
            && msx_copy_slice()) {
            pending_link = 0;
            prof_phase = PROF_INTERP;
            continue;
        }
#endif
#endif
        uint16_t pc = 0;
        int16_t start = 0;
        uint32_t io_before = 0;
        if (z80.cycles <= 0 || z80_break) {
            // out of cycles, or the timing to plan again (z80_break): the
            // next event without going back to the frame loop (the same
            // work: gg_line_event); the end of the frame still returns
            if (drc_no_fast)
                break;
            int32_t want = gg_line_event(z80.cycles);
            if (want < 0)
                break;
            z80_break = 0;
            z80.cycles += want;
            continue;
        }
#ifdef GGSWAN_MSX
        // (patch 595) the exit just taken asks for a block made for SP
        // anywhere (drc.h MSX_ANY_KEY): that one whatever SP is - the exit
        // gets linked to it - and the keys stay those of the blocks it
        // came from. (Asked where there is none: no link.)
        uint8_t any = 0;
        if (drc_st.rec_pad[MSX_ANY_PAD]) {
            drc_st.rec_pad[MSX_ANY_PAD] = 0;
            any = MSX_ANY_HERE(z80.pc);
            if (!any)
                pending_link = 0;
        }
        if (!any) {
            // SP in low RAM or not: the keys for it (msx_low_set). With
            // SP anywhere else, and blocks for that, they stay as they
            // are: those blocks go back to the ones they were reached from
            uint8_t low = drc_msx_low;
            if (SP_OK(z80.sp)) low = 0;
            else if (SP_LOW_OK(z80.sp)) low = MSX_LOW_KEY;
            else if (!MSX_ANY_ON()) low = 0;
            if (low != drc_msx_low)
                msx_low_set(low);
        }
#endif
#ifndef GGSWAN_HOST
#ifdef GGSWAN_MSX
        if (!any)
#endif
        {
            uint16_t fast_off = drc_lookup_asm();
            if (fast_off) {
                drc_enter_setup_asm();
#ifdef GGSWAN_SF7000
                sf_port_a_plan(block_start);
#endif
                drc_enter(fast_off);
                if (drc_dispatch_post_asm())
                    continue;
                start = block_start;
                goto post_block_slow;
            }
        }
#endif
        pc = z80.pc;
        if (drc_flush_request) { drc_flush_request = 0; flush(); }
#ifdef GGSWAN_COLECO
        if (z80_nmi_pending) {
            pending_link = 0;
            z80_nmi_pending = 0;
            z80_nmi();
            drc_stat_irq++;
            drc_diag_irq_line = gg_current_line();
            continue;
        }
#endif
        if (z80.halted) {
            pending_link = 0;
            if (z80.irq && z80.iff1) { drc_stat_irq++; drc_diag_irq_line = gg_current_line(); interp_one(); continue; }
            z80.cycles = 0;   // (nothing to do up to the next event)
            continue;
        }
        if (z80.irq && z80.iff1) {
            pending_link = 0;
            uint16_t sp = z80.sp - 2;
            if (!z80.ei_pending && z80.im != 2 && STACK_OK(sp)) {
                // IM 1 with the stack in work RAM (the usual case): taken
                // here, the same as the interpreter's take_irq()
                z80.iff1 = z80.iff2 = 0;
                z80.r = (z80.r & 0x80) | ((z80.r + 1) & 0x7F);
                z80.sp = sp;
                PUSH_PC(sp);
                z80.pc = 0x38;
                z80.cycles -= 13;
                drc_stat_irq++;
                drc_diag_irq_line = gg_current_line();
                continue;
            }
            // interrupt: taken by the interpreter (or, just after EI,
            // the one instruction before it)
            if (!z80.ei_pending) { drc_stat_irq++; drc_diag_irq_line = gg_current_line(); }
            interp_one();
            continue;
        }
        // (no interrupt waiting: the instruction after EI needs nothing
        // special, an interrupt can only arrive after the block)
        z80.ei_pending = 0;
#ifdef GGSWAN_ZX
        // zxswan: the ROM's tape loader, with a tape: the block taken at
        // once (zx.c), on at 053Fh
        if (ZX_TAPE_TRAP(pc)) {
            pending_link = 0;
            zx_tape_trap();
            z80.cycles -= 200;
            continue;
        }
#endif
#ifdef GGSWAN_MSX
        // (C-BIOS's RAM test: its pages at once here too - 0.33 runs it
        // with SP already in RAM, as translated code, not interpreted)
        if (pc == drc_msx_ramtest_at && msx_ramtest()) {
            pending_link = 0;
            continue;
        }
#endif
        // work RAM C000-DFFF: translated blocks that check their bytes
        // (key RAM_KEY); the mirror and cartridge RAM: interpreter
#ifdef GGSWAN_SF7000
        // sfswan: all of it is RAM and translated; with the IPL at 0000h,
        // the interpreter (short: its long parts are the plugin's)
        uint8_t ram_code = 0;
        if (sf.rom_on || !SP_OK(z80.sp)) {
#elif defined(GGSWAN_MSX)
        // MSX1: BIOS and Cartridge ROM in 0000h-BFFFh are translated;
        // work RAM E000h-FFBFh uses self-checking RAM_KEY blocks (H.TIMI etc.);
        // C000h-DFFFh, FFC0h-FFFFh, empty slots (FDh), low RAM (FFh), and
        // code while page 3 != Slot 3 RAM stay interpreted.
        // (SP in low RAM: the blocks made for it, drc_msx_low; RAM code
        // then interpreted)
        // (patch 595: SP neither where the ordinary blocks want it nor in
        // the low RAM, in the cartridge's code: a block made for SP
        // anywhere, MSX_ANY_KEY - not linked from an exit that did not
        // ask for one)
        uint8_t ram_code = (pc >= 0xE000 && pc < 0xFFC0 && env.ram_blocks && !drc_msx_low);
        if (!any && !MSX_SP_HERE(z80.sp) && MSX_ANY_HERE(pc)) {
            any = 1;
            pending_link = 0;
        }
        if (!any && ((!ram_code && (pc >= 0xC000 || drc_st.msx_keys[pc >> 13] >= 0xFD)) || !MSX_SP_HERE(z80.sp))) {
#elif defined(GGSWAN_COLECO)
        // ColecoVision: BIOS (0000h-1FFFh) and ROM (8000h-FFFFh) are
        // translated; expansion (2000h-5FFFh) and RAM (6000h-7FFFh) are not
        uint8_t ram_code = 0;
        if ((pc >= 0x2000 && pc < 0x8000) || !SP_OK(z80.sp)) {
#else
        uint8_t ram_code = pc >= 0xC000 && pc < 0xDFC0;
        if ((pc >= 0xC000 && !ram_code) || (pc >= 0x8000 && pc < 0xC000 && (drc_st.keys[0] & 0x08))
                || !SP_OK(z80.sp)) {
#endif
            // code in RAM (it may change): interpreter. And any code
            // while the stack is not in the work RAM (SP_OK)
            pending_link = 0;
            drc_last_interp_pc = pc;
#ifdef GGSWAN_HOST
            { extern uint32_t hs_ram_pc[8192]; hs_ram_pc[pc & 8191]++; }
#endif
            interp_one();
            // (patch 589: the stack still out of the work RAM - the next
            // instructions here, SP_OUT_ON above)
            while (SP_OUT_ON()) {
                drc_last_interp_pc = z80.pc;
#ifdef GGSWAN_HOST
                { extern uint32_t hs_ram_pc[8192]; hs_ram_pc[z80.pc & 8191]++; }
#endif
                interp_one();
            }
            continue;
        }
        uint8_t bank = ram_code ? RAM_KEY : bank_key(pc);
#ifdef GGSWAN_MSX
        if (any)
            bank |= MSX_ANY_KEY;
#endif
        // 4-way: the four slots of the set of h
        uint16_t h0 = hash(pc, bank) & ~3;
        // L0 first (internal RAM, the same one DYN uses): pc, bank,
        // offset, code segment
        uint16_t *l0 = (uint16_t*) IRAM(L0_ENTRY(pc));
        uint16_t h = h0, off = 0;
        uint8_t i;
        if (l0[0] == pc && (uint8_t) l0[1] == bank) {
            off = l0[2];
            drc_entry[1] = l0[3];
            goto have_block;
        }
        for (i = 0; i < 4; i++, h++) {
            off = tw[(T_OFF / 2) + h];
            if (off && tw[(T_PC / 2) + h] == pc && tb[T_BANK + h] == bank)
                break;
        }
        if (i == 4) {
#ifdef GGSWAN_HOST
            host_miss(1);
#endif
            // a free slot of the set, or replace one in turn
            for (h = h0; h < h0 + 4 && tw[(T_OFF / 2) + h]; h++) {}
            if (h == h0 + 4)
                h = h0 + (victim++ & 3);
            off = translate(pc, bank, h);
        }
        if (off == DRC_NOT_TRANSLATED) {
            // (repeated instructions, LDIR, OTIR...: all their turns here)
            pending_link = 0;
            drc_last_interp_pc = pc;
#ifdef GGSWAN_ZX
            if (zx_block_copy(pc, 1))
                continue;
#endif
            do interp_one();
            while (z80.pc == pc && z80.cycles > 0 && !z80_break && !z80.halted
                   && !(z80.irq && z80.iff1) && !drc_flush_request);
#ifdef GGSWAN_MSX
            // (patch 595: a block for SP anywhere would start with what it
            // may not hold - a PUSH, a port: the interpreter from here
            // until SP is back, as before those blocks. Code that goes
            // POP / OUT / POP / OUT would come here for every OUT.)
            if (any)
                while (SP_OUT_ON())
                    interp_one();
#endif
            continue;
        }
        drc_entry[1] = DRC_CODE_SEG + ((uint16_t) tb[T_CODE + h] << 12);
        l0[0] = pc; l0[1] = bank; l0[2] = off; l0[3] = drc_entry[1];
    have_block:
        if (pc == 0x38) {
            fast38_off = off; fast38_seg = drc_entry[1]; fast38_bank = bank;
        }
        // the previous block can jump straight here from now on
        if (pending_link && !drc_no_links) {
            // (a guarded exit has "cmp byte [key], bank; jne X" just before
            // L; any other has "jle X" there, or "jg target" once linked
            // short; an unlinked one has "jmp X" (EBh) at L; a way of an
            // inline cache has NOPs before L)
            const uint8_t __far *g = MK_FP(pending_seg, pending_link - 2);
            if (g[0] == 0x7E) {
                if (g[2] == 0xEB && !ic_link(pending_seg, pending_link, pc, drc_entry[1], off, bank))
                    link_patch(pending_seg, pending_link, drc_entry[1], off, 0, bank);
            } else if (g[0] == 0x75) {
#ifdef GGSWAN_MSX
                // (the guard looks at the page's key, which has no MSX_ANY_KEY)
                link_patch(pending_seg, pending_link, drc_entry[1], off, 1, any ? (uint8_t) (bank & (uint8_t) ~MSX_ANY_KEY) : bank);
#else
                link_patch(pending_seg, pending_link, drc_entry[1], off, 1, bank);
#endif
            } else if (g[2] == 0xEB) {
                // (a way of a RET / JP (HL) exit's inline cache, drc.c
                // exit_reg: NOPs before its jump; ic_link checks the rest)
                ic_link(pending_seg, pending_link, pc, drc_entry[1], off, bank);
            }
        }
        pending_link = 0;
        start = z80.cycles > 30000 ? 30000 : (int16_t) z80.cycles;
        drc_st.cycles = start;
        block_start = start;
        // the line routine at the exits (LINE stub): left = left_base +
        // [cycles], as drc_cycles_left
        int32_t lb = z80.cycles - start;
        drc_st.left_base = (int16_t) lb;
        drc_st.fl_off = drc_no_fast || drc_check || gg_every_line || lb > 30000
            || z80_break || drc_flush_request;
#ifdef GGSWAN_SG1000
        drc_st.fl_off = 1;   // (no line interrupts: nothing for the routine)
#endif
        if (drc_check) {
            io_before = drc_stat_helper[1] + drc_stat_helper[2] + drc_stat_helper[3] + drc_stat_helper[4];
            check_begin();
        }
#ifdef GGSWAN_HOST
        host_trace(pc, z80.b, z80.h << 8 | z80.l);
#endif
        in_block = 1;
#ifdef GGSWAN_SF7000
        sf_port_a_plan(start);
#endif
        prof_phase = PROF_CODE;
        drc_enter(off);
#ifndef GGSWAN_HOST
    post_block_slow:
#endif
        while (drc_st.reason) {
            drc_entry[1] = drc_st.cur_seg;   // (blocks may jump far)
            drc_helper();
            prof_phase = PROF_CODE;
            drc_enter(drc_st.resume);
        }
        drc_map_sync();
        drc_entry[1] = drc_st.cur_seg;
        uint8_t ram_failed = drc_st.ram_fail;
        if (drc_st.ram_fail) {
            // a block in RAM whose code changed (at z80.pc; entered from
            // here, a link or DYN): the interpreter from now on
            uint16_t marker = DRC_NOT_TRANSLATED;
            uint16_t f0 = hash(z80.pc, RAM_KEY) & ~3;
            drc_st.ram_fail = 0;
            for (uint16_t f = f0; f < f0 + 4; f++)
                if (tw[(T_PC / 2) + f] == z80.pc && tb[T_BANK + f] == RAM_KEY)
                    psram_write(DRC_CODE_BANKS, T_OFF + f * 2, (const uint8_t*) &marker, 2);
            // DYN may know it: its L0 entry (one for each address) goes.
            // The whole L0 was emptied here: Shinobi jumps through RAM
            // (D103h: JP nn, the frame interrupt's routine, another one
            // every frame), the block of that JP is linked from the ROM
            // and finds its bytes changed every other frame: 6000 cycles
            // of REP STOSW each time, and the L0 to fill again
            {
                uint16_t *e = (uint16_t*) IRAM(L0_ENTRY(z80.pc));
                if (e[0] == z80.pc && (uint8_t) e[1] == RAM_KEY)
                    e[0] = 0xFFFF;
            }
#ifdef GGSWAN_HOST
            { extern uint32_t hs_ram_fail; hs_ram_fail++; }
#endif
        }
        prof_phase = PROF_DISPATCH;
        in_block = 0;
        if (remapped) {
            remapped = 0;
            drc_st.cycles = remap_saved + (drc_st.cycles - DRC_REMAP_CYC);
        } else if (drc_st.link) {
            pending_link = drc_st.link;
            pending_seg = drc_entry[1];
        } else {
            drc_stat_nolink++;
#ifdef GGSWAN_HOST
            { extern void hs_nolink_pc(uint16_t, int16_t); hs_nolink_pc(z80.pc, drc_st.cycles); }
            { extern uint32_t hs_nolink_kind[8]; uint8_t a = pc >> 14, b = z80.pc >> 14;
              hs_nolink_kind[b >= 3 ? 3 : (a == b ? 0 : (b == 0 ? 1 : 2))]++; }
#endif
        }
        drc_stat_dispatch++;
        // (blocks that used helpers are not checked: running their I/O
        // twice would not give the same results)
        // (nor blocks in RAM that found their code changed: they ran
        // nothing, the interpreter goes on from there)
        if (drc_check && !ram_failed
#ifdef GGSWAN_COLECO
            && !(env.cv_hle && (cv_hle_entry(pc) || (env.cv_writer && pc == env.cv_writer)))
#endif
#ifdef GGSWAN_MSX
            && !(drc_msx_hle && msx_hle_entry(pc))
#endif
            && io_before == drc_stat_helper[1] + drc_stat_helper[2] + drc_stat_helper[3] + drc_stat_helper[4])
            check_end(pc, start - drc_st.cycles);
        z80.cycles -= (int32_t) start - drc_st.cycles;   // (in 32 bits: drc_dispatch_post_asm)
    }
#ifdef GGSWAN_MSX
    msx_drc_sync_out();
#endif
#ifdef GGSWAN_COLECO
    cv_drc_sync_out();
#endif
    run_pc = z80.pc;
    prof_phase = PROF_OTHER;
    return z80.cycles;
}
