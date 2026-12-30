/**
 * ggswan - recompiler runtime (see drc_rt.c)
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
// smsswan: the WS colors of the Master System's 64 (IRAM, free: 128 bytes;
// filled by main.c video_init, used by the recompiler's CRAM routine)
#define WS_CRAM_TABLE 0xE600
#ifndef GGSWAN_DRC_RT_H_
#define GGSWAN_DRC_RT_H_

#include <stdint.h>
#include "../drc/drc.h"
#include "z80.h"

/// Segments of the linear ROM area where the code cache is executed
/// (DRC_CODE_BANKS banks of 64 KiB)...
#ifdef GGSWAN_MSX
// msxswan: the code cache in 6000h-AFFFh (five banks: Salamander's code
// takes some 264 KiB translated, more than four; the block table in
// B000h, where the others have the self-check copy, which msxswan has
// not: DRC_CHECK_BANK); in 4000h-5FFFh, the cartridge's ROM when it is a
// MegaROM of up to 128 KiB (MSX_LIN_SEG): all of its 8 KiB banks are
// seen at once there, none copied (main.c gg_platform_msx_bank8)
#define DRC_CODE_SEG 0x6000u
#define DRC_CODE_BANKS 5
#define DRC_CHECK_BANK 0
#define DRC_CODE_SEG_HI 0x60
#define MSX_LIN_SEG 0x4000u
#define MSX_LIN_BANKS 2
#else
#define DRC_CODE_SEG 0x4000u
#define DRC_CODE_BANKS 6
#define DRC_CHECK_BANK 1   // (the self-check copy after the table: drc_rt.c CHECK_SEG)
#define DRC_CODE_SEG_HI 0x40
#endif
#define DRC_STR_(x) #x
#define DRC_STR(x) DRC_STR_(x)
/// (the code segment's high byte, for the dispatcher's asm)
#define DRC_CODE_SEG_HI_S DRC_STR(DRC_CODE_SEG_HI)
/// (the banks the cache fills: all of them since patch 314, the state kept
/// is below the cache's banks, main.c ST_BANK; before, sgswan and cvswan
/// left the last one to it)
#define DRC_CACHE_BANKS DRC_CODE_BANKS
/// ... and the block table (the PSRAM bank after them; unsigned: past
/// 0x7FFF on a 16-bit int)
#define DRC_TABLE_SEG (DRC_CODE_SEG + DRC_CODE_BANKS * 0x1000u)
#define DRC_TABLE_SEG_S DRC_STR(DRC_TABLE_SEG_N)
#ifdef GGSWAN_MSX
#define DRC_TABLE_SEG_N 0xB000
#else
#define DRC_TABLE_SEG_N 0xA000
#endif

extern drc_state_t drc_st;
extern uint16_t drc_entry[2];
extern uint32_t drc_stat_blocks, drc_stat_flushes, drc_stat_interp, drc_stat_irq;
/// last instruction interpreted outside interrupts (RAM, not translatable)
extern uint16_t drc_last_interp_pc;
/// (patch 572) The instructions run as steps inside blocks (DRC_H_STEP),
/// the most frequent since the counts were cleared, and how many times:
/// a new one takes the place of the least frequent and goes on from its
/// count, so the counts of the rare ones are upper limits. PROFILER SAVE
/// writes them (main.c): which instruction it is that the console steps
/// through, where the simulator cannot be made to do the same.
#define DRC_STEP_PCS 8
extern uint16_t drc_step_pc[DRC_STEP_PCS], drc_step_n[DRC_STEP_PCS];
extern uint16_t drc_last_tr_pc;
extern uint32_t drc_stat_helper[5], drc_stat_dispatch, drc_stat_nolink;
/// diagnostics: do not link blocks
extern uint8_t drc_no_links;
/// diagnostics (set before drc_rt_init): none of patches 29-32 (line events
/// in the dispatcher, the fast reentry, rep movsb runs, rotate flags)
extern uint8_t drc_no_fast;
#ifdef GGSWAN_HOST
extern uint8_t drc_flags_all;
#endif
extern uint16_t drc_stat_op[16];   // helper calls by DRC_H_* (diagnostics)
extern uint16_t drc_stat_op_lines[16];   // ...and the WS lines they took
void drc_rt_rom_banks(uint16_t banks);   // after gg_init
/// diagnostics: run every block with the interpreter too, compare
extern uint8_t drc_check;
/// main.c: show a difference found by the self-check (does not return)
void drc_check_failed(uint16_t pc, const z80_t *before, const z80_t *drc,
                      const z80_t *ref, int16_t used, int16_t used_ref,
                      uint16_t sum_drc, uint16_t sum_ref);

/// bank: PSRAM bank behind linear segment DRC_CODE_SEG
void drc_rt_init(uint16_t bank);
/// diagnostics: blocks always back to the runtime (the stubs made again)
void drc_rt_set_no_links(uint8_t on);
/// the code cache's state, kept over a state brought back (main.c
/// state_load: the internal RAM it writes has the translator's variables
/// and the L0 cache as they were when the state was kept)
typedef struct {
    uint16_t top;
    uint8_t bank, victim;
    uint32_t blocks, flushes;
    uint8_t keys[4];
    uint8_t hle;     // (cvswan: the BIOS's native routines on)
} drc_keep_t;
void drc_keep_get(drc_keep_t *k);
void drc_keep_put(const drc_keep_t *k);
/// diagnostics: do not follow JP/JR in blocks, do not inline CALLs
void drc_rt_options(uint8_t no_trace, uint8_t no_inline);
/// set when slot 0 changes bank: links into it are no longer valid
extern uint8_t drc_flush_request;
#ifdef GGSWAN_COLECO
/// cvswan: BIOS entries done natively (on by default; the plugin's menu),
/// with the built-in BIOS only (drc_cv_bios_own: COLECO.ROM loaded)
extern uint8_t drc_cv_bios_own;
extern uint8_t drc_cv_hle;
void drc_rt_set_cv_hle(uint8_t on);
#endif
#ifdef GGSWAN_MSX
/// msxswan: C-BIOS entries done natively (on by default; the plugin's menu),
/// with the built-in C-BIOS only (drc_msx_bios_own: /NILESWAN/MSX.ROM loaded)
extern uint8_t drc_msx_bios_own;
/// where C-BIOS's RAM test starts (main.c, from the BIOS loaded; 0: not found)
extern uint16_t drc_msx_ramtest_at;
extern uint8_t drc_msx_hle;
/// msxswan: Konami SCC cartridges on the interpreter only (1; 0: translated,
/// reads of the SCC registers at 9800h-98FFh from translated code then
/// see the ROM bank instead)
extern uint8_t drc_msx_scc_interp;
void drc_rt_set_msx_hle(uint8_t on);
#endif
/// Profiler: what the plugin is doing now (sampled by an interrupt)
enum {
    PROF_OTHER = 0,   // main loop, frame timing
    PROF_CODE,        // translated code
    PROF_DISPATCH,    // dispatcher (C)
    PROF_HELPER,      // helpers: ports, memory writes (C)
    PROF_STEP,        // instructions interpreted inside blocks
    PROF_INTERP,      // interpreter (interrupts, RAM code, interpreter mode)
    PROF_TRANSLATE,   // translating blocks
    PROF_VIDEO,       // end of frame: scroll, sprites, colors
    PROF_IDLE,        // waiting: never faster than the Game Gear (not shown)
    PROF_COUNT
};
extern volatile uint8_t prof_phase;

/// main.c: IRAM address of the WS screen map of the Game Gear background
uint16_t ws_map1_iram(void);
uint16_t ws_map2_iram(void);
/// screen 2 entry of a background tile without priority: tile 1023, empty
/// (main.c clears it): the sprites show through
#define WS_PRIO_BLANK 0x21FF

/// main.c: put the RAM window back as Game Gear slot 2 needs it
void ws_ram_window_restore(void);
/// bytes of the internal RAM to the PSRAM bank `which` after the code cache's first (a state kept: main.c)
/// the PSRAM bank behind linear segment DRC_CODE_SEG (the code cache's first)
uint16_t drc_code_bank(void);
/// check the PSRAM banks of the recompiler (0: all right)
uint8_t drc_rt_test_banks(void);
/// Diagnostics: the same code timed in IRAM and in PSRAM (see drc_rt.c)
void drc_rt_bench(uint16_t *out);
#if !defined(GGSWAN_SMS) && !defined(GGSWAN_SG1000)
/// ggswan alone (the others have no room to spare): the long bench, what
/// the instructions of the translated code cost on the console (drc_rt.c)
#define DRC_BENCH_FULL 1
#define DRC_BENCH_MAX 192      // tests at most
#define DRC_BENCH_NAME 7       // a test's name, with its end
#define DRC_BENCH_N 2000       // turns of each test's loop
/// Runs every test; out[i]: the lines (256 cycles each) test i took.
/// Returns how many tests. Call before translating anything.
uint8_t drc_rt_bench_full(uint16_t *out);
/// Test i: its name (DRC_BENCH_NAME bytes at `name`), what its ES is, its
/// body's copies and bytes
void drc_rt_bench_test(uint8_t i, char *name, uint8_t *es, uint8_t *copies, uint8_t *len);
#endif
/// cycles left in the current run (for gg_cpu_left)
int32_t drc_cycles_left(void);
/// drc_enter: after the code returns, a line event handled at once (see
/// drc_rt.c); 1: run again from drc_entry
uint8_t drc_fast_reentry(void);
/// z80_run() equivalent using the recompiler
int32_t drc_z80_run(int32_t cycles);
#ifdef GGSWAN_MSX
// msxswan: PSRAM banks (64 KiB each) from GG_PSRAM_FIRST_BANK (0):
//   0: C-BIOS Main (32K) + Logo (16K) + TMS9918A VRAM (16K), read via ROM0
//   1: sg_video.inc tile slot tables (SG_TABLE_BANK)
//   2: MSX1 Main RAM 0000h-DFFFh (56K) + 8K FFh open bus (E000h-FFFFh), RAM window
//   3: Cartridge ROM (<= 64K direct, or 8x8K active window cache for MegaROMs), ROM1
//   4+: MegaROM backing store (> 64K, up to 512 KiB)
#define MSX_BIOS_BANK      0
#define MSX_RAM_BANK       2
#define MSX_CART_BANK      3
#define MSX_ROM_FIRST_BANK 4
/// the PSRAM bank behind linear segment MSX_LIN_SEG (main.c)
extern uint16_t msx_lin_bank;
#endif
#ifndef GGSWAN_SF7000
/// .dyn (main.c): translate the block at pc of bank now (1: it is there)
uint8_t drc_dyn_pre(uint16_t pc, uint8_t bank);
#if DRC_CHECK_BANK
/// (patch 556) the .dyn's blocks that wait to be translated in play: n of
/// them, i done; add k records of 3 bytes; translate the next (1: more wait)
extern uint16_t drc_dynq_n, drc_dynq_i, drc_dynq_sp;
// (patch 566) how many of the translated blocks the list's steps have
// seen, each once: the .dyn's own among those translated since the start
// (main.c keeps dyn_save's count with it; drc_dynq_reset: an empty list)
extern uint16_t drc_dynq_there;
void drc_dynq_reset(void);
void drc_dynq_saved(void);
void drc_dynq_add(const uint8_t *b, uint16_t k);
uint8_t drc_dynq_step(void);
#endif
/// .dyn: the translated blocks put in the order they were translated (how
/// many), those the file has marked, then the others listed from *pos on
/// (3 bytes each)
void drc_dyn_begin(void);
uint16_t drc_dyn_sort(void);
void drc_dyn_mark(uint16_t pc, uint8_t bank);
uint16_t drc_dyn_list(uint16_t *pos, uint8_t *out, uint16_t max);
#endif
#ifdef GGSWAN_SF7000
/// sfswan: the PSRAM banks before the code's (main.c has the whole list):
/// the SF-7000's RAM, the screen's tables with the VRAM in the last 16 KiB,
/// the disk. And the two maps of the code translated (drc.c: FLAT): a byte
/// for each 16 bytes of the Z80's memory in the internal RAM, where the
/// other builds have the work RAM (what translated code looks at before a
/// write), and a bit for each byte in the tables' bank (what the C side
/// looks at when that says "maybe")
#define SF_RAM_BANK 0
#define SF_VRAM_BANK 1
#define SF_DISK_BANK 2
#define SF_SYS_BANK 5
#define SF_BANKS 8
#define SF_CBITS_OFF 0x4000
// (and the bytes of code a program was seen to write: a bit each in the
// tables' bank, a byte for each 256 in the internal RAM)
#define SF_SMCBITS_OFF 0x6000
#ifdef GGSWAN_ZX
// zxswan: 4000h-9FFFh are the picture's 768 tiles: the code map, a byte
// for each 64 (drc.h SF_CMAP_SHIFT), at FA00h, the written code's pages
// at D900h (sg_video.inc's places: not in this build)
#define SF_CMAP_ADDR 0xFA00
#define SF_SMC_PAGE_ADDR 0xD900
// (and the translator's buffer, drc_rt.c BUF_ADDR: main.c's state code
// copies its pieces through the first 512 bytes of it, patch 575)
#define ZX_ST_BUF_ADDR 0xC000
#else
#define SF_CMAP_ADDR 0x8000
#define SF_SMC_PAGE_ADDR 0x9000
#endif
#endif

/// Run translated code at DRC_CODE_SEG:offset (drc_asm.s)
void drc_enter(uint16_t offset);
/// a helper called from translated code (stub HCALL)
void drc_helper_direct(void);

#ifdef GGSWAN_HOST
#ifdef GGSWAN_SG1000
// (sgswan: C000h is the translation buffer; the mirrors where the device
// keeps the ROM's first KiB, an array of its own on the PC)
#define HOST_Z80_ADDR 0xEC00
#define HOST_VDP_ADDR 0xEC40
#define HOST_ST_ADDR  0xED00
#define HOST_ST_END   0xEF80   // (drcsys.py's x86 stack is at EFFCh)
#else
#define HOST_Z80_ADDR 0xC000
// (the PC tests' mirrors in IRAM: z80 at C000h, the VDP's registers after
// it, the state from C100h up to the log of deferred VRAM writes, main.c
// LOG_A, at C400h)
#define HOST_VDP_ADDR 0xC040
#define HOST_ST_ADDR  0xC100
#define HOST_ST_END   0xC400
#endif
void host_code_changed(void);
void host_miss(int evict);
void host_step(uint16_t pc);
void host_lookup_fail(uint16_t pc, uint8_t bank, uint16_t h, uint16_t off, uint16_t tpc, uint8_t tbank);
void host_trace(uint16_t pc, uint8_t b, uint16_t hl);
void host_translated(uint16_t pc, uint16_t len, uint16_t n);
#endif

#endif
