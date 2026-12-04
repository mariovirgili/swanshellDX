// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * zxtest: the ZX Spectrum 48K of zxswan (core/zx.c) on the PC, with the
 * interpreter (core/z80.c): the reference for the WonderSwan's build.
 *
 *   zxtest rom.bin game.z80|game.sna frames out_prefix [every]
 *
 * Writes out_prefix_NNNNN.ppm (320 x 240: the picture and 32 pixels of
 * border around it) every `every` frames (0: the last only), and prints
 * a CRC of the RAM at the end. ZX_TYPE="frame:text|frame:text" types on
 * the keyboard (\n Enter; a key held 3 frames, 3 between); ZX_KEMP=
 * "frame:hex,frame:hex" sets the Kempston joystick (10h fire, 01h right,
 * 02h left, 04h down, 08h up). ZX_BEEP=1 prints the beeper's changes a
 * frame.
 *
 * A .TAP for the game: the ROM starts (no snapshot), its loader (LD-BYTES,
 * 0556h) takes the tape's blocks at once, in order; type LOAD "" with
 * ZX_TYPE (e.g. "100:j\"\"\n"). ZX_SAVE=file.z80 writes the machine at
 * the end as a .Z80 (version 1, not compressed): a snapshot of a game
 * loaded from its tape.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "../core/z80.h"
#include "../core/zx.h"

static uint8_t mem[0x10000];
int32_t (*gg_cpu_run)(int32_t cycles) = z80_run;
int32_t (*gg_cpu_left)(void);
static uint8_t rom[0x4000];

// the Spectrum's 15 colors (0-7, then bright 8-15)
static const uint8_t pal[16][3] = {
    { 0, 0, 0 }, { 0, 0, 0xD7 }, { 0xD7, 0, 0 }, { 0xD7, 0, 0xD7 },
    { 0, 0xD7, 0 }, { 0, 0xD7, 0xD7 }, { 0xD7, 0xD7, 0 }, { 0xD7, 0xD7, 0xD7 },
    { 0, 0, 0 }, { 0, 0, 0xFF }, { 0xFF, 0, 0 }, { 0xFF, 0, 0xFF },
    { 0, 0xFF, 0 }, { 0, 0xFF, 0xFF }, { 0xFF, 0xFF, 0 }, { 0xFF, 0xFF, 0xFF },
};

static void shot(const char *prefix, uint32_t frame) {
    char name[512];
    snprintf(name, sizeof(name), "%s_%05u.ppm", prefix, (unsigned) frame);
    FILE *f = fopen(name, "wb");
    if (!f) return;
    fprintf(f, "P6\n320 240\n255\n");
    for (int y = 0; y < 240; y++)
        for (int x = 0; x < 320; x++) {
            uint8_t c = zx.border;
            int px = x - 32, py = y - 24;
            if (px >= 0 && px < 256 && py >= 0 && py < 192) {
                uint16_t a = (uint16_t) (0x4000 | ((py & 0xC0) << 5) | ((py & 7) << 8) | ((py & 0x38) << 2) | (px >> 3));
                uint8_t at = mem[0x5800 + (py >> 3) * 32 + (px >> 3)];
                uint8_t bit = (mem[a] >> (7 - (px & 7))) & 1;
                if ((at & 0x80) && zx.flash) bit ^= 1;
                c = (uint8_t) ((bit ? at & 7 : (at >> 3) & 7) | ((at & 0x40) ? 8 : 0));
            }
            fwrite(pal[c], 1, 3, f);
        }
    fclose(f);
}

static uint32_t crc32(const uint8_t *p, uint32_t n) {
    uint32_t c = 0xFFFFFFFFu;
    while (n--) {
        c ^= *p++;
        for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1)));
    }
    return ~c;
}

// ZX_TYPE: the keys pressed at this frame
static void type_frame(uint32_t fr, const char *spec) {
    if (!spec) return;
    memset(zx.keys, 0x1F, sizeof(zx.keys));
    const char *p = spec;
    while (*p) {
        uint32_t start = (uint32_t) strtoul(p, (char **) &p, 10);
        if (*p != ':') return;
        p++;
        uint32_t k = 0;
        while (*p && *p != '|') {
            char c = *p++;
            if (c == '\\' && *p == 'n') { c = '\n'; p++; }
            if (fr >= start + k * 6 && fr < start + k * 6 + 3) {
                uint8_t row, bit, sh;
                if (zx_char_key(c, &row, &bit, &sh)) {
                    zx_key(row, bit, 1);
                    if (sh == 1) zx_key(0, 0, 1);
                    if (sh == 2) zx_key(7, 1, 1);
                }
            }
            k++;
        }
        if (*p == '|') p++;
    }
}

static void kemp_frame(uint32_t fr, const char *spec) {
    if (!spec) return;
    const char *p = spec;
    while (*p) {
        uint32_t f = (uint32_t) strtoul(p, (char **) &p, 10);
        if (*p != ':') return;
        uint8_t v = (uint8_t) strtoul(p + 1, (char **) &p, 16);
        if (fr >= f) zx.kempston = v;
        if (*p == ',') p++;
    }
}

// the tape: its blocks (2 bytes of length, then flag, data, checksum)
static uint8_t *tap;
static uint32_t tap_n, tap_pos;

// LD-BYTES at 0556h: A the flag wanted, carry LOAD (else VERIFY), IX
// where, DE how many. The next block: its bytes in, then on to SA/LD-RET
// (053Fh, the border, EI, the BREAK test), as the ROM's own loader would
// return there; carry set if it all came in
// (at 0558h: a loader of the game's own that did 0556h's INC D and EX
// AF,AF' itself - the flag wanted and LOAD in AF', D one more)
static void tap_trap(uint8_t at558) {
    uint8_t ok = 0;
    if (at558) {
        uint8_t a = z80.a, f = z80.f;
        z80.a = z80.a_; z80.f = z80.f_;
        z80.a_ = a; z80.f_ = f;
        z80.d--;
    }
    if (tap_pos + 2 <= tap_n) {
        uint16_t len = (uint16_t) (tap[tap_pos] | tap[tap_pos + 1] << 8);
        const uint8_t *b = tap + tap_pos + 2;
        tap_pos += 2u + len;
        uint16_t de = (uint16_t) (z80.d << 8 | z80.e), ix = (uint16_t) (z80.ixh << 8 | z80.ixl);
        if (len >= 2 && b[0] == z80.a) {
            uint16_t n = (uint16_t) (len - 2) < de ? (uint16_t) (len - 2) : de;
            uint8_t sum = 0;
            for (uint16_t k = 0; k < len; k++) sum ^= b[k];
            if (z80.f & 1)
                for (uint16_t k = 0; k < n; k++) z80_write((uint16_t) (ix + k), b[1 + k]);
            ix = (uint16_t) (ix + n);
            de = (uint16_t) (de - n);
            ok = de == 0 && sum == 0;
        }
        z80.d = (uint8_t) (de >> 8); z80.e = (uint8_t) de;
        z80.ixh = (uint8_t) (ix >> 8); z80.ixl = (uint8_t) ix;
    }
    z80.f = (uint8_t) ((z80.f & ~1) | ok);
    z80.pc = 0x053F;
}

static int32_t tap_run(int32_t cycles) {
    while (cycles > 0) {
        if (getenv("ZX_TAPDBG") && z80.pc >= 0x0556 && z80.pc < 0x0606) {
            static uint16_t last;
            if (z80.pc != last + 1 && (z80.pc < 0x05E3 || z80.pc > 0x0605))
                fprintf(stderr, "rom loader pc %04X sp %04X ret %02X%02X a %02X f %02X\n", z80.pc, z80.sp, mem[(uint16_t) (z80.sp + 1)], mem[z80.sp], z80.a, z80.f);
            last = z80.pc;
        }
        if ((z80.pc == 0x0556 || z80.pc == 0x0558) && tap) {
            tap_trap(z80.pc == 0x0558);
            cycles -= 1000;
            continue;
        }
        // (one instruction: the trap sees each PC. z80_run adds to
        // z80.cycles: from 0 each time, what it took is 1 less the rest)
        z80.cycles = 0;
        int32_t r = z80_run(1);
        cycles -= 1 - r;
    }
    return cycles;
}

// .Z80 version 1, not compressed: the 30 bytes, then 4000h-FFFFh
static void save_z80(const char *path) {
    uint8_t h[30] = { 0 };
    h[0] = z80.a; h[1] = z80.f; h[2] = z80.c; h[3] = z80.b; h[4] = z80.l; h[5] = z80.h;
    h[6] = (uint8_t) z80.pc; h[7] = (uint8_t) (z80.pc >> 8);
    h[8] = (uint8_t) z80.sp; h[9] = (uint8_t) (z80.sp >> 8);
    h[10] = z80.i; h[11] = z80.r & 0x7F;
    h[12] = (uint8_t) ((z80.r >> 7) | (zx.border << 1));
    h[13] = z80.e; h[14] = z80.d; h[15] = z80.c_; h[16] = z80.b_; h[17] = z80.e_; h[18] = z80.d_;
    h[19] = z80.l_; h[20] = z80.h_; h[21] = z80.a_; h[22] = z80.f_;
    h[23] = z80.iyl; h[24] = z80.iyh; h[25] = z80.ixl; h[26] = z80.ixh;
    h[27] = z80.iff1; h[28] = z80.iff2; h[29] = z80.im & 3;
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); return; }
    fwrite(h, 1, 30, f);
    fwrite(mem + 0x4000, 1, 0xC000, f);
    fclose(f);
}

// ZX_WATCH=hex: the writes to that address of the picture, with the frame
static long watch = -1;
static uint32_t cur_frame;
void zx_platform_screen_write(uint16_t a) {
    if ((long) a == watch)
        printf("frame %u: %04X = %02X (pc %04X)\n", (unsigned) cur_frame, a, mem[a], z80.pc);
}

static uint8_t *load(const char *path, uint32_t *n) {
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); exit(1); }
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *d = malloc((size_t) len);
    if (fread(d, 1, (size_t) len, f) != (size_t) len) { perror(path); exit(1); }
    fclose(f);
    *n = (uint32_t) len;
    return d;
}

int main(int argc, char **argv) {
    if (argc < 5) {
        fprintf(stderr, "zxtest rom.bin game.z80|game.sna frames out_prefix [every]\n");
        return 1;
    }
    uint32_t n;
    uint8_t *r = load(argv[1], &n);
    if (n != 0x4000) { fprintf(stderr, "%s: not a 16 KiB ROM\n", argv[1]); return 1; }
    memcpy(rom, r, 0x4000);
    z80_init();
    zx_init(mem, rom);
    zx_reset();
    uint8_t *g = load(argv[2], &n);
    size_t l = strlen(argv[2]);
    if (l > 4 && !strcasecmp(argv[2] + l - 4, ".tap")) {
        tap = g;
        tap_n = n;
        gg_cpu_run = tap_run;
    } else {
        const char *e = (l > 4 && !strcmp(argv[2] + l - 4, ".sna")) ? zx_load_sna(g, n) : zx_load_z80(g, n);
        if (e) { fprintf(stderr, "%s: %s\n", argv[2], e); return 1; }
    }
    uint32_t frames = (uint32_t) atoi(argv[3]);
    uint32_t every = argc > 5 ? (uint32_t) atoi(argv[5]) : 0;
    const char *ty = getenv("ZX_TYPE"), *ke = getenv("ZX_KEMP");
    int beep = getenv("ZX_BEEP") != 0;
    if (getenv("ZX_WATCH")) watch = strtol(getenv("ZX_WATCH"), 0, 16);
    for (uint32_t fr = 1; fr <= frames; fr++) {
        cur_frame = fr;
        type_frame(fr, ty);
        kemp_frame(fr, ke);
        zx_run_frame();
        if (beep && zx.beep_n) printf("frame %u: beeper %u changes\n", (unsigned) fr, zx.beep_n);
        if ((every && fr % every == 0) || fr == frames) shot(argv[4], fr);
    }
    if (getenv("ZX_SAVE"))
        save_z80(getenv("ZX_SAVE"));
    printf("pc %04X sp %04X  RAM %08X  screen %08X\n", z80.pc, z80.sp,
           (unsigned) crc32(mem + 0x4000, 0xC000), (unsigned) crc32(mem + 0x4000, 0x1B00));
    return 0;
}
