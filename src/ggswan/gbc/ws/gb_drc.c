/**
 * gbswan - the recompiler (SM83 -> V30MZ): the translator and the
 * dispatcher. GB-ABI.md describes the translated code; gb_drc_asm.s has
 * the routines it calls.
 *
 * A block is a run of Game Boy instructions up to a jump, call or return
 * (or 40 of them). It is translated the first time it is reached and kept
 * in a PSRAM bank reached through the linear area; a table in another
 * bank finds it again by address and ROM bank. An exit to a known address
 * is a jump the dispatcher points at the next block once that is there,
 * so translated code runs from block to block until the cycles to the
 * next event run out. What the translator does not do (HALT, STOP, DAA,
 * the two SP + e, most CB operations on (HL)) leaves to the interpreter
 * for that instruction. Code in RAM is translated too, with a copy of its
 * bytes that is compared every time the block is entered.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <wonderful.h>
#include <ws.h>
#include "gb.h"
#include "gb_drc.h"
#include "gb_ws.h"
extern uint16_t gbf_rom0_off, gbf_romx_off, gbf_ram_off;

_Static_assert(offsetof(gb_t, a) == GB_A && offsetof(gb_t, c) == GB_BC && offsetof(gb_t, e) == GB_DE
    && offsetof(gb_t, l) == GB_HL && offsetof(gb_t, sp) == GB_SP && offsetof(gb_t, pc) == GB_PC
    && offsetof(gb_t, lcd_on) == GB_LCD_ON && offsetof(gb_t, keys) == GB_KEYS
    && offsetof(gb_t, bank_lo) == GB_BANK_LO && offsetof(gb_t, romx_bank) == GB_ROMX
    && offsetof(gb_t, ime) == GB_IME && offsetof(gb_t, halted) == GB_HALTED && offsetof(gb_t, frame_done) == GB_FRAME_DONE, "gb_drc.h");

uint8_t drc_ah, drc_n, drc_tmp, drc_ei, drc_interp;
const uint8_t __far *drc_cmp_p;     // gbd_ram_cmp's: the block's copy of its bytes,
uint16_t drc_cmp_ram;               // where they are in the internal RAM,
uint8_t drc_cmp_len;                // how many
uint8_t gbd_ram_cmp(void);          // gb_asm.s
uint16_t drc_link, drc_link_seg, drc_segtab[4];
uint16_t drc_dlink, drc_dlink_seg;
uint8_t drc_dlink_l, drc_key0_break;
uint16_t drc_key0, drc_keyx, drc_hash0, drc_hashx, drc_tseg = DRC_TABLE_SEG;
uint16_t drc_ram_jmp[2];        // (gb_drc_asm.s, s_lookup_ram: the block to go to)
uint8_t drc_must, drc_ram_ok;
uint8_t drc_mbc_and, drc_mbc_z1, drc_p1_tab[4];
uint16_t drc_mbc_top, drc_mbc_lo, drc_mbc_or, drc_mbc_hi, drc_bank_mask;
uint8_t drc_ramg;
uint16_t drc_ram_seg;
uint16_t gbf_lc_pos;        // cached gbf_lc_line * 114 for fast pos -> (line, cyc) in gb_drc_asm.s
uint8_t gbf_lc_line;
uint16_t drc_blocks, drc_flushes, drc_cold_fails;
// GB-AOT.md: 2 while the image's builder translates a whole game's blocks
// (gb_main.c, a "GDYA" list), 1 in the image (nothing translated: what the
// table has not is the interpreter's, counted in drc_aot_miss)
uint8_t drc_aot;
uint32_t drc_aot_miss;

/* ---- the blocks' table and the code ---- */

typedef struct {
    uint16_t pc;
    uint16_t key;       // 0: free; ROM bank + 1; FFFFh: in RAM
    uint16_t off, seg;
} blk_t;
#define TABLE ((blk_t __far*) MK_FP(DRC_TABLE_SEG, 0))
#define TABLE_N 8192        /* (64 KiB: all of segment 4000h. 4096 until patch 164: about 3,000 blocks, which Castlevania II has by its second screen, and a place was not found in 8 tries: everything forgotten and translated again) */
#define KEY_RAM 0xFFFF
#define CODE_LIMIT 0xF000

// A block is put together in the console's own RAM and copied to the
// code segment when it is whole (translate): until patch 174 every byte
// went straight there through a far pointer, a segment register loaded
// each time, and that was most of what translate_block did - eighteen
// bytes or so for a Game Boy instruction. `code` is where the segment's
// offset 0 would be were the block in place, so code[code_top] and the
// places patched afterwards are written as before. The room is the 7.5 KiB
// the echo of the work RAM would have (GB-MEMORY-MAP.md); a block is
// under 4 KiB (CODE_LIMIT).
#define DRC_EBUF GB_DRC_EBUF
static uint16_t code_seg, code_top;
static uint8_t *code;

// The table and the translated code are PSRAM read (and run) through the
// linear area, segments 4000h-C000h. They cannot be written there: on the
// cartridge a write to the linear area does nothing (first run on a
// WonderSwan, 2026-11-16: hw_test in gb_main.c read back 55h after writing
// AAh; nileswan-medem and gbrun.py had let it through until then). They are
// written as the other plugins' code is: through the RAM window with the
// PSRAM mapped there (the "flash" port), at the bank the segment is.
// Between gbd_lin_open and gbd_lin_close the cartridge's RAM is not at
// 1000h: nothing of the Game Boy's may be read or written.
uint16_t drc_lin_hi, drc_lin_mask = 0xFFFF;     // (gb_main.c: port C0h << 4, the ROM banks' mask)

/* Regions (GB-AOT.md, milestone 2): an image whose code is more than the
 * linear area holds has it in several of its 1 MiB areas (port C0h), each
 * with the plugin's code (E000h-F000h, and D000h's upper half), a table (4000h) and the code
 * segments: the first ones (5000h up to drc_rx_seg) the blocks of the
 * first ROM area, the same in all; then the blocks of the second ROM
 * area's banks that region has (AOT_REG: its port C0h value for each
 * bank); the last (C000h) the code from the Game Boy's RAM, the same in
 * all. The region in view is the one of the bank in view (gbd_reg_sync,
 * gb_drc_asm.s reg_switch): a block runs only while its region is in view
 * - its own bank's, or a first area's, which every region has at the same
 * place. drc_lin_hi stays the plugin's own region (the state, the .dyn's
 * bits). */
uint8_t drc_rx_seg;     // (the first segment of a region's own blocks >> 12; 0: no regions)
uint8_t drc_reg_c0;     // (the region in view)
uint8_t drc_reg_n;
// (drc_reg_list: all of them, the plugin's own last; a fixed place, gb_drc.h)

/* Dynamic regions (patch 543). The plugin with no image: what it
 * translates may be in up to four of the linear area's views - its own,
 * and port C0h 4, 5 and 6 (the PSRAM banks 44h-6Fh, which nothing else
 * uses while the mask is 7Fh: the ROM is below 40h, the state's banks are
 * 40h-43h). Each is a translation of its own, as the one there was: a
 * table (4000h), the code's eight segments, and a copy of the plugin's
 * code. A bank of the second ROM area has its blocks in one of them
 * (AOT_REG, not an image's here: the region's number + 1; 0 none yet),
 * given when its first block is translated: one with room for all the
 * blocks the .dyn has of that bank (dreg_bank). A block of the first
 * area or of the Game Boy's RAM is translated in every region it is met
 * in.
 * The view changes only in the dispatcher, before a block of the second
 * area is looked for (dreg_bank): code that changes the bank goes on in
 * the region it is in, and comes to the dispatcher when it goes to an
 * address of the second area that this region has no block for - the
 * big table is the region's own, and each region has its share of the
 * two small ones (rc_patch: gb_drc_asm.s, s_lookup).
 * So nothing in a region jumps into another: a bank whose region has no
 * room left goes on in another, its blocks in the old one staying good
 * for the code that still reaches them, and a region can be emptied
 * alone (dreg_full).
 * The frame's lists (segment D000h) are the plugin's own region's: the
 * interrupts that read them put it in view for their time (gb_asm.s,
 * gb_line_entry_r; drc_reg_multi). */
#define DREG_MAX 4
#ifdef DREG_TEST_SEGS
#define DREG_SEGS DREG_TEST_SEGS    /* (a test build: regions of that many segments) */
#else
#define DREG_SEGS DRC_CODE_SEGS
#endif
#define DREG_LAST (DRC_CODE_SEG + (DREG_SEGS - 1) * 0x1000u)
#define DREG_ON (!drc_aot && drc_lin_mask == 0x7F)
static struct {
    uint8_t n;                  // regions with blocks (the plugin's own is the first)
    uint8_t cur;                // the one in view
    uint8_t made;               // a bit each: the plugin's code is there
    uint8_t use[DREG_MAX];
    uint8_t seg[DREG_MAX];      // where its next block goes, while it is not in view
    uint8_t full[DREG_MAX];     // blocks of its code sent elsewhere for the room
    uint16_t top[DREG_MAX];
    uint16_t want[DREG_MAX];    // what its banks are to take: the .dyn's count of their blocks
} dreg;
// (the region in view's share of the two small tables: all of them with
// one region, a half each with two, a quarter with more - the mask of a
// place in it and where it starts)
static uint16_t rc_mask = GB_RC_MASK, rc_off;
uint8_t drc_reg_multi;          // (more than the plugin's own: the interrupts' routines, gb_asm.s)
uint8_t drc_home_c0;
uint16_t drc_reg_moves, drc_reg_flushes;
_Static_assert(sizeof(dreg) + 0x101 <= GBD_DREG_KEEP, "gbd_dreg_keep's room");
#define DREG_FULL_MAX 48
// (room in units of 256 bytes: a segment has CFh of them after the routines)
#define DREG_CAP (DREG_SEGS * 0xCFu)        /* a region's */
#define DREG_ROOM_MIN (DREG_SEGS * 26)      /* (of eight segments: one) */
#define DREG_SPARE (DREG_SEGS * 26)         /* (one) left when a bank is given its region, for what the .dyn has not; and half the first area's code besides, in a region that is not the plugin's own - what its banks call is translated there again */
#define DREG_WANT_MIN 16                    /* a bank the .dyn has little or nothing of */
static void dreg_view(uint8_t i);
static void dreg_bank(void);
static void rc_set(void) {
    uint8_t sh = dreg.n > 2 ? 2 : dreg.n > 1;
    rc_mask = (GB_RC_MASK >> sh) & ~7u;
    rc_off = (uint16_t) dreg.cur * (0x800u >> sh);
}
// region r's copy of the routines at a segment's start: its share of the
// small tables in the instructions of s_lookup that use them
// (drc_rc_sites, gb_drc_asm.s)
static void lin_open_hi(uint16_t hi, uint16_t seg);
static void rc_patch(uint8_t r, uint16_t seg) {
    uint8_t sh = dreg.n > 2 ? 2 : dreg.n > 1;
    uint16_t mask = (GB_RC_MASK >> sh) & ~7u, off = (uint16_t) r * (0x800u >> sh);
    lin_open_hi(r ? (uint16_t) (3 + r) << 4 : drc_lin_hi, seg);
    for (uint8_t i = 0; i < DRC_RC_SITES; i++) {
        uint16_t s = drc_rc_sites[i];
        if (s & 0x8000) *(volatile uint16_t __far*) MK_FP(0x1000, s & 0x7FFF) = mask;
        else *(volatile uint16_t __far*) MK_FP(0x1000, s) = *(const uint16_t __far*) (drc_stubs + s) + off;
    }
    gbd_lin_close();
}
static uint8_t seg_own(uint16_t seg) {
    uint8_t s = seg >> 12;
    // (dynamic regions: the table and the code are the region in view's)
    if (!drc_rx_seg) return dreg.cur && s >= 4 && s <= 0xC;
    return s == 4 || (s >= drc_rx_seg && s < 0xC);
}
static uint8_t seg_shared(uint16_t seg) {
    uint8_t s = seg >> 12;
    return drc_rx_seg && ((s >= 5 && s < drc_rx_seg) || s == 0xC);
}
static uint16_t lin_prev;
static void lin_open_hi(uint16_t hi, uint16_t seg);
// the plugin's own region in view (gb_main.c: the state is read there
// through its segment D000h)
void gbd_reg_home(void) {
    if (dreg.cur) { dreg_view(0); return; }
    uint8_t home = drc_lin_hi >> 4;
    if (!drc_rx_seg || drc_reg_c0 == home) return;
    drc_reg_c0 = home;
    outportb(0xC0, home);
}
static void lin_open_hi(uint16_t hi, uint16_t seg) {
    lin_prev = inportw(WS_CART_EXTBANK_RAM_PORT);
    outportb(WS_CART_BANK_FLASH_PORT, WS_CART_BANK_FLASH_ENABLE);
    outportw(WS_CART_EXTBANK_RAM_PORT, (hi | seg >> 12) & drc_lin_mask);
}
void gbd_bank_open(uint16_t bank) {
    lin_open_hi(bank & 0xFFF0, (bank & 0xF) << 12);
}
void gbd_lin_open(uint16_t seg) {
    lin_open_hi(seg_own(seg) ? (uint16_t) drc_reg_c0 << 4 : drc_lin_hi, seg);
}
void gbd_lin_close(void) {
    outportb(WS_CART_BANK_FLASH_PORT, WS_CART_BANK_FLASH_DISABLE);
    outportw(WS_CART_EXTBANK_RAM_PORT, lin_prev);
}
// The region the copies are going to (drc_lz.c0, not whole yet) has this
// segment already, or its first part: 1. What is written to the segment
// from now on has to go there too - the copy does not come by again.
// (Patch 488: it did not. Wario Land 3's far call in the high RAM was
// translated anew, for another bank, while a region had its copy of the
// RAM's segment and still waited for the plugin's two: the block was in
// every region but that one, where the dispatcher - or the block itself,
// after its own bank write - went on in bytes that were never written.
// A black screen on the console after the language's choice.)
static uint8_t lz_has(uint8_t c0, uint16_t seg) {
    if (c0 != drc_lz.c0) return 0;
    // (the image's banks kept in the file come first, lz_job: until
    // then the segment's bank there may be one of them)
    for (uint8_t k = 0; k < drc_lz.late_n; k++) {
        const uint8_t *e = drc_lz.late[k];
        if (e[1] && (e[1] >> 4 == c0 || e[0] >> 4 == c0)) return 0;
    }
    uint8_t s = seg >> 12;
    uint8_t i = s == 0xC ? drc_rx_seg - 5 : s - 5;      // (its place in the order, lz_seg)
    return i < drc_lz.i || (i == drc_lz.i && drc_lz.off);
}
// (src: not in the RAM window) a segment every region has the same: into all
static void lin_put_all(uint16_t seg, uint16_t off, const void __far *src, uint16_t n) {
    for (uint8_t i = 0; i < drc_reg_n; i++) {
        // (an image's region not whole yet gets it with its copy, and
        // its banks may still hold the image's sections: gbd_aot_need -
        // but for the segments its copy is past)
        if (drc_aot == 1 && !LZ_OK(drc_reg_list[i]) && !lz_has(drc_reg_list[i], seg)) continue;
        lin_open_hi((uint16_t) drc_reg_list[i] << 4, seg);
        _fmemcpy(MK_FP(0x1000, off), src, n);
        gbd_lin_close();
    }
}
void gbd_lin_put(uint16_t seg, uint16_t off, const void __far *src, uint16_t n) {
    if (seg_shared(seg)) {
        lin_put_all(seg, off, src, n);
        return;
    }
    gbd_lin_open(seg);
    _fmemcpy(MK_FP(0x1000, off), src, n);
    gbd_lin_close();
}
// the region of the bank in view, in view (not while a block runs: its
// own code would move - gb_drc_asm.s, reg_switch, does it there)
void gbd_reg_sync(void) {
    if (!drc_rx_seg || drc_aot == 2) return;    // (the builder chooses its region itself)
    uint8_t r = AOT_REG[gb.romx_bank & 0xFF];
    if (r && r != drc_reg_c0) {
        if (LZ_OK(r) != 2) gbd_aot_need();    // (not whole yet, or its lists old)
        drc_reg_c0 = r;
        outportb(0xC0, r);
    }
}

// dynamic regions: region i in view. Where the next block goes is each
// region's; an exit waiting to be joined is the region left's, and is
// not (it comes to the dispatcher again the next time).
static void dreg_view(uint8_t i) {
    if (i == dreg.cur) return;
    dreg.seg[dreg.cur] = code_seg >> 12;
    dreg.top[dreg.cur] = code_top;
    code_seg = (uint16_t) dreg.seg[i] << 12;
    code_top = dreg.top[i];
    dreg.cur = i;
    rc_set();
    drc_link = 0;
    drc_dlink = 0;
    // (the variable first: an interrupt puts the view back from it)
    drc_reg_c0 = i ? 3 + i : (uint8_t) (drc_lin_hi >> 4);
    outportb(0xC0, drc_reg_c0);
    drc_reg_moves++;
}
// the room a region has left, in units of 256 bytes
static uint16_t dreg_room(uint8_t i) {
    uint16_t seg = i == dreg.cur ? code_seg : (uint16_t) dreg.seg[i] << 12;
    uint16_t top = i == dreg.cur ? code_top : dreg.top[i];
    return ((DREG_LAST - seg) >> 12) * 0xCFu + (top < CODE_LIMIT ? (CODE_LIMIT - top) >> 8 : 0);
}
// everything forgotten (flush): the plugin's own region alone again. The
// others keep their copy of the plugin's code (dreg.made).
static void dreg_reset(void) {
    dreg_view(0);
    for (uint8_t i = 1; i < DREG_MAX; i++) dreg.use[i] = 0;
    memset(dreg.want, 0, sizeof(dreg.want));
    dreg.use[0] = 1;
    dreg.full[0] = 0;
    dreg.n = 1;
    rc_set();
    memset(AOT_REG, 0, 0x100);
    if (drc_reg_multi) {
        drc_reg_multi = 0;
        gbv_line_set();
    }
}

// (the state's banks, gb_map.h GB_ST_BANK: nothing else comes here)
void gbd_ps_open(uint8_t bank) {
    lin_prev = inportw(WS_CART_EXTBANK_RAM_PORT);
    outportb(WS_CART_BANK_FLASH_PORT, WS_CART_BANK_FLASH_ENABLE);
    outportw(WS_CART_EXTBANK_RAM_PORT, (bank ^ drc_ps_x) & drc_lin_mask);
}
void gbd_ps_put(uint8_t bank, uint16_t off, const void __far *src, uint16_t n) {
    gbd_ps_open(bank);
    _fmemcpy(MK_FP(0x1000, off), src, n);
    gbd_lin_close();
}
void gbd_ps_get(uint8_t bank, uint16_t off, void __far *dst, uint16_t n) {
    gbd_ps_open(bank);
    _fmemcpy(dst, MK_FP(0x1000, off), n);
    gbd_lin_close();
}

// where the next block goes (gb_main.c: an image's state brought back
// keeps them - the code in the PSRAM is not the state's)
void gbd_code_pos(uint16_t *seg, uint16_t *top, uint8_t set) {
    // (set: an image's state brought back - its small tables may know
    // blocks of the last segment thrown away since, aot_rt_flush, and
    // the exit it had still to join may have been one of them: the join
    // would be written into whatever is there now)
    if (set) {
        code_seg = *seg; code_top = *top;
        drc_link = 0; drc_dlink = 0;
        memset((uint8_t*) DRC_RC0, 0xFF, 0x800);
        memset((uint8_t*) DRC_RCX, 0xFF, 0x800);
    }
    else { *seg = code_seg; *top = code_top; }
}
// (a state's load that keeps what is translated, gb_main.c: where the
// next block goes, how many there are, the count of flushes, and whether
// any block takes the cartridge's RAM for sure)
void gbd_keep(uint16_t *v, uint8_t set) {
    if (set) {
        code_seg = v[0]; code_top = v[1]; drc_blocks = v[2];
        if (v[4]) drc_cart_assumed = 1;
        drc_link = 0; drc_dlink = 0;
    } else {
        v[0] = code_seg; v[1] = code_top; v[2] = drc_blocks; v[3] = drc_flushes; v[4] = drc_cart_assumed;
    }
}
uint8_t gbd_dreg_n(void) {
    return dreg.n;
}
// (dynamic regions, a state's load: the regions are the console's as they
// are now, not the state's - which may be another run's, with regions
// this one has not made)
void gbd_dreg_keep(uint8_t *v, uint8_t set) {
    if (set) {
        memcpy(&dreg, v, sizeof(dreg));
        memcpy(AOT_REG, v + sizeof(dreg), 0x100);
        rc_set();
        // (the small tables are the state's: their places were filled
        // for the shares there were then)
        if (dreg.n > 1) {
            memset((uint8_t*) DRC_RC0, 0xFF, 0x800);
            memset((uint8_t*) DRC_RCX, 0xFF, 0x800);
        }
        drc_reg_multi = v[sizeof(dreg) + 0x100];
        drc_home_c0 = drc_lin_hi >> 4;
    } else {
        memcpy(v, &dreg, sizeof(dreg));
        memcpy(v + sizeof(dreg), AOT_REG, 0x100);
        v[sizeof(dreg) + 0x100] = drc_reg_multi;
    }
}
static void code_bank(uint16_t seg) {
    code_seg = seg;
    gbd_lin_put(seg, 0, drc_stubs, drc_stubs_size);
    if (dreg.n > 1) rc_patch(dreg.cur, seg);    // (dynamic regions: its share of the small tables)
    code_top = drc_stubs_size;
}

// a bit for each first place in the table: is there a block in ROM whose
// first place it is? scan_block asks, at every instruction from the
// sixth, whether a block already starts there, and nearly always none
// does: the bit says so without the table being searched (find was 4% of
// the time at Race Drivin's start, and the asking twice that). In the
// room after DRC_EBUF's 4 KiB.
#define DRC_HAS ((uint8_t*) GB_DRC_HAS)
// (patch 499: 4,096 bits, two of the table's first places to a bit - 512
// bytes; the other 512 are the maps' priority bits now, gb_map.h GB_BGPRI.
// A bit set where no block starts costs scan_block a look in the table)
#define HAS_N 4096
#define HAS_AT(h) DRC_HAS[((h) & (HAS_N - 1)) >> 3]
static const uint8_t bit_of[8] = { 1, 2, 4, 8, 16, 32, 64, 128 };

// the region in view emptied (the only one, but with dynamic regions)
static void flush1(void) {
    memset((uint8_t*) DRC_RC0, 0xFF, 0x800);        // (no address is FFFFh: both small tables empty)
    memset((uint8_t*) DRC_RCX, 0xFF, 0x800);
    gbd_lin_open(DRC_TABLE_SEG);
    _fmemset(MK_FP(0x1000, 0), 0, 0x8000);
    _fmemset(MK_FP(0x1000, 0x8000), 0, 0x8000);
    gbd_lin_close();
    code_bank(DRC_CODE_SEG);
    drc_link = 0;
    drc_dlink = 0;
    drc_flushes++;
}
static void flush(void) {
    if (DREG_ON) dreg_reset();
    memset(DRC_HAS, 0, HAS_N / 8);
    flush1();
}

// (gb_main.c: a state brought back - nothing translated is its)
void gbd_flush(void) {
    flush();
}

static uint16_t hash(uint16_t pc, uint16_t key) {
    return (pc ^ (pc >> 6) ^ (key << 5)) & (TABLE_N - 1);
}

#define E(b) (code[code_top++] = (uint8_t) (b))
static inline void EW(uint16_t w) {
    *(uint16_t*) (code + code_top) = w;
    code_top += 2;
}
#define ADDR(x) ((uint16_t) (uintptr_t) &(x))

// a write from translated code that is not plain memory (gb_drc_asm.s:
// s_wrt); drc_must: whether the dispatcher is needed after it: 1 an
// interrupt can be taken now, or the time to the next event has run out
// (or the first ROM area has another bank); 2 the second ROM area has
// another bank (the dispatcher if the code is there); 0 on with the block
void gbd_write(uint16_t a, uint8_t v) {
    if (a < 0x8000) {
        uint16_t k0 = drc_key0, kx = drc_keyx;
        gbf_write(a, v);
        drc_must = drc_key0 != k0 ? 1 : drc_keyx != kx ? 2 : 0;
        // (gbf_plat_ram: the dispatcher now, which forgets the blocks)
        if (drc_cart_break || drc_key0_break) { drc_must = 1; drc_interp = 1; }
    } else {
        // An event that is due (a block goes on to its end past the
        // event's cycle) is done before a register is written: the write
        // may set the next event from the time now, and the one that was
        // due would never be looked at. Super Mario Land lost its STAT
        // interrupt that way on the frames a timer interrupt came just
        // before it, and its picture was drawn with the status bar's
        // scroll for a frame (patches 160-166).
        if (a >= 0xFF00 && gbf_cyc <= 0) gbf_host_event();
        if (a >= 0xFF00 && a < 0xFF80) gbf_io_write(a & 0xFF, v);
        else gbf_write(a, v);
        drc_must = a >= 0xFF00 && ((gb.ime && (gb_ie & gb_io[GB_IF] & 0x1F)) || gbf_cyc <= 0);
    }
}

// what P1 reads for each selection of rows (bits 5 and 4), with the keys
// held now (gb_drc_asm.s: s_p1)
void gbd_keys(void) {
    for (uint8_t i = 0; i < 4; i++) {
        uint8_t low = 15;
        if (!(i & 1)) low &= ~(gb.keys & 15);
        if (!(i & 2)) low &= ~(gb.keys >> 4);
        drc_p1_tab[i] = 0xC0 | i << 4 | low;
    }
}

/* ---- the translator ---- */

#if 0   // (in op_inf since patch 174)
static const uint8_t __far op_len[256] = {
    1,3,1,1,1,1,2,1, 3,1,1,1,1,1,2,1, 2,3,1,1,1,1,2,1, 2,1,1,1,1,1,2,1,
    2,3,1,1,1,1,2,1, 2,1,1,1,1,1,2,1, 2,3,1,1,1,1,2,1, 2,1,1,1,1,1,2,1,
    1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1,
    1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1,
    1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1,
    1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1,
    1,1,3,3,3,1,2,1, 1,1,3,2,3,3,2,1, 1,1,3,1,3,1,2,1, 1,1,3,1,3,1,2,1,
    2,1,1,1,1,1,2,1, 2,1,3,1,1,1,2,1, 2,1,1,1,1,1,2,1, 2,1,3,1,1,1,2,1 };
#endif
// machine cycles (a conditional one not taken)
#if 0   // (in op_inf since patch 174)
static const uint8_t __far op_cyc[256] = {
    1,3,2,2,1,1,2,1, 5,2,2,2,1,1,2,1, 1,3,2,2,1,1,2,1, 3,2,2,2,1,1,2,1,
    2,3,2,2,1,1,2,1, 2,2,2,2,1,1,2,1, 2,3,2,2,3,3,3,1, 2,2,2,2,1,1,2,1,
    1,1,1,1,1,1,2,1, 1,1,1,1,1,1,2,1, 1,1,1,1,1,1,2,1, 1,1,1,1,1,1,2,1,
    1,1,1,1,1,1,2,1, 1,1,1,1,1,1,2,1, 2,2,2,2,2,2,1,2, 1,1,1,1,1,1,2,1,
    1,1,1,1,1,1,2,1, 1,1,1,1,1,1,2,1, 1,1,1,1,1,1,2,1, 1,1,1,1,1,1,2,1,
    1,1,1,1,1,1,2,1, 1,1,1,1,1,1,2,1, 1,1,1,1,1,1,2,1, 1,1,1,1,1,1,2,1,
    2,3,3,4,3,4,2,4, 2,4,3,1,3,6,2,4, 2,3,3,1,3,4,2,4, 2,4,3,1,3,1,2,4,
    3,3,2,1,1,4,2,4, 4,1,4,1,1,1,2,4, 3,3,2,1,1,4,2,4, 3,2,4,1,1,1,2,4 };
#endif

// the flags an instruction writes (bits 0-2: Z, H, C) and needs (bits
// 3-5); 40h: it ends the block; 80h: it may leave the block (all the
// flags are needed, where the Game Boy has them)
#define FZ 1
#define FH 2
#define FC 4
#define FALL 7
#define RD(x) ((x) << 3)
#define F_END 0x40
#define F_OUT 0x80

// The bytes being translated: read once, where they are (the ROM's
// segments, the work RAM, the high RAM), not a call of gbf_read for each
// look at each byte (a block's translation took about 9,000 cycles)
uint8_t tbuf[128];
uint16_t tbase;
static uint8_t tlen;
static inline uint8_t rb(uint16_t a) {
    uint16_t o = a - tbase;
    return o < tlen ? tbuf[o] : gbf_read(a);
}
static void tfill(uint16_t pc) {
    tbase = pc;
    uint16_t top = pc < 0x4000 ? 0x4000 : pc < 0x8000 ? 0x8000 : pc >= 0xC000 && pc < gbc_wtop ? gbc_wtop : pc >= 0xFF80 ? 0xFFFF : pc;
    uint16_t n = top - pc;
    if (n > sizeof(tbuf)) n = sizeof(tbuf);
    tlen = n;
    if (!n) return;
    if (pc < 0x8000) _fmemcpy(tbuf, MK_FP(drc_segtab[pc >= 0x4000], pc), n);
    else memcpy(tbuf, (const uint8_t*) (pc - GB_OFS), n);
}

// the instructions left to the interpreter: 08h, 10h, 39h, 76h, E8h, F8h
// and the eleven that are none (D3h, DBh, DDh, E3h, E4h, EBh, ECh, EDh,
// F4h, FCh, FDh), a bit each. (A switch until patch 174: seventeen
// compares for every instruction translated.)
static const uint8_t interp_bits[32] = {
    0x00, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x40, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x08, 0x28, 0x18, 0x38, 0x10, 0x30
};
static inline uint8_t interp_op(uint8_t op, uint8_t cb) {
    (void) cb;
    return interp_bits[op >> 3] >> (op & 7) & 1;
}

// what an instruction does with the flags and whether it can leave the
// block: by opcode from a table (the function below, for every opcode: the
// translator spent a tenth of its time in it), but for CB's, which go by
// their second byte
static const uint8_t __far op_flags_tab[256] = {
    0x00, 0x00, 0x80, 0x00, 0x03, 0x03, 0x00, 0x07, 0xC0, 0x06, 0x00, 0x00, 0x03, 0x03, 0x00, 0x07,
    0xC0, 0x00, 0x80, 0x00, 0x03, 0x03, 0x00, 0x27, 0xC0, 0x06, 0x00, 0x00, 0x03, 0x03, 0x00, 0x27,
    0x80, 0x00, 0x80, 0x00, 0x03, 0x03, 0x00, 0x37, 0x80, 0x06, 0x00, 0x00, 0x03, 0x03, 0x00, 0x02,
    0x80, 0x00, 0x80, 0x00, 0x83, 0x83, 0x80, 0x06, 0x80, 0x06, 0x00, 0x00, 0x03, 0x03, 0x00, 0x26,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0xC0, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x27, 0x27, 0x27, 0x27, 0x27, 0x27, 0x27, 0x27,
    0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x27, 0x27, 0x27, 0x27, 0x27, 0x27, 0x27, 0x27,
    0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07,
    0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07,
    0x80, 0x00, 0x80, 0xC0, 0x80, 0x00, 0x07, 0xC0, 0x80, 0xC0, 0x80, 0x07, 0x80, 0xC0, 0x27, 0xC0,
    0x80, 0x00, 0x80, 0xC0, 0x80, 0x00, 0x07, 0xC0, 0x80, 0xC0, 0x80, 0xC0, 0x80, 0xC0, 0x27, 0xC0,
    0x80, 0x00, 0x80, 0xC0, 0xC0, 0x00, 0x07, 0xC0, 0x07, 0xC0, 0x80, 0xC0, 0xC0, 0xC0, 0x07, 0xC0,
    0x00, 0x07, 0x00, 0x00, 0xC0, 0x38, 0x07, 0xC0, 0x07, 0x00, 0x00, 0x00, 0xC0, 0xC0, 0x07, 0xC0
};
static inline uint8_t op_flags(uint8_t op, uint8_t cb) {
    if (op != 0xCB) return op_flags_tab[op];
    uint8_t cx = cb >> 6, cy = (cb >> 3) & 7;
    if ((cb & 7) == 6 && cx != 1) return F_OUT;     // (the write to (HL) may leave)
    if (cx == 0) return FALL | ((cy == 2 || cy == 3) ? RD(FC) : 0);
    if (cx == 1) return FZ | FH;
    return 0;
}
#if 0
__attribute__((noinline)) static uint8_t op_flags_all(uint8_t op, uint8_t cb) {
    if (interp_op(op, cb)) return F_END | F_OUT;
    uint8_t x = op >> 6, y = (op >> 3) & 7, z = op & 7;
    if (x == 1) return z == 6 ? 0 : y == 6 ? F_OUT : 0;
    if (x == 2 || (x == 3 && z == 6)) return FALL | ((y == 1 || y == 3) ? RD(FC) : 0);
    if (x == 0) {
        switch (z) {
        case 0: return y == 0 ? 0 : y == 3 ? F_END | F_OUT : F_OUT;
        case 1: return (op & 8) ? FH | FC : 0;
        case 2: return (y & 1) ? 0 : F_OUT;
        case 3: return 0;
        case 4: case 5: return y == 6 ? F_OUT | FZ | FH : FZ | FH;
        case 6: return y == 6 ? F_OUT : 0;
        default:
            if (y < 4) return FALL | (y >= 2 ? RD(FC) : 0);
            if (y == 4) return FALL | RD(FH | FC);      // DAA
            if (y == 5) return FH;
            if (y == 6) return FH | FC;
            return FH | FC | RD(FC);
        }
    }
    switch (z) {
    case 0:
        if (y < 4) return F_OUT;
        return y == 4 ? F_OUT : 0;      // (LDH (n), A may leave: io_write)
    case 1:
        if (!(op & 8)) return op == 0xF1 ? FALL : 0;
        return op == 0xF9 ? 0 : F_END | F_OUT;
    case 2:
        if (y < 4) return F_OUT;
        return (y == 4 || y == 5) ? F_OUT : 0;
    case 3:
        if (y == 0) return F_END | F_OUT;
        if (y == 1) {
            uint8_t cx = cb >> 6, cy = (cb >> 3) & 7;
            if ((cb & 7) == 6 && cx != 1) return F_OUT;     // (the write to (HL) may leave)
            if (cx == 0) return FALL | ((cy == 2 || cy == 3) ? RD(FC) : 0);
            if (cx == 1) return FZ | FH;
            return 0;
        }
        return 0;       // DI, EI
    case 4: return F_OUT;
    case 5: return (op & 8) ? F_END | F_OUT : (op == 0xF5 ? RD(FALL) : 0);
    default: return F_END | F_OUT;      // RST
    }
}
#endif

#define MAXI 40
uint16_t i_pc[MAXI + 1];
// (patch 468: i_live and i_fa at fixed places of the internal RAM, FDB0h and
// FDD8h, 40 bytes each - room in the C data for an image's variables;
// gb_asm.s has the addresses too)
#define i_live ((uint8_t*) 0xFDB0)   // the flags needed before each instruction
// BC, DE, HL before each instruction, when the block's own code says what
// they are (LD rr, nn and then only INC, DEC and the like) and that is an
// address in the work RAM or the high RAM: its place in the internal RAM
// (0: not known, or elsewhere). An access through the register is then an
// access to that place, with nothing to check.
uint16_t i_dir[3][MAXI];
// (an i_dir that is the cartridge's RAM, A000h-BFFFh, the address itself;
// any other is the internal RAM's place, by the rule: gb_map.h. gbswan's
// "below A000h" no longer tells them apart: the work RAM is at D000h-EFFFh)
#define DIR_CART(d) ((d) >= 0xA000 && (d) < 0xC000)
// (the Color's work RAM banks mapped, gbf_hw.c gbc_wmap: D000h-DFFFh is
// not at the rule's place, the routines reach it; gbc_wtop is E000h, or
// D000h then. Everything is translated again when that changes)
#define WRAM_DIRECT(a) ((a) >= 0xC000 && (a) < gbc_wtop)
// ... and what part of the memory their high byte says they point into,
// when the block's own code says what that byte is or lies between (LD H,
// n; LD rr, nn; then INC and DEC of it or of the pair): 1 the tiles'
// patterns or the work RAM (read and written where they are, with nothing
// to check), 2 the video memory (read so), 3 and 4 the two ROM areas (read
// through their segments). Race Drivin' reads its tables by LD H, n / LD
// L, A / LD r, (HL): 54 bytes of code and six instructions a read came to
// 4 and one.
uint8_t i_cls[3][MAXI];
// (class 5: D000h-DFFFh for sure, the work RAM's banks mapped: es:[address]
// with ES = gbc_wseg)
#define CLS_WMAP(lo, hi) (gbc_wmap && (lo) >= 0xD0 && (hi) <= 0xDF ? 5 : 0)
uint8_t n_ins;

// the translator's state
static uint8_t fl;          // the flags: 0 in AH, 1 in the V30MZ's
static uint8_t hfix;        // (in the V30MZ's) H: 0 is AF, 1 is clear, 2 is set
static int8_t nst, nmem;    // N: what it is (-1: what drc_n has), what drc_n is known to have
static uint16_t cyc;        // cycles not yet taken off gbf_cyc
static uint8_t live;        // the flags needed before the instruction being translated
uint16_t blk_pc;
uint8_t in_ram;
// by opcode, in one place for the two passes (three tables until patch
// 174, a far read each): what it does with the flags (op_flags_tab), then
// its length (bits 0-1), its cycles (bits 2-4), whether scan_block has
// something of its own to do for it (bit 5: LD rr, nn, LD B / D / H, n,
// LDH A, (n), EI; and CB, whose flags are by its second byte), whether
// it changes or uses what scan_block knows of BC, DE, HL (bit 6) and
// whether it is left to the interpreter (bit 7: interp_op). gb_asm.s,
// gbd_scan_fast, does the instructions with neither 5 nor (once
// something is known) 6
const uint8_t op_inf[256][2] = {
    { 0x00, 0x05 }, { 0x00, 0x2F }, { 0x80, 0x49 }, { 0x00, 0x49 }, { 0x03, 0x45 }, { 0x03, 0x45 }, { 0x00, 0x6A }, { 0x07, 0x05 },
    { 0xC0, 0x97 }, { 0x06, 0x49 }, { 0x00, 0x09 }, { 0x00, 0x49 }, { 0x03, 0x45 }, { 0x03, 0x45 }, { 0x00, 0x4A }, { 0x07, 0x05 },
    { 0xC0, 0x86 }, { 0x00, 0x2F }, { 0x80, 0x49 }, { 0x00, 0x49 }, { 0x03, 0x45 }, { 0x03, 0x45 }, { 0x00, 0x6A }, { 0x27, 0x05 },
    { 0xC0, 0x0E }, { 0x06, 0x49 }, { 0x00, 0x09 }, { 0x00, 0x49 }, { 0x03, 0x45 }, { 0x03, 0x45 }, { 0x00, 0x4A }, { 0x27, 0x05 },
    { 0x80, 0x0A }, { 0x00, 0x2F }, { 0x80, 0x49 }, { 0x00, 0x49 }, { 0x03, 0x45 }, { 0x03, 0x45 }, { 0x00, 0x6A }, { 0x37, 0x05 },
    { 0x80, 0x0A }, { 0x06, 0x49 }, { 0x00, 0x49 }, { 0x00, 0x49 }, { 0x03, 0x45 }, { 0x03, 0x45 }, { 0x00, 0x4A }, { 0x02, 0x05 },
    { 0x80, 0x0A }, { 0x00, 0x0F }, { 0x80, 0x49 }, { 0x00, 0x09 }, { 0x83, 0x4D }, { 0x83, 0x4D }, { 0x80, 0x4E }, { 0x06, 0x05 },
    { 0x80, 0x0A }, { 0x06, 0x49 }, { 0x00, 0x49 }, { 0x00, 0x09 }, { 0x03, 0x05 }, { 0x03, 0x05 }, { 0x00, 0x0A }, { 0x26, 0x05 },
    { 0x00, 0x45 }, { 0x00, 0x45 }, { 0x00, 0x45 }, { 0x00, 0x45 }, { 0x00, 0x45 }, { 0x00, 0x45 }, { 0x00, 0x49 }, { 0x00, 0x45 },
    { 0x00, 0x45 }, { 0x00, 0x45 }, { 0x00, 0x45 }, { 0x00, 0x45 }, { 0x00, 0x45 }, { 0x00, 0x45 }, { 0x00, 0x49 }, { 0x00, 0x45 },
    { 0x00, 0x45 }, { 0x00, 0x45 }, { 0x00, 0x45 }, { 0x00, 0x45 }, { 0x00, 0x45 }, { 0x00, 0x45 }, { 0x00, 0x49 }, { 0x00, 0x45 },
    { 0x00, 0x45 }, { 0x00, 0x45 }, { 0x00, 0x45 }, { 0x00, 0x45 }, { 0x00, 0x45 }, { 0x00, 0x45 }, { 0x00, 0x49 }, { 0x00, 0x45 },
    { 0x00, 0x45 }, { 0x00, 0x45 }, { 0x00, 0x45 }, { 0x00, 0x45 }, { 0x00, 0x45 }, { 0x00, 0x45 }, { 0x00, 0x49 }, { 0x00, 0x45 },
    { 0x00, 0x45 }, { 0x00, 0x45 }, { 0x00, 0x45 }, { 0x00, 0x45 }, { 0x00, 0x45 }, { 0x00, 0x45 }, { 0x00, 0x49 }, { 0x00, 0x45 },
    { 0x80, 0x49 }, { 0x80, 0x49 }, { 0x80, 0x49 }, { 0x80, 0x49 }, { 0x80, 0x49 }, { 0x80, 0x49 }, { 0xC0, 0xC5 }, { 0x80, 0x49 },
    { 0x00, 0x05 }, { 0x00, 0x05 }, { 0x00, 0x05 }, { 0x00, 0x05 }, { 0x00, 0x05 }, { 0x00, 0x05 }, { 0x00, 0x09 }, { 0x00, 0x05 },
    { 0x07, 0x05 }, { 0x07, 0x05 }, { 0x07, 0x05 }, { 0x07, 0x05 }, { 0x07, 0x05 }, { 0x07, 0x05 }, { 0x07, 0x09 }, { 0x07, 0x05 },
    { 0x27, 0x05 }, { 0x27, 0x05 }, { 0x27, 0x05 }, { 0x27, 0x05 }, { 0x27, 0x05 }, { 0x27, 0x05 }, { 0x27, 0x09 }, { 0x27, 0x05 },
    { 0x07, 0x05 }, { 0x07, 0x05 }, { 0x07, 0x05 }, { 0x07, 0x05 }, { 0x07, 0x05 }, { 0x07, 0x05 }, { 0x07, 0x09 }, { 0x07, 0x05 },
    { 0x27, 0x05 }, { 0x27, 0x05 }, { 0x27, 0x05 }, { 0x27, 0x05 }, { 0x27, 0x05 }, { 0x27, 0x05 }, { 0x27, 0x09 }, { 0x27, 0x05 },
    { 0x07, 0x05 }, { 0x07, 0x05 }, { 0x07, 0x05 }, { 0x07, 0x05 }, { 0x07, 0x05 }, { 0x07, 0x05 }, { 0x07, 0x09 }, { 0x07, 0x05 },
    { 0x07, 0x05 }, { 0x07, 0x05 }, { 0x07, 0x05 }, { 0x07, 0x05 }, { 0x07, 0x05 }, { 0x07, 0x05 }, { 0x07, 0x09 }, { 0x07, 0x05 },
    { 0x07, 0x05 }, { 0x07, 0x05 }, { 0x07, 0x05 }, { 0x07, 0x05 }, { 0x07, 0x05 }, { 0x07, 0x05 }, { 0x07, 0x09 }, { 0x07, 0x05 },
    { 0x07, 0x05 }, { 0x07, 0x05 }, { 0x07, 0x05 }, { 0x07, 0x05 }, { 0x07, 0x05 }, { 0x07, 0x05 }, { 0x07, 0x09 }, { 0x07, 0x05 },
    { 0x80, 0x09 }, { 0x00, 0x4D }, { 0x80, 0x0F }, { 0xC0, 0x13 }, { 0x80, 0x0F }, { 0x00, 0x11 }, { 0x07, 0x0A }, { 0xC0, 0x11 },
    { 0x80, 0x09 }, { 0xC0, 0x11 }, { 0x80, 0x0F }, { 0x07, 0x66 }, { 0x80, 0x0F }, { 0xC0, 0x1B }, { 0x27, 0x0A }, { 0xC0, 0x11 },
    { 0x80, 0x09 }, { 0x00, 0x4D }, { 0x80, 0x0F }, { 0xC0, 0x85 }, { 0x80, 0x0F }, { 0x00, 0x11 }, { 0x07, 0x0A }, { 0xC0, 0x11 },
    { 0x80, 0x09 }, { 0xC0, 0x11 }, { 0x80, 0x0F }, { 0xC0, 0x85 }, { 0x80, 0x0F }, { 0xC0, 0x85 }, { 0x27, 0x0A }, { 0xC0, 0x11 },
    { 0x80, 0x0E }, { 0x00, 0x4D }, { 0x80, 0x09 }, { 0xC0, 0x85 }, { 0xC0, 0x85 }, { 0x00, 0x11 }, { 0x07, 0x0A }, { 0xC0, 0x11 },
    { 0x07, 0x12 }, { 0xC0, 0x05 }, { 0x80, 0x13 }, { 0xC0, 0x85 }, { 0xC0, 0x85 }, { 0xC0, 0x85 }, { 0x07, 0x0A }, { 0xC0, 0x11 },
    { 0x00, 0x2E }, { 0x07, 0x0D }, { 0x00, 0x09 }, { 0x00, 0x05 }, { 0xC0, 0x85 }, { 0x38, 0x11 }, { 0x07, 0x0A }, { 0xC0, 0x11 },
    { 0x07, 0x4E }, { 0x00, 0x09 }, { 0x00, 0x13 }, { 0x00, 0x25 }, { 0xC0, 0x85 }, { 0xC0, 0x85 }, { 0x07, 0x0A }, { 0xC0, 0x11 },
};
static uint8_t i_known;         // (scan_block: the first instruction i_dir and i_cls are written for; FFh: none)
uint8_t i_inf[MAXI];     // (scan_block: each instruction's second byte of op_inf)
static uint8_t after_ei;    // the instruction after EI: whatever leaves the block goes to the dispatcher
static uint8_t l_k;         // (patch 585) translating: what L is thought to hold - as the block is come to, then by its LD L, n (0: not known)
static uint8_t idle;        // the block is a loop that waits: 1 on memory, 2 on LY, 3 on STAT
                            // (4 CP (HL) on HL, 5 on the byte at HL)
static uint8_t idle_i;      // ... and this instruction is its jump back
static uint8_t cur_i;       // the instruction being translated
static uint16_t cur_dir;    // the place its access through BC, DE or HL is known to be at (i_dir), or 0
static uint16_t cur_cart;   // ... or the address, when that is in the cartridge's RAM
static uint8_t cur_cls;     // ... or the part of the memory (i_cls), or 0
static uint8_t cur_wait;    // translating a waiting loop's read of STAT: the modes it goes round in
static uint8_t idle_first;  // translating that loop's first instruction (its read of STAT)
static uint8_t stat_at[3], stat_mask[3], n_stat;   // such loops inside the block: their STAT reads, the modes
static uint8_t stat_jr[3], stat_fw[3];      // ... their jumps back, the flags their tests write (Z 8, N 4, H 2, C 1)
// two such loops one after the other (the second's read straight after
// the first's jump back), done by one call: the first's read, the second's
// (FFh: none); while translated, where the call's byte for the cycles
// between them is and where its jnc is (gb_drc_asm.s, s_wait_stat2)
static uint8_t fuse_r1, fuse_r2;
static uint16_t fuse_cyc_at, fuse_j;
static uint8_t idle_modes;  // (on STAT) the modes it goes round in, when that is all it depends on (else 0)

static const uint8_t __far R8[8] = { 5, 1, 6, 2, 7, 3, 0xFF, 0 };  // B C D E H L - A: CH CL DH DL BH BL AL
static const uint8_t __far R16[4] = { 1, 2, 3, 5 };                // BC DE HL SP: CX DX BX BP

// the flags into AH
static void mat(void) {
    if (!fl) return;
    E(0x9F);                                    // lahf
    if (hfix == 1) { E(0x80); E(0xE4); E(0xEF); }   // and ah, EFh
    else if (hfix == 2) { E(0x80); E(0xCC); E(0x10); }  // or ah, 10h
    fl = 0;
}
// before code that changes the V30MZ's flags
static void clob(void) {
    if (fl && live) mat();
    else if (fl) { fl = 0; /* (not needed: AH is as wrong as they are) */ }
}
// C into CF, before an instruction that takes it or keeps it (the rest of
// the V30MZ's flags are then that instruction's)
static void carry_in(void) {
    if (!fl) { E(0xD0); E(0xEC); }              // shr ah, 1
}
static void nflush(void) {
    if (nst >= 0 && nst != nmem) {
        E(0xC6); E(0x06); EW(ADDR(drc_n)); E(nst ? 0x40 : 0);
        nmem = nst;
    }
}
static uint16_t stub_off[ST_COUNT];     // (drc_stub_offs, copied: gbd_init)

// The slow ways out of line. An access through a pointer was "is it the
// work RAM: do it, jump over the rest; the rest": the jump, taken every
// time, was four cycles of the ten (17% of the translated code's time in
// ZAS and in Race Drivin' was in those jumps). The rest - the high RAM,
// the ROM, the routine - is now written apart (9000h-97FFh while a block
// is translated) and put after the block's code, or, when the place the
// tests jump from would be too far for a short jump, in the middle of it
// with a jump over; each ends with a jump back to after the access.
// While it is written, `code` points there and code_top is where it was:
// what is relative to the place (the calls, the jump back) is noted and
// put right when the piece is moved to its place.
#define COLD_SCR ((uint8_t*) GB_COLD_SCR)
#define COLD_SIZE 0x700     // (B700h-B7FFh: AOT_REG, gb_drc.h)
#define COLD_MAX 8
static struct {
    uint16_t pos, len, base;
    uint16_t rel[4], pj[3], poff[3];
    uint8_t nrel, npatch;
} cold[COLD_MAX];
#ifndef COLD_MASK
#define COLD_MASK 4
#endif
static uint8_t cold_n, in_cold, cold_off, cold_fail;
static uint16_t cold_used, cold_first;
static uint8_t es_ram;     // (below: sure_es)
static uint8_t *cold_code;
static uint16_t cold_top;
static void cold_flush(uint8_t jump);
static void cold_begin(void) {
    if (cold_n == COLD_MAX || cold_used > COLD_SIZE - 96) cold_flush(1);
    cold_code = code;
    cold_top = code_top;
    cold[cold_n].pos = cold_used;
    cold[cold_n].base = code_top;
    cold[cold_n].nrel = cold[cold_n].npatch = 0;
    code = COLD_SCR + cold_used - code_top;
    in_cold = 1;
    es_ram = 0;
}
// (the test at j, in the block's code, jumps to here)
static void cold_label(uint16_t j) {
    uint8_t n = cold[cold_n].npatch++;
    cold[cold_n].pj[n] = j;
    cold[cold_n].poff[n] = code_top - cold[cold_n].base;
    if (!cold_first || j < cold_first) cold_first = j;
}
static void cold_rel(void) {
    if (in_cold) cold[cold_n].rel[cold[cold_n].nrel++] = code_top - cold[cold_n].base;
}
static void cold_back(uint16_t done) {
    E(0xE9);
    cold_rel();
    EW(done - (code_top + 2));
}
static void cold_end(void) {
    cold[cold_n].len = code_top - cold[cold_n].base;
    cold_used += cold[cold_n].len;
    code = cold_code;
    code_top = cold_top;
    in_cold = 0;
    es_ram = 0;
    cold_n++;
}
static void cold_flush(uint8_t jump) {
    if (!cold_n) return;
    if (jump) {
        E(0xE9);
        EW(cold_used);
    }
    for (uint8_t i = 0; i < cold_n; i++) {
        uint16_t at = code_top, d = at - cold[i].base;
        memcpy(code + at, COLD_SCR + cold[i].pos, cold[i].len);
        for (uint8_t k = 0; k < cold[i].nrel; k++)
            *(uint16_t*) (code + at + cold[i].rel[k]) -= d;
        for (uint8_t k = 0; k < cold[i].npatch; k++) {
            uint16_t t = at + cold[i].poff[k] - cold[i].pj[k];
            if (t > 127) cold_fail = 1;     // (too far: the block is translated again without this)
            code[cold[i].pj[k] - 1] = t;
        }
        code_top += cold[i].len;
    }
    cold_n = 0;
    cold_used = 0;
    cold_first = 0;
}

// The Game Boy's cycles left to the next event are in DI while translated
// code runs (patch 190: "sub word [gbf_cyc], n" at every block's end was
// four cycles and a half on the console, 2,450 times a frame in ZAS; "sub
// di, n" is one and a half). Everything else - the routines, the C side -
// has them in gbf_cyc: DI is put there before a routine is called or
// jumped to, and taken back after a call (the routines use DI as they
// please). After the bytes that follow the call, for the routines that
// have some and come back after them (STUB_DATA: cyc_load is then the
// caller's to write). Not for the routines called most (STUB_KEEP): those
// leave DI alone on their short ways and see to gbf_cyc themselves on the
// long ones (gb_drc_asm.s: s_rd, s_wrt, s_lookup), so a read or a write
// through them costs no more than before.
static void cyc_store(void) { E(0x89); E(0x3E); EW(ADDR(gbf_cyc)); }    // mov [gbf_cyc], di
static void cyc_load(void) { E(0x8B); E(0x3E); EW(ADDR(gbf_cyc)); }     // mov di, [gbf_cyc]
#define STUB_DATA(st) ((st) == ST_WRT || (st) == ST_WAIT_STAT || (st) == ST_VREG || (st) == ST_FAR \
    || (st) == ST_BANKX || (st) == ST_UNR_DE || (st) == ST_UNR_BC || (st) == ST_WAIT_LCG || (st) == ST_RECT)
#define STUB_KEEP(st) ((st) == ST_RD || (st) == ST_RDT || (st) == ST_WRT || (st) == ST_WRV || (st) == ST_POP \
    || (st) == ST_INC_HL || (st) == ST_DEC_HL || (st) == ST_DAA || (st) == ST_P1 || (st) == ST_BANK0 \
    || (st) == ST_STAT || (st) == ST_LY || (st) == ST_WAIT_STAT || (st) == ST_WAIT_STAT2 || (st) == ST_EXIT_DYN || (st) == ST_EXIT_DYN_F || (st) == ST_CPD || (st) == ST_UNR_DE || (st) == ST_UNR_BC)
static void call_stub(uint8_t st) {
    es_ram = 0;
    if (!STUB_KEEP(st)) cyc_store();
    E(0xE8);
    cold_rel();
    EW(stub_off[st / 3] - (code_top + 2));
    if (!STUB_KEEP(st) && !STUB_DATA(st)) cyc_load();
}
static void jmp_stub(uint8_t st) {
    es_ram = 0;
    if (!STUB_KEEP(st)) cyc_store();
    E(0xE9);
    cold_rel();
    EW(stub_off[st / 3] - (code_top + 2));
}
// the cycles so far off the count (the V30MZ's flags are changed)
// (the Color at double speed, gb_dbl: an instruction's cycles count half,
// the odd halves carried from one to the next within the block)
// (an image is built for one speed, aot_dbl - tools/gb2wsc.py, the list's
// FB08h: the builder runs nothing, the Color is at its normal speed there)
static uint8_t ds_frac;
static uint8_t aot_dbl;
// (drc_spd_fixed: the plugin with a list that says the game's speed -
// gb_main.c, dyn_flags. The blocks are for aot_dbl whatever the speed is
// now, as an image's; those of the other speed have keys of their own,
// gbd_run_frame, and the switch throws nothing away)
uint8_t drc_spd_fixed;
static uint8_t tr_odd;
void gbd_speed_fix(void) { aot_dbl = 1; drc_spd_fixed = 1; }
// The blocks of the speed the others are not for (a game's first frames
// before its switch, a game that plays at both): the same table, the
// bank's key with bit 14, in drc_key0 and drc_keyx themselves - so the
// routines' lookups, the joined exits and the small tables are each
// speed's own (the first area's small table has no key in it: cleared at
// the switch). The table's hash drops the bit.
uint16_t drc_kodd;
static void kodd_set(uint16_t v) {
    drc_kodd = v;
    drc_key0 = (gb.rom0_bank + 1) | v;
    drc_keyx = (gb.romx_bank + 1) | v;
    memset((uint8_t*) DRC_RC0, 0xFF, 0x800);
}
static uint8_t ds_cyc(uint8_t n) {
    if (!((drc_aot == 2 || drc_spd_fixed) ? (tr_odd ? !aot_dbl : aot_dbl) : gb_dbl)) return n;
    n += ds_frac;
    ds_frac = n & 1;
    return n >> 1;
}
static void sub_cyc(void) {
    if (!cyc) return;
    E(0x83); E(0xEF); E(cyc);                   // sub di, n
    cyc = 0;
}

// Code in RAM whose operands change (a program that writes the n of an LD
// r, n or the address of a jump before running it): the operands that
// have been seen to change are read from the RAM as the code runs, and
// are not compared when the block is entered. tmpl_req: the bytes of the
// block (a bit each, 128) to be read so; tmpl_can: those that could be,
// found as it is translated (the operands of LD r, n; LD rr, nn; JP nn;
// JR e; CALL nn in a block wholly in the work RAM or the high RAM).
// ram_direct: 1, the block's bytes are in the internal RAM, where the
// work RAM and the high RAM are; 2 (patch 509), in a mapped bank of the
// work RAM, D000h-DFFFh, read through ES - Shantae keeps a JP nn for each
// of its objects there and changes the nn as the object goes from one
// thing to the next: each was translated in up to six forms, entered
// through the dispatcher every time.
static uint8_t tmpl_req[16], tmpl_can[16], ram_direct;
// (where a block of len bytes at pc is, as ram_direct)
static uint8_t ram_where(uint16_t pc, uint8_t len) {
    if ((pc >= 0xC000 && pc <= gbc_wtop - len) || (pc >= 0xFF80 && pc <= 0xFFFF - len)) return 1;
    if (gbc_wmap && gbc_wtop == 0xD000 && pc >= 0xD000 && pc <= 0xE000 - len) return 2;
    return 0;
}
static uint8_t tmpl_bit(uint16_t a) {
    uint16_t o = a - blk_pc;
    return o < 128 && (tmpl_req[o >> 3] >> (o & 7) & 1);
}
// (the form of the block being made has no operand read as the code runs:
// all its bytes are the ones compared when it is entered)
static uint8_t ram_plain(void) {
    for (uint8_t k = 0; k < 16; k++)
        if (tmpl_req[k]) return 0;
    return 1;
}
// the n bytes at a are an operand that can be read as the code runs: is it?
static uint8_t operand(uint16_t a, uint8_t n) {
    if (!in_ram || !ram_direct) return 0;
    uint16_t o = a - blk_pc;
    if (o + n > 128) return 0;
    uint8_t dyn = 0;
    for (uint8_t k = 0; k < n; k++) {
        tmpl_can[(o + k) >> 3] |= 1 << ((o + k) & 7);
        if (tmpl_req[(o + k) >> 3] >> ((o + k) & 7) & 1) dyn = 1;
    }
    if (dyn) for (uint8_t k = 0; k < n; k++) tmpl_req[(o + k) >> 3] |= 1 << ((o + k) & 7);
    return dyn;
}
// what the instruction that reads such an operand, at a, has for its
// address - emitted right before that instruction: in a mapped bank ES is
// loaded and "es:" comes first
static void wseg_es(void);
static uint16_t operand_at(uint16_t a) {
    if (ram_direct != 2) return a - GB_OFS;
    wseg_es();
    E(0x26);
    return a;
}

// N at a jump to code in ROM: is it written there before anything reads
// it? What writes H writes N, and what reads N (DAA, PUSH AF) reads H: the
// table has it. Then drc_n need not be stored before the jump ("mov byte
// [drc_n], n" is three cycles and a half on the console at nearly every
// exit). An interrupt taken between the two blocks pushes and pops the old
// N with AF, and the code there then writes it all the same.
static uint8_t n_dead(uint16_t a) {
    for (uint8_t k = 0; k < 16; k++) {
        if (a >= 0x7FFE || (drc_aot && a >= 0x3FFD && a < 0x4000)) return 0;
        uint8_t op = rb(a);
        uint8_t f = op_flags(op, op == 0xCB ? rb(a + 1) : 0);
        if (f & RD(FH)) return 0;
        if (f & FH) return 1;
        if (f & F_END) return 0;
        if ((f & F_OUT) && op != 0xCB) {
            // (a conditional jump, call or return: the other way is not looked at)
            if ((op & 0xE7) == 0x20 || (op >= 0xC0 && (op & 0xE7) == 0xC0) || (op & 0xE7) == 0xC2 || (op & 0xE7) == 0xC4) return 0;
        }
        a += op == 0xCB ? 2 : (op_inf[op][1] & 3);
    }
    return 0;
}
// GB-AOT.md, milestone 4.1: the builder's second pass. The list is
// translated twice: the second time every block goes where it went the
// first (the same code, the same sizes) and its exits to blocks that are
// in the table are written joined, as the dispatcher would join them the
// first time they are taken - so the image never writes to its ROM's code.
// A block "is there" in the second pass only once it has been written
// again: its place is before where the next block goes.
static uint8_t aot_pass2;
static uint16_t aot_p1_blocks;
static uint8_t aot_ro;      // (an image whose code is never written: no exit keeps where it went first)
uint16_t drc_aot_moved;     // (blocks the second pass put elsewhere: none, or the image is not made)
static blk_t __far *find(uint16_t pc, uint16_t key);
// (the end of an exit to the address in SI, the cycles taken off DI or, has_cyc 0, none to take)
static void dyn_site(uint8_t has_cyc) {
    // "is it where this exit went the first time? Then there" (s_dyn_first,
    // gb_drc_asm.s; the address, the bank's key and the jump are written
    // by gbd_run_frame the first time through). From a block in the first
    // ROM area the second area's bank is compared too: the same address
    // there is another block under another bank.
    uint8_t lform = blk_pc < 0x4000;
    es_ram = 0;
    if (!(has_cyc)) { E(0x85); E(0xFF); }       // test di, di
    E(0x7E); E(lform ? 22 : 14);                    // jle: the time has run out
    E(0x81); E(0xFE); EW(0xFFFF);                   // cmp si, (where it went first)
    // (code never written, GB-AOT.md's FC01h: there is no first time,
    // every address goes by the tables - FFFFh too, which would be taken
    // for the one kept and jump to nowhere)
    E(aot_pass2 == 2 || aot_ro ? 0xEB : 0x75); E(lform ? 13 : 5);   // jne: by the tables
    if (lform) {
        E(0x81); E(0x3E); EW(ADDR(drc_keyx)); EW(0xFFFF);   // cmp word [drc_keyx], (the bank's key then)
        E(0x75); E(5);
    }
    E(0xEA); EW(0); EW(0);                          // jmp far (that block)
    if (aot_pass2 == 2 || aot_ro) { E(0xE9); cold_rel(); EW(stub_off[ST_LOOKUP / 3] - (code_top + 2)); }   // (code never written: by the tables from the first time)
    else { E(0xE8); cold_rel(); EW(stub_off[(lform ? ST_DYN_FIRST_L : ST_DYN_FIRST) / 3] - (code_top + 2)); }
    E(0xE9); cold_rel(); EW(stub_off[ST_EXIT_TIME / 3] - (code_top + 2));
}
// Constant ROM0 -> ROMX exit (target fixed in 4000h-7FFFh): checks drc_keyx
// only on the hit path, loading SI only on miss or timeout.
static void dyn_const_site(uint16_t target, uint8_t has_cyc) {
    es_ram = 0;
    if (!has_cyc) { E(0x85); E(0xFF); }             // test di, di
    E(0x7E); E(19);                                 // jle T
    E(0x81); E(0x3E); EW(ADDR(drc_keyx)); EW(0xFFFF);   // cmp word [drc_keyx], key
    E(aot_pass2 == 2 || aot_ro ? 0xEB : 0x75); E(5);    // jne M (code never written: always)
    E(0xEA); EW(0); EW(0);                          // jmp (patched to EB / E9 / EA)
    E(0xBE); EW(target);                            // M: mov si, target
    if (aot_pass2 == 2 || aot_ro) { E(0xE9); cold_rel(); EW(stub_off[ST_LOOKUP / 3] - (code_top + 2)); }
    else { E(0xE8); cold_rel(); EW(stub_off[ST_DYN_FIRST_C / 3] - (code_top + 2)); }
    E(0xBE); EW(target);                            // T: mov si, target
    E(0xE9); cold_rel(); EW(stub_off[ST_EXIT_TIME / 3] - (code_top + 2));
}
// (a block of an image's other speed, gbd_run_frame: key bit 14)
#define KEY_ODD 0x4000
static uint16_t loop_body;  // in a block that starts with a call for a whole loop: where the loop's own code starts (0: no such call)
// leave for a known address; link: the dispatcher may join the jump to
// the block there
static void aot_want(uint16_t target);
static void exit_to(uint16_t target, uint8_t extra) {
    if (drc_aot == 2) aot_want(target);
    mat();
    uint8_t link = in_ram ? target == blk_pc : (target < 0x4000 || (blk_pc >= 0x4000 && target >= 0x4000 && target < 0x8000));
    if (!(link && !in_ram && !after_ei && nst >= 0 && nst != nmem && n_dead(target))) nflush();
    if (after_ei) {
        if (cyc + extra) { E(0x83); E(0xEF); E(cyc + extra); }
        E(0xC7); E(0x06); EW(ADDR(gb) + GB_PC); EW(target);
        E(0xC7); E(0x06); EW(ADDR(drc_link)); EW(0);
        jmp_stub(ST_EXIT);
        return;
    }
    if (!link && in_ram) {
        // (patch 605) Code in RAM, a known address: by the routine that
        // looks for the block, as an address in SI is (exit_dyn). It was
        // by s_exit, which found nothing to do - no event, no interrupt:
        // those are looked for when the time runs out, as for any block -
        // and came to that routine all the same, 50 cycles later: Donkey
        // Kong Country's menu takes four such exits at every line.
        if (cyc + extra) { E(0x83); E(0xEF); E(cyc + extra); }
        E(0xBE); EW(target);                    // mov si, target
        jmp_stub(cyc + extra ? ST_EXIT_DYN_F : ST_EXIT_DYN);
        return;
    }
    if (!link && !in_ram) {
        // (not to be joined: the table is looked in by the routine)
        if (cyc + extra) { E(0x83); E(0xEF); E(cyc + extra); }
        if (blk_pc < 0x4000 && target >= 0x4000 && target < 0x8000) {
            dyn_const_site(target, cyc + extra != 0);
        } else {
            E(0xBE); EW(target);                // mov si, target
            dyn_site(cyc + extra != 0);
        }
        return;
    }
    if (cyc + extra) { E(0x83); E(0xEF); E(cyc + extra); }      // sub di, n
    else { E(0x85); E(0xFF); }                                  // (or test di, di)
    if (loop_body && target == blk_pc && !in_cold && (int16_t) (loop_body - (code_top + 2)) >= -128) {
        // (a loop to the block's own start, near enough: jg short there,
        // and the way out after it. Was jle +5 and a jmp near, the jump
        // a turn three bytes longer: Race Drivin' draws through such loops)
        uint8_t back = loop_body - (code_top + 2);
        E(0x7F); E(back);                                       // jg short
        E(0xC7); E(0x06); EW(ADDR(gb) + GB_PC); EW(target);
        E(0xC7); E(0x06); EW(ADDR(drc_link)); EW(0);
        jmp_stub(ST_EXIT);
        return;
    }
    if (aot_pass2 && link && !in_ram && !(loop_body && target == blk_pc)) {
        // (the second pass: joined now, as gbd_run_frame joins an exit
        // the first time it is taken; the time's way out as ever, with
        // nothing for the dispatcher to join)
        blk_t __far *t = in_cold ? 0 : find(target, target < 0x4000 ? drc_key0 : drc_keyx);
        uint16_t at = code_top + 2;     // (where the jump is: drc_link)
        int16_t near8 = t ? (int16_t) (t->off - at) : 0;
        if (t && t->seg == code_seg && near8 >= -128 && near8 <= 127) {
            E(0x7F); E((uint8_t) near8);            // jg there
            E(0xEB); E(0x03);                       // jmp short (the time's way out)
            E(0x90); E(0x90); E(0x90);
        } else if (t && t->seg == code_seg) {
            E(0x7E); E(0x05);
            E(0xE9); EW(t->off - (at + 3)); E(0x90); E(0x90);
        } else if (t) {
            E(0x7E); E(0x05);
            E(0xEA); EW(t->off); EW(t->seg);
        } else {
            E(0x7E); E(0x05);
            E(0xE9); EW(2); E(0x90); E(0x90);
        }
        E(0xC7); E(0x06); EW(ADDR(gb) + GB_PC); EW(target);
        E(0xC7); E(0x06); EW(ADDR(drc_link)); EW(0);
        E(0xC7); E(0x06); EW(ADDR(drc_link_seg)); EW(code_seg);
        jmp_stub(ST_EXIT);
        return;
    }
    E(0x7E); E(0x05);                           // jle +5
    uint16_t site = code_top;
    if (loop_body && target == blk_pc) {
        // (a loop with a routine called at its start, for all its turns at
        // once: round to after that call, not through it every turn)
        uint16_t rel = loop_body - (code_top + 3);
        E(0xE9); EW(rel); E(0x90); E(0x90);
        link = 0;
    } else {
        E(0xE9); EW(2); E(0x90); E(0x90);       // jmp near (to the next line, until joined)
    }
    E(0xC7); E(0x06); EW(ADDR(gb) + GB_PC); EW(target);
    E(0xC7); E(0x06); EW(ADDR(drc_link)); EW(link ? site : 0);
    if (link) { E(0xC7); E(0x06); EW(ADDR(drc_link_seg)); EW(code_seg); }
    jmp_stub(ST_EXIT);
}
// leave for the address in SI
static void exit_dyn(uint8_t extra) {
    mat();
    nflush();
    if (cyc + extra) { E(0x83); E(0xEF); E(cyc + extra); }
    if (after_ei) {
        E(0x89); E(0x36); EW(ADDR(gb) + GB_PC);     // mov [gb.pc], si
        jmp_stub(ST_EXIT);
        return;
    }
    if (in_ram) {
        jmp_stub(cyc + extra ? ST_EXIT_DYN_F : ST_EXIT_DYN);
        return;
    }
    dyn_site(cyc + extra != 0);
}
// the instruction at pc is the interpreter's
static void exit_interp(uint16_t pc) {
    mat();
    nflush();
    sub_cyc();
    E(0xC7); E(0x06); EW(ADDR(gb) + GB_PC); EW(pc);
    E(0xC6); E(0x06); EW(ADDR(drc_interp)); E(1);
    jmp_stub(ST_EXIT);
}

// "cmp; jb slow; cmp; jae high" on the address in BX (hl) or SI: the fast
// case, the work RAM (and its echo's place), follows; returns where the
// two jumps' distances go. "high" (slow_starts) sends the high RAM back
// to the fast case too: its place in the internal RAM is by the same
// rule (programs keep counters and pointers' targets there)
static uint16_t range_check(uint8_t hl) {
    if (hl) { E(0x80); E(0xFF); E(0xC0); } else { E(0x81); E(0xFE); EW(0xC000); }
    E(0x72); E(0);
    uint16_t j = code_top;
    // (to DFFFh: the echo above it, E000h-FDFFh, is the routines'. Until
    // patch 176 the block took it for its own, at [address - 6000h]: not
    // the work RAM but 8000h-9DFFh, where the translator now keeps things)
    if (hl) { E(0x80); E(0xFF); E(gbc_wtop >> 8); } else { E(0x81); E(0xFE); EW(gbc_wtop); }
    E(0x73); E(0);
    return j;
}
// the work RAM's banks mapped (gbc_wmap): D000h-DFFFh at gbc_wseg:address,
// in the block, not through the routines ("is it D000h-DFFFh; ES = the
// bank's segment", then the caller's instruction on es:[bx or si], then
// wmap_else). Returns where the two jumps to what follows are counted from
static uint16_t wmap_open(uint8_t hl) {
    if (hl) { E(0x80); E(0xFF); E(0xD0); } else { E(0x81); E(0xFE); EW(0xD000); }
    E(0x72); E(0);                                  // jb not
    uint16_t j = code_top;
    if (hl) { E(0x80); E(0xFF); E(0xE0); } else { E(0x81); E(0xFE); EW(0xE000); }
    E(0x73); E(0);                                  // jae not
    es_ram = 0; E(0x8E); E(0x06); EW(ADDR(gbc_wseg));   // mov es, [gbc_wseg]
    E(0x26);                                        // es:
    return j;
}
static uint16_t wmap_else(uint16_t j, uint8_t hl) {
    E(0xEB); E(0);
    uint16_t done = code_top;
    code[j - 1] = code_top - j;
    uint16_t j2 = j + (hl ? 5 : 6);
    code[j2 - 1] = code_top - j2;
    return done;
}
// the same, where the address is D000h or above for sure (the cold
// pieces): "below E000h; ES = the bank's segment"
static uint16_t wmap_open_hi(uint8_t hl) {
    if (hl) { E(0x80); E(0xFF); E(0xE0); } else { E(0x81); E(0xFE); EW(0xE000); }
    E(0x73); E(0);                                  // jae not
    uint16_t j = code_top;
    es_ram = 0; E(0x8E); E(0x06); EW(ADDR(gbc_wseg));   // mov es, [gbc_wseg]
    E(0x26);                                        // es:
    return j;
}

// a pattern's byte (8000h-97FFh) written in the block, not through the
// routines (gbcswan keeps the patterns as the WS's 4bpp tiles: byte N at
// GB_TILES + 2N - (N & 1), the VRAM's bank 1 4000h on; gb_map.h): "is it
// a pattern (lo: from 8000h too)", then the byte. SI is lost. Returns
// where the jumps to what follows are counted from (wmap_else's way: pat_else)
static uint16_t pat_j1, pat_j2;
// (drc_slim: neither these nor the mapped banks' ways in the slow ways of
// read_to and write_from - a block whose slow way is then too far from its
// test even without the pieces put apart is translated again so)
static uint8_t drc_slim;
// (a run done at once by s_unr_*: the instruction after it, and where the
// jump over its one-by-one code is to be written)
static uint8_t unr_end;
static uint16_t unr_patch;
// (gb_drc_asm.s, copy_do: the copy goes to the patterns, as WS tiles)
uint8_t copy_pat, copy_last;
uint16_t copy_dseg;      // (copy_do: the destination's segment)
static void pat_write(uint8_t r, uint8_t imm, uint8_t hl, uint8_t lo) {
    pat_j1 = 0;
    if (lo) {
        if (hl) { E(0x80); E(0xFF); E(0x80); } else { E(0x81); E(0xFE); EW(0x8000); }
        E(0x72); E(0);                              // jb not
        pat_j1 = code_top;
    }
    if (hl) { E(0x80); E(0xFF); E(0x98); } else { E(0x81); E(0xFE); EW(0x9800); }
    E(0x73); E(0);                                  // jae not
    pat_j2 = code_top;
    if (hl) {
        E(0x89); E(0xDE);                           // mov si, bx
        E(0x83); E(0xE6); E(0xFE);                  // and si, -2
        E(0x01); E(0xDE);                           // add si, bx (2N - (N & 1))
    } else {
        E(0xD1); E(0xE6);                           // shl si, 1
        E(0xF7); E(0xC6); EW(2);                    // test si, 2
        E(0x74); E(1);                              // jz +1
        E(0x4E);                                    // dec si
    }
    if (gb_cgb) { E(0x03); E(0x36); EW(ADDR(gbc_vofs)); }   // add si, [gbc_vofs] (the VRAM's bank)
    if (r != 0xFF) { E(0x88); E(0x84 | r << 3); EW(GB_TILES); }     // mov [si + GB_TILES], r
    else { E(0xC6); E(0x84); EW(GB_TILES); E(imm); }
    E(0xC6); E(0x06); EW(ADDR(gbv_pat_dirty)); E(1);                // mov byte [gbv_pat_dirty], 1 (gb_video.c, sprites)
    if (gb_cgb) {
        // (the solid layer, gb_video.c: the row's plane 3 = NOT (plane 0
        // OR plane 1); AX and the flags kept - they are A and F)
        E(0x9C); E(0x50);                           // pushf; push ax
        E(0x83); E(0xE6); E(0xFC);                  // and si, -4
        E(0x8B); E(0x84); EW(GB_TILES);             // mov ax, [si + GB_TILES]
        E(0x0A); E(0xC4);                           // or al, ah
        E(0xF6); E(0xD0);                           // not al
        E(0x88); E(0x84); EW(GB_TILES + 3);         // mov [si + GB_TILES + 3], al
        E(0x58); E(0x9D);                           // pop ax; popf
    }
}
static uint16_t pat_else(void) {
    E(0xEB); E(0);
    uint16_t done = code_top;
    if (pat_j1) code[pat_j1 - 1] = code_top - pat_j1;
    code[pat_j2 - 1] = code_top - pat_j2;
    return done;
}

// (patch 484) The work RAM's banks mapped: an access through a pointer
// that is not in C000h-CFFFh is in D000h-DFFFh far more often than in the
// high RAM, the ROM or the video memory (Wario Land 3 keeps what moves in
// a level there), and that way came last of the slow ones: the test for
// the high RAM, for the ROM, two for the bank, 28 cycles and more on the
// console. Now first of them, where the fast test's "jae" lands - it is
// D000h or above there, so one test, "below E000h": 20 cycles. The caller
// writes its instruction on es:[bx or si] after this (the prefix is here)
// and then calls slow_starts, which sends the rest on from this test;
// wfirst_done is the jump over the slow ways, for SLOW_ENDS.
static uint16_t wfirst_j, wfirst_done;
static uint8_t wmap_first(uint16_t j, uint8_t hl) {
    wfirst_j = 0;
    if (!gbc_wmap || drc_slim || gbc_wtop != 0xD000) return 0;
    E(0xEB); E(0);
    wfirst_done = code_top;
    uint16_t fast = j + (hl ? 5 : 6);
    code[fast - 1] = code_top - fast;               // D000h and above: here
    if (hl) { E(0x80); E(0xFF); E(0xE0); } else { E(0x81); E(0xFE); EW(0xE000); }
    E(0x73); E(0);                                  // jae: the rest (slow_starts)
    wfirst_j = code_top;
    es_ram = 0; E(0x8E); E(0x06); EW(ADDR(gbc_wseg));   // mov es, [gbc_wseg]
    E(0x26);                                        // es:
    return 1;
}
// the fast case is done: jump over the slow one, which starts here
// (wr: a write, which IE, FFFFh, is not for here: an interrupt may be due)
static uint16_t slow_starts(uint16_t j, uint8_t hl, uint8_t wr) {
    E(0xEB); E(0);
    uint16_t done = code_top;
    // (the pieces written apart so far, if they are few, here, where
    // nothing falls into them: put after the access they were jumped over
    // by a jump the access' own jump landed on - ten cycles for four at
    // every read after a PUSH)
    if (cold_n && !in_cold && cold_used <= 32) cold_flush(0);
    uint16_t fast = j + (hl ? 5 : 6);
    if (wfirst_j) { code[wfirst_j - 1] = code_top - wfirst_j; wfirst_j = 0; }  // (wmap_first: from its "jae")
    else code[fast - 1] = code_top - fast;
    E(0x81); E(hl ? 0xFB : 0xFE); EW(0xFF80);       // cmp bx/si, FF80h
    if (wr) {
        E(0x72); E(6);                              // jb slow
        E(0x81); E(hl ? 0xFB : 0xFE); EW(0xFFFF);
        E(0x75);                                    // jne fast
        uint8_t rel = fast - (code_top + 1);
        E(rel);
    } else {
        E(0x73);                                    // jae fast
        uint8_t rel = fast - (code_top + 1);
        E(rel);
    }
    code[j - 1] = code_top - j;
    return done;
}
// (too far for the jump: the block again without the pieces put apart, which is what can make it so)
#define SLOW_ENDS(done) do { if (code_top - (done) > 127) cold_fail = 1; code[(done) - 1] = code_top - (done); } while (0)

// An access to a known address in the cartridge's RAM: "is it plain RAM
// and enabled; ES = its segment", then the caller's instruction on
// es:[address]; cart_else: "jmp done", and the usual code follows for when
// it is not
// (cart_sure: this block is translated taking the cartridge's RAM for
// plain RAM that is enabled, as it is now - no test, and for a known
// address no other way at all. Everything translated is forgotten the
// first time that stops being so, and nothing is taken for sure after:
// gbf_plat_ram, gbd_run_frame)
uint8_t drc_cart_assumed, drc_cart_break, drc_cart_unsure;
uint16_t drc_cart_breaks;
static uint8_t cart_sure;
// (es_ram: ES is the cartridge's RAM here for sure - the access before
// this one in the block's line loaded it and nothing since has called a
// routine, loaded ES or been a place other code comes to: four accesses
// in a row, as Super Mario Land 2 has them, load it once)
// (es_ram 2: ES is the work RAM's bank in view, mapped - gbc_wseg - for
// sure: wseg_es, for a class 5 access)
static void wseg_es(void) {
    if (es_ram != 2 || in_cold) { E(0x8E); E(0x06); EW(ADDR(gbc_wseg)); }    // mov es, [gbc_wseg]
    es_ram = in_cold ? 0 : 2;
}
static void sure_es(void) {
    drc_cart_assumed = 1;
    if (es_ram != 1 || in_cold) { E(0x8E); E(0x06); EW(ADDR(drc_ram_seg)); }    // mov es, [drc_ram_seg]
    es_ram = !in_cold;
    E(0x26);                                        // es:
}
static uint16_t cart_open(void) {
    E(0x80); E(0x3E); EW(ADDR(drc_ram_ok)); E(1);   // cmp byte [drc_ram_ok], 1
    E(0x75); E(0);                                  // jne slow
    uint16_t j = code_top;
    es_ram = 0; E(0x8E); E(0x06); EW(ADDR(drc_ram_seg));        // mov es, [drc_ram_seg]
    E(0x26);                                        // es:
    return j;
}
static uint16_t cart_else(uint16_t j) {
    E(0xEB); E(0);
    uint16_t done = code_top;
    code[j - 1] = code_top - j;
    return done;
}

// A read through BX (hl) or SI that is not in the RAM above C000h: from
// the ROM here, by its area's segment (tables are read this way all the
// time); "is the address below 8000h; ES = its area's segment", the
// caller's instruction with an ES prefix follows, then rom_else and the
// routine's call for the rest
static uint16_t rom_open(uint8_t hl) {
    if (hl) { E(0xF6); E(0xC7); E(0x80); } else { E(0xF7); E(0xC6); EW(0x8000); }   // test bh, 80h / test si, 8000h
    E(0x75); E(0);                                  // jnz: not the ROM
    uint16_t j = code_top;
    es_ram = 0; E(0x8E); E(0x06); EW(ADDR(drc_segtab));         // mov es, [drc_segtab]
    if (hl) { E(0x80); E(0xFF); E(0x40); } else { E(0x81); E(0xFE); EW(0x4000); }   // cmp bh, 40h / cmp si, 4000h
    E(0x72); E(4);                                  // jb +4
    es_ram = 0; E(0x8E); E(0x06); EW(ADDR(drc_segtab) + 2);     // mov es, [drc_segtab + 2]
    return j;
}
#define rom_else cart_else

// An access through BX (hl) or SI that may be in the cartridge's RAM, for a
// program that keeps its variables there (Super Mario Land 2: 135 reads
// and 58 writes a frame through the routines, some 57 cycles each on the
// console against 30 here): "is it A000h-BFFFh, plain RAM and enabled; ES
// = its segment", the caller's instruction with an ES prefix follows, then
// cartp_else and the routine's call for the rest. Only once the routines
// have counted enough such accesses (drc_cartp, gb_drc_asm.s): it is 26
// bytes at every access through a pointer.
uint8_t drc_cartp, drc_cart_req;
uint16_t drc_cart_n = 3000;
static uint16_t cartp_j[2];
static uint16_t cartp_open(uint8_t hl) {
    if (hl) { E(0x80); E(0xFF); E(0xA0); } else { E(0x81); E(0xFE); EW(0xA000); }   // cmp bh, A0h / cmp si, A000h (a Game Boy address)
    E(0x72); E(0);                                  // jb: not it
    uint16_t j1 = code_top;
    if (hl) { E(0x80); E(0xFF); E(0xC0); } else { E(0x81); E(0xFE); EW(0xC000); }
    E(0x73); E(0);                                  // jae: not it
    uint16_t j2 = code_top;
    uint16_t j3 = 0;
    if (cart_sure) drc_cart_assumed = 1;
    else {
        E(0x80); E(0x3E); EW(ADDR(drc_ram_ok)); E(1);   // cmp byte [drc_ram_ok], 1
        E(0x75); E(0);                                  // jne: not it
        j3 = code_top;
    }
    es_ram = 0; E(0x8E); E(0x06); EW(ADDR(drc_ram_seg));        // mov es, [drc_ram_seg]
    cartp_j[0] = j1; cartp_j[1] = j2;
    return j3;
}
static uint16_t cartp_else(uint16_t j3) {
    E(0xEB); E(0);
    uint16_t done = code_top;
    if (j3) code[j3 - 1] = code_top - j3;
    code[cartp_j[0] - 1] = code_top - cartp_j[0];
    code[cartp_j[1] - 1] = code_top - cartp_j[1];
    return done;
}

// Where HL points as the block is translated (it is translated when it
// is first run, with the registers as the program has them) is where an
// access through it is taken to go, for the cartridge's RAM: that test
// comes first, and the usual tests follow for when it goes elsewhere. A
// variable in the cartridge's RAM is then "cmp bh, A0h / jb / cmp bh,
// C0h / jae / mov es, [seg] / mov al, es:[bx]", 11 cycles on the console
// for 26 (Super Mario Land 2: -590 cycles a frame). The same for the ROM
// (a table read through HL) was tried and dropped: it saved nothing in
// Castlevania II, Batman and SML2, and cost 350 cycles a frame in ZAS,
// where HL goes elsewhere too often. Only while nothing in the block has
// put HL elsewhere (hl_moved), and not when the slow ways are apart or
// the block is being done again without them (a short jump has to pass
// the usual tests). Also for A = A op (HL).
static uint8_t hl_moved;
static uint8_t hl_moves(uint8_t op, uint8_t b1) {
    return op == 0x21 || (op & 0xCF) == 0x09 || op == 0x24 || op == 0x25 || op == 0x26
        || (op >= 0x60 && op <= 0x67 && op != 0x64) || op == 0xE1 || op == 0xF8
        || (op == 0xCB && (b1 & 7) == 4 && (b1 >> 6) != 1);
}
// (what the access itself is, on es:[bx]: written by the caller through emit_es)
static uint8_t pr_r, pr_imm, pr_wr;
static void pr_access(void) {
    if (pr_wr == 2) {                                           // A = A op es:[bx] (pr_r: the operation)
        static const uint8_t __far op_x86[8] = { 0x02, 0x12, 0x2A, 0x1A, 0x22, 0x32, 0x0A, 0x3A };
        if (pr_r == 1 || pr_r == 3) carry_in();
        E(0x26); E(op_x86[pr_r]); E(0x07);
        return;
    }
    if (pr_wr == 3) { E(0x26); E(0xF6); E(0x07); E(pr_imm); return; }   // test byte es:[bx], imm (BIT n, (HL))
    E(0x26);
    if (!pr_wr) { E(0x8A); E(pr_r << 3 | 7); }                  // mov r, es:[bx]
    else if (pr_r != 0xFF) { E(0x88); E(pr_r << 3 | 7); }       // mov es:[bx], r
    else { E(0xC6); E(7); E(pr_imm); }                          // mov byte es:[bx], imm
}
// (patch 491) The builder of an image runs nothing: its registers say
// nothing of where a block's pointers go, and its blocks had none of this
// (Wario Land 3's hottest block, 0E14h: 8.5% of the image's translated
// code, 7.4% of the plugin's). The tool's own run of the game says it,
// better than the registers at a block's first run do: for each
// instruction that reads or writes through HL, BC or DE, where it went
// most of the times it ran - 1 the first ROM area, 2 the second, 3
// D000h-DFFFh. It comes with the list, before the blocks: FFFFh, F9nnh,
// then instructions' addresses and keys, which get n (F900h: the blocks
// again). Kept a byte an instruction, by the .dyn's hash, in the PSRAM
// bank of the plugin's list of blocks waiting (DYN_QSEG, not used while
// the builder runs); two instructions with one hash share a guess, and a
// wrong guess is a test more, never a wrong access.
uint8_t drc_aot_cls;
static uint16_t dyn_hash(uint16_t pc, uint16_t key);
static uint8_t aot_cls(void) {
    uint16_t pc = i_pc[cur_i];
    gbd_lin_open(DYN_QSEG);
    // (volatile: the read stays between the window's two port writes)
    uint8_t c = *(volatile const uint8_t __far*) MK_FP(0x1000, dyn_hash(pc, (pc < 0x4000 ? drc_key0 : drc_keyx) & ~KEY_ODD));
    gbd_lin_close();
    return c;
}
// returns where the jump over the usual tests is counted from (0: nothing taken for likely)
static uint16_t predicted(uint8_t r, uint8_t imm, uint8_t wr) {
    if (in_ram || cold_off || in_cold) return 0;
    uint8_t h = gb.h;
    if (drc_aot == 2) {
        // (the builder: by the instruction, whatever the block did to HL before it)
        uint8_t c = aot_cls();
        h = c == 3 ? 0xD0 : 0xFF;
        if ((c == 1 || c == 2) && wr != 1) {
            // (a read from the ROM, as predicted_pair's: one signed test
            // of the high byte, the area's segment)
            pr_r = r; pr_imm = imm; pr_wr = wr;
            E(0x80); E(0xFF); E(0x40);                          // cmp bh, 40h
            E(c == 1 ? 0x73 : 0x7C); E(0);                      // jae / jl: not that area
            uint16_t j = code_top;
            es_ram = 0; E(0x8E); E(0x06); EW(ADDR(drc_segtab) + (c == 1 ? 0 : 2));  // mov es, [its segment]
            pr_access();
            E(0xEB); E(0);
            uint16_t done = code_top;
            code[j - 1] = code_top - j;
            return done;
        }
    } else if (hl_moved) return 0;
    pr_r = r; pr_imm = imm; pr_wr = wr;
    if (gbc_wmap && h >= 0xD0 && h < 0xE0) {
        // (the work RAM's bank mapped, where HL is now: D000h-DFFFh)
        E(0x80); E(0xFF); E(0xD0);                  // cmp bh, D0h
        E(0x72); E(0);
        uint16_t j1 = code_top;
        E(0x80); E(0xFF); E(0xE0);                  // cmp bh, E0h
        E(0x73); E(0);
        uint16_t j2 = code_top;
        if (es_ram != 2) { E(0x8E); E(0x06); EW(ADDR(gbc_wseg)); }
        es_ram = 0;
        pr_access();
        E(0xEB); E(0);
        uint16_t done = code_top;
        code[j1 - 1] = code_top - j1;
        code[j2 - 1] = code_top - j2;
        return done;
    }
    if (h >= 0xA0 && h < 0xC0 && drc_cartp && cart_sure) {
        drc_cart_assumed = 1;
        E(0x80); E(0xFF); E(0xA0);                  // cmp bh, A0h
        E(0x72); E(0);
        uint16_t j1 = code_top;
        E(0x80); E(0xFF); E(0xC0);                  // cmp bh, C0h
        E(0x73); E(0);
        uint16_t j2 = code_top;
        es_ram = 0; E(0x8E); E(0x06); EW(ADDR(drc_ram_seg));
        pr_access();
        E(0xEB); E(0);
        uint16_t done = code_top;
        code[j1 - 1] = code_top - j1;
        code[j2 - 1] = code_top - j2;
        return done;
    }
    return 0;
}

// (patch 482) The same for a read through BC or DE (LD A, (BC) / (DE),
// the address in SI too) that goes to the ROM: a table read through a
// pointer, where the usual tests - the RAM first - came to a taken jump,
// both areas' segments loaded and some 25 cycles on the console (Wario
// Land 3 builds its list of sprites so, its hottest block). Where the
// pair points as the block is translated says which area: one test of
// its high byte ("cmp dh, 40h / jl" is true below 4000h and from 8000h
// up, the byte taken as signed; "jae" for the first area), the area's
// segment, the read - 12 cycles - and the usual tests after it for when
// it points elsewhere. Only while the block has not loaded the pair's
// high byte before the read (INC and DEC of the pair keep it where it was, nearly
// always), and only for a block translated as it is about to run: the
// registers say nothing in the builder or as a list is read (pre_run).
static uint8_t pr_pair;         // 1 BC, 2 DE: the read being translated is through it
static uint8_t pre_run;
static uint8_t pair_moves(uint8_t op, uint8_t b1) {
    uint8_t k = (op >> 4) & 3;
    if (op < 0x20) return ((op & 0x0F) == 0x01 || (op & 0x0F) == 0x04 || (op & 0x0F) == 0x05 || (op & 0x0F) == 0x06) ? 1 << k : 0;
    if (op >= 0x40 && op < 0x60 && !(op & 0x08)) return (op & 7) != ((op >> 3) & 7) ? 1 << (k & 1) : 0;
    if (op == 0xC1 || op == 0xD1) return 1 << (k & 1);
    if (op == 0xCB && (b1 >> 6) != 1 && (b1 & 7) < 4 && !(b1 & 1)) return 1 << ((b1 & 7) >> 1);
    return 0;
}
static uint16_t predicted_pair(uint8_t r) {
    if (!pr_pair || in_ram || cold_off || in_cold) return 0;
    uint8_t h;
    if (drc_aot == 2) {
        // (the builder: where the tool's run saw this read go, aot_cls)
        h = aot_cls();
        if (h != 1 && h != 2) return 0;
        h = h == 1 ? 0 : 0x40;
    } else {
        if (pre_run) return 0;
        // (looked for here, at the few reads there are, not at every instruction)
        for (uint8_t k = 0; k < cur_i; k++)
            if (pair_moves(rb(i_pc[k]), rb(i_pc[k] + 1)) & pr_pair) return 0;
        h = pr_pair == 1 ? gb.b : gb.d;
    }
    if (h >= 0x80) return 0;
    E(0x80); E(pr_pair == 1 ? 0xFD : 0xFE); E(0x40);            // cmp ch / dh, 40h
    E(h < 0x40 ? 0x73 : 0x7C); E(0);                            // jae / jl: not that area
    uint16_t j = code_top;
    es_ram = 0; E(0x8E); E(0x06); EW(ADDR(drc_segtab) + (h < 0x40 ? 0 : 2));    // mov es, [its segment]
    E(0x26); E(0x8A); E(r << 3 | 4);                            // mov r, es:[si]
    E(0xEB); E(0);
    uint16_t done = code_top;
    code[j - 1] = code_top - j;
    return done;
}

// r (an x86 8 bit register) = the byte at HL (hl) or at SI
static void read_to(uint8_t r, uint8_t hl) {
    if (cur_dir) {
        E(0x8A); E(0x06 | r << 3); EW(cur_dir);     // mov r, [..]
        return;
    }
    if (cur_cls && !cur_cart) {
        if (cur_cls == 5) {
            wseg_es();
            E(0x26); E(0x8A); E(r << 3 | (hl ? 7 : 4));                         // mov r, es:[bx or si]
        } else if (cur_cls >= 3) {
            es_ram = 0; E(0x8E); E(0x06); EW(ADDR(drc_segtab) + (cur_cls == 4 ? 2 : 0));    // mov es, [..]
            E(0x26); E(0x8A); E(r << 3 | (hl ? 7 : 4));                         // mov r, es:[bx or si]
        } else {
            E(0x8A); E(0x80 | r << 3 | (hl ? 7 : 4)); EW(GB_DW);               // mov r, [bx or si - 6000h]
        }
        return;
    }
    clob();
    uint16_t cdone = 0;
    if (cur_cart && cart_sure) {
        sure_es();
        E(0x8A); E(0x06 | r << 3); EW(cur_cart);    // mov r, es:[..]
        return;
    }
    if (cur_cart) {
        uint16_t cj = cart_open();
        E(0x8A); E(0x06 | r << 3); EW(cur_cart);    // mov r, es:[..]
        cdone = cart_else(cj);
    }
    if ((COLD_MASK & 1) && !cold_off && !cur_cart) {
        uint16_t j = range_check(hl), j2 = j + (hl ? 5 : 6);
        E(0x8A); E(0x80 | r << 3 | (hl ? 7 : 4)); EW(GB_DW);   // mov r, [bx or si - 6000h]
        uint16_t done = code_top;
        cold_begin();
        cold_label(j2);                                 // from E000h up: the high RAM?
        if (gbc_wmap) {                                 // (from D000h up: the bank's?)
            uint16_t w = wmap_open_hi(hl);
            E(0x8A); E(r << 3 | (hl ? 7 : 4));          // mov r, es:[bx or si]
            cold_back(done);
            code[w - 1] = code_top - w;
        }
        E(0x81); E(hl ? 0xFB : 0xFE); EW(0xFF80);       // cmp bx/si, FF80h
        E(0x72); E(0);
        uint16_t p = code_top;
        E(0x8A); E(0x80 | r << 3 | (hl ? 7 : 4)); EW(GB_DW);
        cold_back(done);
        code[p - 1] = code_top - p;
        cold_label(j);                                  // below C000h
        uint16_t rj = rom_open(hl);
        E(0x26); E(0x8A); E(r << 3 | (hl ? 7 : 4));     // mov r, es:[bx or si]
        cold_back(done);
        code[rj - 1] = code_top - rj;
        if (hl) { E(0x89); E(0xDE); }                   // mov si, bx
        if (r == 0) {
            call_stub(ST_RD);
        } else {
            call_stub(ST_RDT);
            E(0x8A); E(0x06 | r << 3); EW(ADDR(drc_tmp));
        }
        cold_back(done);
        cold_end();
        return;
    }
    uint16_t pdone = cdone ? 0 : hl ? predicted(r, 0, 0) : predicted_pair(r);
    uint16_t j = range_check(hl);
    E(0x8A); E(0x80 | r << 3 | (hl ? 7 : 4)); EW(GB_DW);   // mov r, [bx or si - 6000h]
    uint16_t wdone = 0;
    uint8_t wf = wmap_first(j, hl);
    if (wf) {
        wdone = wfirst_done;
        E(0x8A); E(r << 3 | (hl ? 7 : 4));          // mov r, es:[bx or si]
    }
    uint16_t done = slow_starts(j, hl, 0);
    uint16_t rj = rom_open(hl);
    E(0x26); E(0x8A); E(r << 3 | (hl ? 7 : 4));     // mov r, es:[bx or si]
    uint16_t rdone = rom_else(rj);
    if (!wf && gbc_wmap && !drc_slim) {
        uint16_t w = wmap_open(hl);
        E(0x8A); E(r << 3 | (hl ? 7 : 4));          // mov r, es:[bx or si]
        wdone = wmap_else(w, hl);
    }
    uint16_t kdone = 0;
    if (drc_cartp && !cdone) {
        uint16_t k = cartp_open(hl);
        E(0x26); E(0x8A); E(r << 3 | (hl ? 7 : 4)); // mov r, es:[bx or si]
        kdone = cartp_else(k);
    }
    if (hl) { E(0x89); E(0xDE); }               // mov si, bx
    if (r == 0) {
        call_stub(ST_RD);
    } else {
        call_stub(ST_RDT);
        E(0x8A); E(0x06 | r << 3); EW(ADDR(drc_tmp));
    }
    SLOW_ENDS(done);
    SLOW_ENDS(rdone);
    if (wdone) SLOW_ENDS(wdone);
    if (cdone) SLOW_ENDS(cdone);
    if (kdone) SLOW_ENDS(kdone);
    if (pdone) SLOW_ENDS(pdone);
}

// the byte at HL (hl) or at SI = r, or = imm when r is FFh; next: the
// address after this instruction
static void write_from(uint8_t r, uint8_t imm, uint8_t hl, uint16_t next) {
    if (cur_dir) {
        if (r != 0xFF) { E(0x88); E(0x06 | r << 3); EW(cur_dir); }      // mov [..], r
        else { E(0xC6); E(0x06); EW(cur_dir); E(imm); }
        return;
    }
    if (cur_cls == 1 && !cur_cart) {
        if (r != 0xFF) { E(0x88); E(0x80 | r << 3 | (hl ? 7 : 4)); EW(GB_DW); }
        else { E(0xC6); E(0x80 | (hl ? 7 : 4)); EW(GB_DW); E(imm); }
        return;
    }
    if (cur_cls == 5 && !cur_cart) {
        wseg_es();
        E(0x26);
        if (r != 0xFF) { E(0x88); E(r << 3 | (hl ? 7 : 4)); }    // mov es:[bx or si], r
        else { E(0xC6); E(hl ? 7 : 4); E(imm); }
        return;
    }
    if (cur_cls == 2 && !cur_cart) {
        // the video memory for sure: its routine, which comes back here
        // (nothing it does can need the dispatcher)
        // (a pattern's byte here, not through the routine: 47 cycles a
        // byte in all with the call, ten here)
        clob();
        pat_write(r, imm, hl, 0);
        uint16_t pdone = pat_else();
        if (r != 0xFF) { E(0x88); E(0x06 | r << 3); EW(ADDR(drc_tmp)); }
        else { E(0xC6); E(0x06); EW(ADDR(drc_tmp)); E(imm); }
        if (hl) { E(0x89); E(0xDE); }
        call_stub(ST_WRV);
        SLOW_ENDS(pdone);
        return;
    }
    mat();
    // (N is stored where the routine is called, which may leave the block:
    // the write to the work RAM itself does not need it - three cycles and
    // a half at every write through a pointer)
    if ((COLD_MASK & 2) && !cold_off && !cur_cart) nflush();
    uint16_t cdone = 0;
    if (cur_cart && cart_sure) {
        sure_es();
        if (r != 0xFF) { E(0x88); E(0x06 | r << 3); EW(cur_cart); }
        else { E(0xC6); E(0x06); EW(cur_cart); E(imm); }
        return;
    }
    if (cur_cart) {
        uint16_t cj = cart_open();
        if (r != 0xFF) { E(0x88); E(0x06 | r << 3); EW(cur_cart); }
        else { E(0xC6); E(0x06); EW(cur_cart); E(imm); }
        cdone = cart_else(cj);
    }
    if ((COLD_MASK & 2) && !cold_off && !cur_cart) {
        uint16_t j = range_check(hl), j2 = j + (hl ? 5 : 6);
        if (r != 0xFF) { E(0x88); E(0x80 | r << 3 | (hl ? 7 : 4)); EW(GB_DW); }
        else { E(0xC6); E(0x80 | (hl ? 7 : 4)); EW(GB_DW); E(imm); }
        uint16_t done = code_top;
        cold_begin();
        cold_label(j2);                                 // from E000h up: the high RAM but IE?
        if (gbc_wmap) {                                 // (from D000h up: the bank's?)
            uint16_t w = wmap_open_hi(hl);
            if (r != 0xFF) { E(0x88); E(r << 3 | (hl ? 7 : 4)); }   // mov es:[bx or si], r
            else { E(0xC6); E(hl ? 7 : 4); E(imm); }
            cold_back(done);
            code[w - 1] = code_top - w;
        }
        E(0x81); E(hl ? 0xFB : 0xFE); EW(0xFF80);       // cmp bx/si, FF80h
        E(0x72); E(0);
        uint16_t p1 = code_top;
        E(0x81); E(hl ? 0xFB : 0xFE); EW(0xFFFF);
        E(0x74); E(0);
        uint16_t p2 = code_top;
        if (r != 0xFF) { E(0x88); E(0x80 | r << 3 | (hl ? 7 : 4)); EW(GB_DW); }
        else { E(0xC6); E(0x80 | (hl ? 7 : 4)); EW(GB_DW); E(imm); }
        cold_back(done);
        code[p1 - 1] = code_top - p1;
        code[p2 - 1] = code_top - p2;
        cold_label(j);                                  // below C000h
        pat_write(r, imm, hl, 1);                       // (a pattern's byte?)
        cold_back(done);
        if (pat_j1) code[pat_j1 - 1] = code_top - pat_j1;
        code[pat_j2 - 1] = code_top - pat_j2;
        if (r != 0xFF) { E(0x88); E(0x06 | r << 3); EW(ADDR(drc_tmp)); }
        else { E(0xC6); E(0x06); EW(ADDR(drc_tmp)); E(imm); }
        if (hl) { E(0x89); E(0xDE); }
        call_stub(ST_WRT);
        EW(next);
        cold_back(done);
        cold_end();
        return;
    }
    uint16_t pdone = hl && !cdone ? predicted(r, imm, 1) : 0;
    uint16_t j = range_check(hl);
    if (r != 0xFF) {
        E(0x88); E(0x80 | r << 3 | (hl ? 7 : 4)); EW(GB_DW);
    } else {
        E(0xC6); E(0x80 | (hl ? 7 : 4)); EW(GB_DW); E(imm);
    }
    uint16_t wdone = 0;
    uint8_t wf = wmap_first(j, hl);
    if (wf) {
        wdone = wfirst_done;
        if (r != 0xFF) { E(0x88); E(r << 3 | (hl ? 7 : 4)); }   // mov es:[bx or si], r
        else { E(0xC6); E(hl ? 7 : 4); E(imm); }
    }
    uint16_t done = slow_starts(j, hl, 1);
    if (!wf && gbc_wmap && !drc_slim) {
        uint16_t w = wmap_open(hl);
        if (r != 0xFF) { E(0x88); E(r << 3 | (hl ? 7 : 4)); }   // mov es:[bx or si], r
        else { E(0xC6); E(hl ? 7 : 4); E(imm); }
        wdone = wmap_else(w, hl);
    }
    uint16_t vdone = 0;
    if (!drc_slim) {
        pat_write(r, imm, hl, 1);               // (a pattern's byte?)
        vdone = pat_else();
    }
    uint16_t kdone = 0;
    if (drc_cartp && !cdone) {
        uint16_t k = cartp_open(hl);
        E(0x26);
        if (r != 0xFF) { E(0x88); E(r << 3 | (hl ? 7 : 4)); }   // mov es:[bx or si], r
        else { E(0xC6); E(hl ? 7 : 4); E(imm); }
        kdone = cartp_else(k);
    }
    if (nst >= 0 && nst != nmem) { E(0xC6); E(0x06); EW(ADDR(drc_n)); E(nst ? 0x40 : 0); }  // (nmem as it was: the other ways have not stored it)
    if (r != 0xFF) {
        E(0x88); E(0x06 | r << 3); EW(ADDR(drc_tmp));
    } else {
        E(0xC6); E(0x06); EW(ADDR(drc_tmp)); E(imm);
    }
    if (hl) { E(0x89); E(0xDE); }
    call_stub(ST_WRT);
    EW(next);
    SLOW_ENDS(done);
    if (wdone) SLOW_ENDS(wdone);
    if (vdone) SLOW_ENDS(vdone);
    if (cdone) SLOW_ENDS(cdone);
    if (kdone) SLOW_ENDS(kdone);
    if (pdone) SLOW_ENDS(pdone);
}

// A = A op x, the Game Boy's operation number (ADD ADC SUB SBC AND XOR OR
// CP); what x is, is written by the caller after the opcode byte
static const uint8_t __far alu_x86[8] = { 0x00, 0x10, 0x28, 0x18, 0x20, 0x30, 0x08, 0x38 };
static void alu_done(uint8_t op) {
    fl = 1;
    hfix = op == 4 ? 2 : op >= 5 && op != 7 ? 1 : 0;
    nst = op == 2 || op == 3 || op == 7;
}

// LDH A, (n) and LD A, (FFnn)
static void io_read(uint8_t n) {
    if (n >= 0x80 || n == GB_P1 || n == GB_SB || n == GB_TMA || n == GB_LCDC || n == GB_SCY || n == GB_SCX
        || (n >= GB_LYC && n <= GB_WX) || (n >= 0x30 && n < 0x40)) {
        E(0xA0); EW(GB_IO(n));                // mov al, [..]
        return;
    }
    clob();
    if (gb_cgb && n == GB_SVBK) {
        // (the bank in view, 0 read as 1, as gbf_io_read gives it, from
        // gbc_svbk with no call - the flags kept in AH first, clob, since
        // OR sets them: Donkey Kong Country reads it on every line, its
        // palettes' routine at CD49h)
        E(0xA0); EW(ADDR(gbc_svbk));            // mov al, [gbc_svbk]
        E(0x0C); E(0xF8);                       // or al, F8h
        return;
    }
    uint8_t c_read = cyc;
    sub_cyc();
    if (n == GB_STAT && cur_wait) {
        if (cur_i == fuse_r1) {
            // (the first of two loops: both waits at once, and on after
            // the second's read; if the routine cannot, the loops as they are)
            call_stub(ST_WAIT_STAT2);
            uint8_t m2 = 0;
            for (uint8_t k = 0; k < n_stat; k++) if (stat_at[k] == fuse_r2) m2 = stat_mask[k];
            E(cur_wait); E(m2);
            fuse_cyc_at = code_top;
            E(0xFF);
            E(0x73); E(0);                      // jnc
            fuse_j = code_top;
        }
        // (the read of a loop that waits for a mode: the wait is done there)
        call_stub(ST_WAIT_STAT);
        E(cur_wait);
        if (cur_i == fuse_r2 && fuse_j) {
            if (code_top - fuse_j <= 127) {
                code[fuse_cyc_at] = c_read;
                code[fuse_j - 1] = code_top - fuse_j;
            }
            fuse_j = 0;
        }
        return;
    }
    if (n == GB_STAT || n == GB_LY) {
        call_stub(n == GB_STAT ? ST_STAT : ST_LY);
        return;
    }
    E(0xBE); EW(0xFF00 | n);                    // mov si, FFnn
    call_stub(ST_RD);
}
// A before the instruction being translated, when the block's own code
// says it: LD A, n and then only instructions that leave A alone (-1: not
// known)
static int16_t known_a(void) {
    for (uint8_t j = cur_i; j-- > 0;) {
        uint8_t op = rb(i_pc[j]);
        if (op == 0x3E) return in_ram && tmpl_bit(i_pc[j] + 1) ? -1 : rb(i_pc[j] + 1);
        if (op == 0xAF) return 0;
        // LD r, n; LD r, A; LDH (n), A; LD (nn), A; NOP
        if (op == 0x06 || op == 0x0E || op == 0x16 || op == 0x1E || op == 0x26 || op == 0x2E
            || op == 0x47 || op == 0x4F || op == 0x57 || op == 0x5F || op == 0x67 || op == 0x6F
            || op == 0xE0 || op == 0xEA || op == 0x00) continue;
        break;
    }
    return -1;
}
// LDH (n), A and LD (FFnn), A; true: the block ends here
static uint8_t io_write(uint8_t n, uint16_t next) {
    if (n >= 0x4C && n < 0x80 && n != 0x4D
        && !(gb_cgb && (n == GB_VBK || (n >= GB_HDMA1 && n <= GB_HDMA5) || (n >= GB_BCPS && n <= GB_OCPD) || n == GB_SVBK))) {
        // (the Color's registers - its palettes, VRAM bank, DMA - and the
        // unused ones: a DMG has nothing there, the write does nothing.
        // Color-compatible games write their palettes on a DMG too:
        // marcbla, 512 bytes to BCPD a frame. KEY1 is kept: gb_cpu.c, STOP)
        return 0;
    }
    if (gb_cgb && (n == GB_BCPS || n == GB_OCPS || (n >= GB_HDMA1 && n < GB_HDMA5))) {
        // (a palette's index: as written, as s_wrt keeps it, with no call -
        // Donkey Kong Country sets BCPS up to 74 times a frame. And, patch
        // 508, the DMA's source and destination, HDMA1-HDMA4: gbc_io_write
        // keeps them as written too)
        E(0xA2); EW(GB_IO(n));                  // mov [..], al
        return 0;
    }
    if (gb_cgb && (n == 0x69 || n == 0x6B)) {
        // (the palette data: s_cpd, not s_wrt)
        clob();
        E(0xBE); EW(0xFF00 | n);                // mov si, FF69h / FF6Bh
        call_stub(ST_CPD);
        return 0;
    }
    if (gb_cgb && n == GB_SVBK && gbc_wmap) {
        // (the work RAM's banks mapped: a change is the bank's number and
        // its segment, (0Ah + n) x 100h (gbf_hw.c, WMAP_SEG), here and
        // not through gbd_write: Link's Awakening DX, some 130 a frame)
        clob();
        E(0xA2); EW(GB_IO(GB_SVBK));            // mov [..], al (as written)
        E(0x89); E(0xC6);                       // mov si, ax
        E(0x24); E(7);                          // and al, 7
        E(0x75); E(2);                          // jnz +2
        E(0xB0); E(1);                          // mov al, 1
        E(0xA2); EW(ADDR(gbc_svbk));            // mov [gbc_svbk], al
        E(0x04); E(0x0A);                       // add al, 0Ah
        E(0xA2); EW(ADDR(gbc_wseg) + 1);        // mov [gbc_wseg + 1], al
        // (ES, if it held the bank in view, holds the old one: loaded
        // again at the next D000h-DFFFh access, wseg_es. ES on the
        // cartridge's RAM, es_ram 1, stays right)
        if (es_ram == 2) es_ram = 0;
        E(0x89); E(0xF0);                       // mov ax, si
        return 0;
    }
    if ((n >= 0x80 && n != 0xFF) || (n >= 0x10 && n < 0x40)) {
        E(0xA2); EW(GB_IO(n));                // mov [..], al
        if (n == 0x14 || n == 0x19 || n == 0x1E || n == 0x23) {
            // (a channel's start is remembered: gbf_hw.c, gbf_trig)
            clob();
            E(0x84); E(0xC0);                   // test al, al
            E(0x79); E(0x05);                   // jns +5
            E(0x80); E(0x0E); EW(ADDR(gbf_trig)); E(n == 0x14 ? 1 : n == 0x19 ? 2 : n == 0x1E ? 4 : 8);
        }
        return 0;
    }
    if (n == GB_SCY || n == GB_SCX || n == GB_BGP || n == GB_WY || n == GB_WX) {
        // (the register and the frame's list of changes: gb_drc_asm.s, s_vreg)
        mat();
        nflush();
        sub_cyc();
        call_stub(ST_VREG);
        E(n);
        E(n == GB_SCX ? 2 : n == GB_SCY ? 3 : n == GB_WY ? 4 : n == GB_WX ? 5 : 6);
        cyc_load();
        return 0;
    }
    if (n == GB_P1) {
        // (A a constant, as it mostly is here: the byte P1 then reads,
        // from the table, with no call)
        int16_t k = known_a();
        if (k >= 0) {
            E(0x89); E(0xC6);                                       // mov si, ax
            E(0xA0); EW(ADDR(drc_p1_tab) + ((k >> 4) & 3));         // mov al, [..]
            E(0xA2); EW(GB_IO(0));                                    // mov [9F00h], al
            E(0x89); E(0xF0);                                       // mov ax, si
            return 0;
        }
        mat();
        call_stub(ST_P1);
        return 0;
    }
    mat();
    nflush();
    sub_cyc();
    E(0xA2); EW(ADDR(drc_tmp));
    E(0xBE); EW(0xFF00 | n);
    call_stub(ST_WRT);
    EW(next);
    return 0;
}

// The stack in the cartridge's RAM (where it is as the block is
// translated: Super Mario Land 2 keeps it there): "is SP in it (from lo to
// hi), is it plain RAM and enabled; ES = its segment", the fast case
// follows; returns where the three jumps to the slow case are counted from
static uint8_t sp_cart, sp_sure;
// (the stack in a mapped bank of the work RAM, D000h-DFFFh, as the block
// is translated: Link's Awakening DX keeps it there)
static uint8_t sp_wmap;
// (patch 600) ... or in the high RAM while those banks are mapped: the
// block's own PUSH and POP were for C000h-CFFFh then, and a stack at
// FFFEh went through the routines at every PUSH, POP, CALL and RET -
// Donkey Kong Country, 5% of its frame in s_push and s_pop. For such a
// block: FF82h-FFFFh (PUSH) and FF80h-FFFDh (POP) done in its own code,
// as the routines do them; anywhere else is the routines' as before.
static uint8_t sp_high;
// (the stack in the ROM as the block is translated, 1 the first area, 2 the
// second: Donkey Kong Land draws with POPs from tables there)
static uint8_t sp_rom;
static uint16_t cart_sp_check(uint16_t lo, uint16_t hi) {
    E(0x81); E(0xFD); EW(lo);                   // cmp bp, lo
    E(0x72); E(0);                              // jb slow
    uint16_t j = code_top;
    E(0x81); E(0xFD); EW(hi);                   // cmp bp, hi
    E(0x77); E(0);                              // ja slow
    sp_sure = cart_sure;
    if (cart_sure) drc_cart_assumed = 1;
    else {
        E(0x80); E(0x3E); EW(ADDR(drc_ram_ok)); E(1);
        E(0x75); E(0);                              // jne slow
    }
    es_ram = 0; E(0x8E); E(0x06); EW(ADDR(drc_ram_seg));    // mov es, [drc_ram_seg]
    return j;
}
static uint16_t cart_sp_slow(uint16_t j) {
    E(0xEB); E(0);
    uint16_t done = code_top;
    code[j - 1] = code_top - j;
    code[j + 5] = code_top - (j + 6);
    if (!sp_sure) code[j + 12] = code_top - (j + 13);
    return done;
}

// (patch 564) The stack where PUSH and POP as written below are wrong: the
// work RAM's echo (E000h-FDFFh would be the stack and the near data here),
// the sprites' table, the registers. They test one side only - below the
// work RAM: the routine - because a test of the other at every PUSH would
// be paid by every program for the one that puts SP there. So no block
// is run with SP there: an LD SP, nn with nn there ends its block for the
// interpreter, LD SP, HL (and an LD SP, nn read from the RAM) leaves for
// it when what was loaded is there, and the dispatcher goes on with the
// interpreter until SP is back (gbd_run_frame). E001h-FF81h: with SP at
// E000h or FF82h a PUSH writes below it, where it is right. A stack that
// walks in (POP at the work RAM's end, PUSH from the high RAM down into
// the registers) is not seen.
#define SP_AWAY(v) ((uint16_t) ((v) - 0xE001u) <= 0x1F80u)
static void sp_away_check(uint16_t next) {
    clob();
    nflush();
    sub_cyc();
    E(0x8D); E(0xB6); EW(0x1FFF);               // lea si, [bp - E001h]
    E(0x81); E(0xFE); EW(0x1F80);               // cmp si, 1F80h
    E(0x77); E(0);                              // ja: on
    uint16_t j = code_top;
    E(0xC7); E(0x06); EW(ADDR(gb) + GB_PC); EW(next);
    E(0xC6); E(0x06); EW(ADDR(drc_interp)); E(1);
    jmp_stub(ST_EXIT);
    code[j - 1] = (uint8_t) (code_top - j);
}

// push the word in the x86 register r (0xFF: the constant v)
static void push16(uint8_t r, uint16_t v) {
    clob();
    if (sp_cart) {
        uint16_t j = cart_sp_check(0xA002, 0xC000);
        if (r != 0xFF) { E(0x26); E(0x89); E(0x46 | r << 3); E(0xFE); }     // mov es:[bp - 2], r
        else { E(0x26); E(0xC7); E(0x46); E(0xFE); EW(v); }
        E(0x8D); E(0x6E); E(0xFE);              // lea bp, [bp - 2]
        uint16_t done = cart_sp_slow(j);
        if (r != 0xFF) { E(0x89); E(0xC6 | r << 3); }
        else { E(0xBE); EW(v); }
        call_stub(ST_PUSH);
        SLOW_ENDS(done);
        return;
    }
    if (sp_wmap) {
        E(0x81); E(0xFD); EW(0xD002);           // cmp bp, D002h
        E(0x72); E(0);                          // jb slow
        uint16_t j = code_top;
        E(0x81); E(0xFD); EW(0xE000);           // cmp bp, E000h
        E(0x77); E(0);                          // ja slow
        es_ram = 0; E(0x8E); E(0x06); EW(ADDR(gbc_wseg));   // mov es, [gbc_wseg]
        if (r != 0xFF) { E(0x26); E(0x89); E(0x46 | r << 3); E(0xFE); }     // mov es:[bp - 2], r
        else { E(0x26); E(0xC7); E(0x46); E(0xFE); EW(v); }
        E(0x8D); E(0x6E); E(0xFE);              // lea bp, [bp - 2]
        E(0xEB); E(0);
        uint16_t done = code_top;
        code[j - 1] = code_top - j;
        code[j + 5] = code_top - (j + 6);
        if (r != 0xFF) { E(0x89); E(0xC6 | r << 3); }
        else { E(0xBE); EW(v); }
        call_stub(ST_PUSH);
        SLOW_ENDS(done);
        return;
    }
    E(0x81); E(0xFD); EW(sp_high ? 0xFF82 : 0xC002);    // cmp bp, C002h (FF82h: sp_high)
    E(0x72); E(0);
    uint16_t j = code_top, j2 = 0;
    if (gbc_wmap && !sp_high) {
        E(0x81); E(0xFD); EW(0xD000);           // cmp bp, D000h (the banks mapped: above, the routine)
        E(0x77); E(0);                          // ja slow
        j2 = code_top;
    }
    if (r != 0xFF) { E(0x89); E(0x86 | r << 3); EW((GB_DW - 2) & 0xFFFF); }      // mov [bp - 6002h], r
    else { E(0xC7); E(0x86); EW((GB_DW - 2) & 0xFFFF); EW(v); }
    E(0x8D); E(0x6E); E(0xFE);                  // lea bp, [bp - 2]
    if ((COLD_MASK & 4) && !cold_off && !j2) {
        uint16_t done = code_top;
        cold_begin();
        cold_label(j);
        if (r != 0xFF) { E(0x89); E(0xC6 | r << 3); }               // mov si, r
        else { E(0xBE); EW(v); }
        call_stub(ST_PUSH);
        cold_back(done);
        cold_end();
        return;
    }
    E(0xEB); E(0);
    uint16_t done = code_top;
    code[j - 1] = code_top - j;
    if (j2) code[j2 - 1] = code_top - j2;
    if (r != 0xFF) { E(0x89); E(0xC6 | r << 3); }                   // mov si, r
    else { E(0xBE); EW(v); }
    call_stub(ST_PUSH);
    SLOW_ENDS(done);
}
// PUSH AF: A and the flags as the Game Boy keeps them (in the block's own
// code since 186, as POP AF; N a constant when the block knows it)
static void push_af(void) {
    mat();
    E(0x89); E(0xC6);                           // mov si, ax
    E(0x86); E(0xE0);                           // xchg al, ah: AL = the flags, AH = A
    E(0xD0); E(0xE0);                           // shl al, 1
    E(0x24); E(0xA0);                           // and al, A0h: Z (40h -> 80h), H (10h -> 20h)
    E(0xF7); E(0xC6); EW(0x0100);               // test si, 0100h
    E(0x74); E(0x02);                           // jz +2
    E(0x0C); E(0x10);                           // or al, 10h: C
    if (nst < 0) { E(0x0A); E(0x06); EW(ADDR(drc_n)); }     // or al, [drc_n]
    else if (nst) { E(0x0C); E(0x40); }
    E(0x96);                                    // xchg ax, si: SI = A:F, AX as it was
    push16(6, 0);                               // (SI)
}
// the routine at a (ROM0) only waits for the horizontal blank's start:
// PUSH AF / LDH A, (STAT) / AND 3 / JR Z, -6 / LDH A, (STAT) / AND 3 /
// JR NZ, -6 / POP AF / RET (R-Type DX's at 130Eh)
static uint8_t hbl_wait_at(uint16_t a) {
    static const uint8_t __far w[15] = { 0xF5, 0xF0, 0x41, 0xE6, 0x03, 0x28, 0xFA,
        0xF0, 0x41, 0xE6, 0x03, 0x20, 0xFA, 0xF1, 0xC9 };
    for (uint8_t k = 0; k < 15; k++) if (rb(a + k) != w[k]) return 0;
    return 1;
}
// pop a word into the x86 register r (6: SI)
static void pop16(uint8_t r) {
    clob();
    if (sp_cart) {
        uint16_t j = cart_sp_check(0xA000, 0xBFFE);
        E(0x26); E(0x8B); E(0x46 | r << 3); E(0x00);    // mov r, es:[bp]
        E(0x8D); E(0x6E); E(0x02);              // lea bp, [bp + 2]
        uint16_t done = cart_sp_slow(j);
        call_stub(ST_POP);
        if (r != 6) { E(0x89); E(0xF0 | r); }
        SLOW_ENDS(done);
        return;
    }
    if (sp_rom) {
        // (the word from its area's segment, as s_pop)
        uint16_t lo = sp_rom == 2 ? 0x4000 : 0;
        uint16_t jl = 0;
        if (lo) { E(0x81); E(0xFD); EW(lo); E(0x72); E(0); jl = code_top; }    // cmp bp, 4000h / jb slow
        E(0x81); E(0xFD); EW(lo + 0x3FFE);      // cmp bp, ..FEh
        E(0x77); E(0);                          // ja slow
        uint16_t jh = code_top;
        es_ram = 0; E(0x8E); E(0x06); EW(ADDR(drc_segtab) + (lo ? 2 : 0));  // mov es, [segment]
        E(0x26); E(0x8B); E(0x46 | r << 3); E(0x00);    // mov r, es:[bp]
        E(0x8D); E(0x6E); E(0x02);              // lea bp, [bp + 2]
        E(0xEB); E(0);
        uint16_t done = code_top;
        if (jl) code[jl - 1] = code_top - jl;
        code[jh - 1] = code_top - jh;
        call_stub(ST_POP);
        if (r != 6) { E(0x89); E(0xF0 | r); }
        SLOW_ENDS(done);
        return;
    }
    if (sp_wmap) {
        E(0x81); E(0xFD); EW(0xD000);           // cmp bp, D000h
        E(0x72); E(0);                          // jb slow
        uint16_t j = code_top;
        E(0x81); E(0xFD); EW(0xDFFE);           // cmp bp, DFFEh
        E(0x77); E(0);                          // ja slow
        es_ram = 0; E(0x8E); E(0x06); EW(ADDR(gbc_wseg));   // mov es, [gbc_wseg]
        E(0x26); E(0x8B); E(0x46 | r << 3); E(0x00);    // mov r, es:[bp]
        E(0x8D); E(0x6E); E(0x02);              // lea bp, [bp + 2]
        E(0xEB); E(0);
        uint16_t done = code_top;
        code[j - 1] = code_top - j;
        code[j + 5] = code_top - (j + 6);
        call_stub(ST_POP);
        if (r != 6) { E(0x89); E(0xF0 | r); }
        SLOW_ENDS(done);
        return;
    }
    if (sp_high) {
        // (FF80h-FFFDh: one comparison of SP - FF80h, SI free here)
        E(0x8D); E(0xB6); EW(0x0080);           // lea si, [bp + 0080h]
        E(0x81); E(0xFE); EW(0x007D);           // cmp si, 7Dh
        E(0x77); E(0);                          // ja: the routine
    } else {
    E(0x81); E(0xFD); EW(0xC000);               // cmp bp, C000h
    E(0x72); E(0);
    }
    uint16_t j = code_top, j2 = 0;
    if (gbc_wmap && !sp_high) {
        E(0x81); E(0xFD); EW(0xCFFE);           // cmp bp, CFFEh (the banks mapped: above, the routine)
        E(0x77); E(0);                          // ja slow
        j2 = code_top;
    }
    E(0x8B); E(0x86 | r << 3); EW(GB_DW);      // mov r, [bp - 6000h]
    E(0x8D); E(0x6E); E(0x02);                  // lea bp, [bp + 2]
    if ((COLD_MASK & 4) && !cold_off && !j2) {
        uint16_t done = code_top;
        cold_begin();
        cold_label(j);
        call_stub(ST_POP);
        if (r != 6) { E(0x89); E(0xF0 | r); }   // mov r, si
        cold_back(done);
        cold_end();
        return;
    }
    E(0xEB); E(0);
    uint16_t done = code_top;
    code[j - 1] = code_top - j;
    if (j2) code[j2 - 1] = code_top - j2;
    call_stub(ST_POP);
    if (r != 6) { E(0x89); E(0xF0 | r); }       // mov r, si
    SLOW_ENDS(done);
}

// a conditional jump over what is done when the Game Boy's condition (NZ
// Z NC C) holds; returns where its distance goes
// after the way out of a conditional jump, which ends in a jump of its
// own: the place the test jumps to when the Game Boy's jump is not taken
// at an even address (a jump to an odd one takes a cycle more), the NOP
// in between never run
static void even_skip(void) {
    if (code_top & 1) E(0x90);
}
static uint16_t unless(uint8_t c) {
    static const uint8_t __far inv[4] = { 0x74, 0x75, 0x72, 0x73 };     // jz, jnz, jc, jnc
    // SAHF does not modify AH: if fl == 0, AH already holds valid flags so keep fl = 0
    if (!fl) E(0x9E);
    E(inv[c]); E(0);
    return code_top;
}

// (patch 503) The instruction after EI is done and the block goes on: the
// interrupts are on from here. Until then the block ended there, for the
// routine (gb_drc_asm.s, s_exit) to set IME, take an interrupt already
// asked for and find the next block: some hundred cycles for what is, when
// none is asked for, two bytes written - and for code in RAM a second
// block, entered through s_lookup_ram's comparison of its bytes
// (Castlevania Legends writes the video memory a byte at a time between DI
// and EI in a loop in the work RAM: three such entries a byte, a fifth of
// a frame's time). With one asked for it is out by the routine as before,
// drc_ei still set. The flags the block's own code does not read are not
// made for the handler either: it gives them back as it found them.
static void ei_on(uint16_t next) {
    clob();
    nflush();
    sub_cyc();
    E(0x8B); E(0x36); EW(GB_IO(0x0F));         // mov si, [IF]
    E(0x23); E(0x36); EW(GB_IE);                // and si, [IE] (the high byte: whatever follows them)
    E(0xF7); E(0xC6); EW(0x001F);               // test si, 1Fh
    if (!cold_off && !in_cold) {
        E(0x75); E(0);                          // jnz: out
        uint16_t j = code_top;
        cold_begin();
        cold_label(j);
        E(0xC7); E(0x06); EW(ADDR(gb) + GB_PC); EW(next);
        E(0xC7); E(0x06); EW(ADDR(drc_link)); EW(0);
        jmp_stub(ST_EXIT);
        cold_end();
    } else {
        E(0x74); E(0);                          // jz: on
        uint16_t j = code_top;
        E(0xC7); E(0x06); EW(ADDR(gb) + GB_PC); EW(next);
        E(0xC7); E(0x06); EW(ADDR(drc_link)); EW(0);
        jmp_stub(ST_EXIT);
        code[j - 1] = (uint8_t) (code_top - j);
    }
    E(0xC6); E(0x06); EW(ADDR(gb.ime)); E(1);   // mov byte [gb.ime], 1
    E(0xC6); E(0x06); EW(ADDR(drc_ei)); E(0);   // mov byte [drc_ei], 0
}

// a loop that waits, about to go round again: the time nothing can change
// in is passed at once. On memory: to the next event (only an interrupt
// can change it). On LY or STAT: to the next line or mode
static void wait_skip(void) {
    mat();
    if (idle == 1) { E(0x31); E(0xFF); }        // xor di, di: no cycles left
    else if (idle == 5) {
        // (A read at HL: only in the work RAM or the high RAM is it
        // memory nothing but an interrupt writes; at STAT, a wait for a
        // mode: Crystalis's BIT 1, (HL) before each line's colours)
        E(0x81); E(0xFB); EW(0xFF41);           // cmp bx, FF41h
        E(0x75); E(0);                          // jne
        uint16_t j1 = code_top;
        if (idle_modes) {
            // (patch 578: the loop goes round in these modes and nothing
            // else decides - to the first cycle of another at once, as
            // a loop that reads STAT with LDH has it done at its read,
            // s_wait_stat; the value it gives is not wanted here. Was a
            // mode a turn: Crystalis's BIT 1, (HL) / JR NZ before each
            // line's colours went round twice more for each wait)
            E(0x50);                            // push ax
            call_stub(ST_WAIT_STAT);
            E(idle_modes);
            E(0x58);                            // pop ax
        } else
        call_stub(ST_SKIP_MODE);
        E(0xEB); E(0);                          // jmp: past the rest
        uint16_t j2 = code_top;
        code[j1 - 1] = (uint8_t) (code_top - j1);
        E(0x81); E(0xFB); EW(0xC000);           // cmp bx, C000h
        E(0x72); E(14);                         // jb: not memory
        E(0x81); E(0xFB); EW(0xFE00);           // cmp bx, FE00h
        E(0x72); E(6);                          // jb: the work RAM
        E(0x81); E(0xFB); EW(0xFF80);           // cmp bx, FF80h
        E(0x72); E(2);                          // jb: OAM, I/O
        E(0x31); E(0xFF);                       // xor di, di
        code[j2 - 1] = (uint8_t) (code_top - j2);
    }
    else if (idle == 4) call_stub(ST_SKIP_HL);
    else if (idle == 3 && idle_modes) { }       // (its read of STAT does the waiting: io_read)
    else if (idle == 2 && idle_i == 2 && rb(blk_pc) == 0xF0 && rb(blk_pc + 1) == 0x44 && rb(blk_pc + 2) == 0xFE
        && (rb(blk_pc + 4) == 0x38 || rb(blk_pc + 4) == 0x20) && rb(blk_pc + 5) == 0xFA) {
        // (LDH A, (44h) / CP n / JR C or JR NZ to itself: the line n waited
        // for - to the line before it at once, gb_drc_asm.s s_skip_ly)
        E(0x50);                                // push ax
        E(0xB8); E(rb(blk_pc + 3)); E(rb(blk_pc + 4) == 0x38);  // mov ax: AL = n, AH = 1 for JR C
        call_stub(ST_SKIP_LY);
        E(0x58);                                // pop ax
    }
    else call_stub(idle == 2 ? ST_SKIP_LINE : ST_SKIP_MODE);
}

// (patch 598) A wait that steps a pseudo-random seed while it goes round:
// Shantae's for the vertical blank (0855h),
//     CALL rnd / LDH A, (n) / OR A / JR NZ, back to the CALL
// where rnd (0B13h) is PUSH HL / PUSH DE / seed = 17 * seed + c on 16
// bits of the work RAM / POP DE / POP HL / RET, and the byte waited on is
// in the high RAM (the vertical blank's handler clears it): 75 cycles a
// turn, 240 turns a frame in the game - half of the Game Boy's time, a
// fifth of the console's. gb_drc_asm.s, s_wait_lcg, does the whole turns
// there is time for at once. lcg_rnd: rnd's 45 bytes, 0 where the seed's
// address (each of its two bytes read, then written) and c are.
static const uint8_t __far lcg_rnd[45] = {
    0xE5, 0xD5, 0xFA, 0, 0, 0x6F, 0x5F, 0xFA, 0, 0, 0x57,
    0xCB, 0x25, 0x17, 0xCB, 0x25, 0x17, 0xCB, 0x25, 0x17, 0xCB, 0x25, 0x17,
    0x67, 0x7B, 0x85, 0x6F, 0x7C, 0x8A, 0x67, 0x7D, 0xC6, 0, 0xEA, 0, 0,
    0x7C, 0xCE, 0, 0xEA, 0, 0, 0xD1, 0xE1, 0xC9,
};
// (rb through a call: inlined a dozen times it was 700 bytes of the plugin)
__attribute__((noinline)) static uint8_t rb1(uint16_t a) { return rb(a); }
__attribute__((noinline)) static uint16_t rw(uint16_t a) { return rb1(a) | (uint16_t) rb1(a + 1) << 8; }
__attribute__((noinline)) static uint8_t lcg_wait(uint16_t *seed, uint16_t *inc) {
    if (rb1(blk_pc + 3) != 0xF0 || rb1(blk_pc + 5) != 0xB7 || rb1(blk_pc + 6) != 0x20 || rb1(blk_pc + 7) != 0xF8) return 0;
    uint8_t n = rb1(blk_pc + 4);
    if (n < 0x80 || n == 0xFF) return 0;
    // (the wait and rnd both wholly in the block's area of the ROM: the
    // block is that area's bank's, and its bytes are those read here)
    uint16_t f = rw(blk_pc + 1), top = blk_pc < 0x4000 ? 0x4000 : 0x8000;
    if (blk_pc > top - 8 || f < top - 0x4000 || f > top - 45) return 0;
    for (uint8_t i = 0; i < 45; i++) {
        uint8_t b = lcg_rnd[i];
        if (b && rb1(f + i) != b) return 0;
    }
    uint16_t s = rw(f + 3);
    if (s < 0xC000 || s > 0xCFFE || rw(f + 8) != s + 1 || rw(f + 34) != s || rw(f + 40) != s + 1) return 0;
    *seed = s;
    *inc = rb1(f + 32) | (uint16_t) rb1(f + 38) << 8;
    return 1;
}

__attribute__((noinline)) static void translate_block(void) {
    uint8_t ended = 0;
    uint16_t block_start = code_top;
    es_ram = 0;
    ds_frac = 0;
    fuse_j = 0;
    fl = 0;
    hfix = 0;
    nst = nmem = -1;
    cyc = 0;
    after_ei = 0;
    // (the loops that copy bytes: gb_drc_asm.s, s_copy0-4)
    // (code in RAM: its jumps to its own start go there at once. Joined
    // by the dispatcher, as until patch 168, a form of the code could be
    // joined to another form, the one in RAM when the jump was first
    // taken, and went to it ever after without the bytes being compared:
    // R-Type II's routine in RAM that sets LYC for its status bar)
    loop_body = block_start;
    // (Also for code in the work RAM or the high RAM, since patch 392:
    // Castlevania Legends keeps its copying and filling loops there. Not
    // for a form of it with operands read as the code runs - the JR's
    // could be one: its translation is not the loop's then.)
    uint8_t loops = !in_ram;
    if (in_ram && ((blk_pc >= 0xC000 && blk_pc < gbc_wtop - 0x10) || (blk_pc >= 0xFF80 && blk_pc < 0xFFF0))) {
        loops = 1;
        for (uint8_t k = 0; k < 16; k++)
            if (tmpl_req[k]) loops = 0;
    }
    // (The loop's bytes all in the area the block is in: read across 4000h
    // they are those of the bank in view now, and a block of the first
    // area is run with every bank. Patch 490; the longest is 8 bytes.)
    if (blk_pc < 0x8000 && (blk_pc & 0x3FFF) > 0x4000 - 8) loops = 0;
    if (loops) {
        static const uint8_t __far copy_loops[9][10] = {
            { ST_COPY0, 6, 0x2A, 0x12, 0x13, 0x05, 0x20, 0xFA },
            { ST_COPY1, 6, 0x1A, 0x22, 0x13, 0x05, 0x20, 0xFA },
            { ST_COPY2, 8, 0x2A, 0x12, 0x13, 0x0B, 0x78, 0xB1, 0x20, 0xF8 },
            { ST_COPY3, 8, 0x1A, 0x22, 0x13, 0x0B, 0x78, 0xB1, 0x20, 0xF8 },
            { ST_COPY4, 6, 0x0A, 0x03, 0x22, 0x15, 0x20, 0xFA },
            // (the last turn is the block's own: A and the flags are its)
            { ST_COPY2, 8, 0x2A, 0x12, 0x13, 0x0B, 0x79, 0xB0, 0x20, 0xF8 },
            { ST_COPY5, 6, 0x2A, 0x12, 0x13, 0x0D, 0x20, 0xFA },
            { ST_COPY6, 8, 0x2A, 0x12, 0x13, 0x05, 0x78, 0xB7, 0x20, 0xF8 },
            { ST_COPYE, 6, 0x2A, 0x12, 0x1C, 0x05, 0x20, 0xFA },
        };
        // (patch 604: Crystalis's routine for a rectangle of bytes, the whole
        // of it - gb_drc_asm.s, s_rect. Not in RAM; its 50 bytes all in the
        // block's area)
        if (!in_ram && rb1(blk_pc) == 0x79 && (blk_pc & 0x3FFF) <= 0x4000 - 50) {
            static const uint8_t __far rect[50] = {
                0x79, 0xFE, 0x00, 0x28, 0x2C, 0x78, 0xFE, 0x00, 0x28, 0x27, 0xC5, 0xE5, 0xD5,
                0x2A, 0x12, 0x13, 0x05, 0x78, 0xB7, 0x20, 0xF8,
                0xD1, 0xE1, 0x01, 0x20, 0x00, 0x09, 0xE5, 0xD5, 0xE1, 0x01, 0x20, 0x00, 0x09, 0xE5, 0xD1, 0xE1, 0xC1,
                0x0D, 0xC5, 0xE5, 0xD5, 0x79, 0xB7, 0x20, 0xDF, 0xD1, 0xE1, 0xC1, 0xC9 };
            uint8_t j = 0;
            while (j < 50 && rb1(blk_pc + j) == rect[j]) j++;
            if (j == 50) {
                call_stub(ST_RECT);
                EW(blk_pc + 13);        // (its rows' first instruction)
                cyc_load();
            }
        }
        // (they start with LD A, (HL+), LD A, (DE) or LD A, (BC))
        uint8_t first = rb(blk_pc);
        if (first == 0x2A || first == 0x1A || first == 0x0A)
        for (uint8_t k = 0; k < 9; k++) {
            uint8_t len = copy_loops[k][1], j = 0;
            while (j < len && rb(blk_pc + j) == copy_loops[k][2 + j]) j++;
            if (j == len) {
                call_stub(copy_loops[k][0]);
                break;
            }
        }
        if (rb(blk_pc) == 0x22 && rb(blk_pc + 2) == 0x20 && rb(blk_pc + 3) == 0xFC) {
            uint8_t d = rb(blk_pc + 1);
            if (d == 0x05 || d == 0x15 || d == 0x0D)
                call_stub(d == 0x05 ? ST_FILL0 : d == 0x15 ? ST_FILL1 : ST_FILL2);
        }
        // (four bytes a turn: gb_drc_asm.s, s_fill4)
        if (rb(blk_pc) == 0x22 && rb(blk_pc + 4) == 0x05 && rb(blk_pc + 5) == 0x20 && rb(blk_pc + 6) == 0xF9) {
            uint8_t d = rb(blk_pc + 1);
            if ((d == 0x22 || d == 0x23) && rb(blk_pc + 2) == d && rb(blk_pc + 3) == d)
                call_stub(d == 0x22 ? ST_FILL4 : ST_FILL4S);
        }
        // (patch 600: with C for the count - Mario Tennis; s_fill4c)
        if (rb1(blk_pc) == 0x22 && rb1(blk_pc + 1) == 0x22 && rb1(blk_pc + 2) == 0x22 && rb1(blk_pc + 3) == 0x22
            && rb1(blk_pc + 4) == 0x0D && rb1(blk_pc + 5) == 0x20 && rb1(blk_pc + 6) == 0xF9)
            call_stub(ST_FILL4C);
        // (patch 600: a map's row or column from a table of two bytes an
        // entry - Donkey Kong Country; gb_drc_asm.s, s_map_row, s_map_col.
        // Not for code in RAM, whose jump back is not to the routine; the
        // column's 14 bytes all in the block's area)
        if (!in_ram && rb1(blk_pc) == 0x2A && rb1(blk_pc + 1) == 0x2C && rb1(blk_pc + 2) == 0x12
            && (blk_pc & 0x3FFF) <= 0x4000 - 14) {
            static const uint8_t __far map_col[11] = { 0x7B, 0xC6, 0x20, 0x5F, 0x7A, 0xCE, 0x00, 0x57, 0x05, 0x20, 0xF2 };
            if (rb1(blk_pc + 3) == 0x1C && rb1(blk_pc + 4) == 0x05 && rb1(blk_pc + 5) == 0x20 && rb1(blk_pc + 6) == 0xF9)
                call_stub(ST_MAP_ROW);
            else {
                uint8_t j = 0;
                while (j < 11 && rb1(blk_pc + 3 + j) == map_col[j]) j++;
                if (j == 11) call_stub(ST_MAP_COL);
            }
        }
    }
    // (a countdown of BC, a program's delay: gb_drc_asm.s, s_delay_bc)
    if (!in_ram && n_ins >= 4 && rb(blk_pc) == 0x0B && rb(blk_pc + 1) == 0x78 && rb(blk_pc + 2) == 0xB1
        && rb(blk_pc + 3) == 0x20 && rb(blk_pc + 4) == 0xFB)
        call_stub(ST_DELAY_BC);
    // (with a NOP first: R-Type DX's)
    else if (!in_ram && n_ins >= 5 && rb(blk_pc) == 0x00 && rb(blk_pc + 1) == 0x0B && rb(blk_pc + 2) == 0x78
        && rb(blk_pc + 3) == 0xB1 && rb(blk_pc + 4) == 0x20 && rb(blk_pc + 5) == 0xFA)
        call_stub(ST_DELAY_BC8);
    // (a wait that steps a seed as it goes round: gb_drc_asm.s, s_wait_lcg)
    else if (!in_ram && blk_pc < 0x8000 && rb(blk_pc) == 0xCD) {
        uint16_t s, c;
        if (lcg_wait(&s, &c)) {
            call_stub(ST_WAIT_LCG);
            EW(s + GB_DW);
            EW(GB_IO(rb1(blk_pc + 4)));
            EW(c);
            EW(blk_pc + 3);
            cyc_load();
        }
    }
    if (code_top != block_start) loop_body = code_top;
    uint8_t prev_ei = 0, far_end = 0, ei_due = 0;
    uint16_t far_patch = 0;
    uint8_t prev_op = 0, prev_b1 = 0;
    hl_moved = 0;
    // (the instruction's bytes straight from tbuf while three are there)
    uint16_t tl2 = tlen > 2 ? tlen - 2 : 0;
    cur_dir = cur_cart = 0;
    cur_cls = 0;
    unr_end = 0;
    l_k = gb.l;                 // (L as the block is come to: a block may start in the middle of the writes)
    for (uint8_t i = 0; i < n_ins && !ended; i++) {
        // (the slow ways not yet placed: here, with a jump over them, when
        // the first test that goes to them would be more than a short
        // jump back after this instruction)
        uint16_t pc = i_pc[i], next = i_pc[i + 1];
        if (ei_due) {
            ei_due = 0;
            // (the flags this instruction needs, not the one before's: EI /
            // XOR A / JR Z lost XOR's flags to ei_on's test - patch 563)
            live = i_live[i];
            ei_on(pc);
        }
        // (an instruction's code is under 80 bytes; with more allowed
        // before the next - 90 where it is a short one - more blocks had
        // to be translated again the old way, and ZAS was slower)
        if (cold_n && code_top - cold_first > 40) cold_flush(1);
        uint8_t op, b1, b2;
        {
            uint16_t o = pc - tbase;
            if (o < tl2) {
                const uint8_t *t = tbuf + o;
                op = t[0];
                b1 = t[1]; b2 = t[2];
            } else { op = rb(pc); b1 = rb(pc + 1); b2 = rb(pc + 2); }
        }
        if (unr_end && i == unr_end) {
            // (the run done one by one: as the routine leaves things)
            mat();
            nflush();
            sub_cyc();
            uint16_t d = code_top - unr_patch;
            code[unr_patch - 2] = d; code[unr_patch - 1] = d >> 8;
            unr_end = 0;
            // (the routine's way comes in here with ES as copy_do left it,
            // not as the run's last access did - patch 563)
            es_ram = 0;
        }
        // (has an instruction before this one put HL somewhere else: predicted)
        if (i) hl_moved |= hl_moves(prev_op, prev_b1);
        prev_op = op; prev_b1 = b1;
        if (far_end) {
            if (i == far_end) {
                // (the seven instructions done here: their cycles, and
                // where s_far's own doing of them comes back to)
                sub_cyc();
                uint16_t d = code_top - far_patch;
                code[far_patch - 2] = d;
                code[far_patch - 1] = d >> 8;
                far_end = 0;
            }
        } else if (op == 0xEA && !in_ram && !prev_ei && i + 7 < n_ins && i_pc[i + 7] == pc + 16 && pc + 16 <= 0x4000) {
            // a byte fetched from another bank (gb_drc_asm.s, s_far)
            uint16_t sh = b1 | (uint16_t) b2 << 8, bk = rb(pc + 4) | (uint16_t) rb(pc + 5) << 8;
            uint8_t o1 = rb(pc + 6), o2 = rb(pc + 7);
            uint8_t v = o1 == 0x7E && o2 == 0x12 ? 0 : o1 == 0x2A && o2 == 0x02 ? 1 : o1 == 0x7E && o2 == 0x02 ? 2 : 0xFF;
            if (v != 0xFF && sh >= 0xA000 && sh < 0xC000 && rb(pc + 3) == 0xEA && rb(pc + 8) == 0x3E
                && rb(pc + 10) == 0xEA && rb(pc + 11) == b1 && rb(pc + 12) == b2
                && rb(pc + 13) == 0xEA && rb(pc + 14) == (uint8_t) bk && rb(pc + 15) == (uint8_t) (bk >> 8)
                && (bk >> 8) >= drc_mbc_lo && (bk >> 8) < drc_mbc_top && (((bk >> 8) | drc_mbc_or) & 1)) {
                uint8_t c = 0;
                for (uint8_t k = 0; k < 7; k++) c += (i_inf[i + k] >> 2) & 7;
                mat();
                nflush();
                sub_cyc();
                call_stub(ST_FAR);
                E(v); EW(sh); E(rb(pc + 9)); E(c);
                cyc_load();                         // (the flags stay the routine's)
                E(0x72); E(0x03);                   // jc: the instructions themselves
                E(0xE9); EW(0);                     // jmp done
                far_patch = code_top;
                far_end = i + 7;
            }
        }
        uint16_t nn = b1 | (uint16_t) b2 << 8;
        uint8_t x = op >> 6, y = (op >> 3) & 7, z = op & 7, p = (op >> 4) & 3;
        live = i_live[i];
        // (patch 585) L - as the block was come to, or by an LD L, n of
        // it - for LD (HL), r below: kept through LD (HL), r, PUSH and POP
        // of BC, DE, AF and NOP, forgotten at anything else. A guess only:
        // the code it leads to looks at HL as it runs.
        if (op == 0x2E) l_k = b1;
        else if (!((op >= 0x70 && op <= 0x77 && op != 0x76) || op == 0xC1 || op == 0xD1 || op == 0xF1
                   || op == 0xC5 || op == 0xD5 || op == 0xF5 || op == 0x00)) l_k = 0;
        idle_first = i == 0;
        cur_i = i;
        cur_wait = 0;
        if (idle | n_stat) {
            if (i == 0 && idle == 3) cur_wait = idle_modes;
            for (uint8_t k = 0; k < n_stat; k++)
                if (stat_at[k] == i) cur_wait = stat_mask[k];
        }
        after_ei = prev_ei;         // (the instruction before was EI)
        prev_ei = 0;                // (set by EI, below)
        // (after this one the interrupts are on, and the block goes on.
        // Not after DI, which puts them off again. Another EI is an
        // instruction as any: Mooneye's ei_sequence, a row of them with an
        // interrupt asked for)
        ei_due = after_ei && op != 0xF3;
        uint8_t inf = i_inf[i];
        if (inf & 0x80) {
        if (op == 0x76 && !after_ei) {
            // HALT with no interrupt asked for (else the interpreter's: it
            // may be the one that reads the next byte twice): halted, and
            // out by the routine that waits (gb_drc_asm.s, s_exit)
            mat();
            nflush();
            sub_cyc();
            E(0x50);                                            // push ax
            E(0xA0); EW(GB_IE);                                // mov al, [IE]
            E(0x22); E(0x06); EW(GB_IO(0x0F));                       // and al, [IF]
            E(0xA8); E(0x1F);                                   // test al, 1Fh
            E(0x58);                                            // pop ax
            E(0x74); E(18);                                     // jz halt
            E(0xC7); E(0x06); EW(ADDR(gb) + GB_PC); EW(pc);
            E(0xC6); E(0x06); EW(ADDR(drc_interp)); E(1);
            jmp_stub(ST_EXIT);
            E(0x83); E(0xEF); E(1);                             // halt: sub di, 1
            E(0xC6); E(0x06); EW(ADDR(gb) + GB_HALTED); E(1);
            E(0xC7); E(0x06); EW(ADDR(gb) + GB_PC); EW(next);
            E(0xC7); E(0x06); EW(ADDR(drc_link)); EW(0);
            jmp_stub(ST_EXIT);
            ended = 1;
            break;
        }
            exit_interp(pc);
            ended = 1;
            break;
        }
        if (!unr_end && op == 0x2A && i + 9 <= n_ins) {
            // a run of LD A, (HL+) / LD (DE), A / INC E (or (BC) / INC C):
            // at once by s_unr_*, else one by one (Toki Tori writes its
            // copies to the video memory out so)
            // (patch 605: in code in RAM too, the block's own triplets -
            // they are bytes the block was entered for, and have no
            // operand. Donkey Kong Country keeps its copying routine in
            // the work RAM, sixteen of them and a count: 800 bytes a
            // frame on its menu, 65 cycles each one by one)
            uint8_t o2 = rb(i_pc[i + 1]), o3 = rb(i_pc[i + 2]);
            if ((o2 == 0x12 && o3 == 0x1C) || (o2 == 0x02 && o3 == 0x0C)) {
                uint8_t r = 0;
                while (i + 3 * r + 2 < n_ins && r < 200 && rb(i_pc[i + 3 * r]) == 0x2A
                       && rb(i_pc[i + 3 * r + 1]) == o2 && rb(i_pc[i + 3 * r + 2]) == o3) r++;
                if (i + 3 * r >= n_ins) r--;    // (an instruction after it: where the two ways meet)
                // (patch 605) Three of them in the block and two or more
                // after it in the ROM: the routine goes on past the block
                // when there is time (nf, below), so the call is worth
                // it. Shantae's copy of 32 is entered in the middle too:
                // a block starts there, the one from the top ends before
                // it with eleven instructions - three triplets for the
                // routine, never called for fewer than four - and they
                // went one by one, 32 times a frame.
                uint8_t r_min = 4;
                if (r == 3 && !in_ram && !after_ei) {
                    uint16_t p3 = i_pc[i] + 9, lim = i_pc[i] < 0x4000 ? 0x4000 : 0x8000;
                    if ((uint16_t) (p3 + 6) <= lim && rb(p3) == 0x2A && rb(p3 + 1) == o2 && rb(p3 + 2) == o3
                        && rb(p3 + 3) == 0x2A && rb(p3 + 4) == o2 && rb(p3 + 5) == o3) r_min = 3;
                }
                if (r >= r_min) {
                    mat();
                    nflush();
                    sub_cyc();
                    uint8_t f = ds_frac;
                    uint16_t t = 0;
                    for (uint16_t k = 0; k < 3u * r; k++) t += ds_cyc((i_inf[i + k] >> 2) & 7);
                    ds_frac = f;
                    // (patch 584) The triplets from here on in the ROM, the
                    // block's and those after it in the same area: with two
                    // or more past the block's, the routine does as many of
                    // them as there is time for before the next event and
                    // goes on at the place after the last (gb_drc_asm.s,
                    // UNR_RUN). Toki Tori's 127 were ten blocks and ten
                    // calls a time; they are one or two.
                    uint8_t nf = r;
                    if (!in_ram) {
                        uint16_t p0 = i_pc[i], lim = p0 < 0x4000 ? 0x4000 : 0x8000;
                        while (nf < 250 && (uint16_t) (p0 + 3u * nf + 3) <= lim && rb(p0 + 3u * nf) == 0x2A
                               && rb(p0 + 3u * nf + 1) == o2 && rb(p0 + 3u * nf + 2) == o3) nf++;
                        if (nf < r + 2 || after_ei) nf = r;     // (after EI: the block's own way out)
                    }
                    call_stub(o2 == 0x12 ? ST_UNR_DE : ST_UNR_BC);
                    EW(r);
                    EW(nf);
                    EW(i_pc[i]);
                    E(0x72); E(12);                                 // jc: one by one
                    E(0xC6); E(0x06); EW(ADDR(drc_n)); E(0);        // N = 0
                    E(0x81); E(0xEF); EW(t);                        // sub di, cycles
                    E(0xE9); EW(0);
                    unr_patch = code_top;
                    unr_end = i + 3 * r;
                }
            }
        }
        // (the instruction's cycles are counted before it: an exit inside
        // it has them)
        cyc += ds_cyc((inf >> 2) & 7);
        if (i >= i_known) {
            if (x == 0 && z == 2 && y < 4) {        // (through BC or DE)
                cur_dir = i_dir[y >> 1][i];
                cur_cls = i_cls[y >> 1][i];
            } else {
                cur_dir = i_dir[2][i];
                cur_cls = i_cls[2][i];
            }
            cur_cart = 0;
            if (DIR_CART(cur_dir)) { cur_cart = cur_dir; cur_dir = 0; }
        }
        if (x == 1) {
            if (z == 6) read_to(R8[y], 1);
            else if (y == 6) {
                // (patch 585) The Color's palette data through HL.
                // Crystalis' opening writes a line's colours at every line
                // with LD L, 69h / LD (HL), E / LD (HL), D ...: 3,500 bytes
                // a frame, each to s_wrt by the long way round (the work
                // RAM tried, the high RAM, the patterns; then s_wrt's
                // places one after the other down to the palettes) - 300
                // cycles a byte, a frame of a million. With L loaded so in
                // this block and H found FFh as it is translated: HL
                // looked at, and when it is FF69h or FF6Bh the byte given
                // to s_cpd at once, as LD (C), A does; else the usual way.
                uint16_t cpd_done = 0;
                if (gb_cgb && (l_k == 0x69 || l_k == 0x6B) && gb.h == 0xFF && !cur_dir && !cur_cls && !cur_cart) {
                    mat();
                    nflush();
                    E(0x81); E(0xFB); EW(0xFF00 | l_k);             // cmp bx, FF69h / FF6Bh
                    E(0x75); E(0);                                  // jne: the usual way
                    uint16_t j = code_top;
                    if (R8[z]) { E(0x50); E(0x88); E(0xC0 | R8[z] << 3); }     // push ax; mov al, r
                    E(0x89); E(0xDE);                               // mov si, bx
                    call_stub(ST_CPD);
                    if (R8[z]) E(0x58);                             // pop ax
                    E(0xE9); EW(0);                                 // jmp: past the usual way
                    cpd_done = code_top;
                    code[j - 1] = code_top - j;
                }
                write_from(R8[z], 0, 1, next);
                if (cpd_done) {
                    uint16_t d = code_top - cpd_done;
                    code[cpd_done - 2] = (uint8_t) d;
                    code[cpd_done - 1] = (uint8_t) (d >> 8);
                    es_ram = 0;                                     // (the two ways meet)
                }
            }
            else if (y != z) { E(0x88); E(0xC0 | R8[z] << 3 | R8[y]); }
            continue;
        }
        if (x == 2) {
            if (z == 6 && cur_dir) {
                if (y == 1 || y == 3) carry_in();
                E(alu_x86[y] | 2); E(0x06); EW(cur_dir);        // op al, [..]
            } else if (z == 6 && cur_cls && !cur_cart) {
                if (cur_cls == 5) wseg_es();
                else if (cur_cls >= 3) { es_ram = 0; E(0x8E); E(0x06); EW(ADDR(drc_segtab) + (cur_cls == 4 ? 2 : 0)); }
                if (y == 1 || y == 3) carry_in();
                if (cur_cls >= 3) { E(0x26); E(alu_x86[y] | 2); E(0x07); }      // op al, es:[bx]
                else { E(alu_x86[y] | 2); E(0x87); EW(GB_DW); }                // op al, [bx - 6000h]
            } else if (z == 6) {
                clob();
                uint16_t cdone = 0;
                if (cur_cart) {
                    // (ADC and SBC take C from AH, which the test would
                    // lose: the usual way for those)
                    if (cart_sure) {
                        // (C first: sure_es ends with the ES: prefix,
                        // which belongs to the operation, not to SHR)
                        if (y == 1 || y == 3) carry_in();
                        sure_es();
                        E(alu_x86[y] | 2); E(0x06); EW(cur_cart);
                        alu_done(y);
                        continue;
                    }
                    if (y != 1 && y != 3) {
                        uint16_t cj = cart_open();
                        E(alu_x86[y] | 2); E(0x06); EW(cur_cart);
                        cdone = cart_else(cj);
                    }
                }
                if ((COLD_MASK & 1) && !cold_off && !cur_cart) {
                    uint16_t j = range_check(1), j2 = j + 5;
                    if (y == 1 || y == 3) carry_in();
                    E(alu_x86[y] | 2); E(0x87); EW(GB_DW);     // op al, [bx - 6000h]
                    uint16_t done = code_top;
                    cold_begin();
                    cold_label(j2);
                    E(0x81); E(0xFB); EW(0xFF80);               // cmp bx, FF80h
                    E(0x72); E(0);
                    uint16_t p = code_top;
                    if (y == 1 || y == 3) carry_in();
                    E(alu_x86[y] | 2); E(0x87); EW(GB_DW);
                    cold_back(done);
                    code[p - 1] = code_top - p;
                    cold_label(j);
                    uint16_t rj = rom_open(1);
                    if (y == 1 || y == 3) carry_in();
                    E(0x26); E(alu_x86[y] | 2); E(0x07);        // op al, es:[bx]
                    cold_back(done);
                    code[rj - 1] = code_top - rj;
                    E(0x89); E(0xDE);
                    call_stub(ST_RDT);
                    if (y == 1 || y == 3) carry_in();
                    E(alu_x86[y] | 2); E(0x06); EW(ADDR(drc_tmp));
                    cold_back(done);
                    cold_end();
                    alu_done(y);
                    continue;
                }
                // (a table in the ROM or a variable in the cartridge's RAM
                // that HL points to now: that way first - predicted)
                uint16_t pdone = !cdone && (!cur_cart || (y != 1 && y != 3)) ? predicted(y, 0, 2) : 0;
                uint16_t j = range_check(1);
                if (y == 1 || y == 3) carry_in();
                E(alu_x86[y] | 2); E(0x87); EW(GB_DW);         // op al, [bx - 6000h]
                uint16_t wdone = 0;
                if (wmap_first(j, 1)) {
                    wdone = wfirst_done;
                    if (y == 1 || y == 3) {
                        // (carry_in's own bytes come before the prefix)
                        code_top--;
                        carry_in();
                        E(0x26);
                    }
                    E(alu_x86[y] | 2); E(0x07);                 // op al, es:[bx]
                }
                uint16_t done = slow_starts(j, 1, 0);
                uint16_t rj = rom_open(1);
                if (y == 1 || y == 3) carry_in();
                E(0x26); E(alu_x86[y] | 2); E(0x07);            // op al, es:[bx]
                uint16_t rdone = rom_else(rj);
                uint16_t kdone = 0;
                if (drc_cartp && !cdone) {
                    uint16_t k = cartp_open(1);
                    if (y == 1 || y == 3) carry_in();
                    E(0x26); E(alu_x86[y] | 2); E(0x07);
                    kdone = cartp_else(k);
                }
                E(0x89); E(0xDE);
                call_stub(ST_RDT);
                if (y == 1 || y == 3) carry_in();
                E(alu_x86[y] | 2); E(0x06); EW(ADDR(drc_tmp));
                SLOW_ENDS(done);
                SLOW_ENDS(rdone);
                if (wdone) SLOW_ENDS(wdone);
                if (cdone) SLOW_ENDS(cdone);
                if (kdone) SLOW_ENDS(kdone);
                if (pdone) SLOW_ENDS(pdone);
            } else {
                if (y == 1 || y == 3) carry_in();
                E(alu_x86[y] | 2); E(0xC0 | R8[z]);              // op al, r
            }
            alu_done(y);
            continue;
        }
        if (x == 0) {
            switch (z) {
            case 0:
                if (y == 0) break;                              // NOP
                if (y == 3) {                                   // JR e
                    // (to the next instruction, with the block going on
                    // after it - scan_block: its 12 cycles and no code.
                    // A program's delay: patch 539, as gbswan)
                    if (!b1 && !in_ram && i + 1 < n_ins) break;
                    if (operand(pc + 1, 1)) {
                        mat();
                        nflush();
                        E(0x50);                                // push ax
                        { uint16_t o = operand_at(pc + 1); E(0xA0); EW(o); }   // mov al, [e]
                        E(0x98);                                // cbw
                        E(0x05); EW(next);                      // add ax, next
                        E(0x89); E(0xC6);                       // mov si, ax
                        E(0x58);                                // pop ax
                        exit_dyn(0);
                        ended = 1;
                        break;
                    }
                    if (idle && i == idle_i && (uint16_t) (next + (int8_t) b1) == blk_pc) wait_skip();
                    exit_to(next + (int8_t) b1, 0);
                    ended = 1;
                } else {                                        // JR cc, e
                    uint16_t j = unless(y - 4);
                    uint8_t s_fl = fl, s_hfix = hfix;
                    int8_t s_nmem = nmem;
                    if (idle && i == idle_i && (uint16_t) (next + (int8_t) b1) == blk_pc) wait_skip();
                    exit_to(next + (int8_t) b1, 1);
                    fl = s_fl; hfix = s_hfix; nmem = s_nmem;
                    even_skip();
                    code[j - 1] = code_top - j;
                }
                break;
            case 1:
                if (!(op & 8)) {                                // LD rr, nn
                    if (operand(pc + 1, 2)) {
                        uint16_t o = operand_at(pc + 1);
                        E(0x8B); E(0x06 | R16[p] << 3); EW(o);                      // mov rr, [nn]
                        if (p == 3) sp_away_check(next);
                    } else {
                        E(0xB8 | R16[p]); EW(nn);
                        // (the stack out of the RAM: the interpreter's - sp_away_check)
                        if (p == 3 && SP_AWAY(nn)) { exit_interp(next); ended = 1; }
                    }
                } else {                                        // ADD HL, rr: Z kept, H and C the high byte's
                    uint8_t r = R16[p];     // CX, DX or BX: the low byte is register r, the high r + 4
                    // (H and C not looked at before they are next set -
                    // an address worked out by ADD HL, HL five times over,
                    // ZAS's - : the sum and no more; Z is in AH or will be)
                    if (!((i + 1 < n_ins ? i_live[i + 1] : FALL) & (FH | FC))) {
                        clob();
                        E(0x01); E(0xC0 | r << 3 | 3);          // add bx, rr
                        nst = 0;
                        break;
                    }
                    // (C needed, H and Z not: the sum's carry is it)
                    if (((i + 1 < n_ins ? i_live[i + 1] : FALL) & FALL) == FC) {
                        fl = 0;
                        E(0x01); E(0xC0 | r << 3 | 3);          // add bx, rr
                        E(0x9F);                                // lahf
                        E(0x80); E(0xE4); E(0x01);              // and ah, 1
                        nst = 0;
                        break;
                    }
                    mat();
                    E(0x89); E(0xC6);                           // mov si, ax
                    // (ADD HL, SP since patch 380: BP has no halves, CX
                    // lends its own; POP keeps the flags)
                    if (r == 5) { E(0x51); E(0x89); E(0xE9); }  // push cx; mov cx, bp
                    E(0x00); E(0xC0 | (r == 5 ? 1 : r) << 3 | 3);           // add bl, r.low
                    E(0x10); E(0xC0 | ((r == 5 ? 1 : r) + 4) << 3 | 7);     // adc bh, r.high
                    if (r == 5) E(0x59);                        // pop cx
                    E(0x9F);                                    // lahf
                    E(0x80); E(0xE4); E(0x11);                  // and ah, 11h
                    E(0x81); E(0xE6); EW(0x4000);               // and si, 4000h
                    E(0x09); E(0xF0);                           // or ax, si
                    nst = 0;
                }
                break;
            case 2:
                if (y < 4) {                                    // (BC), (DE)
                    E(0x89); E(y < 2 ? 0xCE : 0xD6);            // mov si, cx / dx
                    if (y & 1) { pr_pair = y < 2 ? 1 : 2; read_to(0, 0); pr_pair = 0; }
                    else write_from(0, 0, 0, next);
                } else if (y & 1) {                             // LD A, (HL+) / (HL-)
                    read_to(0, 1);
                    E(0x8D); E(0x5F); E(y < 6 ? 0x01 : 0xFF);   // lea bx, [bx +- 1]
                } else {
                    // LD (HL+), A / (HL-): HL moved first (the write may
                    // leave the block for the next instruction)
                    E(0x89); E(0xDE);                           // mov si, bx
                    E(0x8D); E(0x5F); E(y < 6 ? 0x01 : 0xFF);
                    write_from(0, 0, 0, next);
                }
                break;
            case 3: {                                           // INC rr, DEC rr: no flags
                uint8_t d = (op & 8) ? 0xFF : 0x01;
                // (the V30MZ's own INC and DEC change its flags: only
                // when the Game Boy's are in AH already, or not needed)
                if (!fl || !live) {
                    fl = 0;
                    E(((op & 8) ? 0x48 : 0x40) | R16[p]);       // inc / dec rr
                    break;
                }
                if (p == 2) { E(0x8D); E(0x5F); E(d); }
                else if (p == 3) { E(0x8D); E(0x6E); E(d); }
                else {
                    E(0x89); E(p == 0 ? 0xCE : 0xD6);           // mov si, cx / dx
                    E(0x8D); E(p == 0 ? 0x4C : 0x54); E(d);     // lea cx / dx, [si +- 1]
                }
                break;
            }
            case 4: case 5:
            {
                uint8_t nl = i + 1 < n_ins ? i_live[i + 1] : FALL;
                if (y == 6 && cur_dir) {
                    if (nl & FC) carry_in();
                    E(0xFE); E(z == 4 ? 0x06 : 0x0E); EW(cur_dir);     // inc / dec byte [..]
                    fl = 1;
                    hfix = 0;
                } else if (y == 6 && cur_cls == 1 && !cur_cart) {
                    if (nl & FC) carry_in();
                    E(0xFE); E(z == 4 ? 0x87 : 0x8F); EW(GB_DW);       // inc / dec byte [bx - 6000h]
                    fl = 1;
                    hfix = 0;
                } else if (y == 6 && cur_cls == 5 && !cur_cart) {
                    wseg_es();
                    if (nl & FC) carry_in();
                    E(0x26); E(0xFE); E(z == 4 ? 0x07 : 0x0F);         // inc / dec byte es:[bx]
                    fl = 1;
                    hfix = 0;
                } else if (y == 6) {
                    mat();
                    nflush();
                    call_stub(z == 4 ? ST_INC_HL : ST_DEC_HL);
                    EW(next);
                } else if (!(nl & (FZ | FH))) {
                    // Z and H set again before anything reads them: the
                    // V30MZ's inc / dec and nothing else - it leaves CF
                    // alone, and AH (C, when the flags are there)
                    E(0xFE); E((z == 4 ? 0xC0 : 0xC8) | R8[y]);
                } else {
                    if (nl & FC) carry_in();
                    E(0xFE); E((z == 4 ? 0xC0 : 0xC8) | R8[y]);
                    fl = 1;
                    hfix = 0;
                }
                nst = z == 5;
                break;
            }
            case 6:
                if (y == 6) write_from(0xFF, b1, 1, next);
                else if (operand(pc + 1, 1)) { uint16_t o = operand_at(pc + 1); E(0x8A); E(0x06 | R8[y] << 3); EW(o); }       // mov r, [n]
                else { E(0xB0 | R8[y]); E(b1); }
                break;
            default:
                if (y < 4) {                                    // RLCA RRCA RLA RRA
                    uint8_t nl = i + 1 < n_ins ? i_live[i + 1] : FALL;
                    if (y >= 2) carry_in();
                    E(0xD0); E(0xC0 | y << 3);
                    if (!(nl & (FZ | FH))) {
                        fl = 1;
                        hfix = 0;
                    } else {
                        E(0x9F);
                        E(0x80); E(0xE4); E(0x01);              // lahf; and ah, 1
                        fl = 0;
                    }
                    nst = 0;
                } else if (y == 4) {                            // DAA
                    mat();
                    nflush();
                    call_stub(ST_DAA);
                } else if (y == 5) {                            // CPL
                    E(0xF6); E(0xD0);                           // not al
                    if (fl) hfix = 2;
                    else { E(0x80); E(0xCC); E(0x10); }
                    nst = 1;
                } else if (y == 6) {                            // SCF
                    if (fl) { E(0xF9); hfix = 1; }
                    else { E(0x80); E(0xE4); E(0x40); E(0x80); E(0xCC); E(0x01); }
                    nst = 0;
                } else {                                        // CCF
                    if (fl) { E(0xF5); hfix = 1; }
                    else { E(0x80); E(0xE4); E(0x41); E(0x80); E(0xF4); E(0x01); }
                    nst = 0;
                }
                break;
            }
            continue;
        }
        // C0h-FFh
        switch (z) {
        case 0:
            if (y < 4) {                                        // RET cc
                uint16_t j = unless(y);
                uint8_t s_fl = fl, s_hfix = hfix;
                int8_t s_nmem = nmem;
                pop16(6);
                exit_dyn(3);
                fl = s_fl; hfix = s_hfix; nmem = s_nmem;
                even_skip();
                code[j - 1] = code_top - j;
            } else if (y == 4) {
                ended = io_write(b1, next);
            } else if (y == 6) {
                io_read(b1);
            } else {
                // ADD SP, e (y 5) and LD HL, SP + e (y 7): left to the
                // interpreter until patch 379 - GBDK's C code reads its
                // locals with LD HL, SP + e (Fydo's Magic Tiles: a third
                // of the frame in gb_step). H and C come from the low
                // byte's sum, Z and N are 0
                uint8_t nl = i + 1 < n_ins ? i_live[i + 1] : FALL;
                if (!(nl & FALL)) {
                    E(0x8D); E(y == 7 ? 0x5E : 0x6E); E(b1);      // lea bx / bp, [bp + e]
                } else {
                    if (y == 5) E(0x53);                        // push bx
                    E(0x89); E(0xEB);                           // mov bx, bp
                    E(0x80); E(0xC3); E(b1);                    // add bl, e
                    E(0x9F);                                    // lahf
                    E(0x80); E(0xD7); E((int8_t) b1 < 0 ? 0xFF : 0x00);    // adc bh, 0 / FFh
                    E(0x80); E(0xE4); E(0x11);                  // and ah, 11h: H, C
                    if (y == 5) { E(0x89); E(0xDD); E(0x5B); }  // mov bp, bx; pop bx
                    fl = 0;
                }
                nst = 0;
            }
            break;
        case 1:
            if (!(op & 8)) {                                    // POP
                if (p == 3) {
                    // (in the block's own code since 186: the routine's
                    // call, its jump and its return were half of its 48
                    // cycles on the console; ZAS and X do some ninety a
                    // frame)
                    pop16(6);                                   // SI = A:F
                    E(0x89); E(0xF0);                           // mov ax, si
                    E(0x86); E(0xE0);                           // xchg al, ah: AL = A, AH = F
                    E(0x89); E(0xC6);                           // mov si, ax
                    E(0x80); E(0xE4); E(0x40);                  // and ah, 40h
                    E(0x88); E(0x26); EW(ADDR(drc_n));          // mov [drc_n], ah
                    E(0x89); E(0xF0);                           // mov ax, si
                    E(0xD0); E(0xEC);                           // shr ah, 1
                    E(0x80); E(0xE4); E(0x50);                  // and ah, 50h: Z (80h -> 40h), H (20h -> 10h)
                    E(0xF7); E(0xC6); EW(0x1000);               // test si, 1000h
                    E(0x74); E(0x03);                           // jz +3
                    E(0x80); E(0xCC); E(0x01);                  // or ah, 1: C
                    fl = 0;
                    nst = nmem = -1;
                } else {
                    pop16(R16[p]);
                }
            } else if (p == 0 || p == 1) {                      // RET, RETI
                pop16(6);
                if (p == 1) {
                    // RETI: by the dispatcher, like what follows EI: an
                    // interrupt that has been waiting is taken now. (Until
                    // patch 168 the return went on by the table, and the
                    // interrupt waited for the next event: R-Type II's
                    // LYC interrupt at line 144, behind the vertical
                    // blank's, was taken at the next frame's first line
                    // instead of line 150, and when that was too late the
                    // status bar was drawn with the playfield's scroll.)
                    // (Only then: the other returns go on by the table.)
                    E(0xC6); E(0x06); EW(ADDR(gb.ime)); E(1);
                    mat();
                    nflush();
                    sub_cyc();
                    E(0x50);                                    // push ax
                    E(0xA0); EW(ADDR(gb_ie));                   // mov al, [gb_ie]
                    E(0x22); E(0x06); EW(GB_IO(0x0F));               // and al, [IF]
                    E(0xA8); E(0x1F);                           // test al, 1Fh
                    E(0x58);                                    // pop ax
                    E(0x74); E(0x0B);                           // jz +11
                    E(0x89); E(0x36); EW(ADDR(gb) + GB_PC);     // mov [gb.pc], si
                    jmp_stub(ST_EXIT);
                }
                exit_dyn(0);
                ended = 1;
            } else if (p == 2) {                                // JP HL
                E(0x89); E(0xDE);
                exit_dyn(0);
                ended = 1;
            } else {                                            // LD SP, HL
                E(0x89); E(0xDD);
                sp_away_check(next);
            }
            break;
        case 2:
            if (y < 4) {                                        // JP cc, nn
                uint16_t j = unless(y);
                uint8_t s_fl = fl, s_hfix = hfix;
                int8_t s_nmem = nmem;
                if (idle && i == idle_i && nn == blk_pc) wait_skip();
                exit_to(nn, 1);
                fl = s_fl; hfix = s_hfix; nmem = s_nmem;
                even_skip();
                code[j - 1] = code_top - j;
            } else if (y == 4 || y == 6) {                      // (FF00 + C)
                clob();
                E(0x89); E(0xCE);                               // mov si, cx
                E(0x81); E(0xCE); EW(0xFF00);                   // or si, FF00h
                if (y == 6) {
                    call_stub(ST_RD);
                } else if (gb_cgb && (gb.c == 0x69 || gb.c == 0x6B)) {
                    // (C as the block is translated: the palette data,
                    // loops of LD A, (HL+) / LD (C), A - Link's Awakening
                    // DX, some 220 a frame. Else s_wrt)
                    mat();
                    nflush();
                    E(0x80); E(0xF9); E(gb.c);                  // cmp cl, 69h / 6Bh
                    E(0x75); E(0);
                    uint16_t j = code_top;
                    call_stub(ST_CPD);
                    E(0xEB); E(0);
                    uint16_t done = code_top;
                    code[j - 1] = code_top - j;
                    E(0xA2); EW(ADDR(drc_tmp));
                    call_stub(ST_WRT);
                    EW(next);
                    code[done - 1] = code_top - done;
                } else {
                    mat();
                    nflush();
                    E(0xA2); EW(ADDR(drc_tmp));
                    call_stub(ST_WRT);
                    EW(next);
                }
            } else if (nn >= 0xFF00) {                          // LD (nn), A / LD A, (nn): an I/O register
                if (y == 5) ended = io_write(nn & 0xFF, next);
                else io_read(nn & 0xFF);
            } else if (nn >= 0xC000 && nn < 0xFE00 && WRAM_DIRECT(nn >= 0xE000 ? nn - 0x2000 : nn)) {
                E(y == 5 ? 0xA2 : 0xA0); EW((nn >= 0xE000 ? nn - 0x2000 : nn) - GB_OFS);
            } else if (gbc_wmap && nn >= 0xD000 && nn < 0xE000) {
                // the work RAM's bank in view, mapped (D000h-DFFFh):
                // through gbc_wseg here - until patch 414 the
                // routine (Link's Awakening DX, its variables at D3xxh and
                // DBxxh: some 75 a frame)
                if (y == 5) mat(); else clob();
                wseg_es();
                E(0x26); E(y == 5 ? 0xA2 : 0xA0); EW(nn);    // mov es:[nn], al / mov al, es:[nn]
            } else if (nn >= 0xA000 && nn < 0xC000) {
                // the cartridge's RAM (some programs keep their variables
                // there): when it is plain RAM and enabled, through its
                // segment here; else the routine
                if (cart_sure) {
                    if (y == 5) mat(); else clob();
                    sure_es();
                    E(y == 5 ? 0xA2 : 0xA0); EW(nn);            // mov es:[nn], al / mov al, es:[nn]
                    break;
                }
                if (y == 5) { mat(); nflush(); } else clob();
                E(0x80); E(0x3E); EW(ADDR(drc_ram_ok)); E(1);   // cmp byte [drc_ram_ok], 1
                E(0x75); E(0);                                  // jne slow
                uint16_t j = code_top;
                es_ram = 0; E(0x8E); E(0x06); EW(ADDR(drc_ram_seg));        // mov es, [drc_ram_seg]
                E(0x26); E(y == 5 ? 0xA2 : 0xA0); EW(nn);       // mov es:[nn], al / mov al, es:[nn]
                E(0xEB); E(0);
                uint16_t done = code_top;
                code[j - 1] = code_top - j;
                E(0xBE); EW(nn);
                if (y == 5) {
                    E(0xA2); EW(ADDR(drc_tmp));
                    call_stub(ST_WRT);
                    EW(next);
                } else {
                    call_stub(ST_RD);
                }
                SLOW_ENDS(done);
            } else if (y == 5 && nn < 0x8000 && (nn >> 8) >= drc_mbc_lo && (nn >> 8) < drc_mbc_top
                       && (((nn >> 8) | drc_mbc_or) & 1)) {
                // the second ROM area's bank (gb_drc_asm.s: wrt_bank's own tests)
                mat();
                nflush();
                if (next <= 0x4000 && !in_ram) call_stub(ST_BANK0);
                else {
                    // (the run may go on through the dispatcher: the
                    // cycles so far off the count first, as below)
                    sub_cyc();
                    call_stub(ST_BANKX); EW(next);          // (it comes back with DI set: s_wrt's 9)
                }
            } else {
                E(0xBE); EW(nn);                                // mov si, nn
                if (y == 5) {
                    mat();
                    nflush();
                    // (a write to the cartridge's registers or to an I/O
                    // register may leave the block for the dispatcher,
                    // gb_drc_asm.s, s_wrt: with the cycles of the
                    // instructions so far, which were lost there - 28 in
                    // R-Type DX's routine that ends with the RAM turned
                    // off, seen against its image, patch 468)
                    sub_cyc();
                    E(0xA2); EW(ADDR(drc_tmp));
                    call_stub(ST_WRT);
                    EW(next);
                } else {
                    clob();
                    call_stub(ST_RD);
                }
            }
            break;
        case 3:
            if (y == 0 && operand(pc + 1, 2)) {                 // JP nn, nn read as the code runs
                mat();
                nflush();
                { uint16_t o = operand_at(pc + 1); E(0x8B); E(0x36); EW(o); }  // mov si, [nn]
                exit_dyn(0);
                ended = 1;
            } else if (y == 0) {                                // JP nn
                if (idle && i == idle_i && nn == blk_pc) wait_skip();
                exit_to(nn, 0);
                ended = 1;
            } else if (y == 6) {                                // DI
                E(0xC6); E(0x06); EW(ADDR(gb.ime)); E(0);
                E(0xC6); E(0x06); EW(ADDR(drc_ei)); E(0);
            } else if (y == 7) {                                // EI: after the next instruction
                E(0xC6); E(0x06); EW(ADDR(drc_ei)); E(1);
                prev_ei = 1;
            } else {                                            // CB
                cyc++;
                uint8_t cx = b1 >> 6, cy = (b1 >> 3) & 7, r = R8[b1 & 7];
                if ((b1 & 7) == 6 && cx == 1) {                 // BIT n, (HL)
                    cyc++;
                    mat();
                    E(0x80); E(0xE4); E(0x01);                  // and ah, 1
                    E(0x80); E(0xCC); E(0x10);                  // or ah, 10h
                    if (cur_dir) {
                        E(0xF6); E(0x06); EW(cur_dir); E(1 << cy);
                    } else {
                        // (patch 483: where HL points now first, as a
                        // read - the mapped bank of the work RAM, the
                        // cartridge's RAM; these went to the routine)
                        uint16_t pdone = predicted(0, 1 << cy, 3);
                        uint16_t j = range_check(1);
                        E(0xF6); E(0x87); EW(GB_DW); E(1 << cy);   // test byte [bx - 6000h], m
                        // (and the mapped bank, first of the slow ways)
                        uint16_t wdone = 0;
                        if (wmap_first(j, 1)) {
                            wdone = wfirst_done;
                            E(0xF6); E(0x07); E(1 << cy);       // test byte es:[bx], m
                        }
                        uint16_t done = slow_starts(j, 1, 0);
                        E(0x89); E(0xDE);
                        call_stub(ST_RDT);
                        E(0xF6); E(0x06); EW(ADDR(drc_tmp)); E(1 << cy);
                        SLOW_ENDS(done);
                        if (wdone) SLOW_ENDS(wdone);
                        if (pdone) SLOW_ENDS(pdone);
                    }
                    E(0x75); E(0x03);                           // jnz +3
                    E(0x80); E(0xCC); E(0x40);                  // or ah, 40h
                    nst = 0;
                } else if ((b1 & 7) == 6 && cur_dir) {
                    // the others on (HL), at a known place: as on a register
                    uint16_t t = cur_dir;
                    cyc += ds_cyc(2);
                    if (cx == 0) {
                        if (cy == 2 || cy == 3) carry_in();
                        switch (cy) {
                        case 0: case 1: case 2: case 3:
                            E(0xD0); E(cy << 3 | 0x06); EW(t);
                            E(0xFE); E(0x06); EW(t); E(0xFE); E(0x0E); EW(t);
                            break;
                        case 4: E(0xD0); E(0x26); EW(t); break;
                        case 5: E(0xD0); E(0x3E); EW(t); break;
                        case 7: E(0xD0); E(0x2E); EW(t); break;
                        default:
                            E(0xC0); E(0x06); EW(t); E(4);
                            E(0x80); E(0x0E); EW(t); E(0);
                            break;
                        }
                        fl = 1;
                        hfix = 1;
                        nst = 0;
                    } else {
                        clob();
                        E(0x80); E(cx == 2 ? 0x26 : 0x0E); EW(t); E(cx == 2 ? (uint8_t) ~(1 << cy) : 1 << cy);
                    }
                } else if ((b1 & 7) == 6) {
                    // the others on (HL): in the work RAM or the high
                    // RAM where the byte is; elsewhere the byte to
                    // drc_tmp, the instruction on it there, and written
                    // back (which may leave the block, as any write
                    // through HL). The flags end in AH either way.
                    cyc += ds_cyc(2);
                    mat();
                    if (cx == 0) nst = 0;
                    nflush();
                    uint16_t j = range_check(1), done = 0;
                    for (uint8_t slow = 0; slow < 2; slow++) {
                        // the operand: [bx - 6000h], then [drc_tmp]
                        uint8_t rm = slow ? 0x06 : 0x87;
                        uint16_t t = slow ? ADDR(drc_tmp) : GB_DW;
                        if (slow) {
                            done = slow_starts(j, 1, 1);
                            E(0x89); E(0xDE);                   // mov si, bx
                            call_stub(ST_RDT);
                        }
                        if (cx == 0) {
                            if (cy == 2 || cy == 3) { E(0xD0); E(0xEC); }       // shr ah, 1: CF = C
                            switch (cy) {
                            case 0: case 1: case 2: case 3:     // RLC, RRC, RL, RR
                                E(0xD0); E(cy << 3 | rm); EW(t);
                                E(0xFE); E(rm); EW(t); E(0xFE); E(0x08 | rm); EW(t);    // inc, dec: ZF, CF kept
                                break;
                            case 4: E(0xD0); E(0x20 | rm); EW(t); break;    // SLA
                            case 5: E(0xD0); E(0x38 | rm); EW(t); break;    // SRA
                            case 7: E(0xD0); E(0x28 | rm); EW(t); break;    // SRL
                            default:                            // SWAP
                                E(0xC0); E(rm); EW(t); E(4);    // rol byte [..], 4
                                E(0x80); E(0x08 | rm); EW(t); E(0);     // or byte [..], 0
                                break;
                            }
                            E(0x9F); E(0x80); E(0xE4); E(0xEF); // lahf; and ah, EFh (H clear)
                        } else {                                // RES, SET
                            E(0x80); E((cx == 2 ? 0x20 : 0x08) | rm); EW(t); E(cx == 2 ? (uint8_t) ~(1 << cy) : 1 << cy);
                        }
                        if (slow) {
                            E(0x89); E(0xDE);
                            call_stub(ST_WRT);
                            EW(next);
                        }
                    }
                    SLOW_ENDS(done);
                    fl = 0;
                } else if (cx == 0) {
                    uint8_t nl = i + 1 < n_ins ? i_live[i + 1] : FALL;
                    switch (cy) {
                    case 0: case 1:                             // RLC, RRC
                        E(0xD0); E(0xC0 | cy << 3 | r);
                        if (nl & FZ) { E(0xFE); E(0xC0 | r); E(0xFE); E(0xC8 | r); }
                        break;
                    case 2: case 3:                             // RL, RR
                        carry_in();
                        E(0xD0); E(0xC0 | cy << 3 | r);
                        if (nl & FZ) { E(0xFE); E(0xC0 | r); E(0xFE); E(0xC8 | r); }
                        break;
                    case 4: E(0xD0); E(0xE0 | r); break;        // SLA
                    case 5: E(0xD0); E(0xF8 | r); break;        // SRA
                    case 7: E(0xD0); E(0xE8 | r); break;        // SRL
                    default:                                    // SWAP
                        E(0xC0); E(0xC0 | r); E(4);             // rol r, 4
                        E(0x08); E(0xC0 | r << 3 | r);          // or r, r
                        break;
                    }
                    fl = 1;
                    hfix = 1;
                    nst = 0;
                } else if (cx == 1) {                           // BIT: Z, H set, C kept
                    uint8_t nl = i + 1 < n_ins ? i_live[i + 1] : FALL;
                    if (!(nl & FC)) {
                        E(0xF6); E(0xC0 | r); E(1 << cy);       // test r, m
                        fl = 1;
                        hfix = 2;
                        nst = 0;
                        break;
                    }
                    mat();
                    E(0x80); E(0xE4); E(0x01);
                    E(0x80); E(0xCC); E(0x10);
                    E(0xF6); E(0xC0 | r); E(1 << cy);           // test r, m
                    E(0x75); E(0x03);
                    E(0x80); E(0xCC); E(0x40);
                    nst = 0;
                } else {                                        // RES, SET
                    clob();
                    E(0x80); E((cx == 2 ? 0xE0 : 0xC8) | r); E(cx == 2 ? (uint8_t) ~(1 << cy) : 1 << cy);
                }
            }
            break;
        case 4: {                                               // CALL cc, nn
            uint16_t j = unless(y);
            uint8_t s_fl = fl, s_hfix = hfix;
            int8_t s_nmem = nmem;
            push16(0xFF, next);
            exit_to(nn, 3);
            fl = s_fl; hfix = s_hfix; nmem = s_nmem;
            even_skip();
            code[j - 1] = code_top - j;
            break;
        }
        case 5:
            if (!(op & 8)) {                                    // PUSH
                if (p == 3) {
                    push_af();
                } else {
                    push16(R16[p], 0);
                }
            } else {                                            // CALL nn
                if (!operand(pc + 1, 2) && nn < 0x4000 && hbl_wait_at(nn)) {
                    // (a routine that only waits for the horizontal blank's
                    // start, PUSH AF / two STAT loops / POP AF / RET:
                    // R-Type DX's at 130Eh, before its writes to the video
                    // memory, 40 calls a frame. Done here: both waits at
                    // once (s_wait_stat2) and on to the instruction after
                    // the call by a joined jump, its stack written as the
                    // routine writes it - not its block, its flags'
                    // conversions and a RET through the tables each time.
                    // When the routine cannot, the call as ever)
                    mat();
                    nflush();
                    // (at double speed the halves rounded as in the
                    // routine's own block, which starts its count afresh)
                    uint8_t s_frac = ds_frac;
                    ds_frac = 0;
                    uint8_t c7 = ds_cyc(4);                        // (PUSH AF, the first LDH)
                    c7 += ds_cyc(3);
                    cyc += c7;
                    sub_cyc();
                    E(0x50);                                    // push ax
                    call_stub(ST_WAIT_STAT2);
                    {
                        uint8_t c1 = ds_cyc(2);
                        c1 += ds_cyc(2);
                        c1 += ds_cyc(3);
                        E(0x01); E(0x0E); E(c1);                // (modes 0, then 1-3; AND, JR, LDH between the reads)
                    }
                    E(0x58);                                    // pop ax (CF kept)
                    E(0x73); E(0x03);                           // jnc +3
                    E(0xE9); EW(0);                             // jmp near: the call as ever
                    uint16_t jf = code_top;
                    uint8_t s_fl = fl, s_hfix = hfix;
                    int8_t s_nmem = nmem, s_nst = nst;
                    uint8_t s_es = es_ram;
                    push16(0xFF, next);
                    push_af();
                    E(0x8D); E(0x6E); E(0x04);                  // lea bp, [bp + 4]: the routine's POP AF, RET
                    cyc += ds_cyc(2);                           // (AND, JR, POP AF, RET)
                    cyc += ds_cyc(2);
                    cyc += ds_cyc(3);
                    cyc += ds_cyc(4);
                    exit_to(next, 0);
                    code[jf - 2] = (uint8_t) (code_top - jf);
                    code[jf - 1] = (uint8_t) ((code_top - jf) >> 8);
                    fl = s_fl; hfix = s_hfix; nmem = s_nmem; nst = s_nst; es_ram = s_es;
                    cyc = 0;                                    // (the routine's cycles counted in its own exit only)
                    ds_frac = s_frac;                           // (the call's own cycles as without the routine)
                    E(0x83); E(0xC7); E(c7);                    // add di, n: as before the routine
                }
                push16(0xFF, next);
                if (operand(pc + 1, 2)) {
                    mat();
                    nflush();
                    { uint16_t o = operand_at(pc + 1); E(0x8B); E(0x36); EW(o); }  // mov si, [nn]
                    exit_dyn(0);
                } else {
                    exit_to(nn, 0);
                }
                ended = 1;
            }
            break;
        case 6:
            if (y == 1 || y == 3) carry_in();
            E(alu_x86[y] | 4); E(b1);                           // op al, n
            alu_done(y);
            break;
        default:                                                // RST
            push16(0xFF, next);
            exit_to(y * 8, 0);
            ended = 1;
            break;
        }
        // (EI: the instruction after it, then the interrupts are on. At
        // the block's end by the dispatcher, as ever; inside the block by
        // ei_on, before the instruction that follows - ei_due)
        if (!ended && after_ei && i + 1 >= n_ins) {
            exit_to(next, 0);
            ended = 1;
        }
    }
    // (the block's last instruction was EI's next and came round the lines
    // above - an LD r, r' goes on from the top: out by the dispatcher too)
    after_ei = ei_due;
    if (!ended) exit_to(i_pc[n_ins], 0);
    after_ei = 0;
    cold_flush(0);
}

// a loop that waits on STAT (its instructions s to n - 1, the last the
// jump back): the modes it goes round in, if the mode alone decides (the
// same whatever STAT's other bits are); 0 if not, or if it is not known
static uint8_t wait_modes(uint8_t s, uint8_t n) {
    uint8_t mask = 0;
    for (uint8_t m = 0; m < 4; m++) {
        uint8_t taken[2];
        for (uint8_t v = 0; v < 2; v++) {
            uint8_t a = (v ? 0xFC : 0x80) | m, z = 0, c = 0, cknown = 0, seen = 0;
            for (uint8_t i = s; i < n; i++) {
                uint8_t op = rb(i_pc[i]), b1 = rb(i_pc[i] + 1);
                if (op == 0xF0 || op == 0xFA) {
                    if (b1 != 0x41 || seen || i != s) return 0;     // (STAT, once, first)
                    seen = 1;
                } else if (i == s && op == 0x7E) {
                    // (patch 578: LD A, (HL), HL at STAT - the caller's
                    // code looks at HL as it runs, wait_skip)
                    seen = 1;
                } else if (i == s && op == 0xCB && (b1 & 0xC7) == 0x46) {
                    // (BIT n, (HL): the flag from STAT, A not STAT - no
                    // test of A may follow, below)
                    z = !(a >> ((b1 >> 3) & 7) & 1); cknown = 0;
                    seen = 2;
                } else if (seen == 2 && i != n - 1) {
                    return 0;
                } else if (op == 0xE6) { a &= b1; z = !a; c = 0; cknown = 1; }
                else if (op == 0xF6) { a |= b1; z = !a; c = 0; cknown = 1; }
                else if (op == 0xEE) { a ^= b1; z = !a; c = 0; cknown = 1; }
                else if (op == 0xFE) { z = a == b1; c = a < b1; cknown = 1; }
                else if (op == 0xA7 || op == 0xB7) { z = !a; c = 0; cknown = 1; }
                else if (op == 0x2F) { a = ~a; }
                else if (op == 0xCB && (b1 >> 6) == 1 && (b1 & 7) == 7) { z = !(a >> ((b1 >> 3) & 7) & 1); cknown = 0; }
                else if (op == 0x00) { }
                else if (i == n - 1) {
                    uint8_t cc = (op >> 3) & 3;
                    if (cc >= 2 && !cknown) return 0;
                    taken[v] = cc == 0 ? !z : cc == 1 ? z : cc == 2 ? !c : c;
                } else {
                    return 0;
                }
            }
        }
        if (taken[0] != taken[1]) return 0;
        if (taken[0]) mask |= 1 << m;
    }
    return mask == 15 ? 0 : mask;
}

static blk_t __far *find_done(uint16_t pc, uint16_t key) {
    blk_t __far *b = find(pc, key);
    if (b && aot_pass2 && (b->seg > code_seg || (b->seg == code_seg && b->off >= code_top))) return 0;
    return b;
}
// the instructions of the block at pc, and the flags needed before each
// (gb_asm.s, gbd_scan_fast: the instructions scan_block has nothing of
// its own to do for, as many as come. 0: the next is scan_block's, or the
// block is full; 1: the block ends; 2: a block may start at scan_pc; 3:
// scan_cdir and scan_ccls are wanted)
uint8_t gbd_scan_fast(void);
uint16_t scan_pc, scan_tl1, scan_cdir[3];
// (from which instruction a block ends where another already starts: the
// seventh, a short block being dearer than a few instructions translated
// twice; the image's builder from the second - its room is what runs
// out, and what does not fit is the interpreter's: GB-AOT.md)
uint16_t scan_min = 6;
uint8_t scan_total, scan_anyk, scan_cok, scan_ccls[3];
// (patch 579) What scan_total may come to before the block ends: 90, or
// SCAN_LIM_RUN for a block that starts in a run of the copies s_unr_* does
// at once (gb_asm.s, gbd_scan_fast, reads it too)
#define SCAN_LIM 90
#define SCAN_LIM_RUN 160
uint8_t scan_lim = SCAN_LIM;
// 1 when pc is in a run of LD A, (HL+) / LD (DE), A / INC E (or (BC) / INC
// C) with four of them whole from there on: at its first, second or third
// byte
__attribute__((noinline)) static uint8_t unr_run_at(uint16_t pc) {
    for (uint8_t p = 0; p < 3; p++) {
        uint8_t o2 = rb(pc + p + 1), o3 = rb(pc + p + 2), r = 1;
        if (rb(pc + p) != 0x2A || !((o2 == 0x12 && o3 == 0x1C) || (o2 == 0x02 && o3 == 0x0C))) continue;
        if ((p >= 1 && rb(pc + p - 1) != o3) || (p == 2 && rb(pc) != o2)) continue;
        while (r < 4 && rb(pc + p + 3 * r) == 0x2A && rb(pc + p + 3 * r + 1) == o2 && rb(pc + p + 3 * r + 2) == o3) r++;
        if (r == 4) return 1;
    }
    return 0;
}
void gbd_scan_live(void);       // (gb_asm.s: i_live from i_fa, last to first)
#define i_fa ((uint8_t*) 0xFDD8)
#define fa i_fa
#define total scan_total
__attribute__((noinline)) static void scan_block(uint16_t pc) {
    n_ins = 0;
    scan_anyk = 0;
    i_known = 0xFF;
    uint8_t after_ei = 0;
    total = 0;
    uint16_t kv[3] = { 0, 0, 0 };
    uint8_t kn[3] = { 0, 0, 0 }, any = 0, has41 = 0;
    uint8_t clo[3], chi[3], ckn[3] = { 0, 0, 0 }, anyc = 0;
    uint16_t tl1 = tlen > 1 ? tlen - 1 : 0;
    // (an image's block in the first ROM area ends before an instruction
    // that could reach 4000h: the bytes there are another bank's when it
    // runs - GB-AOT.md. The interpreter does such an instruction)
    uint8_t edge = drc_aot && pc < 0x4000;
    if (edge && tl1 > (uint16_t) (0x3FFD - pc)) tl1 = pc < 0x3FFD ? 0x3FFD - pc : 0;
    scan_tl1 = tl1;
    scan_min = drc_aot == 2 ? 1 : 6;
    // (patch 579) Toki Tori's copies are 127 of those written out, come
    // into at a place worked out. A triplet weighs 11 in the total, so a
    // block held 8 of them and each call of s_unr_* did 7 or 8 bytes: 153
    // calls a frame, 255 cycles each, 224 of them the same whatever the
    // bytes. Such a block now goes on to MAXI instructions, 13 of them
    // and one instruction more: 67 cycles of the Game Boy at most, where
    // 15 PUSH in a row were 60 already.
    scan_lim = !in_ram && pc < 0x7FF0 && unr_run_at(pc) ? SCAN_LIM_RUN : SCAN_LIM;
    while (n_ins < MAXI && total < scan_lim) {
        if (edge && pc >= 0x3FFD && n_ins) break;
        if (!after_ei) {
            scan_pc = pc;
            uint8_t r = gbd_scan_fast();
            pc = scan_pc;
            if (r == 1) break;
            if (r == 2) {
                if (find_done(pc, pc < 0x4000 ? drc_key0 : drc_keyx)) break;
                continue;
            }
            if (r == 3) {
                // what the next instruction's i_dir and i_cls are, as the
                // lines below would make them
                for (uint8_t k = 0; k < 3; k++) {
                    scan_cdir[k] = !(any && kn[k]) ? 0
                        : WRAM_DIRECT(kv[k]) || (kv[k] >= 0xFF80 && kv[k] < 0xFFFF) ? kv[k] - GB_OFS
                        : kv[k] >= 0xA000 && kv[k] < 0xC000 ? kv[k] : 0;
                    uint8_t lo = clo[k], hi = chi[k];
                    scan_ccls[k] = !(anyc && ckn[k]) ? 0 : lo >= 0xC0 && hi < (gbc_wtop >> 8) ? 1
                        : hi <= 0x3F ? 3 : lo >= 0x40 && hi <= 0x7F ? 4 : CLS_WMAP(lo, hi);
                }
                scan_cok = 1;
                continue;
            }
            if (!(n_ins < MAXI && total < scan_lim)) break;
        }
        uint8_t op, cb;
        {
            uint16_t o = pc - tbase;
            if (o < tl1) { op = tbuf[o]; cb = tbuf[o + 1]; }
            else { op = rb(pc); cb = rb(pc + 1); }
        }
        const uint8_t *inf = op_inf[op];
        uint8_t m = inf[1];
        total += ((m >> 2) & 7) + 2;
        uint8_t f = op != 0xCB ? inf[0] : op_flags(op, cb);
        // (JR to the next instruction: not the block's end - gb_asm.s, scf_jr)
        if (op == 0x18 && !cb && !in_ram) f = 0;
        // (what is known of BC, DE, HL: nothing, and nothing kept, until
        // the block's first LD rr, nn or LD B / D / H, n - i_known)
        if (any | anyc) {
            i_dir[0][n_ins] = i_dir[1][n_ins] = i_dir[2][n_ins] = 0;
            i_cls[0][n_ins] = i_cls[1][n_ins] = i_cls[2][n_ins] = 0;
        }
        if (anyc) {
            for (uint8_t k = 0; k < 3; k++)
                if (ckn[k]) {
                    uint8_t lo = clo[k], hi = chi[k];
                    i_cls[k][n_ins] = lo >= 0xC0 && hi < (gbc_wtop >> 8) ? 1
                        : hi <= 0x3F ? 3 : lo >= 0x40 && hi <= 0x7F ? 4 : CLS_WMAP(lo, hi);
                }
        }
        if ((m & 0x20) && op < 0x30) {
            // LD rr, nn; LD B / D / H, n (unless read as the code runs)
            uint8_t k = op >> 4;
            uint16_t at = pc + ((op & 0x0F) == 0x01 ? 2 : 1);
            if (in_ram && tmpl_bit(at)) ckn[k] = 0;
            else { clo[k] = chi[k] = rb(at); ckn[k] = 1; anyc = 1; if (i_known == 0xFF) i_known = n_ins + 1; }
        } else if (anyc) {
            uint8_t k = (op >> 4) & 3, lowop = op & 0x0F;
            if (op < 0x30 && lowop == 0x04) { if (chi[k] == 0xFF) ckn[k] = 0; else { clo[k]++; chi[k]++; } }
            else if (op < 0x30 && lowop == 0x05) { if (clo[k] == 0) ckn[k] = 0; else { clo[k]--; chi[k]--; } }
            else if ((op < 0x30 && lowop == 0x03) || op == 0x22 || op == 0x2A) { if (chi[k] == 0xFF) ckn[k] = 0; else chi[k]++; }
            else if (op < 0x30 && lowop == 0x0B) { if (clo[k] == 0) ckn[k] = 0; else clo[k]--; }
            else if (op == 0x32 || op == 0x3A) { if (clo[2] == 0) ckn[2] = 0; else clo[2]--; }
            else if ((op & 0xCF) == 0x09 || op == 0xF8) ckn[2] = 0;                             // ADD HL, rr; LD HL, SP + e
            else if (op >= 0x40 && op < 0x70 && !(op & 0x08) && (op & 7) != ((op >> 3) & 7)) ckn[(op >> 4) & 3] = 0;   // LD B / D / H, x
            else if ((op & 0xCF) == 0xC1 && op < 0xF0) ckn[k] = 0;                              // POP rr
            else if (op == 0xCB && (cb >> 6) != 1 && (cb & 7) < 6 && !(cb & 1)) ckn[(cb & 7) >> 1] = 0;
        }
        if ((m & 0x20) && op == 0xF0 && cb == 0x41 && n_ins) has41 = 1;
        if ((m & 0x20) && (op & 0xCF) == 0x01 && !(in_ram && (tmpl_bit(pc + 1) || tmpl_bit(pc + 2)))) {
            // LD rr, nn: known from here (unless it is read as the code runs)
            uint8_t rr = op >> 4;
            kn[rr] = 1;
            kv[rr] = cb | (uint16_t) rb(pc + 2) << 8;
            any = 1;
            if (i_known == 0xFF) i_known = n_ins + 1;
        } else if (any) {
            // (only once one of them is known: most blocks never come here)
            for (uint8_t k = 0; k < 3; k++)
                if (kn[k])
                    i_dir[k][n_ins] = WRAM_DIRECT(kv[k]) || (kv[k] >= 0xFF80 && kv[k] < 0xFFFF) ? kv[k] - GB_OFS
                        : kv[k] >= 0xA000 && kv[k] < 0xC000 ? kv[k] : 0;    // (A000h up: the cartridge's RAM, the address itself)
            // the flags again, for an access that cannot leave the block
            uint8_t ox = op >> 6, oy = (op >> 3) & 7, oz = op & 7;
            if (i_dir[2][n_ins] && !DIR_CART(i_dir[2][n_ins])) {
                if ((ox == 1 && oy == 6 && oz != 6) || op == 0x36 || op == 0x22 || op == 0x32) f = 0;
                else if (op == 0x34 || op == 0x35) f = FZ | FH;
                else if (op == 0xCB && (cb & 7) == 6 && (cb >> 6) != 1)
                    f = (cb >> 6) ? 0 : FALL | (((cb >> 3) & 7) == 2 || ((cb >> 3) & 7) == 3 ? RD(FC) : 0);
            }
            if ((op == 0x02 && i_dir[0][n_ins] && !DIR_CART(i_dir[0][n_ins])) || (op == 0x12 && i_dir[1][n_ins] && !DIR_CART(i_dir[1][n_ins]))) f = 0;
            // what the instruction does to BC, DE, HL
            uint8_t rr = (op >> 4) & 3;
            if (ox == 0 && oz == 3 && rr < 3) kv[rr] += (op & 8) ? -1 : 1;
            else if (op == 0x22 || op == 0x2A) kv[2]++;
            else if (op == 0x32 || op == 0x3A) kv[2]--;
            else if (ox == 0 && oz == 1 && (op & 8)) kn[2] = 0;                        // ADD HL, rr
            else if ((ox == 1 && oy < 6) || (ox == 0 && (oz == 4 || oz == 5 || oz == 6) && oy < 6)) kn[oy >> 1] = 0;   // LD r, x; INC r; DEC r; LD r, n
            else if (ox == 3 && oz == 1 && !(op & 8) && rr < 3) kn[rr] = 0;            // POP rr
            else if (op == 0xCB && (cb & 7) < 6 && (cb >> 6) != 1) kn[(cb & 7) >> 1] = 0;
            else if (op == 0xF8) kn[2] = 0;
        }
        i_pc[n_ins] = pc;
        i_inf[n_ins] = m;
        fa[n_ins++] = f;
        pc += m & 3;
        if (f & F_END) break;
        // (patch 503: the instruction after EI does not end the block any
        // more - translate_block, ei_on)
        after_ei = (m & 0x20) && op == 0xFB;
        if (in_ram && pc - blk_pc > 48) break;
        // a block already starts at the next instruction: this one ends
        // there and goes on into it (a jump the dispatcher joins), not
        // through a second translation of the same code. Race Drivin'
        // jumps into the middle of its rows of unrolled instructions at
        // every place: 34,779 bytes of it translated for 22,102 there are.
        if (n_ins >= scan_min && !in_ram && !after_ei && pc < 0x8000) {
            // (drc_hash0, drc_hashx: the key's part of hash(), kept by the bank's change)
            uint16_t h = (pc ^ (pc >> 6) ^ (pc < 0x4000 ? drc_hash0 : drc_hashx)) & (TABLE_N - 1);
            if ((HAS_AT(h) & bit_of[h & 7]) && find_done(pc, pc < 0x4000 ? drc_key0 : drc_keyx)) break;
        }
        scan_anyk = any | anyc;
        scan_cok = 0;       // (scan_cdir, scan_ccls: made when gbd_scan_fast asks)
    }
    i_pc[n_ins] = pc;
    // a loop that waits: A loaded from memory or an I/O register, tested,
    // and a conditional jump back to the start; nothing written, no
    // register but A changed
    idle = 0;
    // (CP (HL) / JR cc to itself: a wait for the byte HL points at to be,
    // or stop being, A. Donkey Kong Land waits for a line that way, HL at
    // LY: what HL is, is seen when it runs. gb_drc_asm.s, s_skip_hl)
    if (!in_ram && n_ins >= 2 && rb(blk_pc) == 0xBE && (rb(blk_pc + 1) & 0xE7) == 0x20 && rb(blk_pc + 2) == 0xFD) {
        idle = 4;
        idle_i = 1;
        idle_modes = 0;
    } else
    // (patch 577) In RAM too, for a wait on LY or on STAT and no other,
    // and in a form of the code with no operand read as it runs.
    // infinity.gb waits for each line of its picture with LDH A, (44h) /
    // CP B / JR NZ, at D205h and D20Bh in the work RAM, and for the
    // blank before each color it writes with LDH A, (41h) / AND 2 / JR
    // NZ at D3F2h: a turn at a time it was 5,000 turns a frame, each
    // with its read of LY. The time skipped is the same as for a loop in
    // the ROM; the block's bytes are compared every time it is entered,
    // as for any code in RAM.
    if (!in_ram || ram_plain()) {
        uint8_t kind = 1, loaded = 0, at_hl = 0;
        for (uint8_t i = 0; i < n_ins && i < 6; i++) {
            uint8_t op = rb(i_pc[i]), b1 = rb(i_pc[i] + 1);
            if ((op & 0xE7) == 0x20 || (op & 0xE7) == 0xC2 || op == 0x18 || op == 0xC3) {
                uint16_t t = (op & 0xC0) ? b1 | (uint16_t) rb(i_pc[i] + 2) << 8 : i_pc[i] + 2 + (int8_t) b1;
                // (a conditional jump on, out of the loop: the wait goes on
                // after it. Crystalis waits so for its VBlank: IE's bit 0,
                // then a byte of the high RAM)
                if (loaded && ((op & 0xE7) == 0x20 || (op & 0xE7) == 0xC2) && t > i_pc[i]) continue;
                // the first jump back: to the block's start?
                // (a jump to itself is a wait too: for an interrupt)
                if (t == blk_pc && (loaded || (i == 0 && (op == 0x18 || op == 0xC3)))) {
                    idle = at_hl ? (kind == 1 ? 5 : 0) : kind;
                    idle_i = i;
                    idle_modes = kind == 3 && op != 0x18 && op != 0xC3 ? wait_modes(0, i + 1) : 0;
                    // (patch 578: read through HL - if HL is at STAT when
                    // it runs, the modes it goes round in)
                    if (idle == 5 && op != 0x18 && op != 0xC3) idle_modes = wait_modes(0, i + 1);
                }
                break;
            } else if (op == 0xF0 || op == 0xFA) {
                uint16_t a = op == 0xF0 ? 0xFF00 | b1 : b1 | (uint16_t) rb(i_pc[i] + 2) << 8;
                if (a == 0xFF04 || a == 0xFF05) break;
                if (a == 0xFF44) { if (kind < 2) kind = 2; }
                else if (a == 0xFF41) kind = 3;
                loaded = 1;
            } else if (i == 0 && (op == 0x7E || (op == 0xCB && (b1 & 0xC7) == 0x46))) {
                // (LD A, (HL) or BIT n, (HL) first: Pokemon Pinball waits
                // so, Crystalis too, for a byte their interrupts write.
                // Where HL is, is seen as it runs)
                at_hl = 1;
                loaded = 1;
            } else if ((op >= 0xB8 && op <= 0xBF && op != 0xBE) || (op >= 0xA0 && op <= 0xB7 && (op & 7) != 6)
                || op == 0xFE || op == 0xE6 || op == 0xF6 || op == 0xEE || op == 0x00 || op == 0x2F
                || (op == 0xCB && (b1 >> 6) == 1 && (b1 & 7) == 7)) {
                // CP, AND, OR, XOR with a register or a constant, CPL, BIT n, A
                if (!loaded) break;
            } else {
                break;
            }
        }
        if (in_ram && idle != 2 && idle != 3) idle = 0;
    }
    // the same wait further on in the block (LDH A, (41h), tests, a
    // conditional jump back to that read): the read does the waiting too
    n_stat = 0;
    if (!in_ram && has41) {
        for (uint8_t s = 1; s + 1 < n_ins && n_stat < 3; s++) {
            if (rb(i_pc[s]) != 0xF0 || rb(i_pc[s] + 1) != 0x41) continue;
            for (uint8_t i = s + 1; i < n_ins && i < s + 6; i++) {
                uint8_t op = rb(i_pc[i]), b1 = rb(i_pc[i] + 1);
                if ((op & 0xE7) == 0x20 || (op & 0xE7) == 0xC2) {
                    uint16_t t = (op & 0xC0) ? b1 | (uint16_t) rb(i_pc[i] + 2) << 8 : i_pc[i] + 2 + (int8_t) b1;
                    uint8_t m = t == i_pc[s] ? wait_modes(s, i + 1) : 0;
                    if (m) {
                        uint8_t fw = 0;
                        for (uint8_t k = s + 1; k < i; k++) {
                            uint8_t o = rb(i_pc[k]);
                            fw |= o == 0xCB ? 0x0E : o == 0x2F ? 0x06 : o == 0x00 ? 0 : 0x0F;
                        }
                        stat_at[n_stat] = s;
                        stat_jr[n_stat] = i;
                        stat_fw[n_stat] = fw;
                        stat_mask[n_stat++] = m;
                    }
                    break;
                }
                if (op == 0xE6 || op == 0xF6 || op == 0xEE || op == 0xFE || op == 0xA7 || op == 0xB7 || op == 0x2F
                    || op == 0x00 || (op == 0xCB && (b1 >> 6) == 1 && (b1 & 7) == 7)) continue;
                break;
            }
        }
    }
    // (a pair: the second loop's tests write every flag the first's do, so
    // the first's tests can be passed over - A is read again in between)
    fuse_r1 = fuse_r2 = 0xFF;
    for (uint8_t k = 0; k + 1 < n_stat; k++)
        if (stat_at[k + 1] == stat_jr[k] + 1 && !(stat_fw[k] & ~stat_fw[k + 1])) {
            fuse_r1 = stat_at[k];
            fuse_r2 = stat_at[k + 1];
            break;
        }
    // (... or the block's own first wait, in idle_modes and not in
    // stat_at, and the loop right after it: R-Type DX's LDH A, (41h) /
    // AND 3 / OR A / JR Z back, then the same with JR NZ - for the
    // end of a horizontal blank, then the next one. Only these very bytes:
    // the second loop's tests write every flag the first's do)
    if (fuse_r1 == 0xFF && idle == 3 && idle_modes == 1 && idle_i == 3
        && n_stat && stat_at[0] == 4 && stat_jr[0] == 7 && stat_mask[0] == 14
        && rb(blk_pc) == 0xF0 && rb(i_pc[3]) == 0x28 && rb(i_pc[7]) == 0x20
        && rb(i_pc[1]) == 0xE6 && rb(i_pc[1] + 1) == 3 && rb(i_pc[2]) == 0xB7
        && rb(i_pc[5]) == 0xE6 && rb(i_pc[5] + 1) == 3 && rb(i_pc[6]) == 0xB7) {
        fuse_r1 = 0;
        fuse_r2 = 4;
    }
    gbd_scan_live();
}

#undef fa
#undef total

// A block's places in the table: the hash's, then far from it. (Until
// patch 167 the next seven: the blocks of one routine, a few bytes apart,
// have neighbouring first places and soon filled each other's; Donkey
// Kong Land forgot everything with 1,247 blocks of 8,192.)
#define PROBES 12
#define PLACE(h, i) (((h) ^ (uint16_t) (i) * 0x0B6Du) & (TABLE_N - 1))
#define RAM_FORMS 6     // the forms a block of code in RAM is translated in, besides its first
static blk_t __far *find(uint16_t pc, uint16_t key) {
    uint16_t h = hash(pc, key);
    for (uint8_t i = 0; i < PROBES; i++) {
        blk_t __far *b = &TABLE[PLACE(h, i)];
        if (!b->key) return 0;
        if (b->pc == pc && b->key == key) return b;
    }
    return 0;
}

// code in RAM: still the bytes that were translated? Before the block's
// code: the bytes that can be read as the code runs (16, a bit each),
// those that are (16; not compared), are there any, the forms met
// since (gbd_run_frame), the bytes translated, their number.
#define RAM_HEAD 34
static uint8_t ram_same(blk_t __far *b, uint16_t pc) {
    const uint8_t __far *c = MK_FP(b->seg, b->off - 1);
    uint8_t len = *c;
    c -= len;
    if ((pc >= 0xC000 && pc <= gbc_wtop - len) || (pc >= 0xFF80 && pc <= 0xFFFF - len)) {
        // (the work RAM, the high RAM: where they are)
        // (gb_asm.s: a block with nothing read as it runs has no bit set)
        drc_cmp_p = c;
        drc_cmp_ram = pc - GB_OFS;
        drc_cmp_len = len;
        return gbd_ram_cmp();
    }
    if (ram_where(pc, len) == 2) {
        // (patch 509: a mapped bank of the work RAM - the bytes read as
        // the code runs, the header's second 16, are not compared, as
        // gbd_ram_cmp leaves them out)
        const uint8_t __far *m = MK_FP(gbc_wseg, pc);
        const uint8_t __far *run = c - 18;
        for (uint8_t i = 0; i < len; i++)
            if (c[i] != m[i] && !(i < 128 && (run[i >> 3] >> (i & 7) & 1))) return 0;
        return 1;
    }
    for (uint8_t i = 0; i < len; i++)
        if (c[i] != gbf_read(pc + i)) return 0;
    return 1;
}

/*
 * .dyn (patch 382): the blocks of the ROM translated, by their address and
 * key (the bank + 1), in a file next to the ROM (gb_main.c, dyn_load and
 * dyn_save), translated again when the game starts, in the order they
 * were first translated (a block stops where one already translated
 * starts: scan_block): the first time the game gets to a place, it does
 * not stop to translate it. As the Z80 plugins' (patch 311). In the PSRAM
 * bank 3 of the linear area's 16 (DYN_LSEG: 73h, 13h until patch 383; not
 * in the linear area itself, reached only through
 * the RAM window): two bits for each block seen (the file's and those
 * translated since; two 16-bit hashes, two maps: a block is left out only
 * when others set both its bits), and the list of the new ones, added to
 * the file's end when a state is kept or START + Y1 goes back to the menu.
 */
#define DYN_SEEN_OFF 0x0000u
_Static_assert(DYN_LOG_OFF + DYN_LOG_MAX * 4ul <= DYN_SEEN2_OFF, "the .dyn list is over the second map");
uint16_t gbd_dyn_n;
static uint16_t dyn_hash(uint16_t pc, uint16_t key) {
    return pc ^ (uint16_t) (key * 0x2F1Bu);
}
// the block's bits: 1 if both were set already (set now). One 16-bit
// hash left out a block whose bit another had set: 62 of 3,001 Color
// blocks in the fast tables were missing from the .dyn files (the 414
// analysis, collisioni.csv); a second map with another hash (DYN_SEEN2_OFF)
// leaves out only a block both of whose bits others set
static uint8_t dyn_seen(uint16_t pc, uint16_t key) {
    uint16_t h = dyn_hash(pc, key);
    uint16_t h2 = (uint16_t) (pc + key * 0x9E37u);
    uint8_t __far *p = MK_FP(0x1000, DYN_SEEN_OFF + (h >> 3));
    uint8_t __far *q = MK_FP(0x1000, DYN_SEEN2_OFF + (h2 >> 3));
    gbd_lin_open(DYN_LSEG);
    uint8_t a = *p, b = *q;
    uint8_t m = bit_of[h & 7], n = bit_of[h2 & 7];
    if (!(a & m)) *p = a | m;
    if (!(b & n)) *q = b | n;
    gbd_lin_close();
    return (a & m) && (b & n);
}
static uint16_t dyn_cnt0;       // (patch 543: the first area's blocks in the .dyn - the plugin's own region's, dreg_free)
void gbd_dyn_clear(void) {
    gbd_dynq_n = gbd_dynq_i = 0;
    gbd_lin_open(DYN_LSEG);
    _fmemset(MK_FP(0x1000, DYN_SEEN_OFF), 0, 0x2000);
    _fmemset(MK_FP(0x1000, DYN_SEEN2_OFF), 0, 0x2000);
    _fmemset(MK_FP(0x1000, DYN_CNT_OFF), 0, 0x200);     // (patch 543: the blocks by bank, dreg_bank)
    gbd_lin_close();
    dyn_cnt0 = 0;
    gbd_dyn_n = 0;
}
void gbd_dyn_seed(uint16_t pc, uint16_t key) {
    dyn_seen(pc, key);
}
static void dyn_note(uint16_t pc, uint16_t key) {
    if (dyn_seen(pc, key) || gbd_dyn_n >= DYN_LOG_MAX) return;
    uint16_t r[2] = { pc, key };
    gbd_lin_put(DYN_LSEG, DYN_LOG_OFF + gbd_dyn_n * 4, r, 4);
    gbd_dyn_n++;
}
/* The .dyn's blocks waiting (patch 457). Translating them all when the
   game starts took seconds (six, a long list on the console) before the
   first frame. Now the files' blocks are put in a list (PSRAM bank 71h,
   DYN_QSEG: 16,384 at most, the rest of a longer list is left to the
   game), the first DYN_Q_FIRST are translated at the start and the rest
   one at a time while a frame waits for its time (gb_video.c, gbv_wait).
   A block the game gets to before its turn is translated there, as with
   no .dyn - the short stop the file is for, but only for those. After a
   state's load or a change of mode (dyn_read again) the list is gone
   through again from its start, with no file read. */
#define DYN_Q_FIRST 64
uint16_t gbd_dynq_n, gbd_dynq_i;
void gbd_dynq_add(const uint8_t *b, uint8_t k) {
    // (all of them marked seen, the window opened once: one at a time,
    // dyn_seen, it was a second for 20,000)
    gbd_lin_open(DYN_LSEG);
    for (uint8_t i = 0; i < k; i++) {
        uint16_t pc = b[i * 4] | (b[i * 4 + 1] << 8), key = b[i * 4 + 2] | (b[i * 4 + 3] << 8);
        uint16_t h = dyn_hash(pc, key), h2 = (uint16_t) (pc + key * 0x9E37u);     // (both maps: dyn_seen)
        *(uint8_t __far*) MK_FP(0x1000, DYN_SEEN_OFF + (h >> 3)) |= bit_of[h & 7];
        *(uint8_t __far*) MK_FP(0x1000, DYN_SEEN2_OFF + (h2 >> 3)) |= bit_of[h2 & 7];
        // (patch 543: counted, by bank - what each will want of its region)
        if (pc < 0x4000) dyn_cnt0++;
        else if (pc < 0x8000 && key && key <= 0x100) (*(uint16_t __far*) MK_FP(0x1000, DYN_CNT_OFF + (key - 1) * 2))++;
    }
    gbd_lin_close();
    if (k > DYN_Q_MAX - gbd_dynq_n) k = DYN_Q_MAX - gbd_dynq_n;
    if (!k) return;
    gbd_lin_put(DYN_QSEG, gbd_dynq_n * 4, b, k * 4);
    gbd_dynq_n += k;
}
// the next one translated: 0 when there is none left (or no room: the
// rest is given up)
uint8_t gbd_dynq_step(void) {
    if (gbd_dynq_i >= gbd_dynq_n) return 0;
    uint16_t r[2];
    gbd_lin_open(DYN_QSEG);
    _fmemcpy(r, MK_FP(0x1000, gbd_dynq_i * 4), 4);
    gbd_lin_close();
    gbd_dynq_i++;
    // (the list's blocks are of the speed the blocks are for: not under
    // the other speed's keys, should that be the speed now)
    uint16_t ko = drc_kodd;
    if (ko) kodd_set(0);
    uint8_t go = gbd_dyn_pre(r[0], r[1]);
    if (ko) kodd_set(ko);
    if (!go) gbd_dynq_i = gbd_dynq_n;
    return gbd_dynq_i < gbd_dynq_n;
}
// from the list's start: the first ones now
// (all: the whole list - the menu's DYN LOAD: AT START, gb_main.c)
void gbd_dynq_start(uint8_t all) {
    gbd_dynq_i = 0;
    for (uint16_t i = 0; (all || i < DYN_Q_FIRST) && gbd_dynq_step(); i++) { }
}
static blk_t __far *translate(uint16_t pc, uint16_t key);
// the block at pc of key translated now, at the start (gb_main.c,
// dyn_load): a block of the second ROM area with its bank mapped for the
// time; not one of the first area under another bank (MBC1's mode), nor
// one whose places in the table are all taken (no flush here). 0: the
// code's room is nearly used up (two segments left to the game), stop.
uint16_t drc_aot_drop;      // (the builder: blocks left out, their region full)
// The builder's blocks closed over their own exits: where a block goes on
// (its 40 instructions or its cost used up, a jump, the way past a call)
// has to be a block too, or the image's interpreter is called there every
// time - the list's starts are another run's cuts (tools/gbdyn's), not
// these blocks'. Each such address in the ROM waits here (internal RAM
// 9DA0h-9DFFh: 24 of address and key) and is translated after its block.
#define AOT_WANT ((uint16_t*) GB_MPEND)    // (gbcswan: the maps' entries waiting, not used while the builder runs)
#define AOT_WANT_MAX 24
static uint8_t aot_want_n, aot_draining;
uint16_t drc_aot_added;     // (blocks added so)
static void aot_want(uint16_t target) {
    if (in_ram || target >= 0x8000 || aot_want_n >= AOT_WANT_MAX) return;
    // (the second area from the first: the bank is not known)
    if (target >= 0x4000 && blk_pc < 0x4000) return;
    AOT_WANT[aot_want_n * 2] = target;
    AOT_WANT[aot_want_n * 2 + 1] = target < 0x4000 ? drc_key0 : drc_keyx;
    aot_want_n++;
}
static uint8_t aot_hint;
static uint8_t aot_rx_lim = 0xC;    // (the builder: the first area's blocks before this segment)
static void aot_region(uint8_t c0);
uint8_t gbd_dyn_pre(uint16_t pc, uint16_t key) {
    if (drc_aot == 2 && pc == 0xFFFF && (key & 0xFF00) == 0xF900) {
        // (where the instructions that follow in the list were seen to
        // read or write: aot_cls)
        drc_aot_cls = key & 0xFF;
        return 1;
    }
    if (drc_aot == 2 && drc_aot_cls && pc != 0xFFFF) {
        if (pc < 0x8000) {
            gbd_lin_open(DYN_QSEG);
            *(volatile uint8_t __far*) MK_FP(0x1000, dyn_hash(pc, key)) = drc_aot_cls;
            gbd_lin_close();
        }
        return 1;
    }
    if (drc_aot == 2 && pc == 0xFFFF && (key & 0xFF00) == 0xFE00) {
        // (tools/gb2wsc.py: the blocks after this go into the region of
        // port C0h's value key & FFh)
        aot_region(key & 0xFF);
        return 1;
    }
    if (drc_aot == 2 && pc == 0xFFFF && (key == 0xFC00 || key == 0xFC01)) {
        // (the list again: the second pass; FC01h: and no exit keeps
        // where it went first, for code that cannot be written)
        aot_pass2 = 1 + (key & 1);
        aot_p1_blocks = drc_blocks;
        drc_aot_drop = 0;
        drc_aot_added = 0;
        if (drc_rx_seg) {
            uint8_t home = drc_lin_hi >> 4;
            drc_reg_c0 = home;
            outportb(0xC0, home);
        }
        drc_rx_seg = 0;
        drc_reg_n = 0;
        aot_rx_lim = 0xC;
        aot_want_n = 0;
        // (scan_block asks about an address only where DRC_HAS has its
        // bit, and where it asks a block near 4000h can end an
        // instruction sooner: the bits as the first pass had them, set
        // again block by block)
        memset(DRC_HAS, 0, HAS_N / 8);
        code_bank(DRC_CODE_SEG);
        return 1;
    }
    if (drc_aot == 2 && pc == 0xFFFF && (key & 0xFF00) == 0xFB00) {
        // (what the tool's run of the game saw, the builder running none:
        // 1 the stack is in the cartridge's RAM, 2 the program goes there
        // through pointers all the time - drc_cartp, set by counting in
        // the plugin. Both are tested where they are used)
        // (gbcswan: 16 the stack in a mapped bank of the work RAM, sp_wmap)
        aot_hint = key & 0x13;
        if (key & 2) drc_cartp = 1;
        // (gbcswan: 4 the work RAM's banks mapped - the plugin maps them
        // after counting SVBK's changes, and translates everything again;
        // an image is built for the way the game was seen to run)
        if ((key & 4) && gb_cgb && !gbc_wmap) gbc_wmap_go();
        // (8 the Color at double speed: the blocks' cycles counted so. In
        // the image what runs at the other speed - a game's first frames,
        // before its switch - is translated as it comes, under keys of
        // its own: gbd_run_frame)
        aot_dbl = (key & 8) != 0;
        return 1;
    }
    if (drc_aot == 2 && pc == 0xFFFF && (key & 0xFF00) == 0xFD00) {
        // (... and the first area's blocks end before segment key & 0Fh:
        // the rest are the regions' own)
        aot_rx_lim = key & 0xF;
        return 1;
    }
    if (drc_aot == 2 && pc >= 0x3FFD && pc < 0x4000) return 1;    // (scan_block: the interpreter's)
    if (drc_aot == 2) {
        // (the builder: to the end of the last segment but one, never a
        // flush; the last is the image's code from the Game Boy's RAM.
        // A block that does not fit is left out and the list goes on: a
        // next region's blocks may come after)
        if (code_seg >= DRC_CODE_SEG + (DRC_CODE_SEGS - 2) * 0x1000u && code_top > CODE_LIMIT) {
            drc_aot_drop++;
            return 1;
        }
        if (!drc_rx_seg && aot_rx_lim < 0xC && code_seg >= (uint16_t) (aot_rx_lim - 1) << 12 && code_top > CODE_LIMIT) {
            drc_aot_drop++;
            return 1;
        }
        if (drc_rx_seg && pc < 0x4000) { drc_aot_drop++; return 1; }    // (the first area's blocks come first)
        if (drc_rx_seg && pc >= 0x4000 && (key & ~KEY_ODD) - 1 < 0x100) AOT_REG[(key & ~KEY_ODD) - 1] = drc_reg_c0;
    } else if (!DREG_ON && code_seg >= DRC_CODE_SEG + (DRC_CODE_SEGS - 2) * 0x1000u) return 0;
    if (pc >= 0x8000 || !key || key >= 0x8000) return 1;
    // (the builder: a block the tool's run saw at the speed the image is
    // not for - a game's menus at the normal speed, its play at the double
    // one, R-Type DX - comes with bit 14 in its key and is translated for
    // that speed, under that key; where it goes on is wanted so too)
    uint16_t ko = drc_kodd;
    if (drc_aot == 2 && (key & KEY_ODD) != ko) kodd_set(key & KEY_ODD);
    else if (drc_aot != 2 && (key & KEY_ODD)) return 1;
    uint16_t old = gb.romx_bank;
    uint8_t moved = 0;
    if (key != (pc < 0x4000 ? drc_key0 : drc_keyx)) {
        if (pc < 0x4000 || (key & ~KEY_ODD) - 1 >= gb.rom_banks) {
            if (drc_kodd != ko) kodd_set(ko);
            return 1;
        }
        gb.romx_bank = (key & ~KEY_ODD) - 1;
        gbf_plat_map();
        moved = 1;
    }
    // (dynamic regions: the block's region in view for the time, and the
    // one that was after - a block may be running in it, gbv_wait. A
    // region with less than two segments left is left to the game, as
    // the one region was: the block is passed over, the list goes on)
    uint8_t dv = dreg.cur, skip = 0;
    uint16_t dl = drc_link, ddl = drc_dlink;
    if (DREG_ON) {
        if (pc >= 0x4000) dreg_bank();
        skip = dreg_room(dreg.cur) < 2 * DREG_ROOM_MIN;
    }
    if (!skip && !find_done(pc, key)) {
        uint16_t h = hash(pc, key);
        uint8_t i;
        for (i = 0; i < PROBES; i++)
            if (!TABLE[PLACE(h, i)].key || (TABLE[PLACE(h, i)].pc == pc && TABLE[PLACE(h, i)].key == key)) break;
        if (i < PROBES) { pre_run = 1; translate(pc, key); pre_run = 0; }
    }
    if (drc_aot == 2 && !aot_draining) {
        // (the blocks this one goes on to, and theirs: the last wanted
        // first, a few thousand at most for one of the list's)
        aot_draining = 1;
        uint16_t guard = 4000;
        while (aot_want_n && guard--) {
            aot_want_n--;
            uint16_t wpc = AOT_WANT[aot_want_n * 2], wkey = AOT_WANT[aot_want_n * 2 + 1];
            if (find_done(wpc, wkey)) continue;
            uint16_t before = drc_blocks;
            gbd_dyn_pre(wpc, wkey);
            if (drc_blocks != before) drc_aot_added++;
        }
        aot_want_n = 0;
        aot_draining = 0;
    }
    if (dreg.cur != dv) {
        dreg_view(dv);
        drc_link = dl;
        drc_dlink = ddl;
    }
    if (moved) {
        gb.romx_bank = old;
        gbf_plat_map();
    }
    if (drc_kodd != ko) kodd_set(ko);
    return 1;
}

// the builder starts a region (its port C0h value): the plugin's code and
// the table as the first area's blocks left it (the plugin's own region,
// which gets its own blocks last) copied there, the region put in view,
// its own segments begun
// a segment of the plugin's own region copied to another region's
static void seg_copy(uint8_t seg, uint8_t c0) {
    for (uint8_t k = 0; k < 32; k++) {
        uint16_t off = (uint16_t) k << 11;
        // (2 KiB at a time through DRC_EBUF: the RAM window shows one bank at a time)
        lin_open_hi(drc_lin_hi, (uint16_t) seg << 12);
        _fmemcpy((void*) DRC_EBUF, MK_FP(0x1000, off), 0x800);
        gbd_lin_close();
        lin_open_hi((uint16_t) c0 << 4, (uint16_t) seg << 12);
        _fmemcpy(MK_FP(0x1000, off), (void*) DRC_EBUF, 0x800);
        gbd_lin_close();
    }
}
// a block of the Game Boy's RAM into the other regions' tables (translate:
// the one in view has it): at the first place of its probes that is
// free, or its own; none, and that region does without it (the
// dispatcher there translates it again)
static void aot_ram_entry(const blk_t *nb, uint16_t h) {
    for (uint8_t r = 0; r < drc_reg_n; r++) {
        uint8_t c0 = drc_reg_list[r];
        if (c0 == drc_reg_c0) continue;
        lin_open_hi((uint16_t) c0 << 4, DRC_TABLE_SEG);
        blk_t __far *t = MK_FP(0x1000, 0);
        for (uint8_t i = 0; i < PROBES; i++) {
            blk_t __far *e = &t[PLACE(h, i)];
            if (!e->key || (e->pc == nb->pc && e->key == nb->key) || (e->key == 0x7FFF && e->pc == 0xFFFF)) {
                *e = *nb;
                break;
            }
        }
        gbd_lin_close();
    }
}
// the builder's end: the code the image translates from the Game Boy's
// RAM goes into the last segment (every region's), not after the blocks
// (patch 497) Where a region's own blocks end, as the builder leaves it
// (gb_drc.h, AOT_RPOS): the image goes on from there with that region's
// banks' code it has not (translate)
static void rpos_put(void) {
    uint8_t *p = AOT_RPOS[drc_reg_c0 & 7];
    *(uint16_t*) p = code_top;
    p[2] = code_seg >> 12;
}
void gbd_aot_built(void) {
    // (the second pass: every block of the first, and no other)
    if (aot_pass2 && drc_blocks - aot_p1_blocks != aot_p1_blocks) drc_aot_moved++;
    aot_ro = aot_pass2 == 2;
    aot_pass2 = 0;      // (the state the image starts from has these: the passes are over)
    if (drc_rx_seg) rpos_put();     // (the plugin's own region, the last)
    code_bank(DRC_CODE_SEG + (DRC_CODE_SEGS - 1) * 0x1000u);
}
// An image's start (gb_main.c): what every region has the same - the
// plugin's code, the first area's blocks, the RAM's segment - is in the
// image in the plugin's own region only, and every other region wants a
// copy: up to eight banks each, most of the seconds an image took to
// start when they were all copied there (patch 455). Now a region gets
// them when it is first put in view (gbd_aot_need: reg_switch,
// gbd_reg_sync) and, before that, a piece at a time while a frame waits
// for its time (gbd_aot_idle, gb_video.c: gbv_wait). drc_lz.ok says which
// regions have them. What is written meanwhile to a segment every region
// has (lin_put_all) goes to those that are whole: the copy brings it to
// the others, and until then their banks may still hold the image's
// sections (lz_job).
// The interrupts stay on: they use the internal RAM and the ports only.
// (drc_lz: a fixed place, gb_drc.h)
// a piece of a PSRAM bank into another: read through the first ROM
// window, which the game's mapping has again after
static void bank_piece(uint8_t src, uint8_t dst, uint16_t off, uint16_t n) {
    // (volatile: read here, before the port is written - the compiler
    // put the read after it)
    volatile uint16_t rom0 = inportw(WS_CART_EXTBANK_ROM0_PORT);
    outportw(WS_CART_EXTBANK_ROM0_PORT, src & drc_lin_mask);
    lin_open_hi(dst & 0xF0, (uint16_t) (dst & 0xF) << 12);
    _fmemcpy(MK_FP(0x1000, off), MK_FP(0x2000, off), n);
    gbd_lin_close();
    outportw(WS_CART_EXTBANK_ROM0_PORT, rom0);
}
// the segments every region has, in the order they are copied
// (patch 500: D000h too, its upper half - the plugin's code may start
// there, gb_map.h GB_CODE_LOW; the lower half is the region's lists)
static uint8_t lz_seg(uint8_t i) {
    uint8_t n = drc_rx_seg - 5;
    return i < n ? 5 + i : i == n ? 0xC : 0xD + (i - n - 1);
}
#define LZ_SEGS (drc_rx_seg - 5 + 4)
/* What region c0 still wants, one bank at a time (patch 459): first the
   image's banks left in the file - its own code if it is above the image,
   and any bank kept in the file where this region's copies are about to
   be written (the tools put the sections of the regions above in the
   room the image has, which is there too: an image's region 1 to 3 is
   the file's own banks) - then what every region has, from the plugin's
   own region. 0: the region is whole. */
static uint8_t lz_job(uint8_t c0, uint8_t *src, uint8_t *dst, uint8_t *late) {
    for (uint8_t k = 0; k < drc_lz.late_n; k++) {
        const uint8_t *e = drc_lz.late[k];
        if (e[1] && (e[1] >> 4 == c0 || e[0] >> 4 == c0)) {
            *src = e[0]; *dst = e[1]; *late = k;
            return 1;
        }
    }
    if (drc_lz.i >= LZ_SEGS) return 0;
    uint8_t sg = lz_seg(drc_lz.i);
    *src = (uint8_t) drc_lin_hi | sg;
    *dst = (uint8_t) (c0 << 4) | sg;
    *late = 0xFF;
    return 1;
}
static void lz_job_done(uint8_t late) {
    if (late != 0xFF) drc_lz.late[late][1] = 0;
    else drc_lz.i++;
    drc_lz.off = lz_seg(drc_lz.i) == (GB_LIST_SEG >> 12) ? GB_CODE_LOW : 0;
}
// the next region with nothing yet: the one the pieces go to
static void lz_next(void) {
    drc_lz.i = 0;
    drc_lz.off = 0;
    for (uint8_t i = 0; i < drc_reg_n; i++)
        if (!LZ_OK(drc_reg_list[i])) { drc_lz.c0 = drc_reg_list[i]; return; }
    drc_lz.left = 0;
}
// late: the image's banks gb_main.c has not copied (aot_copy)
void gbd_aot_replicate(const uint8_t (*late)[2], uint8_t n) {
    memset(&drc_lz, 0, sizeof(drc_lz));
    LZ_OK(drc_lin_hi >> 4) = 1;
    drc_lz.left = drc_reg_n > 1;
    drc_lz.late_n = n;
    memcpy(drc_lz.late, late, (uint16_t) n * 2);
    lz_next();
}
// the region of the bank in view, about to be put in view, is not whole:
// all of it now (the game stops for half a second, once a region)
// gbcswan: the frame's two lists (gb_video.c) are in segment D000h of the
// plugin's own region, where make_list writes them; the line interrupt
// reads them in the region in view. Each other region has a copy in its
// own bank nDh, brought up when the region is put in view after a list
// was made (drc_lz.ok 1: whole, its lists old; 2: the lists too; 3, 5:
// gbd_lists_made), and at
// once in the region in view when a list is made (gbd_lists_made). Read
// through the first ROM window, as bank_piece.
static uint16_t list_len[2];
static void lists_piece(uint8_t c0, uint16_t off) {
    uint16_t n = list_len[off != 0];
    if (!n) n = 0x200;
    volatile uint16_t rom0 = inportw(WS_CART_EXTBANK_ROM0_PORT);
    outportw(WS_CART_EXTBANK_ROM0_PORT, (drc_lin_hi | (GB_LIST_SEG >> 12)) & drc_lin_mask);
    lin_open_hi((uint16_t) c0 << 4, GB_LIST_SEG);
    _fmemcpy(MK_FP(0x1000, off), MK_FP(0x2000, off), n);
    gbd_lin_close();
    outportw(WS_CART_EXTBANK_ROM0_PORT, rom0);
}
// (patch 491) The plugin's own region by another of port C0h's values:
// the list has it as 7, drc_lin_hi as the menu left the port, 3Fh - the
// same banks under the ROM banks' mask. It was taken for another region
// and given its own lists again at every frame, through the two windows.
static uint8_t reg_is_home(uint8_t c0) {
    return !((((uint16_t) c0 << 4) ^ drc_lin_hi) & drc_lin_mask & 0xFFF0);
}
// (patch 491) A frame makes one of the two lists, and both were copied at
// every region's first turn of the frame. drc_lz.ok now says which of the
// two a region's copy lacks: 3 the first, 5 the second, 1 both, 2 neither
// - and only that one is copied. The list's length comes from make_list,
// which has it, not from reading the list through again.
void gbd_lists_made(uint16_t off, uint16_t n) {
    if (!drc_rx_seg || drc_aot != 1) return;
    list_len[off != 0] = n;
    uint8_t one = off ? 5 : 3;
    for (uint8_t i = 0; i < drc_reg_n; i++) {
        uint8_t k = LZ_OK(drc_reg_list[i]);
        if (!reg_is_home(drc_reg_list[i]) && k && k != 1) LZ_OK(drc_reg_list[i]) = k == 2 || k == one ? one : 1;
    }
    if (!reg_is_home(drc_reg_c0) && LZ_OK(drc_reg_c0)) {
        lists_piece(drc_reg_c0, off);
        LZ_OK(drc_reg_c0) = LZ_OK(drc_reg_c0) == one ? 2 : (uint8_t) (8 - one);   // (both lacked: the other still)
    }
}
void gbd_aot_need(void) {
    uint8_t c0 = AOT_REG[gb.romx_bank & 0xFF], src, dst, late;
    if (!c0) return;
    if (LZ_OK(c0)) {
        // (whole: its lists)
        if (LZ_OK(c0) != 2) {
            if (!reg_is_home(c0)) {
                if (LZ_OK(c0) != 5) lists_piece(c0, GB_LIST_A);
                if (LZ_OK(c0) != 3) lists_piece(c0, GB_LIST_B);
            }
            LZ_OK(c0) = 2;
        }
        return;
    }
    if (c0 != drc_lz.c0) {
        // (not the one the pieces were going to: that one from its start
        // again later - a bank half copied is copied whole then)
        drc_lz.c0 = c0;
        drc_lz.i = 0;
        drc_lz.off = 0;
    }
    while (lz_job(c0, &src, &dst, &late)) {
        uint16_t off = drc_lz.off;
        if (off < 0x8000) bank_piece(src, dst, off, 0x8000 - off), off = 0x8000;
        bank_piece(src, dst, off, -off);
        lz_job_done(late);
    }
    LZ_OK(c0) = 1;
    lz_next();
    if (c0 != (uint8_t) (drc_lin_hi >> 4)) {
        lists_piece(c0, GB_LIST_A);
        lists_piece(c0, GB_LIST_B);
    }
    LZ_OK(c0) = 2;
    gbv_resync();
}
// a piece of 1 KiB (13 lines or so): gbv_wait, with the time for it
void gbd_aot_idle(void) {
    uint8_t c0 = drc_lz.c0, src, dst, late;
    if (lz_job(c0, &src, &dst, &late)) {
        bank_piece(src, dst, drc_lz.off, 0x400);
        drc_lz.off += 0x400;
        if (drc_lz.off) return;
        lz_job_done(late);
        if (lz_job(c0, &src, &dst, &late)) return;
    }
    LZ_OK(c0) = 1;
    lz_next();
}
static void aot_region(uint8_t c0) {
    uint16_t home = drc_lin_hi >> 4;
    if (drc_reg_n >= 8) return;     // (drc_reg_list: a fixed place of 8, gb_drc.h)
    if (!drc_rx_seg) {
        // (the first: the segments so far are the first area's, every
        // region's)
        drc_rx_seg = (code_seg >> 12) + (code_top > drc_stubs_size);
        if (aot_rx_lim < 0xC) drc_rx_seg = aot_rx_lim;
        drc_reg_n = 0;
        memset(AOT_REG, 0, 0x100);
    } else rpos_put();      // (the region left: where its blocks end)
    drc_reg_list[drc_reg_n++] = c0;
    LZ_OK(c0) = 1;      // (the builder's regions are whole as they are made)
    if (c0 != home) {
        if (!aot_pass2) seg_copy(4, c0);    // (the second pass: the region's table is the first's)
        seg_copy(GB_LIST_SEG >> 12, c0);   // (patch 500: the plugin's code in its upper half)
        seg_copy(0xE, c0);
        seg_copy(0xF, c0);
    }
    ia16_disable_irq();
    drc_reg_c0 = c0;
    outportb(0xC0, c0);
    ia16_enable_irq();
    // (the small tables: another region's blocks. gbcswan's two are apart,
    // 256 places each - gbswan's one memset of both went over the sprites'
    // tables and the first patterns here)
    memset((uint8_t*) DRC_RC0, 0xFF, 0x800);
    memset((uint8_t*) DRC_RCX, 0xFF, 0x800);
    drc_link = 0;
    drc_dlink = 0;
    // (the routines at the start of every segment of the region's own,
    // used or not: a block in another region's segment there may move to
    // this one inside a routine - reg_switch - and go on in it)
    for (uint8_t sg = drc_rx_seg + 1; sg < 0xC; sg++)
        gbd_lin_put((uint16_t) sg << 12, 0, drc_stubs, drc_stubs_size);
    code_bank((uint16_t) drc_rx_seg << 12);
}

// An image's last code segment - what it translates as the game runs: code
// in the Game Boy's RAM, the ROM's code it has not, the other speed's -
// full: until patch 478 the interpreter from then on (R-Type DX, whose
// menus at the normal speed filled it before its play, which runs code
// from the RAM: 3 frames a second on the console). Now those blocks are
// thrown away and the segment used again: their places in every region's
// table marked "was here" (FFFFh, 7FFFh: not free, so the probes go on
// past them; a new block may take one), the small tables emptied.
// (Every region's, whole or not: the tables are all there from the start
// and aot_ram_entry writes these blocks into each. Patch 478 left out a
// region with no copy yet: made whole after, its table sent the old
// addresses into the segment's new blocks.)
// Nothing outside the segment jumps into it: gbd_run_frame joins no exit
// of the image's own blocks to a block there.
#define RT_SEG (DRC_CODE_SEG + (DRC_CODE_SEGS - 1) * 0x1000u)
#define TOMB(t) ((t)->key == 0x7FFF && (t)->pc == 0xFFFF)
uint16_t drc_rt_flushes;
static void rt_sweep(void) {
    blk_t __far *t = MK_FP(0x1000, 0);
    for (uint16_t i = 0; i < TABLE_N; i++)
        if (t[i].key && t[i].seg == RT_SEG) { t[i].pc = 0xFFFF; t[i].key = 0x7FFF; }
}
static void aot_rt_flush(void) {
    if (!drc_reg_n) {
        gbd_lin_open(DRC_TABLE_SEG);
        rt_sweep();
        gbd_lin_close();
    }
    for (uint8_t r = 0; r < drc_reg_n; r++) {
        lin_open_hi((uint16_t) drc_reg_list[r] << 4, DRC_TABLE_SEG);
        rt_sweep();
        gbd_lin_close();
    }
    memset((uint8_t*) DRC_RC0, 0xFF, 0x800);
    memset((uint8_t*) DRC_RCX, 0xFF, 0x800);
    drc_link = 0;
    drc_dlink = 0;
    code_bank(RT_SEG);
    drc_flushes++;      // (gbd_run_frame: the exit just taken is gone)
    drc_rt_flushes++;
}
/* ---- dynamic regions (the head of this file) ---- */
// one more region: its copy of the plugin's code the first time (the
// lists' segment, whose upper half is code, and the two after), its
// table emptied, the routines at its first segment's start. 0xFF: all
// four have blocks.
static uint8_t dreg_new(void) {
    uint8_t i;
    for (i = 1; i < DREG_MAX && dreg.use[i]; i++) { }
    if (i == DREG_MAX) return 0xFF;
    uint8_t c0 = 3 + i;
    if (!(dreg.made & bit_of[i])) {
        seg_copy(GB_LIST_SEG >> 12, c0);
        seg_copy(0xE, c0);
        seg_copy(0xF, c0);
        dreg.made |= bit_of[i];
    }
    lin_open_hi((uint16_t) c0 << 4, DRC_TABLE_SEG);
    _fmemset(MK_FP(0x1000, 0), 0, 0x8000);
    _fmemset(MK_FP(0x1000, 0x8000), 0, 0x8000);
    gbd_lin_close();
    lin_open_hi((uint16_t) c0 << 4, DRC_CODE_SEG);
    _fmemcpy(MK_FP(0x1000, 0), drc_stubs, drc_stubs_size);
    gbd_lin_close();
    dreg.seg[i] = DRC_CODE_SEG >> 12;
    dreg.top[i] = drc_stubs_size;
    dreg.use[i] = 1;
    dreg.full[i] = 0;
    dreg.want[i] = 0;
    dreg.n++;
    rc_set();
    if (dreg.n <= 3) {
        // (the shares of the small tables are smaller now: every copy
        // of the routines there is, and the tables emptied)
        for (uint8_t r = 0; r < DREG_MAX; r++) {
            if (!dreg.use[r] || r == i) continue;
            uint16_t last = r == dreg.cur ? code_seg : (uint16_t) dreg.seg[r] << 12;
            for (uint16_t sg = DRC_CODE_SEG; sg <= last; sg += 0x1000) rc_patch(r, sg);
        }
        memset((uint8_t*) DRC_RC0, 0xFF, 0x800);
        memset((uint8_t*) DRC_RCX, 0xFF, 0x800);
    }
    rc_patch(i, DRC_CODE_SEG);
    if (!drc_reg_multi) {
        // (the interrupts' routines from now on put the plugin's own
        // region in view for their time, and this one back after)
        drc_home_c0 = drc_reg_c0 = drc_lin_hi >> 4;
        drc_reg_multi = 1;
        gbv_line_set();
    }
    return i;
}
// a region for a block the one in view has no room for: of the others
// with blocks the one with the most room, if that is a segment at
// least; else a new one; else none (0xFF)
static uint8_t dreg_best(void) {
    uint8_t best = 0xFF;
    uint16_t room = 0;
    for (uint8_t i = 0; i < DREG_MAX; i++) {
        if (i == dreg.cur || !dreg.use[i]) continue;
        uint16_t r = dreg_room(i);
        if (r > room) { room = r; best = i; }
    }
    return room >= DREG_ROOM_MIN ? best : dreg_new();
}
// blocks into units of 256 bytes, by what a block has taken so far in
// this run (translate1), between half a unit and one: Pokemon Crystal's
// are 171 bytes from the start, Mario Tennis's 270 in the end but 390
// over its first 64 and 528 over its first 256 - the average is not to
// be believed when it says more than a unit
static uint16_t tr_units, tr_acc;
static uint16_t dreg_units(uint16_t n) {
    if (drc_blocks < 64) return n;
    uint32_t v = (uint32_t) n * tr_units / drc_blocks;
    return v < n / 2 ? n / 2 : v > n ? n : (uint16_t) v;
}
// what a bank will want of its region, in blocks: those the .dyn has of
// it (gbd_dynq_add counted them), DREG_WANT_MIN at least
static uint16_t dreg_want(uint8_t bank) {
    // (volatile: read while the window is open - the compiler, which
    // knows nothing of the ports, read it after gbd_lin_close)
    gbd_lin_open(DYN_LSEG);
    uint16_t n = *(volatile const uint16_t __far*) MK_FP(0x1000, DYN_CNT_OFF + bank * 2);
    gbd_lin_close();
    return n < DREG_WANT_MIN ? DREG_WANT_MIN : n;
}
// the room of region r that is not spoken for: by what it holds, or by
// what its banks are to take if that is more (the plugin's own: and the
// first area's blocks the .dyn has), less what is left spare
static uint16_t dreg_free(uint8_t r) {
    uint16_t room = dreg_room(r), held = room < DREG_CAP ? DREG_CAP - room : 0;
    uint16_t first = dreg_units(dyn_cnt0);
    uint16_t want = dreg_units(dreg.want[r]) + (r ? 0 : first);
    if (want < held) want = held;
    want += DREG_SPARE + (r ? first / 2 : 0);
    return want < DREG_CAP ? DREG_CAP - want : 0;
}
// The dispatcher, before a block of the second ROM area is looked for:
// its bank's region in view. A bank met for the first time is given its
// region: the one in view, if that has room for what the bank will
// want; else the one with the most room not spoken for, a new one when
// none has enough.
static void dreg_bank(void) {
    uint8_t bk = (uint8_t) gb.romx_bank, r = AOT_REG[bk];
    if (!r) {
        uint16_t want = dreg_want(bk), need = dreg_units(want);
        uint8_t to = dreg.cur;
        if (dreg_free(to) < need) {
            uint16_t most = 0;
            for (uint8_t i = 0; i < DREG_MAX; i++) {
                if (!dreg.use[i]) continue;
                uint16_t f = dreg_free(i);
                if (f > most) { most = f; to = i; }
            }
            if (most < need) {
                uint8_t n = dreg_new();
                if (n != 0xFF) to = n;
            }
        }
        AOT_REG[bk] = r = to + 1;
        dreg.want[to] += want;
    }
    if ((uint8_t) (r - 1) != dreg.cur) dreg_view(r - 1);
}
// The region in view has no room for a block: its code's segments are
// full, or the table's places for this one are taken. Another region
// takes the block - and its bank with it, if it is the second area's:
// what the bank has here stays, for the code here that still reaches
// it. This region is emptied instead, alone, when no other has room, or
// when it has sent DREG_FULL_MAX blocks away (code of the first area
// met here then goes through the dispatcher to the other region and
// back every time: better translated again, its banks given regions
// anew as they are met). Returns the block, if the region it went to
// has it already.
static blk_t __far *dreg_full(uint16_t pc, uint16_t key) {
    if (!DREG_ON) { flush(); return 0; }
    uint8_t x = pc >= 0x4000 && pc < 0x8000;
    uint8_t to = ++dreg.full[dreg.cur] > DREG_FULL_MAX ? 0xFF : dreg_best();
    if (to == 0xFF) {
        uint8_t r = dreg.cur + 1;
        for (uint16_t b = 0; b < 0x100; b++)
            if (AOT_REG[b] == r) AOT_REG[b] = 0;
        dreg.full[dreg.cur] = 0;
        dreg.want[dreg.cur] = 0;
        drc_reg_flushes++;
        flush1();
        if (x) {
            AOT_REG[(uint8_t) gb.romx_bank] = r;
            dreg.want[dreg.cur] = dreg_want((uint8_t) gb.romx_bank);
        }
        return 0;
    }
    if (x) {
        AOT_REG[(uint8_t) gb.romx_bank] = to + 1;
        dreg.want[to] += dreg_want((uint8_t) gb.romx_bank);
    }
    dreg_view(to);
    blk_t __far *e = find(pc, key);
    if (e && key >= 0x8000 && !ram_same(e, pc)) e = 0;
    return e;
}

static uint8_t tmpl_forms;      // (the count of forms a block of code in RAM starts with)
__attribute__((noinline)) static blk_t __far *translate1(uint16_t pc, uint16_t key) {
    for (;;) {
        if (code_top > CODE_LIMIT) {
            // (an image: its translation is never thrown away - no room,
            // the interpreter instead)
            if (code_seg >= (drc_aot ? DRC_CODE_SEG + (DRC_CODE_SEGS - 1) * 0x1000u : DREG_LAST)) {
                if (drc_aot == 1) aot_rt_flush();
                else if (drc_aot || pre_run) return 0;
                else {
                    // (dynamic regions: another region, or this one emptied)
                    blk_t __far *e = dreg_full(pc, key);
                    if (e) return e;
                    continue;
                }
            } else code_bank(code_seg + 0x1000);
        }
        uint16_t h = hash(pc, key);
        blk_t __far *b = 0;
        for (uint8_t i = 0; i < PROBES && !b; i++) {
            blk_t __far *t = &TABLE[PLACE(h, i)];
            if (!t->key || (t->pc == pc && t->key == key) || TOMB(t)) b = t;
        }
        if (!b) {
            if (drc_aot || pre_run) return 0;
            b = dreg_full(pc, key);
            if (b) return b;
            continue;
        }
        blk_pc = pc;
        in_ram = key >= 0x8000;
        tr_odd = in_ram ? drc_kodd != 0 : (key & KEY_ODD) != 0;
        sp_cart = (gb.sp >= 0xA000 && gb.sp < 0xC000) || (drc_aot == 2 && (aot_hint & 1));
        // (the builder runs nothing: its stack is nowhere yet - the list's
        // FB10h says where the game was seen to keep it. Link's Awakening
        // DX's image, built for a stack below D000h, went through the
        // routine at every PUSH, POP, CALL and RET: 31 frames a second
        // where the plugin made 52)
        sp_wmap = gbc_wmap && ((gb.sp >= 0xD000 && gb.sp <= 0xE000) || (drc_aot == 2 && (aot_hint & 16)));
        sp_rom = gb.sp < 0x3FFF ? 1 : gb.sp >= 0x4000 && gb.sp < 0x7FFF ? 2 : 0;
        // (not the builder's blocks: its stack is nowhere yet, and the list has no word for this)
        sp_high = gbc_wmap && drc_aot != 2 && gb.sp >= 0xFF82;
        cart_sure = drc_ram_ok == 1 && !drc_cart_unsure;
        es_ram = 0;
        tfill(pc);
        scan_block(pc);
        uint16_t first = code_top;
        code = (uint8_t*) (uint16_t) (DRC_EBUF - first);
        if (in_ram) {
            // the forms of it met since (gbd_run_frame), the bytes
            // translated, then their number, before the code
            uint8_t len = i_pc[n_ins] - pc;
            if ((code_top + RAM_HEAD + len + 1) & 1) E(0x90);   // (the block's code at an even address: see below)
            ram_direct = ram_where(pc, len);
            memset(tmpl_can, 0, 16);
            code_top += RAM_HEAD - 1;
            E(tmpl_forms);
            for (uint8_t i = 0; i < len; i++) E(rb(pc + i));
            E(len);
        }
        // (a jump to an odd address takes the console a cycle more: every
        // block starts at an even one)
        if (!in_ram && (code_top & 1)) E(0x90);
        {
            blk_t nb;
            nb.pc = pc;
            nb.key = key;
            nb.off = code_top;
            nb.seg = code_seg;
            if (aot_pass2 && (!b->key || b->off != nb.off || b->seg != nb.seg)) drc_aot_moved++;
            gbd_lin_put(DRC_TABLE_SEG, FP_OFF(b), &nb, sizeof(nb));
            // (a block of the Game Boy's RAM: in every region's table, at
            // a free place of each - their places are not the same)
            // (and one of the ROM an image translates as it runs: its
            // code is in the last segment, which all have)
            // (patch 497: not one that went after its own region's blocks, translate)
            if ((in_ram || (drc_aot == 1 && code_seg == RT_SEG)) && drc_rx_seg) aot_ram_entry(&nb, h);
        }
        if (pc < 0x8000) HAS_AT(h) |= bit_of[h & 7];
        cold_off = in_ram;
        cold_fail = 0;
        cold_n = 0; cold_used = 0; cold_first = 0;
        translate_block();
        if (cold_fail) {
            // (a slow way ended up too far from its test: the block
            // again, the old way)
            code_top = b->off;
            cold_off = 1;
            cold_fail = 0;
            translate_block();
            drc_cold_fails++;
            if (cold_fail) {
                code_top = b->off;
                drc_slim = 1;
                cold_fail = 0;
                translate_block();
                drc_slim = 0;
            }
        }
        if (in_ram) {
            uint8_t *h = code + b->off - 1;
            h -= *h + RAM_HEAD;
            uint8_t any = 0;
            for (uint8_t i = 0; i < 16; i++) {
                h[i] = tmpl_can[i];
                h[16 + i] = tmpl_req[i];
                any |= tmpl_req[i];
            }
            h[32] = any;
        }
        gbd_lin_put(code_seg, first, (const uint8_t*) DRC_EBUF, code_top - first);
        drc_blocks++;
        // (what a block takes on average: dreg_units)
        tr_acc += code_top - first;
        tr_units += tr_acc >> 8;
        tr_acc &= 0xFF;
        if (!in_ram && !tr_odd) dyn_note(pc, key);
        return b;
    }
}
// (patch 497) An image, a block of the second ROM area it has not: after
// its bank's region's own blocks, where the builder stopped (AOT_RPOS),
// while that region has room - in that region alone, as the builder's,
// and for good. Until now every such block went into the last segment,
// which all the regions have: some 350 blocks, then all of them thrown
// away (aot_rt_flush) and translated again as they came - Mario Tennis,
// whose match wanted more than that of one bank, stopped for a second or
// two every few seconds (Gio, the console). The last segment is still
// where the code from the RAM and the first area's go, and a region's
// when its own segments are full.
// A bank no region has (the tool never met it): one takes it now.
// (where region r's own blocks end; 0: none kept, or its last segment full)
static uint8_t *rpos_room(uint8_t r) {
    uint8_t *q = AOT_RPOS[r & 7];
    return q[2] && (q[2] != (RT_SEG >> 12) - 1 || *(uint16_t*) q <= CODE_LIMIT) ? q : 0;
}
__attribute__((noinline)) static blk_t __far *translate(uint16_t pc, uint16_t key) {
    uint8_t *rp = 0;
    // (dynamic regions, one so far: a bank's first block gives the bank
    // its region - and may be what makes a second one)
    if (!drc_reg_multi && pc >= 0x4000 && key < 0x8000 && DREG_ON && !AOT_REG[(uint8_t) gb.romx_bank]) dreg_bank();
    uint16_t seg0 = code_seg, top0 = code_top;
    if (drc_aot == 1 && drc_rx_seg && pc >= 0x4000 && key < 0x8000) {
        uint8_t bk = (uint8_t) gb.romx_bank, c0 = drc_reg_c0;
        if (!AOT_REG[bk]) {
            // (the plugin's own, the list's last, while it has room: its
            // copy of the frame's lists is the lists themselves, and every
            // other region put in view in a frame has to be given them,
            // gbd_aot_need; then the one in view; none, and the last
            // segment as before, when neither has room)
            uint8_t h = drc_reg_list[drc_reg_n - 1];
            AOT_REG[bk] = rpos_room(h) ? h : rpos_room(c0) ? c0 : 0;
        }
        gbd_reg_sync();
        // (another region in view now: an exit of the one that was, which
        // came here, is not written to - it is the other region's bank
        // that would get it. One of a segment all have is: left alone,
        // it would come to the dispatcher every time it is taken)
        if ((drc_reg_c0 ^ c0) & 7) {
            drc_link = 0;
            if (seg_own(drc_dlink_seg)) drc_dlink = 0;
        }
        if (AOT_REG[bk] && (rp = rpos_room(drc_reg_c0)) != 0) {
            code_seg = (uint16_t) rp[2] << 12;
            code_top = *(uint16_t*) rp;
        }
    }
    blk_t __far *b = translate1(pc, key);
    if (rp) {
        *(uint16_t*) rp = code_top;
        rp[2] = code_seg >> 12;
        code_seg = seg0; code_top = top0;
    }
    return b;
}

/* ---- the dispatcher ---- */

static void to_gbf(void) {
    gb.f = ((drc_ah & 0x40) ? GB_FLAG_Z : 0) | ((drc_ah & 0x10) ? GB_FLAG_H : 0) | ((drc_ah & 1) ? GB_FLAG_C : 0)
        | (drc_n ? GB_FLAG_N : 0);
}
static void from_gbf(void) {
    drc_ah = ((gb.f & GB_FLAG_Z) ? 0x40 : 0) | ((gb.f & GB_FLAG_H) ? 0x10 : 0) | ((gb.f & GB_FLAG_C) ? 1 : 0);
    drc_n = (gb.f & GB_FLAG_N) ? 0x40 : 0;
}

// a flush for a change of mode (not for the room): gb_main.c reads the
// .dyn again then (patch 440)
uint8_t drc_mflush;
void gbd_init(void) {
    for (uint8_t i = 0; i < ST_COUNT; i++) stub_off[i] = drc_stub_offs[i];
    flush();
    drc_flushes = 0;
    drc_ei = drc_interp = 0;
    from_gbf();
    gbd_keys();
}

void gbd_run_frame(void) {
    gb.frame_done = 0;
    // (the Color's work RAM banks: mapped from now on if the last frame
    // changed them often, gbf_hw.c; the blocks took D000h-DFFFh for the
    // rule's place)
    // (not in an image, which is never translated again: it stays as it
    // was built - tools/gb2wsc.py, the list's FB04h)
    if (!drc_aot && gbc_wmap_check()) { flush(); drc_mflush = 1; }
    if (!drc_cartp) {
        // (the program keeps going to the cartridge's RAM through
        // pointers, 3000 times in 32 frames: everything again, with that
        // in the blocks' own code. Donkey Kong Land gets to 3000 in half a
        // minute of play, less than once a frame: not for it - the blocks
        // would be longer for nothing and translating them all again is a
        // third of a second.)
        static uint8_t fr;
        if (drc_cart_req && !drc_aot) {
            drc_cartp = 1;
            flush();
            drc_mflush = 1;
        } else if (!(++fr & 31)) drc_cart_n = 3000;
    }
    while (!gb.frame_done) {
        if (drc_key0_break) {
            // (the first ROM area has another bank: gbf_plat_map. In an
            // image nothing is thrown away: the table's keys say which
            // bank a block is of)
            // (2 alone: the Color's speed switched. With the blocks'
            // speed fixed nothing is thrown away either)
            uint8_t why = drc_key0_break;
            drc_key0_break = 0;
            if (!drc_aot && ((why & 1) || !drc_spd_fixed)) {
                flush();
                drc_mflush = 1;
            }
        }
        if (drc_cart_break && drc_aot) drc_cart_break = 0;
        if (drc_cart_break) {
            // (the cartridge's RAM is no longer what the blocks took it for)
            drc_cart_break = 0;
            drc_cart_unsure = 1;
            drc_cart_assumed = 0;
            drc_cart_breaks++;
            flush();
            drc_mflush = 1;
        }
        // (the event that ends the frame may have been done by the routine
        // that leaves a block, gb_drc_asm.s, s_exit: it comes back here
        // with the frame done and time left)
        while (gbf_cyc > 0 && !gb.frame_done) {
            // (a write has changed what the blocks were translated for -
            // gbd_write, or the interpreter's own: forgotten above before
            // another is looked for. Patch 563: they were run on to the
            // next event, the cartridge's RAM read by them after it was
            // put off)
            if (drc_key0_break | drc_cart_break) break;
            if (drc_ei) {
                drc_ei = 0;
                gb.ime = 1;
            }
            uint8_t pend = gb_ie & gb_io[GB_IF] & 0x1F;
            if (gb.halted) {
                if (!pend) {
                    gbf_cyc = 0;        // nothing to do until the next event
                    break;
                }
                gb.halted = 0;
                gbf_cyc--;
            }
            if (gb.ime && pend) {
                // (the stack in the work RAM or the high RAM, as it always
                // is: the address pushed where it goes, not through the
                // interpreter's two writes by gbf_write; five cycles)
                uint16_t sp = gb.sp;
                if ((sp >= 0xC002 && sp <= gbc_wtop) || sp >= 0xFF82) {
                    *(uint16_t*) (sp - GB_OFS - 2) = gb.pc;
                    gb.sp = sp - 2;
                    gb.ime = 0;
                    uint8_t n = 0;
                    while (!(pend >> n & 1)) n++;
                    gb_io[GB_IF] &= ~(1 << n);
                    gb.pc = 0x40 + n * 8;
                    gbf_cyc -= 5;
                } else {
                    gb_cpu_interrupt();
                }
                drc_link = 0; drc_dlink = 0;
                continue;
            }
            // (SP_AWAY: the stack out of the RAM, sp_away_check - patch 564)
            if (drc_interp || gb.stopped || gb.locked || SP_AWAY(gb.sp)) {
                drc_interp = 0;
                drc_link = 0; drc_dlink = 0;
                to_gbf();
                // (HALT's bug is the interpreter's to end, as below: the
                // next instruction is its too. Patch 563: a block had it,
                // gb.halt_bug stayed set, and the next HALT done here with
                // the interrupts off and one asked for never got past
                // itself)
                do {
                    gb_step();
                } while ((gb.ei_delay || gb.halt_bug) && !gb.halted && !gb.stopped && !gb.locked);
                from_gbf();
                continue;
            }
            uint16_t pc = gb.pc;
            // (an image, or the plugin with a list that says the game's
            // speed, at the speed the blocks are not for - Wario Land 3's
            // first seven frames, before its switch to the double speed:
            // the ROM's code translated as it comes under keys of its
            // own, kodd_set)
            if (drc_aot == 1 || drc_spd_fixed) {
                uint16_t v = gb_dbl != aot_dbl ? KEY_ODD : 0;
                if (v != drc_kodd) {
                    kodd_set(v);
                    drc_link = 0; drc_dlink = 0;
                }
            }
            // (code in the RAM at that speed: its first form under BFFFh,
            // the others under their bytes' hash turned over - not found
            // by the routine, gb_drc_asm.s, s_lookup_ram)
            uint16_t kram = KEY_RAM ^ drc_kodd;
            uint16_t key = pc < 0x4000 ? (gb.rom0_bank + 1) | drc_kodd : pc < 0x8000 ? (gb.romx_bank + 1) | drc_kodd : kram;
            // (dynamic regions, more than one: the second area's code is
            // in its bank's)
            if (drc_reg_multi && pc >= 0x4000 && pc < 0x8000) dreg_bank();
            blk_t __far *b = find(pc, key);
            if (b && key == kram && !ram_same(b, pc)) {
                // Code in RAM that is no longer the bytes translated. A
                // program that keeps changing a routine there (an operand,
                // a jump's target: Donkey Kong Land, R-Type II, Race
                // Drivin') had it translated again every time, thousands
                // of blocks, the table and the code's room filled and
                // forgotten. So each form of it is kept: besides the first
                // (key FFFFh), under a key made of its first bytes, as
                // many as the first form has (12 at most).
                const uint8_t __far *c = MK_FP(b->seg, b->off - 1);
                // The first form counts the others met (the byte before
                // its copy of the bytes): after RAM_FORMS the code there
                // is taken for one made anew every time (Donkey Kong
                // Land's LD HL, nn / CALL and LD SP, nn / JP in RAM, their
                // operands written before every use: seven blocks a frame
                // translated, never used twice) and is run by the
                // interpreter from then on, as far as the first form
                // went, to a jump taken or to an interrupt due.
                uint8_t __far *cnt = MK_FP(FP_SEG(c), FP_OFF(c) - *c - 1);
                // First: are the bytes that changed all operands that can
                // be read as the code runs (ram_same's header)? Then the
                // block is translated once more, to read them so, and
                // that is the end of it: Race Drivin's line filler writes
                // the n of an LD D, n and the e of a JR into itself for
                // every line it draws, Donkey Kong Land the nn of its LD
                // HL, nn / CALL.
                uint8_t wh = ram_where(pc, *c);
                if (wh) {
                    const uint8_t __far *was = cnt + 1;
                    // (patch 509: in a mapped bank of the work RAM too)
                    const uint8_t __far *now = wh == 2 ? (const uint8_t __far*) MK_FP(gbc_wseg, pc) : (const uint8_t __far*) MK_FP(0x0000, pc - GB_OFS);
                    uint8_t n = *c > 128 ? 128 : *c, ok = *c <= 128;
                    memset(tmpl_req, 0, 16);
                    for (uint8_t i = 0; i < n; i++)
                        if (was[i] != now[i]) tmpl_req[i >> 3] |= 1 << (i & 7);
                    for (uint8_t i = 0; i < 16; i++) {
                        if (tmpl_req[i] & ~was[(int16_t) i - RAM_HEAD]) ok = 0;
                        tmpl_req[i] |= was[(int16_t) i - RAM_HEAD + 16];
                    }
                    if (ok) {
                        uint16_t flushes = drc_flushes;
                        tmpl_forms = *cnt;
                        gb_phase = GB_PHASE_TRANS;
                        b = translate(pc, kram);
                        gb_phase = GB_PHASE_DISP;
                        tmpl_forms = 0;
                        memset(tmpl_req, 0, 16);
                        if (drc_flushes != flushes) drc_link = 0;
                        if (!b) goto aot_interp;
                        goto run;
                    }
                    memset(tmpl_req, 0, 16);
                }
                if (*cnt >= RAM_FORMS) {
                    uint16_t end = pc + *c;
                    drc_link = 0; drc_dlink = 0;
                    to_gbf();
                    do {
                        gb_step();
                    } while (gbf_cyc > 0 && gb.pc > pc && gb.pc < end && !gb.halted && !gb.stopped
                             && !(gb.ime && (gb_ie & gb_io[GB_IF] & 0x1F)));
                    from_gbf();
                    continue;
                }
                uint8_t len = *c;
                if (len > 12) len = 12;
                uint16_t h = 0;
                if ((pc >= 0xC000 && pc <= gbc_wtop - len) || (pc >= 0xFF80 && pc <= 0xFFFF - len)) {
                    const uint8_t *m = (const uint8_t*) (pc - GB_OFS);
                    for (uint8_t i = 0; i < len; i++) h = (h << 3 | h >> 13) ^ m[i];
                } else {
                    for (uint8_t i = 0; i < len; i++) h = (h << 3 | h >> 13) ^ gbf_read(pc + i);
                }
                if (drc_kodd) h = ~h;
                key = 0x8000 | (h & 0x7FFE);
                b = find(pc, key);
                if (b && !ram_same(b, pc)) b = 0;
                if (!b) {
                    uint8_t more = *cnt + 1;
                    gbd_lin_put(FP_SEG(cnt), FP_OFF(cnt), &more, 1);
                }
            }
            if (0) {
                // (an image: what was not translated before in the ROM is
                // the interpreter's, an instruction at a time; code in
                // the RAM is translated, in the code's last segment, as
                // long as there is room)
                // (gbcswan's image of one region, which holds some 2,300
                // blocks of a game that may have 8,000: the ROM's code
                // not in it is translated there too while there is room -
                // Super Mario Bros. Deluxe's levels, not in a list made
                // at its title, were 212,000 instructions the
                // interpreter's in 900 frames, 5 frames a second. With
                // regions it goes into every region's table, as the
                // RAM's: translate. The interpreter when there is no
                // room left)
            aot_interp:
                drc_aot_miss++;
                drc_link = 0; drc_dlink = 0;
                to_gbf();
                // (EI's delay and HALT's bug are the interpreter's to end:
                // the next instruction is its too)
                do {
                    gb_step();
                } while ((gb.ei_delay || gb.halt_bug) && !gb.halted && !gb.stopped && !gb.locked);
                from_gbf();
                continue;
            }
            if (!b) {
                uint16_t flushes = drc_flushes;
                gb_phase = GB_PHASE_TRANS;
                b = translate(pc, key);
                gb_phase = GB_PHASE_DISP;
                if (drc_flushes != flushes) drc_link = 0;
                if (!b) goto aot_interp;
            }
        run:
            if (pc < 0x8000) {
                // into the small table by address (gb_drc_asm.s,
                // s_exit_dyn_f, which fills it only from a block at its
                // first place in the big one: a return to any other came
                // through here every time)
                // (dynamic regions: in the region in view's share)
                uint16_t *rc = (uint16_t*) ((pc < 0x4000 ? DRC_RC0 : DRC_RCX) + ((pc << 3) & rc_mask) + rc_off);
                rc[0] = pc;
                rc[1] = key;
                rc[2] = b->off;
                rc[3] = b->seg;
            }
            // (an image: no exit outside the last segment joined to a
            // block in it - aot_rt_flush throws those away)
            // (patch 491: an exit to an address found as the program runs
            // that went there the first time was left as it was, and came
            // to the dispatcher every time it was taken. It is now sent
            // on by the tables, as the plugin's is when it first goes to
            // code in the RAM - only the jump into the segment is not
            // written: rt_in)
            uint8_t rt_in = 0;
            if (drc_aot == 1 && b->seg == RT_SEG) {
                if (drc_dlink && drc_dlink_seg != RT_SEG) rt_in = 1;
                if (drc_link && drc_link_seg != RT_SEG) drc_link = 0;
            }
            if (drc_dlink) {
                // an exit to an address found as the program runs, taken
                // for the first time (exit_dyn): where it went, into it.
                // R is the address after its call of s_dyn_first.
                uint16_t r = drc_dlink, sg = drc_dlink_seg;
                uint8_t jmp[5];
                uint8_t jlen = 5;
                uint16_t joff = drc_dlink_l == 2 ? (uint16_t) (r - 11)
                              : (drc_dlink_l == 1 && pc < 0x4000) ? (uint16_t) (r - 16)
                              : (uint16_t) (r - 8);
                if (pc < 0x8000 && !rt_in) {
                    if (b->seg == sg) {
                        int16_t rel8 = (int16_t) (b->off - (joff + 2));
                        if (rel8 >= -128 && rel8 <= 127) {
                            jmp[0] = 0xEB; jmp[1] = (uint8_t) rel8;
                            jlen = 2;
                        } else {
                            uint16_t rel16 = b->off - (joff + 3);
                            jmp[0] = 0xE9; jmp[1] = rel16 & 0xFF; jmp[2] = rel16 >> 8;
                            jlen = 3;
                        }
                    } else {
                        jmp[0] = 0xEA;
                        jmp[1] = b->off & 0xFF; jmp[2] = b->off >> 8;
                        jmp[3] = b->seg & 0xFF; jmp[4] = b->seg >> 8;
                    }
                }
                uint8_t j[3];
                uint16_t rel = stub_off[ST_LOOKUP / 3] - r;
                j[0] = 0xE9; j[1] = rel & 0xFF; j[2] = rel >> 8;
                // (gbd_lin_put: into every region when the block is in
                // a segment they all have)
                if (pc < 0x8000 && !rt_in) {
                    gbd_lin_put(sg, joff, jmp, jlen);
                    if (drc_dlink_l == 2) {
                        gbd_lin_put(sg, r - 15, &key, 2);
                    } else if (drc_dlink_l == 1) {
                        if (pc >= 0x4000)
                            gbd_lin_put(sg, r - 12, &key, 2);
                        gbd_lin_put(sg, r - 20, &pc, 2);
                    } else {
                        gbd_lin_put(sg, r - 12, &pc, 2);
                    }
                }
                // (from now on the other addresses go by the tables)
                gbd_lin_put(sg, r - 3, j, 3);
                drc_dlink = 0;
            }
            if (drc_link) {
                // the exit just taken, joined to this block
                uint8_t site[5];
                int16_t near8 = (int16_t) (b->off - drc_link);
                if (drc_link_seg == b->seg && near8 >= -128 && near8 <= 127) {
                    // (near enough for a conditional jump to reach: "jle
                    // slow; jmp near there" becomes "jg there; jmp short
                    // slow", four cycles for six on the console, three for
                    // five as Mednafen counts: the loops, mostly)
                    site[0] = 0x7F;
                    site[1] = (uint8_t) near8;
                    site[2] = 0xEB;
                    site[3] = 0x03;
                    gbd_lin_put(drc_link_seg, drc_link - 2, site, 4);
                } else if (drc_link_seg == b->seg) {
                    uint16_t rel = b->off - (drc_link + 3);
                    site[1] = rel & 0xFF;
                    site[2] = rel >> 8;
                    gbd_lin_put(drc_link_seg, drc_link + 1, site + 1, 2);
                } else {
                    site[1] = b->off & 0xFF;
                    site[2] = b->off >> 8;
                    site[3] = b->seg & 0xFF;
                    site[4] = b->seg >> 8;
                    site[0] = 0xEA;
                    gbd_lin_put(drc_link_seg, drc_link, site, 5);
                }
                drc_link = 0;
            }
            gbd_reg_sync();
            gb_phase = GB_PHASE_RUN;
            gbd_enter(b->off, b->seg);
            gb_phase = GB_PHASE_DISP;
        }
        drc_dlink = 0;
        if (!gb.frame_done && gbf_cyc <= 0) gbf_host_event();
    }
}
