/**
 * ggswan - Game Gear emulator for the WonderSwan (nileswan)
 * Z80 -> V30MZ (x86, 16-bit) dynamic recompiler: the translator.
 *
 * The translator itself is portable C (it only writes bytes into a
 * buffer), so it can be tested on a PC: host/drctest.py runs the
 * generated code in an x86 emulator and compares it with the interpreter.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Register mapping inside translated code:
 *   AL = A   AH = F (when "materialized")   CX = BC   DX = DE   BX = HL
 *   BP = SP  SI, DI, ES = scratch           DS = SS = 0 (IRAM)
 * IX, IY, the shadow registers etc. stay in the z80_t structure.
 *
 * Z80 flags S, Z, H, P/V and C sit at the same bit positions as x86
 * SF, ZF, AF, PF and CF in AH after LAHF; the translator keeps the flags
 * of the last flag-setting instruction in the x86 FLAGS register and only
 * writes them to AH when something needs them there (block exits, PUSH AF,
 * x86 instructions that would destroy them).
 *
 * Block linking: an exit to a constant address that stays valid (same
 * 16 KiB slot, or slot 0, and no mapper change possible in the block) ends
 * with "JG L; JMP exit; L: JMP exit" and stores L in drc_state.link; the
 * runtime then points the JMP at L to the next block, so translated code
 * runs from block to block until its cycles run out.
 *
 * Memory: Z80 address X is ES:X with ES = segtab[X >> 13] (each segment is
 * pre-adjusted so that the offset is X itself; 8 KiB steps so that the RAM
 * mirror at E000-FFFF works too). Work RAM (C000-DFFF) is also reachable as
 * DS:[X + ram_delta].
 */

#ifndef GGSWAN_DRC_H_
#define GGSWAN_DRC_H_

#ifdef GGSWAN_SMS
// (smsswan: 32 name table rows with 224 lines; the queue shorter, so that
// drc_state_t still fits its 512 bytes)
#define DRC_PSG_Q 168
#define DRC_NT_ROWS 32
#else
#define DRC_PSG_Q 184  // PSG writes queued by the recompiled code (<= 255)
#define DRC_NT_ROWS 28
#endif

#include <stdint.h>

/// Runtime state shared by translated code and the dispatcher (in IRAM).
// (64 since patch 138: a road with a scroll value on every line, Super
// Monaco GP's, had its edges in steps of 4 pixels with 24)
#define DRC_MAX_SPLITS 64

typedef struct {
    uint16_t segtab[8];   // ES value for each 8 KiB of the Z80 address space
    int16_t cycles;       // cycles left; blocks subtract their cycles
    uint8_t op;           // helper operation (DRC_H_*)
    uint8_t val;          // helper value (byte in / out)
    uint16_t arg;         // helper argument (address or port)
    uint16_t resume;      // where to continue the block after a helper
    uint8_t reason;       // 0: the block exited, 1: it wants a helper
    uint8_t ic;           // written (never read) by the unlinked exit of a
                          // DYN exit with an inline cache: marks it (drc.c)
    uint16_t link;        // set by every exit: offset of a JMP the runtime
                          // may point at the next block (0: none)
    uint8_t keys[4];      // [0]: 8 if cartridge RAM is at 8000h; [1..3]: the
                          // ROM bank of each slot (block table keys)
    uint16_t table_seg;   // segment of the block table
    uint8_t nolink;       // diagnostics: never jump between blocks
    uint8_t pad2;         // sfswan: the helper's routine leaves the block (code
                          // was written: drc.c flat_pc, drc_rt.c)
    uint16_t nt_base;     // VRAM name table and sprite table: writes there
    uint16_t sat_base;    // need more than the byte stored (see drc_rt.c)
    uint8_t map_top;      // platform's screen map state (main.c)
    uint8_t sprites_dirty;
    uint16_t far_off;     // DYN: far jump to a block in another code bank
    uint16_t far_seg;
    uint16_t cur_seg;     // code segment of the last exit (set by the stubs)
    uint16_t l0_slot;     // DYN: L0 entry being filled
    uint8_t ram_fail;     // a block in RAM found its code changed
    uint8_t hs_last;      // main.c: VDP register 8 value of the last scroll
                          // split recorded (an equal write changes nothing)
    uint16_t nt_rows[2 * DRC_NT_ROWS]; // main.c: for each Game Gear name table row, the
                          // byte offset of its first and (at 28 +) second
                          // row in the WS screen map, FFFFh: none
    // the line routine at the block exits (drc_rt.c, LINE stub):
    uint8_t fl_off;       // nonzero: not now (diagnostics, self-check, the
                          // per-line test mode, a helper stopped the run)
    uint8_t fast38_bank;  // block table key of the block at 0038h
    int16_t left_base;    // z80.cycles - the run's start in drc_st.cycles
    uint16_t fast38[2];   // the block at 0038h: offset, segment (0: none)
    // main.c: the horizontal scroll splits recorded in this frame (here so
    // that the VDP control routine can record them)
    uint8_t rec_n;
    uint8_t map_val[2];   // smsswan Codemasters: last bank written to slot 1 / 2
#ifdef GGSWAN_MSX
    uint8_t msx_keys[8];     // bank key per 8 KiB page (0 BIOS, 1..64 cart, FD empty, FF RAM;
                             // the first two with MSX_LOW_KEY while SP is in low RAM)
    uint8_t msx_ppi_a;       // mirror of msx.ppi_a (inline IN A,(A8h))
    uint8_t msx_ppi_c;       // mirror of msx.ppi_c (inline OUT (AAh), IN A,(A9h/AAh))
    uint8_t msx_psg_idx;     // mirror of msx.psg_idx (inline OUT (A0h), OUT (A1h))
    uint8_t msx_key_row[11]; // mirror of msx.key_row[0..10] (inline IN A,(A9h))
    uint8_t msx_psg_reg[14]; // mirror of msx.psg_reg[0..13] (skip unchanged OUT (A1h), inline IN (A2h))
    uint8_t msx_joy_in;      // precomputed Joystick 1 byte (R14 when R15 bit 6 == 0)
    uint8_t msx_psg_r15;     // mirror of msx.psg_reg[15] (joy select & R15 readback)
    uint8_t rec_pad[8];      // 8+1+1+1+11+14+1+1+8 = 46 bytes (exact struct offsets preserved)
                             // ([0]: the block's page, a write helper; [2]: the key of
                             // the blocks in RAM for DYN, MSX_RAM_KEY_PAD; [4-7]: the
                             // MegaROM registers, map_pend)
#else
    uint8_t rec_pad[46];  // (the lists were here, 24 entries each: now at
                          // the end; the offsets after them, which the PC
                          // tools know, stay where they were)
                          // (cvswan: rec_pad[0..1], the block's cycles up to
                          // a VDP control write or a step, taken off when an
                          // NMI ends the block there; not the helper's
                          // resume, which the HELPER routine overwrites)
#endif
    uint16_t nt_flags[8]; // name table routine: WS bits for the Game Gear
                          // entry bits 9-11 (h flip, v flip, palette)
    uint8_t vram_class[65]; // main.c: for each 256-byte VRAM page, bit 0:
                          // in the name table, bit 1: the sprite table;
                          // bit 3: the write goes to the log (main.c:
                          // deferred VRAM writes, see there); bit 4: [64],
                          // past the end (a run that wraps)
    uint8_t defer;        // main.c: VRAM writes deferred (not with X4)
    uint16_t log_top;     // main.c: the log being filled (IRAM): end,
    uint16_t log_end;     // limit, last entry (0: none); entries of VRAM
    uint16_t log_last;    // address (word), length (byte), the bytes
    uint16_t psg_n;       // main.c: PSG writes queued by OUT (n),A (ports
    uint8_t psg_q[DRC_PSG_Q];   // 40-7F), written at the end of the frame
    uint8_t keys_in[2];   // drc_rt.c: IN from port 00h (Start) and DCh (the
                          // joypad), as z80_in: the keys change between frames
    uint8_t rom_mask;     // drc_rt.c: ROM banks - 1 (a power of 2), for the
    uint8_t map_pend;     // mapper routines; bits 2, 3: FFFE, FFFF written by
                          // them, the C side (gg.mapper, gg_slot) not yet
    uint16_t diag_fg;     // diagnostics: at the last scroll split recorded,
    int16_t diag_left;    // frame_given (low word) and the cycles left
    uint16_t log_next;    // the class routine (drc.c): the VRAM address that
                          // joins the last log entry, which it made and is
                          // the top one (FFFFh: none; anything else that
                          // changes the log sets it)
    uint8_t prio_on;      // main.c: screen 2 holds the background tiles with
                          // priority (in front of the sprites): the NT
                          // routine writes them there too (0: the borders'
                          // mask and diagnostics)
    uint8_t rec_line[DRC_MAX_SPLITS], rec_val[DRC_MAX_SPLITS];   // (rec_n)
#ifdef GGSWAN_COLECO
    // drc_rt.c: the controllers' mode (gg.cv_ctrl_mode: 0 keypad, OUT 80h-
    // 9Fh; 1 joystick, OUT C0h-DFh; cv_ctrl_hi always 0, a word for SI)
    // and what IN from controller 1 (E0h-FFh, A1 = 0) gives in each, made
    // at the run's start: the translated code's OUT and IN there, no helper
    uint8_t cv_ctrl, cv_ctrl_hi;
    uint8_t cv_in[2];
#endif
#ifndef GGSWAN_SG1000
    // main.c: the 32 colors as the game last wrote them, as WS colors
    // (----RRRRGGGGBBBB), and whether any was written since the last frame
    // presented. CRAM writes go here (gg_platform_cram_write, drc_rt.c's
    // put_cram, the OUTI routine of drc.c), not to the WS's palettes: those
    // get them with the frame they belong to (main.c: pal_present)
    uint16_t pal[32];
    uint8_t pal_dirty;
    // main.c, patch 550: the name table's writes go to the log too (its
    // pages get the tiles' class), to the WS map with the frame presented;
    // and the entries the run routine changed since the last frame (what
    // turns that on)
    uint8_t nt_defer;
    uint16_t nt_chg;
#endif
} drc_state_t;

// sgswan, cvswan (patch 518), in drc_state_t's rec_pad: [8] is 1 once the
// status' sprite bits are worked out at every frame (gg.coll_used:
// drc_rt.c keeps it), 2 while they are not and [10..21] hold the places
// that a routine reading the status returned to and that are known not to
// look at them (six, the same one in those not yet used), 0 before the
// first
#define DRC_ST_WANT_PAD 8
#define DRC_ST_OK_PAD   10
#define DRC_ST_OK_N     6

/// Helper operations: generated code sets drc_state.op (and arg/val),
/// then calls the helper routine. The helper routine stores AX, CX, DX,
/// BX, BP into the z80_t structure, runs drc_helper(), reloads them.
enum {
    DRC_H_WRITE = 1,   // write val to Z80 address arg
    DRC_H_OUT,         // OUT (arg), val
    DRC_H_IN,          // val = IN (arg)
    DRC_H_STEP,        // interpret val instructions from arg (no jumps);
                       // the helper subtracts their cycles
    DRC_H_OUTI_RUN,    // val OUTIs (OUTD: DRC_H_OUTD_RUN) left by the run
    DRC_H_OUTD_RUN,    // routine (not VRAM): z80 registers in and out
    DRC_H_WRITE_MAP,   // write to a mapper register that changes neither
                       // slot 0 nor the slot of the block: it may go on
    DRC_H_SYNC,        // write the deferred tile writes now, stop deferring
    DRC_H_PSG,         // the queue of PSG writes is full: write them
    DRC_H_VWAIT,       // a loop polling the V counter (IN A,(7Eh) / CP n /
                       // JR cc back; arg: n, cc << 8): the iterations that
                       // change nothing, at once (drc_rt.c, vwait)
#ifdef GGSWAN_COLECO
    DRC_H_CV_BANK,     // MegaCart bank switch read at FFC0h-FFFFh
                       // (arg: Z80 address, val: byte read)
    DRC_H_CV_HLE,      // a ColecoVision BIOS entry done natively (arg: its
                       // Z80 address; the helper sets z80.pc, drc_rt.c)
#endif
#if defined(GGSWAN_SG1000) && !defined(GGSWAN_MSX) && !defined(GGSWAN_SF7000) && !defined(GGSWAN_SG_STAT_EAGER)
    DRC_H_SG_STAT,     // (patch 518) code that reads the TMS9918A's status
                       // for its caller is about to: does the code at arg
                       // look at the sprites' bits, or the callers it
                       // hands the status on to? arg: where the reading
                       // routine returns to, a place not known yet, its
                       // address still on the stack (val 0), or the place
                       // after the read (val 1). (drc.c, emit_stat_ask;
                       // gg.c, sg_status_unused_now)
#endif
#ifdef GGSWAN_MSX
    DRC_H_MSX_HLE,     // a C-BIOS entry done natively (arg: Z80 entry address)
#endif
#ifdef GGSWAN_SF7000
    DRC_H_SF_FDC,      // Disk BASIC's sector loop (IN A,(E0h) / RLCA / JR NC /
                       // AND E / RET Z / INI / JR NZ) at its head: the turns
                       // that only move the sector's bytes, at once
#endif
};

#ifdef GGSWAN_COLECO
/// cvswan: the BIOS entries (public jump table) done natively (inline V30MZ
/// x86 in drc.c or C helper in cv_hle.inc) instead of Z80 code: 0 for others
static inline uint8_t cv_hle_entry(uint16_t pc) {
    // WR_SPR_NM_TBL, TEST_SIGNAL, TIME_MGR, READ_REGISTER, RAND_GEN
    return pc == 0x1FC4 || pc == 0x1FD0 || pc == 0x1FD3 || pc == 0x1FDC || pc == 0x1FFD;
}
#endif
#ifdef GGSWAN_MSX
/// msxswan: C-BIOS entries (public jump table) done natively in ws/msx_hle.inc
/// when Page 0 maps Slot 0 C-BIOS.
static inline uint8_t msx_hle_entry(uint16_t pc) {
    return pc == 0x004A || pc == 0x004D || pc == 0x0056 || pc == 0x0059
        || pc == 0x005C || pc == 0x00D5 || pc == 0x00D8 || pc == 0x0141;
}
// (drc_env_t msx_map_lin: the mappers whose bank registers the generated
// code writes; drc_rt.c drc_map_sync writes them again in C)
#define MSX_LIN_SCC     1   // 5000h/7000h/9000h/B000h: pages 2-5
#define MSX_LIN_KONAMI  2   // 6000h/8000h/A000h (their 8 KiB): pages 3-5
#define MSX_LIN_ASCII8  3   // 6000h/6800h/7000h/7800h: pages 2-5
#define MSX_LIN_ASCII16 4   // 6000h/7000h (2 KiB each): pages 2-3, 4-5
#define MSX_TMP_ADDR 0xDA00   // 256-byte free IRAM staging buffer for low-RAM OUTI burst
/*
 * msxswan, SP in low RAM (drc_rt.c msx_low_set): the stack of C-BIOS and of
 * the ROM games is in E000h-FFFFh (IRAM, [bp - 6000h]); SDCC's homebrew put
 * it in C000h-DFFFh (L'Abbaye des Morts: C59Bh-C615h), where each
 * instruction was interpreted. With SP in MSX_LOW_LO..MSX_LOW_HI and page 6
 * RAM, the blocks are made for it: their stack at 1000h:SP (the RAM
 * window), their keys with MSX_LOW_KEY (the BIOS's and the cartridge's,
 * below MSX_LOW_KEYS), so that they are found, linked and reached by DYN
 * only while SP is there. (32 bytes from each end: a few PUSHes or POPs
 * go on in the same block before SP is looked at again.)
 */
#define MSX_LOW_KEY  0x80
#define MSX_LOW_KEYS 0x7D     // keys below it get MSX_LOW_KEY (the flagged ones stay below FDh)
#define MSX_LOW_LO   0xC020u
#define MSX_LOW_HI   0xDFEEu
#define MSX_SP_LOW(sp) ((uint16_t) ((sp) - MSX_LOW_LO) <= (uint16_t) (MSX_LOW_HI - MSX_LOW_LO))
#define MSX_RAM_KEY_PAD 2     // rec_pad[2]: the key DYN gives RAM code (FEh; FDh: none)
/*
 * msxswan, SP anywhere else (patch 595): a table in the cartridge read
 * with POPs. L'Abbaye des Morts' music does LD SP,HL / POP DE ... for
 * each of its three voices every frame, some 190 instructions with SP in
 * the ROM that were the interpreter's, one at a time (drc_rt.c,
 * SP_OUT_ON). A block whose key has MSX_ANY_KEY is made for a stack that
 * may be anywhere: its POPs read through the pages' segments, as LD
 * A,(HL) does, and it holds nothing that writes through SP or takes a
 * return address from it (PUSH, CALL, RET, RST, EX (SP),HL), no port and
 * no repeat: it ends before those, which stay the interpreter's (drc.c
 * any_holds). Such a block is right whatever SP is, only slower, so any
 * exit may be linked to one. Its own exits, and the "SP elsewhere" side
 * of an SP load in an ordinary block, tell the runtime to look for one
 * (drc_state_t rec_pad[MSX_ANY_PAD] = 1: drc.c exit_x); an SP load in
 * one goes back to the blocks it was reached from when SP is theirs
 * again (sp_loaded_exit). Only the C dispatcher finds them: the look-ups
 * in assembly compare with msx_keys, which never have the bit. For
 * cartridges whose keys stay below MSX_ANY_KEYS (59 banks of 8 KiB).
 */
#define MSX_ANY_KEY  0x40
#define MSX_ANY_KEYS 0x3D
#define MSX_ANY_PAD  3        // rec_pad[3]: 1 = the exit taken asks for such a block
#endif

typedef struct {
    uint16_t z80_addr;     // IRAM address of the z80_t structure
    uint16_t state_addr;   // IRAM address of the drc_state_t structure
    uint16_t exit_off;     // code-segment offset of the exit routine
    uint16_t exit_lnk_off; // the exits' short form (0: none): call there, dw
    uint16_t exit_nl_off;  // target after it; lnk: link = the jump 8 bytes
                           // before the dw, nl: link = 0 (drc.c exit_const)
    uint16_t helper_off;   // code-segment offset of the helper routine
    int16_t ram_delta;     // IRAM address - Z80 address, for C000-DFFF
    uint16_t dyn_off;      // offset of the routine that looks up the block
                           // at z80.pc itself (0: exits go to exit_off)
    uint16_t dyn_fast_off; // fast L0-only entry in put_dyn (SI = pc, cycles > 0)
    uint16_t vdp_addr;     // IRAM address of gg.vdp (gg_vdp_t), for the fast
                           // VRAM write path (0: always the helper)
    uint16_t vram_addr;    // IRAM address of the Game Gear VRAM
    uint16_t nt_stub_off;  // routine updating the screen map after a name
                           // table write (SI = VRAM address written)
    uint16_t nt_run_off;   // batch name table run (ES:BX src, SI va, DI k; CF=1 fallback)
    uint16_t outi_off;     // routine for runs of OUTI (drc_emit_run_stub),
                           // OUTD's at outi_off + DRC_OUTD_DELTA
    uint16_t ctl_off;      // routine for OUT (BFh),A (drc_emit_ctl_stub; 0: helper)
    uint16_t ram_blocks;   // translate code in work RAM too (runtime)
    uint16_t cram_off;     // routine for a byte to CRAM (val; 0: the helper)
    uint16_t cls_off;      // routine for a VRAM byte outside tile data (0: inline)
    uint8_t pad_in;        // IN from 00h and C0h-FFh: drc_state_t keys_in (0: helper)
    uint16_t vcnt_off;     // routine for IN A,(7Eh) (drc_emit_vcnt_stub; 0: helper)
    uint16_t zxfb_off;     // zxswan: routine for a read of the floating bus (drc_rt.c put_zxfb; 0: helper)
    uint16_t map1_off;     // routines for a bank change of slot 1 (FFFE) and
    uint16_t map2_off;     // slot 2 (FFFF), [val] the bank (0: the helper)
    uint8_t psg_queue;     // OUT (n),A to the PSG: queued in drc_state_t
    uint8_t no_trace;      // diagnostics: do not follow JP nn / JR e in a block
    uint8_t no_inline;     // diagnostics: do not inline CALLed routines
    uint8_t no_fast;       // diagnostics: no rep movsb runs, all flags built
                           // by rotates and shifts (patches 31-32 off)
    uint8_t flag_need;     // an exit to a constant address builds only the
                           // flags the code there reads before it writes
                           // them (patch 524; 0: all of them, as before)
    uint8_t codemasters;   // smsswan: Codemasters mapper (banks at 0/4000/8000h)
#ifdef GGSWAN_COLECO
    uint8_t cv_megacart;   // cvswan: MegaCart (> 32 KiB, banked at C000h-FFFFh)
    uint8_t cv_hle;        // cvswan: the BIOS entries of cv_hle_entry() done natively
    uint16_t cv_writer;    // ...and, inside the built-in BIOS's WRITER, where it
                           // takes an object from the write queue (0: not found
                           // as expected; drc_rt.c cv_writer_find, cv_hle.inc)
#endif
    uint16_t ldi_off;      // routine for runs of LDI (drc_emit_ldi_stub),
                           // LDD's at ldi_off + DRC_LDD_DELTA (0: interpreted)
    // a block already translated starts at pc (in pc's slot, its current
    // bank): a long block stops there and links to it (NULL: never)
    uint8_t (*known_start)(uint16_t pc);
    // routine for OUTI / OUTI / DEC L x 4 repeated (drc_emit_pairs_stub;
    // 0: each instruction as usual)
    uint16_t pairs_off;
    // routine for two OUTIs that write one name table entry
    // (drc_emit_ntw_stub; 0: none), and for OUTI / OUT (BEh),A
    uint16_t ntw_off;
    uint16_t ntwa_off;
    // the OUTI routine's entry for one OUTI alone (0: none)
    uint16_t outi1_off;
    // routine for OUTI x 3 / OUT (BEh),A: a tile row of three planes and
    // a fourth from A (drc_emit_trow_stub; 0: none)
    uint16_t trow_off;
    // routine for IN A,(7Eh) / CP n / JR cc back (drc_emit_vwait_stub; 0: helper)
    uint16_t vwait_off;
#ifdef GGSWAN_SG1000
    // sgswan: the TMS9918A's ports (drc_emit_sg_stubs; 0: the helper).
    // sg_vdp: IRAM address of gg.vdp (vdp_addr is 0: none of the Game
    // Gear's routines)
    uint16_t sg_vdp;
    uint16_t sg_out_off;   // a byte to the data port (AL)
    uint16_t sg_in_off;    // a byte from the data port (AL)
    uint16_t sg_st_off;    // the status (AL)
    uint16_t sg_ctl_off;   // a byte to the control port (AL; CF = 1: a
                           // register, the caller uses the helper)
    uint16_t sg_out_run_off;  // bulk VRAM copy (BX src, DI k 1..255; CF=1 fallback)
    uint16_t sg_fill_run_off; // bulk VRAM fill (AL byte, DI k 1..255; CF=1 fallback)
#ifdef GGSWAN_MSX
    // msxswan: VRAM read segment (ROM0 = 2000h on WS, 1000h on PC) and
    // PSRAM banks for the RAM window switch on write (msx_vbank FFFFh: direct)
    uint16_t msx_vseg, msx_vbank, msx_rbank;
    uint16_t msx_tmp_addr; // 256-byte IRAM staging buffer (MSX_TMP_ADDR) for low-RAM OUTI burst
    uint8_t msx_hle;       // C-BIOS HLE active for current translation (Page 0 = Slot 0 BIOS)
    uint8_t msx_map_lin;   // MSX_LIN_*: a MegaROM of up to 128 KiB, banks a power of 2: its bank registers in the generated code (drc.c write_const)
    uint8_t msx_bank_mask; // its banks - 1
    uint16_t msx_bank_base; // the segment of its bank 0 (MSX_LIN_SEG, or 3000h: ROM1)
    uint8_t msx_low;       // a block for SP in low RAM (MSX_LOW_KEY on its key):
                           // its stack at 1000h:SP (drc.c stack_write)
    uint8_t sp_any;        // a block for SP anywhere (MSX_ANY_KEY on its key)
    uint8_t any_on;        // the cartridge has them: an SP load that leaves
                           // SP elsewhere goes on in one (drc.c sp_loaded_exit)
#endif
#endif
#ifdef GGSWAN_SF7000
    // sfswan (the SF-7000: see FLAT in drc.c): all of the Z80's memory
    // RAM in one segment, which ES holds; cmap: the internal RAM address
    // of the code map (a byte for each 16 of the memory, not 0: a block
    // was translated from there); mark: called for every instruction of
    // a block translated (its address and length)
    uint8_t flat;
    uint16_t cmap;
    void (*mark)(uint16_t pc, uint16_t len);
    // (is a byte of this instruction one the program writes? see drc.c)
    uint8_t (*smc)(uint16_t pc, uint16_t len);
    // (its VRAM: the segment it is read through; the PSRAM banks of the
    // VRAM and of the memory, for the RAM window: a write to the VRAM
    // moves it; sf_vbank FFFFh: no banks, the read segment is written)
    uint16_t sf_vseg, sf_vbank, sf_rbank;
#endif
    // Memory map and port parameters (0 = GG/SMS/SG defaults: RAM C000h-DFFFh,
    // 8 KiB linear, read window C000h-FFFFh, segtab[8] at state.segtab,
    // PSG 40h-7Fh, TMS9918A 80h-BFh)
    uint16_t ram_base;      // 0 -> 0xC000; CV: 0x6000
    uint16_t ram_win_size;  // 0 -> 0x2000; CV: 0x2000
    uint16_t ram_read_win;  // 0 -> 0x4000; CV: 0x2000
    uint16_t ram_mask;      // 0 -> 0x1FFF; CV: 0x03FF
    uint16_t ram_iram;      // IRAM address of gg_ram[0] (0x8000)
    uint16_t segtab_addr;   // 0 -> state.segtab; CV: 0x8800 (cv_segtab[64])
    uint8_t segtab_1k;      // 0: 8x8 KiB (rol 4, 0Eh); 1: 64x1 KiB (rol 7, 7Eh)
    uint8_t rom_wr_ignore;  // 1: constant writes outside work RAM ignored (CV)
    uint8_t psg_lo, psg_hi; // 0 -> 0x40..0x7F; CV: 0xE0..0xFF
    uint8_t vdp_pmask;      // 0 -> 0xC0; CV: 0xE0
    uint8_t vdp_pval;       // 0 -> 0x80; CV: 0xA0
    // (patch 555)
    uint16_t exit_c_off;   // the exits' common part itself, the registers
                           // stored and back to the runtime with nothing
                           // of the line routine (0: none; the RAM blocks'
                           // changed-code exit goes there)
    uint16_t ctl2_off;     // the routine of OUT (BFh),A past its test of
                           // the first byte (0: none): the second byte's
                           // entry, the first byte is done in the block
} drc_env_t;

#define DRC_OUTD_DELTA 0xD30   // (after the other routines: OUTI's has the room up to LDI's)
#if defined(GGSWAN_MSX)
#define DRC_LDD_DELTA 0xF0   // (the low RAM path of LDI's)
#elif defined(GGSWAN_SG1000)
#define DRC_LDD_DELTA 0xC0
#else
#define DRC_LDD_DELTA 0x110
#endif

typedef struct {
    uint16_t length;       // bytes of x86 code written
    uint16_t z80_instr;    // Z80 instructions translated
    uint16_t z80_end;      // address after the last translated instruction
    uint16_t entry;        // where the block starts in it (0, or 4: see drc.c sp_fast)
} drc_result_t;

/// Translate the block at Z80 address pc. The code is written to out,
/// which will be placed at code-segment offset out_off. Returns false if
/// the first instruction can not be translated (the caller interprets it).
/// Write the routine for runs of OUTI (dec = 0) or OUTD; returns its length
uint16_t drc_emit_cls_stub(const drc_env_t *env, uint8_t *out, uint16_t out_off);
/// (*one, if not null: the offset of the entry for one OUTI alone)
uint16_t drc_emit_run_stub(const drc_env_t *env, uint8_t *out, uint16_t out_off, uint8_t dec, uint16_t *one);

/// Write the routine for runs of LDI (dec = 0) or LDD; returns its length
uint16_t drc_emit_ldi_stub(const drc_env_t *env, uint8_t *out, uint16_t out_off, uint8_t dec);

/// Write the routine for OUT (BFh),A; returns its length
uint16_t drc_emit_ctl_stub(const drc_env_t *env, uint8_t *out, uint16_t out_off);
extern uint16_t drc_ctl_second;   // (set by it: its second-byte part's offset)
#ifdef GGSWAN_SG1000
// sgswan (ws/sg_video.inc, and the routine for the TMS9918A's data port): what was written to the VRAM since the last frame shown: a
// byte for 16 bytes of VRAM, a byte for 512 of them, a byte for all
#define SG_VRAM_SEG 0x1000
#define SG_VRAM_OFF 0xC000
#define SG_DIRTY_ADDR 0xFA00   // [1024]
// sfswan's code map (drc.c FLAT, drc_rt.c): a byte for each 16 bytes of the
// Z80's memory (4 KiB at 8000h); zxswan: each 64 (1 KiB at FA00h: 4000h-
// 9FFFh are the Spectrum's picture, 768 tiles)
#define SG_PAGE_ADDR 0xD900    // [32]
#define SG_ANY_ADDR 0xD920
/// sgswan: the routines for the TMS9918A's ports (see drc_env_t), at[0..5]
/// their offsets: data out, data in, status, control, bulk copy, bulk fill.
/// Returns the length.
uint16_t drc_emit_sg_stubs(const drc_env_t *e, uint8_t *out, uint16_t out_off, uint16_t *at);
#endif
// (sfswan's code map: a byte for each 16 bytes, zxswan's each 64)
#ifdef GGSWAN_ZX
#define SF_CMAP_SHIFT 6
// zxswan: the picture's cells to make again (a byte each, 768) and the
// byte saying there is one (ws/zx_video.inc; drc.c flat_write marks them)
#define ZX_DIRTY_ADDR 0xDA00
#define ZX_ANY_ADDR 0xDEE0
// (patch 590) the LDI routine's run into the picture, a routine of its own
// in every code bank (drc.c drc_emit_zx_ldpic): after the floating bus's
// (drc_rt.c STUB_ZXFB, 0920h, B6h bytes), where the SG-1000's routine for
// the VDP's control port would go on - no zxswan block calls that one
#define DRC_ZX_LDPIC 0x09D8
uint16_t drc_emit_zx_ldpic(const drc_env_t *e, uint8_t *out, uint16_t out_off);
// the keyboard's value for each A8-A15 (port FEh, bits 0-4 and 5, 7: main.c
// zx_keys_table, once a frame; drc.c IN A,(n))
#define ZX_KEYTAB_ADDR 0xDF00
#else
#define SF_CMAP_SHIFT 4
#endif
uint16_t drc_emit_vcnt_stub(const drc_env_t *env, uint8_t *out, uint16_t out_off);
uint16_t drc_emit_vwait_stub(const drc_env_t *env, uint8_t *out, uint16_t out_off);

/// Write the routine for OUTI / OUTI / DEC L x 4 repeated (entry at +
/// DRC_PAIRS_ENTRY); returns its length
#define DRC_PAIRS_ENTRY 3
uint16_t drc_emit_pairs_stub(const drc_env_t *env, uint8_t *out, uint16_t out_off);
/// the routine for OUTI / OUTI writing a whole name table entry; returns
/// its length
/// (entered at out_off + DRC_NTW_ENTRY; *entry_a: the offset of the entry
/// for OUTI / OUT (BEh),A)
#define DRC_NTW_ENTRY 2
uint16_t drc_emit_ntw_stub(const drc_env_t *env, uint8_t *out, uint16_t out_off, uint16_t *entry_a);
/// the routine for OUTI x 3 / OUT (BEh),A (entered at out_off +
/// DRC_TROW_ENTRY); returns its length
#define DRC_TROW_ENTRY 2
uint16_t drc_emit_trow_stub(const drc_env_t *env, uint8_t *out, uint16_t out_off);

/// SP to translate for, when not 0 (else z80.sp): the .dyn's blocks,
/// translated before the game runs (see drc.c sp_fast, main.c dyn_load)
extern uint16_t drc_sp_hint;
int drc_translate(const drc_env_t *env, uint16_t pc, uint8_t *out,
                  uint16_t out_off, uint16_t out_max, drc_result_t *res);

#endif
