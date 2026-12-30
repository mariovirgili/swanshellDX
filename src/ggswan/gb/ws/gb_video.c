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
 *   color 0's shade;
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
#include "../../ws/version.h"
#define REFRESH_DEFINE
#include "../../ws/refresh.h"

#define SCR1        ((uint16_t*) 0x4000)
// The Game Boy's two maps (9800h, 9C00h) each as two WS maps: with the
// patterns from 8000h (LCDC bit 4 set: tile n is WS tile n) and with
// those from 8800h (clear: 0-127 are WS tiles 256-383). A program may
// change the bit in the middle of the picture (one set of patterns for
// the game, another for the status bar): the line's list names the map.
#define MAPS        ((uint16_t*) 0x4800)    // LCDC bit 4 set: 9800h's, then (5000h) 9C00h's
#define MAPS_88     ((uint16_t*) 0x1000)    // LCDC bit 4 clear: 9800h's, then (1800h) 9C00h's
#define SPR_TABLE   ((uint8_t*) 0x5800)
#define BASE_9800   0x98                    // port 07h: screen 1 at 4000h, screen 2 at 4800h
#define BASE_9C00   0xA8                    // ... screen 2 at 5000h
#define GB_X0 32

#define CTRL_BASE (WS_DISPLAY_CTRL_SCR1_ENABLE | WS_DISPLAY_CTRL_SCR2_WIN_INSIDE)

/* The changes of the frame being run, as the Game Boy's registers. */
typedef struct {
    uint8_t line, lcdc, scx, scy, wy, wx, bgp, pad;
} raw_t;
// (a program may change something on every line: room for all of them,
// in the internal RAM above the Game Boy's: GB-MEMORY-MAP.md)
#define RAW_MAX 146
#define raw ((raw_t*) 0xA000)        // (146 of 8 bytes: to A48Fh)
uint8_t gbv_raw_n;      // (gb_drc_asm.s, s_vreg, adds to the list too)
#define raw_n gbv_raw_n

/* What the interrupts do: 16 bytes a change (gb_asm.s). Two lists: the one
   being shown and the one being made. */
#define OUT_MAX (RAW_MAX * 2 + 2)
#define list_a ((uint8_t*) 0xA500)     // (294 of 16 bytes: to B75Fh; the other to CA5Fh)
#define list_b ((uint8_t*) 0xB800)
static uint8_t *volatile list_shown = list_a;
static uint8_t *list_made = list_b;
static volatile uint8_t list_ready;
uint8_t *gbv_split_ptr;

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
/* The frame in two runs (refresh.h, refresh_split; GB-IPS.md): where
   the line interrupts are in it, set to 0 at the vertical blank - 1 from
   B's line 1, 2 from its last line's end: A (gb_asm.s). */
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
#define TQ_IDX ((uint8_t*) 0xCC30)          // by tile: its copy in the set being made, + 1 (384; gb_drc_asm.s)
#define TQ_ADR ((uint16_t*) 0xCDB0)         // 3 sets of TQ_S: where the tile is
#define TQ_PIDX ((uint8_t*) 0xCE70)         // by tile: its newest copy waiting, 1 + its place among all the copies, or 0 (384)
#define TQ_DAT ((uint8_t*) 0xF800)          // 3 sets of TQ_S tiles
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
        if (!k) { *(uint8_t*) (a - 0x6000) = v; return; }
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
    // Once enabled, the queue stays on until LCD off or tq_full.
    if (gbv_tq_on) {
        gbv_pw_last = 0;
        tq_mark = tq_pend;
        return;
    }
    if (gbv_pw_last) {
        // is it a pattern of a sprite on the screen (the last frame's)?
        uint16_t t = (gbv_pw_last - 0x8000) >> 4;
        const uint16_t *s = (const uint16_t*) SPR_TABLE;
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
        if (!gbv_tq_on) { tq_set_base(); gbv_tq_on = 1; }
        // (and they stay late until the screen is turned off: with an end
        // after some frames, the first picture drawn after it was broken)
    }
    tq_mark = tq_pend;
}

// The refresh or the screen changed (gb_main.c, refresh_set), or the
// lists are not to be followed for a while (the menu): the frame one run
// again - port 16h may be B's - the sprite window the picture's, the line
// interrupt the one for the frames to come, and nothing more done of the
// list being shown, which was made for the frame as it was.
void gbv_refresh(void) {
    ia16_disable_irq();
    outportb(WS_LCD_VTOTAL_PORT, refresh_split ? 158 : refresh_lines - 1);
    outportb(WS_SPR_WIN_X1_PORT, GB_X0);
    outportb(WS_SPR_WIN_X2_PORT, GB_X0 + 159);
    outportb(WS_DISPLAY_LINE_IRQ_PORT, 0xFF);
    list_shown[16] = 0xFF;
    gbv_ips_step = 0;
    ws_int_set_handler(WS_INT_LINE_MATCH, (ia16_int_handler_t) (refresh_split ? gb_line_entry_ips : gb_line_entry));
    ia16_enable_irq();
}

// the menu open (gb_main.c): the screen is the menu's, the lists wait
volatile uint8_t gbv_menu;
// the REFRESH and SCREEN a list was made for (refresh_split then): one made
// before a change of either is not followed after its first entry - its
// marks' lines are another frame's. Patch 455 on the console: 50 HZ then 60
// HZ with SCREEN: IPS, a list for 81 lines waiting to be shown - the short
// run was ended at line 40 and the mark that ends it was at line 80, never
// met: no line 144 again, no vertical blank, the plugin stopped
static uint8_t made_split;
static volatile uint8_t shown_split;
uint8_t gbv_fps_only;
uint8_t gbv_fs_mode;                // (frameskip: fs_skip, below)
static uint8_t fs_run, fs_max;

void gb_vblank_irq(void) {
    gbv_vblanks++;
    phase_n[gb_phase]++;
    line_base += refresh_lines;
    if (gbv_menu) {
        ws_int_ack(WS_INT_ACK_VBLANK | WS_INT_ACK_LINE_MATCH);
        return;
    }
    if (list_ready) {
        uint8_t *t = list_shown;
        list_shown = list_made;
        list_made = t;
        list_ready = 0;
        shown_split = made_split;
        if (tq_mark) {
            tq_apply(tq_mark);
            tq_mark = 0;
        }
    }
    const uint8_t *l = list_shown;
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
    WS_DISPLAY_COLOR_MEM(0)[0] = *(const uint16_t*) (l + 8);
    WS_DISPLAY_COLOR_MEM(4)[1] = *(const uint16_t*) (l + 10);
    WS_DISPLAY_COLOR_MEM(4)[2] = *(const uint16_t*) (l + 12);
    WS_DISPLAY_COLOR_MEM(4)[3] = *(const uint16_t*) (l + 14);
    gbv_split_ptr = (uint8_t*) l + 16;
    // (a list for two runs has bit 7 set in the lines of its three marks)
    outportb(WS_DISPLAY_LINE_IRQ_PORT, shown_split != refresh_split ? 0xFF : refresh_split && l[16] != 0xFF ? l[16] & 0x7F : l[16]);
    ws_int_ack(WS_INT_ACK_VBLANK | WS_INT_ACK_LINE_MATCH);
}

// (gb_drc_asm.s, s_wrt, writes the two entries too)
void gbv_vram(uint16_t off, uint8_t v) {
    if (off >= 0x1800) {
        MAPS[off - 0x1800] = v | (4 << 9);
        MAPS_88[off - 0x1800] = (v >= 128 ? v : 256 + v) | (4 << 9);
    }
}

static void rebuild_maps(void) {
    for (uint16_t i = 0x1800; i < 0x2000; i++)
        gbv_vram(i, gb_vram[i]);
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
#define OAM_KEPT ((uint8_t*) 0x9D00)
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
    case GB_LCDC: r->lcdc = v; break;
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

#define BASE_BORDER 0x08        // (port 07h's low half: screen 1 at 4000h)
static uint8_t *out;
// what: 0 the background, 1 the window from the left edge, 2 the window
// from further right (the background to its left), 3 the same with the
// window's cells put into screen 1's own map (make_list, the strip)
static void emit(uint8_t line, const raw_t *s, uint8_t what, uint8_t win_y) {
    uint8_t *o = out;
    // (the same line twice: the later one)
    if (o != list_made && o[-16] == (uint8_t) (line - 1)) o -= 16;
    uint8_t ctrl = CTRL_BASE;
    if (s->lcdc & 0x80) {
        if (s->lcdc & 1) ctrl |= WS_DISPLAY_CTRL_SCR2_ENABLE;
        if (s->lcdc & 2) ctrl |= WS_DISPLAY_CTRL_SPR_ENABLE | WS_DISPLAY_CTRL_SPR_WIN_ENABLE;
    }
    // (port 07h's high half: the map at 4800h, 5000h, 1000h or 1800h)
    uint8_t bg_base = (s->lcdc & 0x08) ? 0xA0 : 0x90, win_base = (s->lcdc & 0x40) ? 0xA0 : 0x90;
    if (!(s->lcdc & 0x10)) {
        bg_base -= 0x70;
        win_base -= 0x70;
    }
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
    uint16_t *c = (uint16_t*) (o + 8);
    for (uint8_t i = 0; i < 4; i++)
        c[i] = shades[(s->bgp >> (i * 2)) & 3];
    out = o + 16;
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
            SCR1[r * 32 + c] = 0x2000 | 511 | (4 << 9);
    strip_n = 0;
}
__attribute__((noinline)) static void strip_put(void) {
    uint8_t c0 = 4 + ((strip_wx - 7) >> 3), n = 24 - c0, r0 = strip_top >> 3;
    uint8_t r1 = strip_end ? strip_end >> 3 : 18;
    if (strip_n && (strip_c != c0 || strip_r != r0 || strip_e != r1)) strip_clear();
    const uint16_t *m = (strip_lcdc & 0x10 ? MAPS : MAPS_88) + (strip_lcdc & 0x40 ? 0x400 : 0);
    for (uint8_t r = r0; r < r1; r++)
        for (uint8_t c = 0; c < n; c++)
            SCR1[r * 32 + c0 + c] = m[(r - r0) * 32 + c];
    strip_c = c0; strip_r = r0; strip_n = n; strip_e = r1;
}
/* ---- the frame in two runs: the list (refresh.h, GB-IPS.md) ----
   An entry is done at WonderSwan line L and shows from the picture's row
   L + 1. With the frame in two runs, B's lines are the picture's rows 0 to
   n - 1 and A's lines 0 to 143 - n its rows n to 143:
   - the entries for rows up to n - 1 stay as they are (B's lines);
   - the entry for row n is done at B's last line, n - 1, and those after
     it at A's lines, their line less n; all of these with the screens' Y
     scroll n more (A's line c shows the picture's row c + n);
   - two entries are marked (bit 7 of the line: the interrupt does more
     at them, gb_line_entry_ips) and are there even with nothing to change:
     B's line 1 (the run ends at line n - 1: port 16h - line 1 as in
     tools/ipstest, which the console showed right) and B's last line (the
     sprite window as A's sprites want it, port 16h back to 158 when the
     line is over; a whole entry: screen 1's scroll too).
   The lines are below 128 in both runs (n is 41 or 81). */
static void ips_put(uint8_t line, uint8_t whole) {
    // an entry at this line if there is none: what is in force there
    uint8_t *p = list_made + 16, st[16];
    memcpy(st, list_made, 16);
    for (; p[0] != 0xFF && p[0] < line; p += 16) {
        if (p[9] == 0xFF) { st[1] = p[1]; st[2] = p[2]; }
        else memcpy(st, p, 16);
    }
    if (p[0] == line) {
        if (whole && p[9] == 0xFF) {    // (only the scroll: made whole)
            st[1] = p[1]; st[2] = p[2];
            memcpy(p, st, 16);
            p[0] = line;
        }
        return;
    }
    memmove(p + 16, p, out - p + 1);
    out += 16;
    memcpy(p, st, 16);
    p[0] = line;
    if (!whole) p[9] = 0xFF;
}
static void ips_list(void) {
    uint8_t n = refresh_split;
    ips_put(1, 0);
    ips_put(n - 1, 1);
    for (uint8_t *p = list_made + 16; p[0] != 0xFF; p += 16) {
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

static void make_list(void) {
    strip_ok = 0;
    strip_bad = 0;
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
        bool shown = (s->lcdc & 0x21) == 0x21 && s->wx < 167 && win_at != 0xFF;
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
                uint8_t *o = out;
                o[0] = from - 1;
                o[1] = s->scx - GB_X0;
                o[2] = s->scy;
                o[9] = 0xFF;
                out = o + 16;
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
    out[0] = 0xFF;
    if (strip_ok) strip_put();
    else if (strip_n) strip_clear();
    if (refresh_split) ips_list();
    made_split = refresh_split;
}

// the sprites' palettes (the background's is in the lists: it may change
// at a line)
static uint8_t last_obp0, last_obp1;
static void palettes(void) {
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
// (gb_asm.s: gbv_sprites_asm; in C it took a fifth of a frame's time)
// The sprites' size (LCDC bit 2) may change in the middle of the picture
// (dmg-acid2's mouth): each sprite has the size set at its top line, from
// a table by its Y (the line + 16), made from the frame's changes
/* ---- the frame in two runs: the sprites (refresh.h, GB-IPS.md) ----
   The WonderSwan takes the sprites' table once a frame, and both runs
   draw from it by their own line numbers: a sprite in the picture's rows
   n and after has to be n lines higher for A, and one in the rows before
   must not be drawn again by A's same lines. So a sprite is in the table
   once for each run it is seen in - for B as it is, marked "outside the
   sprite window"; for A n lines higher, "inside" as ever - and the window
   is nothing in B (the vertical blank sets it so) and the Game Boy's
   picture in A (B's last line's interrupt).
   B's sprites are then not cut at the picture's sides: one that is half
   out of it shows over the border - and in A's lines too, there, being
   outside the window. Over each such a black sprite is put (the first in
   the table: on top), when the border is black for sure (no bezel
   loaded: palette 8, whose color 0 is seen, is made all black).
   128 sprites at most: with more, no black ones; with still more the
   last are left out. */
#define IPS_KEEP ((uint8_t*) 0x9000)    // (the menu's MENU_KEEP, gb_main.c: free while the game runs)
uint8_t gbv_bezel_n;
static uint8_t ips_sprites(uint8_t n) {
    uint8_t split = refresh_split, cover = !gbv_bezel_n;
    uint16_t all = 0;
    uint8_t covers = 0;
    memcpy(IPS_KEEP, SPR_TABLE, (uint16_t) n * 4);
    const uint8_t *s = IPS_KEEP;
    for (uint8_t i = 0; i < n; i++, s += 4) {
        int16_t top = s[2] >= 200 ? (int16_t) s[2] - 256 : s[2];
        if (top < split) {
            all++;
            if (s[3] < GB_X0 || s[3] > GB_X0 + 152) covers++;
        }
        if (top + 7 >= split) all++;
    }
    if (!cover || all + covers > 128) covers = 0;
    uint8_t *o = SPR_TABLE, *c = o, left = 128 - covers;
    o += covers * 4;
    if (covers)
        for (uint8_t i = 0; i < 4; i++) WS_DISPLAY_COLOR_MEM(8)[i] = 0;
    s = IPS_KEEP;
    for (uint8_t i = 0; i < n && left; i++, s += 4) {
        int16_t top = s[2] >= 200 ? (int16_t) s[2] - 256 : s[2];
        if (top < split) {
            o[0] = s[0]; o[1] = s[1] | 0x10; o[2] = s[2]; o[3] = s[3];
            o += 4; left--;
            if (covers && (s[3] < GB_X0 || s[3] > GB_X0 + 152)) {
                // (tile 511 is no pattern of the Game Boy's: what it shows is all palette 8's black)
                c[0] = 0xFF; c[1] = 0x31; c[2] = s[2]; c[3] = s[3] < GB_X0 ? GB_X0 - 8 : GB_X0 + 160;
                c += 4;
            }
        }
        if (left && top + 7 >= split) {
            o[0] = s[0]; o[1] = s[1]; o[2] = s[2] - split; o[3] = s[3];
            o += 4; left--;
        }
    }
    return (o - SPR_TABLE) / 4;
}

#define SPR_TALL ((uint8_t*) 0xCB80)
static uint8_t tall_made = 0xFF;    // what the table is all filled with, FEh: not one value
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
    gbv_oam_hi = oam_kept ? 0xFF : 0;
    oam_kept = 0;
    uint8_t n = gbv_sprites_asm();
    if (refresh_split) n = ips_sprites(n);
    outportb(WS_SPR_COUNT_PORT, n);
}

/* ---- the border: black, or a bezel from /NILESWAN/GBBEZEL.BIN (patch 391)
   The two 32-pixel columns at the sides of the Game Boy's picture are
   screen 1's columns 0-3 and 24-27, rows 0-17. With a bezel their entries
   come from BEZEL_MAP (gb_main.c, bezel_load: up to 103 tiles of its own,
   WS tiles 976-1022 and 584-639 - the second ones screen 1's map rows
   18-31, never shown - and palettes 2, 3, 8-11); drawn by the hardware,
   nothing a frame. The figures (START + Y4) and the notes are written
   over the left one; it is put back when they go. */
// (gbv_bezel_n, declared above ips_sprites: the bezel's tiles loaded, 0 none)
uint8_t gbv_border_black;   // the menu's BORDER: 1 black even with a bezel
#define SIDE_BLACK (0x2000 | 511 | (1 << 9))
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

#define FONT_TILE 928
static const char __far font_set[] = " 0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ.:/-_()";

static void stat_put(uint8_t row, const char __far *t) {
    for (uint8_t c = 0; c < 4; c++) {
        uint8_t k = 0;
        if (*t) {
            for (uint8_t i = 0; font_set[i]; i++)
                if (font_set[i] == *t) { k = i; break; }
            t++;
        }
        SCR1[row * 32 + c] = 0x2000 | ((FONT_TILE + k) & 511) | (1 << 9);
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
        // (an image's regions still to copy, GB-AOT.md: a piece of one
        // while there are 24 lines or more to wait)
        if (drc_lz.left && (int16_t) (next_at - gbv_now_lines()) >= 24) gbd_aot_idle();
        // (the .dyn's blocks still to translate, gb_drc.c: one with 40
        // lines or more to wait. A block takes 64 on average by the
        // console's cycle count of patch 523 - gbswan, Black Castle's
        // first 185: 16,500 cycles - so the frame after may start late by
        // a block's rest, and waits that much less)
        if (gbd_dynq_i < gbd_dynq_n && (int16_t) (next_at - gbv_now_lines()) >= 40) gbd_dynq_step();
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
    // 142; the list is taken by the interrupt at line 144. A table still
    // being written at line 142 was half taken, and one written after it
    // was a frame behind its list (a figure whose patterns change, in
    // pieces for a frame now and then). So: the table is not begun when
    // it would not be done by line 142 (spr_lines: the most lines it has
    // taken, and two) - the frame then waits for the interrupt and is
    // shown a frame later, whole - and the list is ready after it.
    {
        static uint8_t spr_lines = 12;
        uint8_t l = inportb(0x02);
        if (l < 144 && (uint8_t) (l + spr_lines) >= 142) {
            uint16_t v = gbv_vblanks;
            gb_phase = GB_PHASE_IDLE;
            while (gbv_vblanks == v)
                ia16_halt();
            gb_phase = GB_PHASE_VIDEO;
            l = inportb(0x02);
        }
        sprites();
        list_ready = 1;
        uint8_t e = inportb(0x02);
        // (a long one - an interrupt in the middle - counts for a while,
        // not for good: a line less every 64 frames that took fewer, down
        // to 12. Until patch 342 it only grew: one long table, and from
        // then on more frames waited for the next vertical blank)
        static uint8_t spr_ok;
        if (e > l && (uint8_t) (e - l) < 60) {
            uint8_t n = e - l + 2;
            if (n > spr_lines) spr_lines = n, spr_ok = 0;
            else if (n < spr_lines && !(++spr_ok & 63) && spr_lines > 12) spr_lines--;
        }
    }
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
    gb_frame_keys();
    gb_phase = was;
}

void gbv_reset(void) {
    ia16_disable_irq();
    outportb(WS_DISPLAY_CTRL_PORT, 0);
    // tile 1023: color 0. Screen 1: clear in the middle (palette 4), black
    // at the sides (palette 1, where color 0 is seen and is black) or the
    // bezel
    memset((uint8_t*) 0x5FF0, 0, 16);
    // (rows 0-17 only: 18-31, never shown, may hold the bezel's tiles)
    for (uint8_t r = 0; r < 18; r++)
        for (uint8_t c = 0; c < 32; c++)
            SCR1[r * 32 + c] = c >= 4 && c < 24 ? 0x2000 | 511 | (4 << 9) : side_cell(r, c);
    strip_n = 0;
    for (uint8_t i = 0; i < 4; i++) {
        WS_DISPLAY_COLOR_MEM(1)[i] = i == 1 ? 0xFFF : 0x000;    // (color 1: the figures' white)
        WS_DISPLAY_COLOR_MEM(4)[i] = 0xFFF;
    }
    rebuild_maps();
    memset(SPR_TABLE, 0, 0x200);
    memset(TQ_IDX, 0, 384);
    memset(TQ_PIDX, 0, 384);
    gbv_tq_on = 0; gbv_tq_last = 0; tq_n = tq_cur = tq_pend = tq_mark = tq_left = 0; gbv_pw_last = 0;
    for (uint8_t i = 0; i < 40; i++)        // (gb_asm.s: the sprites' order, to start with the OAM's)
        ((uint8_t*) 0xCB00)[i] = i * 4;
    outportb(WS_SPR_BASE_PORT, 0x5800 >> 9);
    outportb(WS_SPR_FIRST_PORT, 0);
    outportb(WS_SPR_COUNT_PORT, 0);
    outportb(0x10, 0);
    outportb(0x11, 0);
    outportb(0x01, 0);      // the backdrop: palette 0's color 0
    outportb(WS_SCR2_WIN_X1_PORT, GB_X0); outportb(WS_SCR2_WIN_Y1_PORT, 0);
    outportb(WS_SCR2_WIN_X2_PORT, GB_X0 + 159); outportb(WS_SCR2_WIN_Y2_PORT, 143);
    outportb(WS_SPR_WIN_X1_PORT, GB_X0); outportb(WS_SPR_WIN_Y1_PORT, 0);
    outportb(WS_SPR_WIN_X2_PORT, GB_X0 + 159); outportb(WS_SPR_WIN_Y2_PORT, 143);
    obp_valid = 0;
    palettes();
    raw_first();
    make_list();
    list_ready = 1;
    next_at = gbv_now_lines();
    ws_int_set_handler(WS_INT_VBLANK, (ia16_int_handler_t) gb_vblank_entry);
    ws_int_set_handler(WS_INT_LINE_MATCH, (ia16_int_handler_t) (refresh_split ? gb_line_entry_ips : gb_line_entry));
    outportb(WS_DISPLAY_LINE_IRQ_PORT, 0xFF);
    ws_int_enable(WS_INT_ENABLE_VBLANK | WS_INT_ENABLE_LINE_MATCH);
    ia16_enable_irq();
}
