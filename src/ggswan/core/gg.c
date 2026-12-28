/**
 * ggswan - Game Gear emulator for the WonderSwan (nileswan)
 * The Game Gear machine.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <stdint.h>
#include <string.h>
#include "gg.h"
#ifdef GGSWAN_SF7000
#include "sf7000.h"
#endif
#ifdef GGSWAN_MSX
#include "msx.h"
#endif
#include "z80.h"
#ifdef GGSWAN_ZX
#include "zx.h"
#endif

gg_t gg;
#ifdef GGSWAN_ZX
/*
 * zxswan: the Spectrum is core/zx.c; what the plugin (ws/main.c) and the
 * recompiler (ws/drc_rt.c) find here of the machine is gg (the keys, the
 * frames), the CPU's hooks, a frame at a time (no events inside it: the
 * INT at its start is zx.c's), and the memory (zx.c's 64 KiB).
 */
uint8_t gg_view_x = 16, gg_view_y = 24;
int32_t (*gg_cpu_run)(int32_t cycles) = z80_run;
int32_t (*gg_cpu_left)(void);
uint8_t gg_every_line;
const uint8_t GGFAR *gg_slot[3];

void gg_init(uint16_t rom_banks) {
    gg.rom_banks = rom_banks;
    z80_init();
    gg_reset();
}
void gg_reset(void) {
    zx_reset();
    gg.frame = 0;
}
uint16_t gg_current_line(void) {
    uint16_t l = (uint16_t) (zx_now() / ZX_LINE_T);
    return l < ZX_LINES ? l : ZX_LINES - 1;
}
int32_t gg_line_event(int32_t left) {
    (void) left;
    return -1;
}
int16_t gg_fast_line(int16_t left) {
    (void) left;
    return 0;
}
void gg_run_frame(void) {
    zx_run_frame();
    gg.frame++;
    gg_platform_frame_end();
}
const uint8_t GGFAR *z80_read_span(uint16_t a, uint16_t *len) {
    *len = a ? (uint16_t) (0u - a) : 0xFFFF;
    return zx_mem + a;
}
uint32_t sf_clock(void) {
    return 0;
}
void sf_map_changed(void) {
}
void gg_remap(void) {
}
#else
#if defined(GGSWAN_SMS) || defined(GGSWAN_SG1000)
#ifdef GGSWAN_SF7000
// (sfswan: Disk BASIC's text is 38 columns of 6 pixels from the 20th, and
// what happens is at the bottom of its 24 lines: the view starts there)
uint8_t gg_view_x = 20, gg_view_y = 48;
#else
uint8_t gg_view_x = 16, gg_view_y = 24;
#endif
#endif
// the CPU core: the interpreter, or the recompiler's z80_run equivalent
int32_t (*gg_cpu_run)(int32_t cycles) = z80_run;
const uint8_t GGFAR *gg_slot[3];
#ifndef GGSWAN_MSX
static uint8_t GGFAR *cart_ram;   // at $8000 when enabled, else NULL
#endif
// the first KiB of the ROM (always visible at $0000: interrupt vectors)
#ifdef __ia16__
// (WonderSwan: in the free internal RAM, see ws/main.c "IRAM layout")
#define rom_first_kb ((uint8_t*) 0xEC00)
#else
static uint8_t rom_first_kb[0x400] __attribute__((unused));
#endif

/* === Memory === */

#ifdef GGSWAN_SG1000
// sgswan: 8 KiB of RAM at 2000h-3FFFh (the "8kB RAM adapter" some later
// games were sold with, in place of that part of the ROM), or NULL
static uint8_t GGFAR *sg_low_ram __attribute__((unused));
#endif

#ifndef GGSWAN_MSX
static void map_slot(uint8_t slot) {
    // on some platforms slot 2 and the cartridge RAM share one window: while
    // the cartridge RAM is enabled, slot 2 is not mapped
    if (slot == 2 && (gg.mapper[0] & 0x08))
        return;
#ifdef GGSWAN_COLECO
    if (slot == 2 && gg.rom_banks > 2) {
        gg_slot[2] = gg_platform_cv_bank(gg.cv_bank);
        return;
    }
    // (MegaCart: 8000h-BFFFh is the last bank, kept apart from the banks
    // seen at C000h-FFFFh: the platform's slot 1 window is theirs)
    if (slot == 1 && gg.rom_banks > 2) {
        gg_slot[1] = gg_platform_cv_fixed();
        return;
    }
#endif
    uint16_t bank = gg.mapper[1 + slot];
#ifndef GGSWAN_SG1000   // (no mapper: a short ROM is not there again)
    if (gg.rom_banks)
        bank %= gg.rom_banks;
#endif
    gg_slot[slot] = gg_platform_bank(slot, bank);
}

static void map_cart_ram(void) {
#ifdef GGSWAN_COLECO
    // ColecoVision: no cartridge RAM; slot 2 holds C000h-FFFFh of the ROM
    map_slot(2);
    cart_ram = 0;
    return;
#elif defined(GGSWAN_SG1000)
    /*
     * sgswan: no mapper register. The memory after a ROM of 32 KiB or
     * less, 8000h-BFFFh, is RAM: where the cartridges with their own have
     * it (The Castle, 8 KiB). The platform's bank for slot 2 is memory
     * that can be written (the ROM's 64 KiB, FFh after the ROM), and the
     * recompiler reads it as it reads the ROM.
     */
    map_slot(2);
    cart_ram = gg.rom_banks <= 2 ? (uint8_t GGFAR*) gg_slot[2] : 0;
    return;
#endif
    // $FFFC bit 3: cartridge RAM at $8000 (bit 2: which 16 KiB page)
    if (gg.mapper[0] & 0x08) {
        cart_ram = gg_platform_cart_ram((gg.mapper[0] >> 2) & 1);
    } else {
        cart_ram = 0;
        map_slot(2);
    }
}
#endif

#ifdef GGSWAN_SF7000
/*
 * sfswan: the SF-7000's memory is 64 KiB of RAM, with the IPL read (not
 * written: a write goes to the RAM behind it, which is how the disk's
 * loader fills 0000h up) at 0000h-3FFFh while the 8255's PC6 is low. No
 * cartridge, no slots.
 */
static uint32_t sf_frame_base;   // cycles of the frames run since the reset
static uint16_t frame_pos(void);
uint32_t sf_clock(void) {
    return sf_frame_base + frame_pos();
}
void sf_map_changed(void) {
    gg_platform_map_changed();
}
uint8_t z80_read(uint16_t a) {
    if (sf.rom_on && a < 0x4000) {
        a &= 0x1FFF;
        return a < sf_ipl_size ? sf_ipl[a] : 0xFF;
    }
    return sf_ram[a];
}
const uint8_t GGFAR *z80_read_span(uint16_t a, uint16_t *len) {
    if (sf.rom_on && a < 0x4000) {
        a &= 0x1FFF;
        if (a < sf_ipl_size) {
            *len = sf_ipl_size - a;
            return sf_ipl + a;
        }
        static const uint8_t ff = 0xFF;
        *len = 1;
        return &ff;
    }
    *len = a ? (uint16_t) (0u - a) : 0xFFFF;
    return sf_ram + a;
}
void z80_write(uint16_t a, uint8_t v) {
    // (a byte it has already is not a write over translated code: patch
    // 565, zx.c)
    if (sf_ram[a] == v)
        return;
    sf_ram[a] = v;
    if (sf_cmap && sf_cmap[a >> 4])
        gg_platform_code_write(a);
}
#elif defined(GGSWAN_MSX)
/* MSX1 memory bus (z80_read, z80_read_span, z80_write) lives in core/msx.c */
#elif defined(GGSWAN_COLECO)
/*
 * ColecoVision memory map (standard 32 KiB cartridge):
 *   0000h-1FFFh  8 KiB BIOS (slot 0, first 8 KiB)
 *   2000h-5FFFh  expansion area (open bus, reads FFh)
 *   6000h-7FFFh  1 KiB work RAM, mirrored 8 times
 *   8000h-BFFFh  cartridge ROM low 16 KiB (slot 1)
 *   C000h-FFFFh  cartridge ROM high 16 KiB (slot 2)
 */
__attribute__((weak)) const uint8_t GGFAR *gg_platform_cv_bank(uint8_t bank) {
    return gg_platform_bank(2, bank);
}
__attribute__((weak)) const uint8_t GGFAR *gg_platform_cv_fixed(void) {
    return gg_platform_bank(1, 1);
}

void cv_megacart_bank(uint8_t bank) {
    bank &= (uint8_t) (gg.rom_banks - 1);
    if (bank == gg.cv_bank)
        return;
    gg.cv_bank = bank;
    gg_slot[2] = gg_platform_cv_bank(bank);
}

uint8_t z80_read(uint16_t a) {
    if (a < 0x2000)
        return gg_slot[0][a];
    if (a < 0x6000)
        return 0xFF;
    if (a < 0x8000)
        return gg_ram[a & 0x03FF];
    if (a < 0xC000)
        return gg_slot[1][a & 0x3FFF];
    if (a >= 0xFFC0 && gg.rom_banks > 2)
        cv_megacart_bank((uint8_t) (a & 0x3F));
    return gg_slot[2][a & 0x3FFF];
}

const uint8_t GGFAR *z80_read_span(uint16_t a, uint16_t *len) {
    if (a < 0x2000) {
        *len = 0x2000 - a;
        return gg_slot[0] + a;
    }
    if (a < 0x6000) {
        static const uint8_t ff = 0xFF;
        *len = 1;
        return &ff;
    }
    if (a < 0x8000) {
        *len = 0x0400 - (a & 0x03FF);
        return gg_ram + (a & 0x03FF);
    }
    *len = 0x4000 - (a & 0x3FFF);
    if (a < 0xC000)
        return gg_slot[1] + (a & 0x3FFF);
    return gg_slot[2] + (a & 0x3FFF);
}

void z80_write(uint16_t a, uint8_t v) {
    if ((a & 0xE000) == 0x6000)
        gg_ram[a & 0x03FF] = v;
    // MegaCart: the cartridge port has no write line, so a write in
    // FFC0h-FFFFh selects the bank as a read does (Super UWOL: LD (HL),n
    // with HL = FFFDh, FFFEh); the other writes outside 6000h-7FFFh (BIOS,
    // expansion, ROM) are ignored
    else if (a >= 0xFFC0 && gg.rom_banks > 2)
        cv_megacart_bank((uint8_t) (a & 0x3F));
}
#else
uint8_t z80_read(uint16_t a) {
    if (a >= 0xC000)
        return gg_ram[a & 0x1FFF];
    if (a < 0x0400 && !gg.codemasters) {
        // the first KiB is always bank 0 (interrupt vectors)
        return rom_first_kb[a];
    }
    if (a >= 0x8000 && cart_ram)
        return cart_ram[a & 0x3FFF];
    return gg_slot[a >> 14][a & 0x3FFF];
}

// for the translator (drc.c): the bytes z80_read gives from a on, up to
// the end of what one pointer covers (*len bytes, at least 1)
const uint8_t GGFAR *z80_read_span(uint16_t a, uint16_t *len) {
    if (a >= 0xC000) {
        *len = 0x2000 - (a & 0x1FFF);
        return gg_ram + (a & 0x1FFF);
    }
    if (a < 0x0400 && !gg.codemasters) {
        *len = 0x0400 - a;
        return rom_first_kb + a;
    }
    *len = 0x4000 - (a & 0x3FFF);
    if (a >= 0x8000 && cart_ram)
        return cart_ram + (a & 0x3FFF);
    return gg_slot[a >> 14] + (a & 0x3FFF);
}

void z80_write(uint16_t a, uint8_t v) {
    if (a >= 0xC000) {
        gg_ram[a & 0x1FFF] = v;
#ifndef GGSWAN_SG1000   // (no mapper: plain RAM, like the rest)
        if (a >= 0xFFFC && !gg.codemasters) {
            uint8_t r = a - 0xFFFC;
            gg.mapper[r] = v;
            if (r == 0)
                map_cart_ram();
            else
                map_slot(r - 1);
        }
#endif
        return;
    }
#ifdef GGSWAN_SG1000
    if (sg_low_ram && (a & 0xE000) == 0x2000) {
        sg_low_ram[a & 0x1FFF] = v;
        return;
    }
#endif
#ifdef GGSWAN_SMS
    // the Codemasters mapper: the bank of each slot written at its start
    if (gg.codemasters && !(a & 0x3FFF)) {
        gg.mapper[1 + (a >> 14)] = v;
        map_slot(a >> 14);
        return;
    }
#endif
    if (a >= 0x8000 && cart_ram)
        cart_ram[a & 0x3FFF] = v;
    // writes to ROM are ignored
}
#endif   // (not GGSWAN_SF7000)

/// Recompute the slot pointers from the mapper registers (after a
/// restore, or when the platform needs the mapping again).
void gg_remap(void) {
#ifdef GGSWAN_MSX
    msx_remap_after_load();
#else
    for (uint8_t s = 0; s < 3; s++)
        map_slot(s);
    map_cart_ram();
#endif
}

/* === VDP === */

// The sprite collision flag (status bit 5), worked out by the platform
// once a frame, when the frame interrupt is requested (the recompiler
// reads the status without coming to C). smsswan's at first; ggswan's from
// patch 149: Batman Returns hits nothing without it (IN A,(BFh) / AND 20h
// at 1754h)
#ifndef GGSWAN_SG1000
// (only for the games that look at it: the check takes some 3500 cycles a
// frame in Sonic, 8% of it. Looked for in the 8 bytes after a status
// read: AND n with bit 5, or BIT 5,A)
#define SPRITE_STATUS() (gg.coll_used ? gg_platform_sprite_status() : 0)
// (bit 5 of A tested in the 8 bytes from a: AND n with it, or BIT 5,A)
static uint16_t coll_scanned;
static uint8_t coll_map[4];
// (how many times the ROM has been searched since the reset: a program
// that keeps the status with another bank mapped every time would be
// searched again every time, a third of a second each - no more than 8)
static uint8_t coll_scans;
static uint8_t coll_test_at(uint16_t a) {
    for (uint8_t k = 0; k < 8; k++) {
        uint8_t b = z80_read(a + k), n = z80_read(a + k + 1);
        if ((b == 0xE6 && (n & 0x20) && n != 0xFF) || (b == 0xCB && n == 0x6F))
            return 1;
    }
    return 0;
}
void gg_status_read_at(uint16_t pc) {
    if (gg.coll_used)
        return;
    if (coll_test_at(pc)) {
        gg.coll_used = 1;
        return;
    }
    // The status kept for later (LD (nn),A in those 8 bytes): tested
    // where it is read back? LD A,(nn) followed by the test, or LD HL,nn
    // and BIT 5,(HL), anywhere in the ROM as it is mapped now. Once for
    // each address and current mapping (a reader may be in another bank).
    for (uint8_t k = 0; k < 8; k++) {
        if (z80_read(pc + k) != 0x32)
            continue;
        uint8_t lo = z80_read(pc + k + 1), hi = z80_read(pc + k + 2);
        uint16_t nn = lo | (hi << 8);
        if (nn < 0xC000)
            continue;
        // C000h and E000h refer to the same 8 KiB work RAM.
        nn |= 0x2000;
        if (nn == coll_scanned && !memcmp(coll_map, gg.mapper, sizeof coll_map))
            continue;
        if (coll_scans >= 8)
            continue;
        coll_scans++;
        coll_scanned = nn;
        memcpy(coll_map, gg.mapper, sizeof coll_map);
        uint16_t left = 0;
        const uint8_t GGFAR *src = 0;
        for (uint16_t a = 0; a < 0xBFF0; a++) {
            if (!left) src = z80_read_span(a, &left);
            uint8_t b = *src++;
            --left;
            if ((b != 0x3A && b != 0x21) || z80_read(a + 1) != lo ||
                (z80_read(a + 2) & 0xDF) != (hi & 0xDF))
                continue;
            if (b == 0x3A ? coll_test_at(a + 3)
                          : (z80_read(a + 3) == 0xCB && z80_read(a + 4) == 0x6E)) {
                gg.coll_used = 1;
                return;
            }
        }
    }
}
#elif defined(GGSWAN_SG_STAT_LAZY)
/*
 * sgswan, cvswan (patch 518): the sprites' bits of the status - two over
 * each other, a fifth on a line - only for a program that may look at
 * them. gg.coll_used is 0 at the start and stays 0 while every read of the
 * status met so far is shown to throw bits 0-6 away (sg_stat.inc follows
 * the code after it):
 *   - an IN A,(n) in the program's own code: asked once, when the
 *     recompiler translates it (drc.c) or the interpreter runs it
 *     (vdp_read_status below);
 *   - a routine that reads it for its callers (IN A,(n) / RET: the
 *     ColecoVision BIOS's READ_REGISTER, and the end of FILL_VRAM, which
 *     leaves the status in A): asked about where it returns to, each time
 *     that is a place not known yet (sg_status_unused_now), with the
 *     Z80's stack to go back through the callers that only pass A on.
 * The first read not shown so sets gg.coll_used for good, with this
 * frame's bits put in before that read has them. Any other way to read
 * the status (IN r,(C), INI, code in RAM) sets it too.
 * Donkey Kong, Burgertime, Congo Bongo, Gyruss, BC's Quest for Tires and
 * Star Force never look: the ColecoVision ones store the byte at 73C5h,
 * which nothing reads, or test bit 7 alone. A tenth of Donkey Kong's
 * frame went on working the bits out.
 */
#define SPRITE_STATUS() (gg.coll_used ? sg_sprite_status() : 0)
uint8_t sg_stat_from_drc;
// the code at a never changes: ROM (not a MegaCart's bank, C000h up)
static uint8_t stw_fixed(uint16_t a) {
#ifdef GGSWAN_COLECO
    return a < 0x2000 || (a >= 0x8000 && (a < 0xC000 || gg.rom_banks <= 2));
#else
    return a < 0xC000 && !(sg_low_ram && (a & 0xE000) == 0x2000) && !(a >= 0x8000 && cart_ram);
#endif
}
// (not z80_read: on a MegaCart a read of FFC0h-FFFFh changes the bank)
static uint8_t stw_rd(uint16_t a) {
    uint16_t n;
    return *z80_read_span(a, &n);
}
#ifdef GGSWAN_COLECO
// the place of the first byte v among the n at p, n when there is none
static uint16_t stw_find(const uint8_t GGFAR *p, uint16_t n, uint8_t v) {
#ifdef __ia16__
    uint16_t left = n;
    if (!n)
        return 0;
    __asm__ volatile (
        "pushw %%es\n\t"
        "lesw %[p], %%di\n\t"
        "cld\n\t"
        "repne scasb\n\t"
        "je 1f\n\t"
        "movw $-1, %%cx\n\t"
    "1:\n\t"
        "popw %%es\n\t"
        : "+c" (left)
        : [p] "m" (p), "a" (v)
        : "di", "cc"
    );
    return left == 0xFFFF ? n : (uint16_t) (n - left - 1);
#else
    uint16_t k = 0;
    while (k < n && p[k] != v)
        k++;
    return k;
#endif
}
#define STW_REF_OP(o) ((o) == 0x3A || (o) == 0x2A || (o) == 0x21 || (o) == 0x11 || (o) == 0x01 || (o) == 0x31 \
    || (o) == 0x4B || (o) == 0x5B || (o) == 0x6B || (o) == 0x7B)
// 1 when an instruction of the fixed code may have the byte of RAM at nn
// for its address: LD A,(nn), LD HL,(nn), LD rr,nn, LD rr,(nn) - the two
// bytes of nn, or of another address of the same byte, after one of those
// opcodes. Twice at most for a game: all of the ROM is read
static uint8_t stw_ref(uint16_t nn) {
    static uint16_t was[2];
    static uint8_t res[2], n;
    for (uint8_t k = 0; k < n; k++)
        if (was[k] == nn)
            return res[k];
    if (n == 2)
        return 1;
    uint8_t r = 0, lo = (uint8_t) nn, hi = (uint8_t) (nn >> 8);
    uint8_t mm = 0xE3, mv = (uint8_t) (0x60 | (hi & 0x03));    // (1 KiB of RAM, eight times from 6000h)
    if ((hi & 0xE0) != 0x60) { mm = 0xFF; mv = hi; }
    if (gg.rom_banks > 2)
        r = 1;      // (a MegaCart: the banks not in view are not read)
    // the fixed code (stw_fixed): the BIOS, 0000h-1FFFh, and the cartridge,
    // 8000h-FFFFh (between them nothing, a byte at a time, and the RAM)
    for (uint8_t part = 0; part < 2 && !r; part++) {
        uint16_t a = part ? 0x8000 : 0x0000, end = part ? 0x0000 : 0x2000;
        uint8_t b0 = 0, b1 = 0;     // the two bytes before
        do {
            uint16_t left;
            const uint8_t GGFAR *src = z80_read_span(a, &left);
            if (left > (uint16_t) (end - a))
                left = (uint16_t) (end - a);
            // a byte at a time (b0 and b1 the two before it: at the start
            // the end of the stretch before) while b1 is the low byte or
            // the stretch has just begun; otherwise on to the next low byte
            uint16_t k = 0;
            while (k < left && !r) {
                uint8_t b = src[k];
                if (b1 == lo && (b & mm) == mv && STW_REF_OP(b0))
                    r = 1;
                b0 = b1; b1 = b; k++;
                if (k >= 2 && k < left && b1 != lo) {
                    k += stw_find(src + k, (uint16_t) (left - k), lo);
                    if (k < left) k++;      // (src[k] was the low byte: it is b1 now)
                    b0 = src[k - 2]; b1 = src[k - 1];
                }
            }
            a += left;
        } while (a != end && !r);
    }
    was[n] = nn; res[n] = r; n++;
    return r;
}
#endif
#define STW_RD(a) stw_rd(a)
#define STW_FIXED(a) stw_fixed(a)
#ifdef GGSWAN_COLECO
#define STW_STATUS(n) (((n) & 0xE1) == 0xA1)
#else
#define STW_STATUS(n) (((n) & 0xC1) == 0x81)
#endif
// A copy of the status in memory is a copy that can be read, but for one
// byte: 73C5h, where the ColecoVision's programs keep it for the BIOS
// (VDP_STATUS_BYTE; Donkey Kong, Burgertime and Congo Bongo fill it and
// have no instruction with its address) - when no instruction of the
// fixed code has that address. One that reads it through a pointer worked
// out is not seen.
#ifdef GGSWAN_COLECO
#define STW_REF(nn) (((nn) & 0xE3FF) != 0x63C5 || stw_ref(nn))
#else
#define STW_REF(nn) 1
#endif
#ifdef SG_STAT_WHY
// (sgtest, cvtest built with -DSG_STAT_WHY: why a read is taken as one that looks at the bits)
#include <stdio.h>
#define STW_NO(at, why) do { fprintf(stderr, "status: %s at %04X\n", why, at); return 0; } while (0)
#endif
#include "sg_stat.inc"
// What the walks found, kept: the places from which it is never looked at
// (st_place, the last ST_PLACES), and the places whose code hands the
// status on to its caller untouched (st_pass, with the words it takes off
// the stack first). A program has a dozen places or two; one with many
// more than are kept has them walked again and again, and after ST_WALKS
// walks the bits are worked out: a walk can take as long as two of the
// console's frames
#define ST_PLACES 40
#define ST_PASSES 8
#define ST_WALKS  120
#define ST_LEVELS 4     // walks for one read: the code after it and three callers
static uint16_t st_place[ST_PLACES];
static uint16_t st_pass[ST_PASSES];
static uint8_t st_pass_k[ST_PASSES];
static uint8_t st_place_n, st_place_i, st_pass_n, st_pass_i, st_walks;
static uint8_t st_place_is(uint16_t pc) {
    for (uint8_t k = 0; k < st_place_n; k++)
        if (st_place[k] == pc)
            return 1;
    return 0;
}
static void st_place_add(uint16_t pc) {
    st_place[st_place_i] = pc;
    if (++st_place_i == ST_PLACES) st_place_i = 0;
    if (st_place_n < ST_PLACES) st_place_n++;
}
// the walk from pc, or what it found the last time: 0 looked at, 1 never,
// 2 handed on to the caller after *pass words
static uint8_t st_walk(uint16_t pc, uint8_t *pass) {
    if (st_place_is(pc))
        return 1;
    for (uint8_t k = 0; k < st_pass_n; k++)
        if (st_pass[k] == pc) {
            *pass = st_pass_k[k];
            return 2;
        }
    if (st_walks == ST_WALKS) {
#ifdef SG_STAT_WHY
        fprintf(stderr, "status: more places than are kept, at %04X\n", pc);
#endif
        return 0;
    }
    st_walks++;
    if (!stw_dead(pc, pass))
        return 0;
    if (*pass == STW_NOPASS) {
        st_place_add(pc);
        return 1;
    }
    st_pass[st_pass_i] = pc; st_pass_k[st_pass_i] = *pass;
    if (++st_pass_i == ST_PASSES) st_pass_i = 0;
    if (st_pass_n < ST_PASSES) st_pass_n++;
#ifdef SG_STAT_WHY
    fprintf(stderr, "status: handed on to the caller from %04X, after %u words\n", pc, *pass);
#endif
    return 2;
}
uint8_t sg_status_unused_at(uint16_t pc) {
    uint8_t pass;
    // (the recompiler asks again for every block the instruction is in)
    return st_walk(pc, &pass);
}
uint8_t sg_status_unused_now(uint16_t pc, uint16_t sp, uint8_t *always) {
    for (uint8_t level = 0; level < ST_LEVELS; level++) {
        uint8_t pass;
        uint8_t r = st_walk(pc, &pass);
        if (r != 2) {
            *always = r && !level;
            return r;
        }
        // (the caller: its address after the words this code takes off)
        sp += 2 * pass;
        pc = (uint16_t) (stw_rd(sp) | ((uint16_t) stw_rd((uint16_t) (sp + 1)) << 8));
        sp += 2;
    }
    *always = 0;
    return 0;
}
void sg_status_wanted(void) {
    if (gg.coll_used)
        return;
    gg.coll_used = 1;
    if (gg.vdp.status & 0x80) {
        // (the frame's interrupt has been asked for and the status not read since: as VBL_STATUS)
        uint8_t s = sg_sprite_status();
        if (gg.vdp.status & 0x40)
            s &= 0x20;
        gg.vdp.status |= s;
    }
}
// a read of the status by the interpreter - an instruction it runs for a
// block (drc.c: the IN before a RET), code in RAM: z80.pc is after it
static void sg_stat_interp(void) {
    uint16_t pc = z80.pc, from = pc, sp = z80.sp;
    uint8_t always;
    if (!stw_fixed((uint16_t) (pc - 2)) || stw_rd((uint16_t) (pc - 2)) != 0xDB) {
#ifdef SG_STAT_WHY
        fprintf(stderr, "status: read by code that can change, or not by IN A,(n), before %04X\n", pc);
#endif
        sg_status_wanted();     // (code that can change; IN r,(C), INI and the like: not followed)
        return;
    }
    if (stw_rd(pc) == 0xC9) {   // (RET next: a routine that reads it for others - where it goes back to)
        from = (uint16_t) (stw_rd(sp) | ((uint16_t) stw_rd((uint16_t) (sp + 1)) << 8));
        sp += 2;
    }
#if defined(SG_STAT_WHY) && SG_STAT_WHY > 1
    fprintf(stderr, "status: read %04X %04X frame %lu\n", pc, from, (unsigned long) gg.frame);
#endif
    if (!sg_status_unused_now(from, sp, &always)) {
#ifdef SG_STAT_WHY
        fprintf(stderr, "status: the read before %04X, going on at %04X\n", pc, from);
#endif
        sg_status_wanted();
    }
}
#else
#define SPRITE_STATUS() sg_sprite_status()
#endif

#ifdef GGSWAN_SMS
static void vdp_mode_update(void);
#endif

// the start of the vertical blank: the frame interrupt flag, and what the
// sprites of the frame did
#ifdef GGSWAN_COLECO
// ColecoVision: VDP drives /NMI on the rising edge of (status bit 7 && R1 bit 5)
#define VBL_STATUS() do { \
        uint8_t prev_ = gg.vdp.status; \
        uint8_t s_ = SPRITE_STATUS(); \
        if (prev_ & 0x40) \
            s_ &= 0x20; \
        gg.vdp.status = prev_ | 0x80 | s_; \
        if (!(prev_ & 0x80) && (gg.vdp.reg[1] & 0x20)) { \
            z80_nmi_pending = 1; \
            z80_break = 1; \
        } \
    } while (0)
#elif defined(GGSWAN_SG1000)
// (the fifth sprite's number stays the first one found until the status
// is read; the overlap flag adds up)
#define VBL_STATUS() do { \
        uint8_t s_ = SPRITE_STATUS(); \
        if (gg.vdp.status & 0x40) \
            s_ &= 0x20; \
        gg.vdp.status |= 0x80 | s_; \
    } while (0)
#else
#define VBL_STATUS() do { \
        uint8_t s_ = 0x80; \
        if (gg.coll_used) \
            s_ |= gg_platform_sprite_status(); \
        gg.vdp.status |= s_; \
    } while (0)
#endif

static inline void update_irq(void) {
#ifdef GGSWAN_COLECO
    // ColecoVision: VDP drives /NMI (wired in CV2), not /INT
    z80.irq = 0;
#else
    if (((gg.vdp.status & 0x80) && (gg.vdp.reg[1] & 0x20))
            || (gg.vdp.line_pending && GG_LINE_IRQ))
        z80.irq = 1;
    else
        z80.irq = 0;
#endif
}

static uint8_t vdp_read_data(void) {
    gg_platform_vram_sync_at(gg.vdp.addr & 0x3FFF);   // (tile writes the platform deferred)
    uint8_t v = gg.vdp.read_buffer;
    gg.vdp.read_buffer = gg_vram[gg.vdp.addr & 0x3FFF];
    gg.vdp.addr = (gg.vdp.addr + 1) & 0x3FFF;
    gg.vdp.latch_full = 0;
    return v;
}

static void vdp_write_data(uint8_t v) {
    gg.vdp.latch_full = 0;
#ifdef GGSWAN_SG1000
    // TMS9918A: no color RAM, the byte goes to VRAM whatever the code. The
    // platform hears of the bytes that change (it marks what to draw again)
    {
        uint16_t va = gg.vdp.addr & 0x3FFF;
        if (gg_vram[va] != v) {
            GG_VRAM_STORE(va, v);
            gg_platform_vram_write(va, v);
        }
        gg.vdp.read_buffer = v;
        gg.vdp.addr = (va + 1) & 0x3FFF;
        return;
    }
#endif
    if (gg.vdp.code == 3) {
#ifdef GGSWAN_SMS
        // CRAM: 32 colors of one byte (--BBGGRR), no latch
        uint8_t ci = gg.vdp.addr & 0x1F;
        gg_cram[ci] = v & 0x3F;
        gg_platform_cram_write(ci);
#else
        // CRAM: 32 colors of 2 bytes; the even byte is latched, the odd
        // byte writes both
        uint8_t ca = gg.vdp.addr & 0x3F;
        if (ca & 1) {
            gg_cram[ca & 0x3E] = gg.vdp.cram_latch;
            gg_cram[ca] = v & 0x0F;
            gg_platform_cram_write(ca >> 1);
        } else {
            gg.vdp.cram_latch = v;
        }
#endif
    } else {
        uint16_t va = gg.vdp.addr & 0x3FFF;
        // (the platform may keep the byte for later: deferred tile writes)
        if (!gg_platform_vram_defer(va, v)) {
            GG_VRAM_STORE(va, v);
            gg_platform_vram_write(va, v);
        }
    }
    gg.vdp.read_buffer = v;
    gg.vdp.addr = (gg.vdp.addr + 1) & 0x3FFF;
}

static uint8_t vdp_read_status(void) {
#ifdef GGSWAN_SG_STAT_LAZY
    if (!gg.coll_used && !sg_stat_from_drc)
        sg_stat_interp();
#endif
#ifdef GGSWAN_SG1000
    // (bits 0-4: the number of the fifth sprite, with bit 6; else 1Fh)
    uint8_t v = gg.vdp.status;
    if (!(v & 0x40))
        v |= 0x1F;
#else
    uint8_t v = gg.vdp.status | 0x1F;
#endif
    gg.vdp.status = 0;
    gg.vdp.line_pending = 0;
    gg.vdp.latch_full = 0;
    update_irq();
    return v;
}

static void vdp_write_control(uint8_t v) {
    if (!gg.vdp.latch_full) {
        gg.vdp.latch = v;
        gg.vdp.addr = (gg.vdp.addr & 0x3F00) | v;
        gg.vdp.latch_full = 1;
        return;
    }
    gg.vdp.latch_full = 0;
    gg.vdp.code = v >> 6;
#ifdef GGSWAN_SG1000
    if (gg.vdp.code == 3)
        gg.vdp.code = 2;   // (bit 7: a register, 8 of them)
#endif
    gg.vdp.addr = ((v & 0x3F) << 8) | gg.vdp.latch;
    switch (gg.vdp.code) {
    case 0:
        // VRAM read: prefetch
        gg_platform_vram_sync_at(gg.vdp.addr);
        gg.vdp.read_buffer = gg_vram[gg.vdp.addr];
        gg.vdp.addr = (gg.vdp.addr + 1) & 0x3FFF;
        break;
    case 2: {
#ifdef GGSWAN_SG1000
        uint8_t r = v & 0x07;
        {
#else
        uint8_t r = v & 0x0F;
        if (r < 11) {
#endif
            uint8_t old = gg.vdp.reg[r];
            gg.vdp.reg[r] = gg.vdp.latch;
            gg_platform_vdp_reg(r, gg.vdp.latch);
#ifdef GGSWAN_SMS
            if (r < 2)
                vdp_mode_update();
#endif
            // display turned on before the end of the view: shown this
            // frame even if off again at the end (Sonic, slow frames: off
            // at line 0 and at the end, on in between; see video_present)
            if (r == 1 && (gg.vdp.latch & 0x40) && gg_current_line() < GG_PRESENT_LINE)
                gg.vdp.reg1_frame |= 0x40;
#ifdef GGSWAN_COLECO
            // Rising edge on IE (R1 bit 5) while VBlank flag is already set
            if (r == 1 && !(old & 0x20) && (gg.vdp.latch & 0x20)
                    && (gg.vdp.status & 0x80)) {
                z80_nmi_pending = 1;
                z80_break = 1;
            }
#endif
            update_irq();
            // interrupt settings changed: plan the timing again (the same
            // value again changes nothing). Not on the ColecoVision: no
            // line interrupt, no /INT, its NMI's edge just above; and its
            // games turn R1's bit 5 off and on around their VRAM writes,
            // each a way out of the translated code
#ifndef GGSWAN_COLECO
            if ((r == 0 || r == 1 || r == 10) && old != gg.vdp.latch)
                z80_break = 1;
#endif
        }
        break;
    }
    default:
        break;
    }
}

/* === Timing ===
 *
 * The CPU does not stop at every line: gg_run_frame() runs it up to the
 * next line where something must happen at an exact time (the frame
 * presented at line 168, the frame interrupt at line 193, a line
 * interrupt, the end of the frame); the line
 * being drawn is worked out from the cycles when the game asks for it.
 * Writes to VDP registers 0, 1 and 10 (interrupt settings) make the CPU
 * return early (z80_break) so that the next stop is computed again.
 */

int32_t (*gg_cpu_left)(void);   // cycles left in the current CPU run
uint8_t gg_every_line;          // stop at every line, call gg_platform_line
#define frame_given gg.vdp.frame_given   // cycles given to the CPU in this frame
static uint16_t frame_carry;    // cycles run past the end of the last frame

// diagnostics (main.c): where the CPU was when the frame interrupt was
// requested, and its state (bit 0 IFF1, 1 halted, 2 just after EI)
uint16_t gg_diag_vbl_pc;
uint8_t gg_diag_vbl_st;
static void gg_diag_vbl(void) {
    gg_diag_vbl_pc = z80.pc;
    gg_diag_vbl_st = (z80.iff1 ? 1 : 0) | (z80.halted ? 2 : 0) | (z80.ei_pending ? 4 : 0);
}

// cycles run since the start of the frame
static inline uint16_t pos_from_left(int32_t left) {
    int32_t p = frame_given - left;
    if ((uint32_t) p <= 0xFFFFu)
        return (uint16_t) p;
    return p < 0 ? 0 : 0xFFFF;
}

static uint16_t frame_pos(void) {
    int32_t left = gg_cpu_left ? gg_cpu_left() : z80.cycles;
    return pos_from_left(left);
}

uint16_t gg_current_line(void) {
    uint16_t l = frame_pos() / GG_CYCLES_PER_LINE;
    return l < GG_LINES ? l : GG_LINES - 1;
}

#ifdef GGSWAN_SMS
// the 192 or 224 lines of the picture (mode 4; with M1 and M2, register 1
// bit 4 and register 0 bit 1: 224 lines, the name table at x700h with 32
// rows, frame interrupt at line 225, V counter 00-EA then E5-FF)
static void vdp_mode_update(void) {
    uint16_t a = ((gg.vdp.reg[0] & 0x02) && (gg.vdp.reg[1] & 0x10)) ? 224 : 192;
    if (a == gg.vdp.active)
        return;
    gg.vdp.active = a;
    gg.vdp.vcnt_max = a == 224 ? 0xEA : 0xDA;
    gg.vdp.present_m1 = a - 1;
    gg.vdp.present_p1 = a + 1;
    z80_break = 1;                              // (the timing planned again)
    gg_platform_vdp_reg(2, gg.vdp.reg[2]);      // (the name table moved)
    gg_platform_vdp_reg(1, gg.vdp.reg[1]);      // (the sprites)
}
#define VCNT_MAX gg.vdp.vcnt_max
#else
#define VCNT_MAX 0xDA
#endif

static uint8_t vdp_vcounter(void) {
    // NTSC 192-line mode: 0x00-0xDA, then 0xD5-0xFF
    uint16_t l = gg_current_line();
    return l <= VCNT_MAX ? l : l - 6;
}

/* === I/O ports === */

uint8_t z80_in(uint8_t port) {
#ifdef GGSWAN_MSX
    // MSX1: 98h/99h TMS9918A VDP (even: data, odd: status); A0h-A2h AY-3-8910
    // PSG + joystick; A8h-ABh 8255 PPI (primary slots + keyboard matrix)
    if ((port & 0xFE) == 0x98)
        return (port & 1) ? vdp_read_status() : vdp_read_data();
    return msx_in(port);
#endif
#ifdef GGSWAN_COLECO
    // ColecoVision: A0h-BFh VDP (even: data, odd: status); E0h-FFh
    // controllers (A1 = 0: controller 1, e.g. FCh; A1 = 1: controller 2,
    // e.g. FFh, unmapped -> idle FFh)
    if (port >= 0xA0 && port < 0xC0)
        return (port & 1) ? vdp_read_status() : vdp_read_data();
    if (port >= 0xE0) {
        if (port & 2)
            return 0xFF;
        if (gg.cv_ctrl_mode) {
            // Joystick mode (C0h-DFh): active-low U/R/D/L in bits 0-3,
            // left fire (GG_KEY_1) in bit 6
            uint8_t v = 0xFF;
            if (gg.keys & GG_KEY_UP)    v &= ~0x01;
            if (gg.keys & GG_KEY_RIGHT) v &= ~0x02;
            if (gg.keys & GG_KEY_DOWN)  v &= ~0x04;
            if (gg.keys & GG_KEY_LEFT)  v &= ~0x08;
            if (gg.keys & GG_KEY_1)     v &= ~0x40;
            return v;
        }
        // Keypad mode (80h-9Fh): 4-bit diode-matrix code in bits 0-3,
        // right fire (GG_KEY_2) in bit 6
        static const uint8_t kp_code[13] = {
            0x0A, 0x0D, 0x07, 0x0C, 0x02, 0x03, 0x0E, 0x05, 0x01, 0x0B,
            0x09, 0x06, 0x0F
        };
        uint8_t v = 0xF0 | kp_code[gg.cv_keypad <= 11 ? gg.cv_keypad : 12];
        if (gg.keys & GG_KEY_2)
            v &= ~0x40;
        return v;
    }
    return 0xFF;
#endif
#ifdef GGSWAN_SG1000
    // SG-1000: 80-BF the TMS9918A (even: data, odd: status); C0-FF the
    // joypads, 0 = pressed (even: joypad 1 in bits 0-5, joypad 2's up and
    // down in 6-7; odd: the rest of joypad 2); nothing else to read (no
    // line or column counters)
    if (port < 0x80)
        return 0xFF;
    if (port < 0xC0)
        return (port & 1) ? vdp_read_status() : vdp_read_data();
#ifdef GGSWAN_SF7000
    return sf_in(port);
#else
    return (port & 1) ? 0xFF : ~(gg.keys & 0x3F);
#endif
#endif
#ifdef GGSWAN_SMS
    // Master System (export): nothing to read at 00-3F; DC (even, C0-FF):
    // joypad 1 in bits 0-5, joypad 2's up and down in bits 6-7 (not
    // pressed); DD (odd): the rest of joypad 2 (not pressed), Reset (bit
    // 4, not pressed), bits 6-7 the TH lines: high as inputs, the level
    // written to port 3F as outputs (how games tell an export console)
    if (port < 0x40)
        return 0xFF;
    if (port >= 0xC0) {
        if (!(port & 1))
            return ~(gg.keys & 0x3F);
        uint8_t v = 0xFF;
        if (!(gg.io_ctrl & 0x02) && !(gg.io_ctrl & 0x20)) v &= ~0x40;
        if (!(gg.io_ctrl & 0x08) && !(gg.io_ctrl & 0x80)) v &= ~0x80;
        return v;
    }
#endif
    if (port < 0x40) {
        switch (port) {
        case 0x00:
            // bit 7: Start (0 = pressed), bit 6: 1 = export (not Japan)
            return ((gg.keys & GG_KEY_START) ? 0x00 : 0x80) | 0x40;
        case 0x01: return 0x7F;
        case 0x02: return 0xFF;
        case 0x03: return 0x00;
        case 0x04: return 0xFF;
        case 0x05: return 0x00;
        case 0x06: return 0xFF;
        default: return 0xFF;
        }
    }
    if (port < 0x80)
        return (port & 1) ? 0x80 /* H counter: approximation */ : vdp_vcounter();
#if !defined(GGSWAN_SMS) && !defined(GGSWAN_SG1000)
    if (port < 0xC0 && (port & 1))
        gg_status_read_at(z80.pc);
#endif
    if (port < 0xC0)
#ifdef GGSWAN_SMS
    {
        if (port & 1)
            gg_status_read_at(z80.pc);
    }
#endif
        return (port & 1) ? vdp_read_status() : vdp_read_data();
    // $DC (and mirrors): joypad 1, active low
    if (!(port & 1))
        return ~(gg.keys & 0x3F);
    return 0xFF;
}

void z80_out(uint8_t port, uint8_t v) {
#ifdef GGSWAN_MSX
    if ((port & 0xFE) == 0x98) {
        if (port & 1)
            vdp_write_control(v);
        else
            vdp_write_data(v);
        return;
    }
    msx_out(port, v);
    return;
#endif
#ifdef GGSWAN_COLECO
    // ColecoVision: 80h-9Fh keypad mode, A0h-BFh VDP (even: data,
    // odd: control), C0h-DFh joystick mode, E0h-FFh SN76489 PSG
    if (port < 0x80)
        return;
    if (port < 0xA0) {
        gg.cv_ctrl_mode = 0;
        return;
    }
    if (port < 0xC0) {
        if (port & 1)
            vdp_write_control(v);
        else
            vdp_write_data(v);
        return;
    }
    if (port < 0xE0) {
        gg.cv_ctrl_mode = 1;
        return;
    }
    gg_platform_psg(v);
    return;
#endif
    if (port < 0x40) {
#ifdef GGSWAN_SMS
        // Master System: even ports are 3E (memory control: the cartridge
        // is always on here), odd ports 3F (I/O control)
        if (port & 1)
            gg.io_ctrl = v;
#elif defined(GGSWAN_SG1000)
        // (nothing there)
#else
        if (port == 0x06)
            gg_platform_stereo(v);
#endif
        return;
    }
    if (port < 0x80) {
        gg_platform_psg(v);
        return;
    }
    if (port < 0xC0) {
        if (port & 1)
            vdp_write_control(v);
        else
            vdp_write_data(v);
        return;
    }
#ifdef GGSWAN_SF7000
    sf_out(port, v);
#endif
}

/* === Machine === */

void gg_init(uint16_t rom_banks) {
    gg.rom_banks = rom_banks;
#ifdef GGSWAN_MSX
    msx_init((uint8_t) rom_banks);
#endif
    z80_init();
    gg_reset();
}

void gg_reset(void) {
    memset(&gg.vdp, 0, sizeof(gg.vdp));
    memset(gg_cram, 0, sizeof(gg_cram));
    gg.mapper[0] = 0;
    gg.mapper[1] = 0;
    gg.mapper[2] = 1;
    gg.mapper[3] = 2;
#ifdef GGSWAN_COLECO
    gg.cv_bank = 0;
#endif
    gg.codemasters = 0;
    gg.coll_used = 0;
#ifndef GGSWAN_SG1000
    coll_scanned = 0;
    coll_scans = 0;
#endif
#ifdef GGSWAN_SMS
    if (gg.rom_banks >= 2) {
        // a Codemasters cartridge: its header at 7FE0h has a checksum
        // (7FE6h) and, at 7FE8h, 10000h minus it; slots 0, 1, 0 at reset
        const uint8_t GGFAR *b1 = gg_platform_bank(1, 1);
        uint16_t sum = b1[0x3FE6] | (b1[0x3FE7] << 8), inv = b1[0x3FE8] | (b1[0x3FE9] << 8);
        if (sum && (uint16_t) (sum + inv) == 0) {
            gg.codemasters = 1;
            gg.mapper[3] = 0;
        }
    }
#endif
#ifdef GGSWAN_SF7000
    sf_reset();
    sf_frame_base = 0;
#elif defined(GGSWAN_MSX)
    msx_reset();
#else
    {
        const uint8_t GGFAR *b0 = gg_platform_bank(0, 0);
        for (uint16_t i = 0; i < 0x400; i++)
            rom_first_kb[i] = b0[i];
    }
    for (uint8_t s = 0; s < 3; s++)
        map_slot(s);
    map_cart_ram();
#endif
#if defined(GGSWAN_SG1000) && !defined(GGSWAN_SF7000) && !defined(GGSWAN_COLECO) && !defined(GGSWAN_MSX)
    {
        // 2000h-3FFFh of the ROM all FFh: RAM there (TwinBee, Bomberman
        // Special and the others made for the adapter have nothing else
        // in that part; a game that has no use for it never looks). In
        // the same 64 KiB as slot 2, 6000h before it
        const uint8_t GGFAR *b0 = gg_slot[0];
        uint16_t i = 0x2000;
        while (i < 0x4000 && b0[i] == 0xFF)
            i++;
        sg_low_ram = i == 0x4000 ? (uint8_t GGFAR*) gg_slot[2] - 0x6000 : 0;
    }
#endif
    gg.frame = 0;
#ifdef GGSWAN_SMS
    vdp_mode_update();   // (192 lines)
    {
        // The registers as the console's BIOS leaves them (there is none
        // here): mode 4 with the display off, the tables at the top of
        // VRAM, no line interrupts. A game that sets only some of them
        // (California Games II and Speedball need this, by Genesis Plus
        // GX's notes, whose values these are) found them all 0: the name
        // table and the sprite table at 0000h, on top of the tiles.
        static const uint8_t bios[11] = {
            0x36, 0x80, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0xFF
        };
        for (uint8_t r = 0; r < 11; r++) {
            gg.vdp.reg[r] = bios[r];
            gg_platform_vdp_reg(r, bios[r]);
        }
        vdp_mode_update();
    }
#endif
    gg.io_ctrl = 0xFF;   // (all inputs)
#ifdef GGSWAN_COLECO
    gg.cv_ctrl_mode = 1;
    gg.cv_keypad = 0xFF;
#endif
    z80_reset();
}

// the frame shown (the present line), whichever path started it:
// vdp_line, vdp_lines or event_step. (msxswan: the AY's envelope steps
// once a frame here; up to patch 334 only vdp_line did it, a line at a
// time, which the aggregated paths, the usual ones, skip: the envelope
// stood still)
static inline void frame_end(void) {
#ifdef GGSWAN_MSX
    gg_platform_msx_psg_frame();
#endif
    gg_platform_frame_end();
}

static void vdp_line(uint16_t line) {
    gg.vdp.vcounter = line;
    if (line == 0) {
        gg.vdp.vscroll_frame = gg.vdp.reg[9];
        gg.vdp.reg1_frame = gg.vdp.reg[1];
    }

    // line counter: counts down on lines 0-192, reloaded on the others
    if (line <= GG_ACTIVE) {
        if (gg.vdp.line_counter == 0) {
            gg.vdp.line_counter = gg.vdp.reg[10];
            gg.vdp.line_pending = 1;
        } else {
            gg.vdp.line_counter--;
        }
    } else {
        gg.vdp.line_counter = gg.vdp.reg[10];
    }

    // frame interrupt
    if (line == GG_VBL_LINE) {
        VBL_STATUS();
        gg_diag_vbl();
    }

    update_irq();
    if (line == GG_PRESENT_LINE)
        frame_end();
}

// start lines from .. to - 1 at once (the same as vdp_line on each, in
// order): one pass instead of one call per line
static void vdp_lines(uint16_t from, uint16_t to) {
    if (from >= to) return;
    if (from == 0) {
        gg.vdp.vscroll_frame = gg.vdp.reg[9];
        gg.vdp.reg1_frame = gg.vdp.reg[1];
    }
    uint8_t c = gg.vdp.line_counter, r = gg.vdp.reg[10];
    // lines 0-192: the counter counts down, reloading (and requesting an
    // interrupt) on the line after it reached 0
    uint16_t act1 = GG_ACTIVE + 1;
    uint16_t a_end = to < act1 ? to : act1;
    if (from < a_end) {
        uint16_t k = a_end - from;
        if (k > c) {
            gg.vdp.line_pending = 1;
            if (to <= act1) {
                if (r == 0) {
                    c = 0;
                } else {
                    k -= c + 1;   // lines after the reload
                    if (k <= r) {
                        c = r - (uint8_t) k;
                    } else {
                        k -= (uint16_t) r + 1;
                        c = r - (uint8_t) (k <= r ? k : k % ((uint16_t) r + 1));
                    }
                }
            }
        } else {
            c -= (uint8_t) k;
        }
    }
    // the other lines reload it
    if (to > act1)
        c = r;
    gg.vdp.line_counter = c;
    // frame interrupt
    uint8_t end = from <= GG_VBL_LINE && to > GG_VBL_LINE;
    if (end) {
        VBL_STATUS();
        gg_diag_vbl();
    }
    gg.vdp.vcounter = to - 1;
    update_irq();
    if (from <= GG_PRESENT_LINE && to > GG_PRESENT_LINE)
        frame_end();
}

// the next line (from l, the first one not started yet) whose start must
// happen at its exact time
static uint16_t next_event(uint16_t l) {
    if (gg_every_line)
        return l;
    uint16_t e = GG_LINES;
    if (l <= GG_PRESENT_LINE)
        e = GG_PRESENT_LINE;       // the frame presented
    else if (l <= GG_VBL_LINE)
        e = GG_VBL_LINE;   // frame interrupt
    if (GG_LINE_IRQ && l <= GG_ACTIVE) {
        // the line counter reaches zero at the start of line l + counter
        uint16_t u = l + gg.vdp.line_counter;
        if (u < e)
            e = u;
    }
    return e;
}

#define started gg.vdp.started   // lines of this frame started
#ifndef GG_IRQ_LATE
#define GG_IRQ_LATE 1
#endif

// (line_pos = started * 228 always: the recompiler's line routine)
static inline void set_started(uint16_t s) {
    started = s;
    gg.vdp.line_pos = s * (uint16_t) GG_CYCLES_PER_LINE;
}

// cycles from start of frame to GG_PRESENT_LINE without runtime multiply
static inline uint16_t present_cycles(void) {
#ifdef GGSWAN_SMS
    uint16_t c = (uint16_t) (192u * GG_CYCLES_PER_LINE);
    if (gg.vdp.active != 192)
        c = (uint16_t) (224u * GG_CYCLES_PER_LINE);
    return c;
#else
    return (uint16_t) (GG_PRESENT_LINE * (unsigned) GG_CYCLES_PER_LINE);
#endif
}

#ifdef GGSWAN_SMS
#define GG_VBL_DELTA_CYCLES GG_CYCLES_PER_LINE
#else
#define GG_VBL_DELTA_CYCLES ((uint16_t) ((GG_VBL_LINE - GG_PRESENT_LINE) * (unsigned) GG_CYCLES_PER_LINE))
#endif

/*
 * The next stop falls before the one the CPU already has the cycles for
 * (want below 0): they are taken back, down to the new stop. It happens
 * when the line interrupt is turned on with the frame under way (register
 * 0, bit 4) and the counter reaches 0 before the stop planned without it,
 * the frame presented or the frame interrupt. Up to patch 533 the cycles
 * given stayed given: the CPU ran on to the old stop, up to 168 lines, and
 * only there was the interrupt found late and the frame's position put
 * back on its line (event_step_slow) - or at the first write to register
 * 0, 1 or 10 with a new value, which comes here too. Sonic Spinball does
 * it in 58 of its first 1,000 frames: the line interrupt on at line 13,
 * the counter at 0, the stop planned at line 168 (192 on the Master
 * System). (Between two runs the cycles left are z80.cycles: gg_run_frame,
 * gg_line_event. The TMS9918A's builds have no line interrupt: their
 * stops only move on.)
 */
#ifndef GGSWAN_SG1000
static __attribute__((noinline)) int32_t stop_earlier(uint16_t target, int32_t want) {
    z80.cycles += want;
    frame_given = target;
    return 0;
}
#define STOP_EARLIER(target, want) ((want) ? stop_earlier(target, want) : 0)
#else
#define STOP_EARLIER(target, want) 0
#endif

// One step of the frame loop below without the per-line mode, at frame
// position pos: start the lines the CPU has reached, then the cycles to run
// up to the next event (or -1: the end of the frame, left to gg_run_frame)
// Cold general path (line IRQs, mid-frame stops, irq_debt, division): kept
// out of line so gcc-ia16 does not clobber DS or spill locals in the fast path.
static __attribute__((noinline)) int32_t event_step_slow(uint16_t pos) {
    uint16_t reached = pos / GG_CYCLES_PER_LINE + 1;
    if (reached > GG_LINES) reached = GG_LINES;
    uint16_t st = started;
    uint16_t act = GG_ACTIVE;
    /*
     * A line interrupt taken late (the recompiler stops only
     * between blocks: a long one, an LDIR or OUTI run in one go, ends lines
     * after the event it was given the cycles for). With an interrupt every
     * line (Super Monaco GP II's road, one scroll value a line, register 10
     * = 0 from line 120 to 160) the interrupts of the lines run over were
     * lost (one request for all of them), so the game's handler counted
     * fewer lines than the picture has and set the status bar's scroll up
     * to 7 lines late, or not at all in that frame: the bar's digits torn.
     * And an interrupt part of a line late put the handler's scroll write
     * on the line after its own. The frame position goes back to the start
     * of the interrupt's line instead (the cycles run over are not
     * counted, here and in gg_fast_line and the recompiler's LINE routine):
     * the handler runs at its line, and again for each of the next ones.
     * Those cycles are taken back later in the frame (irq_debt, below):
     * the CPU still gets a frame's worth. Only when the CPU would have taken
     * it (interrupts on, none waiting: a game that keeps them off loses
     * them on the Game Gear too).
     */
    if (GG_LINE_IRQ && z80.iff1 && !gg.vdp.line_pending
            && st <= act) {
        uint16_t l1 = st + gg.vdp.line_counter;   // the line that requests it
        uint16_t at = l1 * (uint16_t) GG_CYCLES_PER_LINE;
        if (l1 <= act && pos >= at && pos - at >= GG_IRQ_LATE) {
            frame_given -= pos - at;
            gg.vdp.irq_debt += pos - at;
            pos = at;
            reached = l1 + 1;
        }
    }
    if (reached > st) {
        vdp_lines(st, reached);
        st = reached;
        set_started(reached);
    }
#if !defined(GGSWAN_SMS) && !defined(GGSWAN_SG1000)
    // the cycles not counted above are taken back below the view, where
    // nothing is shown (after the frame was presented, up to line 192: the
    // frame interrupt stays on time); what is left, at the end of the frame
    uint16_t pres = GG_PRESENT_LINE;
    if (gg.vdp.irq_debt && st > pres && st <= act) {
        uint16_t lim = act * (uint16_t) GG_CYCLES_PER_LINE;
        if (pos < lim) {
            uint16_t t = lim - pos;
            if (t > gg.vdp.irq_debt)
                t = gg.vdp.irq_debt;
            gg.vdp.irq_debt -= t;
            frame_given += t;
            pos += t;
            reached = pos / GG_CYCLES_PER_LINE + 1;
            if (reached > st) {
                vdp_lines(st, reached);
                st = reached;
                set_started(reached);
            }
        }
    }
#endif
    if (st >= GG_LINES && pos >= GG_FRAME_CYCLES)
        return -1;
    uint16_t e = next_event(st);
    uint16_t target = e * (uint16_t) GG_CYCLES_PER_LINE;
    // (cycles already given but not run yet, after an early stop, count;
    // more of them than the next stop asks for are taken back)
    int32_t want = (int32_t) target - frame_given;
    if (want <= 0)
        return STOP_EARLIER(target, want);
    frame_given = target;
    return want;
}

static int32_t event_step(uint16_t pos) {
    uint16_t st = started;
    uint16_t target;

    // End of frame (after VBL): no line counter countdown or event search
    if (pos >= GG_FRAME_CYCLES) {
        if (st > GG_VBL_LINE) {
            if (st < GG_LINES) {
                gg.vdp.line_counter = gg.vdp.reg[10];
                gg.vdp.vcounter = GG_LINES - 1;
                update_irq();
                started = GG_LINES;
                gg.vdp.line_pos = GG_FRAME_CYCLES;
            }
            return -1;
        }
        return event_step_slow(pos);
    }

    // Start of frame (st == 0, pos < 228): also handles GG_LINE_IRQ enabled
    // (Case A: if line_counter > 0, no late line IRQ can fire on line 0)
    if (st == 0) {
        if (pos >= GG_CYCLES_PER_LINE)
            return event_step_slow(pos);
        uint8_t c = gg.vdp.line_counter;
        if (c == 0) {
            if (GG_LINE_IRQ)
                return event_step_slow(pos);
            gg.vdp.line_pending = 1;
            c = gg.vdp.reg[10];
        } else {
            c--;
        }
        gg.vdp.line_counter = c;
        gg.vdp.vscroll_frame = gg.vdp.reg[9];
        gg.vdp.reg1_frame = gg.vdp.reg[1];
        gg.vdp.vcounter = 0;
        update_irq();
        started = 1;
        gg.vdp.line_pos = GG_CYCLES_PER_LINE;
        target = present_cycles();
        if (GG_LINE_IRQ) {
            uint16_t u = (uint16_t) c + 1;
            if (u < GG_PRESENT_LINE)
                target = u * (uint16_t) GG_CYCLES_PER_LINE;
        }
        goto ret_want;
    }

    // Mid-VBlank stops (Case B: st > GG_VBL_LINE, pos < GG_FRAME_CYCLES):
    // beyond active lines the counter only reloads and next event is GG_LINES
    if (st > GG_VBL_LINE) {
        uint16_t st_pos = gg.vdp.line_pos;
        if (pos >= st_pos) {
            uint16_t rem = pos - st_pos;
            if (rem >= GG_CYCLES_PER_LINE) {
                while (rem >= 8u * GG_CYCLES_PER_LINE) {
                    rem -= 8u * GG_CYCLES_PER_LINE;
                    st += 8;
                    st_pos += 8u * GG_CYCLES_PER_LINE;
                }
                while (rem >= GG_CYCLES_PER_LINE) {
                    rem -= GG_CYCLES_PER_LINE;
                    st++;
                    st_pos += GG_CYCLES_PER_LINE;
                }
            }
            st++;
            st_pos += GG_CYCLES_PER_LINE;
            gg.vdp.line_counter = gg.vdp.reg[10];
            gg.vdp.vcounter = st - 1;
            update_irq();
            started = st;
            gg.vdp.line_pos = st_pos;
        }
        target = GG_FRAME_CYCLES;
        goto ret_want;
    }

#ifndef GGSWAN_SG1000
    // VBL line (SMS: st == GG_VBL_LINE; GG Case C: GG_PRESENT_LINE < st <= GG_VBL_LINE)
    if (st > GG_PRESENT_LINE) {
#ifdef GGSWAN_SMS
        uint16_t st_pos = gg.vdp.line_pos;
        if ((uint16_t) (pos - st_pos) < GG_CYCLES_PER_LINE) {
            gg.vdp.line_counter = gg.vdp.reg[10];
            VBL_STATUS();
            gg_diag_vbl();
            gg.vdp.vcounter = st;
            if ((gg.vdp.reg[1] & 0x20) || (gg.vdp.line_pending && GG_LINE_IRQ))
                z80.irq = 1;
            else
                z80.irq = 0;
            started = st + 1;
            gg.vdp.line_pos = st_pos + GG_CYCLES_PER_LINE;
            target = GG_FRAME_CYCLES;
            goto ret_want;
        }
#else
        if ((uint16_t) (pos - (uint16_t) (GG_VBL_LINE * (unsigned) GG_CYCLES_PER_LINE)) < GG_CYCLES_PER_LINE
                && !gg.vdp.irq_debt) {
            if (st < GG_VBL_LINE) {
                uint16_t k = GG_VBL_LINE - st;
                if (k > gg.vdp.line_counter) {
                    if (GG_LINE_IRQ)
                        return event_step_slow(pos);
                    gg.vdp.line_pending = 1;
                }
            }
            gg.vdp.line_counter = gg.vdp.reg[10];
            VBL_STATUS();
            gg_diag_vbl();
            gg.vdp.vcounter = GG_VBL_LINE;
            if ((gg.vdp.reg[1] & 0x20) || (gg.vdp.line_pending && GG_LINE_IRQ))
                z80.irq = 1;
            else
                z80.irq = 0;
            started = GG_VBL_LINE + 1;
            gg.vdp.line_pos = (uint16_t) ((GG_VBL_LINE + 1u) * GG_CYCLES_PER_LINE);
            target = GG_FRAME_CYCLES;
            goto ret_want;
        }
#endif
        return event_step_slow(pos);
    }
#endif

    // Present line (1 <= st <= GG_PRESENT_LINE): also handles GG_LINE_IRQ
    // enabled when k <= line_counter (so l1 = st + c >= pres + 1, at > pos)
    {
        uint16_t pres = GG_PRESENT_LINE;
        uint16_t ppos = present_cycles();
        if ((uint16_t) (pos - ppos) < GG_CYCLES_PER_LINE
#if !defined(GGSWAN_SMS) && !defined(GGSWAN_SG1000)
                && !gg.vdp.irq_debt
#endif
           ) {
            uint16_t k = pres + 1 - st;
            uint8_t c = gg.vdp.line_counter;
            if (k <= c) {
                gg.vdp.line_counter = c - (uint8_t) k;
            } else {
                if (GG_LINE_IRQ)
                    return event_step_slow(pos);
                uint8_t r = gg.vdp.reg[10];
                if (r == 0) {
                    gg.vdp.line_pending = 1;
                    gg.vdp.line_counter = 0;
                } else {
                    uint16_t rem = k - (uint16_t) c - 1;
                    if (rem > r)
                        return event_step_slow(pos);
                    gg.vdp.line_pending = 1;
                    gg.vdp.line_counter = r - (uint8_t) rem;
                }
            }
#ifdef GGSWAN_SG1000
            VBL_STATUS();
            gg_diag_vbl();
#endif
            gg.vdp.vcounter = pres;
            update_irq();
            frame_end();
            started = pres + 1;
            gg.vdp.line_pos = ppos + GG_CYCLES_PER_LINE;
#ifdef GGSWAN_SG1000
            target = GG_FRAME_CYCLES;
#elif defined(GGSWAN_SMS)
            target = ppos + GG_VBL_DELTA_CYCLES;
#else
            target = ppos + GG_VBL_DELTA_CYCLES;
            if (GG_LINE_IRQ) {
                uint16_t u = (uint16_t) (pres + 1) + gg.vdp.line_counter;
                if (u < GG_VBL_LINE)
                    target = u * (uint16_t) GG_CYCLES_PER_LINE;
            }
#endif
            goto ret_want;
        }
    }

    return event_step_slow(pos);

ret_want:;
    int32_t want = (int32_t) target - frame_given;
    if (want <= 0)
        return STOP_EARLIER(target, want);
    frame_given = target;
    return want;
}

int32_t gg_line_event(int32_t left) {
    // (frame_pos with the cycles left given)
    uint16_t pos = pos_from_left(left);
    // only the lines of the view (the frame presented at line 168, the
    // frame interrupt and the end of the frame stay in gg_run_frame)
    if (pos >= present_cycles())
        return -1;
    if (gg_every_line)
        return -1;
    return event_step(pos);
}

int16_t gg_fast_line(int16_t left) {
    // the event waited for is the start of line e = started + line_counter,
    // reached with frame_given = e * 228 exactly (left: 0 down to -227),
    // where the line counter reloads and requests the interrupt; the next
    // one is r + 1 lines later (r: register 10), still inside the picture
    // (and r below 128, so that the cycles fit the 16-bit run budget).
    // Patch 559: also when that next one is on one of the last two lines
    // before the frame is presented, or on that line (next_event gives
    // the same line then), if the Z80 takes the interrupt and none is
    // waiting - where event_step_slow does not count the cycles run past
    // the line's start either, so the result is the same.
    // The lines before e are started here too (nothing happens on them):
    // a wait loop ends its run early, lines before the interrupt's
    // (Sonic Spinball, one every 8 lines: each went back to the
    // dispatcher and event_step, some 700 cycles)
    uint16_t e = started + gg.vdp.line_counter;
    uint8_t r = gg.vdp.reg[10];
    if (gg_every_line || left > 0 || left <= -GG_CYCLES_PER_LINE
        || started == 0 || r >= 128 || e + r + 1 > GG_PRESENT_LINE
        || !GG_LINE_IRQ
        || frame_given != (int32_t) (uint16_t) (e * (unsigned) GG_CYCLES_PER_LINE))
        return 0;
    if (e + r + 1 >= GG_PRESENT_LINE - 1 && (!z80.iff1 || gg.vdp.line_pending))
        return 0;
    // vdp_lines(started, e + 1) for this case, then next_event(e + 1) = e + 1 + r
    gg.vdp.line_pending = 1;
    gg.vdp.line_counter = r;
    gg.vdp.vcounter = e;
    update_irq();
    set_started(e + 1);
    int16_t want = (int16_t) ((r + 1u) * GG_CYCLES_PER_LINE);   // (r < 128: fits)
    frame_given += want;
    // (the cycles run past the start of the line, -left, are not counted:
    // the interrupt is taken at the start of its line; see event_step)
    gg.vdp.irq_debt -= left;
    return want - left;
}

// Cold PC-test mode (never executed on the WonderSwan): kept out of line so
// gg_run_frame stays small with no stack frame or ES spill.
static __attribute__((noinline)) uint16_t run_frame_every_line(void) {
    while (1) {
        uint16_t pos = pos_from_left(z80.cycles);
        // start the lines the CPU has reached
        while (started < GG_LINES && (uint16_t) (started * GG_CYCLES_PER_LINE) <= pos) {
            vdp_line(started);
            gg_platform_line(started);
            set_started(started + 1);
        }
        if (started >= GG_LINES && pos >= GG_FRAME_CYCLES)
            return pos;
        uint16_t e = next_event(started);
        int32_t want = (int32_t) e * GG_CYCLES_PER_LINE - frame_given;
        if (want < 0)
            want = 0;
        frame_given += want;
        z80_break = 0;
        gg_cpu_run(want);
    }
}

void gg_run_frame(void) {
#if defined(GGSWAN_SMS) || (defined(GGSWAN_SG1000) && !defined(GGSWAN_COLECO))
    // the Pause button (GG_KEY_START in gg.keys): a non-maskable interrupt
    // when it is pressed, here between two frames (the CPU state is all
    // in z80, also with the recompiler: nothing to stop inside a block)
    {
        static uint8_t pause_was;
        uint8_t p = gg.keys & GG_KEY_START;
        if (p && !pause_was)
            z80_nmi();
        pause_was = p;
    }
#endif
#ifdef GGSWAN_SF7000
    if (gg.frame)
        sf_frame_base += GG_FRAME_CYCLES;
#endif
    set_started(0);
    // (left = z80.cycles, so the frame starts frame_carry cycles in)
    // between CPU runs in_block is always 0, so cycles left is z80.cycles
    // (the first position is frame_carry itself: frame_given - z80.cycles)
    uint16_t pos = frame_carry;
    frame_given = (int32_t) pos + z80.cycles;
    if (gg_every_line) {
        pos = run_frame_every_line();
    } else {
        for (;;) {
            int32_t want = event_step(pos);
            if (want < 0)
                break;
            z80_break = 0;
            gg_cpu_run(want);
            pos = pos_from_left(z80.cycles);
        }
    }
    frame_carry = pos - GG_FRAME_CYCLES;
    {
        // (at most 100 lines at once; the rest is forgiven)
        uint16_t d = gg.vdp.irq_debt;
        gg.vdp.irq_debt = 0;
        frame_carry += d > 100 * GG_CYCLES_PER_LINE ? 100 * GG_CYCLES_PER_LINE : d;
    }
    gg.frame++;
}
#endif   // (not GGSWAN_ZX)
