// wssim: runs ws/main.c's translation layer on the PC, renders the WS
// screen it programs, and compares it with the reference renderer.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "wsshim.h"
#include "../core/gg.h"
#include "../core/z80.h"
#ifdef GGSWAN_SF7000
#include "../core/sf_ipl.h"
#include "sf_host.h"
#endif
#ifdef GGSWAN_MSX
#include "../core/msx.h"
#include "../core/msx_bios.h"
#include "../ws/drc_rt.h"
#endif
#ifdef GGSWAN_COLECO
#include "../core/cv_bios.h"
#endif

#ifdef GGSWAN_SF7000
void gg_platform_code_write(uint16_t a) { (void) a; }   // (no recompiler here)
#endif
uint8_t iram[65536];
uint8_t ports[256];
static uint8_t psram[16 * 65536];
static uint8_t sram[8 * 65536];
static uint8_t fb[GG_VIEW_H][GG_VIEW_W][3];
static uint8_t wsfb[144][224][3];

void outportb(uint8_t p, uint8_t v) { ports[p] = v; }
void outportw(uint8_t p, uint16_t v) { ports[p] = v; ports[(uint8_t) (p + 1)] = v >> 8; }
uint8_t inportb(uint8_t p) { return ports[p]; }
uint16_t inportw(uint8_t p) { return ports[p] | (ports[(uint8_t) (p + 1)] << 8); }
static uint16_t bank(uint8_t p) { return inportw(p); }
void *MK_FP(uint16_t seg, uint16_t off) {
    switch (seg) {
    case 0x1000:
        if (ports[0xCE] & 1) return psram + (uint32_t) (bank(0xD0) & 15) * 65536 + off;
        return sram + (uint32_t) (bank(0xD0) & 7) * 65536 + off;
    case 0x2000: return psram + (uint32_t) (bank(0xD2) & 15) * 65536 + off;
    case 0x3000: return psram + (uint32_t) (bank(0xD4) & 15) * 65536 + off;
    default:
        // (msxswan: the cartridge's linear banks, from bank 12 here)
        if (seg >= 0x4000 && seg < 0x6000)
            return psram + 12 * 65536 + (uint32_t) (seg - 0x4000) * 16 + off;
        return iram + seg * 16 + off;
    }
}
uint16_t ws_keypad_scan(void) { return 0; }

#ifdef GGSWAN_SG1000
/* === Reference renderer: the TMS9918A's (sg_ref.h), the view of it === */
#include "sg_ref.h"

static void ref_line(uint16_t line) {
    static uint8_t color[256];
    int fifth;
    sg_ref_line(line, color, &fifth);
    // (GGSWAN_SQUEEZE: the whole picture, the lines 3, 7, 11... left out;
    // not in text mode. Sprites are not what the WS shows then: it keeps
    // their height)
    extern volatile uint8_t sg_sq_act;
    uint16_t to = line - GG_VIEW_Y;
    if (sg_sq_act) {
        if ((line & 3) == 3)
            return;
        to = line - ((line + 1) >> 2);
    } else if (line < GG_VIEW_Y || line >= GG_VIEW_Y + GG_VIEW_H) {
        return;
    }
    for (uint16_t x = 0; x < GG_VIEW_W; x++) {
        uint16_t c = gg_color12(color[x + GG_VIEW_X]);
        fb[to][x][0] = ((c >> 8) & 0xF) * 17;
        fb[to][x][1] = ((c >> 4) & 0xF) * 17;
        fb[to][x][2] = (c & 0xF) * 17;
    }
}

// each line as the chip draws it, with the VRAM as it is then; with
// WSSIM_REFEND set, all of them after the last one, with the VRAM as it is
// there: what the WonderSwan side shows, which makes its screen once a
// frame (a difference that this takes away is a sprite or a character
// changed while the frame was drawn, not an error)
void host_line_hook(uint16_t line) {
    static int at_end = -1;
    if (at_end < 0)
        at_end = getenv("WSSIM_REFEND") != NULL;
    if (at_end && line == GG_ACTIVE_LINES)
        for (uint16_t l = 0; l < GG_ACTIVE_LINES; l++)
            ref_line(l);
    if (line < GG_ACTIVE_LINES && !at_end)
        ref_line(line);
}
#else
/* === Reference renderer (one line of the 256-pixel picture) === */

static inline uint8_t tile_pixel(uint16_t tile, uint8_t row, uint8_t col) {
    const uint8_t *p = gg_vram + ((tile * 32 + row * 4) & 0x3FFF);
    uint8_t bit = 7 - col;
    return ((p[0] >> bit) & 1) | (((p[1] >> bit) & 1) << 1)
        | (((p[2] >> bit) & 1) << 2) | (((p[3] >> bit) & 1) << 3);
}

static void render_line(uint16_t line) {
    uint8_t color[256];      // CRAM index 0..31
    uint8_t bg_prio[256];
    uint8_t *reg = gg.vdp.reg;
    uint8_t backdrop = 16 + (reg[7] & 0x0F);

    if (!gg_display_enabled()) {
        memset(color, backdrop, sizeof(color));
    } else {
        // background
        uint16_t nt = gg_name_table_base();
        uint8_t hscroll = (line < 16 && (reg[0] & 0x40)) ? 0 : reg[8];
        for (uint16_t x = 0; x < 256; x++) {
            uint8_t col = x >> 3;
            uint16_t vs = (col >= 24 && (reg[0] & 0x80)) ? 0 : gg.vdp.vscroll_frame;
            uint16_t y = (line + vs) % GG_NT_WRAP;
            uint8_t sx = (uint8_t) (x - hscroll);
            uint16_t e_addr = nt + ((y >> 3) * 32 + (sx >> 3)) * 2;
            uint16_t e = gg_vram[e_addr & 0x3FFF] | (gg_vram[(e_addr + 1) & 0x3FFF] << 8);
            uint16_t tile = e & 0x1FF;
            uint8_t row = y & 7, c = sx & 7;
            if (e & 0x400) row = 7 - row;
            if (e & 0x200) c = 7 - c;
            uint8_t px = tile_pixel(tile, row, c);
            color[x] = px + ((e & 0x800) ? 16 : 0);
            bg_prio[x] = (e & 0x1000) && px;
        }

        // sprites (up to 8 per line)
        uint16_t sat = gg_sat_base();
        uint8_t height = (reg[1] & 0x02) ? 16 : 8;
        uint8_t drawn = 0;
        uint8_t used[256] = {0};
        for (uint8_t i = 0; i < 64 && drawn < 8; i++) {
            uint8_t sy = gg_vram[sat + i];
            if (GG_SPR_END(sy))
                break;
            int16_t top = sy + 1;
            if (top > 0xF0) top -= 256;
            if (line < top || line >= top + height)
                continue;
            drawn++;
            int16_t sx = gg_vram[sat + 0x80 + i * 2];
            uint16_t n = gg_vram[sat + 0x81 + i * 2];
            if (reg[6] & 0x04) n |= 0x100;
            if (height == 16) n &= ~1;
            if (reg[0] & 0x08) sx -= 8;
            uint8_t row = line - top;
            uint16_t tile = n + (row >> 3);
            for (uint8_t c = 0; c < 8; c++) {
                int16_t x = sx + c;
                if (x < 0 || x > 255 || used[x])
                    continue;
                uint8_t px = tile_pixel(tile, row & 7, c);
                if (!px)
                    continue;
                used[x] = 1;
                if (!bg_prio[x])
                    color[x] = 16 + px;
            }
        }
        if (reg[0] & 0x20)
            memset(color, backdrop, 8);
    }

#ifdef GGSWAN_SMS
    // the whole picture squeezed (GGSWAN_SQUEEZE): WS line y shows picture
    // line y + y / 3 (the reference: that line, not scaled sprites)
    extern uint8_t gg_squeeze;
    if (gg_squeeze) {
        if (line % 4 != 3) {
            uint16_t wy = line - line / 4;
            for (uint16_t x = 0; x < GG_VIEW_W; x++) {
                uint16_t c = gg_color12(color[x + GG_VIEW_X]);
                fb[wy][x][0] = (c & 0xF) * 17;
                fb[wy][x][1] = ((c >> 4) & 0xF) * 17;
                fb[wy][x][2] = ((c >> 8) & 0xF) * 17;
            }
        }
    } else
#endif
    if (line >= GG_VIEW_Y && line < GG_VIEW_Y + GG_VIEW_H) {
        for (uint16_t x = 0; x < GG_VIEW_W; x++) {
            uint8_t ci = color[x + GG_VIEW_X];
            uint16_t c = gg_color12(ci);
            fb[line - GG_VIEW_Y][x][0] = (c & 0xF) * 17;
            fb[line - GG_VIEW_Y][x][1] = ((c >> 4) & 0xF) * 17;
            fb[line - GG_VIEW_Y][x][2] = ((c >> 8) & 0xF) * 17;
        }
    }
}


void host_line_hook(uint16_t line) {
    if (line < GG_ACTIVE)
        render_line(line);
}
#endif

/* === WonderSwan Color renderer (4bpp planar) === */

static uint8_t ws_pixel(uint16_t tile, uint8_t row, uint8_t col) {
    const uint8_t *p = iram + 0x4000 + tile * 32 + row * 4;
    uint8_t b = 7 - col;
    return ((p[0] >> b) & 1) | (((p[1] >> b) & 1) << 1) | (((p[2] >> b) & 1) << 2) | (((p[3] >> b) & 1) << 3);
}


extern volatile uint8_t act_line[], act_val[], act_n;
static uint8_t scr1_x(int y) {
#ifdef GGSWAN_SG1000
    (void) y;
    return ports[0x10];   // (no splits: the view)
#endif
    uint8_t v = act_val[0];
    for (int i = 1; i < act_n; i++)
        if (y >= act_line[i]) v = act_val[i];
    return v;
}

#ifdef GGSWAN_SMS
extern volatile uint8_t act_y[], act_sq;
#endif
// (the Y scroll of WS line y: the line interrupt's, with the squeezed picture)
static uint8_t scr1_y(int y) {
    uint8_t v = ports[0x11];
#ifdef GGSWAN_SG1000
    // (sgswan's whole picture: 2 more every six lines, a row of tiles
    // made with the six lines shown as their first rows)
    extern volatile uint8_t sg_sq_act;
    if (sg_sq_act)
        v += y / 6 * 2;
#endif
#ifdef GGSWAN_SMS
    if (act_sq)
        for (int i = 1; i < act_n; i++)
            if (y >= act_line[i]) v = act_y[i];
#endif
    return v;
}

static int screen_px(int scr, int x, int y, uint16_t *col) {
    uint16_t base = scr ? (ports[7] >> 4) << 11 : (ports[7] & 15) << 11;
    // (screen 2 inside the window: the background's priority tiles, its
    // scroll that of screen 1, set by line_irq on the WS: none here)
    int with1 = scr && !(ports[0] & 0x10);
    uint8_t sx = x + (scr && !with1 ? ports[0x12] : scr1_x(y)), sy = y + (scr && !with1 ? ports[0x13] : scr1_y(y));
    uint16_t e = iram[base + ((sy >> 3) * 32 + (sx >> 3)) * 2] | (iram[base + ((sy >> 3) * 32 + (sx >> 3)) * 2 + 1] << 8);
    uint16_t t = (e & 0x1FF) | (((e >> 13) & 1) << 9);
    uint8_t r = sy & 7, c = sx & 7;
    if (e & 0x8000) r = 7 - r;
    if (e & 0x4000) c = 7 - c;
    uint8_t px = ws_pixel(t, r, c);
    if (!px) return 0;
    *col = ((uint16_t*) (iram + 0xFE00))[((e >> 9) & 15) * 16 + px];
    return 1;
}

// WSSIM_PROBE=x,y (WS screen coordinates; the view starts at x 32): what
// each layer has at that pixel, printed with every picture written
static void ws_probe(int x, int y) {
    uint8_t ctrl = ports[0];
    printf("  probe WS (%d,%d): control %02X, scroll 1 %d,%d, GG reg 0-9:", x, y, ctrl, scr1_x(y), scr1_y(y));
    for (int i = 0; i < 10; i++) printf(" %02X", gg.vdp.reg[i]);
    printf(" vscroll %d\n", gg.vdp.vscroll_frame);
#ifndef GGSWAN_SG1000
    printf("    backdrop: port 01h %02X = %03X; Game Gear colour 0 %03X, colour 16 %03X, register 7 colour %03X\n", ports[1],
        ((uint16_t*) (iram + 0xFE00))[((ports[1] >> 4) & 15) * 16 + (ports[1] & 15)], gg_color12(0), gg_color12(16), gg_color12(16 + (gg.vdp.reg[7] & 15)));
#endif
    for (int scr = 0; scr < 2; scr++) {
        uint16_t base = scr ? (ports[7] >> 4) << 11 : (ports[7] & 15) << 11;
        int with1 = scr && !(ports[0] & 0x10);
        uint8_t sx = x + (scr && !with1 ? ports[0x12] : scr1_x(y)), sy = y + (scr && !with1 ? ports[0x13] : scr1_y(y));
        uint16_t a = base + ((sy >> 3) * 32 + (sx >> 3)) * 2;
        uint16_t e = iram[a] | (iram[a + 1] << 8);
        uint16_t t = (e & 0x1FF) | (((e >> 13) & 1) << 9);
        printf("    screen %d: map row %d column %d (IRAM %04X) entry %04X tile %d pixel %d\n", scr + 1, sy >> 3, sx >> 3, a, e, t,
            ws_pixel(t, (e & 0x8000) ? 7 - (sy & 7) : (sy & 7), (e & 0x4000) ? 7 - (sx & 7) : (sx & 7)));
    }
    uint8_t *tab = iram + ((ports[4] & 0x3F) << 9);
    for (int i = ports[5]; i < ports[5] + ports[6]; i++) {
        uint8_t *sp = tab + i * 4;
        uint8_t dy = y - sp[2], dx = x - sp[3];
        if (dy >= 8 || dx >= 8) continue;
        printf("    sprite %d: tile %d attr %02X at %d,%d\n", i, sp[0] | ((sp[1] & 1) << 8), sp[1], sp[3], sp[2]);
    }
#ifndef GGSWAN_SG1000
    // the Game Gear side: the name table entry under that pixel
    {
        int gx = x - WS_VIEW_ORIGIN_X + GG_VIEW_X, gy = y + GG_VIEW_Y;
        uint16_t nt = gg_name_table_base();
        uint16_t yy = (gy + gg.vdp.vscroll_frame) % GG_NT_WRAP;
        uint8_t sx = (uint8_t) (gx - gg.vdp.reg[8]);
        uint16_t a = nt + ((yy >> 3) * 32 + (sx >> 3)) * 2;
        uint16_t e = gg_vram[a & 0x3FFF] | (gg_vram[(a + 1) & 0x3FFF] << 8);
        printf("    Game Gear: picture (%d,%d) name table row %d column %d (VRAM %04X) entry %04X; sprites on the line:", gx, gy, yy >> 3, sx >> 3, a & 0x3FFF, e);
        uint16_t sat = gg_sat_base(); int h = (gg.vdp.reg[1] & 2) ? 16 : 8;
        for (int i = 0; i < 64; i++) {
            uint8_t sy = gg_vram[sat + i];
            if (GG_SPR_END(sy)) { printf(" (end at %d)", i); break; }
            int top = sy + 1; if (top > 0xF0) top -= 256;
            if (gy >= top && gy < top + h) printf(" %d@x%d", i, gg_vram[sat + 0x80 + i * 2]);
        }
        printf("\n");
    }
#endif
}

static void ws_render(void) {
    uint8_t ctrl = ports[0];
    for (int y = 0; y < 144; y++) for (int x = 0; x < 224; x++) {
        uint16_t c = ((uint16_t*) (iram + 0xFE00))[((ports[1] >> 4) & 15) * 16 + (ports[1] & 15)];
        uint16_t t;
        if ((ctrl & 1) && screen_px(0, x, y, &t)) c = t;
        // sprites: lower index on top
        int spr_lo = -1, spr_hi = -1; uint16_t clo = 0, chi = 0;
        if (ctrl & 4) {
            uint8_t *tab = iram + ((ports[4] & 0x3F) << 9);
            for (int i = ports[5] + ports[6] - 1; i >= ports[5]; i--) {
                uint8_t *s = tab + i * 4;
                uint8_t dy = y - s[2], dx = x - s[3];
                if (dy >= 8 || dx >= 8) continue;
                uint16_t tile = s[0] | ((s[1] & 1) << 8);
                if (s[1] & 0x80) dy = 7 - dy;
                if (s[1] & 0x40) dx = 7 - dx;
                uint8_t px = ws_pixel(tile, dy, dx);
                if (!px) continue;
                uint16_t cc = ((uint16_t*) (iram + 0xFE00))[(8 + ((s[1] >> 1) & 7)) * 16 + px];
                if (s[1] & 0x20) { spr_hi = i; chi = cc; } else { spr_lo = i; clo = cc; }
            }
        }
        if (spr_lo >= 0) c = clo;
        if (ctrl & 2) {
            int in = x >= ports[8] && x <= ports[0xA] && y >= ports[9] && y <= ports[0xB];
            int show = !(ctrl & 0x20) || ((ctrl & 0x10) ? !in : in);
            if (show && screen_px(1, x, y, &t)) c = t;
        }
        if (spr_hi >= 0) c = chi;
        wsfb[y][x][0] = ((c >> 8) & 15) * 17;
        wsfb[y][x][1] = ((c >> 4) & 15) * 17;
        wsfb[y][x][2] = (c & 15) * 17;
    }
}

extern volatile uint8_t act_line[], act_val[], act_n;
void video_init(void);
void video_present(void);
void sound_init(void);

int main(int argc, char **argv) {
    if (argc < 4) { fprintf(stderr, "usage: wssim rom frames prefix [keys] [every]\n"); return 1; }
    FILE *f = NULL;
#ifdef GGSWAN_MSX
    if (strcmp(argv[1], "none") != 0) {
        f = fopen(argv[1], "rb");
        if (!f) { perror(argv[1]); return 1; }
    }
#else
    f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 1; }
#endif
#ifdef GGSWAN_SG1000
    memset(psram, 0xFF, 65536);   // (as the plugin loads it)
#endif
#ifdef GGSWAN_SF7000
    // sfswan: a disk, in PSRAM banks 2-4 (main.c); the built-in IPL
    size_t n = fread(psram + 2 * 65536, 1, SF_DISK_SIZE + 1, f);
    fclose(f);
    if (n != SF_DISK_SIZE) { fprintf(stderr, "%s: not an SF-7000 disk image\n", argv[1]); return 1; }
    video_init();
    sound_init();
    gg_every_line = 1;
    sf_ram = MK_FP(0x1000, 0x0000);
    sf_ipl = sf_ipl_builtin;
    sf_ipl_size = sizeof(sf_ipl_builtin);
    sf_ipl_fast = 1;
    sf_ipl_font = SF_IPL_FONT;
    sf.inserted = 1;
    gg_init(1);
#elif defined(GGSWAN_MSX)
    memset(psram + MSX_BIOS_BANK * 65536, 0xFF, 0xC000);
    memcpy(psram + MSX_BIOS_BANK * 65536, msx_bios_main0, 0x4000);
    memcpy(psram + MSX_BIOS_BANK * 65536 + 0x4000, msx_bios_main1, 0x4000);
    memset(psram + MSX_BIOS_BANK * 65536 + 0x8000, 0xFF, 0x4000);   // (no logo ROM)
    memset(psram + MSX_RAM_BANK * 65536, 0, 0xE000);
    memset(psram + MSX_RAM_BANK * 65536 + 0xE000, 0xFF, 0x2000);
    memset(psram + MSX_CART_BANK * 65536, 0xFF, 65536);
    size_t n = 0;
    if (f) {
        static uint8_t tmp_cart[512 * 1024];
        n = fread(tmp_cart, 1, sizeof(tmp_cart), f);
        fclose(f);
        msx_lin_bank = 12;
        uint16_t dst_bank = n <= 65536 ? MSX_CART_BANK
            : n <= MSX_LIN_BANKS * 65536UL ? msx_lin_bank : MSX_ROM_FIRST_BANK;
        memcpy(psram + dst_bank * 65536, tmp_cart, n);
    }
    uint16_t banks8 = n ? (uint16_t) ((n + 0x1FFF) >> 13) : 0;
    video_init();
    sound_init();
    outportw(WS_CART_EXTBANK_ROM0_PORT, MSX_BIOS_BANK);
    outportw(WS_CART_EXTBANK_ROM1_PORT, MSX_CART_BANK);
    msx_bios_ptr = MK_FP(0x2000, 0x0000);
    msx_ram_lo = MK_FP(0x1000, 0x0000);
    gg_every_line = 1;
    gg_init(banks8);
#elif defined(GGSWAN_COLECO)
    // cvswan (wssim_cv): the built-in BIOS at 0000h, the cartridge (up to
    // 32 KiB) at 4000h of the PSRAM's first bank, as the plugin and
    // drcsys.c load them
    memcpy(psram, cv_bios_builtin, 0x2000);
    size_t n = fread(psram + 0x4000, 1, 0x8000, f);
    fclose(f);
    uint16_t banks = (n + 0x3FFF) >> 14;
    video_init();
    sound_init();
    gg_every_line = 1;
    gg_init(banks);
#else
    size_t n = fread(psram, 1, sizeof(psram), f);
    fclose(f);
    uint16_t banks = (n + 0x3FFF) >> 14;
    video_init();
    sound_init();
    gg_every_line = 1;   // the reference renderer draws line by line
    gg_init(banks);
#endif
    int frames = atoi(argv[2]);
    const char *keys = argc > 4 ? argv[4] : "";
    int every = argc > 5 ? atoi(argv[5]) : 60;
    for (int fr = 0; fr < frames; fr++) {
        const char *k = keys;
        while (*k) {
            int kf = atoi(k);
            const char *col = strchr(k, ':');
            if (!col) break;
            if (kf == fr) {
                long kv = strtol(col + 1, NULL, 16);
                gg.keys = kv & 0xFF;
#ifdef GGSWAN_COLECO
                // (the keypad as drcsys.py has it: 1000h | key << 8; 100:1100 is key 1)
                gg.cv_keypad = (kv & 0x1000) ? (uint8_t) ((kv >> 8) & 0x0F) : 0xFF;
#endif
            }
            const char *comma = strchr(col, ',');
            if (!comma) break;
            k = comma + 1;
        }
        if (getenv("GGSWAN_R0")) gg.vdp.reg[0] |= strtol(getenv("GGSWAN_R0"), NULL, 16);   // (tests: register 0 bits forced)
#ifdef GGSWAN_SF7000
        type_frame(fr, getenv("SF_TYPE"));
#endif
        gg_run_frame();   // (video_present at line 168)
#ifndef GGSWAN_SG1000
        if (getenv("GGSWAN_COLLSTAT")) {
            // how often could the collision flag's result be kept? Frames
            // (of those the game looks at the flag in) with the sprite
            // table, registers 1 and 6 and the sprites' tiles as they
            // were the frame before; and with the table alone the same
            static uint32_t prev, prev_sat; static unsigned n_used, n_same, n_sat;
            uint8_t *reg = gg.vdp.reg; uint16_t sat = gg_sat_base(); int h = (reg[1] & 2) ? 16 : 8;
            uint32_t hh = 2166136261u, hs;
            for (int i = 0; i < 64; i++) hh = (hh ^ gg_vram[sat + i]) * 16777619u;
            for (int i = 0; i < 128; i++) hh = (hh ^ gg_vram[sat + 0x80 + i]) * 16777619u;
            hh = (hh ^ reg[1]) * 16777619u; hh = (hh ^ reg[6]) * 16777619u;
            hs = hh;
            for (int i = 0; i < 64; i++) {
                uint8_t sy = gg_vram[sat + i];
                if (GG_SPR_END(sy)) break;
                uint16_t n = gg_vram[sat + 0x81 + i * 2] | ((reg[6] & 4) ? 0x100 : 0);
                if (h == 16) n &= ~1;
                for (int b = 0; b < h * 4; b++) hh = (hh ^ gg_vram[(n * 32 + b) & 0x3FFF]) * 16777619u;
            }
            if (gg.coll_used) { n_used++; if (hh == prev) n_same++; if (hs == prev_sat) n_sat++; }
            prev = hh; prev_sat = hs;
            if (fr == frames - 1) printf("collision flag looked at in %u frames; all it is made from the same as the frame before in %u, the sprite table alone in %u\n", n_used, n_same, n_sat);
        }
        if (getenv("GGSWAN_COLLDUMP") && (fr % 7 == 0 || gg_platform_sprite_status())) {
            // for colltest.py (the device's routine in Unicorn): registers
            // 1 and 6, the sprite table's address, the lines, the flag
            // here, the VRAM
            static FILE *cd;
            if (!cd) cd = fopen(getenv("GGSWAN_COLLDUMP"), "wb");
            uint8_t hd[8] = { gg.vdp.reg[1], gg.vdp.reg[6], gg_sat_base() & 0xFF, gg_sat_base() >> 8,
                              (uint8_t) GG_ACTIVE, gg_platform_sprite_status(), 0, 0 };
            fwrite(hd, 1, 8, cd);
            fwrite(gg_vram, 1, 0x4000, cd);
            fflush(cd);
        }
        if (getenv("GGSWAN_COLL")) {
            gg.coll_used = 1;   // (forced for the test)
            // the collision flag against a count of the sprites on each pixel
            static uint8_t cov[240][256];
            static unsigned n_set, n_bad;
            memset(cov, 0, sizeof(cov));
            uint8_t *reg = gg.vdp.reg; uint16_t sat = gg_sat_base(); int h = (reg[1] & 2) ? 16 : 8, hit = 0;
            for (int i = 0; i < 64 && (reg[1] & 0x40); i++) {
                uint8_t sy = gg_vram[sat + i];
                if (GG_SPR_END(sy)) break;
                int top = (uint8_t) (sy + 1);
                if (top >= GG_ACTIVE) continue;
                uint8_t sx = gg_vram[sat + 0x80 + i * 2];
                uint16_t n = gg_vram[sat + 0x81 + i * 2] | ((reg[6] & 4) ? 0x100 : 0);
                if (h == 16) n &= ~1;
                for (int r = 0; r < h; r++) for (int c = 0; c < 8; c++) {
                    if (!tile_pixel((n + (r >> 3)) & 0x1FF, r & 7, c)) continue;
                    if (top + r >= 240) continue;
                    if (++cov[top + r][(uint8_t) (sx + c)] > 1) hit = 1;
                }
            }
            int got = gg_platform_sprite_status() != 0;
            n_set += hit; if (got != hit) n_bad++;
            if (fr == frames - 1) printf("collision flag: set in %u frames, %u frames differ from the pixel count\n", n_set, n_bad);
        }
#endif
#ifdef GGSWAN_SG1000
        if (getenv("WSSIM_SAT") && fr + 1 == atoi(getenv("WSSIM_SAT"))) {
            uint32_t hid[32]; uint8_t sat[128];
            memcpy(sat, gg_vram + gg_sat_base(), 128);
            uint8_t any = sg_sprite_hidden(sat, hid);
            printf("reg1 %02X view %d,%d hidden %d\n", gg.vdp.reg[1], gg_view_x, gg_view_y, any);
            for (int i = 0; i < 32 && sat[i * 4] != 0xD0; i++)
                printf("  %2d: y %3d x %3d pat %02X col %02X hid %08lX\n", i, sat[i * 4], sat[i * 4 + 1], sat[i * 4 + 2], sat[i * 4 + 3], any ? (unsigned long) hid[i] : 0ul);
        }
#endif
        if (every && (fr + 1) % every == 0) {
            ws_render();
            long diff = 0;
            for (int y = 0; y < 144; y++) for (int x = 0; x < GG_VIEW_W; x++)
                if (memcmp(fb[y][x], wsfb[y][x + WS_VIEW_ORIGIN_X], 3)) diff++;
            printf("frame %5d: %5.1f%% pixels differ, splits %d:", fr + 1, diff * 100.0 / (GG_VIEW_W * 144), act_n); for (int i = 0; i < act_n; i++) printf(" %d=%d", act_line[i], act_val[i]); printf("\n");
            if (getenv("WSSIM_PROBE")) {
                int px = 0, py = 0;
                sscanf(getenv("WSSIM_PROBE"), "%d,%d", &px, &py);
                ws_probe(px, py);
            }
            char path[512];
            snprintf(path, sizeof(path), "%s_%05d.ppm", argv[3], fr + 1);
            FILE *o = fopen(path, "wb");
            fprintf(o, "P6\n%d %d\n255\n", GG_VIEW_W + 8 + 224, 144);
            for (int y = 0; y < 144; y++) {
                fwrite(fb[y], 1, GG_VIEW_W * 3, o);
                static const uint8_t gap[8 * 3] = {0};
                fwrite(gap, 1, sizeof(gap), o);
                fwrite(wsfb[y], 1, 224 * 3, o);
            }
            fclose(o);
        }
    }
    return 0;
}
