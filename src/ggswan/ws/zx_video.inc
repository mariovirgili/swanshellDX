/*
 * zxswan: the Spectrum's picture on the WonderSwan Color (included by
 * main.c in place of sg_video.inc).
 *
 * The picture, 256 x 192, is 32 x 24 cells of 8 x 8: each cell has a WS
 * tile of its own, 0-767 (internal RAM 4000h-9FFFh, 4 bits a pixel), and
 * screen 1's map shows them in their places once and for all. The tiles'
 * pixels are the Spectrum's colors themselves (0-7, 8-15 with BRIGHT),
 * palette 0. A cell's tile is made again when its bytes were written
 * (zx_platform_screen_write: zx.c's z80_write, every write to 4000h-
 * 5AFFh) or its FLASH changed phase. The WS shows 224 x 144 of it: the
 * view (gg_view_x, gg_view_y, moved as sgswan's), or all of its 192 lines
 * squeezed into the 144, lines 3 and 7 of each cell left out (sg_squeeze).
 * A cell's tile is then made with the six lines shown as its first six
 * rows (sg_sq_t, zx_cell_sq), a row of cells is 6 lines of the WS screen and
 * the line interrupt adds 2 to the Y scroll every six lines
 * (sg_line_entry, drc_asm.s: 23 interrupts a WS screen, as sg_video.inc's
 * since patch 513. Until patch 514 the tiles were whole here and the
 * scroll went on by 1 every three lines, 47 interrupts, for the same
 * picture). The tiles are all made again when the whole picture goes on
 * or off.
 *
 * Internal RAM (this build: sg_video.inc's places are free):
 *   DA00h-DCFFh  the cells to make again (a byte each)
 *   DD00h-DEDFh  the beeper's samples played (main.c PCM_OUT: 2 x 240)
 *   DEE0h        a cell to make again (zx_any)
 *   EC00h-EFFFh  the attributes' planes (zx_attr_init): 128 x 4 words
 */

#include "zx.h"

#define ZX_DIRTY ((uint8_t*) ZX_DIRTY_ADDR)   // (drc.h: drc.c marks them too)
#define ZX_ATTR ((uint16_t*) 0xEC00)
#define zx_any (*(volatile uint8_t*) ZX_ANY_ADDR)   // a cell to make again
static uint8_t zx_flash_was;    // zx.flash when the cells were last made

// (sg_video.inc's, which main.c knows in the SG-1000 builds: here inert)
uint8_t sg_squeeze;
static uint8_t sg_sq;
uint8_t sg_sq_t;                       // the tiles are the whole picture's (zx_cell_sq)
volatile uint8_t sg_sq_pend, sg_sq_act;
static uint8_t sg_diag;
static uint8_t sg_limit;
static uint8_t sg_spr_dirty;
static uint8_t sg_vx = 0xFF, sg_vy = 0xFF;
#define SG_TABLE_BANK SF_VRAM_BANK

// interrupts off, and back as they were
static inline uint16_t irq_save(void) {
#ifndef GGSWAN_HOST
    uint16_t f;
    __asm__ volatile ("pushf\n\tpop %0\n\tcli" : "=r" (f) :: "memory");
    return f;
#else
    return 0;
#endif
}
static inline void irq_restore(uint16_t f) {
#ifndef GGSWAN_HOST
    __asm__ volatile ("push %0\n\tpopf" :: "r" (f) : "memory");
#else
    (void) f;
#endif
}

// (the diagnostics main.c shows, as sg_video.inc's: K the cells made in
// the last second)
#define SG_DIAG __attribute__((unused))
static volatile uint8_t diag_late SG_DIAG, diag_ends SG_DIAG, diag_split_line SG_DIAG;
static uint16_t diag_commit, diag_splits;
volatile uint16_t diag_calls;
static uint16_t diag_regs SG_DIAG, diag_ram SG_DIAG;
static uint16_t diag_irq_line SG_DIAG, diag_vbl_pc SG_DIAG, diag_fg SG_DIAG;
static int16_t diag_left SG_DIAG;
static uint8_t diag_vbl_st SG_DIAG;
static bool diag_mode SG_DIAG;
enum { VP_PSG, VP_MAP, VP_LOG, VP_BACK, VP_SPR, VP_ALL, VP_N };
static uint16_t vp_lines[VP_N];
// a frame presented and not shown yet: the line interrupt at the end of
// the WS screen clears it
static volatile uint8_t frame_waiting;
#ifdef GGSWAN_HOST
volatile uint8_t act_line[1], act_val[1], act_n = 1;
uint32_t host_spr_builds, host_relayouts, host_backdrops;
#endif

uint16_t ws_map1_iram(void) {
    return IRAM_OFF(map1);
}
uint16_t ws_map2_iram(void) {
    return IRAM_OFF(map2);
}

// a byte of the picture written (zx.c z80_write)
void zx_platform_screen_write(uint16_t a) {
    uint16_t cell = a >= 0x5800 ? a - 0x5800 : (((a & 0x1800) >> 3) | (a & 0xFF));
    ZX_DIRTY[cell] = 1;
    zx_any = 1;
}

// (the Game Gear's and TMS9918A's platform calls: none of them here)
void gg_platform_vram_write(uint16_t a, uint8_t value) { (void) a; (void) value; }
uint8_t gg_platform_sprites_written(void) { return 0; }
uint8_t gg_platform_spg_written(void) { return 0; }
void gg_platform_vdp_reg(uint8_t r, uint8_t v) { (void) r; (void) v; }
void gg_platform_cram_write(uint8_t i) { (void) i; }
void gg_platform_vram_sync(void) {}
void gg_platform_vram_sync_at(uint16_t a) { (void) a; }
uint8_t gg_platform_vram_defer(uint16_t a, uint8_t value) { (void) a; (void) value; return 0; }
void log_commit_pending(void) {}
void gg_platform_line(uint16_t line) { (void) line; }

// the planes of an attribute (INK, PAPER, BRIGHT; FLASH is the cell's):
// a tile row's two words are P ^ (bits & X), P the PAPER's planes, X the
// INK's xor the PAPER's, the bits twice (a byte for each plane)
static void zx_attr_init(void) {
    for (uint8_t a = 0; a < 128; a++) {
        uint8_t b = (a & 0x40) ? 8 : 0;
        uint8_t ink = (a & 7) | b, paper = ((a >> 3) & 7) | b;
        uint16_t p01 = (paper & 1 ? 0x00FF : 0) | (paper & 2 ? 0xFF00 : 0);
        uint16_t p23 = (paper & 4 ? 0x00FF : 0) | (paper & 8 ? 0xFF00 : 0);
        uint16_t i01 = (ink & 1 ? 0x00FF : 0) | (ink & 2 ? 0xFF00 : 0);
        uint16_t i23 = (ink & 4 ? 0x00FF : 0) | (ink & 8 ? 0xFF00 : 0);
        uint16_t *t = ZX_ATTR + a * 4;
        t[0] = p01; t[1] = p01 ^ i01; t[2] = p23; t[3] = p23 ^ i23;
    }
}

// the cell's tile from the Spectrum's memory (sf_ram, the RAM window):
// whole (zx_cell), or the whole picture's (zx_cell_sq), each its own
// function - the whole one's code is what it was before patch 514
static inline __attribute__((always_inline)) void zx_cell_as(uint16_t cell, const uint8_t sq) {
    uint8_t row = cell >> 5, col = cell & 31;
    uint8_t at = zx_mem[0x5800 + cell];
    if ((at & 0x80) && zx.flash)
        at = (at & 0x40) | ((at & 7) << 3) | ((at >> 3) & 7);   // (INK and PAPER swapped)
    const uint16_t *t = ZX_ATTR + (at & 0x7F) * 4;
    uint16_t p01 = t[0], x01 = t[1], p23 = t[2], x23 = t[3];
    const uint8_t __far *src = zx_mem + (0x4000 | ((uint16_t) (row & 0x18) << 8) | ((row & 7) << 5) | col);
    uint16_t *dst = (uint16_t*) TILE_PTR(cell);
#ifndef GGSWAN_HOST
    // (the eight rows unrolled: a row's byte twice, AND the INK's planes,
    // XOR the PAPER's; ES the Spectrum's memory. The tile through SS: gcc-
    // ia16 keeps values in DS around an asm - Atic Atac's FLASH cells, a
    // value of their attribute there, wrote their rows into other tiles)
    static uint16_t zx_p23, zx_x23, zx_seg;
    zx_p23 = p23;
    zx_x23 = x23;
    zx_seg = FP_SEG(src);
    if (sq) {
        // (the whole picture's tile: lines 0-2 as rows 0-2, lines 4-6 as
        // rows 3-5; rows 6 and 7, shown only when a step of the scroll is
        // served late, are line 6 again)
        __asm__ volatile (
            "push %%es\n\t"
            "mov %[seg], %%es\n\t"
            ".irp k, 0, 1, 2\n\t"
            "mov %%es:(\\k * 256)(%%si), %%al\n\t"
            "mov %%al, %%ah\n\t"
            "mov %%ax, %%dx\n\t"
            "and %%cx, %%ax\n\t"
            "xor %%bx, %%ax\n\t"
            "mov %%ax, %%ss:(\\k * 4)(%%di)\n\t"
            "and %[x23], %%dx\n\t"
            "xor %[p23], %%dx\n\t"
            "mov %%dx, %%ss:(\\k * 4 + 2)(%%di)\n\t"
            ".endr\n\t"
            ".irp k, 4, 5, 6\n\t"
            "mov %%es:(\\k * 256)(%%si), %%al\n\t"
            "mov %%al, %%ah\n\t"
            "mov %%ax, %%dx\n\t"
            "and %%cx, %%ax\n\t"
            "xor %%bx, %%ax\n\t"
            "mov %%ax, %%ss:(\\k * 4 - 4)(%%di)\n\t"
            "and %[x23], %%dx\n\t"
            "xor %[p23], %%dx\n\t"
            "mov %%dx, %%ss:(\\k * 4 - 2)(%%di)\n\t"
            ".endr\n\t"
            "mov %%ax, %%ss:24(%%di)\n\t"
            "mov %%dx, %%ss:26(%%di)\n\t"
            "mov %%ax, %%ss:28(%%di)\n\t"
            "mov %%dx, %%ss:30(%%di)\n\t"
            "pop %%es"
            :
            : "S" (FP_OFF(src)), "D" (dst), "b" (p01), "c" (x01),
              [seg] "m" (zx_seg), [x23] "m" (zx_x23), [p23] "m" (zx_p23)
            : "ax", "dx", "memory"
        );
        return;
    }
    __asm__ volatile (
        "push %%es\n\t"
        "mov %[seg], %%es\n\t"
        ".irp k, 0, 1, 2, 3, 4, 5, 6, 7\n\t"
        "mov %%es:(\\k * 256)(%%si), %%al\n\t"
        "mov %%al, %%ah\n\t"
        "mov %%ax, %%dx\n\t"
        "and %%cx, %%ax\n\t"
        "xor %%bx, %%ax\n\t"
        "mov %%ax, %%ss:(\\k * 4)(%%di)\n\t"
        "and %[x23], %%dx\n\t"
        "xor %[p23], %%dx\n\t"
        "mov %%dx, %%ss:(\\k * 4 + 2)(%%di)\n\t"
        ".endr\n\t"
        "pop %%es"
        :
        : "S" (FP_OFF(src)), "D" (dst), "b" (p01), "c" (x01),
          [seg] "m" (zx_seg), [x23] "m" (zx_x23), [p23] "m" (zx_p23)
        : "ax", "dx", "memory"
    );
#else
    if (sq) {
        static const uint8_t line[8] = { 0, 1, 2, 4, 5, 6, 6, 6 };
        for (uint8_t y = 0; y < 8; y++) {
            uint16_t bb = src[line[y] * 256] * 0x0101u;
            *dst++ = p01 ^ (bb & x01);
            *dst++ = p23 ^ (bb & x23);
        }
        return;
    }
    for (uint8_t y = 0; y < 8; y++, src += 256) {
        uint16_t bb = *src * 0x0101u;
        *dst++ = p01 ^ (bb & x01);
        *dst++ = p23 ^ (bb & x23);
    }
#endif
}
static __attribute__((noinline)) void zx_cell(uint16_t cell) {
    zx_cell_as(cell, 0);
}
static __attribute__((noinline)) void zx_cell_sq(uint16_t cell) {
    zx_cell_as(cell, 1);
}

// (the cells to make again, with one function or the other: no test of
// sg_sq_t for each cell)
#define ZX_CELLS_FLASH(make) \
    for (uint16_t c = 0; c < 768; c++) { \
        if (ZX_DIRTY[c] || (zx_mem[0x5800 + c] & 0x80)) { \
            ZX_DIRTY[c] = 0; \
            make(c); \
            diag_commit++; \
        } \
    }
// (a row of 32 cells with none to make is seen in its 16 words: the scan
// of the 768 one by one was 12,000 cycles of every frame with a cell
// marked, patch 548)
#define ZX_CELLS_DIRTY(make) \
    for (uint16_t r = 0; r < 768; r += 32) { \
        const uint16_t *w = (const uint16_t*) (d + r); \
        if (!(w[0] | w[1] | w[2] | w[3] | w[4] | w[5] | w[6] | w[7] \
              | w[8] | w[9] | w[10] | w[11] | w[12] | w[13] | w[14] | w[15])) \
            continue; \
        for (uint16_t c = r; c < r + 32; c++) \
            if (d[c]) { \
                d[c] = 0; \
                make(c); \
                diag_commit++; \
            } \
    }
static void zx_cells(void) {
    if (zx.flash != zx_flash_was) {
        // Consume dirty and FLASH cells together on a phase change.
        zx_flash_was = zx.flash;
        zx_any = 0;
        if (sg_sq_t) {
            ZX_CELLS_FLASH(zx_cell_sq)
        } else {
            ZX_CELLS_FLASH(zx_cell)
        }
        return;
    }
    if (!zx_any)
        return;
    zx_any = 0;
    uint8_t *d = ZX_DIRTY;
    if (sg_sq_t) {
        ZX_CELLS_DIRTY(zx_cell_sq)
    } else {
        ZX_CELLS_DIRTY(zx_cell)
    }
}

#ifndef GGSWAN_HOST
// The line interrupt (line_irq_slow, drc_asm.s): the end of the WS screen,
// or a step of the squeezed picture (as sg_video.inc's)
void line_irq_slow(void);
void sg_line_entry(void);
void line_irq(void) {
    uint8_t l = inportb(WS_DISPLAY_LINE_PORT);
    if (sg_sq_act && l < GG_VIEW_H - 1) {
        // (a step of the whole picture: sg_line_entry does these; here
        // only if it could not)
        uint8_t k = (uint8_t) (l + 1) / 6;
        outportb(0x11, k * 2);
        k = k * 6 + 5;
        outportb(WS_DISPLAY_LINE_IRQ_PORT, k >= GG_VIEW_H - 1 ? GG_VIEW_H : k);
        ws_int_ack(WS_INT_ACK_LINE_MATCH);
        return;
    }
    sg_sq_act = sg_sq_pend;
    outportb(WS_SCR1_SCRL_X_PORT, sg_vx);
    outportb(0x11, sg_vy);
    outportb(WS_DISPLAY_LINE_IRQ_PORT, sg_sq_act ? 5 : GG_VIEW_H);
    frame_waiting = 0;
    end_done = 1;
    end_n++;
    ws_int_ack(WS_INT_ACK_LINE_MATCH);
}
#endif

// the Spectrum's 15 colors, 12 bits (0 and 8 black: 0 the WS's
// transparent one, the backdrop behind it black too)
static uint16_t zx_color12(uint8_t i) {
    uint8_t v = (i & 8) ? 0xF : 0xD;
    return (uint16_t) (((i & 2) ? v << 8 : 0) | ((i & 4) ? v << 4 : 0) | ((i & 1) ? v : 0));
}

GGSWAN_HOST_VISIBLE void video_init(void) {
    // the RAM window on the Spectrum's memory (sfswan's: zx_mem, sf_ram)
    ram_window_set(WS_CART_BANK_FLASH_ENABLE, SF_RAM_BANK);
    memset(TILE_PTR(0), 0, 768 * 32);
    memset(ZX_DIRTY, 1, 768);
    zx_any = 1;
    zx_attr_init();
    for (uint16_t i = 0; i < 32 * 32; i++) {
        map1[i] = i < 768 ? (uint16_t) (TILE_ENTRY(i) | PAL_ENTRY(0)) : (uint16_t) TILE_ENTRY(1023);
        map2[i] = WS_PRIO_BLANK;
    }
    for (uint8_t i = 0; i < 16; i++)
        WS_DISPLAY_COLOR_MEM(0)[i] = zx_color12(i);
    drc_st.prio_on = 1;   // (screen 2: the menu's and the figures' text only)
    uint16_t m1 = IRAM_OFF(map1), m2 = IRAM_OFF(map2);
    outportb(WS_SCR_BASE_PORT, ((m1 >> 11) & 0x0F) | (((m2 >> 11) & 0x0F) << 4));
    outportb(0x01, 0);    // (the backdrop: palette 0's color 0, black)
    outportb(0x08, 0);
    outportb(0x09, 0);
    outportb(0x0A, GG_VIEW_W - 1);
    outportb(0x0B, GG_VIEW_H - 1);
    outportb(0x10, gg_view_x);
    outportb(0x11, gg_view_y);
    outportb(0x12, 0);
    outportb(0x13, 0);
    memset(sprite_table, 0, 512);   // (no sprites)
    memset(sprite_table_b, 0, 512);
    outportb(0x04, (IRAM_OFF(sprite_table) >> 9) & 0x3F);
    outportb(0x05, 0);
    outportb(0x06, 0);
#ifndef GGSWAN_HOST
    ia16_disable_irq();
    ws_int_set_handler(WS_INT_LINE_MATCH, (ia16_int_handler_t) sg_line_entry);
    outportb(WS_DISPLAY_LINE_IRQ_PORT, GG_VIEW_H);
    ws_int_enable(WS_INT_ENABLE_LINE_MATCH);
    ia16_enable_irq();
#endif
}

static void zx_beep_frame(void);   // (main.c, after pcm_frame)
GGSWAN_HOST_VISIBLE void video_present(void);
static void pcm_frame(void);
// (patch 594) the frame's end: its sound. The picture has been taken on
// the way, zx_platform_picture
void gg_platform_frame_end(void) {
    zx_beep_frame();
    prof_phase = PROF_VIDEO;
    gg_platform_psg_flush();
    pcm_frame();
    prof_phase = PROF_OTHER;
}

// (patch 594) the picture, as the beam comes to row 20 (zx.h ZX_PIC_T;
// zx.c calls this between two runs of the processor): what the frame's
// end did until now, but for the sound
void zx_platform_picture(void) {
    uint8_t was = prof_phase;
    if (!frame_skip_now())
        video_present();
    prof_phase = was;
}

GGSWAN_HOST_VISIBLE void video_present(void) {
#ifndef GGSWAN_HOST
    if (frame_waiting) {
        prof_phase = PROF_IDLE;
        uint8_t w0 = inportb(WS_DISPLAY_LINE_PORT), v0 = vblanks;
        // (no HLT: an interrupt between the test and the HLT, the end
        // of the screen's own, was served and the HLT then slept until
        // the next one, a WS screen later - two VBlanks a picture, 30
        // frames a second, on the console; with STRETCH its steps woke it)
        while (frame_waiting) {}
        while (inportb(WS_DISPLAY_LINE_PORT) == GG_VIEW_H) {}
        drc_stat_op[12]++;
        drc_stat_op_lines[12] += wait_lines(w0);
        drc_stat_op[0] += (uint8_t) (vblanks - v0);   // (the WS frames it spanned)
    }
#endif
    prof_phase = PROF_VIDEO;
    uint8_t sq = sg_squeeze;
    if (sq != sg_sq_t) {
        // (the whole picture's tiles have six of a cell's lines: every
        // tile again)
        sg_sq_t = sq;
        memset(ZX_DIRTY, 1, 768);
        zx_any = 1;
    }
    zx_cells();
    sg_vx = gg_view_x;
    sg_vy = sq ? 0 : gg_view_y;
    sg_sq = sq;
#ifndef GGSWAN_HOST
    {
        uint16_t f = irq_save();
        sg_sq_pend = sg_sq;
        frame_waiting = 1;
        irq_restore(f);
    }
#else
    outportb(0x10, sg_vx);
    outportb(0x11, sg_vy);
    frame_waiting = 1;
#endif
    outportb(0x00, 0x01 | 0x02);   // (screens 1 and 2, no sprites)
    prof_phase = PROF_OTHER;
}
