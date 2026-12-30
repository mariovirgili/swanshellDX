/**
 * sgswan - SG-1000 emulator for the WonderSwan (nileswan)
 * The TMS9918A on the WonderSwan's screen 1 and sprites: main.c includes
 * this in place of the Game Gear's video (built with -DGGSWAN_SG1000). See
 * SG1000.md.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * Nothing of the TMS9918A's VRAM can be shown as it is: its patterns are 1
 * bit a pixel, their colors elsewhere (the Game Gear's VRAM is the WS's
 * tiles). The VRAM is kept as the game writes it, outside the internal RAM
 * (the 16 KiB after the ROM in its PSRAM bank, through the RAM window:
 * gg_vram), and the screen is made from it at the end of every frame:
 *
 *   - a write only sets a bit, one for 8 bytes of VRAM (sg_dirty);
 *   - the background is screen 1, an entry a character. A pattern with
 *     its colors becomes a tile when a character in the view first shows
 *     it: a key (which pattern, which colors: the character's number, with
 *     its third of the screen in Graphics II) has a slot, a tile of the
 *     WS, as long as characters in the view show it; a slot nobody shows
 *     waits in a ring with its tile, and is taken for another key only
 *     when its turn comes (a game that scrolls finds most of its tiles
 *     there again);
 *   - at the end of the frame: the slots whose pattern or color bytes
 *     were written are drawn again, then the characters whose names were
 *     written get their slot;
 *   - sprites: WS sprites, of tiles drawn in the sprite's color, one set
 *     for each pattern and color on the screen ("kind").
 *
 * No line effects: the chip has none (no scrolling, no line interrupt).
 * Text mode (40 columns of 6 pixels) is not drawn. The four sprites to a
 * line are not enforced: the WS shows them all.
 */

/* === What the rest of main.c shares with the Game Gear's video === */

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

// (diagnostics, as the Game Gear's: show_fps. Here K is the tiles drawn in
// the last second, M the background slots in use)
#define WS_LINES refresh_lines   // (159 at 75 Hz: refresh.h)
#define SG_DIAG __attribute__((unused))
static volatile uint8_t diag_late SG_DIAG, diag_ends SG_DIAG, diag_split_line SG_DIAG;
static uint16_t diag_commit, diag_splits;
volatile uint16_t diag_calls;
static uint16_t diag_regs SG_DIAG, diag_ram SG_DIAG;
static uint16_t diag_irq_line SG_DIAG, diag_vbl_pc SG_DIAG, diag_fg SG_DIAG;
static int16_t diag_left SG_DIAG;
static uint8_t diag_vbl_st SG_DIAG;
static bool diag_mode SG_DIAG;
// Y1 (Y up) held at the start: the diagnostics (FPS, the recompiler's
// numbers) on screen 2, over the sides of the picture. Else nothing:
// main.c writes them only while drc_st.prio_on is 0 (the Game Gear's
// "screen 2 holds the background's priority tiles")
static uint8_t sg_diag;
enum { VP_PSG, VP_MAP, VP_LOG, VP_BACK, VP_SPR, VP_ALL, VP_N };
static uint16_t vp_lines[VP_N];
static uint8_t vp_mark;
static inline uint8_t vp_lap(uint8_t part) {
    uint8_t l = inportb(WS_DISPLAY_LINE_PORT);
    uint8_t d = l >= vp_mark ? l - vp_mark : l + WS_LINES - vp_mark;
    vp_lines[part] += d;
    vp_mark = l;
    return d;
}
// a frame presented and not shown yet: the line interrupt at the end of
// the WS screen clears it
static volatile uint8_t frame_waiting;
#ifdef GGSWAN_HOST
// (the PC tools written for the Game Gear's scroll splits: none here)
volatile uint8_t act_line[1], act_val[1], act_n = 1;
uint32_t host_spr_builds, host_relayouts, host_backdrops;
#endif

uint16_t ws_map1_iram(void) {
    return IRAM_OFF(map1);
}
uint16_t ws_map2_iram(void) {
    return IRAM_OFF(map2);
}

/* === Tables === */

// tiles 0-159: the sprites' (a kind takes 1, 4 or 16 of them); the
// background's slots: 160-511, then 816-1021 (after the font: where the
// Game Gear's builds have the recompiler's buffer, drc_rt.c).
// cvswan (patch 537): 160-511, then 580-973, with the font after them
// (main.c, FONT_TILE). Its work RAM is 1 KiB: from 8880h to 9FFFh of the
// internal RAM, tiles 580-767, there was nothing once the game runs
// (load_rom's buffer before that). 746 slots in all, more than the 696
// places of the whole picture (below): Popeye's, which has a character
// of its own in nearly every place, lost its last rows with 558.
#define SG_SPR_TILES 160
#define SG_BG_FIRST SG_SPR_TILES
#define SG_NSLOT_LO (512 - SG_BG_FIRST)
#ifdef GGSWAN_COLECO
#define SG_BG_HIGH 580
#define SG_BG_END 974
#else
#define SG_BG_HIGH 816
#define SG_BG_END 1022
#endif
#define SG_NSLOT (SG_NSLOT_LO + SG_BG_END - SG_BG_HIGH)
// (for the numbers in the assembly below: the expression as text)
#define SG_STR_(x) #x
#define SG_STR(x) SG_STR_(x)
#define SG_NONE 0xFFFF
#define SG_BLANK TILE_ENTRY(1023)        // (screen 1: nothing there)
static inline uint16_t sg_slot_tile(uint16_t s) {
    return s < SG_NSLOT_LO ? SG_BG_FIRST + s : SG_BG_HIGH - SG_NSLOT_LO + s;
}
static inline uint16_t sg_slot_entry(uint16_t s) {
    uint16_t t = sg_slot_tile(s);
    return TILE_ENTRY(t);
}
static inline uint16_t sg_entry_slot(uint16_t e) {
    return (e & 0x2000) ? (e & 0x1FF) + 512 - SG_BG_HIGH + SG_NSLOT_LO : e - SG_BG_FIRST;
}
#ifdef GGSWAN_COLECO
_Static_assert(TILE_ADDR(SG_BG_HIGH) == 0x8880 && FONT_TILE == SG_BG_END && FONT_TILE + 48 == 1022 && SG_NSLOT == 746, "cvswan: tiles");
#else
_Static_assert(FONT_TILE + 48 <= SG_BG_HIGH && TILE_ADDR(SG_BG_HIGH) == 0xA600 && SG_BG_END == 1022 && SG_NSLOT == 558, "sgswan: tiles");
#endif
/*
 * The slots' tables are not in the internal RAM (there is no room left:
 * tiles, the work RAM, the recompiler's buffer and caches) but in the
 * PSRAM bank after the ROM's, through the RAM window: only inside
 * video_present, between sg_tab_open() and sg_tab_close(), where the
 * window is moved there. The VRAM (the ROM's bank, where the window
 * normally is) is then read through the ROM's first window (sg_vr): what
 * the frame's end needs of it is all reading.
 */
#define SG_TABLE_BANK (GG_PSRAM_FIRST_BANK + 1)
static uint16_t __far *sg_slot_of;     // [1024] key -> slot
static uint16_t __far *sg_slot_key;    // [SG_NSLOT] slot -> key
static uint16_t __far *sg_slot_ref;    // [SG_NSLOT] characters showing it
static uint16_t __far *sg_ring;        // [SG_NSLOT] the slots nobody shows
static uint8_t __far *sg_slot_fl;      // [SG_NSLOT] 1 in the ring, 2 drawn in this pass
static uint16_t __far *sg_done;        // [SG_DONE_MAX] the slots drawn in this pass
#define SG_DONE_MAX 256
static const uint8_t __far *sg_vr;     // the VRAM, to read while the tables are open
static inline void sg_tab_open(void) {
    outportb(WS_CART_BANK_FLASH_PORT, WS_CART_BANK_FLASH_ENABLE);
    outportw(WS_CART_EXTBANK_RAM_PORT, SG_TABLE_BANK);
}
static inline void sg_tab_close(void) {
    ws_ram_window_restore();
}
// what was written to the VRAM (drc.h: the recompiler's routine for the
// data port sets them too): a byte for 16 bytes of it, a byte for 512
#define sg_dirty ((uint8_t*) IRAM(SG_DIRTY_ADDR))
#define sg_page ((uint8_t*) IRAM(SG_PAGE_ADDR))
#define sg_any (*(uint8_t*) IRAM(SG_ANY_ADDR))

uint16_t sg_ring_head, sg_ring_n;
static uint16_t sg_done_n;         // slots drawn in this pass
static uint8_t sg_starved;             // a character found no slot
// the tables as the screen was made with (sg_tables)
static uint8_t sg_m = 0xFF;            // SG_MODE_*, or 4: text mode
static uint16_t sg_nt, sg_pg, sg_ct, sg_pmask, sg_cmask, sg_kmask;
static uint16_t sg_spg, sg_sat;
// Graphics I: a character's key is its pattern's place in the half of the
// VRAM the patterns' table is in - its name, and in bits 8-9 which of the
// four tables of that half (patch 504). A table that moves to another of
// them (BC's Quest for Tires scrolls its ground so, around four tables)
// shows other keys: the tiles of the one left stay as they are, in the
// ring, for when it comes back.
static uint16_t sg_g1b;                // the half's start: sg_pg & 2000h
static uint16_t sg_g1k;                // the table's part of the keys
uint8_t sg_g1use[4];                   // the tables a tile was made from
static uint8_t sg_big, sg_mag;         // sprites of 16x16, magnified
// the view as the screen was made with, and its characters
static uint8_t sg_vx = 0xFF, sg_vy = 0xFF;
/*
 * The whole picture (START + Y3 (Y down), as smsswan's): its 192 lines in
 * the WonderSwan's 144, one line in four left out - lines 3 and 7 of each
 * character. The view is all of the 24 rows, each 6 WS lines high: a
 * tile is made with the character's lines 0, 1, 2, 4, 5 and 6 as its
 * first six rows (sg_sq_t, sg_sq_pack), and the line interrupt adds 2 to
 * the Y scroll every six lines (sg_line_entry, drc_asm.s; 23 interrupts
 * a WS screen. Until patch 513 the tiles were whole and the scroll went
 * on by 1 every three lines: 47 interrupts, 8% of the console's time,
 * for the same picture). A sprite keeps its height: only where it is is
 * scaled, so the pieces of a tall figure overlap by a quarter. A screen
 * may then show more different characters than there are tiles (29 x 24
 * = 696 places, 558 tiles; not cvswan's 746): the ones that find none
 * are left empty (sg_starved). Not in text mode, which has a tile for
 * each place of its 29 x 19.
 * Which two lines of a character are left out is sg_sq_pack's alone (and
 * sg_dirty_tiles_asm's copy of it), with sg_sq_line for the sprites:
 * lines 1 and 5 keep the letters' middle bar ("PLAYER" reads "PLAYCR"
 * with 3 and 7) but take the rungs off Donkey Kong's ladders.
 */
uint8_t sg_squeeze;                    // wanted (read_keys)
static uint8_t sg_sq;                  // as the view and the sprites are made
uint8_t sg_sq_t;                       // as the tiles are made (sg_dirty_tiles_asm)
volatile uint8_t sg_sq_pend, sg_sq_act;   // presented; on the WS's screen (drc_asm.s)
// the WS line of a line of the picture, squeezed (lines 3, 7, 11... are
// the ones left out: they give the line before)
static inline int16_t sg_sq_line(int16_t p) {
    return p - ((p + 1) >> 2);
}
// a tile of the whole picture: the character's lines 4-6 to rows 3-5.
// Row 6, shown only when a step of the scroll is served late, is then
// the last line shown again
static inline void sg_sq_pack(uint16_t *t) {
    t[6] = t[8]; t[7] = t[9];
    t[8] = t[10]; t[9] = t[11];
    t[10] = t[12]; t[11] = t[13];
}
static uint8_t sg_c0, sg_c1, sg_r0, sg_r1;
static uint8_t sg_spr_dirty = 1;

// the four planes of a pixel's color, a byte each (FFh: the bit is set),
// as the two words of a tile's row
static const uint16_t sg_plane_lo[16] = {
    0x0000, 0x00FF, 0xFF00, 0xFFFF, 0x0000, 0x00FF, 0xFF00, 0xFFFF,
    0x0000, 0x00FF, 0xFF00, 0xFFFF, 0x0000, 0x00FF, 0xFF00, 0xFFFF
};
static const uint16_t sg_plane_hi[16] = {
    0x0000, 0x0000, 0x0000, 0x0000, 0x00FF, 0x00FF, 0x00FF, 0x00FF,
    0xFF00, 0xFF00, 0xFF00, 0xFF00, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF
};
#ifndef GGSWAN_HOST
// interleaved { lo, hi } words per color 0..15 for drc_asm.s tile converters
const uint16_t sg_plane4[32] = {
    0x0000, 0x0000,  0x00FF, 0x0000,  0xFF00, 0x0000,  0xFFFF, 0x0000,
    0x0000, 0x00FF,  0x00FF, 0x00FF,  0xFF00, 0x00FF,  0xFFFF, 0x00FF,
    0x0000, 0xFF00,  0x00FF, 0xFF00,  0xFF00, 0xFF00,  0xFFFF, 0xFF00,
    0x0000, 0xFFFF,  0x00FF, 0xFFFF,  0xFF00, 0xFFFF,  0xFFFF, 0xFFFF
};
uint16_t sg_conv_ct, sg_conv_xhi;
uint8_t sg_conv_lk, sg_conv_cnt;
void sg_conv_g2_asm(uint16_t dst, uint16_t pg_off);
void sg_conv_g1_asm(uint16_t dst, uint16_t pg_off);
uint16_t sg_kind_conv_asm(uint16_t dst, uint16_t src_off);
typedef struct {
    const uint8_t *sat;     // +0:  128-byte SAT copy in IRAM
    uint8_t *vis_k;         // +2:  [32] hit kind, 0xFF miss, 0xFE skipped
    int16_t *vis_xy;        // +4:  [64] interleaved { x, y } per sprite
    uint32_t *hid;          // +6:  [32] hidden-line bitmasks (when lim != 0)
    uint8_t *s;             // +8:  current sprite table write pointer
    uint8_t *end;           // +10: end of sprite table (table + 512)
    uint16_t spg_base;      // +12: sg_spg >> 3
    int16_t side;           // +14: (sg_big ? 16 : 8) * (sg_mag ? 2 : 1)
    int16_t max_y;          // +16: sg_sq ? 192 : 144
    uint8_t vx;             // +18: sg_vx
    uint8_t vy;             // +19: sg_vy
    uint8_t pat_mask;       // +20: sg_big ? 0xFC : 0xFF
    uint8_t lim;            // +21: 0 or 1
    uint8_t flags;          // +22: bit 0 big, bit 1 mag, bit 2 sq
    uint8_t n_sat;          // +23: valid SAT entries before 0xD0 (0..32)
    uint8_t idx;            // +24: current sprite index in pass 2
    uint8_t kind_max;       // +25: sg_kind_max
    uint16_t last_key;      // +26: scratch for pass 1 consecutive-key cache
    uint8_t last_k;         // +28: scratch for pass 1 consecutive-key result
    uint8_t pad;            // +29
} sg_spr_ctx_t;
_Static_assert(sizeof(sg_spr_ctx_t) == 30 && __builtin_offsetof(sg_spr_ctx_t, last_k) == 28, "sg_spr_ctx_t");
void sg_spr_pass1_asm(sg_spr_ctx_t *ctx);
void sg_spr_pass2_asm(sg_spr_ctx_t *ctx);
#endif
// 4 pixels twice as wide
static const uint8_t sg_wide[16] = {
    0x00, 0x03, 0x0C, 0x0F, 0x30, 0x33, 0x3C, 0x3F,
    0xC0, 0xC3, 0xCC, 0xCF, 0xF0, 0xF3, 0xFC, 0xFF
};

void gg_platform_vram_write(uint16_t a, uint8_t value) {
    (void) value;
    sg_dirty[a >> 4] = 1;
    sg_page[a >> 9] = 1;
    sg_any = 1;
}

// (for sg_sprite_status, gg.h: the sprite table or the sprites' patterns
// written since the frame was presented, where these marks are cleared)
uint8_t gg_platform_sprites_written(void) {
    if (!sg_any)
        return 0;
    const uint8_t *d = sg_page + ((gg.vdp.reg[6] & 7) << 2);
    if (d[0] | d[1] | d[2] | d[3])
        return 1;
    d = sg_dirty + (gg_sat_base() >> 4);
    for (uint8_t i = 0; i < 8; i++)
        if (d[i])
            return 1;
    return 0;
}

uint8_t gg_platform_spg_written(void) {
    if (!sg_any)
        return 0;
    const uint8_t *d = sg_page + ((gg.vdp.reg[6] & 7) << 2);
    return (d[0] | d[1] | d[2] | d[3]) != 0;
}

void gg_platform_vdp_reg(uint8_t r, uint8_t v) {
    (void) r; (void) v;   // (looked at when the frame is presented: sg_tables)
}
void gg_platform_cram_write(uint8_t i) { (void) i; }
void gg_platform_vram_sync(void) {}
void gg_platform_vram_sync_at(uint16_t a) { (void) a; }
uint8_t gg_platform_vram_defer(uint16_t a, uint8_t value) { (void) a; (void) value; return 0; }
void log_commit_pending(void) {}
#ifdef GGSWAN_HOST
void host_late_commit(void) {}
#endif

void gg_platform_line(uint16_t line) {
    // (only called on the PC tests, which stop at every line)
#ifdef GGSWAN_HOST
    host_line_hook(line);
#else
    (void) line;
#endif
}

/* === Background === */

// the key of a character: SG_NONE when nothing is drawn (display off, text)
static inline uint16_t sg_key(uint8_t row, uint8_t name) {
    switch (sg_m) {
    case SG_MODE_G2: return (name | ((uint16_t) (row >> 3) << 8)) & sg_kmask;
    case SG_MODE_G1: return name | sg_g1k;
    case SG_MODE_MC: return name | ((uint16_t) (row & 3) << 8);
    default: return SG_NONE;
    }
}

// the tile of a slot from the VRAM
static void sg_convert(uint16_t slot, uint16_t key) {
    uint16_t *t = (uint16_t*) TILE_PTR(sg_slot_tile(slot));
    diag_commit++;
#ifndef GGSWAN_HOST
    if (sg_m == SG_MODE_G2) {
        sg_conv_ct = (uint16_t) (0xC000u + sg_ct + ((key & sg_cmask) << 3));
        sg_conv_g2_asm((uint16_t) (uintptr_t) t, (uint16_t) (0xC000u + sg_pg + ((key & sg_pmask) << 3)));
        if (sg_sq_t)
            sg_sq_pack(t);
        return;
    }
    if (sg_m == SG_MODE_G1) {
        sg_g1use[key >> 8] = 1;
        sg_conv_lk = sg_vr[(sg_ct + ((key & 0xFF) >> 3)) & 0x3FFF];
        sg_conv_g1_asm((uint16_t) (uintptr_t) t, (uint16_t) (0xC000u + ((sg_g1b + (key << 3)) & 0x3FFF)));
        if (sg_sq_t)
            sg_sq_pack(t);
        return;
    }
#endif
    uint16_t *t0 = t;
    if (sg_m == SG_MODE_G2) {
        uint8_t p[8], c[8];
        _fmemcpy(p, sg_vr + sg_pg + ((key & sg_pmask) << 3), 8);
        _fmemcpy(c, sg_vr + sg_ct + ((key & sg_cmask) << 3), 8);
        for (uint8_t r = 0; r < 8; r++) {
            uint16_t pp = p[r] * 0x0101u;
            uint8_t k = c[r];
            *t++ = (pp & sg_plane_lo[k >> 4]) | (~pp & sg_plane_lo[k & 15]);
            *t++ = (pp & sg_plane_hi[k >> 4]) | (~pp & sg_plane_hi[k & 15]);
        }
    } else if (sg_m == SG_MODE_G1) {
        uint8_t p[8];
        sg_g1use[key >> 8] = 1;
        _fmemcpy(p, sg_vr + ((sg_g1b + (key << 3)) & 0x3FFF), 8);
        uint8_t k = sg_vr[(sg_ct + ((key & 0xFF) >> 3)) & 0x3FFF];
        uint16_t fl = sg_plane_lo[k >> 4], fh = sg_plane_hi[k >> 4];
        uint16_t bl = sg_plane_lo[k & 15], bh = sg_plane_hi[k & 15];
        for (uint8_t r = 0; r < 8; r++) {
            uint16_t pp = p[r] * 0x0101u;
            *t++ = (pp & fl) | (~pp & bl);
            *t++ = (pp & fh) | (~pp & bh);
        }
    } else {
        uint8_t p[8];
        // multicolor: two bytes of the pattern, 4 rows each, a color for
        // the left 4 pixels and one for the right
        _fmemcpy(p, sg_vr + ((sg_pg + ((key & 0xFF) << 3) + ((key >> 8) << 1)) & 0x3FFF), 2);
        for (uint8_t r = 0; r < 8; r++) {
            uint8_t k = p[r >> 2];
            *t++ = (sg_plane_lo[k >> 4] & 0xF0F0) | (sg_plane_lo[k & 15] & 0x0F0F);
            *t++ = (sg_plane_hi[k >> 4] & 0xF0F0) | (sg_plane_hi[k & 15] & 0x0F0F);
        }
    }
    if (sg_sq_t)
        sg_sq_pack(t0);
}

static void sg_pool_reset(void) {
    for (uint16_t k = 0; k < 1024; k++)
        sg_slot_of[k] = SG_NONE;
    for (uint16_t s = 0; s < SG_NSLOT; s++) {
        sg_slot_key[s] = SG_NONE;
        sg_slot_ref[s] = 0;
        sg_ring[s] = s;
        sg_slot_fl[s] = 1;
    }
    sg_ring_head = 0;
    sg_ring_n = SG_NSLOT;
    for (uint16_t i = 0; i < 32 * 32; i++)
        map1[i] = SG_BLANK;
    sg_starved = 0;
    sg_g1use[0] = sg_g1use[1] = sg_g1use[2] = sg_g1use[3] = 0;
}

static inline void sg_unref(uint16_t s) {
    if (--sg_slot_ref[s] == 0 && !(sg_slot_fl[s] & 1)) {
        uint16_t at = sg_ring_head + sg_ring_n;
        if (at >= SG_NSLOT)
            at -= SG_NSLOT;
        sg_ring[at] = s;
        sg_ring_n++;
        sg_slot_fl[s] |= 1;
    }
}

#define SG_MOVED 0x8000u   // (in sg_slot_key of an old slot: its new one)

// a slot for a key that has none: the one that waited longest
static uint16_t sg_alloc(uint16_t key) {
    while (sg_ring_n) {
        uint16_t s = sg_ring[sg_ring_head];
        if (++sg_ring_head == SG_NSLOT)
            sg_ring_head = 0;
        sg_ring_n--;
        sg_slot_fl[s] &= ~5;   // (4: sg_pool_remake sets it on the ones it takes)
        if (sg_slot_ref[s])
            continue;   // (shown again since it came here)
        if (sg_slot_key[s] != SG_NONE && !(sg_slot_key[s] & SG_MOVED))
            sg_slot_of[sg_slot_key[s]] = SG_NONE;   // (moved: sg_pool_remake)
        sg_slot_key[s] = key;
        sg_slot_of[key] = s;
        sg_convert(s, key);
        return s;
    }
    return SG_NONE;
}

/*
 * The patterns' (or colors') table moved, nothing else: BC's Quest for
 * Tires scrolls its ground by moving the patterns' table every 18 frames.
 * sg_pool_reset blanked the whole map first, and making the tiles again
 * takes the WonderSwan more than a frame, so the background went black
 * (the sprites left) a tenth of a second each time; made again in place
 * (patch 367), the mountains changed over a few frames, piece by piece.
 * The keys stay the same here. Each slot shown gets a free slot of its
 * own, its tile made there from the new table while the screen still
 * shows the old ones (patch 368); then sg_relayout moves each character
 * to its new slot and its name of now together, and the old slots go
 * back to the ring (sg_pool_remake_end). The map was first moved to the
 * new slots with the old names (368-372): BC's ground goes back 6
 * pixels when the table goes from 3 to 0, the names 8 forward with it,
 * and that state showed for a WS screen until the relayout (seen on the
 * console and in nileswan-emu, and in wsrun with real-time interrupts).
 * Slots shown nowhere forget their keys. When the free slots run out,
 * the rest are made again in place.
 */
// the next slot from s on that has a key (SG_NSLOT: none): REPE SCASW.
// The passes below went over all 558 slots through the far pointers, three
// times a move of the tables: some 50,000 cycles of the 200,000 a move of
// BC's Quest took (patch 504). A hundred slots or so have a key.
static inline uint16_t sg_keyed_from(uint16_t s) {
    if (s >= SG_NSLOT)
        return SG_NSLOT;
#ifndef GGSWAN_HOST
    uint16_t cx = SG_NSLOT - s;
    uint16_t di = FP_OFF(sg_slot_key) + (s << 1);
    __asm__ volatile (
        "pushw %%es\n\t"
        "movw %%dx, %%es\n\t"
        "cld\n\t"
        "movw $0xFFFF, %%ax\n\t"
        "repe scasw\n\t"
        "je 1f\n\t"
        "incw %%cx\n"
        "1:\n\t"
        "popw %%es"
        : "+c" (cx), "+D" (di) : "d" (FP_SEG(sg_slot_key)) : "ax", "cc", "memory");
    return SG_NSLOT - cx;
#else
    while (s < SG_NSLOT && sg_slot_key[s] == SG_NONE)
        s++;
    return s;
#endif
}

static uint8_t sg_remade;   // (sg_pool_remake_end after the relayout)
static void sg_pool_remake(void) {
    // (Graphics I: only the tables of the tiles made here have a key after it)
    sg_g1use[0] = sg_g1use[1] = sg_g1use[2] = sg_g1use[3] = 0;
    for (uint16_t s = sg_keyed_from(0); s < SG_NSLOT; s = sg_keyed_from(s + 1)) {
        uint16_t key = sg_slot_key[s];
        if ((key & SG_MOVED) || (sg_slot_fl[s] & 4))
            continue;   // (4: a new slot of this pass)
        if (!sg_slot_ref[s]) {
            // (a tile of the old table shown nowhere: forgotten, or the
            // relayout would take it for its key. One taken by sg_alloc
            // before the pass came to it was forgotten there)
            sg_slot_of[key] = SG_NONE;
            sg_slot_key[s] = SG_NONE;
            continue;
        }
        uint16_t s2 = sg_alloc(key);   // (made there; slot_of[key] = s2)
        if (s2 == SG_NONE) {
            sg_slot_of[key] = s;
            sg_convert(s, key);
            continue;
        }
        sg_slot_fl[s2] |= 4;
        sg_slot_key[s] = SG_MOVED | s2;
    }
    sg_remade = 1;
}

// after sg_relayout: the old slots (shown nowhere now) back to the ring,
// the new ones no character took there too, keeping their tiles
static void sg_pool_remake_end(void) {
    sg_remade = 0;
    for (uint16_t s = sg_keyed_from(0); s < SG_NSLOT; s = sg_keyed_from(s + 1)) {
        uint16_t key = sg_slot_key[s];
        uint8_t fresh = sg_slot_fl[s] & 4;
        sg_slot_fl[s] &= ~4;
        if (sg_slot_ref[s])
            continue;
        if (key & SG_MOVED) {
            sg_slot_key[s] = SG_NONE;
        } else if (!fresh) {
            // (a tile of the old table: forgotten)
            sg_slot_of[key] = SG_NONE;
            sg_slot_key[s] = SG_NONE;
            continue;   // (in the ring already: unref'd)
        }
        sg_slot_ref[s] = 1;
        sg_unref(s);   // (to the ring, if not there yet)
    }
}

// a character of the view: the slot of its name now
static void sg_cell(uint8_t row, uint8_t col, uint8_t name) {
    uint16_t *m = &map1[row * 32 + col];
    uint16_t old = *m, e = SG_BLANK;
    uint16_t key = sg_key(row, name);
    if (key != SG_NONE) {
        uint16_t s = sg_slot_of[key];
        if (s == SG_NONE)
            s = sg_alloc(key);
        if (s == SG_NONE) {
            sg_starved = 1;
        } else {
            e = sg_slot_entry(s);
            if (e == old)
                return;
            sg_slot_ref[s]++;
        }
    }
    if (e == old)
        return;
    *m = e;
    if (old != SG_BLANK)
        sg_unref(sg_entry_slot(old));
}

#ifndef GGSWAN_HOST
// (drc_asm.s has SG_BG_HIGH as SG_A_BG_HIGH, by the same #ifdef)
_Static_assert(SG_BG_FIRST == 160 && SG_NSLOT_LO == 352 && SG_NSLOT <= 1024
               && SG_BLANK == 0x21FF, "drc_asm.s: sg_nt_span_asm constants");
uint16_t sg_nt_par[2];   // [0]: lo=len, hi=row_or_hi; [1]: row_mask
uint8_t sg_nt_span_asm(uint16_t *map_ptr, const uint8_t *names);
#endif

// Update a contiguous horizontal span of characters in row (requires sg_tab_open).
static void sg_nt_span(uint8_t row, uint8_t col, const uint8_t *names, uint8_t len) {
#ifndef GGSWAN_HOST
    uint8_t or_hi = sg_m == SG_MODE_G2 ? (row >> 3) : sg_m == SG_MODE_MC ? (row & 3) : (uint8_t) (sg_g1k >> 8);
    uint16_t mask = sg_m == SG_MODE_G2 ? sg_kmask : 0x03FF;
    uint16_t *mp = &map1[(uint16_t) row * 32 + col];
    sg_nt_par[1] = mask;
    while (len) {
        sg_nt_par[0] = (uint16_t) len | ((uint16_t) or_hi << 8);
        uint8_t rem = sg_nt_span_asm(mp, names);
        if (!rem)
            return;
        uint8_t done = len - rem;
        sg_cell(row, col + done, names[done]);
        done++;
        col += done; mp += done; names += done; len -= done;
    }
#else
    for (uint8_t k = 0; k < len; k++)
        sg_cell(row, col + k, names[k]);
#endif
}

// the characters of the view, all of them (the view moved to other
// characters, the tables changed, a character had found no slot)
static void sg_relayout(void) {
    uint8_t names[32];
#ifdef GGSWAN_HOST
    host_relayouts++;
#endif
    sg_starved = 0;
    // (first the ones that left the view: their slots for the others.
    // Only the rows and the columns outside it are looked at: all 768
    // places were, each against the view's four sides)
    for (uint8_t row = 0; row < 24; row++) {
        uint16_t *m = &map1[row * 32];
        uint8_t in = row >= sg_r0 && row <= sg_r1;
        for (uint8_t col = 0; col < 32; col++, m++) {
            if (in && col == sg_c0) {
                col = sg_c1;
                m += sg_c1 - sg_c0;
                continue;
            }
            if (*m == SG_BLANK)
                continue;
            sg_unref(sg_entry_slot(*m));
            *m = SG_BLANK;
        }
    }
    for (uint8_t row = sg_r0; row <= sg_r1; row++) {
        _fmemcpy(names, sg_vr + ((sg_nt + row * 32) & 0x3FFF), 32);
        sg_nt_span(row, sg_c0, names + sg_c0, (uint8_t) (sg_c1 - sg_c0 + 1));
    }
}

// a slot's pattern or colors were written
static void sg_key_dirty(uint16_t key) {
    uint16_t s = sg_slot_of[key];
    if (s == SG_NONE || (sg_slot_fl[s] & 2))
        return;
    if (!sg_slot_ref[s]) {
        // (nobody shows it: it waits in the ring, with no tile now)
        sg_slot_of[key] = SG_NONE;
        sg_slot_key[s] = SG_NONE;
        return;
    }
    sg_convert(s, key);
    sg_slot_fl[s] |= 2;
    if (sg_done_n < SG_DONE_MAX)
        sg_done[sg_done_n] = s;
    sg_done_n++;
}

// 8 bytes of VRAM at a were written: the tiles made from them
static void sg_unit_tiles(uint16_t a) {
    uint16_t off;
    switch (sg_m) {
    case SG_MODE_G2:
        // (a character's pattern: the keys of the three thirds that the
        // masks send there, often one)
        off = a - sg_pg;
        if (off < 0x1800) {
            uint16_t ch = off >> 3;
            for (uint16_t t = 0; t < 0x300; t += 0x100) {
                uint16_t k = ((ch & 0xFF) | t) & sg_kmask;
                if ((k & sg_pmask) == ch)
                    sg_key_dirty(k);
            }
        }
        off = a - sg_ct;
        if (off < 0x1800) {
            uint16_t ch = off >> 3;
            for (uint16_t t = 0; t < 0x300; t += 0x100) {
                uint16_t k = ((ch & 0xFF) | t) & sg_kmask;
                if ((k & sg_cmask) == ch)
                    sg_key_dirty(k);
            }
        }
        break;
    case SG_MODE_G1:
        // (a pattern of any of the half's four tables: its own key)
        off = a - sg_g1b;
        if (off < 0x2000)
            sg_key_dirty(off >> 3);
        off = a - sg_ct;
        if (off < 32)   // (a color byte for 8 patterns, of every table)
            for (uint8_t t = 0; t < 4; t++) {
                if (!sg_g1use[t])
                    continue;
                for (uint16_t k = off << 3; k < (off << 3) + 64 && k < 256; k++)
                    sg_key_dirty(k | ((uint16_t) t << 8));
            }
        break;
    case SG_MODE_MC:
        off = a - sg_pg;
        if (off < 0x800)
            for (uint16_t r = 0; r < 0x400; r += 0x100)
                sg_key_dirty((off >> 3) | r);
        break;
    }
}

#ifndef GGSWAN_HOST
_Static_assert(SG_NSLOT_LO == 352 && SG_NSLOT <= 1024 && SG_DONE_MAX == 256
               && SG_DIRTY_ADDR == 0xFA00 && SG_PAGE_ADDR == 0xD900,
               "sg_dirty_tiles_asm: fixed offsets");

// V30MZ dirty-tile pass for SG_MODE_G2 and SG_MODE_G1 (requires sg_tab_open).
// Keeps DS = 0x0000 (IRAM) and ES = 0x1000 (SG_TABLE_BANK), switching ES = 0x2000
// (sg_vr) only while converting a referenced tile.
__attribute__((noinline)) static void sg_dirty_tiles_asm(void) {
    __asm__ volatile (
        "pushw %%bp\n\t"
        "pushw %%bx\n\t"
        "pushw %%cx\n\t"
        "pushw %%dx\n\t"
        "pushw %%si\n\t"
        "pushw %%di\n\t"
        "pushw %%es\n\t"
        "cld\n\t"
        "movw $0x1000, %%ax\n\t"
        "movw %%ax, %%es\n\t"

        "xorw %%cx, %%cx\n\t"                 /* CX = pg (0..31) */
    "1:\n\t"                                  /* .page_loop */
        "movw %%cx, %%bx\n\t"
        "cmpb $0, 0xD900(%%bx)\n\t"           /* sg_page[pg] */
        "je 9f\n\t"                           /* .next_page */
        "movw %%cx, %%ax\n\t"
        "shlw $9, %%ax\n\t"                   /* AX = pa = pg << 9 */

        "cmpb $%c[mode_g2], %[sg_m]\n\t"
        "jne 2f\n\t"
        "movw %%ax, %%dx\n\t"
        "subw %[sg_pg], %%dx\n\t"
        "cmpw $0x1800, %%dx\n\t"
        "jb 3f\n\t"
        "movw %%ax, %%dx\n\t"
        "subw %[sg_ct], %%dx\n\t"
        "cmpw $0x1800, %%dx\n\t"
        "jae 9f\n\t"
        "jmp 3f\n\t"
    "2:\n\t"                                  /* SG_MODE_G1: the half's tables a tile was made from */
        "movw %%ax, %%dx\n\t"
        "subw %[sg_g1b], %%dx\n\t"
        "cmpw $0x2000, %%dx\n\t"
        "jae 14f\n\t"
        "movb %%dh, %%bl\n\t"
        "shrb $3, %%bl\n\t"
        "xorb %%bh, %%bh\n\t"
        "cmpb $0, %c[g1use](%%bx)\n\t"
        "jne 3f\n\t"
    "14:\n\t"
        "movw %[sg_ct], %%bx\n\t"
        "shrw $9, %%bx\n\t"
        "cmpw %%bx, %%cx\n\t"
        "jne 9f\n\t"

    "3:\n\t"                                  /* .scan_units */
        "pushw %%cx\n\t"                      /* save pg */
        "movw %%cx, %%si\n\t"
        "shlw $5, %%si\n\t"
        "addw $0xFA00, %%si\n\t"              /* SI = &sg_dirty[pg << 5] (32-byte aligned) */
    "4:\n\t"                                  /* .unit_loop */
        "cmpb $0, (%%si)\n\t"
        "jne 40f\n\t"                         /* dirty unit */
    "8:\n\t"                                  /* .next_unit */
        "incw %%si\n\t"
        "testw $0x1F, %%si\n\t"               /* the page's 32 units done */
        "jnz 4b\n\t"
        "popw %%cx\n\t"                       /* restore pg */
        "jmp 9f\n\t"
    "40:\n\t"
        "movw %%si, %%ax\n\t"
        "subw $0xFA00, %%ax\n\t"
        "shlw $4, %%ax\n\t"                   /* AX = a = (pg << 9) + (u << 4) */
        "pushw %%ax\n\t"                      /* [sp+2] = a */
        "pushw %%si\n\t"                      /* [sp+0] = dirty ptr */

        "cmpb $%c[mode_g2], %[sg_m]\n\t"
        "jne 6f\n\t"                          /* .g1_unit */

        /* --- G2 unit (a and a + 8) --- */
        "movw %%ax, %%dx\n\t"
        "subw %[sg_pg], %%dx\n\t"
        "cmpw $0x1800, %%dx\n\t"
        "jae 5f\n\t"                          /* .g2_check_ct */
        "shrw $3, %%dx\n\t"                   /* DX = ch */
        "movw %[sg_pmask], %%bx\n\t"
        "andw %[sg_kmask], %%bx\n\t"
        "cmpw $0x03FF, %%bx\n\t"
        "jne 10f\n\t"
        "movw %%dx, %%ax\n\t"
        "call 20f\n\t"                        /* key_dirty(ch) */
        "movw %%dx, %%ax\n\t"
        "incw %%ax\n\t"
        "call 20f\n\t"                        /* key_dirty(ch + 1) */
        "jmp 5f\n\t"
    "10:\n\t"
        "movw %[sg_pmask], %%cx\n\t"
        "call 15f\n\t"                        /* g2_masked(ch) */
        "incw %%dx\n\t"
        "call 15f\n\t"                        /* g2_masked(ch + 1) */

    "5:\n\t"                                  /* .g2_check_ct */
        "movw %%sp, %%bx\n\t"
        "movw 2(%%bx), %%dx\n\t"              /* DX = a */
        "subw %[sg_ct], %%dx\n\t"
        "cmpw $0x1800, %%dx\n\t"
        "jae 7f\n\t"                          /* .unit_done */
        "shrw $3, %%dx\n\t"                   /* DX = ch */
        "movw %[sg_cmask], %%bx\n\t"
        "andw %[sg_kmask], %%bx\n\t"
        "cmpw $0x03FF, %%bx\n\t"
        "jne 11f\n\t"
        "movw %%dx, %%ax\n\t"
        "call 20f\n\t"                        /* key_dirty(ch) */
        "movw %%dx, %%ax\n\t"
        "incw %%ax\n\t"
        "call 20f\n\t"                        /* key_dirty(ch + 1) */
        "jmp 7f\n\t"
    "11:\n\t"
        "movw %[sg_cmask], %%cx\n\t"
        "call 15f\n\t"                        /* g2_masked(ch) */
        "incw %%dx\n\t"
        "call 15f\n\t"                        /* g2_masked(ch + 1) */
        "jmp 7f\n\t"

        /* --- G1 unit (a and a + 8) --- */
    "6:\n\t"                                  /* .g1_unit */
        "movw %%ax, %%dx\n\t"
        "subw %[sg_g1b], %%dx\n\t"
        "cmpw $0x2000, %%dx\n\t"
        "jae 12f\n\t"
        "shrw $3, %%dx\n\t"                   /* DX = the key: the table and ch */
        "movw %%dx, %%ax\n\t"
        "call 20f\n\t"                        /* key_dirty(ch) */
        "movw %%dx, %%ax\n\t"
        "incw %%ax\n\t"
        "call 20f\n\t"                        /* key_dirty(ch + 1) */
    "12:\n\t"
        "movw %%sp, %%bx\n\t"
        "movw 2(%%bx), %%ax\n\t"              /* AX = a */
        "subw %[sg_ct], %%ax\n\t"
        "cmpw $32, %%ax\n\t"
        "jae 7f\n\t"
        "shlw $3, %%ax\n\t"                   /* AX = k_start (0 or 128) */
        "xorw %%bx, %%bx\n\t"                 /* BX = the table (0..3) */
    "18:\n\t"
        "cmpb $0, %c[g1use](%%bx)\n\t"
        "je 19f\n\t"
        "movw $128, %%cx\n\t"
    "13:\n\t"
        "pushw %%ax\n\t"
        "pushw %%bx\n\t"
        "pushw %%cx\n\t"
        "call 20f\n\t"
        "popw %%cx\n\t"
        "popw %%bx\n\t"
        "popw %%ax\n\t"
        "incw %%ax\n\t"
        "loop 13b\n\t"
        "subw $128, %%ax\n\t"
    "19:\n\t"
        "addw $0x0100, %%ax\n\t"              /* the same characters of the next table */
        "incw %%bx\n\t"
        "cmpw $4, %%bx\n\t"
        "jb 18b\n\t"

    "7:\n\t"                                  /* .unit_done */
        "popw %%si\n\t"
        "popw %%ax\n\t"
        "jmp 8b\n\t"
    "9:\n\t"                                  /* .next_page */
        "incw %%cx\n\t"
        "cmpw $32, %%cx\n\t"
        "jb 1b\n\t"

        /* Clear bit 2 (0x02) of sg_slot_fl for converted slots */
        "movw %[sg_done_n], %%cx\n\t"
        "jcxz 32f\n\t"
        "cmpw $256, %%cx\n\t"
        "ja 31f\n\t"
        "xorw %%si, %%si\n\t"
    "30:\n\t"
        "movw %%es:0x2800(%%si), %%bx\n\t"    /* sg_done[i] */
        "andb $0xFD, %%es:0x2000(%%bx)\n\t"   /* sg_slot_fl[s] &= ~2 */
        "addw $2, %%si\n\t"
        "loop 30b\n\t"
        "jmp 32f\n\t"
    "31:\n\t"
        "movw $" SG_STR(SG_NSLOT) ", %%cx\n\t"
        "xorw %%bx, %%bx\n\t"
    "33:\n\t"
        "andb $0xFD, %%es:0x2000(%%bx)\n\t"
        "incw %%bx\n\t"
        "loop 33b\n\t"
    "32:\n\t"
        "jmp 99f\n\t"

        /* --- Helper 15: G2 masked thirds (DX = ch, CX = pmask/cmask) --- */
    "15:\n\t"
        "xorw %%di, %%di\n\t"                 /* DI = t (0x000, 0x100, 0x200) */
    "16:\n\t"
        "movw %%dx, %%ax\n\t"
        "xorb %%ah, %%ah\n\t"
        "orw %%di, %%ax\n\t"
        "andw %[sg_kmask], %%ax\n\t"          /* AX = k */
        "movw %%ax, %%bx\n\t"
        "andw %%cx, %%bx\n\t"
        "cmpw %%dx, %%bx\n\t"
        "jne 17f\n\t"
        "pushw %%cx\n\t"
        "pushw %%dx\n\t"
        "pushw %%di\n\t"
        "call 20f\n\t"
        "popw %%di\n\t"
        "popw %%dx\n\t"
        "popw %%cx\n\t"
    "17:\n\t"
        "addw $0x0100, %%di\n\t"
        "cmpw $0x0300, %%di\n\t"
        "jb 16b\n\t"
        "ret\n\t"

        /* --- Helper 20: key_dirty(AX = key), ES = 0x1000, DS = 0x0000 --- */
    "20:\n\t"
        "pushw %%dx\n\t"                       /* (Claude: the callers keep ch in DX) */
        "movw %%ax, %%bx\n\t"
        "shlw $1, %%bx\n\t"
        "movw %%es:(%%bx), %%bx\n\t"          /* BX = s = sg_slot_of[key] */
        "cmpw $0xFFFF, %%bx\n\t"
        "je 29f\n\t"
        "testb $2, %%es:0x2000(%%bx)\n\t"     /* sg_slot_fl[s] & 2 */
        "jnz 29f\n\t"
        "shlw $1, %%bx\n\t"
        "cmpw $0, %%es:0x1000(%%bx)\n\t"      /* sg_slot_ref[s] */
        "je 28f\n\t"
        "shrw $1, %%bx\n\t"                   /* BX = s */

        /* Convert slot BX with key AX into IRAM tile (DS:DI) */
        "pushw %%bx\n\t"
        "movw %%bx, %%di\n\t"
        "shlw $5, %%di\n\t"
        "addw $0x5400, %%di\n\t"              /* TILE_ADDR(160 + s) */
        "cmpw $352, %%bx\n\t"
        "jb 21f\n\t"
        "addw $" SG_STR(((SG_BG_HIGH - 512) * 32)) ", %%di\n\t"   /* TILE_ADDR(SG_BG_HIGH - 352 + s) */
    "21:\n\t"
        "movw $0x2000, %%dx\n\t"
        "movw %%dx, %%es\n\t"                 /* ES = 0x2000 (sg_vr) */
        "cmpb $%c[mode_g2], %[sg_m]\n\t"
        "jne 23f\n\t"                         /* G1 */

        /* G2 8-row converter */
        "movw %%ax, %%si\n\t"
        "andw %[sg_pmask], %%si\n\t"
        "shlw $3, %%si\n\t"
        "addw %[sg_pg], %%si\n\t"
        "addw $0xC000, %%si\n\t"              /* SI = pg_off */
        "andw %[sg_cmask], %%ax\n\t"
        "shlw $3, %%ax\n\t"
        "addw %[sg_ct], %%ax\n\t"
        "addw $0xC000, %%ax\n\t"
        "movw %%ax, %%bx\n\t"                 /* BX = ct_off */
        "movb %%es:(%%bx), %%al\n\t"          /* row 0's color byte */
    "27:\n\t"                                 /* a new color byte in AL */
        "movb %%al, %[conv_lk]\n\t"
        "pushw %%bx\n\t"
        "movw %%ax, %%bx\n\t"
        "andw $0x000F, %%bx\n\t"
        "shlw $2, %%bx\n\t"
        "movw %c[plane4](%%bx), %%dx\n\t"     /* DX = bl */
        "movw %c[plane4]+2(%%bx), %%bp\n\t"   /* BP = bh */
        "andw $0x00F0, %%ax\n\t"
        "shrw $2, %%ax\n\t"
        "xchgw %%ax, %%bx\n\t"
        "movw %c[plane4](%%bx), %%cx\n\t"     /* CX = fl */
        "xorw %%dx, %%cx\n\t"                 /* CX = fl ^ bl */
        "movw %c[plane4]+2(%%bx), %%ax\n\t"   /* AX = fh */
        "xorw %%bp, %%ax\n\t"                 /* AX = fh ^ bh */
        "movw %%ax, %[conv_xhi]\n\t"
        "popw %%bx\n\t"
    "22:\n\t"                                 /* a row: ((pat & (f ^ b)) ^ b) */
        "incw %%bx\n\t"
        ".byte 0x26\n\t"
        "lodsb\n\t"
        "movb %%al, %%ah\n\t"
        "pushw %%ax\n\t"
        "andw %%cx, %%ax\n\t"
        "xorw %%dx, %%ax\n\t"
        "movw %%ax, (%%di)\n\t"
        "popw %%ax\n\t"
        "andw %[conv_xhi], %%ax\n\t"
        "xorw %%bp, %%ax\n\t"
        "movw %%ax, 2(%%di)\n\t"
        "addw $4, %%di\n\t"
        "testw $0x1F, %%di\n\t"               /* 8 rows done (DI starts 32-byte aligned) */
        "jz 25f\n\t"
        "movb %%es:(%%bx), %%al\n\t"
        "cmpb %[conv_lk], %%al\n\t"
        "je 22b\n\t"
        "jmp 27b\n\t"

        /* G1 8-row converter */
    "23:\n\t"
        "movw %%ax, %%si\n\t"
        "shlw $3, %%si\n\t"
        "addw %[sg_g1b], %%si\n\t"
        "andw $0x3FFF, %%si\n\t"
        "addw $0xC000, %%si\n\t"              /* SI = pg_off */
        "movw %%ax, %%bx\n\t"
        "shrw $3, %%bx\n\t"
        "andw $0x001F, %%bx\n\t"              /* (the key's bits 8-9: the table) */
        "addw %[sg_ct], %%bx\n\t"
        "andw $0x3FFF, %%bx\n\t"
        "movb %%es:0xC000(%%bx), %%al\n\t"    /* AL = color byte */
        "movw %%ax, %%bx\n\t"
        "andw $0x000F, %%bx\n\t"
        "shlw $2, %%bx\n\t"
        "movw %c[plane4](%%bx), %%dx\n\t"     /* DX = bl */
        "movw %c[plane4]+2(%%bx), %%bp\n\t"   /* BP = bh */
        "andw $0x00F0, %%ax\n\t"
        "shrw $2, %%ax\n\t"
        "xchgw %%ax, %%bx\n\t"
        "movw %c[plane4](%%bx), %%cx\n\t"     /* CX = fl */
        "xorw %%dx, %%cx\n\t"                 /* CX = fl ^ bl */
        "movw %c[plane4]+2(%%bx), %%bx\n\t"   /* BX = fh */
        "xorw %%bp, %%bx\n\t"                 /* BX = fh ^ bh */
    "24:\n\t"                                 /* a row: ((pat & (f ^ b)) ^ b) */
        ".byte 0x26\n\t"
        "lodsb\n\t"
        "movb %%al, %%ah\n\t"
        "pushw %%ax\n\t"
        "andw %%cx, %%ax\n\t"
        "xorw %%dx, %%ax\n\t"
        "movw %%ax, (%%di)\n\t"
        "popw %%ax\n\t"
        "andw %%bx, %%ax\n\t"
        "xorw %%bp, %%ax\n\t"
        "movw %%ax, 2(%%di)\n\t"
        "addw $4, %%di\n\t"
        "testw $0x1F, %%di\n\t"               /* 8 rows done (DI starts 32-byte aligned) */
        "jnz 24b\n\t"

    "25:\n\t"
        "cmpb $0, %[sq_t]\n\t"
        "je 35f\n\t"
        /* the whole picture (sg_sq_pack): rows 4-6 to 3-5 */
        "pushw %%ds\n\t"
        "popw %%es\n\t"
        "leaw -16(%%di), %%si\n\t"
        "subw $20, %%di\n\t"
        "movw $6, %%cx\n\t"
        "rep movsw\n\t"
    "35:\n\t"
        "movw $0x1000, %%dx\n\t"
        "movw %%dx, %%es\n\t"                 /* restore ES = 0x1000 */
        "popw %%bx\n\t"                       /* restore BX = s */
        "orb $2, %%es:0x2000(%%bx)\n\t"       /* sg_slot_fl[s] |= 2 */
        "movw %[sg_done_n], %%di\n\t"
        "cmpw $256, %%di\n\t"
        "jae 26f\n\t"
        "shlw $1, %%di\n\t"
        "movw %%bx, %%es:0x2800(%%di)\n\t"    /* sg_done[sg_done_n] = s */
    "26:\n\t"
        "incw %[sg_done_n]\n\t"
        "incw %[diag_commit]\n\t"
        "popw %%dx\n\t"
        "ret\n\t"

    "28:\n\t"                                 /* unreferenced: BX = s * 2, AX = key */
        "movw $0xFFFF, %%es:0x0800(%%bx)\n\t" /* sg_slot_key[s] = SG_NONE */
        "movw %%ax, %%bx\n\t"
        "shlw $1, %%bx\n\t"
        "movw $0xFFFF, %%es:(%%bx)\n\t"       /* sg_slot_of[key] = SG_NONE */
    "29:\n\t"
        "popw %%dx\n\t"
        "ret\n\t"

    "99:\n\t"
        "popw %%es\n\t"
        "popw %%di\n\t"
        "popw %%si\n\t"
        "popw %%dx\n\t"
        "popw %%cx\n\t"
        "popw %%bx\n\t"
        "popw %%bp\n\t"
        : [sg_done_n] "+m" (sg_done_n),
          [diag_commit] "+m" (diag_commit),
          [conv_lk] "+m" (sg_conv_lk),
          [conv_xhi] "+m" (sg_conv_xhi)
        : [sg_m] "m" (sg_m),
          [sg_pg] "m" (sg_pg),
          [sg_g1b] "m" (sg_g1b),
          [g1use] "i" (sg_g1use),
          [sg_ct] "m" (sg_ct),
          [sg_pmask] "m" (sg_pmask),
          [sg_cmask] "m" (sg_cmask),
          [sg_kmask] "m" (sg_kmask),
          [sq_t] "m" (sg_sq_t),
          [plane4] "i" (sg_plane4),
          [mode_g2] "i" (SG_MODE_G2)
        : "ax", "cc", "memory"
    );
}
#endif

// the registers: what changed since the screen was made (1: the tiles are
// no longer what they were, everything again)
static uint8_t sg_tab_moved;
static uint8_t sg_tables(void) {
    const uint8_t *reg = gg.vdp.reg;
    uint8_t m = sg_mode();
    uint16_t nt = gg_name_table_base(), pg, ct, pm = 0x3FF, cm = 0x3FF;
    if (m == SG_MODE_TEXT)
        m = 4;
    if (m == SG_MODE_G2) {
        cm = ((reg[3] & 0x7F) << 3) | 7;
        pm = ((reg[4] & 3) << 8) | (cm & 0xFF);
        pg = (reg[4] & 4) << 11;
        ct = (reg[3] & 0x80) << 6;
    } else {
        pg = (reg[4] & 7) << 11;
        ct = (uint16_t) reg[3] << 6;
    }
    uint16_t spg = (reg[6] & 7) << 11, sat = gg_sat_base();
    uint8_t big = (reg[1] & 0x02) != 0, mag = (reg[1] & 0x01) != 0;
    if (spg != sg_spg || big != sg_big || mag != sg_mag) {
        sg_spg = spg; sg_sat = sat; sg_big = big; sg_mag = mag;
        sg_spr_dirty = 2;   // (the kinds too)
    } else if (sat != sg_sat) {
        // (the attribute table moved, the patterns not: the kinds stay.
        // R-Type (MSX) moves it every frame: every kind was dropped and
        // made again each time)
        sg_sat = sat;
        if (!sg_spr_dirty)
            sg_spr_dirty = 1;
    }
    if (m == sg_m && nt == sg_nt && pg == sg_pg && ct == sg_ct && pm == sg_pmask && cm == sg_cmask)
        return 0;
    // (a name table elsewhere with the same tiles: only the characters)
    uint8_t all = !(m == sg_m && pg == sg_pg && ct == sg_ct && pm == sg_pmask && cm == sg_cmask);
    // (Graphics I, the patterns' table at another of its half's four: the
    // characters have other keys, the tiles made are still good - sg_g1k)
    if (all && m == SG_MODE_G1 && sg_m == SG_MODE_G1 && ct == sg_ct && !((pg ^ sg_pg) & 0x2000))
        all = 0;
    // (only the patterns' or the colors' table moved, the same mode and
    // masks: the same keys, each slot's tile made again in place)
    sg_tab_moved = all && m == sg_m && m != 4 && pm == sg_pmask && cm == sg_cmask;
    sg_m = m; sg_nt = nt; sg_pg = pg; sg_ct = ct; sg_pmask = pm; sg_cmask = cm;
    sg_g1b = pg & 0x2000;
    sg_g1k = (pg & 0x1800) >> 3;
    sg_kmask = pm | cm;
    return 1 + all;
}

/* === Text mode === */

/*
 * 40 characters of 6 pixels to a line, 24 lines: 240 pixels in the middle
 * of the 256 (8 of the backdrop's color on each side), one color for all
 * the text (register 7's high half) on the backdrop's. A character does
 * not fall on a WonderSwan tile: a tile of the screen shows the end of
 * one and the start of the next, in one of three ways (the 8 pixels start
 * 0, 2 or 4 pixels into a character). So no pool of tiles shared by
 * what looks the same: every tile of the screen in the view has its own
 * (the view is 29 by 19 at most: 551 of the 558), found by its place (row
 * and column, modulo 19 and 29: a tile that leaves the view on one side
 * gives its place to the one that enters on the other, so that moving the
 * view draws only what comes in). The tables of the other modes keep,
 * for each of these tiles, which place of the screen it is drawing
 * (sg_slot_ref: + 1; 0: none) and the two characters it was made from
 * (sg_slot_key). No sprites in this mode.
 */
#define SG_TXT_COLS 29
#define SG_TXT_ROWS 19
_Static_assert(SG_TXT_COLS * SG_TXT_ROWS <= SG_NSLOT, "sgswan: a tile for each place of the view");
static uint8_t sg_txt_fg = 0xFF;       // the text's color as drawn

static void sg_text_cell(uint8_t row, uint8_t col, const uint8_t *names) {
    uint16_t at = (uint16_t) row * 32 + col;
    if (col == 0 || col == 31) {
        map1[at] = SG_BLANK;       // (the sides)
        return;
    }
    uint8_t px = (uint8_t) ((col - 1) * 8);   // its first pixel of the line's 240
    uint8_t k = px / 6, phase = px % 6;
    uint16_t want = names[k] | ((uint16_t) names[k + 1] << 8);
    uint16_t slot = (uint16_t) (row % SG_TXT_ROWS) * SG_TXT_COLS + col % SG_TXT_COLS;
    if (sg_slot_ref[slot] == at + 1 && sg_slot_key[slot] == want)
        return;
    sg_slot_ref[slot] = at + 1;
    sg_slot_key[slot] = want;
    // the 6 pixels of the first character and of the second in a row of
    // 12, the tile's 8 from where it starts
    uint8_t pa[8], pb[8];
    uint16_t *t = (uint16_t*) TILE_PTR(sg_slot_tile(slot));
    uint16_t fl = sg_plane_lo[sg_txt_fg], fh = sg_plane_hi[sg_txt_fg];
    _fmemcpy(pa, sg_vr + ((sg_pg + ((uint16_t) (want & 0xFF) << 3)) & 0x3FFF), 8);
    _fmemcpy(pb, sg_vr + ((sg_pg + ((want >> 8) << 3)) & 0x3FFF), 8);
    uint8_t sh = 4 - phase;
    for (uint8_t r = 0; r < 8; r++) {
        uint16_t w = ((uint16_t) (pa[r] & 0xFC) << 4) | (pb[r] >> 2);
        uint16_t pp = (uint8_t) (w >> sh) * 0x0101u;
        *t++ = pp & fl;
        *t++ = pp & fh;
    }
    diag_commit++;
    map1[at] = sg_slot_entry(slot);
}

// all: the mode was entered, the view shows other tiles, or (2) nothing
// drawn before is good
static void sg_text_present(uint8_t all) {
    uint8_t names[41];
    uint32_t rows = 0;   // the lines with characters written
    uint8_t fg = gg.vdp.reg[7] >> 4;
    if (fg != sg_txt_fg) {
        sg_txt_fg = fg;
        all = 2;
    }
    if (sg_any) {
        // the patterns written: everything again (a font being loaded)
        const uint8_t *d = sg_page + (sg_pg >> 9);
        if (d[0] | d[1] | d[2] | d[3])
            all = 2;
        d = sg_dirty + (sg_nt >> 4);
        for (uint8_t u = 0; u < 60; u++)
            if (d[u]) {
                // (16 characters from 16 * u: one line or two)
                rows |= (uint32_t) 1 << ((uint16_t) u * 16 / 40);
                rows |= (uint32_t) 1 << (((uint16_t) u * 16 + 15) / 40);
            }
    }
    if (all == 2)
        for (uint16_t i = 0; i < SG_TXT_COLS * SG_TXT_ROWS; i++)
            sg_slot_ref[i] = 0;
    if (all)
        rows = 0xFFFFFF;
    if (!rows)
        return;
    names[40] = 0;
    for (uint8_t row = sg_r0; row <= sg_r1; row++) {
        if (!((rows >> row) & 1))
            continue;
        _fmemcpy(names, sg_vr + sg_nt + (uint16_t) row * 40, 40);
        for (uint8_t col = sg_c0; col <= sg_c1; col++)
            sg_text_cell(row, col, names);
    }
}

/* === Sprites === */

static uint8_t spr_back = 1;   // the table to build next: 1 sprite_table_b
static uint8_t spr_port04, spr_count, spr_ready;
// the kinds: the tiles of a pattern in a color (pattern address / 8, the
// color in bits 12-15)
#define SG_KINDS 40
#ifdef GGSWAN_HOST
#define SG_KIND_STORAGE static
#else
#define SG_KIND_STORAGE
#endif
SG_KIND_STORAGE uint16_t sg_kind_key[SG_KINDS];
// (with the four sprites to a line: the lines of it not drawn, bit r its
// line r; 0: all of it, the kind every sprite has without the limit)
SG_KIND_STORAGE uint32_t sg_kind_mask[SG_KINDS];
// START + Y3 (Y down): the chip's four sprites to a line, the fifth and
// the ones after it not drawn there (the games' flicker), or all of them
// (the WonderSwan draws 32 to a line). The status register says the same
// either way (sg_vdp.c).
static uint8_t sg_limit;
SG_KIND_STORAGE uint8_t sg_kind_live[SG_KINDS];   // on the screen in this frame
// its tiles with nothing in them, bit n the nth (not given to the
// WonderSwan: it has 128 sprites, and a magnified 16x16 one takes 16)
SG_KIND_STORAGE uint16_t sg_kind_empty[SG_KINDS];
static uint8_t sg_kind_max;              // how many fit (the tiles each takes)
static uint8_t sg_kind_rover;            // rotating eviction cursor (avoids thrashing)
// bit 0: in the sprite table on the WS's screen, bit 1: in the one built
// and not shown yet (sprites_publish): their tiles are not written over
// while another kind is free (they were: a sprite of the table on the
// screen drawn for less than a frame with another kind's tiles, or half
// its own new ones: Salamander's ship)
static uint8_t sg_kind_hold[SG_KINDS];
#ifndef GGSWAN_HOST
// (patch 592) the kind a key was found at, by six bits made of the key:
// sg_spr_pass1_asm asks it before it looks through the keys, and believes
// it only when that kind's key is the one (drc_asm.s)
uint8_t sg_kind_hint[64];
#endif
// (patch 592) the two loops over sg_kind_hold, two kinds a turn: 40 turns
// of 27 cycles a frame for the first and of 11 for the second, a fortieth
// of Gyruss' frame. live is 0 or 1 and hold 0 to 3, so a word does two;
// with an odd sg_kind_max the last turn takes the kind after the last,
// inside the arrays (SG_KINDS is even), never live.
static inline void sg_hold_built(void) {
#ifndef GGSWAN_HOST
    uint16_t n = (uint16_t) (sg_kind_max + 1) >> 1;
    uint8_t *h = sg_kind_hold;
    const uint8_t *l = sg_kind_live;
    if (!n)
        return;
    __asm__ volatile (
        "1:\n\t"
        "movw %%ss:(%%si), %%ax\n\t"
        "shlw $1, %%ax\n\t"
        "movw %%ss:(%%di), %%dx\n\t"
        "andw $0x0101, %%dx\n\t"
        "orw %%dx, %%ax\n\t"
        "movw %%ax, %%ss:(%%di)\n\t"
        "addw $2, %%si\n\t"
        "addw $2, %%di\n\t"
        "loop 1b"
        : "+c" (n), "+S" (l), "+D" (h) : : "ax", "dx", "cc", "memory");
#else
    for (uint8_t k = 0; k < sg_kind_max; k++)
        sg_kind_hold[k] = (uint8_t) ((sg_kind_hold[k] & 1) | (sg_kind_live[k] ? 2 : 0));
#endif
}
static inline void sg_hold_shown(void) {
#ifndef GGSWAN_HOST
    uint16_t n = (uint16_t) (sg_kind_max + 1) >> 1;
    uint8_t *h = sg_kind_hold;
    if (!n)
        return;
    __asm__ volatile (
        "1:\n\t"
        "movw %%ss:(%%di), %%ax\n\t"
        "andw $0x0202, %%ax\n\t"
        "shrw $1, %%ax\n\t"
        "movw %%ax, %%ss:(%%di)\n\t"
        "addw $2, %%di\n\t"
        "loop 1b"
        : "+c" (n), "+D" (h) : : "ax", "cc", "memory");
#else
    for (uint8_t k = 0; k < sg_kind_max; k++)
        sg_kind_hold[k] >>= 1;
#endif
}

// a kind for a new key: one without a key or not in this frame, from the
// rover on, one not held first
static uint8_t sg_kind_slot(void) {
    uint8_t r = sg_kind_rover, other = 0xFF;
    for (uint8_t n = 0; n < sg_kind_max; n++) {
        if (sg_kind_key[r] == SG_NONE || !sg_kind_live[r]) {
            if (!sg_kind_hold[r])
                break;
            if (other == 0xFF)
                other = r;
        }
        if (++r >= sg_kind_max) r = 0;
    }
    if (sg_kind_key[r] != SG_NONE && sg_kind_live[r])
        r = other;
    else if (sg_kind_hold[r])
        r = other;
    if (r != 0xFF) {
        sg_kind_rover = r + 1;
        if (sg_kind_rover >= sg_kind_max) sg_kind_rover = 0;
    }
    return r;
}

static void sg_kinds_reset(void) {
    uint8_t tiles = (sg_big ? 4 : 1) * (sg_mag ? 4 : 1);
    // (no more than 40: each sprite looks for its kind among them)
    sg_kind_max = SG_SPR_TILES / tiles > SG_KINDS ? SG_KINDS : SG_SPR_TILES / tiles;
    sg_kind_rover = 0;
    for (uint8_t k = 0; k < sg_kind_max; k++)
        sg_kind_key[k] = SG_NONE;
}

// the tiles of a kind: 8x8 pattern pieces top left, bottom left, top
// right, bottom right; magnified, each piece four tiles the same way
static void sg_kind_convert(uint8_t kind, uint16_t key, uint32_t mask) {
    uint8_t src[32];
    uint8_t pieces = sg_big ? 4 : 1;
    uint16_t lo = sg_plane_lo[key >> 12], hi = sg_plane_hi[key >> 12];
    uint16_t *t = (uint16_t*) TILE_PTR((uint16_t) kind * pieces * (sg_mag ? 4 : 1));
    uint16_t *t0 = t;
#ifndef GGSWAN_HOST
    if (!sg_mag) {
        diag_commit += pieces;
        sg_conv_lk = (uint8_t) (key >> 12);
        sg_conv_cnt = pieces;
        uint16_t empty = sg_kind_conv_asm((uint16_t) t, (uint16_t) (0xC000u + (((key & 0x7FF) << 3) & 0x3FFF)));
        if (mask) {
            uint16_t bit = 1;
            for (uint8_t q = 0; q < pieces; q++, t0 += 16, bit <<= 1) {
                uint8_t m = (uint8_t) (mask >> ((q & 1) * 8));
                if (!m || (empty & bit))
                    continue;
                for (uint8_t r = 0; m; r++, m >>= 1)
                    if (m & 1) {
                        t0[r * 2] = 0;
                        t0[r * 2 + 1] = 0;
                    }
                uint16_t any = 0;
                for (uint8_t r = 0; r < 16; r++)
                    any |= t0[r];
                if (!any)
                    empty |= bit;
            }
        }
        sg_kind_empty[kind] = empty;
        return;
    }
#endif
    _fmemcpy(src, sg_vr + (((key & 0x7FF) << 3) & 0x3FFF), pieces * 8);
    diag_commit += pieces;
    for (uint8_t q = 0; q < pieces; q++) {
        const uint8_t *s = src + q * 8;
        if (!sg_mag) {
            for (uint8_t r = 0; r < 8; r++) {
                uint16_t pp = s[r] * 0x0101u;
                *t++ = pp & lo;
                *t++ = pp & hi;
            }
            continue;
        }
        // (left half then right half: tiles 0, 1 the top, 2, 3 the bottom)
        for (uint8_t half = 0; half < 2; half++) {
            for (uint8_t side = 0; side < 2; side++) {
                for (uint8_t r = 0; r < 8; r++) {
                    uint8_t b = s[half * 4 + (r >> 1)];
                    uint16_t pp = sg_wide[side ? b & 15 : b >> 4] * 0x0101u;
                    *t++ = pp & lo;
                    *t++ = pp & hi;
                }
            }
        }
    }
    // the lines not drawn: nothing there (the tiles in the order above;
    // each one's first line of the sprite); then the tiles left empty
    uint8_t sub = sg_mag ? 4 : 1;
    uint16_t empty = 0, bit = 1;
    for (uint8_t q = 0; q < pieces; q++) {
        for (uint8_t u = 0; u < sub; u++, t0 += 16, bit <<= 1) {
            if (mask) {
                uint8_t l0 = sg_mag ? (q & 1) * 16 + (u >> 1) * 8 : (q & 1) * 8;
                uint8_t m = (uint8_t) (mask >> l0);
                for (uint8_t r = 0; m; r++, m >>= 1)
                    if (m & 1) {
                        t0[r * 2] = 0;
                        t0[r * 2 + 1] = 0;
                    }
            }
            uint16_t any = 0;
            for (uint8_t r = 0; r < 16; r++)
                any |= t0[r];
            if (!any)
                empty |= bit;
        }
    }
    sg_kind_empty[kind] = empty;
}

static void build_sprites(void) {
    uint8_t sat[128];
#ifdef GGSWAN_HOST
    host_spr_builds++;
#endif
    // (bit 1: the kinds too; bit 0 may have been set after it)
    if (sg_spr_dirty & 2)
        sg_kinds_reset();
    _fmemcpy(sat, sg_vr + sg_sat, 128);
    uint8_t *table = spr_back ? sprite_table_b : sprite_table;
    uint8_t *s = table, *end = table + 128 * 4;
    int16_t side = (sg_big ? 16 : 8) * (sg_mag ? 2 : 1);
    uint32_t hid[32];
    uint8_t lim = sg_limit && sg_m != 4 && sg_sprite_hidden(sat, hid);
#ifndef GGSWAN_HOST
    uint8_t vis_k[32];
    int16_t vis_xy[64];
    if (sg_m != 4) {
        sg_spr_ctx_t ctx;
        ctx.sat = sat;
        ctx.vis_k = vis_k;
        ctx.vis_xy = vis_xy;
        ctx.hid = hid;
        ctx.s = s;
        ctx.end = end;
        ctx.spg_base = sg_spg >> 3;
        ctx.side = side;
        ctx.max_y = sg_sq ? GG_ACTIVE_LINES : GG_VIEW_H;
        ctx.vx = sg_vx;
        ctx.vy = sg_vy;
        ctx.pat_mask = sg_big ? 0xFC : 0xFF;
        ctx.lim = lim;
        ctx.flags = (uint8_t) ((sg_big ? 1 : 0) | (sg_mag ? 2 : 0) | (sg_sq ? 4 : 0));
        ctx.n_sat = 0;
        ctx.idx = 0;
        ctx.kind_max = sg_kind_max;
        sg_spr_pass1_asm(&ctx);
        // (the kinds made in this pass: a sprite pass 1 found none for can
        // only find one of these, without the mask's retry; R-Type's
        // sprites, their patterns rewritten every frame, looked through
        // all forty for each)
        uint8_t new_k[8], n_new = 0;
        while (ctx.idx < ctx.n_sat && ctx.s < ctx.end) {
            sg_spr_pass2_asm(&ctx);
            if (ctx.idx >= ctx.n_sat || ctx.s >= ctx.end)
                break;
            // Slow path: hidden-line mask check and/or cache miss allocation
            uint8_t i = ctx.idx;
            const uint8_t *e = sat + i * 4;
            int16_t y = vis_xy[i * 2 + 1];
            uint32_t mask = lim ? hid[i] : 0;
            if (mask) {
                int16_t py = y + sg_vy;
                int16_t lo = py < 0 ? -py : 0;
                int16_t hi = py + side > GG_ACTIVE_LINES ? GG_ACTIVE_LINES - py : side;
                uint32_t all = (hi >= 32 ? 0xFFFFFFFFul : ((uint32_t) 1 << hi) - 1)
                    & ~(((uint32_t) 1 << lo) - 1);
                if (mask == all) {
                    ctx.idx++;
                    continue;
                }
            }
            uint8_t k = vis_k[i];
            if (k == 0xFF) {
                uint8_t color = e[3] & 0x0F;
                uint16_t key = ((sg_spg >> 3) + (sg_big ? e[2] & 0xFC : e[2])) | ((uint16_t) color << 12);
                uint8_t spare, all = lim || n_new >= sizeof new_k;
            find:
                k = sg_kind_max;
                if (all) {
                    for (k = 0; k < sg_kind_max; k++) {
                        if (sg_kind_key[k] == key && (!lim || sg_kind_mask[k] == mask))
                            break;
                    }
                } else {
                    for (uint8_t q = 0; q < n_new; q++)
                        if (sg_kind_key[new_k[q]] == key) {
                            k = new_k[q];
                            break;
                        }
                }
                if (k == sg_kind_max) {
                    spare = sg_kind_slot();
                    if (spare == 0xFF) {
                        if (mask) {
                            mask = 0;
                            all = 1;
                            goto find;
                        }
                        ctx.idx++;
                        continue;
                    }
                    k = spare;
                    sg_kind_key[k] = key;
                    sg_kind_mask[k] = mask;
                    sg_kind_convert(k, key, mask);
                    sg_kind_live[k] = 1;
                    if (n_new < sizeof new_k)
                        new_k[n_new++] = k;
                }
                vis_k[i] = k;
            }
            if (lim)
                hid[i] = 0;
        }
        s = ctx.s;
    } else {
        memset(sg_kind_live, 0, sg_kind_max);
    }
#else
    uint8_t pieces = sg_big ? 4 : 1, sub = sg_mag ? 4 : 1, step = sg_mag ? 16 : 8;
    memset(sg_kind_live, 0, sg_kind_max);
    // Pass 1: mark every kind already in cache that is visible in this frame,
    // so pass 2 never evicts a kind still needed by a later sprite in the SAT
    // (prevents domino cache thrashing when sg_kind_max slots are full).
    // vis_k[i]: 0..sg_kind_max-1 = hit, 0xFF = miss (allocate in pass 2), 0xFE = skipped.
    uint8_t vis_k[32];
    uint8_t n_sat = 0;
    if (sg_m != 4) {
        int16_t max_y = sg_sq ? GG_ACTIVE_LINES : GG_VIEW_H;
        for (; n_sat < 32; n_sat++) {
            const uint8_t *e = sat + n_sat * 4;
            if (e[0] == 0xD0)
                break;
            uint8_t color = e[3] & 0x0F;
            if (!color) { vis_k[n_sat] = 0xFE; continue; }
            int16_t y = (e[0] > 0xE0 ? (int16_t) e[0] - 256 : e[0]) + 1 - sg_vy;
            int16_t x = (int16_t) e[1] - ((e[3] & 0x80) ? 32 : 0) - sg_vx;
            if (y <= -side || y >= max_y || x <= -side || x >= GG_VIEW_W) {
                vis_k[n_sat] = 0xFE;
                continue;
            }
            uint16_t key = ((sg_spg >> 3) + (sg_big ? e[2] & 0xFC : e[2])) | ((uint16_t) color << 12);
            uint8_t hit = 0xFF;
            if (!lim) {
                for (uint8_t k = 0; k < sg_kind_max; k++)
                    if (sg_kind_key[k] == key) { hit = k; break; }
            } else {
                uint32_t mask = hid[n_sat];
                for (uint8_t k = 0; k < sg_kind_max; k++)
                    if (sg_kind_key[k] == key && sg_kind_mask[k] == mask) { hit = k; break; }
            }
            if (hit != 0xFF)
                sg_kind_live[hit] = 1;
            vis_k[n_sat] = hit;
        }
    }
    // (no sprites with the display off or in text mode)
    for (uint8_t i = 0; i < n_sat && s < end; i++) {
        if (vis_k[i] == 0xFE)
            continue;
        const uint8_t *e = sat + i * 4;
        uint8_t color = e[3] & 0x0F;
        // (the top left pixel in the picture: sg_sprite, gg.h) in the view
        int16_t y = (e[0] > 0xE0 ? (int16_t) e[0] - 256 : e[0]) + 1 - sg_vy;
        int16_t x = (int16_t) e[1] - ((e[3] & 0x80) ? 32 : 0) - sg_vx;
        // the lines the chip leaves out (the fifth on them, or later):
        // all the ones it has in the picture: no sprite
        uint32_t mask = lim ? hid[i] : 0;
        if (mask) {
            int16_t py = y + sg_vy;
            int16_t lo = py < 0 ? -py : 0;
            int16_t hi = py + side > GG_ACTIVE_LINES ? GG_ACTIVE_LINES - py : side;
            uint32_t all = (hi >= 32 ? 0xFFFFFFFFul : ((uint32_t) 1 << hi) - 1)
                & ~(((uint32_t) 1 << lo) - 1);
            if (mask == all)
                continue;
        }
        uint8_t k = vis_k[i];
        if (k == 0xFF) {
            uint16_t key = ((sg_spg >> 3) + (sg_big ? e[2] & 0xFC : e[2])) | ((uint16_t) color << 12);
            uint8_t spare;
        find:
            k = 0;
            for (; k < sg_kind_max; k++) {
                if (sg_kind_key[k] == key && (!lim || sg_kind_mask[k] == mask))
                    break;
            }
            if (k == sg_kind_max) {
                spare = sg_kind_slot();
                if (spare == 0xFF) {
                    // more kinds than tiles for them: one with lines left
                    // out is drawn whole, if that kind is there
                    if (mask) {
#ifdef GGSWAN_HOST
                        if (getenv("GGSWAN_LIMIT_LOG")) fprintf(stderr, "frame %lu: sprite %d drawn whole (no kind left)\n", (unsigned long) gg.frame, i);
#endif
                        mask = 0;
                        goto find;
                    }
                    continue;
                }
                k = spare;
                sg_kind_key[k] = key;
                sg_kind_mask[k] = mask;
                sg_kind_convert(k, key, mask);
                sg_kind_live[k] = 1;
            }
        }
        uint16_t tile = (uint16_t) k * pieces * sub;
        uint16_t empty = sg_kind_empty[k];
        for (uint8_t q = 0; q < pieces; q++) {
            int16_t qx = x + (q >> 1) * step, qy = y + (q & 1) * step;
            for (uint8_t u = 0; u < sub; u++, tile++, empty >>= 1) {
                int16_t wx = qx + (u & 1) * 8, wy = qy + (u >> 1) * 8;
                if (sg_sq)
                    wy = sg_sq_line(wy);
                if ((empty & 1) || wy <= -8 || wy >= GG_VIEW_H || wx <= -8 || wx >= GG_VIEW_W || s >= end)
                    continue;
                // (palette 8, behind screen 2: the diagnostics' text)
                s[0] = (uint8_t) tile; s[1] = tile >> 8; s[2] = (uint8_t) wy; s[3] = (uint8_t) wx;
                s += 4;
            }
        }
    }
#endif
    spr_port04 = (IRAM_OFF(table) >> 9) & 0x3F;
    spr_count = (uint8_t) ((s - table) >> 2);
    spr_ready = 1;
    spr_back ^= 1;
    sg_spr_dirty = 0;
    sg_hold_built();
}

// the sprite table built to the WS (it copies it at the end of the screen)
static void sprites_publish(void) {
    if (!spr_ready)
        return;
    spr_ready = 0;
    sg_hold_shown();             // (the table built is the one shown now)
    outportb(0x04, spr_port04);
    outportb(0x05, 0);
    outportb(0x06, spr_count);
}


// the first byte not 0 of n from p (its index; n if none): REPE SCASB,
// for the dirty marks looked through every frame (48 name rows, 32 pages)
static inline uint8_t sg_first_nz(const uint8_t *p, uint8_t n) {
#ifndef GGSWAN_HOST
    uint16_t cx = n;
    const uint8_t *di = p;
    if (!n)
        return 0;
    __asm__ volatile (
        "pushw %%es\n\t"
        "pushw %%ds\n\t"
        "popw %%es\n\t"
        "cld\n\t"
        "xorb %%al, %%al\n\t"
        "repe scasb\n\t"
        "je 1f\n\t"
        "incw %%cx\n"
        "1:\n\t"
        "popw %%es"
        : "+c" (cx), "+D" (di) : : "ax", "cc", "memory");
    return (uint8_t) (n - cx);
#else
    uint8_t i = 0;
    while (i < n && !p[i])
        i++;
    return i;
#endif
}

/* === The frame === */

#ifndef GGSWAN_HOST
// The line interrupt (line_irq_slow, drc_asm.s): the end of the WS screen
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
    // the end of the screen: the frame presented, from its first line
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

GGSWAN_HOST_VISIBLE void video_init(void) {
    // the TMS9918A's VRAM: the last 16 KiB of the ROM's PSRAM bank, where
    // slot 2 of the ROM keeps the RAM window anyway (gg_platform_bank)
#ifdef GGSWAN_MSX
    // msxswan: RAM window stays on MSX_RAM_BANK; VRAM is at Bank 0 C000h-FFFFh,
    // read through ROM0 (2000h:C000) and written via gg_platform_vram_store.
    ram_window_set(WS_CART_BANK_FLASH_ENABLE, MSX_BIOS_BANK);
    _fmemset(MK_FP(0x1000, 0xC000), 0, 0x4000);
    ram_window_set(WS_CART_BANK_FLASH_ENABLE, MSX_RAM_BANK);
    outportw(WS_CART_EXTBANK_ROM0_PORT, MSX_BIOS_BANK);
    gg_vram = MK_FP(0x2000, 0xC000);
    sg_vr = gg_vram;
#elif defined(GGSWAN_SF7000)
    // sfswan: the RAM window is on the SF-7000's RAM. The VRAM is the
    // last 16 KiB of the tables' bank: read through the ROM's first
    // window, which stays on it; written by gg_platform_vram_store
    _Static_assert(SF_VRAM_BANK == SG_TABLE_BANK, "sfswan: the VRAM in the tables' bank");
    ram_window_set(WS_CART_BANK_FLASH_ENABLE, SF_RAM_BANK);
    outportw(WS_CART_EXTBANK_ROM0_PORT, SG_TABLE_BANK);
    sg_tab_open();
    _fmemset(MK_FP(0x1000, 0xC000), 0, 0x4000);
    sg_tab_close();
    gg_vram = MK_FP(0x2000, 0xC000);
    sg_vr = gg_vram;
#else
    ram_window_set(WS_CART_BANK_FLASH_ENABLE, GG_PSRAM_FIRST_BANK);
    gg_vram = MK_FP(0x1000, 0xC000);
    _fmemset(gg_vram, 0, 0x4000);
    outportw(WS_CART_EXTBANK_ROM0_PORT, GG_PSRAM_FIRST_BANK);
    sg_vr = MK_FP(0x2000, 0xC000);
#endif
    memset(TILE_PTR(0), 0, 0x4000);
#ifdef GGSWAN_COLECO
    // (the font is between the two)
    memset(TILE_PTR(SG_BG_HIGH), 0, (SG_BG_END - SG_BG_HIGH) * 32);
    memset(TILE_PTR(1022), 0, 2 * 32);
#else
    memset(TILE_PTR(SG_BG_HIGH), 0, (1024 - SG_BG_HIGH) * 32);
#endif
    // the slots' tables (sg_tab_open)
    sg_tab_open();
    sg_slot_of = MK_FP(0x1000, 0x0000);
    sg_slot_key = MK_FP(0x1000, 0x0800);
    sg_slot_ref = MK_FP(0x1000, 0x1000);
    sg_ring = MK_FP(0x1000, 0x1800);
    sg_slot_fl = MK_FP(0x1000, 0x2000);
    sg_done = MK_FP(0x1000, 0x2800);
    memset(sg_dirty, 0, 1024);
    memset(sg_page, 0, 32);
    sg_any = 0;
    sg_m = 0xFF;
    sg_vx = sg_vy = 0xFF;
    sg_pool_reset();
    sg_tab_close();
    for (uint16_t i = 0; i < 32 * 32; i++)
        map2[i] = WS_PRIO_BLANK;
    // one palette, the chip's 16 colors: background (0) and sprites (8).
    // Color 0 is the WS's transparent one: the backdrop behind it
    for (uint8_t i = 0; i < 16; i++) {
        uint16_t c = i ? gg_color12(i) : 0;
        WS_DISPLAY_COLOR_MEM(0)[i] = c;
        WS_DISPLAY_COLOR_MEM(8)[i] = c;
    }
    memset(sprite_table, 0, 512);
    memset(sprite_table_b, 0, 512);
    spr_back = 1;
    sg_spr_dirty = 2;
    drc_st.prio_on = !sg_diag;   // (screen 2: the diagnostics' text, or nothing)

    uint16_t m1 = IRAM_OFF(map1), m2 = IRAM_OFF(map2);
    outportb(WS_SCR_BASE_PORT, ((m1 >> 11) & 0x0F) | (((m2 >> 11) & 0x0F) << 4));
    outportb(0x04, (IRAM_OFF(sprite_table) >> 9) & 0x3F);
    outportb(0x08, 0);
    outportb(0x09, 0);
    outportb(0x0A, GG_VIEW_W - 1);
    outportb(0x0B, GG_VIEW_H - 1);
    outportb(0x10, gg_view_x);
    outportb(0x11, gg_view_y);
    outportb(0x12, 0);
    outportb(0x13, 0);
    outportb(0x06, 0);
#ifndef GGSWAN_HOST
    ia16_disable_irq();
    ws_int_set_handler(WS_INT_LINE_MATCH, (ia16_int_handler_t) sg_line_entry);
    outportb(WS_DISPLAY_LINE_IRQ_PORT, GG_VIEW_H);
    ws_int_enable(WS_INT_ENABLE_LINE_MATCH);
    ia16_enable_irq();
#endif
}

// the frame is shown as it is at the end of the picture (line 192)
GGSWAN_HOST_VISIBLE void video_present(void);
static void pcm_frame(void);   // (the frame's samples: below)
void gg_platform_frame_end(void) {
    if (frame_skip_now()) {
        // a frame left out: its sound only (the pages written stay dirty
        // for the next frame shown, the sprites too)
        prof_phase = PROF_VIDEO;
        gg_platform_psg_flush();
        pcm_frame();
        prof_phase = PROF_OTHER;
        return;
    }
    video_present();
}

GGSWAN_HOST_VISIBLE void video_present(void) {
#ifndef GGSWAN_HOST
    // the last frame not shown yet: wait for the end of the WS screen (as
    // the Game Gear's)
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
    const uint8_t *reg = gg.vdp.reg;
    uint8_t vp_start = inportb(WS_DISPLAY_LINE_PORT);
    vp_mark = vp_start;
    gg_platform_psg_flush();
    pcm_frame();
    vp_lap(VP_PSG);

#ifdef GGSWAN_HOST
    // (the PC tests: GGSWAN_PAN=x,y for the view; GGSWAN_PANMOVE, below,
    // to move it all the time, as the Y buttons do)
    sg_squeeze = getenv("GGSWAN_SQUEEZE") != NULL;
    if (getenv("GGSWAN_LIMIT") && !sg_limit) {
        sg_limit = 1;
        sg_spr_dirty = 2;
    }
    if (getenv("GGSWAN_PAN")) {
        int px = 16, py = 24;
        sscanf(getenv("GGSWAN_PAN"), "%d,%d", &px, &py);
        gg_view_x = px; gg_view_y = py;
    }
#endif
    // the tables, the view
    uint8_t on = ((reg[1] | gg.vdp.reg1_frame) & 0x40) != 0;
    uint8_t redo = sg_tables();
    sg_tab_open();
    // (the whole picture: every row, from line 0; not in text mode)
    uint8_t sq = sg_squeeze && sg_m != 4;
    if (sq != sg_sq_t) {
        // (its tiles have six of a character's lines: every tile again)
        sg_sq_t = sq;
        sg_tab_moved = 0;
        redo = 2;
    }
    if (redo == 2) {
        if (sg_tab_moved)
            sg_pool_remake();
        else
            sg_pool_reset();
    }
    uint8_t view_y = sq ? 0 : gg_view_y;
    if (gg_view_x != sg_vx || view_y != sg_vy || sq != sg_sq) {
        uint8_t c0 = gg_view_x >> 3, c1 = (uint8_t) ((gg_view_x + GG_VIEW_W - 1) >> 3);
        uint8_t r0 = view_y >> 3, r1 = sq ? 23 : (uint8_t) ((view_y + GG_VIEW_H - 1) >> 3);
        if (c1 > 31) c1 = 31;
        if (r1 > 23) r1 = 23;
        if (c0 != sg_c0 || c1 != sg_c1 || r0 != sg_r0 || r1 != sg_r1 || sg_vx == 0xFF)
            redo |= 1;
        sg_c0 = c0; sg_c1 = c1; sg_r0 = r0; sg_r1 = r1;
        sg_vx = gg_view_x;
        sg_vy = view_y;
        sg_sq = sq;
        if (!sg_spr_dirty)
            sg_spr_dirty = 1;
#ifdef GGSWAN_HOST
        outportb(0x10, sg_vx);   // (the PC tests have no WS raster)
        outportb(0x11, sg_vy);
        sg_sq_act = sq;
#endif
    }
    if (sg_m == 4) {
        sg_text_present(redo);
    } else {
    if (sg_starved && sg_ring_n)
        redo |= 1;
    if (sg_any && redo != 2) {
        // the tiles written, then the names (a name's new slot is drawn
        // with the patterns as they are now)
        sg_done_n = 0;
#ifndef GGSWAN_HOST
        if (sg_m == SG_MODE_G2 || sg_m == SG_MODE_G1) {
            sg_dirty_tiles_asm();
        } else
#endif
        for (uint8_t pg = 0; pg < 32; pg++) {
            if (!sg_page[pg])
                continue;
            // skip pages that overlap neither the pattern nor color tables
            // (e.g. name table, SAT, sprite patterns)
            uint16_t pa = (uint16_t) pg << 9;
            if (sg_m == SG_MODE_G2) {
                if ((uint16_t) (pa - sg_pg) >= 0x1800 && (uint16_t) (pa - sg_ct) >= 0x1800)
                    continue;
            } else if (sg_m == SG_MODE_G1) {
                if (((uint16_t) (pa - sg_g1b) >= 0x2000 || !sg_g1use[(uint16_t) (pa - sg_g1b) >> 11])
                        && pg != (sg_ct >> 9))
                    continue;
            } else if ((uint16_t) (pa - sg_pg) >= 0x800) {
                continue;
            }
            const uint8_t *d = sg_dirty + ((uint16_t) pg << 5);
            for (uint8_t u = 0; u < 32; u++)
                if (d[u]) {
                    uint16_t a = ((uint16_t) pg << 9) + ((uint16_t) u << 4);
                    sg_unit_tiles(a);
                    sg_unit_tiles(a + 8);
                }
        }
#ifndef GGSWAN_HOST
        if (sg_m != SG_MODE_G2 && sg_m != SG_MODE_G1)
#endif
        {
        if (sg_done_n > SG_DONE_MAX) {
            for (uint16_t i = 0; i < SG_NSLOT; i++)
                sg_slot_fl[i] &= ~2;
        } else {
            for (uint16_t i = 0; i < sg_done_n; i++)
                sg_slot_fl[sg_done[i]] &= ~2;
        }
        }
    }
    if (redo) {
        sg_relayout();
        if (sg_remade)
            sg_pool_remake_end();
    } else if (sg_any) {
        if (sg_m != 4) {
            uint8_t names[16];
            const uint8_t *d = sg_dirty + (sg_nt >> 4);
            for (uint8_t i = 0; i < 48; i++) {
                i += sg_first_nz(d + i, (uint8_t) (48 - i));
                if (i >= 48)
                    break;
                uint16_t cell = (uint16_t) i << 4;
                uint8_t row = cell >> 5, col = cell & 31;
                if (row < sg_r0 || row > sg_r1 || col + 15 < sg_c0 || col > sg_c1)
                    continue;
                _fmemcpy(names, sg_vr + sg_nt + cell, 16);
                uint8_t k0 = col < sg_c0 ? (uint8_t) (sg_c0 - col) : 0;
                uint8_t k1 = col + 15 > sg_c1 ? (uint8_t) (sg_c1 - col) : 15;
                sg_nt_span(row, (uint8_t) (col + k0), names + k0, (uint8_t) (k1 - k0 + 1));
            }
        }
    }
    }
    vp_lap(VP_MAP);

    if (sg_any) {
        sg_sprite_pat_invalidate();
        // the sprite table, the sprites' patterns
        const uint8_t *d = sg_dirty + (sg_sat >> 4);
        if (!(sg_spr_dirty & 1)) {
            for (uint8_t i = 0; i < 8; i++)
                if (d[i]) {
                    sg_spr_dirty |= 1;
                    break;
                }
        }
        d = sg_page + (sg_spg >> 9);
        if ((d[0] | d[1] | d[2] | d[3]) && sg_spr_dirty != 2) {
            // (the kinds made from those bytes: again when they are shown)
            uint8_t units = sg_big ? 4 : 1;
            for (uint8_t k = 0; k < sg_kind_max; k++) {
                uint16_t u = sg_kind_key[k] & 0x7FF;
                if (sg_kind_key[k] == SG_NONE)
                    continue;
                for (uint8_t n = 0; n < units; n++, u++) {
                    if (sg_dirty[(u & 0x7FF) >> 1]) {
                        sg_kind_key[k] = SG_NONE;
                        sg_spr_dirty |= 1;
                        break;
                    }
                }
            }
        }
        for (uint8_t pg = 0; pg < 32; pg++) {
            pg += sg_first_nz(sg_page + pg, (uint8_t) (32 - pg));
            if (pg >= 32)
                break;
            memset(sg_dirty + ((uint16_t) pg << 5), 0, 32);
            sg_page[pg] = 0;
        }
        sg_any = 0;
    }
    if (redo == 2 && !sg_spr_dirty)
        sg_spr_dirty = 1;   // (text mode, or out of it)
    if (sg_spr_dirty)
        build_sprites();
    diag_splits = SG_NSLOT - sg_ring_n;
    sg_tab_close();
    vp_lap(VP_SPR);

    // this frame's sprites to the WS, never on the last lines of its
    // screen (it copies the table there: as the Game Gear's)
#ifndef GGSWAN_HOST
    for (;;) {
        uint16_t f = irq_save();
        uint8_t l = inportb(WS_DISPLAY_LINE_PORT);
        if (l < GG_VIEW_H - 3 || l > GG_VIEW_H) {
            sprites_publish();
            sg_sq_pend = sg_sq;
            frame_waiting = 1;
            drc_stat_op[14]++;
            drc_stat_op_lines[14] += l;
            irq_restore(f);
            break;
        }
        irq_restore(f);
    }
#else
    sprites_publish();
    frame_waiting = 1;
#endif
    vp_lap(VP_LOG);

    // the backdrop: register 7's color, behind color 0 of the tiles
    outportb(0x01, reg[7] & 0x0F);
    // (text mode: no sprites)
    outportb(0x00, !on ? 0x02 | 0x20 : sg_m != 4 ? 0x01 | 0x02 | 0x04 | 0x20 : 0x01 | 0x02 | 0x20);
#ifdef GGSWAN_HOST
    // (for the next frame: the reference draws it line by line)
    if (getenv("GGSWAN_PANMOVE")) {
        unsigned f = gg.frame / 2, x = f % 66, y = (f * 2 / 3) % 98;
        gg_view_x = x > 32 ? 65 - x : x;
        gg_view_y = y > 48 ? 97 - y : y;
        if (gg_view_x > 32) gg_view_x = 32;
        if (gg_view_y > 48) gg_view_y = 48;
    }
#endif
    vp_mark = vp_start;
    vp_lap(VP_ALL);
    prof_phase = PROF_OTHER;
}
