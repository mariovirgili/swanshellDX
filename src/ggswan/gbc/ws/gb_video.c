/**
 * gbswan - the Game Boy's picture with the WonderSwan Color's hardware
 * (GB-MEMORY-MAP.md), in its color mode with 2 bits a pixel:
 *
 * - the patterns are the Game Boy's own video memory, where it is;
 * - screen 2, seen only inside 160 x 144 in the middle, is the background
 *   and the window: each of the Game Boy's two maps has two WonderSwan
 *   maps kept next to it (their entries rewritten when its byte is), one
 *   for each place the patterns can be taken from (LCDC bit 4), and the
 *   scroll, the map and what is shown are changed at the lines the
 *   program changed them at, or where the window begins, by the line
 *   interrupt;
 * - color 0 of the background is clear: behind it are the sprites the
 *   Game Boy has "behind the background", then the backdrop, which has
 *   color 0's shade (a Color game: color 0 is its palette's own, opaque,
 *   the solid layer - gbv_solid_all);
 * - screen 1 is the black at the two sides;
 * - the sprites are the Game Boy's 40 (an 8 x 16 one is two: the size is
 *   the one set at the sprite's top line), leftmost first, as the DMG
 *   puts them over one another.
 *
 * A window that does not start at the left edge (rare: wipes, panels at
 * the side) has no hardware of its own: on its lines screen 2, cut at the
 * window's edge, stays the background, and screen 1 becomes the window.
 * Screen 1 cannot be cut: on those lines the black at the sides is lost
 * (the columns of the window's map that a Game Boy never shows are there
 * instead), and so is what is to the left of the edge behind the
 * background's color 0.
 * Since patch 390 not so for the commonest such window, a panel at the
 * right that is whole cells from the left and the top and stays to the
 * picture's end (Tobu Tobu Girl's status strip): its cells are copied into
 * screen 1's own map (make_list, strip_put), and nothing is lost.
 *
 * The background's palette is set at the lines too. Not done yet: the
 * sprites' palettes changed in the middle of the picture (the last ones
 * are the frame's). Not done, and not planned: the 10 sprites to a line
 * (the eleventh is shown: counting them by line costs more than it is
 * worth, and a game is better with it than without).
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <string.h>
#include <wonderful.h>
#include <ws.h>
#include "gb.h"
#include "gbv.h"
#include "gb_ws.h"
#include "gb_drc.h"
#include "gb_lcd_colors.h"
#include "../../ws/version.h"
#define REFRESH_DEFINE
#include "../../ws/refresh.h"

#define SCR1        ((uint16_t*) GB_SCR1)
// The Game Boy's two maps (9800h, 9C00h), each as one WS map (gb_map.h):
// in the numbering of the patterns the map was last shown with (LCDC bit
// 4: set, tile n is WS tile n; clear, 0-127 are WS tiles 256-383),
// gbv_map88 by map. Shown with the other, the map is numbered again
// (map_number: 1,024 entries, at a change of scene). The same map shown
// both ways in one frame - LCDC bit 4 changed between two lines - is
// numbered by row (patch 603: GB_ROW88, gb_map.h; make_list, bands_number).
#define ROW88       ((uint8_t*) GB_ROW88)
#define SPR_TABLE   ((uint8_t*) GB_SPR_TABLE)
// two WS sprite tables: the WS shows spr_front while gbv_sprites_asm and
// sprites() make the next one in gbv_spr_back; they are swapped when it
// is done (sprites(): before line 142; gb_vblank_irq: after it). Made in
// the table shown, a table the WS took at its line 142 half made showed
// the raw tiles (bank 1's as bank 0's 256 up) in pieces every other frame
// (Shantae's title, patch 420)
uint16_t gbv_spr_back = GB_SPR_TABLE2;  // (gb_asm.s)
static uint16_t spr_front = GB_SPR_TABLE;
static uint8_t spr_front_n, spr_made_n, spr_made;
static uint8_t spr_late_n, spr_late_due;   // (the copies made at the vertical blank: sprites)
uint8_t gbv_spr_shown[(GB_SPR_COPIES + 7) / 8];      // (the copies' places the last table made uses: sprites; gb_asm.s, gbv_spr_free)
#define spr_shown gbv_spr_shown
#define SPR_FRONT ((uint8_t*) GB_SPR_FRONT)
static void spr_late_do(void);
#define GB_X0 32

#define CTRL_BASE (WS_DISPLAY_CTRL_SCR1_ENABLE | WS_DISPLAY_CTRL_SCR2_WIN_INSIDE)

/* The changes of the frame being run, as the Game Boy's registers. */
typedef struct {
    uint8_t line, lcdc, scx, scy, wy, wx, bgp, pad;
} raw_t;
// (a program may change something on every line: room for all of them,
// in the internal RAM above the Game Boy's: GB-MEMORY-MAP.md)
#define RAW_MAX 146
#define raw ((raw_t*) GB_RAW)        // (146 of 8 bytes: to A48Fh)
uint8_t gbv_raw_n;      // (gb_drc_asm.s, s_vreg, adds to the list too)
#define raw_n gbv_raw_n

/* What the interrupts do: 16 bytes a change (gb_asm.s). Two lists: the one
   being shown and the one being made. */
#define OUT_MAX (RAW_MAX * 2 + 2)
// (in the linear area's segment GB_LIST_SEG, by offset: gb_map.h. Read
// there; written through the RAM window by make_list)
#define list_a GB_LIST_A
#define list_b GB_LIST_B
#define LIST_W(o) ((uint8_t __far*) MK_FP(0x1000, o))      // (make_list: the window open)
static volatile uint16_t list_shown = list_a;
static uint16_t list_made = list_b;
static volatile uint8_t list_ready;
uint16_t gbv_split_ptr;

volatile uint16_t gbv_vblanks;

/* What the plugin is doing, sampled at every vertical blank of the
   WonderSwan (75 a second): for the figures on the screen. */
volatile uint8_t gb_phase;
static volatile uint16_t phase_n[GB_PHASES];
static uint8_t stats_on;
static uint16_t stats_frames;       // Game Boy frames since the figures were last shown

/* The Game Boy's frames are started 200.91 WonderSwan lines apart (159
   lines 75.47 times a second; 59.73 Game Boy frames a second), by the
   line counter. (Until patch 163 the time was counted in whole
   WonderSwan frames, so every Game Boy frame started at a vertical blank
   and, being most of a frame long, ended near the next one: a little
   more work and its picture missed it, shown a frame late and the one
   after not at all. Evenly spaced they miss only when the two rates
   drift past each other, which is the one frame in five shown twice.) */
static volatile uint16_t line_base;     // lines to the last vertical blank interrupt
static uint16_t next_at, next_frac;     // when the next Game Boy frame may start (lines, 65536ths)
/* The frame in two runs (refresh.h, refresh_split; GB-IPS.md, as gbswan's):
   where the line interrupts are in it, set to 0 at the vertical blank - 1
   from B's line 1, 2 from its last line's end: A (gb_asm.s). */
volatile uint8_t gbv_ips_step;
__attribute__((noinline)) uint16_t gbv_now_lines(void) {
    uint16_t b;
    uint8_t l, st;
    do {
        b = line_base;
        st = gbv_ips_step;
        l = inportb(WS_DISPLAY_LINE_PORT);
    } while (b != line_base || st != gbv_ips_step);
    if (l >= 144) return b + (l - 144);
    // (A's lines come after B's: a line number below 144 is B's until
    // B's last line is over)
    if (refresh_split && st >= 2) return b + 15 + refresh_split + l;
    return b + l + (refresh_split ? 15 : refresh_lines - 144);
}

/* ---- the patterns a frame late ----
   The WonderSwan shows the patterns as they are at the moment, and the
   picture of a Game Boy frame only once that frame is over: the sprites
   as frame N had them are on the screen while frame N + 1 runs. A program
   that draws a figure's next pose into patterns its sprites no longer use
   (Donkey Kong Land's Kong: two sets of tiles, written a few tiles a line
   in the last lines of the picture and in the vertical blank, the sprites
   moved to the finished set) is writing into the ones still on the
   WonderSwan's screen. When the program is seen to do that (gbv_frame:
   the last pattern written since line 0 is one of a sprite shown), the
   writes to the
   patterns that go through gb_drc_asm.s's s_wrt or gbf_write (the other
   ways are closed then) are kept by tile, in sets by the Game Boy frame
   they were made in (line 0 to line 0), and a set is copied to the
   patterns by the vertical blank interrupt that first shows the picture
   of the frame after: what the Game Boy would have shown with it.
   The program reading a pattern back gets the old one meanwhile. */
#define TQ_S 32                             // tiles a set
// (gbcswan: never used, gb_map.h)
#define TQ_IDX ((uint8_t*) GB_TQ_IDX)       // by tile: its copy in the set being made, + 1 (384; gb_drc_asm.s)
#define TQ_ADR ((uint16_t*) GB_TQ_ADR)      // 3 sets of TQ_S: where the tile is
#define TQ_PIDX ((uint8_t*) GB_TQ_PIDX)     // by tile: its newest copy waiting, 1 + its place among all the copies, or 0 (384)
#define TQ_DAT ((uint8_t*) GB_TQ_DAT)       // 3 sets of TQ_S tiles
uint8_t gbv_tq_on;                          // (gb_drc_asm.s)
uint16_t gbv_tq_base;                       // the set being made's tiles, less one
uint16_t gbv_tq_last, gbv_tq_lastp;         // the tile written last (its Game Boy address) and its copy (gb_drc_asm.s)
typedef struct { uint16_t w[8]; } tq_tile;
uint16_t gbv_pw_last;                       // the last pattern byte written (its Game Boy address), 0: none
uint8_t gbv_tq_n;                           // tiles in the set being made (gb_asm.s)
uint8_t gbv_tq_cur;                         // which set that is
#define tq_n gbv_tq_n
#define tq_cur gbv_tq_cur
static volatile uint8_t tq_pend;            // sets made and not copied yet (the oldest first, before tq_cur)
static uint8_t tq_cnt[3];
static volatile uint8_t tq_mark;            // how many of them the list that is ready goes with
#define TQ_FRAMES 1
static uint8_t tq_left;                     // frames the patterns are still kept late for

// (gb_asm.s) n tiles of a set to the patterns
void gbv_tq_copy_asm(const uint16_t *adr, const uint8_t *dat, uint16_t n);
static void tq_copy(uint8_t g, uint8_t n) {
    gbv_tq_copy_asm(TQ_ADR + g * TQ_S, TQ_DAT + g * (TQ_S * 16), n);
}
static inline uint8_t tq_before(uint8_t g) { return g ? g - 1 : 2; }
// (with the interrupts off, or in the interrupt)
static void tq_apply(uint8_t sets) {
    while (sets-- && tq_pend) {
        uint8_t g = tq_before(tq_cur);
        if (tq_pend == 2) g = tq_before(g);
        tq_copy(g, tq_cnt[g]);
        tq_pend--;
    }
}
static void tq_set_base(void) {
    gbv_tq_base = (uint16_t) (TQ_DAT + tq_cur * (TQ_S * 16)) - 16;
}
// everything kept, to the patterns now
static void tq_flush(void) {
    ia16_disable_irq();
    tq_apply(3);
    tq_mark = 0;
    tq_copy(tq_cur, tq_n);
    for (uint8_t i = 0; i < tq_n; i++)
        TQ_IDX[(TQ_ADR[tq_cur * TQ_S + i] - 0x2000) >> 4] = 0;
    tq_n = 0;
    gbv_tq_last = 0;
    ia16_enable_irq();
}
// no copy left in the set being made: no more copies, the patterns are
// written as they come (gb_asm.s, gbv_tq_new)
void gbv_tq_full(void) {
    tq_flush();
    gbv_tq_on = 0;
    tq_left = 0;
}
// (gb_asm.s) a copy for the tile at a (the Game Boy's address) in the set
// being made: what the tile will be when the set is copied (the newest
// copy of it waiting, or the tile); none if the set is full
void gbv_tq_new(uint16_t a);
// (gbf_write: what is not written by s_wrt)
void gbv_tq_put(uint16_t a, uint8_t v) {
    uint8_t k = TQ_IDX[(a - 0x8000) >> 4];
    if (!k) {
        gbv_tq_new(a);
        k = TQ_IDX[(a - 0x8000) >> 4];
        if (!k) { gbv_vram_put(a - 0x8000, v); return; }
    }
    *(uint8_t*) (gbv_tq_base + k * 16 + (a & 15)) = v;
}
// the Game Boy's line 0: the writes from here on are another frame's
void gbv_line0(void) {
    // (only what is written while the picture is drawn counts as "into
    // the sprites on the screen": gbv_frame looks at line 144. A program
    // that loads its sprites' patterns in the vertical blank, as most
    // do, is left alone)
    gbv_pw_last = 0;
    if (!gbv_tq_on || !tq_n) return;
    if (tq_pend == 2) {                     // (not met: the first is copied before the third is begun)
        tq_flush();
        return;
    }
    for (uint8_t i = 0; i < tq_n; i++) {
        uint16_t t = (TQ_ADR[tq_cur * TQ_S + i] - 0x2000) >> 4;
        TQ_IDX[t] = 0;
        TQ_PIDX[t] = tq_cur * TQ_S + i + 1;
    }
    tq_cnt[tq_cur] = tq_n;
    ia16_disable_irq();
    tq_cur = tq_cur == 2 ? 0 : tq_cur + 1;
    tq_pend++;
    ia16_enable_irq();
    tq_n = 0;
    gbv_tq_last = 0;
    tq_set_base();
}
// at a frame's end, before its list is ready and its sprites are set
static void tq_frame(void) {
    if (!gb.lcd_on) {
        if (gbv_tq_on) { tq_flush(); gbv_tq_on = 0; }
        tq_left = 0;
        gbv_pw_last = 0;
        return;
    }
    if (gbv_pw_last) {
        // is it a pattern of a sprite on the screen (the last frame's)?
        uint16_t t = (gbv_pw_last - 0x8000) >> 4;
        const uint16_t *s = (const uint16_t*) spr_front;
        for (uint8_t n = inportb(WS_SPR_COUNT_PORT); n; n--, s += 2)
            if ((*s & 0x1FF) == t) { tq_left = TQ_FRAMES; break; }
        // or of one the program has just put there? (Donkey Kong Land
        // draws Kong's next picture in the tiles that are not shown and
        // then points his sprites at them: by the last frame's sprites
        // alone the patterns were kept late only when a picture happened
        // to be drawn over the one shown - patch 177. Two tiles at a
        // time: a sprite of 16 lines is two.)
        if (t < 256) {
            const uint8_t *o = gb_oam;
            for (uint8_t n = 40; n; n--, o += 4)
                if (!((o[2] ^ (uint8_t) t) & 0xFE) && (uint8_t) (o[0] - 1) < 159) { tq_left = TQ_FRAMES; break; }
        }
        gbv_pw_last = 0;
    }
    if (tq_left) {
        // (gbcswan: never kept late, gb_map.h)
        // (and they stay late until the screen is turned off: with an end
        // after some frames, the first picture drawn after it was broken)
    }
    tq_mark = tq_pend;
}

// the menu open (gb_main.c): the screen is the menu's, the lists wait
volatile uint8_t gbv_menu;
uint8_t gbv_fps_only;
uint8_t gbv_fs_mode;                // (frameskip: fs_skip, below)
static uint8_t fs_run, fs_max;
// the REFRESH and SCREEN a list was made for (refresh_split then): one made
// before a change of either is not followed after its first entry - its
// marks' lines are another frame's. gbswan's patch 455 on the console: 50 HZ then 60
// HZ with SCREEN: IPS, a list for 81 lines waiting to be shown - the short
// run was ended at line 40 and the mark that ends it was at line 80, never
// met: no line 144 again, no vertical blank, the plugin stopped
static uint8_t made_split;
static volatile uint8_t shown_split;

void gb_vblank_irq(void) {
    gbv_vblanks++;
    phase_n[gb_phase]++;
    line_base += refresh_lines;
    if (gbv_menu) {
        ws_int_ack(WS_INT_ACK_VBLANK | WS_INT_ACK_LINE_MATCH);
        return;
    }
    if (spr_late_n && spr_late_due == 1) spr_late_do();
    if (list_ready) {
        uint16_t t = list_shown;
        list_shown = list_made;
        list_made = t;
        list_ready = 0;
        shown_split = made_split;
        if (spr_made) {
            uint16_t b = spr_front;
            spr_front = gbv_spr_back;
            gbv_spr_back = b;
            spr_front_n = spr_made_n;
            spr_made = 0;
            spr_late_due = 1;
            memcpy(SPR_FRONT, spr_shown, sizeof(spr_shown));
        }
        if (tq_mark) {
            tq_apply(tq_mark);
            tq_mark = 0;
        }
    }
    outportb(WS_SPR_BASE_PORT, spr_front >> 9);
    outportb(WS_SPR_COUNT_PORT, spr_front_n);
    const uint8_t __far *l = MK_FP(GB_LIST_SEG, list_shown);
    if (refresh_split) {
        // (B is next: the sprites drawn for it are the ones shown outside
        // the sprite window, and nothing is inside it - ips_sprites)
        gbv_ips_step = 0;
        outportb(WS_SPR_WIN_X1_PORT, 0xFF);
        outportb(WS_SPR_WIN_X2_PORT, 0xFF);
    }
    outportb(0x12, l[1]);
    outportb(0x13, l[2]);
    outportb(0x07, l[3]);
    outportb(0x00, l[4]);
    outportb(0x10, l[5]);
    outportb(0x11, l[6]);
    outportb(0x0A, l[7]);
    WS_DISPLAY_COLOR_MEM(0)[0] = *(const uint16_t __far*) (l + 8);
    WS_DISPLAY_COLOR_MEM(4)[1] = *(const uint16_t __far*) (l + 10);
    WS_DISPLAY_COLOR_MEM(4)[2] = *(const uint16_t __far*) (l + 12);
    WS_DISPLAY_COLOR_MEM(4)[3] = *(const uint16_t __far*) (l + 14);
    // (the Color's palettes changed in the picture, as they are at its
    // first line: cpe)
    // (line 0, which no other entry has: the list's last one is only
    // its FFh, over what an older list had there)
    l += 16;
    while (!l[0] && l[9] == 0xFE) {
        uint16_t *w = (uint16_t*) *(const uint16_t __far*) (l + 2);
        if (l[1] & 1) w[8] = *(const uint16_t __far*) (l + 4);
        w[1] = *(const uint16_t __far*) (l + 6);
        w[2] = *(const uint16_t __far*) (l + 10);
        w[3] = *(const uint16_t __far*) (l + 12);
        l += 16;
    }
    gbv_split_ptr = FP_OFF(l);
    // (a list for two runs has bit 7 set in the lines of its two marks)
    outportb(WS_DISPLAY_LINE_IRQ_PORT, shown_split != refresh_split ? 0xFF : refresh_split && l[0] != 0xFF ? l[0] & 0x7F : l[0]);
    ws_int_ack(WS_INT_ACK_VBLANK | WS_INT_ACK_LINE_MATCH);
}

// The video memory (gb_map.h; gb_drc_asm.s vram_rd, vram_pat_wr,
// vram_map_wr do the same): off = the Game Boy's address - 8000h
uint8_t gbv_map88[2];           // by map: 1 numbered for the patterns from 8800h, 2 by row (ROW88)
static uint16_t cgb_p4[4];      // (the Color: the backdrop, the background's palette 4's colors 1-3, for the lists)
uint16_t gbv_renumbers;
static uint16_t *map2(uint8_t m) { return (uint16_t*) (m ? GB_MAP2B : GB_MAP2); }
// (the Color's bank 1, VBK: gb_map.h)
// The maps' entries a DMA writes (the Color: gbf_hw.c gbc_dma) and
// changes wait in GB_MPEND, by blocks of 8, and are put in their place
// when both banks have written them (the tile numbers and the
// attributes), at the Game Boy's line 0, or before the maps are read or
// written another way (here; gb_drc_asm.s vram_rd, vram_map_wr). A
// program that writes the numbers and then the attributes by two DMAs in
// its vertical blank had the new numbers shown with the old attributes -
// another bank's tiles - for the WS lines in between, which at its speed
// can be most of a WS frame (Shantae: its File Select's title, and the
// whole screen's 360 entries when File Select comes in: 54 blocks)
uint8_t gbv_mp_n;                   // (the blocks waiting; gb_drc_asm.s mp_flush)
#define MP_BLK ((uint8_t*) GB_MP_BLK)
#define MP_MASK ((uint8_t*) GB_MP_MASK)
#define MP_BITS ((uint8_t*) GB_MP_BITS)
// 16 bytes from s to d (memcpy's call was most of the time here)
static inline void mp_cp16(uint16_t d, uint16_t s) {
    uint16_t n = 8;
    // (DS too: the compiler may have it in use as a plain register)
    __asm__ volatile ("push %%ds\n\tpush %%es\n\tpush %%ss\n\tpop %%ds\n\tpush %%ss\n\tpop %%es\n\tcld\n\trep movsw\n\tpop %%es\n\tpop %%ds"
        : "+D" (d), "+S" (s), "+c" (n) : : "memory");
}
static uint8_t mp_blk_of(uint16_t e) { return (((e - GB_MAP2) >> 4) & 0x7F) | (e >= GB_MAP2B ? 0x80 : 0); }
static uint16_t mp_dst(uint8_t b) { return (b & 0x80 ? GB_MAP2B : GB_MAP2) + (b & 0x7F) * 16; }
// place i's block put in the map, the last place's moved into i
static void mp_put(uint8_t i) {
    uint8_t b = MP_BLK[i];
    *(uint16_t*) GB_DSH_OK = 0;     // (patch 601: a map's entries written, gb_map.h)
    mp_cp16(mp_dst(b), GB_MPEND + i * 16);
    MP_BITS[b >> 3] &= ~(1 << (b & 7));
    uint8_t l = --gbv_mp_n;
    if (i != l) {
        mp_cp16(GB_MPEND + i * 16, GB_MPEND + l * 16);
        MP_BLK[i] = MP_BLK[l];
        MP_MASK[i] = MP_MASK[l];
    }
}
void gbv_mp_flush(void) {
    if (gbv_mp_n) *(uint16_t*) GB_DSH_OK = 0;       // (patch 601)
    for (uint8_t i = 0; i < gbv_mp_n; i++) mp_cp16(mp_dst(MP_BLK[i]), GB_MPEND + i * 16);
    gbv_mp_n = 0;
    memset(MP_BITS, 0, 32);
}
// where a DMA writes the 8 entries from e (a map's place, a block's
// start) when they wait already, else 0
uint16_t gbv_mp_in(uint16_t e) {
    uint8_t b = mp_blk_of(e);
    for (uint8_t i = 0; i < gbv_mp_n; i++)
        if (MP_BLK[i] == b) {
            MP_MASK[i] |= 1 << gbc_vbk;
            return GB_MPEND + i * 16;
        }
    return 0;
}
// ... made to wait (gbf_hw.c: a DMA that changes them); 0 if no room
uint16_t gbv_mp_at(uint16_t e) {
    if (gbv_mp_n == GB_MPEND_N) return 0;
    uint8_t i = gbv_mp_n++, b = mp_blk_of(e);
    MP_BLK[i] = b;
    MP_BITS[b >> 3] |= 1 << (b & 7);
    MP_MASK[i] = 1 << gbc_vbk;
    mp_cp16(GB_MPEND + i * 16, e);
    return GB_MPEND + i * 16;
}
// a DMA to the maps done: the blocks both banks have written are shown
void gbv_mp_dma_end(void) {
    for (uint8_t i = gbv_mp_n; i--; )
        if (MP_MASK[i] == 3) mp_put(i);
}
// (patch 499) The Color's background-over-sprites bit, a map's attribute
// bit 7: Wario Land 3's rocks, which Wario walks behind - he was drawn over
// them (Gio, the console). A WS map entry has no bit left for it (ten of
// tile, the palette, the flips), so it is a bit an entry in GB_BGPRI
// (gb_map.h), kept by everything that writes a map's attributes:
// gbv_vram_put, gb_drc_asm.s vram_map_wr, the DMA (gbf_hw.c, gb_asm.s
// gbc_dma_pri). gbv_pri_any: a bit was set since the last look
// (pri_sprites) in map 9800h (bit 0), in 9C00h (bit 1).
#define BGPRI ((uint8_t*) GB_BGPRI)
uint8_t gbv_pri_any;
uint8_t gbv_vram_get(uint16_t off) {
    if (off < 0x1800) return *(const uint8_t*) (GB_TILES + (gbc_vbk ? 0x4000 : 0) + off * 2 - (off & 1));
    gbv_mp_flush();
    off -= 0x1800;
    uint16_t e = map2(off >= 0x400)[off & 0x3FF];
    if (!gbc_vbk) return (uint8_t) e;
    uint8_t h = e >> 8;
    // (the priority bit: GB_BGPRI, off >> 3 is the map's 128 bytes and bit 7 the map)
    return ((h >> 1) & 0x67) | ((h >> 2) & 0x08)
        | (BGPRI[(off >> 3 & 0x7F) | (off & 0x400) >> 2] & (1 << (off & 7)) ? 0x80 : 0);
}
void gbv_vram_put(uint16_t off, uint8_t v) {
    if (off < 0x1800) {
        gbv_pat_dirty = 1;
        uint8_t *q = (uint8_t*) (GB_TILES + (gbc_vbk ? 0x4000 : 0) + off * 2 - (off & 1));
        *q = v;
        if (gb_cgb) {
            q = (uint8_t*) ((uint16_t) q & ~3);
            q[3] = ~(q[0] | q[1]);      // (the solid layer: plane 3)
        }
        return;
    }
    gbv_mp_flush();
    *(uint16_t*) GB_DSH_OK = 0;     // (patch 601)
    off -= 0x1800;
    uint8_t m = off >= 0x400;
    uint16_t *e = &map2(m)[off & 0x3FF];
    if (gbc_vbk) {
        *e = (*e & 0x01FF) | (uint16_t) ((v & 0x67) << 1 | (v & 0x08) << 2) << 8;
        uint8_t *q = &BGPRI[(off >> 3 & 0x7F) | (off & 0x400) >> 2];
        if (v & 0x80) { *q |= 1 << (off & 7); gbv_pri_any |= 1 << m; }
        else *q &= ~(1 << (off & 7));
        return;
    }
    *e = (*e & 0xFE00) | v | (v < 128 && ROW88[off >> 5] ? 0x100 : 0);
}
// The solid layer (the Color only): a background's pixel of color 0 is
// its palette's color 0, not clear (the WS's backdrop is one color for
// all). Each pattern's row has plane 3 = NOT (plane 0 OR plane 1): the
// pixels of color 0 are color 8 in the WS's 16, which is the Game Boy
// palette's color 0 (cgb_palettes). Kept by every write of a pattern
// (gb_drc.c pat_write, gb_drc_asm.s vram_pat_wr and copy_movs, gb_asm.s
// gbc_dma_pat, gbv_vram_put); the sprites' copies have planes 0 and 1 only
// (gbv_copy32), their color 0 stays clear. Made for every pattern here
void gbv_solid_all(void) {
    for (uint8_t b = 0; b < 2; b++) {
        uint8_t *q = (uint8_t*) GB_TILE(b ? 512 : 0);
        for (uint16_t i = 0; i < 384 * 8; i++, q += 4) q[3] = ~(q[0] | q[1]);
    }
}
void gbv_vram_clear(void) {
    gbv_pat_dirty = 1;
    memset((uint8_t*) GB_TILES, 0, 384 * 32);
    memset((uint8_t*) GB_TILE(512), 0, 384 * 32);
    if (gb_cgb) gbv_solid_all();
    gbv_mp_n = 0;
    memset(MP_BITS, 0, 32);
    memset(BGPRI, 0, 0x200);        // (GB_SPR_LBITS and GB_DSH_OK with them: gb_map.h)
    gbv_pri_any = 0;
    // (the rows' numbering, cleared with them: each map's own again)
    for (uint8_t m = 0; m < 2; m++) {
        if (gbv_map88[m] > 1) gbv_map88[m] = 0;
        memset(ROW88 + 32 * m, gbv_map88[m], 32);
    }
    // (the background's palette: the DMG's 4, the Color's from the attributes)
    uint16_t pal = gb_cgb ? 0 : 4 << 9;
    for (uint16_t i = 0; i < 0x400; i++) {
        map2(0)[i] = pal | (gbv_map88[0] ? 0x100 : 0);
        map2(1)[i] = pal | (gbv_map88[1] ? 0x100 : 0);
    }
}
// map m in the numbering n88 (1: the patterns from 8800h). Once a frame
// at most: a map shown both ways in the same frame (Race Drivin's status
// bar) keeps the first (gbv_renumbers counts the others) - numbering it
// again at every line was most of a frame's time
static uint8_t map_asked[2];        // (make_list: 0 none yet this frame, else 1 + the numbering)
// (patch 603) n rows of map m from row r on (round the map's 32) in the
// numbering n88: those that are not. The entries a DMA made wait are in
// place first (the caller's gbv_mp_flush).
static void rows_number(uint8_t m, uint8_t r, uint8_t n, uint8_t n88) {
    uint8_t *f = ROW88 + 32 * m;
    for (; n; n--, r = (r + 1) & 31) {
        if (f[r] == n88) continue;
        f[r] = n88;
        uint16_t *e = map2(m) + 32 * r;
        for (uint8_t i = 0; i < 32; i++)
            if (!(e[i] & 0x80)) e[i] ^= 0x100;
    }
}
// (bit m: map m's rows are numbered by this frame's bands, bands_number)
static uint8_t map_rows;
static void map_number(uint8_t m, uint8_t n88) {
    if (map_rows & (1 << m)) return;
    if (map_asked[m] && map_asked[m] != n88 + 1) {
        gbv_renumbers++;
        return;
    }
    map_asked[m] = n88 + 1;
    if (gbv_map88[m] == n88) return;
    gbv_mp_flush();
    rows_number(m, 0, 32, n88);
    gbv_map88[m] = n88;
}
// (patch 603) A frame whose lines do not all have the same LCDC bit 4
// (raw_mix, gbv_reg): a map the background is shown from with both
// numberings has each of its rows numbered as the band of lines that
// shows it asks - the first band, for a row two of them show. Donkey
// Kong Country's game selection: LCDC 97h for the picture's top, 87h from
// a line on, one map; with one numbering a map, half of the screen's
// tiles were other patterns (Gio: its graphics are all wrong). The
// window's map is as map_number leaves it.
static uint8_t raw_mix;
static void bands_number(void) {
    uint8_t ask[2] = { 0, 0 };
    map_rows = 0;
    for (uint8_t i = 0; i < raw_n; i++) {
        uint8_t l = raw[i].lcdc, to = i + 1 < raw_n ? raw[i + 1].line : 144;
        if ((l & 0x80) && to > raw[i].line) ask[(l & 0x08) != 0] |= l & 0x10 ? 1 : 2;
    }
    for (uint8_t m = 0; m < 2; m++) {
        if (ask[m] != 3) continue;
        gbv_mp_flush();
        uint8_t done[4] = { 0, 0, 0, 0 };
        for (uint8_t i = 0; i < raw_n; i++) {
            const raw_t *s = &raw[i];
            uint8_t from = s->line, to = i + 1 < raw_n ? raw[i + 1].line : 144;
            if (to <= from || !(s->lcdc & 0x80) || ((s->lcdc & 0x08) != 0) != m) continue;
            uint8_t n88 = !(s->lcdc & 0x10);
            uint8_t r = (uint8_t) (from + s->scy) >> 3, r1 = (uint8_t) (to - 1 + s->scy) >> 3;
            for (;; r = (r + 1) & 31) {
                uint8_t b = 1 << (r & 7);
                if (!(done[r >> 3] & b)) {
                    done[r >> 3] |= b;
                    rows_number(m, r, 1, n88);
                } else if (ROW88[32 * m + r] != n88) gbv_renumbers++;
                if (r == r1) break;
            }
        }
        gbv_map88[m] = 2;
        map_rows |= 1 << m;
    }
}

void gbv_oam(void) {
}
// The OAM copied over (DMA) while the picture is being drawn. The frame's
// sprites are set from the OAM at the frame's end: a program that copies
// its sprites there at line 128 of every frame (Donkey Kong Land) had the
// sprites of the frame to come on a picture whose patterns are this
// frame's - the coin of its "Select Game", turning, was in pieces for a
// frame at every step. What the OAM was before the frame's first such
// copy is kept (9D00h) and is what the sprites are set from.
#define OAM_KEPT ((uint8_t*) GB_OAM_KEPT)   // (gb_map.h: where gbv_oam_hi points the OAM's reads)
uint8_t gbv_oam_hi;             // (gb_asm.s, gbv_sprites_asm: FFh, the OAM kept; 0, the OAM)
static uint8_t oam_kept;
void gbv_oam_mid(void) {
    if (oam_kept) return;
    memcpy(OAM_KEPT, gb_oam, 0xA0);
    oam_kept = 1;
}

static void raw_first(void) {
    raw[0].line = 0;
    raw[0].lcdc = gb_io[GB_LCDC];
    raw[0].scx = gb_io[GB_SCX];
    raw[0].scy = gb_io[GB_SCY];
    raw[0].wy = gb_io[GB_WY];
    raw[0].wx = gb_io[GB_WX];
    raw[0].bgp = gb_io[GB_BGP];
    raw_n = 1;
    raw_mix = 0;
}

void gbv_reg(uint8_t reg, uint8_t v) {
    if (reg > GB_SCX && reg < GB_WY && reg != GB_BGP) return;   // (LY, LYC, DMA, the sprites' palettes: at the frame's end)
    uint8_t line = gbf_draw_line();
    if (line >= 144) return;                    // (after the last line: the next frame's start has it)
    raw_t *r = &raw[raw_n - 1];
    if (r->line != line && raw_n < RAW_MAX) {
        r[1] = r[0];
        r++;
        r->line = line;
        raw_n++;
    }
    switch (reg) {
    case GB_LCDC:
        r->lcdc = v;
        raw_mix |= (v ^ raw[0].lcdc) & 0x10;        // (patch 603: bands_number)
        break;
    case GB_SCX: r->scx = v; break;
    case GB_SCY: r->scy = v; break;
    case GB_WY: r->wy = v; break;
    case GB_BGP: r->bgp = v; break;
    default: r->wx = v; break;
    }
}

static uint8_t obp_valid;
/* the four shades, lightest first (patch 393): the menu's VIDEO > PALETTE
   picks one of these sets (12-bit, the WS's 0RGB) */
static const uint16_t __far shade_sets[GBV_PALETTES][4] = {
    { 0xFFF, 0xAAA, 0x555, 0x000 },     // GREY
    { 0x9B0, 0x8A0, 0x363, 0x030 },     // GREEN: the first Game Boy's screen
    { 0xCCA, 0x896, 0x453, 0x111 },     // POCKET: the Game Boy Pocket's
    { 0x0B8, 0x097, 0x064, 0x043 },     // LIGHT: the Game Boy Light's, lit
    { 0xEFD, 0x8C7, 0x365, 0x012 },     // SOFT: a paler green
};
static uint16_t shades[4] = { 0xFFF, 0xAAA, 0x555, 0x000 };
uint8_t gbv_palette;
// the shades from the set n: the background's from the next frame's lists,
// the sprites' at the next frame (palettes())
void gbv_palette_set(uint8_t n) {
    if (n >= GBV_PALETTES) n = 0;
    gbv_palette = n;
    for (uint8_t i = 0; i < 4; i++) shades[i] = shade_sets[n][i];
    obp_valid = 0;
}

#define BASE_BORDER GB_BASE_SCR1    // (port 07h's low half: screen 1)
static uint16_t out;
// what: 0 the background, 1 the window from the left edge, 2 the window
// from further right (the background to its left), 3 the same with the
// window's cells put into screen 1's own map (make_list, the strip)
static void emit(uint8_t line, const raw_t *s, uint8_t what, uint8_t win_y) {
    uint8_t __far *o = LIST_W(out);
    // (the same line twice: the later one)
    if (out != list_made && o[-16] == (uint8_t) (line - 1)) o -= 16;
    uint8_t ctrl = CTRL_BASE;
    if (s->lcdc & 0x80) {
        // (the Color: LCDC bit 0 is the background's priority over the
        // sprites, not whether it is shown)
        if ((s->lcdc & 1) || gb_cgb) ctrl |= WS_DISPLAY_CTRL_SCR2_ENABLE;
        if (s->lcdc & 2) ctrl |= WS_DISPLAY_CTRL_SPR_ENABLE | WS_DISPLAY_CTRL_SPR_WIN_ENABLE;
    }
    // (port 07h's high half: the map of 9800h or 9C00h, numbered for
    // the patterns LCDC bit 4 says)
    uint8_t n88 = !(s->lcdc & 0x10), bgm = (s->lcdc & 0x08) != 0, wm = (s->lcdc & 0x40) != 0;
    if (what != 1) map_number(bgm, n88);
    if (what) map_number(wm, n88);
    uint8_t bg_base = bgm ? GB_BASE_9C00 : GB_BASE_9800, win_base = wm ? GB_BASE_9C00 : GB_BASE_9800;
    o[0] = line - 1;        // (set a line early: it shows from the next)
    o[5] = 0;
    o[6] = 0;
    o[7] = GB_X0 + 159;
    if (what == 1) {
        o[1] = (uint8_t) (7 - GB_X0) - s->wx;
        o[2] = win_y - line;
        o[3] = win_base | BASE_BORDER;
    } else {
        o[1] = s->scx - GB_X0;
        o[2] = s->scy;
        o[3] = bg_base | BASE_BORDER;
        if (what == 2) {
            o[3] = bg_base | win_base >> 4;
            o[5] = (uint8_t) (7 - GB_X0) - s->wx;
            o[6] = win_y - line;
            o[7] = GB_X0 + s->wx - 8;
        } else if (what == 3) {
            o[7] = GB_X0 + s->wx - 8;
        }
    }
    o[4] = ctrl;
    // the background's palette from this line: color 0's shade (the
    // backdrop's), then colors 1-3
    uint16_t __far *c = (uint16_t __far*) (o + 8);
    for (uint8_t i = 0; i < 4; i++)
        c[i] = gb_cgb ? cgb_p4[i] : shades[(s->bgp >> (i * 2)) & 3];
    out = FP_OFF(o) + 16;
}

// the frame's changes as the interrupts' list
// A window to the right of the background on the same lines, when it is
// a whole number of cells from the left edge and from the top and stays
// as it is to the picture's end (a status panel at the side: Tobu Tobu
// Girl's): its cells are copied into screen 1's own map, where they are
// on the Game Boy's screen, and the background on screen 2 is cut at the
// window's edge. Screen 1 stays as it is otherwise: black at the sides,
// clear to the left of the panel - what == 2 shows the window's whole map
// there, through the background's color 0 and at the sides.
// strip_*: the cells now in screen 1's map (strip_n columns from strip_c,
// from the row strip_r down; strip_n 0: none), strip_ok: this frame's
// list is being made that way; strip_bad: tried, and the window was not
// the same all the way.
static uint8_t strip_c, strip_r, strip_n, strip_ok, strip_bad;
static uint8_t strip_wx, strip_lcdc, strip_top;
// (patch 567) The panel may end before the picture does, where a row of
// cells ends and for good: Metal Gear Solid's is on lines 0-135, and the
// last 8 lines are a bar of the background with the window moved off the
// screen. It was "not a strip" then: screen 1 showed the window's whole
// map, over the black at the sides and over what the plugin writes there
// (its menu, the profiler's column). strip_end: the line this frame's
// window ends at (0: at the picture's end); strip_e: the row the cells
// now in screen 1's map end before.
static uint8_t strip_end, strip_e;
__attribute__((noinline)) static void strip_clear(void) {
    for (uint8_t r = strip_r; r < 18; r++)
        for (uint8_t c = strip_c; c < strip_c + strip_n; c++)
            SCR1[r * 32 + c] = GB_CLEAR_TILE | (4 << 9);
    strip_n = 0;
}
__attribute__((noinline)) static void strip_put(void) {
    uint8_t c0 = 4 + ((strip_wx - 7) >> 3), n = 24 - c0, r0 = strip_top >> 3;
    uint8_t r1 = strip_end ? strip_end >> 3 : 18;
    if (strip_n && (strip_c != c0 || strip_r != r0 || strip_e != r1)) strip_clear();
    const uint16_t *m = map2(strip_lcdc & 0x40 ? 1 : 0);
    for (uint8_t r = r0; r < r1; r++)
        for (uint8_t c = 0; c < n; c++)
            SCR1[r * 32 + c0 + c] = m[(r - r0) * 32 + c];
    strip_c = c0; strip_r = r0; strip_n = n; strip_e = r1;
}
/* ---- the frame in two runs: the list (refresh.h, GB-IPS.md; as gbswan's) ----
   An entry is done at WonderSwan line L and shows from the picture's row
   L + 1. B's lines are the picture's rows 0 to n - 1 and A's lines 0 to
   143 - n its rows n to 143: the entries up to line n - 2 stay; the one
   for row n is done at B's last line and those after it at A's lines,
   their line less n, all of these with the screens' Y scroll n more. Two
   entries are marked (bit 7 of the line, gb_line_entry_ips) and always
   there: B's line 1 (port 16h: the run ends at line n - 1) and B's last
   line (the sprite window for A's sprites, port 16h back to 158; a whole
   entry). Called with the lists' window open (make_list). */
static void ips_put(uint8_t line, uint8_t whole) {
    uint8_t __far *p = LIST_W(list_made) + 16;
    uint8_t st[16];
    _fmemcpy(st, LIST_W(list_made), 16);
    for (; p[0] != 0xFF && p[0] < line; p += 16) {
        if (p[9] == 0xFF) { st[1] = p[1]; st[2] = p[2]; }
        else _fmemcpy(st, p, 16);
    }
    if (p[0] == line) {
        if (whole && p[9] == 0xFF) {    // (only the scroll: made whole)
            st[1] = p[1]; st[2] = p[2];
            _fmemcpy(p, st, 16);
            p[0] = line;
        }
        return;
    }
    _fmemmove(p + 16, p, out - FP_OFF(p) + 1);
    out += 16;
    _fmemcpy(p, st, 16);
    p[0] = line;
    if (!whole) p[9] = 0xFF;
}
static void ips_list(void) {
    uint8_t n = refresh_split;
    ips_put(1, 0);
    ips_put(n - 1, 1);
    for (uint8_t __far *p = LIST_W(list_made) + 16; p[0] != 0xFF; p += 16) {
        uint8_t l = p[0];
        if (l >= n - 1) {
            p[2] += n;
            if (p[9] != 0xFF) p[6] += n;
            if (l >= n) l -= n;
        }
        if (p[0] == 1 || p[0] == n - 1) l |= 0x80;
        p[0] = l;
    }
}

/* ---- the Color's palettes changed in the middle of the picture (patch 506) ----
   The palettes were made the WS's once a frame, at its end: a palette
   written while the picture is drawn showed everywhere as it was last
   (Donkey Kong Country's title sets one or more at 9 lines of every
   frame, from the STAT interrupt: its logo had the colors of the scene
   below it). Now a byte about to change at a line of the picture
   (gbv_cpal_touch: gbf_hw.c, gb_drc_asm.s) opens a change of its palette
   at that line; the change is closed with the palette's colors as they are
   when the palette is next changed at another line, or at the frame's end
   (cpe), and a palette's first change of the frame keeps its colors
   before it, the first line's (cpe_base). make_list puts them in the
   list as entries of their own (FEh in byte 9): after the first entry
   one for each palette with its colors at the first line, which the
   vertical blank interrupt sets at every WS frame, then the changes at
   their lines, which the line interrupt sets (gb_asm.s). Such a palette
   is then the list's: cgb_palettes leaves it alone, also in the frame
   after its last change. A change is set at its own line, not a line
   early as the scroll: the WS reads its palettes as it draws.
   Not with the frame in two runs (refresh_split): as before there. */
typedef struct { uint8_t line, pal; uint16_t c[4]; } cpe_t;
#define cpe ((cpe_t*) GB_CPE)
#define cpe_base ((uint16_t (*)[4]) GB_CPE_BASE)
#define cpe_pend ((uint8_t*) GB_CPE_PEND)
uint8_t gbv_cpe_n;              // the frame's changes closed (GB_CPE_N + 1: too many, none are shown - gb_drc_asm.s asks no more)
#define cpe_n gbv_cpe_n
static uint8_t cpe_fix;         // frames the palettes are still to be made again whole
static uint16_t cpe_mask;       // by palette (0-7 the background's, 8-15 the sprites'): changed in this frame's picture
static uint16_t cpe_was;        // ... in the frame before
static uint16_t cpe_list;       // the palettes the list made last sets itself
static uint16_t cgb_col(const uint8_t *p);
static void cpe_cols(uint8_t p, uint16_t *c) {
    const uint8_t *s = p < 8 ? gbc_bcp + p * 8 : gbc_ocp + (p - 8) * 8;
    for (uint8_t i = 0; i < 4; i++) c[i] = cgb_col(s + i * 2);
}
static void cpe_close(uint8_t p) {
    if (cpe_n < GB_CPE_N) {
        cpe_t *e = &cpe[cpe_n++];
        e->line = cpe_pend[p];
        e->pal = p;
        cpe_cols(p, e->c);
    } else {
        cpe_n = GB_CPE_N + 1;
    }
    cpe_pend[p] = 0;
}
// a byte of palette p is about to change, and shows from that line (0:
// from the next frame's first)
void gbv_cpal_touch(uint8_t p, uint8_t line) {
    if (cpe_pend[p] == line || cpe_n > GB_CPE_N) return;
    if (cpe_pend[p]) cpe_close(p);
    if (!line) return;
    if (!(cpe_mask & (1u << p))) {
        cpe_cols(p, cpe_base[p]);
        cpe_mask |= 1u << p;
    }
    cpe_pend[p] = line;
}
static void cpe_reset(void) {
    cpe_n = 0;
    cpe_mask = 0;
    memset(cpe_pend, 0, 16);
}
static void cpe_put(uint8_t __far *o, uint8_t line, uint8_t p, const uint16_t *c, uint8_t first) {
    o[0] = line;
    o[1] = (p < 8) | first << 1;    // (bit 0: color 0 too, as its palette's color 8 - the solid layer; bit 1: the vertical blank's)
    *(uint16_t __far*) (o + 2) = 0xFE00 + ((uint16_t) p << 5);
    *(uint16_t __far*) (o + 4) = c[0];
    *(uint16_t __far*) (o + 6) = c[1];
    o[8] = 0;
    o[9] = 0xFE;
    *(uint16_t __far*) (o + 10) = c[2];
    *(uint16_t __far*) (o + 12) = c[3];
    *(uint16_t __far*) (o + 14) = 0;
}
// the frame's changes into the list just made (its window open, out its
// end): returns the palettes the list sets
static uint16_t cpe_merge(void) {
    uint16_t all = cpe_mask | cpe_was;
    if (!all) return 0;         // (most frames of most games)
    for (uint8_t p = 0; p < 16; p++)
        if (cpe_pend[p]) cpe_close(p);
    uint8_t ne = cpe_n, nb = 0;
    uint16_t n0 = (out - list_made) >> 4;
    for (uint8_t p = 0; p < 16; p++)
        if (all & (1u << p)) nb++;
    // (a list has room for 320 entries with the last)
    if (refresh_split || ne > GB_CPE_N || n0 + nb + ne > 318) {
        // (palettes the list before set are made again here, twice: that
        // list is shown until the next vertical blank)
        cpe_fix = 2;
        cpe_was = 0;
        return 0;
    }
    // (by line: they were closed nearly in order)
    for (uint8_t i = 1; i < ne; i++) {
        if (cpe[i - 1].line <= cpe[i].line) continue;
        cpe_t t = cpe[i];
        uint8_t j = i;
        for (; j && cpe[j - 1].line > t.line; j--) cpe[j] = cpe[j - 1];
        cpe[j] = t;
    }
    // from the end: the list's entries and the changes by line, a change
    // after the list's entry of the same line; the first entry stays
    uint8_t __far *l0 = LIST_W(list_made);
    uint16_t r = n0, w = n0 + nb + ne;
    uint8_t e = ne;
    while (e || r > 1) {
        uint8_t __far *d = l0 + ((w - 1) << 4);
        if (e && (r <= 1 || cpe[e - 1].line >= l0[(r - 1) << 4])) {
            e--;
            cpe_put(d, cpe[e].line, cpe[e].pal, cpe[e].c, 0);
        } else {
            r--;
            if (w - 1 != r) _fmemcpy(d, l0 + (r << 4), 16);
        }
        w--;
    }
    // each palette's colors at the first line: a palette with no change
    // in this frame as it is now
    uint8_t __far *o = l0 + 16;
    uint16_t c4[4];
    cpe_cols(4, c4);
    for (uint8_t p = 0; p < 16; p++) {
        if (!(all & (1u << p))) continue;
        uint16_t now[4];
        const uint16_t *c = cpe_base[p];
        if (!(cpe_mask & (1u << p))) { cpe_cols(p, now); c = now; }
        cpe_put(o, 0, p, c, 1);
        if (p == 4) { c4[1] = c[1]; c4[2] = c[2]; c4[3] = c[3]; }
        o += 16;
    }
    out += (uint16_t) (nb + ne) << 4;
    // (a whole entry sets the background's palette 4's colors 1-3, the
    // Game Boy's own palette there: as that palette is at the entry's line)
    if (all & 0x10) {
        for (o = l0; FP_OFF(o) != out; o += 16) {
            if (o[9] == 0xFE) {
                if (*(uint16_t __far*) (o + 2) == 0xFE80) {
                    c4[1] = *(uint16_t __far*) (o + 6);
                    c4[2] = *(uint16_t __far*) (o + 10);
                    c4[3] = *(uint16_t __far*) (o + 12);
                }
            } else if (o[9] != 0xFF) {
                *(uint16_t __far*) (o + 10) = c4[1];
                *(uint16_t __far*) (o + 12) = c4[2];
                *(uint16_t __far*) (o + 14) = c4[3];
            }
        }
    }
    cpe_was = cpe_mask;
    return all;
}

static void make_list(void) {
    strip_ok = 0;
    strip_bad = 0;
    gbd_lin_open(GB_LIST_SEG);
    map_asked[0] = map_asked[1] = 0;
    map_rows = 0;
    if (raw_mix) bands_number();
again:
    out = list_made;
    strip_end = 0;
    uint8_t win_at = 0xFF;      // the line WY was met at
    uint8_t win_y = 0;          // the window's own line counter
    bool plain = false;         // the entry before: the background alone
    for (uint8_t i = 0; i < raw_n; i++) {
        const raw_t *s = &raw[i];
        uint8_t from = s->line, to = i + 1 < raw_n ? raw[i + 1].line : 144;
        if (win_at == 0xFF && s->wy >= from && s->wy < to) win_at = s->wy;
        // (the Color: LCDC bit 0 is the background's priority, the window
        // is shown without it - Toki Tori's story, the window at the top)
        bool shown = (s->lcdc & 0x21) == (gb_cgb ? 0x20 : 0x21) ? 1
                     : (s->lcdc & 0x21) == 0x21;
        shown = shown && s->wx < 167 && win_at != 0xFF;
        if (!shown) {
            if (strip_ok && !strip_end) {
                // (the window gone before the picture's end: a shorter
                // strip if a row of cells ends here - and it stays gone,
                // below - else not a strip)
                if (from & 7) {
                    strip_bad = 1;
                    strip_ok = 0;
                    goto again;
                }
                strip_end = from;
            }
            if (plain && s->lcdc == s[-1].lcdc && s->bgp == s[-1].bgp) {
                // Only the scroll has changed (a wave: ZAS's logo, a
                // change at every line): a short entry, the line and
                // screen 2's scroll, marked by FFh in the first color's
                // high byte (a color is 0FFFh at most). The interrupt
                // then sets those two ports and nothing else. (Until
                // patch 168 every entry was a whole one: 144 of them
                // made each frame, eleven ports and colors set at each
                // line of every WonderSwan frame.)
                uint8_t __far *o = LIST_W(out);
                o[0] = from - 1;
                o[1] = s->scx - GB_X0;
                o[2] = s->scy;
                o[9] = 0xFF;
                out += 16;
                continue;
            }
            emit(from, s, 0, 0);
            plain = true;
        } else {
            if (strip_ok && strip_end) {
                // (the window back after the strip's end: not a strip)
                strip_bad = 1;
                strip_ok = 0;
                goto again;
            }
            plain = false;
            uint8_t w = win_at > from ? win_at : from;
            if (w > from) emit(from, s, 0, 0);
            uint8_t what = s->wx > 7 ? 2 : 1;
            if (what == 2 && !strip_bad) {
                if (!strip_ok) {
                    // (the first lines of the window: is it a strip?)
                    if (!((s->wx - 7) & 7) && !(w & 7) && win_y == 0 && s->wx < 160) {
                        strip_ok = 1;
                        strip_wx = s->wx; strip_lcdc = s->lcdc & 0x50; strip_top = w;
                    } else {
                        strip_bad = 1;
                    }
                } else if (s->wx != strip_wx || (s->lcdc & 0x50) != strip_lcdc) {
                    strip_bad = 1;
                    strip_ok = 0;
                    goto again;
                }
                if (strip_ok) what = 3;
            } else if (strip_ok) {
                // (the window from the left edge further down: not a strip)
                strip_bad = 1;
                strip_ok = 0;
                goto again;
            }
            emit(w, s, what, win_y);
            win_y += to - w;
        }
    }
    cpe_list = gb_cgb ? cpe_merge() : 0;
    LIST_W(out)[0] = 0xFF;
    if (refresh_split) ips_list();
    made_split = refresh_split;
    gbd_lin_close();
    gbd_lists_made(list_made, out - list_made + 16);    // (an image's regions: gb_drc.c)
    if (strip_ok) strip_put();
    else if (strip_n) strip_clear();
}

// the sprites' palettes (the background's is in the lists: it may change
// at a line)
static uint8_t last_obp0, last_obp1;
// The Color's palettes (gbf_hw.c: gbc_bcp, gbc_ocp, as written), its
// 15 bits of color as the WS's 12: the background's 8 as WS palettes 0-7,
// the sprites' as 8-15, colors 1-3 (0 is clear on the WS); the background's
// color 0 as color 8 of its WS palette, the solid layer (gbv_solid_all).
// Once a frame, at its end; a palette changed in the middle of the
// picture is the lists' (cpe, above; patch 506).
// (gbv_lcd_raw 0: through the Color's screen's colors, gb_lcd_colors.h;
// 1: as written)
uint8_t gbv_lcd_raw;
static uint16_t cgb_col(const uint8_t *p) {
    uint16_t c = (p[0] | (uint16_t) p[1] << 8) & 0x7FFF;
    if (gbv_lcd_raw)
        return ((c >> 1) & 0xF) << 8 | ((c >> 6) & 0xF) << 4 | ((c >> 11) & 0xF);
    // (the colors made last, patch 506: a program that sets its palettes
    // again every frame, or at lines of every frame, sets the same few)
    uint8_t lo = p[0], hi = p[1] & 0x7F;
    uint16_t *k = (uint16_t*) GB_CPE_CC + ((uint8_t) (lo ^ (lo >> 3) ^ hi ^ (hi << 2)) & (GB_CPE_CC_N - 1)) * 2;
    if (k[0] == (c | 0x8000)) return k[1];
    uint8_t r = c & 31, g = (c >> 5) & 31, b = (c >> 10) & 31;
    uint16_t w = 0;
    for (uint8_t i = 0; i < 3; i++) {
        int16_t s = lcd_mix[i][0][r] + lcd_mix[i][1][g] + lcd_mix[i][2][b];
        if (s < 0) s = 0;
        else if (s > LCD_MIX_MAX) s = LCD_MIX_MAX;
        w = w << 4 | lcd_out[(uint16_t) s >> 1];
    }
    k[0] = c | 0x8000;
    k[1] = w;
    return w;
}
// VIDEO > COLOR FIX: the Color's palettes made again at the frame's end
void gbv_lcd_raw_set(uint8_t off) {
    gbv_lcd_raw = off ? 1 : 0;
    memset((uint8_t*) GB_CPE_CC, 0, GB_CPE_CC_N * 4);
    gbc_pal_dirty = 3;
    cpe_fix = 2;
}
static uint8_t cgb_bd;          // the background's palette whose color 0 is the backdrop (cgb_backdrop)
static void cgb_palettes(void) {
    // (cpe: after a list that set palettes itself and is not followed by
    // one that does)
    if (cpe_fix) {
        cpe_fix--;
        gbc_pal_dirty = 3;
    }
    // (the palettes the list just made sets: not here)
    uint16_t held = cpe_list;
    if (gbc_pal_dirty & 1) {
        for (uint8_t p = 0; p < 8; p++)
        {
            if (held & (1u << p)) continue;
            for (uint8_t i = 1; i < 4; i++)
                WS_DISPLAY_COLOR_MEM(p)[i] = cgb_col(gbc_bcp + p * 8 + i * 2);
            WS_DISPLAY_COLOR_MEM(p)[8] = cgb_col(gbc_bcp + p * 8);     // (the solid layer)
        }
        for (uint8_t i = 0; i < 4; i++)
            cgb_p4[i] = cgb_col(gbc_bcp + (i ? 4 * 8 + i * 2 : cgb_bd * 8));
    }
    if (gbc_pal_dirty & 2)
        for (uint8_t p = 0; p < 8; p++) {
            if (held & (0x100u << p)) continue;
            for (uint8_t i = 1; i < 4; i++)
                WS_DISPLAY_COLOR_MEM(8 + p)[i] = cgb_col(gbc_ocp + p * 8 + i * 2);
        }
    gbc_pal_dirty = 0;
}

// The backdrop (what the WS shows where a background's pixel is color 0:
// in its 4 bits a pixel mode color 0 is clear in every palette) as the
// color 0 of the palette nine tenths of the cells on the screen use, or
// palette 0's, looked at every 8 frames: the Game Boy Color's color 0 is
// each palette's own. Toki Tori's
// credits, all in palette 7: shown with palette 0's color 0, black,
// around every letter. Since the solid layer (patch 423) the background's
// colors 0 are its palettes' own: the backdrop is seen only where the
// background is not shown
static void cgb_backdrop(void) {
    static uint8_t n;
    if (++n & 7) return;
    uint8_t lcdc = gb_io[GB_LCDC];
    const uint16_t *m = map2(lcdc & 0x08 ? 1 : 0);
    uint8_t r0 = gb_io[GB_SCY] >> 3, c0 = gb_io[GB_SCX] >> 3;
    uint8_t cnt[8];
    memset(cnt, 0, sizeof(cnt));
    for (uint8_t r = 0; r < 18; r++) {
        const uint16_t *row = m + ((r0 + r) & 31) * 32;
        for (uint8_t c = 0; c < 20; c += 2) cnt[(row[(c0 + c) & 31] >> 9) & 7]++;
    }
    uint8_t best = 0;
    for (uint8_t p = 1; p < 8; p++) if (cnt[p] > cnt[best]) best = p;
    // (only a screen nearly all in one palette: with several, palette 0's
    // as before - Toki Tori's title, its letters in one palette's color 0
    // and its language box's text in another's)
    if (cnt[best] < 18 * 10 * 9 / 10) best = 0;
    // (the WS's backdrop stays palette 0's color 0, which the lists set
    // from cgb_p4[0]: the other palettes' colors 0 are never written)
    if (best != cgb_bd) {
        cgb_bd = best;
        cgb_p4[0] = cgb_col(gbc_bcp + best * 8);
    }
}
static void palettes(void) {
    if (gb_cgb) {
        cgb_palettes();
        cgb_backdrop();
        return;
    }
    uint8_t p;
    p = gb_io[GB_OBP0];
    if (!obp_valid || p != last_obp0) {
        last_obp0 = p;
        for (uint8_t i = 1; i < 4; i++)
            WS_DISPLAY_COLOR_MEM(12)[i] = shades[(p >> (i * 2)) & 3];
    }
    p = gb_io[GB_OBP1];
    if (!obp_valid || p != last_obp1) {
        last_obp1 = p;
        for (uint8_t i = 1; i < 4; i++)
            WS_DISPLAY_COLOR_MEM(13)[i] = shades[(p >> (i * 2)) & 3];
    }
    obp_valid = 1;
}

// the Game Boy's sprites as the WonderSwan's: leftmost first (the same X:
// OAM order), which is who covers whom on the DMG. In assembly
/* ---- the frame in two runs: the sprites (refresh.h, GB-IPS.md) ----
   As gbswan's: the WonderSwan takes the table once a frame and both runs
   draw from it, so a sprite is there once for each run it is seen in -
   for B as it is, marked "outside the sprite window"; for A n lines
   higher, "inside" - and the window is nothing in B and the Game Boy's
   picture in A. B's sprites are not cut at the picture's sides, and here
   nothing covers them there: the Color uses every sprite palette, none
   is left to make black. 128 sprites at most: the last are left out. */
#define IPS_KEEP ((uint8_t*) GB_MENU_KEEP)      // (the menu's, gb_main.c: free while the game runs)
static uint8_t ips_sprites(uint8_t *tab, uint8_t n) {
    uint8_t split = refresh_split;
    memcpy(IPS_KEEP, tab, (uint16_t) n * 4);
    const uint8_t *s = IPS_KEEP;
    uint8_t *o = tab, left = 128;
    for (uint8_t i = 0; i < n && left; i++, s += 4) {
        int16_t top = s[2] >= 200 ? (int16_t) s[2] - 256 : s[2];
        if (top < split) {
            o[0] = s[0]; o[1] = s[1] | 0x10; o[2] = s[2]; o[3] = s[3];
            o += 4; left--;
        }
        if (left && top + 7 >= split) {
            o[0] = s[0]; o[1] = s[1]; o[2] = s[2] - split; o[3] = s[3];
            o += 4; left--;
        }
    }
    return (o - tab) / 4;
}

// (gb_asm.s: gbv_sprites_asm; in C it took a fifth of a frame's time)
// The sprites' size (LCDC bit 2) may change in the middle of the picture
// (dmg-acid2's mouth): each sprite has the size set at its top line, from
// a table by its Y (the line + 16), made from the frame's changes
#define SPR_TALL ((uint8_t*) GB_SPR_TALL)
static uint8_t tall_made = 0xFF;
// (gb_asm.s) a tile's 32 bytes
void gbv_copy32(uint16_t *dst, const uint16_t *src);
uint8_t gbv_same32(const uint16_t *a, const uint16_t *b);
// (gb_asm.s, patches 507 and 511) sprites()'s loop for the sprites whose
// tile has its copy or gets one in a free place, a free place for a
// copy, a pattern's hash and the place that has that pattern already,
// the places no sprite has given up, pri_sprites()'s loop
uint8_t gbv_spr_copies(uint16_t *s, uint16_t n, uint8_t *taken);
uint8_t gbv_spr_free(uint8_t j, const uint8_t *taken, uint8_t shown);
uint8_t gbv_spr_hash(const uint16_t *p);
uint8_t gbv_spr_twin(const uint16_t *src, uint8_t h, const uint8_t *late);
// no place left this frame - 1: free of taken, spr_shown and SPR_FRONT;
// 2: free of taken - and so none for the sprites that follow either:
// taken only fills, the other two stay (gb_asm.s sets bit 0 too)
uint8_t gbv_spr_full;
void gbv_spr_forget(const uint8_t *taken);
void gbv_pri_spr(uint16_t *s, uint16_t n);
uint16_t gbv_spr_owner[GB_SPR_COPIES];      // (gb_asm.s too)
#define spr_owner gbv_spr_owner
uint8_t gbv_pat_dirty = 1;      // (a pattern written since the sprites' copies were last compared: sprites())
#define SPR_HASH ((uint8_t*) GB_SPR_HASH)
// copies to places on screen, made at the WS's vertical blank after the
// table that uses them is taken (sprites, gb_vblank_irq): then, not while
// the old table shows them (spr_late_due: 1 at the next vertical blank,
// FFh once the table is swapped in)
#define SPR_LATE ((uint8_t*) GB_SPR_LATE)
static void spr_late_do(void) {
    for (uint8_t i = 0; i < spr_late_n; i++) {
        uint8_t j = SPR_LATE[i];
        uint16_t t = spr_owner[j];
        gbv_copy32((uint16_t*) GB_TILE(GB_SPR_COPY + j), (const uint16_t*) GB_TILE(t & 0x100 ? 512 + (t & 0xFF) : t));
    }
    spr_late_n = 0;
}
// (a pattern's hash, of its 8 rows' planes 0 and 1, 0-FEh: gbv_spr_hash,
// gb_asm.s - h = (h << 3 | h >> 13) ^ the row's word for each row, the
// two bytes xor-ed, FFh made FEh)
// One hint per (bank, tile). Always check the owner after eviction.
#define SPR_SLOT ((uint8_t*) GB_SPR_SLOT)
// the places the table of the last frame uses: the WS may be showing them
// now (it takes the sprite table at its vertical blank, the patterns as it
// draws)
#define SLOT_IN(m, j) ((m)[(j) >> 3] & (1 << ((j) & 7)))
#define SLOT_SET(m, j) ((m)[(j) >> 3] |= 1 << ((j) & 7))   // (the tile in each copy's place: bank 1's 100h up)    // what the table is all filled with, FEh: not one value
// (patch 499) A sprite over a tile of the background that has the priority
// bit: behind screen 2, as one the OAM puts behind the background
// (gb_asm.s). The WS has that choice by sprite, not by pixel, and the
// solid layer leaves no pixel of the background clear: a sprite behind is
// not seen at all. So by the tile under its middle - a figure going behind
// a rock loses each of its 8 x 8 pieces when half of it is in. The tile:
// the background's or the window's at that line, as the frame's list has
// them (raw). Not with LCDC bit 0 clear, which on the Color puts every
// sprite on top.
// Only while a map has such a tile (gbv_pri_any, by map; looked into again
// every 64 frames): a game without them does not come here. And only for
// the sprites from the first line down where a map with such a tile is
// shown (y0, from the frame's list when it is short): Toki Tori's window,
// the text under its story's pictures, has the bit in every entry and the
// sprites are all above it (some 50 cycles a sprite's piece gone through
// here, 12 one passed over).
static void pri_sprites(uint16_t *s, uint8_t n) {
    static uint8_t turn;
    if (!(++turn & 63)) {
        const uint16_t *w = (const uint16_t*) BGPRI;
        uint16_t a0 = 0, a1 = 0;
        for (uint8_t i = 0; i < 64; i++) { a0 |= w[i]; a1 |= w[0x80 + i]; }
        gbv_pri_any = (a0 ? 1 : 0) | (a1 ? 2 : 0);
        if (!gbv_pri_any) return;
    }
    uint8_t y0 = 0;
    if (raw_n <= 8) {
        y0 = 255;
        for (uint8_t k = 0; k < raw_n; k++) {
            const raw_t *q = &raw[k];
            uint8_t l = q->lcdc, a = q->line;
            if (!(l & 1)) continue;
            if (!(gbv_pri_any & (l & 0x08 ? 2 : 1))) {
                // (the background's map has none: the window's, from WY down, when it is in the picture)
                if (!(l & 0x20) || q->wx > 166 || !(gbv_pri_any & (l & 0x40 ? 2 : 1))) continue;
                if (q->wy > a) a = q->wy;
            }
            if (a < y0) y0 = a;
        }
        if (y0 >= 144) return;
    }
    // (patch 507: the sprites gone through in gb_asm.s - what follows, as
    // it was in C)
    //   y = the sprite's Y + 4, x = its X - 28: the piece's middle
    //   above y0, or behind already: nothing
    //   (a piece half out of the picture: the cell of its part in view)
    //   r = the list's entry at y (the sprites come by X, not by line:
    //   sought each time it is another's); LCDC bit 0 clear there: nothing
    //   c = the window's cell when it is on, y >= WY and x + 7 >= WX:
    //   ((y - WY) >> 3) << 5 | (x + 7 - WX) >> 3, its map by LCDC bit 6;
    //   else the background's: ((y + SCY) >> 3) << 5 | (x + SCX) >> 3, its
    //   map by LCDC bit 3
    //   BGPRI's bit for c set: the sprite behind screen 2
    gbv_pri_spr(s, n | (uint16_t) y0 << 8);
}
static void sprites(void) {
    uint8_t t = raw[raw_n - 1].lcdc & 4, mixed = 0;
    for (uint8_t i = 0; i + 1 < raw_n; i++)
        if ((raw[i].lcdc & 4) != t) mixed = 1;
    if (!mixed) {
        if (tall_made != t) {
            memset(SPR_TALL, t, 176);
            tall_made = t;
        }
    } else {
        memset(SPR_TALL, raw[0].lcdc & 4, 16);
        for (uint8_t i = 0; i < raw_n; i++) {
            uint8_t from = raw[i].line, to = i + 1 < raw_n ? raw[i + 1].line : 160;
            if (to > from) memset(SPR_TALL + 16 + from, raw[i].lcdc & 4, to - from);
        }
        tall_made = 0xFE;
    }
    gbv_oam_hi = oam_kept ? GB_OAM_KEPT_HI : 0;
    oam_kept = 0;
    // a table made but not swapped in yet (gb_vblank_irq) is made over
    // here: no longer swapped in - the vertical blank came while it was
    // made and showed it half made, its sprites' tiles as they are
    // (Shantae's File Select: squares of one color over her body for a
    // frame); its copies at the vertical blank not made either
    ia16_disable_irq();
    if (spr_made) {
        spr_made = 0;
        if (spr_late_due == 0xFF) {
            for (uint8_t i = 0; i < spr_late_n; i++) {
                uint8_t j = SPR_LATE[i];
                spr_owner[j] = 0xFFFF;
                SPR_HASH[j] = 0xFF;
            }
            spr_late_n = 0;
        }
    }
    ia16_enable_irq();
    uint8_t n = gbv_sprites_asm();
    if (gbv_pri_any) pri_sprites((uint16_t*) gbv_spr_back, n);
    {
        // the sprites' tiles copied: the Color's from video bank 1 (marked
        // by tile bit 8, gb_asm.s) since sprites reach WS tiles 0-511
        // only and bank 1's are 512 up; and bank 0's too, so that the
        // sprites keep the patterns of the OAM they are set from - a
        // program changes its figure's patterns in the vertical blank,
        // after this, and the sprites' flips at the next frame's end
        // (Link's Awakening DX: Link walking up or down, his halves'
        // patterns swapped and their flips a frame later, in pieces at
        // every step). Each frame, each tile they use is copied to a
        // place of its own among tiles GB_SPR_COPY up: the place is the
        // tile's number modulo their count (the next one free if taken),
        // the same from frame to frame - a copy is made while the WS may
        // be showing the picture, and a sprite whose tile changed place
        // showed the old place's tile for a frame (patch 404). No room
        // left: the clear tile (below)
        // (patch 599: late at a fixed place, gb_map.h - gb_asm.s reads it)
        uint8_t taken[(GB_SPR_COPIES + 7) / 8];
        uint8_t *late = (uint8_t*) GB_SPR_LBITS;
        // (patch 602: the places taken by a tile that is not their owner,
        // for a pattern found there - gb_asm.s's hint, the search below)
        uint8_t *hint = (uint8_t*) GB_SPR_HBITS;
        memset(taken, 0, sizeof(taken));
        memset(late, 0, (GB_SPR_COPIES + 7) / 8);
        memset(hint, 0, (GB_SPR_COPIES + 7) / 8);
        // (any left made now; the ones queued below not made by the
        // vertical blank before this table is swapped in: due 0 until then)
        ia16_disable_irq();
        if (spr_late_n) spr_late_do();
        spr_late_due = 0;
        ia16_enable_irq();
        // (patch 461) Each copy was compared with its tile every frame,
        // 32 bytes for every tile the sprites use: a tenth of Pokemon
        // Pinball's frame, whose patterns change in one frame of twenty-
        // five. gbv_pat_dirty is set wherever a pattern is written
        // (gb_drc_asm.s vram_pat_wr and the copies, the translated code's
        // own writes, gbv_vram_put, gbc_dma_pat, the solid layer); with
        // none written since the last table a copy found the same then is
        // the same now
        uint8_t dirty = gbv_pat_dirty;
        gbv_pat_dirty = 0;
        gbv_spr_full = 0;
        uint16_t *s = (uint16_t*) gbv_spr_back;
        for (uint8_t i = 0; i < n; i++, s += 2) {
            if (!gb_cgb) break;         // (the Color's only: DMG games, 10% more for Donkey Kong Land)
            {
                // (patches 507, 511) the ones whose tile has its copy, or
                // gets one in a place that is free and not on the screen,
                // up to the first for which there is no such place:
                // gb_asm.s, which does what the loop's code below does up
                // to there. The rest of the loop is for that one
                uint8_t k = gbv_spr_copies(s, (uint8_t) (n - i) | (uint16_t) dirty << 8, taken);
                i += k;
                s += 2 * k;
                if (i >= n) break;
            }
            uint16_t t = *s & 0x1FF;
            const uint16_t *src = (const uint16_t*) GB_TILE(t & 0x100 ? 512 + (t & 0xFF) : t);
            uint8_t j = SPR_SLOT[t];
            uint8_t c = j < GB_SPR_COPIES && spr_owner[j] == t ? 0 : GB_SPR_COPIES;
            if (c < GB_SPR_COPIES && SLOT_IN(taken, j) && SLOT_IN(hint, j)
                && !gbv_same32((const uint16_t*) GB_TILE(GB_SPR_COPY + j), src)) {
                // (patch 602: its place, taken already by another tile
                // for its own pattern, which is not this one's - as
                // gb_asm.s's .Lsk_took: no tile's place, and one for this)
                spr_owner[j] = 0xFFFF;
                c = GB_SPR_COPIES;
            }
            if (c < GB_SPR_COPIES && !SLOT_IN(taken, j) && !dirty) {
                // (no pattern written since this copy was last found the
                // same: it still is)
                SLOT_SET(taken, j);
            } else if (c < GB_SPR_COPIES && !SLOT_IN(taken, j)) {
                // ... the same pattern there: nothing to copy; another one,
                // and the place may be on the WS's screen now (in the
                // table it shows, last frame's): a place of its own
                if (gbv_same32((const uint16_t*) GB_TILE(GB_SPR_COPY + j), src)) {
                    SLOT_SET(taken, j);
                } else if (!SLOT_IN(spr_shown, j) && !SLOT_IN(SPR_FRONT, j)) {
                    SLOT_SET(taken, j);
                    gbv_copy32((uint16_t*) GB_TILE(GB_SPR_COPY + j), src);
                    SPR_HASH[j] = 0xFF;
                } else {
                    spr_owner[j] = 0xFFFF;
                    c = GB_SPR_COPIES;
                }
            }
            uint8_t h = 0xFF;
            if (c == GB_SPR_COPIES) {
                // a free place, not on the screen either; failing that, the
                // place of the other bank's tile of the same number, then
                // one not taken this frame (either may show in pieces for
                // a frame). Shantae draws its big figures (the title's
                // logo, the status screen's body: up to 34 tall sprites)
                // into bank 0 and bank 1 by turns, a frame each, at the
                // same places and numbers: the other bank's 68 tiles fill
                // the places on screen, and a random one of them written
                // over showed another tile's picture there (patch 418
                // showed bank 0's in place instead, but the game's DMA
                // writes that bank over right after the frame); the same
                // number's place shows the next picture of that very
                // piece, where it is
                j = t % GB_SPR_COPIES;
                // (from j on and round, the first not in taken, spr_shown
                // or SPR_FRONT: gb_asm.s since patch 507)
                c = gbv_spr_full & 1 ? GB_SPR_COPIES : gbv_spr_free(j, taken, 1);
                if (c < GB_SPR_COPIES) j = c, c = 0;
                else gbv_spr_full |= 1;
                if (c == GB_SPR_COPIES && gb_cgb) {
                    // none: a place with the same pattern, whatever tile it
                    // was copied from. Shantae's big figures, drawn into
                    // bank 0 and bank 1 by turns, have each piece at
                    // another number in the other bank (two tiles on): the
                    // places below were written over with other pieces
                    // while on screen (its body's tiles mixed up for most
                    // of a WS frame, every frame)
                    // (gb_asm.s since patch 511: the first place not in
                    // late whose hash - worked out when first needed - is
                    // the pattern's and whose copy is the pattern)
                    h = gbv_spr_hash(src);
                    uint8_t k = gbv_spr_twin(src, h, late);
                    if (k < GB_SPR_COPIES) {
                        SLOT_SET(taken, k);
                        SLOT_SET(hint, k);
                        SPR_SLOT[t] = k;
                        *s = (*s & ~0x1FF) | (GB_SPR_COPY + k);
                        continue;
                    }
                }
                if (c == GB_SPR_COPIES) {
                    uint8_t p = SPR_SLOT[t ^ 0x100];
                    if (p < GB_SPR_COPIES && spr_owner[p] == (t ^ 0x100) && !SLOT_IN(taken, p))
                        j = p, c = 0;
                }
                if (c == GB_SPR_COPIES) {
                    // (... the first not in taken)
                    c = gbv_spr_full & 2 ? GB_SPR_COPIES : gbv_spr_free(j, taken, 0);
                    if (c < GB_SPR_COPIES) j = c, c = 0;
                    else gbv_spr_full |= 2;
                }
                if (c == GB_SPR_COPIES) {
                    // none at all (80 pieces a frame and more): not shown
                    // this frame - a pattern as it is (bank 0's) or tile 0
                    // (bank 1's) has the solid layer's plane 3 since patch
                    // 423, its color 0 is the palette's color 8: a solid
                    // block (Shantae's File Select: skin-colored squares)
                    *s = (*s & ~0x1FF) | GB_CLEAR_TILE;
                    continue;
                }
                SLOT_SET(taken, j);
                spr_owner[j] = t;
                SPR_SLOT[t] = j;
                if (gb_cgb && (SLOT_IN(spr_shown, j) || SLOT_IN(SPR_FRONT, j)) && spr_late_n < GB_SPR_LATE_N) {
                    // (on screen: written at the vertical blank, above)
                    SLOT_SET(late, j);
                    SPR_LATE[spr_late_n++] = j;
                } else gbv_copy32((uint16_t*) GB_TILE(GB_SPR_COPY + j), src);
                SPR_HASH[j] = h;            // (FFh: not worked out yet)
            }
            *s = (*s & ~0x1FF) | (GB_SPR_COPY + j);
        }
        if (dirty) {
            // (the copies not looked at this frame are no longer known to
            // be their tiles': looked at again when a sprite next has them)
            // (gb_asm.s since patch 507)
            gbv_spr_forget(taken);
        }
        memcpy(spr_shown, taken, sizeof(taken));
    }
    if (refresh_split) n = ips_sprites((uint8_t*) gbv_spr_back, n);
    // shown from the WS's next line 142 if it is not reached yet (with
    // the list this frame makes, taken at line 144); else at the next
    // vertical blank (gb_vblank_irq), a frame after the list
    ia16_disable_irq();
    if (inportb(0x02) < 142) {
        uint16_t b = spr_front;
        spr_front = gbv_spr_back;
        gbv_spr_back = b;
        spr_front_n = n;
        outportb(WS_SPR_BASE_PORT, spr_front >> 9);
        outportb(WS_SPR_COUNT_PORT, n);
        spr_late_due = 1;
        memcpy(SPR_FRONT, spr_shown, sizeof(spr_shown));
    } else {
        spr_made_n = n;
        spr_made = 1;
        spr_late_due = 0xFF;
    }
    ia16_enable_irq();
}

/* ---- the border: black, or a bezel from /NILESWAN/GBBEZEL.BIN (patch 391)
   The two 32-pixel columns at the sides of the Game Boy's picture are
   screen 1's columns 0-3 and 24-27, rows 0-17. With a bezel their entries
   come from BEZEL_MAP (gb_main.c, bezel_load: up to 103 tiles of its own,
   WS tiles 976-1022 and 584-639 - the second ones screen 1's map rows
   18-31, never shown - and palettes 2, 3, 8-11); drawn by the hardware,
   nothing a frame. The figures (START + Y4) and the notes are written
   over the left one; it is put back when they go. */
uint8_t gbv_bezel_n;        // the bezel's tiles loaded (0: none)
uint8_t gbv_border_black;   // the menu's BORDER: 1 black even with a bezel
#define SIDE_BLACK (GB_SOLID_TILE | (1 << 9))
static uint16_t side_cell(uint8_t r, uint8_t c) {
    if (!gbv_bezel_n || gbv_border_black) return SIDE_BLACK;
    return GBV_BEZEL_MAP[r * 8 + (c < 4 ? c : c - 20)];
}
static void side_rows(uint8_t r0, uint8_t r1, uint8_t left) {
    for (uint8_t r = r0; r < r1; r++) {
        if (left)
            for (uint8_t c = 0; c < 4; c++) SCR1[r * 32 + c] = side_cell(r, c);
        for (uint8_t c = 24; c < 28; c++) SCR1[r * 32 + c] = side_cell(r, c);
    }
}
// both borders again (the left one only when the figures are not on it)
void gbv_sides(void) {
    side_rows(0, 18, !stats_on);
}

/* ---- the figures (START + Y4): in the black at the left, 4 characters
   wide, once a second: frames shown a second, then the share of the time
   (in hundredths) spent in translated code and its routines, in the
   dispatcher, translating, on the picture, waiting for the frame's time;
   blocks translated (hex) and times the code was all forgotten ---- */

#define FONT_TILE GB_FONT_TILE
static const char __far font_set[] = " 0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ.:/-_()";

static void stat_put(uint8_t row, const char __far *t) {
    for (uint8_t c = 0; c < 4; c++) {
        uint8_t k = 0;
        if (*t) {
            for (uint8_t i = 0; font_set[i]; i++)
                if (font_set[i] == *t) { k = i; break; }
            t++;
        }
        SCR1[row * 32 + c] = (FONT_TILE + k) | (1 << 9);
    }
}
static void stat_num(uint8_t row, uint16_t v, uint8_t hex) {
    char b[5];
    for (int8_t i = 3; i >= 0; i--) {
        uint8_t d = hex ? v & 15 : v % 10;
        b[i] = d < 10 ? '0' + d : 'A' + d - 10;
        v = hex ? v >> 4 : v / 10;
    }
    b[4] = 0;
    stat_put(row, b);
}

// a word near the bottom of the left border, where the figures have the
// patch's name, for a second or so (gb_main.c: a state kept or brought
// back, the card found). At the top until patch 493: a screen fitted a
// little low in its case hides the first row.
#define NOTE_ROW 16
static uint8_t note_left;
void gbv_note(const char __far *t) {
    stat_put(NOTE_ROW, t);
    note_left = 60;
}
void gbv_stats_toggle(void) {
    stats_on ^= 1;
    // (on: the left border black under the figures; off: as it was)
    for (uint8_t r = 0; r < 18; r++)
        for (uint8_t c = 0; c < 4; c++)
            SCR1[r * 32 + c] = stats_on ? SIDE_BLACK : side_cell(r, c);
    ia16_disable_irq();
    gbv_vblanks = 0;
    for (uint8_t i = 0; i < GB_PHASES; i++) phase_n[i] = 0;
    ia16_enable_irq();
    stats_frames = 0;
}

uint8_t gbv_stats_shown(void) {
    return stats_on;
}

/* ---- PROFILER SAVE (patch 351, as the other plugins', ws/main.c): the
   last second's numbers kept every second (gbv_pf), whatever is shown,
   for gb_main.c's file: the FPS, the most frames skipped in a row, the
   samples (WS frames) and those of each phase, the blocks translated and
   the code's flushes (both since the start), the refresh, the frameskip */
uint16_t gbv_pf[GBV_PF_N];
static uint16_t pf_second;
static void stats_show(void) {
    static const char __far names[GB_PHASES][4] = { "RUN", "DSP", "TRN", "VID", "IDL" };
    uint16_t n[GB_PHASES], total;
    ia16_disable_irq();
    total = gbv_vblanks;
    gbv_vblanks = 0;
    for (uint8_t i = 0; i < GB_PHASES; i++) { n[i] = phase_n[i]; phase_n[i] = 0; }
    ia16_enable_irq();
    uint16_t fps = (uint32_t) stats_frames * 12000u / ((uint32_t) total * refresh_lines);   // (12,000 lines a second)
    gbv_pf[GBV_PF_SECOND] = ++pf_second;
    gbv_pf[GBV_PF_FPS] = fps;
    gbv_pf[GBV_PF_SKIP] = fs_max;
    gbv_pf[GBV_PF_SAMPLES] = total;
    for (uint8_t i = 0; i < GB_PHASES; i++) gbv_pf[GBV_PF_PHASE + i] = n[i];
    gbv_pf[GBV_PF_BLOCKS] = drc_blocks;
    gbv_pf[GBV_PF_FLUSHES] = drc_flushes;
    gbv_pf[GBV_PF_REFRESH] = refresh_hz[refresh_mode];
    gbv_pf[GBV_PF_FRAMESKIP] = gbv_fs_mode;
    gbv_pf[GBV_PF_REGIONS] = gbd_dreg_n();      // (patch 543: the regions with translated code, gb_drc.c)
    stats_frames = 0;
    if (!stats_on) {
        fs_max = 0;
        return;
    }
    stat_put(0, "FPS");
    stat_num(1, fps, 0);
    if (gbv_fps_only) {
        if (gbv_fs_mode) {          // (the frameskip under the FPS)
            stat_put(2, gbv_fs_mode == 1 ? "FSKA" : "FSK");
            stat_num(3, fs_max, 0);
            fs_max = 0;
        }
        return;
    }
    for (uint8_t i = 0; i < GB_PHASES; i++) {
        stat_put(2 + i * 2, names[i]);
        // (n * 100 in 16 bits: both halved until it fits - the second
        // after the menu has thousands of frames, patch 560)
        uint16_t a = n[i], t = total;
        while (t > 655) { a >>= 1; t >>= 1; }
        stat_num(3 + i * 2, a * 100 / t, 0);
    }
    stat_put(12, "BLK");
    stat_num(13, drc_blocks, 1);
    stat_put(14, "FLS");
    stat_num(15, drc_flushes, 0);
    if (gbv_fs_mode) {                  // the frameskip instead of the patch
        if (!note_left) stat_put(16, gbv_fs_mode == 1 ? "FSKA" : "FSK");
        stat_num(17, fs_max, 0);
        fs_max = 0;
    } else {
        if (!note_left) stat_put(16, "PAT");    // the patch this build is (a note is there for its second)
        stat_num(17, GGSWAN_PATCH, 0);
    }
}

/* ---- frameskip (the menu's VIDEO, patch 230) ----
   A frame left out: its list, sprites and palettes are not made, the WS
   goes on showing the last ones (the patterns and maps are written as
   the game writes them, as always). The Game Boy runs every frame, its
   sound and its time too. AUTO (patch 593): left out when the list of
   the frame before has not been shown yet (list_ready: two frames ended
   inside one WonderSwan frame), where FRAMESKIP OFF waits for the screen;
   5 in a row at most. Until then it was "when the frame ends after the
   next one's time", whenever the plugin was behind. The patterns kept a frame
   late (tq_*) meet a list not made as two sets waiting: written at once,
   as when two frames end in one WS frame (gbv_line0). */
static const uint8_t __far fs_n[6] = { 0, 5, 1, 2, 3, 5 };
static uint8_t fs_skip(void) {
    if (gbv_fs_mode) {
        uint8_t skip = fs_run < fs_n[gbv_fs_mode];
        if (gbv_fs_mode == 1 && !list_ready)
            skip = 0;       // (the list before is on the screen: this one is shown)
        if (skip) {
            fs_run++;
            return 1;
        }
    }
    if (fs_run > fs_max) fs_max = fs_run;
    fs_run = 0;
    return 0;
}

// wait for the next Game Boy frame's time (gbrun.py leaves this function's
// cycles out of what a frame costs)
// REFRESH or SCREEN changed (gb_main.c, after refresh_apply; the menu, to
// have one run while it is up): the ports and the line interrupt for the
// frame as it is now, the list shown no longer followed
// (patch 543: with more regions than the plugin's own, gb_drc.c, the
// routine that puts the plugin's own in view first - the lists are there)
static ia16_int_handler_t line_handler(void) {
    if (drc_reg_multi) return (ia16_int_handler_t) (refresh_split ? gb_line_entry_ips_r : gb_line_entry_r);
    return (ia16_int_handler_t) (refresh_split ? gb_line_entry_ips : gb_line_entry);
}
void gbv_line_set(void) {
    ia16_disable_irq();
    ws_int_set_handler(WS_INT_LINE_MATCH, line_handler());
    ia16_enable_irq();
}
void gbv_refresh(void) {
    ia16_disable_irq();
    outportb(WS_LCD_VTOTAL_PORT, refresh_split ? 158 : refresh_lines - 1);
    outportb(WS_SPR_WIN_X1_PORT, GB_X0);
    outportb(WS_SPR_WIN_X2_PORT, GB_X0 + 159);
    outportb(WS_DISPLAY_LINE_IRQ_PORT, 0xFF);
    gbv_ips_step = 0;
    ws_int_set_handler(WS_INT_LINE_MATCH, line_handler());
    ia16_enable_irq();
}

__attribute__((noinline)) void gbv_wait(void) {
    if (refresh_mode == REFRESH_60) {
        // (59.70 Hz, refresh.h: a Game Boy frame each WS frame, 201
        // lines, 0.05% slower than the Game Boy: each shown once)
        next_at += refresh_lines;
    } else {
        uint16_t f = next_frac;
        next_frac += 59775u;
        next_at += 200 + (next_frac < f);
    }
    int16_t late = gbv_now_lines() - next_at;
    if (late > 400) next_at += late;        // (slow: the time lost is not made up)
    else while ((int16_t) (gbv_now_lines() - next_at) < 0) {
        // (the .dyn's blocks still to translate, gb_drc.c: one with 40
        // lines or more to wait. A block takes 64 on average by the
        // console's cycle count of patch 523 - gbswan, Black Castle's
        // first 185: 16,500 cycles - so the frame after may start late by
        // a block's rest, and waits that much less)
        if (gbd_dynq_i < gbd_dynq_n && (int16_t) (next_at - gbv_now_lines()) >= 40) gbd_dynq_step();
        // (an image's regions still to copy, GB-AOT.md: a piece of one
        // while there are 24 lines or more to wait)
        if (drc_lz.left && (int16_t) (next_at - gbv_now_lines()) >= 24) gbd_aot_idle();
    }
}

// the frames' time from now (gb_main.c: after the menu and a state kept or
// brought back). A pause longer than 32,768 lines (2.7 seconds: a menu
// left open) was taken by gbv_wait for a frame ahead of its time, and
// waited for - the game stopped for up to 2.7 seconds more
void gbv_resync(void) {
    next_at = gbv_now_lines();
    next_frac = 0;
}

void gbv_frame(void) {
    uint8_t was = gb_phase;
    gb_phase = GB_PHASE_VIDEO;
    // The list for the vertical blank interrupt, which shows it and gives
    // back the other one. Ready as soon as it is made, and not ready while
    // it is being made: until patch 163 it was marked ready after the wait
    // below, by when the interrupt (served during the wait) could already
    // have taken it; the mark then stood for the other list, an old
    // frame's, which the next interrupt showed: a scrolling picture went
    // a step back every few frames.
    // (a list not shown yet is not made again over: its frame would never
    // be seen, and the scroll would jump two steps. It is shown at the next
    // vertical blank; this only waits when two frames end inside one
    // WonderSwan frame)
    uint8_t skip = fs_skip();
    // (50 Hz, patch 460: the screen shows 50 pictures a second and the
    // Game Boy makes 59.7 - waiting here for the one before to be shown,
    // the game ran at 50, five sixths of its speed, with FRAMESKIP OFF.
    // A frame that ends while the one before still waits is left out:
    // one in six)
    if (!skip && list_ready && refresh_lines > 201) skip = 1;
    if (skip) {
        tq_frame();
        oam_kept = 0;       // (the OAM kept is the frame's: sprites())
        goto shown;
    }
    gb_phase = GB_PHASE_IDLE;
    while (list_ready)
        ia16_halt();
    gb_phase = GB_PHASE_VIDEO;
    tq_frame();
    make_list();
    // The WonderSwan takes the sprites' table for the next frame at line
    // 142; the list is taken by the interrupt at line 144. The table is
    // made in the one not shown (sprites(), patch 420) and shown from the
    // next line 142 when it is done before it, with this list; done later,
    // a frame after the list. Until patch 421 the table was made in the
    // one shown and not begun when it would not be done by line 142: the
    // frame then waited for the next vertical blank (spr_lines).
    sprites();
    list_ready = 1;
    palettes();
shown:
    gb_sound_frame();
    if (note_left && !--note_left) {
        // (the figures write their row again at their next second)
        if (stats_on) { for (uint8_t c = 0; c < 4; c++) SCR1[NOTE_ROW * 32 + c] = SIDE_BLACK; }
        else side_rows(NOTE_ROW, NOTE_ROW + 1, 1);
    }
    // (every second, the figures shown or not: gbv_pf)
    stats_frames++;
    if (gbv_vblanks >= refresh_hz[refresh_mode]) stats_show();
    // the frame's time (none to wait for when the plugin is slow)
    gb_phase = GB_PHASE_IDLE;
    gbv_wait();
    gb_phase = GB_PHASE_VIDEO;
    raw_first();
    cpe_reset();
    gb_frame_keys();
    gb_phase = was;
}

void gbv_reset(void) {
    ia16_disable_irq();
    outportb(WS_DISPLAY_CTRL_PORT, 0);
    // the solid tile (every pixel color 4: plane 2) and the clear one.
    // Screen 1: clear in the middle, black at the sides (palette 1's
    // color 4: in the 4 bpp mode color 0 is clear in every palette)
    {
        uint8_t *t = (uint8_t*) GB_TILE(GB_SOLID_TILE);
        for (uint8_t i = 0; i < 32; i++) t[i] = (i & 3) == 2 ? 0xFF : 0;
        memset((uint8_t*) GB_TILE(GB_CLEAR_TILE), 0, 32);
    }
    for (uint8_t r = 0; r < 18; r++)
        for (uint8_t c = 0; c < 32; c++)
            SCR1[r * 32 + c] = c >= 4 && c < 24 ? GB_CLEAR_TILE | (4 << 9) : side_cell(r, c);
    strip_n = 0;
    for (uint8_t i = 0; i < 16; i++) {
        WS_DISPLAY_COLOR_MEM(1)[i] = i == 5 ? 0xFFF : 0x000;    // (color 5: the figures' white; 4 black)
        WS_DISPLAY_COLOR_MEM(4)[i] = 0xFFF;
    }
    memset(SPR_TABLE, 0, 0x200);
    memset((uint8_t*) GB_SPR_TABLE2, 0, 0x200);
    spr_front = GB_SPR_TABLE; gbv_spr_back = GB_SPR_TABLE2;
    spr_front_n = spr_made = 0;
    memset(SPR_SLOT, 0xFF, 512);
    memset(spr_owner, 0xFF, sizeof(spr_owner));
    memset(SPR_HASH, 0xFF, GB_SPR_COPIES);
    spr_late_n = 0;
    memset(spr_shown, 0, sizeof(spr_shown));
    memset(SPR_FRONT, 0, sizeof(spr_shown));
    memset(TQ_IDX, 0, 384);
    memset(TQ_PIDX, 0, 384);
    gbv_tq_on = 0; gbv_tq_last = 0; tq_n = tq_cur = tq_pend = tq_mark = tq_left = 0; gbv_pw_last = 0;
    for (uint8_t i = 0; i < 40; i++)        // (gb_asm.s: the sprites' order, to start with the OAM's)
        ((uint8_t*) GB_SPR_ORDER)[i] = i * 4;
    outportb(WS_SPR_BASE_PORT, GB_SPR_TABLE >> 9);
    outportb(WS_SPR_FIRST_PORT, 0);
    outportb(WS_SPR_COUNT_PORT, 0);
    outportb(0x10, 0);
    outportb(0x11, 0);
    outportb(0x01, 0);      // the backdrop: palette 0's color 0
    cgb_bd = 0;
    outportb(WS_SCR2_WIN_X1_PORT, GB_X0); outportb(WS_SCR2_WIN_Y1_PORT, 0);
    outportb(WS_SCR2_WIN_X2_PORT, GB_X0 + 159); outportb(WS_SCR2_WIN_Y2_PORT, 143);
    outportb(WS_SPR_WIN_X1_PORT, GB_X0); outportb(WS_SPR_WIN_Y1_PORT, 0);
    outportb(WS_SPR_WIN_X2_PORT, GB_X0 + 159); outportb(WS_SPR_WIN_Y2_PORT, 143);
    obp_valid = 0;
    memset((uint8_t*) GB_CPE, 0, 0x1800 - GB_CPE);
    cpe_reset();
    cpe_was = cpe_list = 0;
    cpe_fix = 0;
    palettes();
    raw_first();
    make_list();
    list_ready = 1;
    next_at = gbv_now_lines();
    ws_int_set_handler(WS_INT_VBLANK, (ia16_int_handler_t) gb_vblank_entry);
    ws_int_set_handler(WS_INT_LINE_MATCH, line_handler());
    outportb(WS_DISPLAY_LINE_IRQ_PORT, 0xFF);
    ws_int_enable(WS_INT_ENABLE_VBLANK | WS_INT_ENABLE_LINE_MATCH);
    ia16_enable_irq();
}
