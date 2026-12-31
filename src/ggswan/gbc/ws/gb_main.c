/**
 * gbswan - Game Boy (DMG) plugin for swanshell (nileswan).
 *
 * The menu leaves the .gb file's path in the IPC area and starts this. The
 * ROM is read from the SD card into the nileswan's PSRAM (64 KiB banks
 * from 0: four of the Game Boy's 16 KiB banks each), which the Game Boy's
 * 0000h and 4000h reach through the cartridge's ROM windows; its
 * cartridge RAM is the SRAM behind the RAM window. The machine is
 * core/gbf_hw.c with the interpreter of core/gb_cpu.c; the picture is
 * gb_video.c. GB-MEMORY-MAP.md has where everything is.
 *
 * Keys: the X pad is the Game Boy's; A and B; START; Y3 (Y down) or Y2
 * (Y right) is SELECT. START + Y1 (Y up) held for a second: back to the
 * menu. START + Y4 (Y left): figures on the screen (gb_video.c).
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <stdint.h>
#include <string.h>
#include <wonderful.h>
#include <ws.h>
#include <nile.h>
#include <nilefs.h>
#include "gb.h"
#include "gbv.h"
#include "gb_ws.h"
#include "gb_drc.h"
#include "../../ws/version.h"
#include "../../ws/refresh.h"

#define ROM_MAX_BANKS 256       // of 16 KiB: 4 MiB (PSRAM banks 0-63; below the linear area's, lin_move)
#define PATH_SIZE 260

uint16_t gbf_rom0_off, gbf_romx_off, gbf_ram_off;

void gbf_plat_ram(void) {
    outportw(WS_CART_EXTBANK_RAM_PORT, gb.ram_bank >> 3);
    gbf_ram_off = (gb.ram_bank & 7) << 13;
    // the cartridge's RAM for the recompiled code: 1 plain RAM that can
    // be reached, 2 none or disabled (reads FFh, writes lost), 0 ask C
    // (MBC2's half bytes, MBC3's clock)
    drc_ram_ok = gb.mbc == 2 || (gb.mbc == 3 && gb.rtc_sel) ? 0 : gb.ram_banks && (gb.ram_on || !gb.mbc || gb_ram_fixed) ? 1 : 2;
    drc_ram_seg = 0x1000 + (gbf_ram_off >> 4) - 0xA00;
    // (blocks translated taking it for plain RAM that is enabled: gb_drc.c, cart_sure)
    if (drc_cart_assumed && drc_ram_ok != 1) drc_cart_break = 1;
    // (gb_drc_asm.s, s_wrt: 0 no "RAM on" register at 0000h-1FFFh or not a plain one, 1 off, 2 on)
    drc_ramg = gb.mbc == 1 || gb.mbc == 3 || gb.mbc == 5 ? 1 + (gb.ram_on != 0) : 0;
}

void gbf_plat_map(void) {
    // (drc_rom_base, gb_drc.h: the ROM's first bank in the PSRAM)
    outportw(WS_CART_EXTBANK_ROM0_PORT, drc_rom_base + (gb.rom0_bank >> 2));
    gbf_rom0_off = (gb.rom0_bank & 3) << 14;
    outportw(WS_CART_EXTBANK_ROM1_PORT, drc_rom_base + (gb.romx_bank >> 2));
    gbf_romx_off = (gb.romx_bank & 3) << 14;
    // (the recompiled code's way to the two ROM areas: segments the Game
    // Boy's address is the offset in)
    drc_segtab[0] = 0x2000 + (gbf_rom0_off >> 4);
    drc_segtab[1] = 0x3000 + (gbf_romx_off >> 4) - 0x400;
    // (the first ROM area's bank has changed: MBC1's mode. s_exit_dyn's
    // small table for that area has no bank in it)
    // (drc_kodd: the keys of the blocks of the other speed, gb_drc.c)
    uint16_t k0 = (gb.rom0_bank + 1) | drc_kodd;
    if (drc_key0 != k0) {
        memset((uint8_t*) DRC_RC0, 0xFF, 0x800);
        // (and the blocks' own jumps to addresses there - the joined
        // exits, and from patch 192 the exits that remember where they
        // went - have no bank in them either: everything translated is
        // forgotten, gbd_run_frame)
        drc_key0_break |= 1;
    }
    drc_key0 = k0;
    drc_keyx = (gb.romx_bank + 1) | drc_kodd;
    drc_hash0 = drc_key0 << 5;      // (their part of the table's hash)
    drc_hashx = drc_keyx << 5;
    // (an image's regions: the bank's, unless a block runs - gb_drc_asm.s
    // does it there, where the block's own code is no longer needed)
    if (gb_phase != GB_PHASE_RUN) gbd_reg_sync();
    gbf_plat_ram();
    // the write that changes the second ROM area's bank (gb_drc_asm.s:
    // s_wrt): 2000h up to drc_mbc_top (its high byte), the bits of the
    // value that count, whether 0 means 1, the other register's bits
    // (MBC2: 0000h-3FFFh with the address' bit 8 set, four bits. X
    // changes its bank some 75 times a frame; until patch 168 an MBC2's
    // went through C, a seventh of X's time)
    drc_mbc_top = gb.mbc == 1 || gb.mbc == 2 || gb.mbc == 3 ? 0x40 : gb.mbc == 5 ? 0x30 : 0;
    drc_mbc_lo = gb.mbc == 2 ? 0 : 0x20;
    drc_mbc_or = gb.mbc != 2;
    drc_mbc_and = gb.mbc == 1 ? 0x1F : gb.mbc == 2 ? 0x0F : gb.mbc == 3 ? 0x7F : 0xFF;
    drc_mbc_z1 = gb.mbc != 5;
    drc_mbc_hi = gb.mbc == 1 ? (uint16_t) gb.bank_hi << 5 : gb.mbc == 5 ? (uint16_t) (gb.mbc1_mode & 1) << 8 : 0;
    drc_bank_mask = gb.rom_banks - 1;
}

/* ---- text (before the game, and when something is wrong): screen 2 with
   the font of the other plugins at tiles 386 and up (gb_map.h), in the
   4 bits a pixel mode: plane 0 the glyph (color 1), plane 2 the rest
   (color 4), so that the background is not clear ---- */

#include "../../ws/font.inc"
#define TEXT_MAP ((uint16_t*) GB_TEXTMAP)
#define FONT_TILE GB_FONT_TILE
static uint8_t text_row;

static void wait_vblank(void);
static void text_init(void) {
    outportb(WS_DISPLAY_CTRL_PORT, 0);
    // The 2 bits a pixel mode, coming from the menu's 4: on the console
    // the first screen was drawn with the tiles still read as 4 bits a
    // pixel ones (pieces of the menu's picture), and the second one, set
    // up the same way after a key, was right. Set at the start of the
    // vertical blank and again two frames later, it is right from the
    // first (hw_test 2, 2026-11-16). Which of the two it takes is not
    // known.
    wait_vblank();
    ws_system_set_mode(WS_MODE_COLOR_4BPP);
    wait_vblank();
    wait_vblank();
    ws_system_set_mode(WS_MODE_COLOR_4BPP);
    // (48 glyphs, kept for the game's figures and menu)
    for (uint8_t i = 0; i < sizeof(font_data) / 8; i++) {
        uint8_t *t = (uint8_t*) GB_TILE(FONT_TILE + i);
        for (uint8_t r = 0; r < 8; r++) {
            uint8_t g = font_data[i * 8 + r];
            t[r * 4] = g;
            t[r * 4 + 1] = 0;
            t[r * 4 + 2] = 0xFF;        // (the glyph color 5, the rest 4: gbcswan's
                                        // game palettes take colors 0-3 of every palette)
            t[r * 4 + 3] = 0;
        }
    }
    for (uint16_t i = 0; i < 32 * 32; i++)
        TEXT_MAP[i] = FONT_TILE;
    WS_DISPLAY_COLOR_MEM(0)[4] = 0xFFF;
    WS_DISPLAY_COLOR_MEM(0)[5] = 0x000;
    outportb(WS_SCR_BASE_PORT, (GB_TEXTMAP >> 11) << 4 | (GB_TEXTMAP >> 11));
    outportb(0x12, 0);
    outportb(0x13, 0);
    outportb(0x01, 0);
    outportb(WS_DISPLAY_CTRL_PORT, WS_DISPLAY_CTRL_SCR2_ENABLE);
    text_row = 1;
}

// a string literal in the ROM, not in the internal RAM's C data (gbcswan:
// the C data must end by 0E00h, gb_map.h)
#define FS(s) ({ static const char __far fs_s_[] = s; fs_s_; })

static void text_put(uint8_t row, uint8_t col, const char __far *s) {
    for (; *s && col < 28; s++, col++) {
        char c = *s;
        if (c >= 'a' && c <= 'z') c -= 32;
        uint8_t k = 0;
        for (uint8_t i = 0; font_chars[i]; i++)
            if (font_chars[i] == c) { k = i; break; }
        TEXT_MAP[row * 32 + col] = FONT_TILE + k;
    }
}
static void text_print(const char __far *s) {
    if (text_row < 17) { text_put(text_row, 1, s); text_row += 2; }
}
static void text_hex(const char __far *label, uint32_t v) {
    static const char __far digits[] = "0123456789ABCDEF";
    char buf[9];
    for (uint8_t i = 0; i < 8; i++)
        buf[i] = digits[(v >> ((7 - i) * 4)) & 15];
    buf[8] = 0;
    if (text_row < 17) {
        text_put(text_row, 1, label);
        text_put(text_row, 16, buf);
        text_row += 2;     // (a row left empty between the lines: the letters fill their eight)
    }
}

// the game's name: the file's, without the folders and the extension,
// on two lines at most (26 characters each)
static void text_title(const char *path) {
    const char *name = path;
    for (const char *q = path; *q; q++)
        if (*q == '/') name = q + 1;
    uint16_t len = 0, dot = 0;
    while (name[len]) {
        if (name[len] == '.') dot = len;
        len++;
    }
    if (dot) len = dot;
    char line[27];
    for (uint8_t l = 0; l < 2 && len; l++) {
        uint8_t n = len > 26 ? 26 : (uint8_t) len;
        for (uint8_t i = 0; i < n; i++) line[i] = name[i];
        line[n] = 0;
        if (len > n && text_row < 17) {
            text_put(text_row, 1, line);    // (the second line right under the first)
            text_row++;
        } else {
            text_print(line);
        }
        name += n;
        len -= n;
    }
}

// a size in KB (rounded up), in decimal, where text_hex puts its value
static void text_kb(const char __far *label, uint32_t bytes) {
    char t[12];
    uint32_t kb = (bytes + 1023) >> 10;
    char d[8];
    uint8_t k = 0, n = 0;
    do {
        d[k++] = '0' + (uint8_t) (kb % 10);
        kb /= 10;
    } while (kb && k < 7);
    while (k)
        t[n++] = d[--k];
    t[n++] = ' ';
    t[n++] = 'K';
    t[n++] = 'B';
    t[n] = 0;
    if (text_row < 17) {
        text_put(text_row, 1, label);
        text_put(text_row, 16, t);
        text_row += 2;
    }
}

// a number in decimal, where text_hex puts its value (the patch: as the
// other plugins show it)
static void text_dec(const char __far *label, uint16_t v) {
    char t[6], d[5];
    uint8_t k = 0, n = 0;
    do {
        d[k++] = '0' + (uint8_t) (v % 10);
        v /= 10;
    } while (v);
    while (k)
        t[n++] = d[--k];
    t[n] = 0;
    if (text_row < 17) {
        text_put(text_row, 1, label);
        text_put(text_row, 16, t);
        text_row += 2;
    }
}

static void dyn_save(void);
static void dyn_read(uint8_t again);
// back to the menu, as the other plugins
static void leave(void) {
    gbd_reg_home();     // (patch 543, dynamic regions: the linear area as the menu left it)
    dyn_save();         // (the blocks translated since, for the next start: patch 382)
    ia16_disable_irq();
    outportb(WS_INT_ENABLE_PORT, 0);
    outportb(WS_SDMA_CTRL_PORT, 0);
    outportb(WS_SOUND_CH_CTRL_PORT, 0);
    outportb(WS_DISPLAY_CTRL_PORT, 0);
    refresh_restore();      // (the menu's screen at the WonderSwan's own 75 Hz)
    outportb(WS_CART_BANK_FLASH_PORT, WS_CART_BANK_FLASH_DISABLE);
    outportw(WS_CART_EXTBANK_RAM_PORT, 0);
    outportw(WS_CART_EXTBANK_ROM0_PORT, 0xFFFF);
    outportw(WS_CART_EXTBANK_ROM1_PORT, 0xFFFF);
    outportw(IO_NILE_SPI_CNT, NILE_SPI_CLOCK_CART | NILE_SPI_DEV_NONE);
    outportb(IO_NILE_EMU_CNT, 0);
    nile_soft_reset();
}

static void wait_vblank(void) {
    // (the frame in two runs, refresh.h, with nothing serving the line
    // interrupts: the short run's last line would never let 144 come)
    if (refresh_split) outportb(WS_LCD_VTOTAL_PORT, 158);
    while (inportb(WS_DISPLAY_LINE_PORT) == 144) {}
    while (inportb(WS_DISPLAY_LINE_PORT) != 144) {}
}

// the reason, then A: back to the menu
static void fail(const char __far *what, uint32_t v) {
    text_hex(what, v);
    text_print(FS("A: BACK TO THE MENU"));
    while (ws_keypad_scan() & WS_KEY_A) wait_vblank();
    while (!(ws_keypad_scan() & WS_KEY_A)) wait_vblank();
    leave();
}

#ifdef GB_HWTEST
/* ---- a test of the hardware (first run on a WonderSwan, 2026-11-16: the
   text was other tiles and the game did not start). Text with tiles below
   512 and the mono palettes set too, so that it reads whatever the answers
   are. ---- */
static void hw_put(uint8_t row, uint8_t col, const char __far *s) {
    uint16_t *map = (uint16_t*) 0x4800;
    for (; *s && col < 28; s++, col++) {
        char c = *s;
        uint8_t k = 0;
        for (uint8_t i = 0; font_chars[i]; i++)
            if (font_chars[i] == c) { k = i; break; }
        map[row * 32 + col] = 384 + k;
    }
}
static void hw_hex(uint8_t row, const char __far *label, uint16_t v) {
    static const char __far digits[] = "0123456789ABCDEF";
    char buf[5];
    for (uint8_t i = 0; i < 4; i++)
        buf[i] = digits[(v >> ((3 - i) * 4)) & 15];
    buf[4] = 0;
    hw_put(row, 1, label);
    hw_put(row, 14, buf);
}
/* The same code timed in the internal RAM and in the PSRAM (the linear
   area, where the translated code runs), in lines of the display (256
   cycles each), as ggswan's X3 (X down) test, and then what translated
   code does with the cartridge: its RAM read and written, a bank port
   written. First run on a WonderSwan: the plugins at about half the
   emulator's frames a second. */
#define BENCH_IRAM 0x9100u
#define BENCH_SEG  0xC000u      // (the last code segment: nothing is translated yet)
#define BENCH_OFF  0xF000u
static const uint8_t bn_mix[] = { 0x01, 0xD3, 0x8A, 0x07, 0xA2, 0x20, 0x90,       // add bx, dx; mov al, [bx]; mov [9020h], al
    0x83, 0x2E, 0x22, 0x90, 0x05, 0x7E, 0x00, 0x88, 0xC4 };                         // sub word [9022h], 5; jle $+2; mov ah, al
static const uint8_t bn_jmp8[] = { 0xEB, 0x00 };
static const uint8_t bn_jmp16[] = { 0xE9, 0x00, 0x00 };
static const uint8_t bn_rd_iram[] = { 0x8A, 0x07 };                                // mov al, [bx]
static const uint8_t bn_rd_sram[] = { 0x26, 0x8A, 0x07 };                          // mov al, es:[bx]
static const uint8_t bn_wr_sram[] = { 0x26, 0x88, 0x07 };                          // mov es:[bx], al
static const uint8_t bn_out[] = { 0xE7, 0xD2 };                                    // out D2h, ax (the ROM0 window's bank)
static const uint8_t bn_nop[] = { 0x90 };
static const uint8_t bn_pushpop[] = { 0x50, 0x58 };                                // push ax; pop ax
static const uint8_t bn_callret[] = { 0xE8, 0x02, 0x00, 0xEB, 0x01, 0xC3 };        // call f; jmp short over; f: ret; over:
static const uint8_t bn_in[] = { 0xE5, 0xD2 };                                     // in ax, D2h
static const uint8_t bn_rdw[] = { 0x8B, 0x07 };                                    // mov ax, [bx]
static const uint8_t bn_rdwo[] = { 0x8B, 0x47, 0x01 };                             // mov ax, [bx + 1] (a word at an odd address)
static const uint8_t bn_shl4[] = { 0xC1, 0xE0, 0x04 };                             // shl ax, 4
static const uint8_t bn_call[] = { 0xE8, 0x00, 0x00, 0x83, 0xC4, 0x02 };           // call $+3; add sp, 2
static uint16_t bn_build(uint8_t *b, const uint8_t __far *body, uint8_t len, uint8_t copies, uint16_t n) {
    uint8_t *p = b;
    *p++ = 0x50; *p++ = 0x53; *p++ = 0x51; *p++ = 0x52; *p++ = 0x06;   // push ax, bx, cx, dx, es
    *p++ = 0xB8; *p++ = 0x00; *p++ = 0x10; *p++ = 0x8E; *p++ = 0xC0;   // mov ax, 1000h; mov es, ax
    *p++ = 0xBB; *p++ = 0x00; *p++ = 0x40;                             // mov bx, 4000h
    *p++ = 0x31; *p++ = 0xD2;                                          // xor dx, dx
    *p++ = 0xE5; *p++ = 0xD2;                                          // in ax, D2h
    *p++ = 0xB9; *p++ = n; *p++ = n >> 8;                              // mov cx, n
    uint8_t *loop = p;
    for (uint8_t i = 0; i < copies; i++)
        for (uint8_t j = 0; j < len; j++)
            *p++ = body[j];
    *p++ = 0x49;                                                       // dec cx
    *p++ = 0x74; *p++ = 3;                                             // jz done
    uint16_t rel = (uint16_t) (loop - (p + 3));
    *p++ = 0xE9; *p++ = rel; *p++ = rel >> 8;                          // jmp loop
    *p++ = 0x07; *p++ = 0x5A; *p++ = 0x59; *p++ = 0x5B; *p++ = 0x58;   // done: pop...
    *p++ = 0xCB;                                                       // retf
    return (uint16_t) (p - b);
}
static uint16_t bn_time(uint16_t seg, uint16_t off) {
    uint16_t fp2[2] = { off, seg };
    outportb(WS_TIMER_CTRL_PORT, WS_TIMER_CTRL_HBL_DISABLE);
    outportw(WS_TIMER_HBL_RELOAD_PORT, 0xFFFF);
    outportb(WS_TIMER_CTRL_PORT, WS_TIMER_CTRL_HBL_ONESHOT);
    __asm__ volatile ("lcall *%0" : : "m" (fp2) : "ax", "bx", "cx", "dx", "memory");
    uint16_t left = inportw(WS_TIMER_HBL_COUNTER_PORT);
    outportb(WS_TIMER_CTRL_PORT, WS_TIMER_CTRL_HBL_DISABLE);
    return 0xFFFF - left;
}
static void hw_hex2(uint8_t row, const char __far *label, uint16_t a, uint16_t b) {
    static const char __far digits[] = "0123456789ABCDEF";
    char buf[5];
    buf[4] = 0;
    hw_put(row, 1, label);
    for (uint8_t i = 0; i < 4; i++) buf[i] = digits[(a >> ((3 - i) * 4)) & 15];
    hw_put(row, 12, buf);
    for (uint8_t i = 0; i < 4; i++) buf[i] = digits[(b >> ((3 - i) * 4)) & 15];
    hw_put(row, 18, buf);
}
#define BN_TESTS 15
static void hw_bench(void) {
    struct { const uint8_t __far *body; uint8_t len, copies; const char __far *name; } t[BN_TESTS] = {
        { bn_mix, sizeof(bn_mix), 16, FS("MIX") },
        { bn_jmp8, sizeof(bn_jmp8), 64, FS("JMP8") },
        { bn_jmp16, sizeof(bn_jmp16), 64, FS("JMP16") },
        { bn_call, sizeof(bn_call), 32, FS("CALL") },
        { bn_rd_iram, sizeof(bn_rd_iram), 64, FS("RD IRAM") },
        { bn_rd_sram, sizeof(bn_rd_sram), 64, FS("RD SRAM") },
        { bn_wr_sram, sizeof(bn_wr_sram), 64, FS("WR SRAM") },
        { bn_out, sizeof(bn_out), 64, FS("OUT D2") },
        { bn_nop, sizeof(bn_nop), 128, FS("NOP") },
        { bn_pushpop, sizeof(bn_pushpop), 64, FS("PUSHPOP") },
        { bn_callret, sizeof(bn_callret), 32, FS("CALLRET") },
        { bn_in, sizeof(bn_in), 64, FS("IN D2") },
        { bn_rdw, sizeof(bn_rdw), 64, FS("RD WORD") },
        { bn_rdwo, sizeof(bn_rdwo), 64, FS("RD W ODD") },
        { bn_shl4, sizeof(bn_shl4), 64, FS("SHL 4") },
    };
    // the pages: a header and up to seven tests each, on every other row
    // from the second (test | 80h: with the cartridge's waits off, port 60h
    // bits 1 and 3 clear - what the menu's "fast SRAM" setting does)
    static const uint8_t pages[3][7] = {
        { 0, 1, 2, 3, 4, 5, 0xFF },
        { 6, 7, 0x84, 0x85, 0x86, 0x87, 0xFF },
        { 8, 9, 10, 11, 12, 13, 14 },
    };
    static const char __far names[3][7] = { "BENCH1", "BENCH2", "BENCH3" };
    uint16_t *map = (uint16_t*) 0x4800;
    uint8_t ie = inportb(WS_INT_ENABLE_PORT);
    outportb(WS_INT_ENABLE_PORT, 0);
    outportb(WS_CART_BANK_FLASH_PORT, WS_CART_BANK_FLASH_DISABLE);
    outportw(WS_CART_EXTBANK_RAM_PORT, 0);
    uint8_t *b = (uint8_t*) BENCH_IRAM;
    uint8_t m = inportb(0x60);
    for (uint8_t pg = 0; pg < 3; pg++) {
        for (uint16_t i = 0; i < 32 * 32; i++) map[i] = 384;
        hw_hex2(1, names[pg], m, inportb(0xA0));
        for (uint8_t k = 0; k < 7; k++) {
            uint8_t i = pages[pg][k];
            if (i == 0xFF) break;
            uint8_t fast = i & 0x80;
            i &= 0x7F;
            if (fast) outportb(0x60, m & ~0x0A);
            uint16_t len = bn_build(b, t[i].body, t[i].len, t[i].copies, 4000);
            gbd_lin_put(BENCH_SEG, BENCH_OFF, b, len);
            uint16_t a = bn_time(0x0000, BENCH_IRAM);
            uint16_t c = bn_time(BENCH_SEG, BENCH_OFF);
            outportb(0x60, m);
            hw_hex2(3 + k * 2, t[i].name, a, c);
            if (fast) hw_put(3 + k * 2, 10, FS("F"));
        }
        hw_put(1, 24, FS("ST"));
        while (!(ws_keypad_scan() & WS_KEY_START)) wait_vblank();
        while (ws_keypad_scan()) wait_vblank();
    }
    outportb(WS_INT_ENABLE_PORT, ie);
}

static void hw_test(uint16_t old_mask) {
    outportb(WS_DISPLAY_CTRL_PORT, 0);
    uint8_t mode_before = inportb(0x60);
    // (test 1 on the console: the first screen was drawn with other tiles,
    // the second, after a key, was right. So here: the mode set at the
    // start of the vertical blank, and set again two frames later)
    wait_vblank();
    ws_system_set_mode(WS_MODE_COLOR);
    wait_vblank();
    wait_vblank();
    ws_system_set_mode(WS_MODE_COLOR);
    // is the internal RAM above 4000h there at once? (written right after
    // the mode is set, read after a few frames)
    volatile uint8_t *early = (volatile uint8_t*) 0x9010;
    early[0] = 0x11; early[1] = 0x22;
    uint8_t early_now = early[0];
    for (uint8_t i = 0; i < 4; i++) wait_vblank();
    uint8_t early_later = early[0];
    // the font at tiles 384-427 (3800h), the same again shifted by one
    // letter at 896-939 (5800h): "BANK A" is drawn with tile 384 + 'A' and
    // the bank bit: an A if the bit is not used, a B if it is
    for (uint8_t i = 0; i < sizeof(font_data) / 8; i++) {
        uint8_t *t = (uint8_t*) 0x3800 + (uint16_t) i * 16;
        uint8_t *u = (uint8_t*) 0x5800 + (uint16_t) i * 16;
        uint8_t j = i + 1 < sizeof(font_data) / 8 ? i + 1 : i;
        for (uint8_t r = 0; r < 8; r++) {
            t[r * 2] = font_data[i * 8 + r]; t[r * 2 + 1] = 0;
            u[r * 2] = font_data[j * 8 + r]; u[r * 2 + 1] = 0;
        }
    }
    uint16_t *map = (uint16_t*) 0x4800;
    for (uint16_t i = 0; i < 32 * 32; i++) map[i] = 384;
    WS_DISPLAY_COLOR_MEM(0)[0] = 0xFFF;
    WS_DISPLAY_COLOR_MEM(0)[1] = 0x000;
    WS_DISPLAY_COLOR_MEM(0)[4] = 0xFFF;
    WS_DISPLAY_COLOR_MEM(0)[5] = 0x000;
    outportb(0x1C, 0x00); outportb(0x1D, 0x00); outportb(0x1E, 0xF0); outportb(0x1F, 0xFF);
    outportw(0x20, 0x0070);     // mono palette 0: color 0 white, color 1 black
    outportb(WS_SCR_BASE_PORT, (0x4800 >> 11) << 4 | (0x4800 >> 11));
    outportb(0x12, 0); outportb(0x13, 0); outportb(0x01, 0);
    outportb(WS_DISPLAY_CTRL_PORT, WS_DISPLAY_CTRL_SCR2_ENABLE);

    // (every other row, from the second to the sixteenth: the first row
    // is cut on Gio's console and rows next to each other run together)
    hw_put(1, 1, FS("GBSWAN HW TEST 3"));
    hw_hex(3, FS("BEFORE 60"), mode_before);
    hw_hex(5, FS("MODE 60"), inportb(0x60));
    hw_hex(7, FS("EARLY"), (uint16_t) early_now << 8 | early_later);
    hw_put(9, 1, FS("BANK"));
    {   // 'A' is font_chars[11]
        map[9 * 32 + 14] = 0x2000 | (384 + 11);
    }
    hw_hex(11, FS("LIN C0"), inportb(0xC0));
    hw_hex(13, FS("MASK"), old_mask);
    // at least three seconds, then START
    hw_put(15, 1, FS("WAIT"));
    for (uint8_t i = 0; i < 225; i++) wait_vblank();
    hw_put(15, 1, FS("PRESS START"));
    while (!(ws_keypad_scan() & WS_KEY_START)) wait_vblank();
    while (ws_keypad_scan()) wait_vblank();

    for (uint16_t i = 0; i < 32 * 32; i++) map[i] = 384;
    hw_put(1, 1, FS("GBSWAN HW TEST 3B"));
    // a place read through the linear area (segment 4000h), as the
    // recompiler's (written there, it read back unchanged on the console,
    // test 2; not written any more: gbrun.py stops at such a write)
    volatile uint8_t __far *p = MK_FP(0x4000, 0x0123);
    uint8_t a0 = *p;
    hw_hex(3, FS("LIN READ"), a0);
    // the same place written through the RAM window (flash on), bank as
    // ggswan works it out, and read through the linear area
    uint16_t bank = (((uint16_t) inportb(0xC0) << 4) | 4) & (old_mask & NILE_SEG_MASK_ROM_MASK);
    hw_hex(5, FS("BANK OF 4000"), bank);
    uint8_t b0 = *p;
    outportb(WS_CART_BANK_FLASH_PORT, WS_CART_BANK_FLASH_ENABLE);
    outportw(WS_CART_EXTBANK_RAM_PORT, bank);
    *(volatile uint8_t __far*) MK_FP(0x1000, 0x0123) = (uint8_t) (b0 ^ 0x5A);
    outportb(WS_CART_BANK_FLASH_PORT, WS_CART_BANK_FLASH_DISABLE);
    outportw(WS_CART_EXTBANK_RAM_PORT, 0);
    uint8_t b1 = *p;
    hw_hex(7, FS("RAM WRITE"), (uint16_t) b0 << 8 | b1);        // works: they differ by 5Ah
    // the internal RAM above 4000h
    volatile uint8_t *q = (volatile uint8_t*) 0x9000;
    *q = 0xA5;
    hw_hex(9, FS("IRAM 9000"), *q);
    hw_put(15, 1, FS("PRESS START"));
    while (!(ws_keypad_scan() & WS_KEY_START)) wait_vblank();
    while (ws_keypad_scan()) wait_vblank();
    hw_bench();
}
#endif

/* ---- the ROM ---- */

static FATFS fs;
static FIL fp;
static char rom_path[PATH_SIZE];
static uint16_t cfg_dot;       // (cfg_ext: where rom_path's extension begins)

/*
 * The linear area (the plugin's own code, the recompiler's memory, a state
 * kept, the .dyn's blocks: GB-MEMORY-MAP.md) is in the PSRAM banks
 * ((port C0h << 4) | n) & the ROM banks' mask (port E4h): 10h-1Fh with
 * the mask the menu leaves (1Fh), where a ROM over 1 MiB would go. Patch
 * 383: the mask made 7Fh, the linear area is the banks 70h-7Fh, and the
 * ROM can have banks 0-6Fh (4 MiB: the Game Boy's ROMs are a power of
 * two). The plugin's code (segments E000h-F000h, the end of the area, and
 * since patch 500 the upper half of D000h) is copied there first: the
 * mask is changed while the code runs from those segments, the same code
 * then read from the new banks.
 * Patch 494: started with 8 MiB in view (mask 7Fh) - an image for a game
 * of 4 MiB, loaded at the end of those 8 MiB, or the builder making one
 * (the tools start it so) - the mask is made FFh and the linear area is
 * the banks F0h-FFh: the regions an image has no room for below 80h are
 * above it. The game is then from bank 20h and the state's banks are
 * 80h-83h (aot_find; gb_drc.h, drc_rom_base).
 */
#define LIN_MASK 0x7Fu
static uint16_t rom_max_banks = 64;
static uint16_t lin_move(uint16_t mask_now) {
    uint16_t c0 = (uint16_t) inportb(0xC0 /* the linear area's bank */) << 4;
    uint16_t lin_mask = mask_now == 0x7F ? 0xFF : LIN_MASK;
    uint16_t from = c0 & mask_now, to = c0 & lin_mask;
    if (to > from) {
        // (patch 500: and the upper half of segment D000h, where the
        // plugin's code may start - GB_CODE_LOW, gb_map.h)
        for (uint16_t seg = 0xD; seg <= 0xF; seg++) {
            outportb(WS_CART_BANK_FLASH_PORT, WS_CART_BANK_FLASH_ENABLE);
            outportw(WS_CART_EXTBANK_RAM_PORT, to | seg);
            if (seg != 0xD) _fmemcpy(MK_FP(0x1000, 0), MK_FP(seg << 12, 0), 0x8000);
            _fmemcpy(MK_FP(0x1000, 0x8000), MK_FP(seg << 12, 0x8000), 0x8000);
        }
        outportb(WS_CART_BANK_FLASH_PORT, WS_CART_BANK_FLASH_DISABLE);
        outportw(WS_CART_EXTBANK_RAM_PORT, 0);
        outportw(IO_NILE_SEG_MASK, lin_mask | (0xF << NILE_SEG_MASK_RAM_SHIFT));
        mask_now = lin_mask;
        from = to;
    }
    // (the ROM's banks: below the linear area's first, of 16 KiB)
    rom_max_banks = from >= 0x40 ? ROM_MAX_BANKS : from * 4;
    return mask_now;
}

static void load_rom(void) {
    int16_t result = f_open(&fp, rom_path, FA_READ | FA_OPEN_EXISTING);
    if (result != FR_OK) fail(FS("OPEN"), result);
    uint32_t size = f_size(&fp);
    text_kb(FS("SIZE"), size);

    // FatFs must run with the RAM window on SRAM (it uses the IPC bank):
    // 8 KiB at a time into the internal RAM (6000h, the Game Boy's work
    // RAM later), then into the PSRAM through the RAM window
    uint8_t *buf = gb_wram;
    uint32_t done = 0, total = 0x8000;
    while (done < total) {
        unsigned int br = 0;
        if (done < size) {
            result = f_read(&fp, buf, 0x2000, &br);
            if (result != FR_OK) fail(FS("READ"), result);
        }
        if (br < 0x2000) memset(buf + br, 0xFF, 0x2000 - br);
        if (done == 0) {
            // the header: what cartridge it is
            uint8_t err = gb_cart_header(buf, size);
            if (err == 1) fail(FS("ROM SIZE"), size);
            if (err == 2) fail(FS("CARTRIDGE TYPE"), buf[0x147]);
            if (err == 3) fail(FS("GAME BOY COLOR ONLY"), buf[0x143]);
            if (gb.rom_banks > rom_max_banks) fail(FS("ROM TOO BIG"), size);
            if (gb.ram_banks > 4) fail(FS("RAM OVER 32 KB"), gb.ram_banks);
            total = (uint32_t) gb.rom_banks << 14;
            text_hex(FS("CARTRIDGE"), buf[0x147]);
        }
        outportb(WS_CART_BANK_FLASH_PORT, WS_CART_BANK_FLASH_ENABLE);
        outportw(WS_CART_EXTBANK_RAM_PORT, drc_rom_base + (uint16_t) (done >> 16));
        _fmemcpy(MK_FP(0x1000, (uint16_t) done), buf, 0x2000);
        outportb(WS_CART_BANK_FLASH_PORT, WS_CART_BANK_FLASH_DISABLE);
        outportw(WS_CART_EXTBANK_RAM_PORT, 0);
        done += 0x2000;
    }
    f_close(&fp);

    // check: the last 8 KiB read must be seen through ROM window 0
    outportw(WS_CART_EXTBANK_ROM0_PORT, drc_rom_base + (uint16_t) ((done - 0x2000) >> 16));
    const uint8_t __far *chk = MK_FP(0x2000, (uint16_t) (done - 0x2000));
    for (uint16_t i = 0; i < 0x2000; i++)
        if (chk[i] != buf[i]) fail(FS("PSRAM MAP"), done);
}

/* ---- the keys ---- */

static uint8_t exit_held;
static uint16_t exit_t0;

/* ---- the state kept and brought back ----
 * START + A held half a second keeps the machine as it is, START + B
 * brings it back. What is kept: the whole internal RAM but the vectors
 * (the Game Boy's registers, memory, video memory and what the plugin
 * keeps of them: GB-MEMORY-MAP.md), in PSRAM bank GB_ST_BANK, and the
 * cartridge's RAM (32 KiB) in GB_ST_BANK2 (gb_map.h): outside the linear
 * area since gbcswan's patch 399 (its segment D000h holds the picture's
 * lists), so read and written through the RAM window only. Not the SRAM:
 * that is the cartridge's RAM, which the menu writes to the .sav file.
 * Kept and brought back between two frames, in gb_emulate, where
 * nothing translated is being run; what was translated is then
 * forgotten (it is made again as the game goes on). */
// (and, after the mark, "kept in this session": a state the plugin kept
// itself since it started, not one read from the card - state_load_x)
static void st_mark(uint32_t v) {
    uint32_t w[2] = { v, 0 };
    gbd_ps_put(GB_ST_BANK2, 0x8000, w, 8);
}
static void st_live(void) {
    uint32_t v = 1;
    gbd_ps_put(GB_ST_BANK2, 0x8004, &v, 4);
}
static uint8_t st_live_get(void) {
    uint32_t v;
    gbd_ps_get(GB_ST_BANK2, 0x8004, &v, 4);
    return v == 1;
}
static uint32_t st_mark_get(void) {
    uint32_t v;
    gbd_ps_get(GB_ST_BANK2, 0x8000, &v, 4);
    return v;
}
#define ST_MAGIC 0x54534247ul           // "GBST"
// FatFs's volume while a state is brought back: in the PSRAM bank 73h,
// over the .dyn file's blocks (gb_drc.h DYN_LSEG). It was at E000:9000h
// until patch 382, where the plugin's own code had come down to (9912h:
// it ends that bank; Makefile.ggswan checks its size now)
#define ST_KEEP_OFF 0xF000u
_Static_assert(DYN_LOG_OFF + DYN_LOG_MAX * 4ul <= ST_KEEP_OFF, "the state's FatFs copy is over the .dyn blocks");
_Static_assert(DYN_SEEN2_OFF + 0x2000ul <= ST_KEEP_OFF, "the state's FatFs copy is over the .dyn second map");
static uint8_t st_req;                  // asked for: 1 keep, 2 bring back
static uint8_t st_wait;                 // nothing to the game until the keys are let go
static uint8_t st_held;
static uint16_t st_t0;
static uint8_t start_n, start_tap, start_used;
static uint8_t menu_req;                // START + Y3: the menu, between two frames
static uint8_t pf_save_en, pf_req;      // PROFILER SAVE (VIDEO), START + Y4 with it

// The state as a file on the card, next to the ROM, with .st0 for its
// extension (rom_path, once the ROM has been read): 16 bytes - "GBST",
// the patch, and the build's date and time, since the state is the
// plugin's own memory and another build's is not this one's - then the
// internal RAM from 0040h and the cartridge's RAM as they are kept.
// Written when a state is kept, read when the game starts.
#define ST_BUF ((uint8_t*) GB_ST_BUF)   // 2 KiB of internal RAM nothing uses while the game runs (over DRC_EBUF)
static const char __far st_build[] = __DATE__ __TIME__;    // (__far: the near data is full, Makefile.ggswan)
// (patch 498) An image's own mark, which the tool writes before the
// game's name (aot_name, aot_card; 0: not an image): a state is the
// plugin's memory, and an image's has in it where that image's regions
// and blocks are - the file kept by another image of the same game, made
// with other lists or another size, was taken for this one's (the same
// build of the plugin) and brought back over this one's translation.
static uint16_t st_id;
static void state_head(uint8_t *h) {
    h[0] = 'G'; h[1] = 'B'; h[2] = 'S'; h[3] = 'T';
    h[4] = (uint8_t) GGSWAN_PATCH; h[5] = (uint8_t) (GGSWAN_PATCH >> 8);
    uint8_t x = (uint8_t) st_id, y = (uint8_t) (st_id >> 8);
    for (uint8_t i = 0; st_build[i]; i++) { x += st_build[i]; y += x; }
    h[6] = x; h[7] = y;
    for (uint8_t i = 8; i < 16; i++) h[i] = st_build[i + 3];
}
static uint8_t state_file_write(void) {
    unsigned int bw;
    if (f_open(&fp, rom_path, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return 1;
    uint8_t bad = 0;
    state_head(ST_BUF);
    if (f_write(&fp, ST_BUF, 16, &bw) != FR_OK || bw != 16) bad = 1;
    for (uint8_t part = 0; part < 3 && !bad; part++) {
        uint16_t off = part ? 0 : 0x0040;
        uint8_t bank = part == 2 ? GB_ST_BANK3 : part ? GB_ST_BANK2 : GB_ST_BANK;
        uint32_t left = part == 2 ? 0x7000ul : part ? 0x8000ul : 0xFFC0ul;
        while (left && !bad) {
            uint16_t n = left > 0x800 ? 0x800 : (uint16_t) left;
            gbd_ps_get(bank, off, ST_BUF, n);
            if (f_write(&fp, ST_BUF, n, &bw) != FR_OK || bw != n) bad = 1;
            off += n;
            left -= n;
        }
    }
    if (f_close(&fp) != FR_OK) bad = 1;
    return bad;
}
// (before the game: the internal RAM at 6000h is free, as for the ROM)
// (patch 487: not in an image - aot_card reads the file after the image's
// own state has brought the internal RAM back, the game's work RAM too.
// There ST_BUF, 2 KiB at a time)
static void state_file_read(void) {
    unsigned int br;
    uint8_t *buf = drc_aot ? ST_BUF : gb_wram;
    uint16_t step = drc_aot ? 0x800 : 0x2000;
    uint8_t h[16];
    st_mark(0);                         // (the PSRAM may still hold another game's)
    if (f_open(&fp, rom_path, FA_READ | FA_OPEN_EXISTING) != FR_OK) return;
    state_head(h);
    uint8_t bad = f_read(&fp, buf, 16, &br) != FR_OK || br != 16;
    for (uint8_t i = 0; i < 16 && !bad; i++)
        if (buf[i] != h[i]) bad = 1;
    for (uint8_t part = 0; part < 3 && !bad; part++) {
        uint16_t off = part ? 0 : 0x0040;
        uint8_t bank = part == 2 ? GB_ST_BANK3 : part ? GB_ST_BANK2 : GB_ST_BANK;
        uint32_t left = part == 2 ? 0x7000ul : part ? 0x8000ul : 0xFFC0ul;
        while (left && !bad) {
            uint16_t n = left > step ? step : (uint16_t) left;
            if (f_read(&fp, buf, n, &br) != FR_OK || br != n) bad = 1;
            gbd_ps_put(bank, off, buf, n);
            off += n;
            left -= n;
        }
    }
    f_close(&fp);
    if (!bad) st_mark(ST_MAGIC);
}
// rom_path's extension made .st0
static void state_path(void) {
    uint16_t n = 0, dot = 0;
    while (rom_path[n]) {
        if (rom_path[n] == '.') dot = n;
        else if (rom_path[n] == '/') dot = 0;
        n++;
    }
    if (!dot) dot = n;
    if (dot + 5 > PATH_SIZE) dot = PATH_SIZE - 5;
    rom_path[dot] = '.'; rom_path[dot + 1] = 's'; rom_path[dot + 2] = 't'; rom_path[dot + 3] = '0';
    rom_path[dot + 4] = 0;
}

static void cfg_io_end(void);
static void state_save(void) {
    ia16_disable_irq();
    gbd_reg_home();     // (an image's regions: segment D000h is the plugin's own region's)
    gbd_ps_put(GB_ST_BANK, 0x0040, MK_FP(0x0000, 0x0040), 0xFFC0);
    // the cartridge's RAM and the PSRAM are both reached through the RAM
    // window: 2 KiB at a time through the internal RAM (ST_BUF: as it was,
    // it is in the copy just made)
    for (uint16_t off = 0; off < 0x8000; off += 0x800) {
        outportb(WS_CART_BANK_FLASH_PORT, WS_CART_BANK_FLASH_DISABLE);
        outportw(WS_CART_EXTBANK_RAM_PORT, 0);
        _fmemcpy(ST_BUF, MK_FP(0x1000, off), 0x800);
        gbd_ps_put(GB_ST_BANK2, off, ST_BUF, 0x800);
    }
    // (the Color's work RAM banks not in view: GB_WRAMX_BANK, or the
    // SRAM's 8000h-EFFFh when they are mapped (gbf_hw.c), to GB_ST_BANK3)
    for (uint16_t off = 0; off < 0x7000; off += 0x800) {
        if (gbc_wmap) {
            gbf_plat_ram();
            _fmemcpy(ST_BUF, MK_FP(0x1000, 0x8000 + off), 0x800);
        } else gbd_ps_get(GB_WRAMX_BANK, off, ST_BUF, 0x800);
        gbd_ps_put(GB_ST_BANK3, off, ST_BUF, 0x800);
    }
    gbd_ps_get(GB_ST_BANK, (uint16_t) ST_BUF, ST_BUF, 0x800);
    gbf_plat_ram();
    st_mark(ST_MAGIC);
    st_live();
    ia16_enable_irq();
    gbv_note(FS("SAVE"));
    // the file (a second or so: the WonderSwan's sound off meanwhile)
    uint8_t snd = inportb(WS_SOUND_CH_CTRL_PORT);
    outportb(WS_SOUND_CH_CTRL_PORT, 0);
    if (state_file_write()) gbv_note(FS("FILE"));       // (kept in memory, not on the card)
    dyn_save();
    cfg_io_end();       // (the card's driver moved the cartridge's windows: patch 342)
    outportb(WS_SOUND_CH_CTRL_PORT, snd);
    gbv_resync();
}

static void refresh_set(uint8_t mode);
// aot: the state a .wsc made by tools/gb2wsc.py brings, with the
// translation it was taken with (the banks put back by aot_copy): nothing
// translated is forgotten then, and no .dyn read
static void state_load_x(uint8_t aot);
static void state_load(void) {
    state_load_x(0);
}
static void state_load_x(uint8_t aot) {
    // (a .wsc's state has no mark: its description says it is there)
    if (!aot && st_mark_get() != ST_MAGIC) {
        gbv_note(FS("NONE"));
        return;
    }
    // (this console's linear area, not the simulator's: aot)
    uint16_t lin_hi = drc_lin_hi, lin_mask = drc_lin_mask;
    // (REFRESH and SCREEN are the console's as they are now, not the
    // state's - but an image's, which starts with the ones it was built with)
    uint8_t r_mode = refresh_mode, r_ips = refresh_ips;
    // (an image's state of the player's: the code translated since it was
    // kept - the Game Boy's RAM's - stays, and so does where the next
    // block goes)
    uint8_t keep_pos = !aot && drc_aot;
    uint16_t pos_seg, pos_top;
    // (patch 543: before where the next block goes is taken - with
    // dynamic regions that is the region in view's)
    gbd_reg_home();     // (an image's regions: the plugin's own region in view)
    gbd_code_pos(&pos_seg, &pos_top, 0);
    // (the plugin: a state it kept itself, with nothing thrown away since
    // - the count of flushes in the state is the one now: the blocks
    // translated then are all there still, with those made after. They
    // stay, as an image's: no flush, the list not gone through again -
    // with DYN LOAD: AT START that was the whole list translated at
    // every load, seconds of a still picture)
    uint16_t kv[5];
    gbd_keep(kv, 0);
    uint8_t same = !aot && !drc_aot && st_live_get();
    struct drc_lz_t lz = drc_lz;      // (the regions copied so far: the console's, not the state's)
    // (patch 497: and where each region's blocks end, gb_drc.h - but at
    // an image's start, when the state brings the builder's)
    uint8_t rpos[24];
    memcpy(rpos, AOT_RPOS, 24);
    // (patch 543, the plugin's dynamic regions: which there are, where
    // each one's blocks end and the banks' regions are the console's
    // too - the state may be another run's)
    uint8_t dk[GBD_DREG_KEEP];
    uint8_t dk_on = !aot && !drc_aot;
    if (dk_on) gbd_dreg_keep(dk, 0);
    uint8_t c0_now = drc_reg_c0;    // (the region in view: the console's, not the state's)
    ia16_disable_irq();
    // (FatFs's volume is the card's as it is now, not as it was)
    gbd_lin_put(DYN_LSEG, ST_KEEP_OFF, &fs, sizeof(fs));
    uint16_t dyn_n = gbd_dyn_n;     // (the .dyn's list goes on: it is not the state's)
    // (the stack, GB_STACK_TOP - 800h up to it, is this function's)
    // (the copy brings back the C data too, lin_prev among them: the
    // windows are set again below, gbf_plat_map)
    gbd_ps_open(GB_ST_BANK);
    _fmemcpy(MK_FP(0x0000, 0x0040), MK_FP(0x1000, 0x0040), (GB_STACK_TOP - 0x800) - 0x0040);
    _fmemcpy(MK_FP(0x0000, GB_STACK_TOP), MK_FP(0x1000, GB_STACK_TOP), (uint16_t) (0x10000ul - GB_STACK_TOP));
    gbd_lin_close();
    gbd_lin_open(DYN_LSEG);
    _fmemcpy(&fs, MK_FP(0x1000, ST_KEEP_OFF), sizeof(fs));
    gbd_lin_close();
    gbd_dyn_n = dyn_n;
    // the cartridge's RAM: PSRAM and SRAM are both behind the RAM window,
    // so 2 KiB at a time through ST_BUF, then ST_BUF itself again. Not
    // for a .wsc's: the menu has put the game's save there
    for (uint16_t off = 0; off < 0x8000 && !aot; off += 0x800) {
        gbd_ps_get(GB_ST_BANK2, off, ST_BUF, 0x800);
        outportb(WS_CART_BANK_FLASH_PORT, WS_CART_BANK_FLASH_DISABLE);
        outportw(WS_CART_EXTBANK_RAM_PORT, 0);
        _fmemcpy(MK_FP(0x1000, off), ST_BUF, 0x800);
    }
    for (uint16_t off = 0; off < 0x7000; off += 0x800) {
        gbd_ps_get(GB_ST_BANK3, off, ST_BUF, 0x800);
        if (gbc_wmap) {
            outportb(WS_CART_BANK_FLASH_PORT, WS_CART_BANK_FLASH_DISABLE);
            outportw(WS_CART_EXTBANK_RAM_PORT, 0);
            _fmemcpy(MK_FP(0x1000, 0x8000 + off), ST_BUF, 0x800);
        } else gbd_ps_put(GB_WRAMX_BANK, off, ST_BUF, 0x800);
    }
    gbd_ps_get(GB_ST_BANK, (uint16_t) ST_BUF, ST_BUF, 0x800);
    if (aot) {
        drc_lin_hi = lin_hi;
        drc_lin_mask = lin_mask;
    }
    if (keep_pos) {
        gbd_code_pos(&pos_seg, &pos_top, 1);
        memcpy(AOT_RPOS, rpos, 24);
    }
    drc_lz = lz;
    drc_reg_c0 = c0_now;
    if (dk_on) gbd_dreg_keep(dk, 1);
    if (same && drc_flushes != kv[3]) same = 0;
    if (same) gbd_keep(kv, 1);
    gbf_plat_map();
    *(uint16_t*) GB_DSH_OK = 0;     // (patch 601: the maps are the state's, the DMAs' copies in the SRAM are not - gb_map.h)
    if (!aot && !drc_aot && !same) gbd_flush();     // (an image's translation is never thrown away)
    gb_sound_resync();          // (its record of the sound ports is the saved one: write them all again)
    st_req = 0;
    st_held = 2;
    st_wait = 1;
    start_n = start_tap = 0;
    start_used = 1;
    exit_held = 0;
    ia16_enable_irq();
    gbv_pat_dirty = 1;          // (the sprites' copies compared with their tiles again)
    if (!aot) { refresh_mode = r_mode; refresh_ips = r_ips; }
    refresh_set(refresh_mode);  // (the ports and the line interrupt for it: the state brought back the variables only)
    if (aot) {
        // (the state was taken with a file's path, in the simulator: this
        // .wsc has none - no file is written or read)
        rom_path[0] = 0;
        cfg_dot = 0;
        // (FatFs's own record of the simulator's volume: none here - every
        // file call answers "not enabled", none reaches the card)
        f_mount(0, "", 0);
        // (and START + B shows NONE until a state of the player's is kept:
        // the one in the image has the simulator's cartridge RAM)
        st_mark(0);
    }
    if (!aot && !same) dyn_read(1);    // (the .dyn's blocks translated again: the state's load threw them away)
    gbv_resync();
    if (!aot) gbv_note(FS("LOAD"));
}

void gb_frame_keys(void) {
    uint16_t k0 = ws_keypad_scan(), k = k0;
    if (st_wait) {
        if (k & (WS_KEY_START | WS_KEY_A | WS_KEY_B)) k &= ~(WS_KEY_START | WS_KEY_A | WS_KEY_B);
        else st_wait = 0;
    }
    if ((k & (WS_KEY_START | WS_KEY_Y1)) == (WS_KEY_START | WS_KEY_Y1)) {
        // (patch 596: a second of the console's time, in its lines as the
        // state keys' half second below. It was sixty of the Game Boy's
        // frames: six seconds in a game at 10 frames a second)
        if (!exit_held) {
            exit_held = 1;
            exit_t0 = gbv_now_lines();
        } else if ((uint16_t) (gbv_now_lines() - exit_t0) >= 11920) {
            leave();
        }
        start_used = 1;
        return;
    }
    exit_held = 0;
    // START + Y3 (Y down): the menu (opened between two frames, in
    // gb_emulate). Y3 alone is still SELECT, and Y2 (Y right) too
    static uint8_t menu_held;
    if ((k & (WS_KEY_START | WS_KEY_Y3)) == (WS_KEY_START | WS_KEY_Y3)) {
        if (!menu_held) menu_req = 1;
        menu_held = 1;
        start_used = 1;
        return;
    }
    if (!(k & WS_KEY_Y3)) menu_held = 0;
    else if (menu_held) return;        // (START let go first: not the game's)
    // START + Y4 (Y left): the figures on the screen, on and off; with
    // PROFILER SAVE, the last second's numbers to a file (pf_write)
    static uint8_t stats_held;
    if ((k & (WS_KEY_START | WS_KEY_Y4)) == (WS_KEY_START | WS_KEY_Y4)) {
        if (!stats_held) {
            if (pf_save_en) pf_req = 1;
            else gbv_stats_toggle();
        }
        stats_held = 1;
        start_used = 1;
        return;
    }
    if (!(k & WS_KEY_Y4)) stats_held = 0;
    else if (stats_held) return;       // (START let go first: not the game's)
    // START + A, START + B, held half a second (5,960 WonderSwan lines):
    // the state kept, brought back. Neither key is the game's meanwhile
    if ((k & WS_KEY_START) && (k & (WS_KEY_A | WS_KEY_B))) {
        if (!st_held) {
            st_held = 1;
            st_t0 = gbv_now_lines();
        } else if (st_held == 1 && (uint16_t) (gbv_now_lines() - st_t0) >= 5960) {
            st_req = (k & WS_KEY_A) ? 1 : 2;
            st_held = 2;
            st_wait = 1;
        }
        start_used = 1;
        k &= ~(WS_KEY_START | WS_KEY_A | WS_KEY_B);
    } else {
        st_held = 0;
    }
    // START reaches the game after 8 frames of it alone (pressed with A
    // or B a moment later it would have paused the game first); let go
    // sooner, it is pressed for the game for 6 frames then
    if (k & WS_KEY_START) {
        if (start_n < 8) {
            start_n++;
            k &= ~WS_KEY_START;
        }
    } else {
        if (start_n && start_n < 8 && !start_used) start_tap = 6;
        if (!(k0 & WS_KEY_START)) { start_n = 0; start_used = 0; }
        if (start_tap) {
            start_tap--;
            k |= WS_KEY_START;
        }
    }
    uint8_t g = 0;
    if (k & WS_KEY_X2) g |= GB_KEY_RIGHT;
    if (k & WS_KEY_X4) g |= GB_KEY_LEFT;
    if (k & WS_KEY_X1) g |= GB_KEY_UP;
    if (k & WS_KEY_X3) g |= GB_KEY_DOWN;
    if (k & WS_KEY_A) g |= GB_KEY_A;
    if (k & WS_KEY_B) g |= GB_KEY_B;
    if (k & (WS_KEY_Y3 | WS_KEY_Y2)) g |= GB_KEY_SELECT;
    if (k & WS_KEY_START) g |= GB_KEY_START;
    if (g != gb.keys) {
        gb_set_keys(g);
        gbd_keys();
    }
}

/* ---- the menu (START + Y3 (Y down), as the other plugins: patch 229) ----
 * The game stopped while it is open (between two frames, in gb_emulate:
 * nothing translated running), the sound off, the screen the menu's:
 * screen 1 alone (its map, 4000h, kept at 9000h and put back), the
 * vertical blank interrupt only counting (gbv_menu), the line one off.
 * Closed, the next vertical blank shows the game's list again.
 * X1 (X up) / X3 (X down): the line; A, X2 (X right), X4 (X left): change
 * it; A: into a page; B: back, or closed (also START + Y3 again).
 * Settings: /NILESWAN/PLUG_GB.CFG, or the game's .cfg (OPTIONS), the same
 * 16 bytes as the other plugins'. */
#define SCR1_MAP ((uint16_t*) GB_SCR1)
#define MENU_KEEP ((uint16_t*) GB_MENU_KEEP)    // (18 rows of 32: over DRC_EBUF)
enum { MP_MAIN, MP_VIDEO, MP_AUDIO, MP_STATES, MP_OPTIONS, MP_ABOUT };
enum { MI_PAGE_VIDEO = 1, MI_PAGE_AUDIO, MI_PAGE_STATES, MI_PAGE_OPTIONS, MI_PAGE_ABOUT,
       MI_FRAMESKIP, MI_PROFILER, MI_VOLUME, MI_SOUND, MI_SAVE, MI_LOAD, MI_SCOPE, MI_DEFAULTS,
       MI_REFRESH, MI_PROF_SAVE, MI_BORDER, MI_PALETTE, MI_COLORFIX, MI_SCREEN, MI_DYN };
static const char __far *palette_name(uint8_t n) {
    switch (n) {
    case 1: return FS("GREEN");
    case 2: return FS("POCKET");
    case 3: return FS("LIGHT");
    case 4: return FS("SOFT");
    default: return FS("GREY");
    }
}
static uint8_t cfg_game;

static void menu_put(uint8_t row, uint8_t col, const char __far *t) {
    for (; *t && col < 28; t++, col++) {
        uint8_t k = 0;
        for (uint8_t i = 0; font_chars[i]; i++)
            if (font_chars[i] == *t) { k = i; break; }
        SCR1_MAP[row * 32 + col] = (FONT_TILE + k) | (1 << 9);
    }
}
static void menu_clear(void) {
    for (uint16_t i = 0; i < 18 * 32; i++)
        SCR1_MAP[i] = FONT_TILE | (1 << 9);    // (' ': palette 1's black)
}
static uint8_t menu_items(uint8_t page, uint8_t *it) {
    uint8_t n = 0;
    switch (page) {
    case MP_MAIN:
        it[n++] = MI_PAGE_VIDEO; it[n++] = MI_PAGE_AUDIO; it[n++] = MI_PAGE_STATES;
        it[n++] = MI_PAGE_OPTIONS; it[n++] = MI_PAGE_ABOUT;
        break;
    case MP_VIDEO:
        it[n++] = MI_FRAMESKIP; it[n++] = MI_REFRESH; it[n++] = MI_SCREEN; it[n++] = MI_PROFILER; it[n++] = MI_PROF_SAVE;
        // (a Color game's own colors: COLOR FIX in place of the shades)
        it[n++] = gb_cgb ? MI_COLORFIX : MI_PALETTE; it[n++] = MI_BORDER;
        break;
    case MP_AUDIO: it[n++] = MI_VOLUME; it[n++] = MI_SOUND; break;
    case MP_STATES: it[n++] = MI_SAVE; it[n++] = MI_LOAD; break;
    case MP_OPTIONS: it[n++] = MI_DYN; it[n++] = MI_SCOPE; it[n++] = MI_DEFAULTS; break;
    }
    return n;
}
static const char __far *menu_label(uint8_t item) {
    switch (item) {
    case MI_PAGE_VIDEO: return FS("VIDEO");
    case MI_PAGE_AUDIO: return FS("AUDIO");
    case MI_PAGE_STATES: return FS("STATES");
    case MI_PAGE_OPTIONS: return FS("OPTIONS");
    case MI_PAGE_ABOUT: return FS("ABOUT");
    case MI_FRAMESKIP: return FS("FRAMESKIP");
    case MI_REFRESH: return FS("REFRESH");
    case MI_SCREEN: return FS("SCREEN");
    case MI_DYN: return FS("DYN LOAD");
    case MI_PROFILER: return FS("PROFILER");
    case MI_PROF_SAVE: return FS("PROFILER SAVE");
    case MI_BORDER: return FS("BORDER");
    case MI_PALETTE: return FS("PALETTE");
    case MI_COLORFIX: return FS("COLOR FIX");
    case MI_VOLUME: return FS("VOLUME");
    case MI_SOUND: return FS("SOUND");
    case MI_SAVE: return FS("SAVE");
    case MI_LOAD: return FS("LOAD");
    case MI_SCOPE: return FS("SETTINGS FOR");
    case MI_DEFAULTS: return FS("RESET TO DEFAULTS");
    }
    return FS("");
}
// the profiler: 0 off, 1 on (all of it), 2 the FPS only
static uint8_t prof_level(void) {
    return !gbv_stats_shown() ? 0 : gbv_fps_only ? 2 : 1;
}
static void prof_level_set(uint8_t l) {
    if (gbv_stats_shown()) gbv_stats_toggle();
    gbv_fps_only = l == 2;
    if (l) gbv_stats_toggle();
}

/* the VIDEO page's REFRESH (refresh.h): the screen's lines, the frames'
   time from now (gb_video.c counts it in lines) */
static void refresh_set(uint8_t mode) {
    refresh_apply(mode);
    gbv_refresh();
    gbv_resync();
}

/* OPTIONS > DYN LOAD (patch 462): IN PLAY, the .dyn's blocks translated a
   few at the start and the rest while the frames wait (patch 457), or AT
   START, all of them before the first frame as it was - for a game with no
   time to spare, which with IN PLAY translates each block as it meets it:
   slow for as long as that lasts (Toki Tori), where a wait at the start
   and its speed after may be liked better. The game's own settings keep it */
static uint8_t dyn_full;
/* the settings, as the other plugins' (src/ggswan/ws/main.c: struct cfg) */
#define CFG_VERSION 1
struct cfg {
    uint8_t magic[2], version;
    uint8_t frameskip, volume, mute, stretch, profiler, sprites;
    uint8_t pad[7];
};
static char cfg_plugin_path[] = "/NILESWAN/PLUG_GBC.CFG";
static struct cfg cfg_saved;
static uint8_t cfg_game_saved;
static void cfg_get(struct cfg *c) {
    memset(c, 0, sizeof(*c));
    c->magic[0] = 'G'; c->magic[1] = 'C'; c->version = CFG_VERSION;
    c->frameskip = gbv_fs_mode;
    c->stretch = dyn_full;          // (0, as in older files: the .dyn's blocks in play; no picture is stretched here)
    c->volume = gb_snd_vol;
    c->mute = gb_snd_mute;
    c->profiler = prof_level();
    c->pad[0] = gbv_border_black;
    c->pad[2] = gbv_lcd_raw;        // (0, as in older files: COLOR FIX on)
    c->pad[1] = gbv_palette;        // (0, as in older files: GREY)   // (0, as in older files: the bezel when there is one)
    c->pad[3] = refresh_ips;        // (0, as in older files: the console's own screen; gbswan's is pad[2])
    c->pad[4] = refresh_mode;
    c->pad[5] = pf_save_en;
    c->pad[6] = 1;   // (pad[4] chosen since patch 352: ws/refresh.h)
}
static void cfg_set(const struct cfg *c) {
    gbv_fs_mode = c->frameskip;
    dyn_full = c->stretch ? 1 : 0;
    gb_snd_vol = c->volume;
    gb_snd_mute = c->mute;
    if (prof_level() != c->profiler) prof_level_set(c->profiler);
    refresh_ips = c->pad[3] ? 1 : 0;
    refresh_set(c->pad[6] ? c->pad[4] : REFRESH_75);
    pf_save_en = c->pad[5] ? 1 : 0;
    gbv_border_black = c->pad[0] ? 1 : 0;
    gbv_palette_set(c->pad[1]);
    gbv_lcd_raw_set(c->pad[2]);
}
static void cfg_defaults(void) {
    struct cfg c;
    memset(&c, 0, sizeof(c));
    c.volume = 8;
    c.pad[4] = REFRESH_75;
    c.pad[6] = 1;
    cfg_set(&c);
}
static uint8_t cfg_valid(const struct cfg *c) {
    return c->magic[0] == 'G' && c->magic[1] == 'C' && c->version == CFG_VERSION
        && c->frameskip <= 5 && c->volume <= 8 && c->mute <= 1 && c->profiler <= 2
        && c->pad[4] < REFRESH_MODES && c->pad[5] <= 1 && c->pad[6] <= 1 && c->pad[0] <= 1 && c->pad[1] < GBV_PALETTES && c->pad[2] <= 1 && c->pad[3] <= 1;
}
// rom_path is the state's (.st0, state_path): its extension made "cfg"
// and back again
static void cfg_ext(uint8_t on) {
    if (!cfg_dot) {
        for (uint16_t n = 0; rom_path[n]; n++)
            if (rom_path[n] == '.') cfg_dot = n;
    }
    if (!cfg_dot) return;
    rom_path[cfg_dot + 1] = on ? 'c' : 's';
    rom_path[cfg_dot + 2] = on ? 'f' : 't';
    rom_path[cfg_dot + 3] = on ? 'g' : '0';
}
// the card's driver moves the cartridge's windows: all of them back after,
// from the Game Boy's banks (as a state brought back does: state_load),
// not from the ports read before - the console does not read the
// flash/PSRAM port back (ggswan's settings broke on it, patch 238; here
// it is 0 anyway: patch 239 for the same way everywhere)
static void cfg_io_begin(void) {
}
static void cfg_io_end(void) {
    outportb(WS_CART_BANK_FLASH_PORT, WS_CART_BANK_FLASH_DISABLE);
    gbf_plat_map();     // (ROM0, ROM1 and the cartridge's RAM: the banks as they are)
}

static uint8_t cfg_read_file(const char *path, struct cfg *c) {
    unsigned int br;
    if (f_open(&fp, path, FA_READ | FA_OPEN_EXISTING) != FR_OK) return 0;
    uint8_t ok = f_read(&fp, c, sizeof(*c), &br) == FR_OK && br == sizeof(*c);
    f_close(&fp);
    return ok && cfg_valid(c);
}
static uint8_t cfg_write_file(const char *path, const struct cfg *c) {
    unsigned int bw;
    if (drc_aot) return 0;      // (an image has the card for its states and profiles only: aot_card)
    if (f_open(&fp, path, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return 0;
    uint8_t ok = f_write(&fp, c, sizeof(*c), &bw) == FR_OK && bw == sizeof(*c);
    if (f_close(&fp) != FR_OK) ok = 0;
    return ok;
}
// .dyn (patch 382; gb_drc.c): rom_path is the state's (.st0): its
// extension made "dyn" and back again. 4 bytes "GDY1", then 4 a block: its
// address and key (the bank + 1), in the order they were first translated.
// gbcswan: "GDYM" for a game that had the work RAM's banks mapped (patch
// 402): mapped from the start, before the blocks are translated - mapping
// them later throws all the translated code away
static void dyn_ext(uint8_t on) {
    cfg_ext(0);         // (cfg_dot found)
    if (!cfg_dot) return;
    rom_path[cfg_dot + 1] = on ? 'd' : 's';
    rom_path[cfg_dot + 2] = on ? 'y' : 't';
    rom_path[cfg_dot + 3] = on ? 'n' : '0';
}
static const uint8_t dyn_magic[4] = { 'G', 'D', 'Y', '1' };
// What the game was found to do, kept in the list as an entry FFFFh,
// FB00h + flags (tools/gb2wsc.py's hints: the same bits) and set at the
// next start before a block is translated: 2 the cartridge's RAM through
// pointers (drc_cartp), 8 the Color's double speed (the blocks counted for
// it from the start: gb_drc.c, gbd_speed_fix), 20h the cartridge's RAM not
// taken for sure (drc_cart_unsure). Each was a flush in the game's first
// frames - Wario Land 3: at frames 9 and 16 - and with DYN LOAD: AT START
// the whole list translated again at each: three times in all.
#define DYN_F_KNOWN 0x2A
static uint8_t dyn_flags;
static uint8_t dyn_flags_now(void) {
    return (drc_cartp ? 2 : 0) | (gb_dbl ? 8 : 0) | (drc_cart_unsure ? 0x20 : 0);
}
// at the start: the file's blocks marked seen and translated again
static void dyn_load(void) {
    dyn_read(0);
}
// one .dyn's blocks (go: the room is not used up yet); b, 128 bytes, the
// buffer (the path may be in it: f_open is done with it first)
static uint8_t dyn_read_one(const char *path, uint8_t again, uint8_t go, uint8_t *b) {
    unsigned int br;
    if (f_open(&fp, path, FA_READ | FA_OPEN_EXISTING) != FR_OK) return go;
    if (f_read(&fp, b, 4, &br) == FR_OK && br == 4 && !memcmp(b, dyn_magic, 3)
        && (b[3] == dyn_magic[3] || (b[3] == 'M' && gb_cgb) || b[3] == 'A')) {
        if (b[3] == 'A') {
            // (a whole game's blocks for an image: GB-AOT.md, tools/gb2wsc.py.
            // Nothing taken for sure of the cartridge's RAM: no flush will
            // set a block right in the image)
            drc_aot = 2;
            drc_cart_unsure = 1;
        }
        while (f_read(&fp, b, 128, &br) == FR_OK && br >= 4) {
            // (the card's driver moves the windows: the translator reads
            // the game's code through them)
            cfg_io_end();
            if (!drc_aot) {
                // (what a session found out of the game, dyn_save: FFFFh,
                // FB00h + flags)
                for (uint16_t i = 0; i + 4 <= br; i += 4)
                    if (b[i] == 0xFF && b[i + 1] == 0xFF && b[i + 3] == 0xFB) dyn_flags |= b[i + 2];
                // (the plugin: the blocks marked seen and put in the list
                // of those waiting - gb_drc.c, gbd_dynq_start)
                gbd_dynq_add(b, br / 4);
                continue;
            }
            // (the builder of an image: every block now, in the list's order)
            for (uint16_t i = 0; i + 4 <= br; i += 4) {
                uint16_t pc = b[i] | (b[i + 1] << 8), key = b[i + 2] | (b[i + 3] << 8);
                if (!again) gbd_dyn_seed(pc, key);
                if (go) go = gbd_dyn_pre(pc, key);
            }
        }
    }
    f_close(&fp);
    return go;
}
// the .dyn files that come with SwanShellDX (made by tools/gbdyn without
// playing): /NILESWAN/DYN/ and the game's name, read after the one beside
// the game (which gets only the blocks neither has: dyn_save). Patch 443
static const char __far dyn_dir[] = "/NILESWAN/DYN/";
// its path in b (128 bytes), from rom_path (the extension "dyn"): 0 if
// the name is too long for it
static uint8_t dyn_dist_path(uint8_t *b) {
    uint16_t s = 0, n;
    for (n = 0; rom_path[n]; n++)
        if (rom_path[n] == '/') s = n + 1;
    if (sizeof(dyn_dir) - 1 + (n - s) >= 128) return 0;
    _fmemcpy(b, dyn_dir, sizeof(dyn_dir) - 1);
    memcpy(b + sizeof(dyn_dir) - 1, rom_path + s, n - s + 1);
    return 1;
}
// a .dyn that says the work RAM's banks were mapped ("GDYM")
static uint8_t dyn_is_m(const char *path, uint8_t *b) {
    unsigned int br;
    if (f_open(&fp, path, FA_READ | FA_OPEN_EXISTING) != FR_OK) return 0;
    uint8_t m = f_read(&fp, b, 4, &br) == FR_OK && br == 4 && !memcmp(b, dyn_magic, 3) && b[3] == 'M';
    f_close(&fp);
    return m;
}
// again: after a state's load, the blocks translated anew only (the list
// of those new since the start and the banks' mark as they are)
static void dyn_read(uint8_t again) {
    uint8_t b[128];
    if (!again) gbd_dyn_clear();
    // (the ROM's banks as they are at the start, now: their first mapping
    // would have everything translated forgotten at the first frame)
    gbf_plat_map();
    if (!again) drc_key0_break = 0;
    if (again) {
        // (the list is in memory: gone through again, no file read)
        gbd_dynq_start(dyn_full);
        return;
    }
    dyn_ext(1);
    if (cfg_dot) {
        // (mapped if either says so, before a block is translated: mapping
        // them later would leave blocks that reach D000h-DFFFh at the
        // rule's place)
        if (!again && gb_cgb && !gbc_wmap
            && (dyn_is_m(rom_path, b) || (dyn_dist_path(b) && dyn_is_m((const char*) b, b))))
        {
            cfg_io_end();       // (the card's driver moved the windows)
            gbc_wmap_go();
        }
        if (!again) dyn_flags = 0;
        uint8_t go = dyn_read_one(rom_path, again, 1, b);
        if (dyn_dist_path(b)) dyn_read_one((const char*) b, again, go, b);
        if (!again && !drc_aot) {
            if (dyn_flags & 2) drc_cartp = 1;
            if (dyn_flags & 0x20) drc_cart_unsure = 1;
            if ((dyn_flags & 8) && gb_cgb) gbd_speed_fix();
        }
    }
    dyn_ext(0);
    cfg_io_end();
    gbd_dynq_start(dyn_full);
}
// the blocks translated since, added at the file's end (a file that is not
// one of these: written anew)
static void dyn_save(void) {
    unsigned int bw;
    uint8_t b[256];
    uint8_t fl = dyn_flags_now() & ~dyn_flags & DYN_F_KNOWN;
    if (drc_aot) return;        // (an image keeps no list)
    if (!gbd_dyn_n && !gbc_wmap && !fl) return;     // (mapped: the mark, even with no new block)
    dyn_ext(1);
    if (!cfg_dot || f_open(&fp, rom_path, FA_READ | FA_WRITE | FA_OPEN_ALWAYS) != FR_OK) {
        dyn_ext(0);
        cfg_io_end();
        return;
    }
    uint8_t bad = 0;
    uint8_t magic[4];
    memcpy(magic, dyn_magic, 4);
    if (gbc_wmap) magic[3] = 'M';
    if (f_read(&fp, b, 4, &bw) != FR_OK || bw != 4 || memcmp(b, dyn_magic, 3)
        || (b[3] != dyn_magic[3] && b[3] != 'M')) {
        if (f_lseek(&fp, 0) != FR_OK || f_truncate(&fp) != FR_OK
            || f_write(&fp, magic, 4, &bw) != FR_OK || bw != 4) bad = 1;
    } else {
        // (mapped now, not before: the mark set)
        if (b[3] != magic[3] && magic[3] == 'M'
            && (f_lseek(&fp, 0) != FR_OK || f_write(&fp, magic, 4, &bw) != FR_OK || bw != 4)) bad = 1;
        if (!bad && f_lseek(&fp, f_size(&fp)) != FR_OK) bad = 1;
    }
    for (uint16_t i = 0; i < gbd_dyn_n && !bad; ) {
        uint16_t k = gbd_dyn_n - i > sizeof(b) / 4 ? sizeof(b) / 4 : gbd_dyn_n - i;
        gbd_lin_open(DYN_LSEG);
        _fmemcpy(b, MK_FP(0x1000, DYN_LOG_OFF + i * 4), k * 4);
        gbd_lin_close();
        if (f_write(&fp, b, k * 4, &bw) != FR_OK || bw != k * 4) bad = 1;
        i += k;
    }
    if (fl && !bad) {
        b[0] = 0xFF; b[1] = 0xFF; b[2] = fl; b[3] = 0xFB;
        if (f_write(&fp, b, 4, &bw) != FR_OK || bw != 4) bad = 1;
        else dyn_flags |= fl;
    }
    if (f_close(&fp) != FR_OK) bad = 1;
    if (!bad) gbd_dyn_n = 0;
    dyn_ext(0);
    cfg_io_end();
}
// at the start (gb_emulate, the picture set up): the game's, the plugin's
static void cfg_load(void) {
    struct cfg c;
    cfg_get(&cfg_saved);
    cfg_io_begin();
    cfg_ext(1);
    uint8_t found = cfg_read_file(rom_path, &c);
    cfg_ext(0);
    if (found) cfg_game = 1;
    else found = cfg_read_file(cfg_plugin_path, &c);
    cfg_io_end();
    cfg_game_saved = cfg_game;
    if (found) {
        cfg_set(&c);
    } else {
        refresh_set(REFRESH_75);    // (the default refresh since patch 352: ws/refresh.h)
    }
    cfg_get(&cfg_saved);
}
static void cfg_store(void) {
    struct cfg c;
    cfg_get(&c);
    if (!memcmp(&c, &cfg_saved, sizeof(c)) && cfg_game == cfg_game_saved) return;
    cfg_io_begin();
    uint8_t ok;
    if (cfg_game) {
        cfg_ext(1);
        ok = cfg_write_file(rom_path, &c);
        cfg_ext(0);
    } else {
        ok = cfg_write_file(cfg_plugin_path, &c);
        if (cfg_game_saved) {
            cfg_ext(1);
            f_unlink(rom_path);     // (the game's settings no more)
            cfg_ext(0);
        }
    }
    cfg_io_end();
    if (ok) {
        cfg_saved = c;
        cfg_game_saved = cfg_game;
    }
}

static void menu_draw(uint8_t page, uint8_t sel) {
    uint8_t it[8];
    menu_clear();
    menu_put(1, 2, page == MP_VIDEO ? FS("VIDEO") : page == MP_AUDIO ? FS("AUDIO") : page == MP_STATES ? FS("STATES")
        : page == MP_OPTIONS ? FS("OPTIONS") : page == MP_ABOUT ? FS("ABOUT") : FS("MENU"));
    if (page == MP_ABOUT) {
        menu_put(4, 2, FS("GBCSWAN - GAME BOY COLOR"));
        char pb[10] = "PATCH ";
        uint16_t v = GGSWAN_PATCH;
        uint8_t k = 6;
        if (v >= 100) pb[k++] = '0' + v / 100;
        if (v >= 10) pb[k++] = '0' + (v / 10) % 10;
        pb[k++] = '0' + v % 10;
        pb[k] = 0;
        menu_put(6, 2, pb);
        menu_put(8, 2, FS("CREATED BY CLAUDE"));
        menu_put(10, 2, FS("WITH GIO-74"));
        menu_put(14, 2, FS("A: QUIT TO THE MENU"));
        menu_put(16, 2, FS("B: BACK"));
        return;
    }
    uint8_t n = menu_items(page, it);
    for (uint8_t i = 0; i < n; i++) {
        // (seven items, VIDEO since SCREEN was added: the last one was drawn
        // on the row of the keys' line and written over by it - a row up,
        // the keys' line a row down)
        uint8_t row = (n > 6 ? 3 : 4) + i * 2;
        if (i == sel) menu_put(row, 1, FS(">"));
        menu_put(row, 3, menu_label(it[i]));
        switch (it[i]) {
        case MI_FRAMESKIP: {
            static const char __far names[] = "OFF\0AUTO\0001\0002\0003\0005";
            const char __far *v = names;
            for (uint8_t k = gbv_fs_mode; k; k--)
                while (*v++) {}
            menu_put(row, 22, v);
            break;
        }
        case MI_PROFILER: {
            uint8_t l = prof_level();
            menu_put(row, 22, l == 0 ? FS("OFF") : l == 2 ? FS("FPS") : FS("ON"));
            break;
        }
        case MI_VOLUME: {
            char t[4] = { (char) ('0' + gb_snd_vol), '/', '8', 0 };
            menu_put(row, 22, t);
            break;
        }
        case MI_SOUND: menu_put(row, 22, gb_snd_mute ? FS("OFF") : FS("ON")); break;
        case MI_PROF_SAVE: menu_put(row, 22, pf_save_en ? FS("ON") : FS("OFF")); break;
        case MI_REFRESH: menu_put(row, 22, refresh_name()); break;
        case MI_SCREEN: menu_put(row, 22, refresh_ips ? FS("IPS") : FS("STOCK")); break;
        case MI_DYN: menu_put(row, 19, dyn_full ? FS("AT START") : FS("IN PLAY")); break;
        case MI_PALETTE: menu_put(row, 22, palette_name(gbv_palette)); break;
        case MI_COLORFIX: menu_put(row, 22, gbv_lcd_raw ? FS("OFF") : FS("ON")); break;
        case MI_BORDER: menu_put(row, 22, !gbv_bezel_n ? FS("NONE") : gbv_border_black ? FS("BLACK") : FS("BEZEL")); break;
        // (on the same row: on the next one it touched the item below)
        case MI_SCOPE: menu_put(row, 17, cfg_game ? FS("THIS GAME") : FS("ALL GAMES")); break;
        }
    }
    menu_put(n > 6 ? 17 : 16, 2, page == MP_MAIN ? FS("A: OPEN  B: CLOSE") : FS("A: CHANGE  B: BACK"));
}

// (patch 495) The mark beside the item chosen (menu_draw's row and
// column): when the choice moves, the mark is taken from one row and put
// on the other. The whole page was cleared and written again at every
// key, and it showed (Gio).
static void menu_mark(uint8_t n, uint8_t sel, const char __far *c) {
    menu_put((n > 6 ? 3 : 4) + sel * 2, 1, c);
}

static void menu_change(uint8_t item, uint8_t back) {
    switch (item) {
    case MI_FRAMESKIP:
        gbv_fs_mode = back ? (gbv_fs_mode ? gbv_fs_mode - 1 : 5) : (gbv_fs_mode < 5 ? gbv_fs_mode + 1 : 0);
        break;
    case MI_PROFILER: {
        uint8_t l = prof_level();
        l = back ? (l == 0 ? 1 : l == 2 ? 0 : 2) : (l == 0 ? 2 : l == 2 ? 1 : 0);
        prof_level_set(l);
        break;
    }
    case MI_VOLUME:
        if (back) { if (gb_snd_vol) gb_snd_vol--; }
        else if (gb_snd_vol < 8) gb_snd_vol++;
        break;
    case MI_SOUND: gb_snd_mute ^= 1; break;
    case MI_DYN: dyn_full ^= 1; break;     // (the next start's: dyn_read)
    case MI_SCREEN:
        // (an IPS kit on a SwanCrystal: 60 and 50 Hz with the frame in two runs, refresh.h)
        refresh_ips = !refresh_ips;
        refresh_set(refresh_mode);
        break;
    case MI_REFRESH:
        refresh_set(back ? (refresh_mode ? refresh_mode - 1 : REFRESH_MODES - 1)
                         : (refresh_mode + 1 < REFRESH_MODES ? refresh_mode + 1 : 0));
        break;
    case MI_SCOPE: cfg_game ^= 1; break;
    case MI_DEFAULTS: cfg_defaults(); break;
    case MI_PROF_SAVE: pf_save_en ^= 1; break;
    case MI_PALETTE: gbv_palette_set((gbv_palette + 1) % GBV_PALETTES); break;
    case MI_COLORFIX: gbv_lcd_raw_set(!gbv_lcd_raw); break;
    case MI_BORDER: if (gbv_bezel_n) gbv_border_black ^= 1; break;   // (drawn when the menu closes)
    }
}

static void menu_wait_frame(void) {
    uint16_t v = gbv_vblanks;
    while (gbv_vblanks == v) ia16_halt();
}

static void menu_run(void) {
    // the picture as the game had it: screen 1's map, the line interrupt
    for (uint16_t i = 0; i < 18 * 32; i++) MENU_KEEP[i] = SCR1_MAP[i];
    uint8_t ints = inportb(WS_INT_ENABLE_PORT);
    // (the backdrop is set once, gbv_reset: not in the lists the vertical
    // blank shows again. Left on the menu's black, the Game Boy's white -
    // its color 0, shown through - was black: Gio's test of patch 229)
    uint8_t backdrop = inportb(0x01);
    ia16_disable_irq();
    gbv_menu = 1;
    outportb(WS_INT_ENABLE_PORT, ints & ~WS_INT_ENABLE_LINE_MATCH);
    // (patch 567) Screen 1 is its own map while the menu is up: with a
    // window that starts further right and is not a strip, the frame's
    // list leaves the window's map there (gb_video.c, emit: what 2), and
    // the menu, written to screen 1's map, was not seen - the window's
    // map filled the screen. The first list entry sets the port again
    // when the game goes on.
    outportb(WS_SCR_BASE_PORT, (inportb(WS_SCR_BASE_PORT) & 0xF0) | GB_BASE_SCR1);
    ia16_enable_irq();
    if (refresh_split) gbv_refresh();   // (one run while the menu is up: no line interrupt makes two)
    outportb(WS_SOUND_CH_CTRL_PORT, 0);
    uint8_t page = MP_MAIN, sel = 0, main_sel = 0, it[8];
    menu_draw(page, sel);
    outportb(0x10, 0);
    outportb(0x11, 0);
    outportb(0x01, (1 << 4) | 0);               // (the backdrop: palette 1's black)
    outportb(WS_DISPLAY_CTRL_PORT, WS_DISPLAY_CTRL_SCR1_ENABLE);
    uint16_t held = ws_keypad_scan();           // (START + Y3 still held: not presses)
    for (;;) {
        menu_wait_frame();
        uint16_t k = ws_keypad_scan(), p = k & ~held;
        held = k;
        if ((k & (WS_KEY_START | WS_KEY_Y3)) == (WS_KEY_START | WS_KEY_Y3) && (p & (WS_KEY_START | WS_KEY_Y3)))
            break;
        uint8_t n = menu_items(page, it);
        if (p & WS_KEY_B) {
            if (page == MP_MAIN) break;
            page = MP_MAIN;
            sel = main_sel;
        } else if ((p & (WS_KEY_X1 | WS_KEY_X3)) && n) {
            // (patch 495: the mark alone, menu_mark)
            menu_mark(n, sel, FS(" "));
            if (p & WS_KEY_X1) sel = sel ? sel - 1 : n - 1;   // (round: up from the first, the last)
            else sel = sel + 1 < n ? sel + 1 : 0;
            menu_mark(n, sel, FS(">"));
            continue;
        } else if (p & (WS_KEY_A | WS_KEY_X2 | WS_KEY_X4)) {
            if (page == MP_ABOUT && (p & WS_KEY_A)) leave();   // (as START + Y1: a game too slow for it)
            if (page == MP_ABOUT || !n) continue;
            uint8_t item = it[sel];
            if (item >= MI_PAGE_VIDEO && item <= MI_PAGE_ABOUT) {
                if (!(p & WS_KEY_A)) continue;
                main_sel = sel;
                page = item == MI_PAGE_VIDEO ? MP_VIDEO : item == MI_PAGE_AUDIO ? MP_AUDIO
                    : item == MI_PAGE_STATES ? MP_STATES : item == MI_PAGE_OPTIONS ? MP_OPTIONS : MP_ABOUT;
                sel = 0;
            } else if (item == MI_SAVE || item == MI_LOAD) {
    // (the menu turned the WonderSwan's channels off, and the sound writes a
    // port only when its value changes: silent until the game's channels
    // changed - a new scene. Every port written again at the next frame)
    gb_sound_resync();
                if (!(p & WS_KEY_A)) continue;
                st_req = item == MI_SAVE ? 1 : 2;   // (gb_emulate, the menu closed)
                break;
            } else {
                if (item == MI_DEFAULTS && !(p & WS_KEY_A)) continue;
                menu_change(item, (p & WS_KEY_X4) != 0);
            }
        } else {
            continue;
        }
        menu_draw(page, sel);
    }
    // closed: the keys let go first (none of them reaches the game)
    while (ws_keypad_scan()) menu_wait_frame();
    cfg_store();
    // screen 1 as it was, but its left columns blank: the figures there
    // (or a note) are written again within a second, and the profiler
    // may have been switched in the menu
    for (uint16_t i = 0; i < 18 * 32; i++) SCR1_MAP[i] = MENU_KEEP[i];
    for (uint8_t r = 0; r < 18; r++)
        for (uint8_t c = 0; c < 4; c++)
            SCR1_MAP[r * 32 + c] = GB_SOLID_TILE | (1 << 9);
    gbv_sides();        // (the border as the menu's BORDER says: the bezel or black)
    ia16_disable_irq();
    outportb(0x01, backdrop);
    ws_int_ack(WS_INT_ACK_LINE_MATCH);
    outportb(WS_INT_ENABLE_PORT, ints);
    gbv_menu = 0;
    ia16_enable_irq();
    gbv_resync();
    // (the menu turned the WonderSwan's channels off, and the sound writes a
    // port only when its value changes: silent until the game's channels
    // changed - a new scene. Every port written again at the next frame)
    gb_sound_resync();
    start_n = start_tap = 0;
    start_used = 1;
    exit_held = 0;
}

/* ---- start ---- */

// (on the stack below 2000h: gb_asm.s)
/* PROFILER SAVE (as ws/main.c's pf_write): the game's path, its extension
   .pf0-.pf9 (the first not on the card; .pf9 again when all are), "patch
   N", the path, then "name value" a line (gb_video.c gbv_pf). The note at
   the left border (gbv_note): PFn, or PFE when not written */
static void pf_write(void) {
    static const char __far names[] =
        "second fps skip_max samples RUN DSP TRN VID IDL blocks flushes refresh_hz frameskip regions ";
    cfg_ext(1);                         // (the dot found; the extension set below)
    if (!cfg_dot) return;
    uint8_t snd = inportb(WS_SOUND_CH_CTRL_PORT);
    outportb(WS_SOUND_CH_CTRL_PORT, 0);
    rom_path[cfg_dot + 1] = 'p'; rom_path[cfg_dot + 2] = 'f';
    uint8_t k;
    for (k = 0; k < 9; k++) {
        FILINFO fi;
        rom_path[cfg_dot + 3] = (char) ('0' + k);
        if (f_stat(rom_path, &fi) != FR_OK) break;
    }
    rom_path[cfg_dot + 3] = (char) ('0' + k);
    uint8_t ok = f_open(&fp, rom_path, FA_WRITE | FA_CREATE_ALWAYS) == FR_OK;
    cfg_ext(0);
    if (ok) {
        char line[PATH_SIZE + 4];
        unsigned int bw;
        const char __far *nm = names;
        for (int8_t i = -2; i < GBV_PF_N; i++) {
            uint16_t len = 0;
            uint16_t v = i == -2 ? GGSWAN_PATCH : gbv_pf[i < 0 ? 0 : i];
            if (i == -1) {
                while (rom_path[len] && len < PATH_SIZE) { line[len] = rom_path[len]; len++; }
            } else {
                const char __far *t = i == -2 ? FS("patch ") : nm;
                while (*t && *t != ' ') line[len++] = *t++;
                if (i >= 0) nm = t + 1;
                line[len++] = ' ';
                char d[6];
                uint8_t c = 0;
                do { d[c++] = (char) ('0' + v % 10); v /= 10; } while (v);
                while (c) line[len++] = d[--c];
            }
            line[len++] = '\r';
            line[len++] = '\n';
            if (f_write(&fp, line, len, &bw) != FR_OK || bw != len) ok = 0;
        }
        if (f_close(&fp) != FR_OK) ok = 0;
    }
    cfg_io_end();
    outportb(WS_SOUND_CH_CTRL_PORT, snd);
    gbv_resync();
    char note[5] = { 'P', 'F', ok ? (char) ('0' + k) : 'E', 0, 0 };
    gbv_note(note);
}

/* ---- the border's bezel (patch 391): /NILESWAN/GBBEZEL.BIN, made from a
   picture by tools/gb_bezel.py. "GBZ1", the tiles n (1-103), the palettes
   p (0-6), two bytes 0, 6 palettes of 4 colors (12-bit, little endian),
   144 entries (18 rows: the left border's 4, then the right one's; the
   tile 0-102 in bits 0-6, the palette 0-5 in bits 9-11, the flips in bits
   14-15 as the WS's), then the n tiles, 16 bytes each (2 bits a pixel, the
   Game Boy's form). Tiles to WS tiles 976-1022, then 584-639; palettes to
   WS palettes 2, 3, 8, 9, 10, 11 (gb_video.c: the free ones whose color 0
   is drawn). No file, or a wrong one: the border stays black. */
static const char bezel_path[] = "/NILESWAN/GBBEZEL.BIN";
static const uint8_t __far bezel_pals[6] = { 2, 3, 8, 9, 10, 11 };
static void bezel_load(void) {
    return;     // (gbcswan: no bezel, Gio's choice; GBV_BEZEL_MAP is not kept)
    struct { char magic[4]; uint8_t n, pals, z0, z1; uint16_t col[24]; } h;
    unsigned int br;
    uint8_t ok = 0;
    gbv_bezel_n = 0;
    if (f_open(&fp, bezel_path, FA_READ | FA_OPEN_EXISTING) == FR_OK) {
        ok = f_read(&fp, &h, sizeof(h), &br) == FR_OK && br == sizeof(h) && !memcmp(h.magic, "GBZ1", 4)
            && h.n && h.n <= GBV_BEZEL_TILES && h.pals <= 6
            && f_read(&fp, GBV_BEZEL_MAP, 18 * 8 * 2, &br) == FR_OK && br == 18 * 8 * 2;
        for (uint8_t i = 0; ok && i < h.n; i++) {
            uint16_t t = i < 47 ? 976 + i : 584 + (i - 47);
            ok = f_read(&fp, (uint8_t*) 0x2000 + t * 16, 16, &br) == FR_OK && br == 16;
        }
        f_close(&fp);
    }
    cfg_io_end();       // (the cartridge's windows back)
    for (uint8_t k = 0; ok && k < 18 * 8; k++) {
        uint16_t e = GBV_BEZEL_MAP[k];
        uint8_t i = e & 127, p = (e >> 9) & 7;
        if (i >= h.n || p >= 6) { ok = 0; break; }
        uint16_t t = i < 47 ? 976 + i : 584 + (i - 47);
        GBV_BEZEL_MAP[k] = 0x2000 | (t & 511) | ((uint16_t) bezel_pals[p] << 9) | (e & 0xC000);
    }
    if (!ok) return;
    for (uint8_t p = 0; p < 6; p++)
        for (uint8_t i = 0; i < 4; i++)
            WS_DISPLAY_COLOR_MEM(bezel_pals[p])[i] = h.col[p * 4 + i] & 0xFFF;
    gbv_bezel_n = h.n;
}

/* ---- GB2WSC: the game and its translation in a .wsc of their own ----
 * tools/gb2wsc.py runs this plugin (its .elf, in the simulator) on a
 * game with the whole game's blocks (a "GDYA" list: dyn_read_one,
 * drc_aot 2), keeps a state before the game's first instruction
 * (gb_emulate: with all of them translated)
 * and writes a .wsc: the game's ROM from its start (PSRAM bank 0, where
 * load_rom puts it), the banks of that state and of the translation (the
 * linear area's segments 4000h-D000h) after it, a description in the bank
 * before this plugin's own two (that bank's upper half is the plugin's
 * too, patch 500), and this plugin at the end with aot_tag
 * set. Started as any .wsc, the plugin finds the description there: no
 * path, no card - the banks put back where they were and the state
 * brought back with what was translated; nothing in the ROM is
 * translated again then (drc_aot 1: gb_drc.c). Only with the same build (the
 * state's head), and only from that .wsc's own copy of the plugin
 * (aot_tag: the PSRAM keeps an old .wsc's banks when the plugin is
 * started from the menu after it). GB-AOT.md. */
static const volatile char __far aot_tag[16] = "GB2WSC1-TAG:off";   // (":on" in a .wsc: tools/gb2wsc.py)
#define AOT_SECS 16
static uint8_t aot_n;                   // sections: 0 not a .wsc of these
#define aot_sec ((uint8_t (*)[3]) 0xFCD0)   // (a fixed place of the internal RAM: gb_drc.h)    // the PSRAM bank it was loaded at, the linear area's segment (2-Dh) or a PSRAM bank (40h-6Fh: a region's above the image; a big image's, patch 494: any bank outside the game below F0h), banks; in pieces (gb2wsc.py, sections)
#define aot_size (*(uint32_t*) 0xFDA8)   // the game's ROM (a fixed place)
static uint16_t aot_banks;     // (the image's size in banks: aot_name)
static void aot_find(uint16_t banks) {
    aot_n = 0;
    // (the image's variables at fixed places: no C start-up clears them)
    memset((void*) 0xFC90, 0, 0x70);
    memset((void*) 0xFDA0, 0, 0x20);
    // (patch 494, lin_move: 8 MiB in view at the start - the game from
    // bank 20h, the state's banks 80h-83h; the builder's run too)
    if (drc_lin_mask == 0xFF) { drc_rom_base = 0x20; drc_ps_x = 0xC0; }
    uint8_t base = (uint8_t) drc_rom_base;
    aot_banks = banks;
    if (aot_tag[12] != 'o' || aot_tag[13] != 'n' || banks < 16 || banks > 128) return;
    outportw(WS_CART_EXTBANK_ROM0_PORT, banks - 3);
    const uint8_t __far *d = MK_FP(0x2000, 0);
    uint8_t h[16];
    state_head(h);
    uint8_t n = d[28];
    if (_fmemcmp(d, "GB2WSC1", 8) || _fmemcmp(d + 8, h, 16) || !n || n > AOT_SECS) return;
    uint32_t size = *(const uint32_t __far *) (d + 24);
    uint16_t rom_banks = (uint16_t) ((size + 0xFFFFul) >> 16);
    // (each section outside the game, before the description, into the
    // linear area below this plugin's code)
    for (uint8_t i = 0; i < n; i++) {
        const uint8_t __far *e = d + 29 + i * 3;
        if ((e[0] < base + rom_banks && e[0] + e[2] > base) || !e[2] || e[0] + e[2] > banks - 3) return;
        if (e[1] < 0x10) {
            if (e[1] < 2 || e[1] + e[2] > 0xE) return;
        } else if (base) {
            // (a region's, or the state's: not in the game, below the plugin's own region)
            if ((e[1] < base + rom_banks && e[1] + e[2] > base) || e[1] + e[2] > 0xF0) return;
        // (a region's: above the image, below the plugin's own region)
        } else if (e[1] < banks || e[1] + e[2] > 0x70) return;
    }
    if (!size || base + rom_banks > banks - 3) return;
    aot_size = size;
    _fmemcpy(aot_sec, d + 29, n * 3);
    aot_n = n;
}
// the sections' banks where they were, 32 KiB at a time from the ROM
// window to the linear area's bank through the RAM window
// late (patch 459): the banks left in the file for now - the code of the
// regions above the image, copied when a region is first wanted or while
// the frames wait (gb_drc.c, gbd_aot_need). Copied here: the plugin's own
// region's, and every region's table (written at run time for the code
// in the Game Boy's RAM, aot_ram_entry)
static uint8_t aot_copy(uint8_t (*late)[2]) {
    uint8_t n = 0;
    ia16_disable_irq();
    for (uint8_t i = 0; i < aot_n; i++)
        for (uint8_t b = 0; b < aot_sec[i][2]; b++) {
            uint8_t src = aot_sec[i][0] + b, dst = aot_sec[i][1] + b;
            // (gbcswan: the state's banks, 40h and 43h - a big image's 80h and 83h - are no region's: now)
            if (dst >= 0x10 && (dst & 0xF) > (DRC_TABLE_SEG >> 12) && n < AOT_LATE) {
                late[n][0] = src; late[n][1] = dst;
                n++;
                continue;
            }
            outportw(WS_CART_EXTBANK_ROM0_PORT, src);
            if (dst >= 0x10) gbd_bank_open(dst);
            else gbd_lin_open((uint16_t) dst << 12);
            _fmemcpy(MK_FP(0x1000, 0), MK_FP(0x2000, 0), 0x8000);
            // (patch 500: not the upper half of segment D000h - the
            // builder's copy of this plugin's code, which may be running
            // from there, with the builder's aot_tag)
            if (dst != (GB_LIST_SEG >> 12)) _fmemcpy(MK_FP(0x1000, 0x8000), MK_FP(0x2000, 0x8000), 0x8000);
            gbd_lin_close();
        }
    ia16_enable_irq();
    return n;
}
// the game's header, from the ROM already in the PSRAM
// An image and the card (patch 479). The menu starts a .wsc as any ROM: the
// card's power off, the cartridge's registers locked - and the image knows
// neither its file's name nor its folder. main unlocks the registers for
// every start; here the card is given its power again and mounted
// (libnile's disk_initialize sets up a card with no power from nothing),
// and the state and the profiler's files go to a fixed folder under the
// game's name, which the tool writes at 100h of the description's bank:
// /NILESWAN/STATES/<name>.st0, .pf0-.pf9. No card, no name (an image of a
// tool before this): as before - the state in memory only, START + A
// shows FILE. aot_name before the image's state is brought back (its
// internal RAM is the builder's), aot_card after.
#define AOT_NM 100
static void aot_name(char *nm, uint8_t max) {
    outportw(WS_CART_EXTBANK_ROM0_PORT, aot_banks - 3);
    // (the image's mark, patch 498 - kept in nm's last two bytes for
    // aot_card - then 'N', then the name. One pointer from FDh on: s[-1]
    // of a pointer to 100h was compiled as a read of the internal RAM's
    // FFh)
    const volatile uint8_t __far *s = MK_FP(0x2000, 0x00FD);
    uint8_t k = 0;
    nm[max - 2] = (char) s[0];
    nm[max - 1] = (char) s[1];
    if (s[2] == 'N')
        while (k < max - 3 && s[k + 3] >= 0x20 && s[k + 3] < 0x7F) { nm[k] = (char) s[k + 3]; k++; }
    nm[k] = 0;
    gbf_plat_map();
}
// The MCU restarted into its native mode: main()'s comment (the files'
// dates and times).
static void mcu_restart(void) {
    nile_spi_set_control(NILE_SPI_CLOCK_CART | NILE_SPI_DEV_NONE);
    if (nile_mcu_reset(false)) {
        ws_delay_us(NILE_MCU_NATIVE_RESET_TIME_US);
        nile_spi_set_control(NILE_SPI_CLOCK_CART | NILE_SPI_DEV_MCU);
        nile_mcu_native_mcu_spi_set_speed_sync(0);   // (as the menu: the first command may fail)
    }
    nile_spi_set_control(NILE_SPI_CLOCK_FAST | NILE_SPI_DEV_NONE);
}
static void aot_card(const char *nm) {
    static const char __far dir[] = "/NILESWAN/STATES";
    char d[20];
    uint16_t i = 0;
    st_id = *(const uint16_t*) (nm + AOT_NM - 2);    // (aot_name: now that the state's memory is in place)
    if (!nm[0]) return;
    while (dir[i]) { d[i] = dir[i]; rom_path[i] = dir[i]; i++; }
    d[i] = 0;
    rom_path[i++] = '/';
    while (*nm && i < PATH_SIZE - 6) rom_path[i++] = *nm++;
    rom_path[i] = '.'; rom_path[i + 1] = 's'; rom_path[i + 2] = 't'; rom_path[i + 3] = '0';
    rom_path[i + 4] = 0;
    // (Patch 492. An image is started as a cartridge's game: the
    // cartridge's clock was off until main() and the card has no power.
    // The files an image writes have FatFs's fixed date, 31 October 2025:
    // the MCU does not answer get_fattime. Taken for main()'s restart of
    // it not holding - it is the first thing done with the clock just on
    // - and so done again here, a second or more later. And the card:
    // mounted up to three times, its power off for a quarter of a second
    // between one and the next - NOSD was reported on the console with a
    // card that earlier builds' images found. Neither seen in the
    // simulator, which has no MCU and no card.)
    mcu_restart();
    int16_t r = FR_DISK_ERR;
    for (uint8_t t = 0; t < 3 && r != FR_OK; t++) {
        if (t) {
            f_mount(0, "", 0);
            outportb(IO_NILE_POW_CNT, inportb(IO_NILE_POW_CNT) & ~NILE_POW_TF);
            ws_delay_ms(250);
        }
        outportb(IO_NILE_POW_CNT, inportb(IO_NILE_POW_CNT) | NILE_POW_TF);
        outportw(IO_NILE_SPI_CNT, NILE_SPI_CLOCK_FAST | NILE_SPI_DEV_NONE);
        r = f_mount(&fs, "", 1);
    }
    if (r == FR_OK) {
        r = f_mkdir(d);
        if (r == FR_EXIST) r = FR_OK;
    }
    cfg_io_end();
    if (r != FR_OK) {
        // (as an image without the card: nothing more is asked of it)
        f_mount(0, "", 0);
        cfg_io_end();
        rom_path[0] = 0;
        gbv_note(FS("NOSD"));      // (a note shows four characters)
        return;
    }
    state_file_read();      // (a state kept before: START + B has it)
    cfg_io_end();
    gbv_note(FS("CARD"));
}
static void aot_rom(void) {
    uint8_t *buf = (uint8_t*) 0x6000;
    outportw(WS_CART_EXTBANK_ROM0_PORT, drc_rom_base);
    _fmemcpy(buf, MK_FP(0x2000, 0), 0x200);
    uint8_t err = gb_cart_header(buf, aot_size);
    if (err) fail(FS("GB2WSC ROM"), err);
    if (gb.rom_banks > rom_max_banks) fail(FS("ROM TOO BIG"), aot_size);
    if (gb.ram_banks > 4) fail(FS("RAM OVER 32 KB"), gb.ram_banks);
}

void gb_emulate(void) {
    gbf_reset();
    gbd_init();
    gb_sound_init();
    gb_phase = GB_PHASE_DISP;
    cfg_load();     // (the menu's settings: the game's, the plugin's)
    bezel_load();   // (the border's bezel, if the card has one: patch 391)
    gbv_sides();
    dyn_load();     // (the blocks of the last times, translated now: patch 382)
    if (aot_n) {
        // (GB2WSC: the translation and the state the .wsc has)
        // (the list on the stack: the state brings back the internal RAM)
        uint8_t late[AOT_LATE][2];
        char nm[AOT_NM];
        aot_name(nm, sizeof(nm));
        uint8_t late_n = aot_copy(late);
        state_load_x(1);
        drc_aot = 1;        // (the builder's 2 came back with the state)
        drc_reg_c0 = drc_lin_hi >> 4;   // (in view now: the plugin's own region)
        gbd_aot_replicate(late, late_n);
        gbd_reg_sync();
        aot_card(nm);
    }
    if (drc_aot == 2) {
        gbd_aot_built();
        // (GB-AOT.md, milestone 4.1: the second pass has to put every
        // block where the first did - the joined exits say where)
        if (drc_aot_moved) fail(FS("AOT LAYOUT"), drc_aot_moved);
    }
    // (tools/gb2wsc.py: the state of a .wsc kept here, before the game's
    // first instruction - the simulator asks for it)
    if (st_req == 1) {
        st_req = 0;
        state_save();
    }
    uint8_t dyn_again = 0;
    for (;;) {
        gbd_run_frame();
        // (everything translated thrown away for a change of mode - the
        // work RAM's banks mapped, the cartridge's RAM through pointers,
        // another bank in the first ROM area: the .dyn's blocks
        // translated again at once, a few times at most)
        if (drc_mflush) {
            drc_mflush = 0;
            if (dyn_again < 4) {
                dyn_again++;
                dyn_read(1);
                gbv_resync();
            }
        }
        if (menu_req) {
            menu_req = 0;
            menu_run();
        }
        if (st_req) {
            uint8_t r = st_req;
            st_req = 0;
            if (r == 1) state_save();
            else state_load();
        }
        if (pf_req) {
            pf_req = 0;
            pf_write();
        }
    }
}

int main(void) {
    // the nileswan as the other plugins set it: its registers unlocked,
    // clock, I/O and SRAM on (the way back to the menu sends the flash a
    // command through the SPI), no mask on the RAM window
    nile_io_unlock();
    uint16_t old_mask = inportw(IO_NILE_SEG_MASK);
    // (the MCU's reset line left as it was)
    outportb(IO_NILE_POW_CNT, (inportb(IO_NILE_POW_CNT) & NILE_POW_MCU_RESET)
        | NILE_POW_CLOCK | NILE_POW_IO_NILE | NILE_POW_IO_2001
        | NILE_POW_IO_2003 | NILE_POW_SRAM);
    // The files' dates and times come from the MCU's RTC (FatFs's
    // get_fattime asks it with a native command). The menu shuts the MCU
    // down before starting a program with neither EEPROM nor RTC (mode
    // command FFh), which the plugins are: restarted here into its native
    // mode, or every file written would get FatFs's fixed date, 31 October
    // 2025 00:00. (Its RTC keeps the time across the restart.)
    mcu_restart();
    outportw(IO_NILE_SEG_MASK, (old_mask & NILE_SEG_MASK_ROM_MASK) | (0xF << NILE_SEG_MASK_RAM_SHIFT));

    drc_lin_mask = lin_move(old_mask & NILE_SEG_MASK_ROM_MASK);
    drc_lin_hi = (uint16_t) inportb(0xC0 /* the linear area's bank */) << 4;
#ifdef GB_HWTEST
    hw_test(old_mask);
#endif
    text_init();
    text_print(FS("GBCSWAN"));
    text_dec(FS("PATCH"), GGSWAN_PATCH);

    aot_find((old_mask & NILE_SEG_MASK_ROM_MASK) + 1);
    if (aot_n) {
        // (a .wsc of GB2WSC: rom_path stays empty - no file is looked for)
        text_print("GB2WSC");
        aot_rom();
        gb_run();
        return 0;
    }
    // the path of the .gb file, left by the menu in the IPC area
    outportb(WS_CART_BANK_FLASH_PORT, WS_CART_BANK_FLASH_DISABLE);
    outportw(WS_CART_EXTBANK_RAM_PORT, NILE_SEG_RAM_IPC);
    {
        const char __far *src = MK_FP(0x1000, 0x00E0);
        uint16_t i = 0;
        while (src[i] && i < PATH_SIZE - 1) {
            rom_path[i] = src[i];
            i++;
        }
        rom_path[i] = 0;
    }
    if (!rom_path[0]) fail(FS("NO PATH"), 0);
    text_title(rom_path);
    // The card at the fast SPI clock: swanshell starts the plugin with the
    // cartridge clock (slow: about 40 KB/s, 6.5 s for a 256 KB ROM).
    // disk_initialize keeps the clock it finds once the card is set up.
    outportw(IO_NILE_SPI_CNT, NILE_SPI_CLOCK_FAST | NILE_SPI_DEV_NONE);
    int16_t result = f_mount(&fs, "", 1);
    if (result != FR_OK) fail(FS("MOUNT"), result);
    load_rom();
    state_path();
    state_file_read();

    gb_run();
    return 0;
}
