/**
 * gbswan - the plugin's machine: what is around the CPU, by events.
 *
 * Time is counted in machine cycles (4 clock ticks) from the start of the
 * LCD's frame: a frame is 17556 of them, a line 114. The CPU takes cycles
 * off gbf_cyc; when that reaches zero an event is due (the vertical blank,
 * the frame's end, a line or a mode the STAT interrupt is asked at, the
 * timer's overflow, the end of a serial transfer). LY, STAT, DIV and TIMA
 * are worked out from the time when they are read.
 *
 * Next to the reference (gb_bus.c, gb_ppu.c): the same registers and
 * rules, to the cycle at the events but not inside an instruction (a
 * register is read or written as if at the instruction's last cycle... or
 * a cycle or two before); the OAM DMA is done at once; the video memory
 * and the OAM are never refused; the timer's faults on writes to DIV and
 * TAC are not there.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <string.h>
#include "gb.h"
#include "gbv.h"
#ifdef GGSWAN_GBC
#include <wonderful.h>
#include "gb_drc.h"
void gbc_io_write(uint8_t r, uint8_t v);
extern uint8_t gbv_mp_n;
void gbv_mp_flush(void);     // (gb_video.c)
#endif

#define LINE_MC 114
#define FRAME_MC 17556
#define VBL_MC (144 * LINE_MC + 1)

#ifdef GB_WS
gb_t gb;
#endif
uint8_t gb_dbl, gbc_vbk, gbc_svbk = 1, gbc_pal_dirty;
uint8_t gbc_bcp[64], gbc_ocp[64];
int16_t gbf_cyc;
uint16_t gbf_ev_pos;            // the frame's cycle the next event is at
#define ev_pos gbf_ev_pos
// (not static: gb_asm.s has schedule() in assembly, gb_drc_asm.s writes LYC)
uint16_t gbf_div_off;           // DIV's 16 bits / 4 = div_off + the frame's cycle
#define div_off gbf_div_off
uint16_t gbf_tim_last;          // (DIV / 4) the timer was brought up to
#define tim_last gbf_tim_last
static uint16_t ser_end;        // (DIV / 4) the serial transfer ends at
uint8_t gbf_ser_on;
#define ser_on gbf_ser_on
uint8_t gbf_vbl_done;           // this frame's vertical blank was begun
#define vbl_done gbf_vbl_done
#ifdef GB_WS
// (gb_asm.s, sched_any: the event at gbf_m0_pos, if that is the one set,
// is mode 0's interrupt at a line's end and nothing else; cleared here
// wherever what it rests on changes and sched_any is not come to)
uint8_t gbf_m0_ev;
uint8_t gbf_stat_off;       // (patch 582) the last schedule left STAT's events out (STAT_MASKED below; gb_asm.s sets it too)
uint16_t gbf_m0_pos, gbf_m0_lim;
#define M0_EV_OFF() (gbf_m0_ev = 0)
#else
#define M0_EV_OFF()
#endif

#define POS() ((uint16_t) (ev_pos - gbf_cyc))
#define DIV_MC() ((uint16_t) (div_off + POS()))

/* ---- the LCD's place in the frame ---- */

uint8_t gbf_line(void) {
    return POS() / LINE_MC;
}
uint8_t gbf_draw_line(void) {
    // (a line is drawn from its 21st cycle: what changes later is for the next)
    if (!gb.lcd_on) return 0;
    uint16_t pos = POS();
    uint8_t line = pos / LINE_MC;
    if (line >= 144) return 0;      // (the vertical blank: the next frame's first)
    return pos % LINE_MC < 21 ? line : line + 1;
}

static uint8_t ppu_mode(uint8_t line, uint8_t d) {
    if (line >= 144) return line == 144 && d == 0 ? 0 : 1;
    if (d < 1) return 0;
    if (d < 21) return 2;
    if (d < 64) return 3;
    return 0;
}
static uint8_t lyc_match(uint8_t line, uint8_t d) {
    uint8_t cmp;
    if (line == 153) cmp = d == 0 ? 0xFF : d == 1 ? 153 : d == 2 ? 0xFF : 0;
    else cmp = d == 0 && line != 0 ? 0xFF : line;
    return cmp == gb_io[GB_LYC];
}

// the STAT interrupt's signal at a cycle of the frame (the LCD on)
static uint8_t stat_sig(uint16_t pos) {
    uint8_t stat = gb_io[GB_STAT];
    uint8_t line = pos / LINE_MC, d = pos - (uint16_t) line * LINE_MC;
    // (LYC's alone, as a program that counts lines by it has it: X's
    // title asks this four times a line)
    if (!(stat & 0x38)) return (stat & 0x40) && lyc_match(line, d);
    uint8_t mode = ppu_mode(line, d);
    // (mode 2's is asked at the line's first cycle, and at the vertical
    // blank's; mode 0's a cycle before the mode shows)
    uint8_t m2 = mode == 2 || (line < 144 && d == 0) || (line == 144 && d == 1);
    uint8_t m0 = mode == 0 || (line < 144 && d == 63);
    return ((stat & 0x40) && lyc_match(line, d)) || ((stat & 0x08) && m0)
        || ((stat & 0x10) && mode == 1) || ((stat & 0x20) && m2);
}
static uint8_t stat_now(void) {
    if (!gb.lcd_on) return (gb_io[GB_STAT] & 0x40) && gb.lyc_match;
    return stat_sig(POS());
}
// the signal was `before`; an interrupt if it is up now
static void stat_rise(uint8_t before) {
    if (!before && stat_now()) gb_io[GB_IF] |= GB_INT_STAT;
}

/* ---- the timer and the serial port ---- */

static const uint8_t GB_FAR tim_shift[4] = { 8, 2, 4, 6 };     // TAC's rates, in cycles: 256, 4, 16, 64

// TIMA brought up to now
static void timer_sync(void) {
    uint16_t now = DIV_MC();
    if (gb_io[GB_TAC] & 4) {
        uint8_t sh = tim_shift[gb_io[GB_TAC] & 3];
        uint16_t n = ((now >> sh) - (tim_last >> sh)) & (0xFFFF >> sh);
        if (n) {
            uint16_t t = gb_io[GB_TIMA] + n;
            while (t > 0xFF) {
                t = t - 0x100 + gb_io[GB_TMA];
                gb_io[GB_IF] |= GB_INT_TIMER;
            }
            gb_io[GB_TIMA] = t;
        }
    }
    tim_last = now;
}

static void serial_sync(void) {
    if (ser_on && (int16_t) (DIV_MC() - ser_end) >= 0) {
        ser_on = 0;
        gb_io[GB_SB] = 0xFF;
        gb_io[GB_SC] &= 0x7F;
        gb_io[GB_IF] |= GB_INT_SERIAL;
    }
}

/* ---- events ---- */

uint16_t gbf_stat_done;         // the frame's cycle up to which the STAT interrupt's signal has been looked at
#define stat_done gbf_stat_done

#ifdef GB_WS
// (gb_asm.s: all of schedule() below but the serial port's part; 0, and
// nothing done, while a transfer is on)
uint8_t gbf_sched_asm(void);
#endif

// (patch 582) STAT's interrupt asked for already (IF's bit 1) and not
// enabled (IE's): whatever its signal does cannot be seen - the bit is
// set as it is - until IF or IE is written. No event is made for it then
// (schedule, and gb_asm.s's; gbf_stat_off says so), and the write that
// ends it brings them back (stat_wake). Crystalis has mode 0's interrupt
// chosen in STAT and not in IE: an event at every line, 141 a frame, each
// a way out of the translated code and back to set a bit that was set,
// and its copies and its wait for the vertical blank cut at every line.
#define STAT_MASKED() ((gb_io[GB_IF] & GB_INT_STAT) && !(gb_ie & GB_INT_STAT))

// the next event after now
static void schedule(void) {
#ifdef GB_WS
    if (gbf_sched_asm()) return;
#endif
    M0_EV_OFF();
    uint16_t pos = POS();
    uint16_t next = FRAME_MC;
    if (gb.lcd_on) {
        if (!vbl_done) next = VBL_MC;
        // the cycles the STAT interrupt's signal can rise at, by what is
        // enabled: where the drawing ends (mode 0), a line's start (mode
        // 2, and mode 0 after the vertical blank), the vertical blank's
        // second cycle (modes 1 and 2), LYC's line
        uint8_t stat = gb_io[GB_STAT];
        if ((stat & 0x78) && STAT_MASKED()) {
            gbf_stat_off = 1;
        } else if (stat & 0x78) {
            // (from the last cycle the signal was looked at, not from now:
            // the recompiled code runs a block to its end, past an event's
            // cycle, and a rise between that cycle and now would not be
            // found: an event set for the past is done at once. Super
            // Mario Land's LYC interrupt was lost that way on the frames
            // its timer's interrupt came a few cycles before it.)
            uint16_t from = stat_done < pos ? stat_done : pos;
            uint8_t line = 0, d = 0;
            uint16_t start = 0, t;
            if (stat & 0x28) {
                line = from / LINE_MC;
                start = (uint16_t) line * LINE_MC;
                d = from - start;
            }
            if (stat & 0x08) {
                t = line < 144 ? (d < 63 ? start + 63 : line < 143 ? start + LINE_MC + 63 : FRAME_MC) : FRAME_MC;
                if (t < next) next = t;
            }
            if (stat & 0x20) {
                t = line < 143 ? start + LINE_MC : line < 144 ? VBL_MC : (from < VBL_MC ? VBL_MC : FRAME_MC);
                if (t < next) next = t;
            }
            if ((stat & 0x30) && from < VBL_MC && VBL_MC < next) next = VBL_MC;
            if (stat & 0x40) {
                uint8_t lyc = gb_io[GB_LYC];
                if (lyc < 154) {
                    t = lyc ? (uint16_t) lyc * LINE_MC + 1 : 153 * LINE_MC + 3;
                    if (t > from && t < next) next = t;
                }
            }
            if (next <= from) next = from + 1;
        }
    }
    if (next <= pos) {
        // (already passed: now)
        ev_pos = next;
        gbf_cyc = (int16_t) (next - pos);
        return;
    }
    uint16_t left = next - pos;
    if (gb_io[GB_TAC] & 4) {
        uint8_t sh = tim_shift[gb_io[GB_TAC] & 3];
        uint16_t period = 1 << sh;
        uint16_t now = div_off + pos;
        uint16_t first = period - (now & (period - 1));
        // TIMA as it was at tim_last (brought up only when read, written or
        // due): the steps since then counted too - after a write of STAT or
        // LYC, or the LCD turned off, the overflow came that many steps late
        uint16_t d = ((now >> sh) - (tim_last >> sh)) & (0xFFFF >> sh);
        uint16_t r = 0xFF - gb_io[GB_TIMA];         // (the steps after the first to the overflow, then)
        if (d > r) left = 1;                        // (passed: now)
        else {
            uint16_t more = (r - d) << sh;          // (the edges after the first)
            if (more < left && first + more < left) left = first + more;
        }
    }
    if (ser_on) {
        uint16_t t = ser_end - (div_off + pos);
        if ((int16_t) t <= 0) t = 1;
        if (t < left) left = t;
    }
    if (left == 0) left = 1;
    ev_pos = pos + left;
    gbf_cyc = left;
}

// the hardware brought up to now, and the next event
static void sync(void) {
    timer_sync();
    serial_sync();
    schedule();
}

// (patch 582) IF or IE written with STAT's events left out, and its
// request no longer pending and masked: they are wanted again, from now -
// what the signal did until now went to a request already there
static void stat_wake(void) {
    gbf_stat_off = 0;
    stat_done = POS();
    schedule();
}

#ifdef GB_WS
// (gb_asm.s: event() below when it is the timer's, LYC's or mode 0's
// interrupt; 0, and nothing done, when it is anything more: the vertical
// blank, the frame's end, mode 2's interrupt asked for, or mode 1's
// without mode 0's, a serial transfer)
uint8_t gbf_event_asm(void);
#endif

static void event(void) {
#ifdef GB_WS
    if (gbf_event_asm()) return;
#endif
    timer_sync();
    serial_sync();
    uint16_t pos = POS();
    // the STAT interrupt: did its signal rise at the cycle this event was
    // set for? (the CPU may be a cycle or two past it)
    if (gb.lcd_on && (gb_io[GB_STAT] & 0x78) && ev_pos && ev_pos < FRAME_MC) {
        uint8_t stat = gb_io[GB_STAT];
        if (!(stat & 0x38)) {
            // (LYC's alone: its signal rises at one cycle of the frame,
            // the one schedule sets the event for)
            uint8_t lyc = gb_io[GB_LYC];
            if (lyc < 154 && ev_pos == (lyc ? (uint16_t) lyc * LINE_MC + 1 : 153 * LINE_MC + 3)) gb_io[GB_IF] |= GB_INT_STAT;
        } else if (stat_sig(ev_pos) && !stat_sig(ev_pos - 1)) {
            gb_io[GB_IF] |= GB_INT_STAT;
        }
    }
    if (gb.lcd_on && !vbl_done && pos >= VBL_MC) {
        vbl_done = 1;
        gb_io[GB_IF] |= GB_INT_VBLANK;
        gbv_frame();
        gb.frame_done = 1;
        gb.frames++;
        gb_rtc_frame();
    }
    if (pos >= FRAME_MC) {
        ev_pos -= FRAME_MC;
        div_off += FRAME_MC;
        vbl_done = 0;
#ifdef GBV_PATTERNS_LATE
        gbv_line0();
#endif
#ifdef GGSWAN_GBC
        if (gbv_mp_n) gbv_mp_flush();       // (the maps' entries a DMA wrote: gb_video.c)
#endif
        // (line 0's first cycle: mode 0 after the vertical blank's mode 1)
        if (gb.lcd_on && (gb_io[GB_STAT] & 0x28) && !(gb_io[GB_STAT] & 0x10)) gb_io[GB_IF] |= GB_INT_STAT;
        if (!gb.lcd_on) {
            gbv_frame();
            gb.frame_done = 1;
            gb.frames++;
            gb_rtc_frame();
        }
    }
    stat_done = ev_pos;
    schedule();
}

// (for what steps the CPU itself: the PC's tools, the recompiler)
void gbf_host_event(void) {
    if (gbf_cyc > 0) gbf_cyc = 0;
    event();
}

void gbf_run_frame(void) {
    gb.frame_done = 0;
    while (!gb.frame_done) {
        while (gbf_cyc > 0) {
            if (gb.halted && !(gb_ie & gb_io[GB_IF] & 0x1F)) {
                gbf_cyc = 0;        // nothing to do until the next event
                break;
            }
            gb_step();
        }
        event();
    }
}

/* ---- the keys ---- */

// (gb_io[GB_P1] is kept as it reads: the selection written and the keys)
static void p1_set(uint8_t sel) {
    uint8_t before = gb_io[GB_P1], low = 15;
    sel &= 0x30;
    if (!(sel & 0x10)) low &= ~(gb.keys & 15);
    if (!(sel & 0x20)) low &= ~(gb.keys >> 4);
    gb_io[GB_P1] = 0xC0 | sel | low;
    if (before & ~gb_io[GB_P1] & 15) gb_io[GB_IF] |= GB_INT_JOYPAD;
}
void gb_set_keys(uint8_t keys) {
    gb.keys = keys;
    p1_set(gb_io[GB_P1]);
}

/* ---- memory ---- */

static const uint8_t GB_FAR snd_mask[0x20] = {
    0x80, 0x3F, 0x00, 0xFF, 0xBF, 0xFF, 0x3F, 0x00, 0xFF, 0xBF, 0x7F, 0xFF, 0x9F, 0xFF, 0xBF, 0xFF,
    0xFF, 0x00, 0x00, 0xBF, 0x00, 0x00, 0x70, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };

uint8_t gbf_io_read(uint8_t r) {
    switch (r) {
    case GB_P1: return gb_io[GB_P1];
    case GB_SB: return gb_io[GB_SB];
    case GB_SC: serial_sync(); return gb_io[GB_SC] | 0x7E;
    case GB_DIV: return DIV_MC() >> 6;
    case GB_TIMA: timer_sync(); return gb_io[r];
    case GB_TMA: return gb_io[r];
    case GB_TAC: return gb_io[r] | 0xF8;
    case GB_IF: return gb_io[r] | 0xE0;
    case GB_STAT: {
        if (!gb.lcd_on) return 0x80 | (gb_io[r] & 0x78) | (gb.lyc_match ? 4 : 0);
        uint16_t pos = POS();
        uint8_t line = pos / LINE_MC, d = pos % LINE_MC;
        return 0x80 | (gb_io[r] & 0x78) | (lyc_match(line, d) ? 4 : 0) | ppu_mode(line, d);
    }
    case GB_LY: {
        if (!gb.lcd_on) return 0;
        uint16_t pos = POS();
        return pos >= 153 * LINE_MC + 1 ? 0 : pos / LINE_MC;
    }
#ifdef GGSWAN_GBC
    case GB_KEY1: return gb_cgb ? 0x7E | gb_dbl << 7 | (gb_key1 & 1) : 0xFF;
    case GB_VBK: return gb_cgb ? 0xFE | gbc_vbk : 0xFF;
    case GB_HDMA5: return 0xFF;         // (every DMA is done at once: gbc_dma)
    case GB_BCPS: return gb_cgb ? gb_io[r] | 0x40 : 0xFF;
    case GB_BCPD: return gb_cgb ? gbc_bcp[gb_io[GB_BCPS] & 63] : 0xFF;
    case GB_OCPS: return gb_cgb ? gb_io[r] | 0x40 : 0xFF;
    case GB_OCPD: return gb_cgb ? gbc_ocp[gb_io[GB_OCPS] & 63] : 0xFF;
    case GB_SVBK: return gb_cgb ? 0xF8 | gbc_svbk : 0xFF;
#endif
    default:
        if (r >= 0x10 && r < 0x30) return gb_io[r] | snd_mask[r - 0x10];
        if (r >= 0x30 && r < 0x40) return gb_io[r];
        if (r >= 0x40 && r <= 0x4B) return gb_io[r];
        return 0xFF;
    }
}

uint8_t gbf_trig;       // bit n: channel n + 1 was started (NRx4 written with bit 7) since the sound last looked

#ifdef GGSWAN_GBC
// The Color's registers
// The work RAM's banks 1-7 (SVBK), two ways (GBCSWAN-PLAN-REVIEW.md, G):
// - copied (gbc_wmap 0): the one in view at the rule's place (E000h-EFFFh),
//   the others in PSRAM bank GB_WRAMX_BANK, 4 KiB each at (n - 1) x
//   1000h; a change copies 4 KiB out and 4 KiB in. Nothing to pay for a
//   program that does not change them;
// - mapped (gbc_wmap 1): all seven in the cartridge's SRAM, bank 0 (the
//   RAM window's, the cartridge's own RAM below 8000h), 8000h-EFFFh;
//   D000h-DFFFh reached as gbc_wseg:address, never at the rule's place:
//   the blocks leave it to the routines (gb_drc.c, gb_drc_asm.s WMAPPED),
//   a change of bank is a new segment. Taken when a frame has changed it
//   GBC_WMAP_AFTER times or more (gbc_wmap_check, at a frame's end):
//   Link's Awakening DX's intro changes it some 48 times a frame.
uint8_t gbc_wmap, gbc_svbk_n;
uint16_t gbc_wtop = 0xE000, gbc_wtop2 = 0xDFFE, gbc_wseg;
// (the VRAM's bank as the patterns' offset, 0 or 4000h: gb_drc.c, pat_write)
uint16_t gbc_vofs;
#define GBC_WMAP_AFTER 4
// ... or that changed them in GBC_WMAP_FRAMES frames in a row (patch 403
// mapped them at the first change: a game that changes them now and then
// paid the mapped banks' slower D000h-DFFFh for good - Tetris DX mapped,
// 59,005 V30MZ cycles a frame for 46,677)
#define GBC_WMAP_FRAMES 8
static uint8_t wmap_run;
#define WMAP_SEG(n) (0x0B00 + ((n) - 1) * 0x100)    // (D000h + offset = SRAM 8000h + (n - 1) x 1000h)
static void svbk_set(uint8_t n) {
    if (!n) n = 1;
    if (n == gbc_svbk) return;
    gbc_svbk_n++;
    if (gbc_wmap) {
        gbc_svbk = n;
        gbc_wseg = WMAP_SEG(n);
        return;
    }
    gbd_ps_put(GB_WRAMX_BANK, (uint16_t) (gbc_svbk - 1) << 12, gb_wram + 0x1000, 0x1000);
    gbd_ps_get(GB_WRAMX_BANK, (uint16_t) (n - 1) << 12, gb_wram + 0x1000, 0x1000);
    gbf_plat_ram();         // (the RAM window back to the cartridge's RAM)
    gbc_svbk = n;
}
// at a frame's end (gb_drc.c, between blocks): the banks mapped from now
// on, if the frame changed them often. Returns 1 if so: what was
// translated must be translated again (the blocks reach D000h-DFFFh at the
// rule's place)
uint8_t gbc_wmap_check(void) {
    uint8_t n = gbc_svbk_n;
    gbc_svbk_n = 0;
    if (gbc_wmap) return 0;
    wmap_run = n ? wmap_run + 1 : 0;
    if (n < GBC_WMAP_AFTER && wmap_run < GBC_WMAP_FRAMES) return 0;
    gbc_wmap_go();
    return 1;
}
// the banks mapped now (and from the start: gb_main.c, dyn_load, a .dyn
// that says the game had them mapped)
void gbc_wmap_go(void) {
    // the bank in view out, then all seven from PSRAM to the SRAM, 2 KiB
    // at a time through DRC_EBUF (both are behind the RAM window)
    gbd_ps_put(GB_WRAMX_BANK, (uint16_t) (gbc_svbk - 1) << 12, gb_wram + 0x1000, 0x1000);
    for (uint16_t off = 0; off < 0x7000; off += 0x800) {
        gbd_ps_get(GB_WRAMX_BANK, off, (void*) GB_DRC_EBUF, 0x800);
        gbf_plat_ram();
        _fmemcpy(MK_FP(0x1000, 0x8000 + off), (void*) GB_DRC_EBUF, 0x800);
    }
    gbf_plat_ram();
    gbc_wmap = 1;
    gbc_wtop = 0xD000;
    gbc_wtop2 = 0xCFFE;
    gbc_wseg = WMAP_SEG(gbc_svbk);
}
// a work RAM byte's place (C000h-DFFFh, the echo folded)
static inline uint8_t __far *wram_at(uint16_t a) {
    if (gbc_wmap && a >= 0xD000) return MK_FP(gbc_wseg, a);
    return gb_wram + (a & 0x1FFF);
}
// the general DMA and the horizontal blank's (both done at once, here).
// From the ROM or the work RAM to the patterns, 16 bytes at a time by far
// pointers, two bytes at a time into the WS tiles' first two planes (GB
// byte N at GB_TILES + 2N - (N & 1): a pair is a word, the next pair four
// bytes on); anything else by gbf_read and gbv_vram_put, byte by byte, as
// until patch 404 everything was (Toki Tori: a third of a frame)
extern uint16_t drc_segtab[4];
extern uint8_t gbv_map88[2];
void gbc_dma_pat(const void __far *src, uint16_t dst, uint16_t words);
void gbc_dma_m0(const void __far *src, uint16_t dst, uint16_t n_88);
void gbc_dma_m1(const void __far *src, uint16_t dst, uint16_t n);
uint16_t gbc_dma_c0(const void __far *src, uint16_t dst, uint16_t n_88);
uint16_t gbc_dma_c1(const void __far *src, uint16_t dst, uint16_t n);
// (patch 601: the source against the copy kept of it at the SRAM's offset
// sh, n bytes - 1 the same; the copy made. gb_asm.s)
uint16_t gbc_dma_same(const void __far *src, uint16_t sh, uint16_t n);
void gbc_dma_keep(const void __far *src, uint16_t sh, uint16_t n);
#define DSH_OK ((uint8_t*) GB_DSH_OK)
// (patch 499, gb_video.c: the maps' priority bits)
uint16_t gbc_dma_pri(const void __far *src, uint16_t dst, uint16_t n);
extern uint8_t gbv_pri_any;
uint16_t gbv_pri_or;    // (gb_asm.s, gbc_dma_c1: the attribute bytes it went through, or-ed, and and-ed in the high byte)
uint16_t gbv_mp_at(uint16_t e);
uint16_t gbv_mp_in(uint16_t e);
void gbv_mp_dma_end(void);
extern uint8_t gbv_mp_n;
static const uint8_t __far *dma_src(uint16_t a) {
    if (a < 0x4000) return MK_FP(drc_segtab[0], a);
    if (a < 0x8000) return MK_FP(drc_segtab[1], a);
    if (a >= 0xC000 && a < 0xE000) return wram_at(a);
    return 0;
}
// An HBlank DMA (HDMA5 bit 7) is done at once too, but on the Color it
// would still be going for a line a block: a write of HDMA5 with bit 7
// clear meanwhile stops it, it does not start a general DMA. Pokemon
// Crystal starts one of two blocks and writes 7Fh just after: taken as a
// DMA of 128 blocks, it wrote 2 KiB over the patterns (its text box's
// frame and font). hdma_end: when the HBlank DMA would end, in M-cycles
// from the last vertical blank's start (gb.frames: that blank's).
static uint32_t hdma_frame;
static uint16_t hdma_end;
static uint8_t hdma_on;
static uint16_t since_vbl(void) {
    uint16_t pos = POS();
    return pos >= VBL_MC ? pos - VBL_MC : pos + (FRAME_MC - VBL_MC);
}
static void gbc_dma(uint8_t v) {
    if (!(v & 0x80) && hdma_on) {
        hdma_on = 0;
        if (gb.lcd_on && gb.frames == hdma_frame && since_vbl() < hdma_end) return;     // (a stop)
    }
    if ((v & 0x80) && gb.lcd_on) {
        // (from the next line's horizontal blank: line 0's when in the vertical blank)
        uint16_t t = since_vbl();
        if (t < FRAME_MC - VBL_MC) t = FRAME_MC - VBL_MC;
        hdma_end = t + (uint16_t) ((v & 0x7F) + 1) * LINE_MC + LINE_MC;
        hdma_frame = gb.frames;
        hdma_on = 1;
    } else {
        hdma_on = 0;
    }
    uint16_t src = ((uint16_t) gb_io[GB_HDMA1] << 8 | gb_io[GB_HDMA1 + 1]) & 0xFFF0;
    uint16_t dst = ((uint16_t) gb_io[GB_HDMA1 + 2] << 8 | gb_io[GB_HDMA1 + 3]) & 0x1FF0;
    uint16_t n = ((uint16_t) (v & 0x7F) + 1) << 4;
    uint8_t maps = 0;
    // (patch 601) A program that sends its whole screen to the maps again
    // and again - Shantae's title in every frame, Crystalis in every other
    // one - had every entry made from its byte and compared, to find
    // nothing to write (gbc_dma_c0, gbc_dma_c1 and the loop around them:
    // 16 to 20 cycles an entry, 1,216 entries a time; an eighth of the
    // frame in both, in the simulator). A DMA wholly to the maps, from one
    // area of the ROM or the work RAM, that changed nothing leaves a copy
    // of its bytes (GB_DSH_OFF, gb_map.h); the next one with the same
    // source, destination and length, while nothing has written a map's
    // entry (DSH_OK), compares its source with the copy by words and, the
    // same, is done. Not with entries waiting for the other bank's
    // (gbv_mp_n): those are the loop's to see to.
    uint8_t wrote = 0, dvb = gbc_vbk & 1;
    uint16_t dsh_at = GB_DSH_OFF + (dvb ? 0x0800 : 0);
    uint16_t *dsh_h = (uint16_t*) GB_DSH_HDR + (dvb ? 3 : 0);
    const uint8_t __far *dsh_p = 0;
    if (dst >= 0x1800 && dst + n <= 0x2000
        && n <= (src < 0x8000 ? 0x4000 - (src & 0x3FFF) : 0x1000 - (src & 0x0FFF)))
        dsh_p = dma_src(src);
    if (dsh_p && DSH_OK[dvb] && !gbv_mp_n && dsh_h[0] == src && dsh_h[1] == dst && dsh_h[2] == n
        && gbc_dma_same(dsh_p, dsh_at, n)) goto dsh_done;
    for (uint16_t i = 0; i < n; i += 16) {
        uint16_t o = (dst + i) & 0x1FFF, a = src + i;
        const uint8_t __far *p = dma_src(a);
        if (p && o < 0x1800) {
            // (all the chunks to the patterns from the same source area
            // at once: to its end - 4000h or, the work RAM, 1000h - or
            // the patterns' end, or the DMA's)
            uint16_t m = n - i, k;
            k = (a < 0x8000 ? 0x4000 : 0x1000) - (a & (a < 0x8000 ? 0x3FFF : 0x0FFF));
            if (k < m) m = k;
            k = 0x1800 - o;
            if (k < m) m = k;
            gbc_dma_pat(p, GB_TILES + gbc_vofs + o * 2, m >> 1);
            i += m - 16;
            continue;
        }
        if (p) {
            // (to the maps: 16 entries of one map - 16 bytes never cross
            // from 9800h's to 9C00h's - each byte converted as
            // gbv_vram_put does, the map, the bank and the numbering
            // taken once; gb_asm.s)
            uint8_t m = o >= 0x1C00;
            uint16_t e = (m ? GB_MAP2B : GB_MAP2) + ((o - 0x1800) & 0x3FF) * 2;
            // (a block of 8 entries it changes waits for the other bank's,
            // gb_video.c: one that waits already, or that would change;
            // with no room, written in place)
            // (patch 603: the numbering is the row's - gb_map.h, GB_ROW88;
            // 16 entries are in one row)
            uint16_t f88 = ((const uint8_t*) GB_ROW88)[(o - 0x1800) >> 5] ? 0x100 : 0;
            // (patch 463: with no block waiting, all that is left for this
            // map from this source area compared at once, and passed
            // over when nothing changes - Toki Tori writes its screen's
            // 576 entries of both banks every frame, 16 at a time here)
            // (patch 499: the attributes' priority bits are not in the
            // entries the comparisons look at - a bit an entry in
            // GB_BGPRI, 16 bytes a word, written as the bytes come. A run
            // found the same with the bit in no byte, or in all of them
            // (gbv_pri_or, which the comparison leaves), has its words
            // filled - when in none, only while the map has a bit: Toki
            // Tori writes its screen every frame, and its window, the
            // text, has the bit in every entry)
            uint16_t pri = GB_BGPRI + (m ? 0x100 : 0) + (((o - 0x1800) & 0x3FF) >> 3);
            if (!gbv_mp_n) {
                uint16_t t = n - i, k;
                k = (a < 0x8000 ? 0x4000 : 0x1000) - (a & (a < 0x8000 ? 0x3FFF : 0x0FFF));
                if (k < t) t = k;
                k = (m ? 0x2000 : 0x1C00) - o;
                if (k < t) t = k;
                // (a map numbered by row: no further than this row's end)
                if (gbv_map88[m] > 1 && t > (k = 32 - (o & 31))) t = k;
                if (!gbc_vbk && t > 240) t = 240;       // (gbc_dma_c0's count is a byte)
                if (t > 16 && !(gbc_vbk ? gbc_dma_c1(p, e, t) : gbc_dma_c0(p, e, t | f88))) {
                    if (gbc_vbk) {
                        uint8_t some = gbv_pri_or & 0x80, all = (gbv_pri_or >> 8) & 0x80;
                        if (some != all) gbc_dma_pri(p, pri, t >> 4);
                        else if (some || (gbv_pri_any & (1 << m))) memset((uint8_t*) pri, some ? 0xFF : 0, t >> 3);
                        if (some) gbv_pri_any |= 1 << m;
                    }
                    i += t - 16;
                    continue;
                }
            }
            if (gbc_vbk && gbc_dma_pri(p, pri, 1)) gbv_pri_any |= 1 << m;
            uint8_t b = (((e - GB_MAP2) >> 4) & 0x7F) | (m ? 0x80 : 0);    // (the first half's block, even)
            uint8_t w = ((const uint8_t*) GB_MP_BITS)[b >> 3] >> (b & 7);
            if (!(w & 3) && !(gbc_vbk ? gbc_dma_c1(p, e, 16) : gbc_dma_c0(p, e, 16 | f88))) continue;
            wrote = 1;
            for (uint8_t h = 0; h < 2; h++, p += 8, e += 16, w >>= 1) {
                uint16_t q = w & 1 ? gbv_mp_in(e) : 0;
                if (!q) {
                    if (!(gbc_vbk ? gbc_dma_c1(p, e, 8) : gbc_dma_c0(p, e, 8 | f88))) continue;
                    q = gbv_mp_at(e);
                    if (!q) q = e;
                }
                maps = 1;
                if (gbc_vbk) gbc_dma_m1(p, q, 8);
                else gbc_dma_m0(p, q, 8 | f88);
            }
            continue;
        }
        for (uint8_t k = 0; k < 16; k++) {
            uint8_t b = gbf_read(a + k);
            uint16_t ok = (o + k) & 0x1FFF;
            if (gbv_vram_get(ok) != b) gbv_vram_put(ok, b);
        }
    }
    if (maps) gbv_mp_dma_end();
    // (the copy: this bank's is no longer the map's when the DMA wrote;
    // made when it wrote nothing and no entry waits)
    // (one copy a bank: a shorter DMA does not take a longer one's place -
    // Crystalis sends its screen's 608 bytes and then its status bar's 64)
    // (bank 1: the loop writes the priority bits from the bytes whatever
    // the comparison says, they are not in the entries it looks at. A
    // DMA that wrote no entry and is not the copy's from now on may have
    // changed those bits where the copy's DMA writes: no copy then)
    if (wrote) DSH_OK[dvb] = 0;
    else if (dsh_p && !gbv_mp_n && (!DSH_OK[dvb] || n >= dsh_h[2])) {
        dsh_h[0] = src; dsh_h[1] = dst; dsh_h[2] = n;
        gbc_dma_keep(dsh_p, dsh_at, n);
        DSH_OK[dvb] = 1;
    } else if (dvb && dst + n > dsh_h[1] && dst < dsh_h[1] + dsh_h[2]) DSH_OK[1] = 0;
dsh_done:
    src += n;
    dst += n;
    gb_io[GB_HDMA1] = src >> 8; gb_io[GB_HDMA1 + 1] = src & 0xF0;
    gb_io[GB_HDMA1 + 2] = (dst >> 8) & 0x1F; gb_io[GB_HDMA1 + 3] = dst & 0xF0;
}
// a palette's byte about to change: its line to the picture's side
// (gb_video.c, cpe; gb_drc_asm.s does the same)
static void cpal_touch(uint8_t p) {
    uint8_t line = gbf_draw_line();
    gbv_cpal_touch(p, line < 144 ? line : 0);
}
void gbc_io_write(uint8_t r, uint8_t v) {
    switch (r) {
    case GB_VBK: gbc_vbk = v & 1; gbc_vofs = gbc_vbk ? 0x4000 : 0; break;
    case GB_HDMA5: gbc_dma(v); break;
    case GB_BCPD: {
        uint8_t i = gb_io[GB_BCPS] & 63;
        if (gbc_bcp[i] != v) { cpal_touch(i >> 3); gbc_bcp[i] = v; gbc_pal_dirty |= 1; }
        if (gb_io[GB_BCPS] & 0x80) gb_io[GB_BCPS] = 0x80 | ((i + 1) & 63);
        return;
    }
    case GB_OCPD: {
        uint8_t i = gb_io[GB_OCPS] & 63;
        if (gbc_ocp[i] != v) { cpal_touch(8 + (i >> 3)); gbc_ocp[i] = v; gbc_pal_dirty |= 2; }
        if (gb_io[GB_OCPS] & 0x80) gb_io[GB_OCPS] = 0x80 | ((i + 1) & 63);
        return;
    }
    case GB_SVBK: svbk_set(v & 7); break;
    }
    gb_io[r] = v;
}
#endif

void gbf_io_write(uint8_t r, uint8_t v) {
    switch (r) {
    case GB_P1:
        p1_set(v);
        break;
    case GB_SB:
        gb_io[r] = v;
        break;
    case GB_SC:
        gb_io[r] = v & 0x81;
        ser_on = (v & 0x81) == 0x81;
#ifdef GB_HOST
        {
            extern void (*gb_serial_hook)(uint8_t);
            if (ser_on && gb_serial_hook) gb_serial_hook(gb_io[GB_SB]);
        }
#endif
        if (ser_on) {
            // (8 bits, one every 128 cycles of DIV's clock)
            ser_end = (DIV_MC() & ~127) + 8 * 128;
            sync();
        }
        break;
    case GB_DIV: {
        // (patch 587) A serial transfer under way goes on. Its bits are
        // clocked by the fall of bit 6 of the count of cycles DIV is the
        // top of, every 128 cycles; the count set to 0 makes that bit fall
        // at once if it was set, and the bits left follow by the new count
        // (gb_bus.c's set_div). The transfer was dropped here, with no
        // interrupt: Shin Megami Tensei Devil Children, which looks for the
        // other console with no interrupt left on but the serial port's
        // and writes DIV meanwhile, waited for it for ever.
        uint8_t bits = 0;
        timer_sync();
        serial_sync();
        if (ser_on) {
            uint16_t now = DIV_MC();
            bits = (uint16_t) (ser_end - (now & ~127)) >> 7;    // (1 to 8)
            if (now & 64) bits--;
        }
        div_off = -POS();
        tim_last = 0;
        if (ser_on) ser_end = (uint16_t) bits << 7;     // (0: its end is the next cycle's event)
        schedule();
        break;
    }
    case GB_TIMA:
        timer_sync();
        gb_io[r] = v;
        schedule();
        break;
    case GB_TMA:
        timer_sync();
        gb_io[r] = v;
        break;
    case GB_TAC:
        timer_sync();
        gb_io[r] = v & 7;
        schedule();
        break;
    case GB_IF:
        gb_io[r] = v & 0x1F;
        if (gbf_stat_off && !STAT_MASKED()) stat_wake();
        break;
    case GB_LCDC:
        gbv_reg(r, v);
        if ((v & 0x80) && !gb.lcd_on) {
            // on: the frame starts again, a cycle into line 0
            timer_sync();
            uint8_t was = stat_now();
            uint16_t pos = POS();
            div_off += pos - 1;
            ev_pos = gbf_cyc + 1;
            gb.lcd_on = 1;
            vbl_done = 0;
            gb_io[r] = v;
            stat_rise(was);
            stat_done = POS();
            schedule();
        } else if (!(v & 0x80) && gb.lcd_on) {
            // off: LYC's comparison stays as it is
            uint16_t pos = POS();
            gb.lyc_match = lyc_match(pos / LINE_MC, pos % LINE_MC);
            gb.lcd_on = 0;
            gb_io[r] = v;
            M0_EV_OFF();
            schedule();
        } else {
            gb_io[r] = v;
        }
        break;
    case GB_STAT: {
        // (the DMG's fault: for a moment every source is enabled)
        uint8_t was = stat_now();
        gb_io[r] = 0x78;
        stat_rise(was);
        was = stat_now();
        gb_io[r] = v & 0x78;
        stat_rise(was);
        stat_done = POS();
        M0_EV_OFF();
        schedule();
        break;
    }
    case GB_LY:
        break;
    case GB_LYC:
        if (gb.lcd_on && !(gb_io[GB_STAT] & 0x38)) {
            // (LYC's signal alone, or none: the place in the frame worked
            // out once for before and after)
            uint16_t pos = POS();
            uint8_t line = pos / LINE_MC, d = pos - (uint16_t) line * LINE_MC;
            uint8_t was = lyc_match(line, d);
            gb_io[r] = v;
            if ((gb_io[GB_STAT] & 0x40) && !was && lyc_match(line, d)) gb_io[GB_IF] |= GB_INT_STAT;
            stat_done = pos;
            schedule();
        } else if (gb.lcd_on) {
            uint8_t was = stat_now();
            gb_io[r] = v;
            stat_rise(was);
            stat_done = POS();
            schedule();
        } else {
            gb_io[r] = v;
        }
        break;
    case GB_DMA: {
        gb_io[r] = v;
        gbv_oam();
#ifdef GBV_PATTERNS_LATE
        // (while the picture is drawn: what the OAM was is this frame's
        // sprites - gb_video.c)
        if (POS() < 144 * 114) gbv_oam_mid();
#endif
        uint16_t src = (uint16_t) v << 8;
        if (src >= 0xE000) src -= 0x2000;
        if (src >= 0xC000) {
#ifdef GGSWAN_GBC
            _fmemcpy(gb_oam, wram_at(src), 0xA0);               // (the usual: from the work RAM)
#else
            memcpy(gb_oam, gb_wram + (src & 0x1FFF), 0xA0);     // (the usual: from the work RAM)
#endif
        } else if (src >= 0xA000 && gb.ram_banks && (gb.ram_on || !gb.mbc || gb_ram_fixed) && gb.mbc != 2 && !(gb.mbc == 3 && gb.rtc_sel)) {
            // (from the cartridge's RAM, in one copy: Super Mario Land 2
            // does this every frame)
#ifdef GB_WS
            _fmemcpy(gb_oam, &GBF_RAM(src & 0x1FFF), 0xA0);
#else
            memcpy(gb_oam, &GBF_RAM(src & 0x1FFF), 0xA0);
#endif
        } else {
            for (uint8_t i = 0; i < 0xA0; i++)
                gb_oam[i] = gbf_read(src + i);
        }
        break;
    }
    default:
        if (r >= 0x40 && r <= 0x4B) {
            if (gb_io[r] != v) gbv_reg(r, v);
            gb_io[r] = v;
        } else if (r == 0x4D) {
            gb_key1 = v;
#ifdef GGSWAN_GBC
        } else if (gb_cgb && (r == GB_VBK || (r >= GB_HDMA1 && r <= GB_HDMA5) || (r >= GB_BCPS && r <= GB_OCPD) || r == GB_SVBK)) {
            gbc_io_write(r, v);
#endif
        } else if (r >= 0x10 && r < 0x40) {
            gb_io[r] = v;
            // (a channel started: kept for the sound, which looks once a
            // frame, by when the program may have written the register
            // again without the bit)
            if (v & 0x80) {
                if (r == 0x14) gbf_trig |= 1;
                else if (r == 0x19) gbf_trig |= 2;
                else if (r == 0x1E) gbf_trig |= 4;
                else if (r == 0x23) gbf_trig |= 8;
            }
        }
        break;
    }
}

static uint8_t ram_read(uint16_t a) {
    if (!gb.ram_on && gb.mbc && !gb_ram_fixed) return 0xFF;
    if (gb.mbc == 2) return GBF_RAM(a & 0x1FF) | 0xF0;
    if (gb.mbc == 3 && gb.rtc_sel) return gb_rtc_read();
    if (!gb.ram_banks) return 0xFF;
    return GBF_RAM(a & 0x1FFF);
}

static void ram_write(uint16_t a, uint8_t v) {
    if (!gb.ram_on && gb.mbc && !gb_ram_fixed) return;
    if (gb.mbc == 2) {
        GBF_RAM(a & 0x1FF) = v & 15;
    } else if (gb.mbc == 3 && gb.rtc_sel) {
        gb_rtc_write(v);
        return;
    } else if (gb.ram_banks) {
        GBF_RAM(a & 0x1FFF) = v;
    } else {
        return;
    }
    gb.ram_dirty = 1;
}

uint8_t gbf_read(uint16_t a) {
    if (a < 0x4000) return GBF_ROM0(a);
    if (a < 0x8000) return GBF_ROMX(a);
    if (a < 0xA000) return gbv_vram_get(a - 0x8000);
    if (a < 0xC000) return ram_read(a);
#ifdef GGSWAN_GBC
    if (a < 0xFE00) return *wram_at(a >= 0xE000 ? a - 0x2000 : a);
#else
    if (a < 0xFE00) return gb_wram[a & 0x1FFF];
#endif
    if (a >= 0xFF80) return a == 0xFFFF ? gb_ie : gb_hram[a - 0xFF80];
    if (a >= 0xFF00) return gbf_io_read(a & 0xFF);
    if (a < 0xFEA0) return gb_oam[a - 0xFE00];
    return 0;
}

void gbf_write(uint16_t a, uint8_t v) {
    if (a >= 0xC000) {
        if (a < 0xFE00) {
#ifdef GGSWAN_GBC
            *wram_at(a >= 0xE000 ? a - 0x2000 : a) = v;
#else
            gb_wram[a & 0x1FFF] = v;
#endif
        } else if (a >= 0xFF80) {
            if (a == 0xFFFF) {
                gb_ie = v;
                if (gbf_stat_off && !STAT_MASKED()) stat_wake();
            }
            else gb_hram[a - 0xFF80] = v;
        } else if (a >= 0xFF00) {
            gbf_io_write(a & 0xFF, v);
        } else if (a < 0xFEA0) {
            if (gb_oam[a - 0xFE00] != v) {
                gbv_oam();
                gb_oam[a - 0xFE00] = v;
            }
        }
    } else if (a >= 0xA000) {
        ram_write(a, v);
    } else if (a >= 0x8000) {
#ifdef GBV_PATTERNS_LATE
        if (a < 0x9800 && gbv_tq_on) {
            gbv_tq_put(a, v);
        } else
#endif
        if (gbv_vram_get(a - 0x8000) != v) gbv_vram_put(a - 0x8000, v);
    } else {
        // (the windows and what the recompiled code keeps of all this are
        // set again only when something has changed: programs write the
        // same bank, or "RAM on", over and over; Race Drivin' and X spent
        // a twelfth of their time there),
        // and only the RAM's part when only that has
        uint16_t r0 = gb.rom0_bank, rx = gb.romx_bank;
        uint8_t rb = gb.ram_bank, on = gb.ram_on, rs = gb.rtc_sel, hi = gb.bank_hi, mo = gb.mbc1_mode;
        gb_cart_write(a, v);
        if (r0 != gb.rom0_bank || rx != gb.romx_bank || mo != gb.mbc1_mode || (hi != gb.bank_hi && gb.mbc == 1)) {
            gbf_plat_map();
        } else if (rb != gb.ram_bank || on != gb.ram_on || rs != gb.rtc_sel) {
            gbf_plat_ram();     // (X turns the RAM on and off around every use of it)
        }
    }
}

/* ---- start ---- */

uint8_t gbf_load(const uint8_t GB_FAR *header, uint32_t size) {
    uint8_t err = gb_cart_header(header, size);
    if (err) return err;
    gbf_reset();
    return 0;
}

// what the DMG's boot ROM leaves when it jumps to 0100h (as gb_reset)
void gbf_reset(void) {
    uint8_t mbc = gb.mbc, battery = gb.has_battery, ram_banks = gb.ram_banks, rtc = gb.has_rtc;
    uint16_t rom_banks = gb.rom_banks;
    memset(&gb, 0, sizeof(gb));
    gb.mbc = mbc;
    gb.has_battery = battery;
    gb.has_rtc = rtc;
    gb.ram_banks = ram_banks;
    gb.rom_banks = rom_banks;
    gb.bank_lo = 1;
    gb_cart_map();
    gbf_plat_map();
    gbv_vram_clear();
    memset(gb_wram, 0, 0x2000);
#ifdef GB_WS
    memset(gb_oam, 0, 0x200);                   // (the OAM, the I/O registers, the high RAM)
#endif
    gb.a = 0x01; gb.f = 0xB0; gb.b = 0x00; gb.c = 0x13;
    gb.d = 0x00; gb.e = 0xD8; gb.h = 0x01; gb.l = 0x4D;
#ifdef GGSWAN_GBC
    gb_dbl = 0; gbc_vbk = 0; hdma_on = 0; gbc_vofs = 0; gbc_svbk = 1; gbc_pal_dirty = 3;
    gbc_wmap = 0; gbc_svbk_n = 0; wmap_run = 0; gbc_wtop = 0xE000; gbc_wtop2 = 0xDFFE;
    if (gb_cgb) {
        // (what the Color's boot ROM leaves: A = 11h tells a program it is on a Color)
        gb.a = 0x11; gb.f = 0x80; gb.b = 0x00; gb.c = 0x00;
        gb.d = 0xFF; gb.e = 0x56; gb.h = 0x00; gb.l = 0x0D;
        memset(gbc_bcp, 0xFF, 64);      // (the background's palettes white)
        memset(gbc_ocp, 0, 64);
        // the work RAM's banks 2-7 (and 1, kept there when another is in view) cleared
        gbd_ps_open(GB_WRAMX_BANK);
        _fmemset(MK_FP(0x1000, 0), 0, 0x7000);
        gbd_lin_close();
        gbf_plat_ram();
    }
#endif
    gb.sp = 0xFFFE;
    gb.pc = 0x0100;
    gb_io[GB_IF] = 0x01;
    gb_io[GB_P1] = 0xCF;
    static const uint8_t GB_FAR snd[0x17] = { 0x80, 0xBF, 0xF3, 0xFF, 0xBF, 0xFF, 0x3F, 0x00, 0xFF, 0xBF, 0x7F, 0xFF,
        0x9F, 0xFF, 0xBF, 0xFF, 0xFF, 0x00, 0x00, 0xBF, 0x77, 0xF3, 0xF1 };
    for (uint8_t i = 0; i < sizeof(snd); i++) gb_io[0x10 + i] = snd[i];
    gb_io[GB_DMA] = 0xFF;
    gb_io[GB_LCDC] = 0x91;
    gb_io[GB_BGP] = 0xFC;
    gb_io[GB_OBP0] = 0xFF;
    gb_io[GB_OBP1] = 0xFF;
    gb.lcd_on = 1;
    // (in the last line of the vertical blank, as the reference)
    ev_pos = 153 * LINE_MC + 100;
    gbf_cyc = 0;
    vbl_done = 1;
    div_off = (0xABC8 >> 2) - ev_pos;
    tim_last = 0xABC8 >> 2;
    ser_on = 0;
    gbv_reset();
    stat_done = POS();
    M0_EV_OFF();
    schedule();
}
