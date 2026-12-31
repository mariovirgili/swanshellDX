// Whole-system test of the recompiler: ws/main.c (video), ws/drc_rt.c
// (runtime), drc/drc.c, gg.c and z80.c built for the PC with stand-in
// WonderSwan ports and memory. drc_enter() calls back into drcsys.py, which
// runs the translated x86 code in Unicorn on the same memory.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "wsshim.h"
#include "../core/gg.h"
#include "../core/z80.h"
#include "../ws/drc_rt.h"
#ifdef GGSWAN_COLECO
#include "../core/cv_bios.h"
#endif
#ifdef GGSWAN_SF7000
#include "../core/sf_ipl.h"
#include "sf_host.h"
#endif
#ifdef GGSWAN_MSX
#include "../core/msx.h"
#include "../core/msx_bios.h"
#endif

uint8_t iram[65536];
uint8_t ports[256];
uint8_t psram[32 * 65536];
uint8_t sram[8 * 65536];
uint32_t code_version;
static uint8_t fb[GG_VIEW_H][GG_VIEW_W][3];

void outportb(uint8_t p, uint8_t v) { ports[p] = v; }
void outportw(uint8_t p, uint16_t v) { ports[p] = v; ports[(uint8_t) (p + 1)] = v >> 8; }
uint8_t inportb(uint8_t p) { return ports[p]; }
uint16_t inportw(uint8_t p) { return ports[p] | (ports[(uint8_t) (p + 1)] << 8); }
void *MK_FP(uint16_t seg, uint16_t off) {
    uint16_t b;
    switch (seg) {
    case 0x1000:
        b = inportw(0xD0);
        if (ports[0xCE] & 1) return psram + (uint32_t) (b & 31) * 65536 + off;
        return sram + (uint32_t) (b & 7) * 65536 + off;
    case 0x2000: return psram + (uint32_t) (inportw(0xD2) & 31) * 65536 + off;
    case 0x3000: return psram + (uint32_t) (inportw(0xD4) & 31) * 65536 + off;
    default:
        // the linear area: from bank 20 at 4000h (any segment: msxswan's
        // cartridge banks are at 4000h + 200h a bank)
        if (seg >= 0x4000 && seg < 0xC000)
            return psram + 20 * 65536 + (uint32_t) (seg - 0x4000) * 16 + off;
        return iram + seg * 16 + off;
    }
}
uint16_t ws_keypad_scan(void) { return 0; }
void host_code_changed(void) { code_version++; }
void drc_check_failed(uint16_t pc, const z80_t *before, const z80_t *drc,
                      const z80_t *ref, int16_t used, int16_t used_ref,
                      uint16_t sum_drc, uint16_t sum_ref) {
    printf("SELF-CHECK difference at block %04X: pc drc %04X ref %04X, cycles %d/%d, ram %04X/%04X\n",
           pc, drc->pc, ref->pc, used, used_ref, sum_drc, sum_ref);
    exit(1);
}
void sys_check(int on) { drc_check = DRC_CHECK_BANK ? on : 0; drc_rt_set_no_links(on); }
int trace_on;
static uint32_t step_op[256], step_ed[256];
void host_step(uint16_t pc) {
    uint8_t op = z80_read(pc);
    if (op == 0xED || op == 0xCB || op == 0xDD || op == 0xFD) step_ed[z80_read(pc + 1)]++, step_op[op]++;
    else step_op[op]++;
}
void sys_step_report(void) {
#ifdef GGSWAN_COLECO
    {
        // (cvswan's native WRITER, cv_hle.inc: CV_HLE_CHECK=1 checks each call)
        extern uint32_t cvw_stat[5];
        if (cvw_stat[0])
            printf("  cv writer: %u calls, %u objects done, %u left to the BIOS; %u calls checked against the interpreter, %u differ\n",
                   cvw_stat[0], cvw_stat[1], cvw_stat[2], cvw_stat[3], cvw_stat[4]);
    }
#endif
    for (int k = 0; k < 8; k++) {
        int b = 0; for (int i = 1; i < 256; i++) if (step_op[i] > step_op[b]) b = i;
        if (!step_op[b]) break;
        printf("  step %02X: %u\n", b, step_op[b]); step_op[b] = 0;
    }
    for (int k = 0; k < 8; k++) {
        int b = 0; for (int i = 1; i < 256; i++) if (step_ed[i] > step_ed[b]) b = i;
        if (!step_ed[b]) break;
        printf("  step prefix+%02X: %u\n", b, step_ed[b]); step_ed[b] = 0;
    }
}
static uint32_t miss_empty, miss_evict;
void host_miss(int e) { if (e) miss_evict++; else miss_empty++; }
void sys_trace(int on) { trace_on = on; }
void host_trace(uint16_t pc, uint8_t b, uint16_t hl) { if (trace_on || pc == 0xBAD0) printf("  block %04X  B=%02X HL=%04X cyc=%d\n", pc, b, hl, (int) z80.cycles); }
static uint32_t tr_bytes, tr_instr, tr_count, tr_unique, tr_unique_bytes;
static uint32_t tr_op[256], tr_op_bytes[256];
static uint16_t last_flush_seen;
static int lf_count;
void host_lookup_fail(uint16_t pc, uint8_t bank, uint16_t h, uint16_t off, uint16_t tpc, uint8_t tbank) {
    if (off && lf_count < 12) { lf_count++; printf("  miss %04X/%d at h=%d: entry %04X/%d off %04X\n", pc, bank, h, tpc, tbank, off); }
}
static uint32_t retr_same, key_count[64][65536 / 64 * 64 / 64];
uint32_t hs_crossbank, hs_disp_from[4], hs_nolink_kind[8];
static uint32_t nl_pc[65536], nl_out;
void hs_nolink_pc(uint16_t pc, int16_t cyc) { nl_pc[pc]++; if (cyc <= 0) nl_out++; }
uint32_t hs_out[256], hs_in[256];
uint32_t hs_ram_pc[8192], hs_ram_fail;
void sys_ram_report(void) {
    uint32_t tot = 0; for (int i = 0; i < 8192; i++) tot += hs_ram_pc[i];
    printf("RAM instructions interpreted: %u (RAM blocks whose code changed: %u)\n", tot, hs_ram_fail);
    for (int k = 0; k < 15; k++) { uint32_t m = 0; int mi = 0; for (int i = 0; i < 8192; i++) if (hs_ram_pc[i] > m) { m = hs_ram_pc[i]; mi = i; }
        if (!m) break; printf("  %04X: %u\n", 0xC000 + mi, m); hs_ram_pc[mi] = 0; }
}
void sys_hs_report(void) {
    printf("OUT ports:"); for (int i = 0; i < 256; i++) if (hs_out[i] > 500) printf(" %02X:%u", i, hs_out[i]); printf("\n");
    printf("IN ports:"); for (int i = 0; i < 256; i++) if (hs_in[i] > 500) printf(" %02X:%u", i, hs_in[i]); printf("\n");
    printf("unlinked exits with no cycles left: %u\n", nl_out);
    for (int k = 0; k < 12; k++) { uint32_t m = 0; int mi = 0; for (int i = 0; i < 65536; i++) if (nl_pc[i] > m) { m = nl_pc[i]; mi = i; }
        if (!m) break; printf("  to %04X: %u  [%02X %02X %02X | before: %02X %02X %02X]\n", mi, m, z80_read(mi), z80_read(mi+1), z80_read(mi+2), z80_read(mi-3), z80_read(mi-2), z80_read(mi-1)); nl_pc[mi] = 0; } printf("cross-bank pending links %u; unlinked exits: same slot %u, to slot0 %u, other slot %u, to RAM %u\n", hs_crossbank, hs_nolink_kind[0], hs_nolink_kind[1], hs_nolink_kind[2], hs_nolink_kind[3]); }
void host_translated(uint16_t pc, uint16_t len, uint16_t n) {
    {
        static uint16_t gen[64][65536];
        static uint16_t cur = 1;
        extern uint32_t drc_stat_flushes;
        if (drc_stat_flushes != last_flush_seen) { last_flush_seen = drc_stat_flushes; cur++; }
#ifdef GGSWAN_COLECO
        uint8_t bk = 0;
#elif defined(GGSWAN_MSX)
        uint8_t bk = drc_st.msx_keys[pc >> 13] & 63;
#else
        uint8_t bk = gg.mapper[1 + (pc >> 14)] & 63;
#endif
        if (gen[bk][pc] == cur) {
            retr_same++;
            if (retr_same < 4) {
                extern uint8_t psram[];
                printf("  retranslated %04X bank %d (len %d)\n", pc, bk, len);
            }
        }
        if (!gen[bk][pc]) { FILE *kf = fopen("/tmp/claude-0/keys.txt", "a"); if (kf) { fprintf(kf, "%d %d\n", pc, bk); fclose(kf); } }
        gen[bk][pc] = cur;
    }
    tr_bytes += len; tr_instr += n; tr_count++;
    // (the block list for wsprof.py, which profiles the WS build's translator)
#ifdef GGSWAN_COLECO
    uint8_t bk = 0;
#elif defined(GGSWAN_MSX)
    uint8_t bk = drc_st.msx_keys[pc >> 13] & 63;
#else
    uint8_t bk = gg.mapper[1 + (pc >> 14)] & 63;
#endif
    if (getenv("GGSWAN_BLK")) printf("BLK %04X %u %u %u\n", pc, bk, len, n);
    static uint8_t seen[64][8192];
    if (!(seen[bk][pc >> 3] & (1 << (pc & 7)))) { seen[bk][pc >> 3] |= 1 << (pc & 7); tr_unique++; tr_unique_bytes += len; }
    uint8_t op = z80_read(pc);
    if (op == 0xED) op = z80_read(pc + 1);   // (ED ops counted as their second byte)
    tr_op[op]++; tr_op_bytes[op] += len;
}
extern uint32_t drc_stat_helper[5], drc_stat_dispatch, drc_stat_nolink;
extern uint32_t host_fast_reentries;
extern uint32_t drc_stat_irq, drc_stat_quick;
void sys_tr_report(void) {
    printf("dispatches from L0 in drc_fast_reentry: %u\n", drc_stat_quick);
    printf("line events with their interrupt in drc_enter: %u (interrupts: %u)\n", host_fast_reentries, drc_stat_irq);
    printf("dispatches %u (exits that can not be linked: %u), helpers: write %u out %u in %u step %u\n",
           drc_stat_dispatch, drc_stat_nolink, drc_stat_helper[1], drc_stat_helper[2], drc_stat_helper[3], drc_stat_helper[4]);
    printf("retranslated without a flush: %u\n", retr_same);
    printf("misses: %u empty, %u evictions\n", miss_empty, miss_evict);
    printf("unique blocks %u (%u bytes)\n", tr_unique, tr_unique_bytes);
    printf("translated %u blocks, %u bytes, %u Z80 instructions (%.1f bytes per instruction)\n",
           tr_count, tr_bytes, tr_instr, tr_instr ? (double) tr_bytes / tr_instr : 0);
    for (int k = 0; k < 6; k++) {
        int best = 0;
        for (int i = 1; i < 256; i++) if (tr_op_bytes[i] > tr_op_bytes[best]) best = i;
        printf("  first byte %02X: %u blocks, %u bytes\n", best, tr_op[best], tr_op_bytes[best]);
        tr_op_bytes[best] = 0;
    }
}

/* reference renderer (screenshots) */
#ifdef GGSWAN_SG1000
// (sgswan: the TMS9918A's, sg_ref.h; the view of it)
#include "sg_ref.h"
static void render_line(uint16_t line) {
    static uint8_t color[256];
    int fifth;
    sg_ref_line(line, color, &fifth);
    if (line >= GG_VIEW_Y && line < GG_VIEW_Y + GG_VIEW_H)
        for (uint16_t x = 0; x < GG_VIEW_W; x++) {
            uint16_t c = gg_color12(color[x + GG_VIEW_X]);
            fb[line - GG_VIEW_Y][x][0] = ((c >> 8) & 0xF) * 17;
            fb[line - GG_VIEW_Y][x][1] = ((c >> 4) & 0xF) * 17;
            fb[line - GG_VIEW_Y][x][2] = (c & 0xF) * 17;
        }
}
#else
static inline uint8_t tile_pixel(uint16_t tile, uint8_t row, uint8_t col) {
    const uint8_t *p = gg_vram + ((tile * 32 + row * 4) & 0x3FFF);
    uint8_t bit = 7 - col;
    return ((p[0] >> bit) & 1) | (((p[1] >> bit) & 1) << 1)
        | (((p[2] >> bit) & 1) << 2) | (((p[3] >> bit) & 1) << 3);
}
static void render_line(uint16_t line) {
    uint8_t color[256], bg_prio[256], used[256] = {0};
    uint8_t *reg = gg.vdp.reg;
    uint8_t backdrop = 16 + (reg[7] & 0x0F);
    if (!gg_display_enabled()) {
        memset(color, backdrop, sizeof(color));
    } else {
        uint16_t nt = gg_name_table_base();
        uint8_t hscroll = (line < 16 && (reg[0] & 0x40)) ? 0 : reg[8];
        for (uint16_t x = 0; x < 256; x++) {
            uint16_t vs = ((x >> 3) >= 24 && (reg[0] & 0x80)) ? 0 : gg.vdp.vscroll_frame;
            uint16_t y = (line + vs) % GG_NT_WRAP;
            uint8_t sx = (uint8_t) (x - hscroll);
            uint16_t ea = nt + ((y >> 3) * 32 + (sx >> 3)) * 2;
            uint16_t e = gg_vram[ea & 0x3FFF] | (gg_vram[(ea + 1) & 0x3FFF] << 8);
            uint8_t row = y & 7, c = sx & 7;
            if (e & 0x400) row = 7 - row;
            if (e & 0x200) c = 7 - c;
            uint8_t px = tile_pixel(e & 0x1FF, row, c);
            color[x] = px + ((e & 0x800) ? 16 : 0);
            bg_prio[x] = (e & 0x1000) && px;
        }
        uint16_t sat = gg_sat_base();
        uint8_t height = (reg[1] & 0x02) ? 16 : 8, drawn = 0;
        for (uint8_t i = 0; i < 64 && drawn < 8; i++) {
            uint8_t sy = gg_vram[sat + i];
            if (GG_SPR_END(sy)) break;
            int16_t top = sy + 1;
            if (top > 0xF0) top -= 256;
            if (line < top || line >= top + height) continue;
            drawn++;
            int16_t sx = gg_vram[sat + 0x80 + i * 2];
            uint16_t n = gg_vram[sat + 0x81 + i * 2];
            if (reg[6] & 0x04) n |= 0x100;
            if (height == 16) n &= ~1;
            if (reg[0] & 0x08) sx -= 8;
            uint8_t row = line - top;
            for (uint8_t c = 0; c < 8; c++) {
                int16_t x = sx + c;
                if (x < 0 || x > 255 || used[x]) continue;
                uint8_t px = tile_pixel(n + (row >> 3), row & 7, c);
                if (!px) continue;
                used[x] = 1;
                if (!bg_prio[x]) color[x] = 16 + px;
            }
        }
        if (reg[0] & 0x20) memset(color, backdrop, 8);
    }
    if (line >= GG_VIEW_Y && line < GG_VIEW_Y + GG_VIEW_H)
        for (uint16_t x = 0; x < GG_VIEW_W; x++) {
            uint8_t ci = color[x + GG_VIEW_X];
            uint16_t c = gg_color12(ci);
            fb[line - GG_VIEW_Y][x][0] = (c & 0xF) * 17;
            fb[line - GG_VIEW_Y][x][1] = ((c >> 4) & 0xF) * 17;
            fb[line - GG_VIEW_Y][x][2] = ((c >> 8) & 0xF) * 17;
        }
}
#endif
void host_line_hook(uint16_t line) { if (line < GG_ACTIVE) render_line(line); }

/* drc_enter: Python runs the code (z80 and drc_st are mirrored in IRAM) */
typedef void (*run_cb_t)(uint16_t offset);
static run_cb_t run_cb;
void sys_set_callback(run_cb_t cb) { run_cb = cb; }
extern uint16_t drc_entry[2];
uint32_t host_fast_reentries;
void drc_enter(uint16_t offset) {
    do {
        memcpy(iram + HOST_Z80_ADDR, &z80, sizeof(z80));
        memcpy(iram + HOST_ST_ADDR, &drc_st, sizeof(drc_st));
        memcpy(iram + HOST_VDP_ADDR, &gg.vdp, sizeof(gg.vdp));
        run_cb(offset);
        memcpy(&z80, iram + HOST_Z80_ADDR, sizeof(z80));
        memcpy(&drc_st, iram + HOST_ST_ADDR, sizeof(drc_st));
        memcpy(&gg.vdp, iram + HOST_VDP_ADDR, sizeof(gg.vdp));
        // (as drc_asm.s: a line event with its interrupt, then 0038h)
    } while (drc_fast_reentry() && (host_fast_reentries++, offset = drc_entry[0], 1));
}

void sys_helper_direct(void) {
    memcpy(&z80, iram + HOST_Z80_ADDR, sizeof(z80));
    memcpy(&drc_st, iram + HOST_ST_ADDR, sizeof(drc_st));
    memcpy(&gg.vdp, iram + HOST_VDP_ADDR, sizeof(gg.vdp));
    drc_helper_direct();
    memcpy(iram + HOST_Z80_ADDR, &z80, sizeof(z80));
    memcpy(iram + HOST_ST_ADDR, &drc_st, sizeof(drc_st));
    memcpy(iram + HOST_VDP_ADDR, &gg.vdp, sizeof(gg.vdp));
}

void video_init(void);
void video_present(void);
void sound_init(void);

#ifndef GGSWAN_SF7000
#if defined(GGSWAN_COLECO) || defined(GGSWAN_SG1000)
#define DYN_SP 0xFD                     // (main.c: the record of the game's SP)
#endif
// .dyn (main.c dyn_load): the blocks in the file translated now, as the
// plugin does at the start (cvswan, sgswan, msxswan: for the SP of the
// file's last SP record); how many were there
int sys_dyn(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    uint8_t h[4], e[3];
    int n = 0;
    if (fread(h, 1, 4, f) == 4 && h[0] == 'D' && h[1] == 'Y' && h[2] == 'N') {
#ifdef DYN_SP
        drc_sp_hint = 0;
        while (fread(e, 1, 3, f) == 3)
            if (e[2] == DYN_SP)
                drc_sp_hint = (uint16_t) (e[0] | (e[1] << 8));
        fseek(f, 4, SEEK_SET);
#endif
        while (fread(e, 1, 3, f) == 3)
            n += drc_dyn_pre((uint16_t) (e[0] | (e[1] << 8)), e[2]);
#ifdef DYN_SP
        drc_sp_hint = 0;
#endif
    }
    fclose(f);
    return n;
}
// a .dyn written from the blocks translated so far, as main.c dyn_save:
// the blocks an existing file of this kind has are kept, the others added
// at its end (kind: the plugin's, ST_KIND), and after them the SP record
// where the plugin writes one; how many added
int sys_dyn_save(const char *path, int kind) {
    uint8_t b[510], h[4];
    uint16_t pos = 0, k;
    int n = 0;
    drc_dyn_begin();
    FILE *f = fopen(path, "r+b");
    if (f && fread(h, 1, 4, f) == 4 && h[0] == 'D' && h[1] == 'Y' && h[2] == 'N' && h[3] == kind) {
        while (fread(b, 1, 3, f) == 3)
            drc_dyn_mark((uint16_t) (b[0] | (b[1] << 8)), b[2]);
        fseek(f, 0, SEEK_END);
    } else {
        if (f) fclose(f);
        if (!(f = fopen(path, "wb"))) return -1;
        fputc('D', f); fputc('Y', f); fputc('N', f); fputc(kind, f);
    }
    // (the blocks the file has not, in the order they were translated)
    uint16_t left = drc_dyn_sort();
    while (left && (k = drc_dyn_list(&pos, b, sizeof(b) / 3)) != 0) {
        fwrite(b, 3, k, f);
        n += k;
    }
#ifdef DYN_SP
    if (n) {
        fputc((uint8_t) z80.sp, f); fputc((uint8_t) (z80.sp >> 8), f); fputc(DYN_SP, f);
    }
#endif
    fclose(f);
    return n;
}
// (z80dyn.py) the code cache: how far it is filled, what it holds
uint32_t drc_rt_cache_pos(void);
uint32_t drc_rt_cache_room(void);
uint32_t sys_cache_pos(void) { return drc_rt_cache_pos(); }
uint32_t sys_cache_room(void) { return drc_rt_cache_room(); }
#endif

int sys_init(const char *path, int use_drc, int every_line) {
    gg_every_line = every_line;
    FILE *f = NULL;
#ifdef GGSWAN_MSX
    if (strcmp(path, "none") != 0) {
        f = fopen(path, "rb");
        if (!f) return 0;
    }
#else
    f = fopen(path, "rb");
    if (!f) return 0;
#endif
#ifdef GGSWAN_SF7000
    // sfswan: a disk, in the PSRAM banks main.c keeps for it
    size_t n = fread(psram + SF_DISK_BANK * 65536, 1, SF_DISK_SIZE + 1, f);
    fclose(f);
    if (n != SF_DISK_SIZE) return 0;
    uint16_t banks = 1;
#elif defined(GGSWAN_COLECO)
    // ColecoVision: 8 KiB BIOS from CV_BIOS at psram[0..1FFFh], cartridge ROM
    // (up to 32 KiB) at psram[4000h..BFFFh]
    // (CV_BIOS not set: the built-in one, core/cv_bios.asm, as the plugin
    // without /NILESWAN/COLECO.ROM)
    const char *bios_path = getenv("CV_BIOS");
    memset(psram, 0xFF, 65536);
    if (!bios_path || !*bios_path) {
        memcpy(psram, cv_bios_builtin, 0x2000);
        drc_cv_bios_own = 0;
    } else {
        FILE *bf = fopen(bios_path, "rb");
        if (!bf) { perror(bios_path); fclose(f); return 0; }
        if (fread(psram, 1, 0x2000, bf) != 0x2000 || fgetc(bf) != EOF) {
            fprintf(stderr, "%s: a ColecoVision BIOS ROM has 8192 bytes\n", bios_path);
            fclose(bf);
            fclose(f);
            return 0;
        }
        fclose(bf);
        drc_cv_bios_own = 1;
    }
    size_t n = fread(psram + 0x4000, 1, 0x8000, f);
    // This host loader only maps standard cartridges, like cvtest.
    int oversized = fgetc(f) != EOF;
    int failed = ferror(f);
    fclose(f);
    if (!n || oversized || failed) return 0;
    uint16_t banks = (n + 0x3FFF) >> 14;
#elif defined(GGSWAN_MSX)
    memset(psram + MSX_BIOS_BANK * 65536, 0xFF, 0xC000);
    memcpy(psram + MSX_BIOS_BANK * 65536, msx_bios_main0, 0x4000);
    memcpy(psram + MSX_BIOS_BANK * 65536 + 0x4000, msx_bios_main1, 0x4000);
    memset(psram + MSX_RAM_BANK * 65536, 0, 0xE000);
    memset(psram + MSX_RAM_BANK * 65536 + 0xE000, 0xFF, 0x2000);
    memset(psram + MSX_CART_BANK * 65536, 0xFF, 65536);
    size_t n = 0;
    if (f) {
        static uint8_t tmp_cart[512 * 1024];
        n = fread(tmp_cart, 1, sizeof(tmp_cart), f);
        fclose(f);
        msx_lin_bank = 20;   // (MK_FP above: the linear area's first bank)
        uint16_t dst_bank = n <= 65536 ? MSX_CART_BANK
            : n <= MSX_LIN_BANKS * 65536UL ? msx_lin_bank : MSX_ROM_FIRST_BANK;
        memcpy(psram + dst_bank * 65536, tmp_cart, n);
    }
    uint16_t banks = n ? (uint16_t) ((n + 0x1FFF) >> 13) : 0;
#else
#ifdef GGSWAN_SG1000
    memset(psram, 0xFF, 65536);   // (as the plugin loads it)
#endif
#ifdef GGSWAN_SG1000
    size_t n = fread(psram, 1, 512 * 1024, f);
    fclose(f);
#else
    // GG/SMS bank numbers cover 64 x 16 KiB. Match the device padding.
    memset(psram, 0xFF, 1024u * 1024u);
    size_t n = fread(psram, 1, 1024u * 1024u, f);
    int bad = n < 0x400 || fgetc(f) != EOF || ferror(f);
    fclose(f);
    if (bad) return 0;
#endif
    uint16_t banks = (n + 0x3FFF) >> 14;
#endif
    video_init();
    sound_init();
    if (use_drc) {
        drc_no_fast = getenv("GGSWAN_NOFAST") != NULL;   // (X4 at start on the WS)
        drc_rt_init(20 + ((DRC_CODE_SEG - 0x4000) >> 12));
        // the same start-up checks as main.c
        if (*((const uint8_t __far*) MK_FP(DRC_CODE_SEG, 0)) != 0xC6) { printf("CODE READ failed\n"); return 0; }
        { uint8_t bad = drc_rt_test_banks(); if (bad) { printf("BANK TEST failed: %d\n", bad); return 0; } }
        gg_cpu_run = drc_z80_run;
        gg_cpu_left = drc_cycles_left;
    }
#ifdef GGSWAN_SF7000
    sf_ram = MK_FP(0x1000, 0x0000);
    sf_ipl = sf_ipl_builtin;
    sf_ipl_size = sizeof(sf_ipl_builtin);
    sf_ipl_fast = 1;
    sf_ipl_font = SF_IPL_FONT;
    sf.inserted = 1;
    gg_init(1);
#else
#ifdef GGSWAN_MSX
    if (getenv("MSX_SCC_INTERP")) drc_msx_scc_interp = 1;
    outportw(WS_CART_EXTBANK_ROM0_PORT, MSX_BIOS_BANK);
    outportw(WS_CART_EXTBANK_ROM1_PORT, MSX_CART_BANK);
    msx_bios_ptr = MK_FP(0x2000, 0x0000);
    msx_ram_lo = MK_FP(0x1000, 0x0000);
#endif
    gg_init(banks);
    drc_rt_rom_banks(banks);
#endif
    return banks ? banks : 1;
}
#ifdef GGSWAN_MSX
#include "msx_validate.h"
#endif
static uint8_t fb_end[GG_VIEW_H][GG_VIEW_W][3];
void sys_frame(int keys) {
#ifdef GGSWAN_SF7000
    type_frame((int) gg.frame, getenv("SF_TYPE"));
    // SF_SWAP="frame:file": another disk in the drive from that frame on
    {
        const char *sw = getenv("SF_SWAP");
        if (sw && (int) gg.frame == atoi(sw) && strchr(sw, ':')) {
            FILE *f = fopen(strchr(sw, ':') + 1, "rb");
            if (f) {
                if (fread(psram + SF_DISK_BANK * 65536, 1, SF_DISK_SIZE, f) != SF_DISK_SIZE)
                    fprintf(stderr, "SF_SWAP: short file\n");
                fclose(f);
            }
        }
    }
#endif
    gg.keys = keys & 0xFF;
#ifdef GGSWAN_COLECO
    // drcsys.py encodes keypad keys as 0x1000 | (key << 8)
    gg.cv_keypad = (keys & 0x1000) ? (uint8_t) ((keys >> 8) & 0x0F) : 0xFF;
#endif
    gg_run_frame();   // (video_present at line 168)
    gg_platform_vram_sync();   // (to compare the VRAM: what the frame wrote after it)
    if (getenv("GGSWAN_LATE_COMMIT")) gg_platform_vram_sync();   // (to compare the VRAM)
    // the whole frame drawn again from the final state (comparable between
    // runs that stop at every line and runs that do not)
    uint8_t save[GG_VIEW_H][GG_VIEW_W][3];
    memcpy(save, fb, sizeof(fb));
    for (uint16_t l = 0; l < GG_ACTIVE; l++) render_line(l);
    memcpy(fb_end, fb, sizeof(fb));
    memcpy(fb, save, sizeof(fb));
}
uint8_t *sys_fb_end(void) { return &fb_end[0][0][0]; }
// the scroll splits of the last frame (main.c): n, then line/value pairs
extern volatile uint8_t act_line[], act_val[], act_n;
void sys_splits(uint8_t *out) {
    out[0] = act_n;
    for (int i = 0; i < act_n && i < 24; i++) { out[1 + i * 2] = act_line[i]; out[2 + i * 2] = act_val[i]; }
}
// ES when translated code is entered: sfswan's is the memory's segment
// (drc_asm.s: drc_enter); 0: whatever (the others load it as they go)
#ifdef GGSWAN_SF7000
int sys_enter_es(void) { return drc_st.segtab[0]; }
#else
int sys_enter_es(void) { return 0; }
#endif
// the Z80's RAM, to compare two runs (sfswan: all 64 KiB)
#ifdef GGSWAN_SF7000
uint8_t *sys_ram(void) { return sf_ram; }
int sys_ram_size(void) { return 0x10000; }
#elif defined(GGSWAN_COLECO)
uint8_t *sys_ram(void) { return gg_ram; }
int sys_ram_size(void) { return 0x0400; }
#elif defined(GGSWAN_MSX)
// (msxswan: the 64 KiB of slot 3, put together: 0000h-DFFFh from its PSRAM
// bank, E000h-FFFFh the internal RAM)
uint8_t *sys_ram(void) {
    static uint8_t all[0x10000];
    memcpy(all, psram + MSX_RAM_BANK * 65536, 0xE000);
    memcpy(all + 0xE000, gg_ram, 0x2000);
    return all;
}
int sys_ram_size(void) { return 0x10000; }
#else
uint8_t *sys_ram(void) { return gg_ram; }
int sys_ram_size(void) { return 0x2000; }
#endif
uint32_t sys_digest(void) {
    uint32_t h = 2166136261u;
    // (once: msxswan's sys_ram puts the 64 KiB together at each call)
    const uint8_t *ram = sys_ram();
    int n = sys_ram_size();
    for (int i = 0; i < n; i++) h = (h ^ ram[i]) * 16777619u;
    for (int i = 0; i < 0x4000; i++) h = (h ^ gg_vram[i]) * 16777619u;
    for (int i = 0; i < 64; i++) h = (h ^ gg_cram[i]) * 16777619u;
    return h;
}
// (drcsys.py --flags-left: the digest without the work RAM, and SP)
uint32_t sys_digest_video(void) {
    uint32_t h = 2166136261u;
    for (int i = 0; i < 0x4000; i++) h = (h ^ gg_vram[i]) * 16777619u;
    for (int i = 0; i < 64; i++) h = (h ^ gg_cram[i]) * 16777619u;
    return h;
}
int sys_sp(void) { return z80.sp; }
uint8_t *sys_fb(void) { return &fb[0][0][0]; }
// the view's width (160; smsswan 224)
int sys_view_w(void) { return GG_VIEW_W; }
uint8_t *sys_iram(void) { return iram; }
// where the z80 structure is mirrored in the internal RAM (drc_rt.h)
int sys_z80_addr(void) { return HOST_Z80_ADDR; }
uint8_t *sys_psram(void) { return psram; }
uint8_t *sys_sram(void) { return sram; }
uint8_t *sys_ports(void) { return ports; }
uint32_t sys_code_version(void) { return code_version; }
uint32_t sys_stat(int i) { return i == 0 ? drc_stat_blocks : i == 1 ? drc_stat_flushes : i == 3 ? gg.coll_used : drc_stat_interp; }
int sys_pc(void) { return z80.pc; }

void sys_nolinks(int on) { drc_rt_set_no_links(on); }
// (drcsys.py --flags-all: the exits build all the flags, as before patch 524)
void sys_flags_all(int on) { drc_flags_all = on; drc_rt_set_no_links(drc_no_links); }
void sys_options(int no_trace, int no_inline) { drc_rt_options(no_trace, no_inline); }
