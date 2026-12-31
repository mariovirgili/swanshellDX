/**
 * ggswan - Game Gear emulator for the WonderSwan (nileswan)
 * Z80 -> V30MZ dynamic recompiler: the translator. See drc.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <stdint.h>
#include <string.h>
#include <stddef.h>
#include "drc.h"
#include "../core/z80.h"
#include "../core/gg.h"
#ifdef GGSWAN_ZX
#include "../core/zx.h"
#endif

/* === Z80 flags === */
#define FS 0x80
#define FZ 0x40
#define FH 0x10
#define FP 0x04
#define FN 0x02
#define FC 0x01
#define FALL (FS | FZ | FH | FP | FN | FC)

/* === Decoded instructions === */

#define MAX_INSTR 48

enum {
    T_NONE = 0,    // ordinary instruction
    T_END,         // control flow: translated, ends the block
    T_STOP,        // not translated: the block ends before it
    T_END_AFTER,   // translated, then the block ends (mapper write, EI)
};

typedef struct {
    uint16_t pc;
    uint8_t len;
    uint8_t pre;       // 0, 0xDD, 0xFD, 0xED, 0xCB (0xDD/0xFD + CB: pre = 0xDD/0xFD, cb = 1)
    uint8_t op;        // opcode after the prefix(es)
    uint8_t cb;        // DD CB d op / FD CB d op
    int8_t d;          // displacement
    uint16_t nn;       // immediate (n or nn)
    uint8_t fread, fwrite;
    uint8_t term;
    uint8_t step;      // run with the interpreter (DRC_H_STEP)...
    uint8_t count;     // ... this many instructions
    uint8_t trace;     // 1: JP nn / JR e followed inside the block (no
                       // code); 2: CALL nn whose routine follows inline;
                       // 3: its RET (nn: the expected return address)
    uint8_t tmpl;      // sfswan, zxswan: JR e whose e the program rewrites
                       // (not its opcode): translated, e read as it runs.
                       // 2: LD rr,nn / LD r,n whose nn / n is rewritten -
                       // "step" for every analysis, emitted as a load
                       // of the instruction's own bytes (patch 569).
                       // 3: a one-byte instruction whose opcode is
                       // rewritten among NOP, XOR (HL) and OR (HL): the
                       // opcode looked at as it runs (patch 571)
    uint8_t dyn;       // LD A,(nn) whose nn an earlier instruction of the
                       // block rewrites (code in RAM): read nn at run time
} ins_t;

#ifdef __ia16__
// (WonderSwan: in the free internal RAM above E000, not in the crowded
// area below 4000 where the C data, the stack and the screen maps are)
#define ins ((ins_t*) 0xE000)
#define live_out ((uint8_t*) (0xE000 + MAX_INSTR * sizeof(ins_t)))
#else
static ins_t ins[MAX_INSTR];
static uint8_t live_out[MAX_INSTR];
#endif

/* === Output === */

static uint8_t *o, *o_start, *o_limit;
static uint16_t o_base;
static const drc_env_t *env;

static inline void B(uint8_t x) { *o++ = x; }
static inline void W(uint16_t x) { B(x); B(x >> 8); }
static inline uint16_t here(void) { return o_base + (uint16_t) (o - o_start); }

// Absolute IRAM addresses of fields
#define ZA(field) ((uint16_t) (env->z80_addr + offsetof(z80_t, field)))
#define SA(field) ((uint16_t) (env->state_addr + offsetof(drc_state_t, field)))
#define VA(field) ((uint16_t) (env->vdp_addr + offsetof(gg_vdp_t, field)))
#ifdef GGSWAN_COLECO
static uint16_t c_ram_base, c_ram_win, c_ram_rwin, c_ram_mask, c_ram_iram, c_ram_end;
static uint16_t c_segtab;
static uint8_t c_ram_linear, c_segtab_1k, c_rom_wr_ignore, c_cv_megacart, c_cv_hle;
static uint16_t c_cv_writer;
static uint8_t c_psg_lo, c_psg_hi, c_vdp_pmask, c_vdp_pval;

static void env_cache(const drc_env_t *e) {
    env = e;
    c_ram_win = e->ram_win_size ? e->ram_win_size : 0x2000u;
    c_ram_base = e->ram_win_size ? e->ram_base : 0xC000u;
    c_ram_rwin = e->ram_read_win ? e->ram_read_win : 0x4000u;
    c_ram_mask = e->ram_mask ? e->ram_mask : 0x1FFFu;
    c_ram_iram = e->ram_win_size ? e->ram_iram : (uint16_t) (e->ram_delta + 0xC000);
    c_ram_end = (uint16_t) (c_ram_base + c_ram_win);
    c_ram_linear = (c_ram_mask == (uint16_t) (c_ram_win - 1));
    c_segtab = e->segtab_addr ? e->segtab_addr : (uint16_t) (e->state_addr + offsetof(drc_state_t, segtab));
    c_segtab_1k = e->segtab_1k;
    c_rom_wr_ignore = e->rom_wr_ignore;
    c_cv_megacart = e->cv_megacart;
    c_cv_hle = e->cv_hle;
    c_cv_writer = e->cv_hle ? e->cv_writer : 0;
    c_psg_lo = e->psg_hi ? e->psg_lo : 0x40u;
    c_psg_hi = e->psg_hi ? e->psg_hi : 0x7Fu;
    c_vdp_pmask = e->vdp_pmask ? e->vdp_pmask : 0xC0u;
    c_vdp_pval = e->vdp_pmask ? e->vdp_pval : 0x80u;
}

#define ENV_RAM_BASE   c_ram_base
#define ENV_RAM_WIN    c_ram_win
#define ENV_RAM_RWIN   c_ram_rwin
#define ENV_RAM_MASK   c_ram_mask
#define ENV_RAM_IRAM   c_ram_iram
#define ENV_RAM_END    c_ram_end
#define RAM_LINEAR     c_ram_linear
#define ENV_SEGTAB     c_segtab
#define ENV_SEGTAB_1K  c_segtab_1k
#define ENV_PSG_LO     c_psg_lo
#define ENV_PSG_HI     c_psg_hi
#define ENV_VDP_PMASK  c_vdp_pmask
#define ENV_VDP_PVAL   c_vdp_pval
#elif defined(GGSWAN_MSX)
/*
 * msxswan (MSX1 + C-BIOS): top 8 KiB of Slot 3 RAM (E000h-FFFFh) live in
 * internal IRAM (8000h-9FFFh); 0000h-DFFFh of Slot 3 live in MSX_RAM_BANK.
 * TMS9918A VDP is on ports 98h/99h; AY-3-8910 PSG uses the C helper.
 */
static inline void env_cache(const drc_env_t *e) { env = e; }
#define ENV_RAM_BASE   0xE000u
#define ENV_RAM_WIN    0x2000u
#define ENV_RAM_RWIN   0x2000u
#define ENV_RAM_MASK   0x1FFFu
#define ENV_RAM_IRAM   ((uint16_t) (env->ram_delta + 0xE000))
#define ENV_RAM_END    0x0000u
#define RAM_LINEAR     1
#define ENV_SEGTAB     SA(segtab)
#define ENV_SEGTAB_1K  0
#define ENV_PSG_LO     0x00u
#define ENV_PSG_HI     0x00u
#define ENV_VDP_PMASK  0xFEu
#define ENV_VDP_PVAL   0x98u
#define c_rom_wr_ignore 0
#define c_cv_megacart 0
#ifdef MSX_DRC_IO_FAST
#include "msx_io_fast.h"
#endif
#include "msx_link_fast.h"
#else
/*
 * GG, SMS, SG-1000, SF-7000: the memory map is fixed, so the parameters are
 * constants and the compiler drops the ColecoVision paths (no cost while
 * translating; the code emitted is the same as before the parameters)
 */
static inline void env_cache(const drc_env_t *e) { env = e; }
#define ENV_RAM_BASE   0xC000u
#define ENV_RAM_WIN    0x2000u
#define ENV_RAM_RWIN   0x4000u
#define ENV_RAM_MASK   0x1FFFu
#define ENV_RAM_IRAM   ((uint16_t) (env->ram_delta + 0xC000))
#define ENV_RAM_END    0xE000u
#define RAM_LINEAR     1
#define ENV_SEGTAB     SA(segtab)
#define ENV_SEGTAB_1K  0
#define ENV_PSG_LO     0x40u
#define ENV_PSG_HI     0x7Fu
#define ENV_VDP_PMASK  0xC0u
#define ENV_VDP_PVAL   0x80u
#define c_rom_wr_ignore 0
#define c_cv_megacart 0
#endif
#ifdef GGSWAN_COLECO
#define ROM_CODE_ADDR(a) ((a) < 0x2000u || (a) >= 0x8000u)
#else
#define ROM_CODE_ADDR(a) ((a) < 0xC000u)
#endif
/*
 * sfswan (env->flat): the SF-7000's memory is 64 KiB of RAM and nothing
 * else, one segment of the WonderSwan's (the RAM window on a PSRAM bank),
 * Z80 address X at offset X. ES is that segment wherever translated code
 * runs: the runtime enters the blocks with it and every routine they call
 * leaves it so. So no segment table and no "is it work RAM": a read is
 * ES:[X] and so is a write, after a look at the code map: a byte for each
 * 16 of the memory (env->cmap, in the internal RAM), not 0 where a block
 * was translated from. Those writes go to the helper, which knows byte by
 * byte and throws the blocks away if code was really written. The stack is
 * not looked at: it is where the program puts it (a program that pushes
 * its code into place is not served). ram_delta is 0 here, and FLAT_ES
 * goes before what the other builds reach through DS.
 */
#ifdef GGSWAN_SF7000
#define FLAT (env->flat)
#define FENV(f) (env->f)
#else
// (the other plugins: none of it is compiled, their code is as it was)
#define FLAT 0
#define FENV(f) 0
#endif
#define FLAT_ES() do { if (FLAT) B(0x26); } while (0)
// msxswan: a block for SP in low RAM (drc.h MSX_LOW_KEY): its stack at
// ES:[bp] with ES = 1000h (stack_write)
#ifdef GGSWAN_MSX
#define LOW_SP (env->msx_low)
// (patch 595) a block for SP anywhere (drc.h MSX_ANY_KEY); any_exit: the
// exit emitted now asks the runtime for such a block (exit_x)
#define ANY_SP (env->sp_any)
static uint8_t any_exit;
static uint8_t any_stop;       // the block ended before an instruction it may not hold,
static uint16_t any_stop_pc;   // this one (translate_1)
#else
#define LOW_SP 0
#define ANY_SP 0
#endif
/*
 * Code that writes over code. Disk BASIC wipes its own start-up, and
 * machine code routines keep their variables in their instructions (LD
 * (lab + 1),A ... lab: LD A,0). When the helper finds that a byte of a
 * translated instruction was written, the runtime throws the blocks away
 * and remembers the byte (drc_rt.c). Two things make that exact:
 *   - the block stops at the write, not at its end: the instruction
 *     written may be its next one. So before the helper's call the Z80's
 *     pc is set to the address after the instruction being translated
 *     (flat_pc), and the helper's routine leaves the block there when the
 *     runtime says so;
 *   - an instruction with a remembered byte in it is not translated any
 *     more: the interpreter runs it where it is (a step, env->smc says
 *     which), so that it is not "translated code" either and writing it
 *     again costs a helper's call, no more. After it the block goes on
 *     only if the Z80 is where the next instruction is (it may have
 *     become a jump).
 */
static uint16_t flat_next;   // the address after the instruction being translated
static void flat_pc(void) {
    B(0xC7); B(0x06); W(ZA(pc)); W(flat_next);          // mov word [pc], next
}

// short forward jumps: returns the position of the rel8 byte
static uint8_t *jcc8(uint8_t opcode) { B(opcode); B(0); return o - 1; }
#ifdef GGSWAN_COLECO
// (code kept as strings of bytes, the addresses put in: further on)
static void tr_put(const uint8_t GGFAR *s, uint8_t n);
static void tr_w(uint8_t *p, uint16_t x);
#endif
static void land8(uint8_t *p) {
    if (!p) return;   // (a jump that was not needed)
#ifdef GGSWAN_HOST
    if (o - p - 1 > 127) { extern void abort(void); abort(); }   // (short jump too far)
#endif
    *p = (uint8_t) (o - p - 1);
}

static void jmp_near(uint16_t target) { B(0xE9); W(target - (here() + 2)); }
static void call_near(uint16_t target) { B(0xE8); W(target - (here() + 2)); }

/* === Registers === */

// Z80 register index (B C D E H L (HL) A) -> x86 8-bit register
//                                  B  C  D  E  H  L  -  A
static const uint8_t r8x[8] = {     5, 1, 6, 2, 7, 3, 0, 0 };
// x86 16-bit registers
#define X_AX 0
#define X_CX 1
#define X_DX 2
#define X_BX 3
#define X_BP 5
#define X_SI 6
#define X_DI 7
// Z80 pair index (BC DE HL SP) -> x86 16-bit register
static const uint8_t r16x[4] = { X_CX, X_DX, X_BX, X_BP };

// (the cold tail: see cold_emit_all)
#define MAX_COLD 16
enum { COLD_WRITE = 1, COLD_IX_LD, COLD_IX_ALU, COLD_IX_BIT, COLD_IX_WR, COLD_PV, COLD_SEG_HL, COLD_CRAM, COLD_PSG, COLD_STEP, COLD_HELPER, COLD_EI_EXIT, COLD_SP_WR, COLD_SP_RD, COLD_SP_EX };
typedef struct {
    uint8_t *jpos;       // rel8 byte of the JAE jump to this cold stub
    uint8_t *jpos2;      // (COLD_STEP: the second jump, or 0)
    uint16_t resume_off; // code-segment offset to jmp_near back to
    uint8_t kind;        // COLD_*
    uint8_t a, b, imm;   // kind-specific fields
    int8_t d;            // IX/IY displacement (or hl_es keep for COLD_WRITE)
} cold_t;
static cold_t cold[MAX_COLD];
static uint8_t cold_n, cold_off, cold_fail, cold_isl;
static uint8_t cold_emitting;   // (cold_emit_all: no new cold stubs)
// a free cold slot (else: the inline form)
#define COLD_FREE() (!cold_off && !cold_emitting && cold_n < MAX_COLD)
static void cold_add(uint8_t *jpos, uint16_t resume_off, uint8_t kind,
                     uint8_t a, uint8_t b, int8_t d, uint8_t imm);

/* === Flag state === */

enum { K_AH = 0, K_ADD, K_SUB, K_AND, K_OR, K_INC, K_DEC, K_CARRY };
// K_CARRY: x86 CF holds Z80 C, and C is the only flag still read (the
// others are dead: the liveness analysis says nobody reads them)
static uint8_t fkind;      // where the flags are (K_AH: in AH)
static uint8_t cf_valid;   // K_INC / K_DEC: x86 CF holds Z80 C
static uint8_t hl_es;      // 1: ES is set up for the slot of HL; 2: for that
                           // of HL - 1 (INC HL just before: emit, seg_hl);
                           // 3: ES = 1000h, a low RAM stack's (LOW_SP: es_low)

// The flags in AH; need: the ones read later (the others may be left
// wrong: nobody reads them before they are written again). LAHF alone
// gives S, Z and C, and after a subtraction H and N too (bit 1 of the
// x86's flags is always 1); bits 3 and 5 are 0 with it. What comes after
// it clears P/V (the x86's is the parity) and, for an addition, N, or sets
// H and N as AND and OR leave them: only for who reads those (patch 524;
// before: whenever anything but C was read).
static void materialize_need(uint8_t need) {
    if (!need) {
        fkind = K_AH;   // (nothing read: AH's stale flags will do)
        return;
    }
    switch (fkind) {
    case K_ADD: case K_INC: case K_SUB: case K_DEC: {
        uint8_t sub = fkind == K_SUB || fkind == K_DEC;
        uint8_t mask = sub ? 0xD3 : 0xD1;
        B(0x9F);                         // lahf
        if ((need & FP) && COLD_FREE()) {
            // P/V = overflow: no overflow (the common case) falls through,
            // the overflow sets P/V in the cold tail
            uint8_t *j = jcc8(0x70);     // jo cold
            B(0x80); B(0xE4); B(mask);   // and ah, mask (P/V = 0)
            cold_add(j, here(), COLD_PV, mask, 0, 0, 0);
        } else if (need & FP) {
            // P/V = overflow
            B(0x70); B(0x05);            // jo +5
            B(0x80); B(0xE4); B(mask);   // and ah, mask (P/V = 0)
            B(0xEB); B(0x06);            // jmp +6
            B(0x80); B(0xE4); B(mask);   // and ah, mask
            B(0x80); B(0xCC); B(0x04);   // or ah, 4 (P/V = 1)
        } else if (!sub && (need & FN)) {
            B(0x80); B(0xE4); B(mask);   // and ah, mask (N = 0)
        }
        // (else: as LAHF leaves them)
        break;
    }
    case K_AND:
        B(0x9F);                                           // lahf (S, Z, P; C = 0)
        if (need & (FH | FN)) { B(0x80); B(0xE4); B(0xC5); }   // and ah, C5h (N = 0)
        if (need & FH) { B(0x80); B(0xCC); B(0x10); }      // or ah, 10h (H = 1)
        break;
    case K_OR:
        B(0x9F);                                           // lahf (S, Z, P; C = 0)
        if (need & (FH | FN)) { B(0x80); B(0xE4); B(0xC5); }   // and ah, C5h (H = N = 0)
        break;
    case K_CARRY:
        B(0x9F);                         // lahf (C; the rest is dead)
        break;
    }
    fkind = K_AH;
}

static void materialize(void) { materialize_need(FALL); }

// x86 flags are about to be destroyed: save the Z80 flags if needed
static void clobber(uint8_t live) {
    if (fkind != K_AH) {
        if (live)
            materialize_need(live);
        else
            fkind = K_AH;   // dead: AH holds stale flags nobody reads
    }
}

// The instruction updates AH directly (partial flag writers)
static void need_ah(uint8_t live) { clobber(live); }

// x86 CF must hold Z80 C (ADC, SBC, RL, RR, INC/DEC keeping C)
// (with the INC/DEC kinds, CF is valid whenever C is live: see INC/DEC)
static void need_cf(void) {
    if (fkind == K_AH)
        B(0x9E);   // sahf
}

/* === Cycles and exits === */

static uint16_t cyc;   // cycles of the instructions translated so far
static uint16_t block_start_off;
static uint16_t block_pc;

// (the stack where the translated code can reach it: see sp_loaded_exit)
#ifdef GGSWAN_MSX
#define SP_IN_RAM(v) (LOW_SP ? MSX_SP_LOW(v) : (uint16_t) ((v) - 0xE002u) <= 0x1FFCu)
#elif defined(GGSWAN_ZX)
// (zxswan: anywhere but the picture, 4000h-5AFFh - SP_OK in drc_rt.c. The
// PUSH written here stores in place and does not mark the picture's
// cells: a stack there is the interpreter's. Patch 562: LD SP,nn into the
// picture did not end the block, and what its PUSHes drew never showed)
#define SP_IN_RAM(v) ((uint16_t) ((v) - 0x4000u) > 0x1B01u)
#else
#define SP_IN_RAM(v) (FLAT || (uint16_t) ((v) - (uint16_t) (ENV_RAM_BASE + 2u)) <= (uint16_t) (ENV_RAM_WIN - 2u))
#endif
static uint8_t force_nolink;   // the next exit must return to the runtime
// (a helper that changes the mapping makes the runtime end the block
// without following links: see drc_rt.c)

// zxswan: the ROM's tape loader with a tape (zx.c zx_tape_trap): the
// runtime's, never a block's nor a link's (drc_rt.c takes it there)
#ifdef GGSWAN_ZX
#define ZX_TRAP(a) ZX_TAPE_TRAP(a)
#else
#define ZX_TRAP(a) 0
#endif

static int linkable(uint16_t target) {
#ifdef GGSWAN_MSX
    if (force_nolink) return 0;
    // (LOW_SP: RAM code is interpreted, drc_rt.c)
    // (nor an exit that asks for a block for SP anywhere: there is none in RAM)
    if (env->ram_blocks && target >= 0xE000 && target < 0xFFC0) return !LOW_SP && !any_exit;
    if (target >= 0xC000) return 0;
    return (target >> 13) == (block_pc >> 13);
#endif
#ifdef GGSWAN_COLECO
    if (force_nolink) return 0;
    if (c_cv_megacart && target >= 0xC000 && block_pc < 0xC000)
        return 0;
    return ROM_CODE_ADDR(target);   // BIOS (0000h-1FFFh) and 32 KiB ROM (8000h-FFFFh)
#endif
    if (FLAT) return !force_nolink && !ZX_TRAP(target);   // (one memory: an address is one block)
    // (blocks in work RAM check their bytes at entry: they can be linked)
    if (!force_nolink && env->ram_blocks && target >= 0xC000 && target < 0xDFC0) return 1;
    if (force_nolink || target >= 0xC000) return 0;
    return (target >> 14) == 0 || (target >> 14) == (block_pc >> 14);
}

// to another ROM slot: linked behind a check of the slot's bank
static int guarded(uint16_t target) {
#ifdef GGSWAN_MSX
    return !force_nolink && target < 0xC000 && (target >> 13) != (block_pc >> 13) && env->ldi_off;
#endif
#ifdef GGSWAN_COLECO
    return c_cv_megacart && !force_nolink && target >= 0xC000 && block_pc < 0xC000 && env->ldi_off;
#endif
    if (FLAT) return 0;
    return !force_nolink && target < 0xC000 && (target >> 14) != 0
        && (target >> 14) != (block_pc >> 14) && env->ldi_off;
}

static void set_link(uint16_t v) { B(0xC7); B(0x06); W(SA(link)); W(v); }

static void sub_cycles(uint16_t n) {
    if (n < 128) { B(0x83); B(0x2E); W(SA(cycles)); B(n); }
    else { B(0x81); B(0x2E); W(SA(cycles)); W(n); }
}

/*
 * X, the exit to the runtime with z80.pc = target and the link l (0: none):
 * mov word [pc], target / mov word [link], l / jmp exit, 15 bytes; with
 * the runtime's short form (env exit_lnk_off, exit_nl_off: msxswan), call
 * there / dw target, 5 bytes (the routine takes the target after the call,
 * and for l the jump 5 bytes before X: l is always X - 5 there). X runs
 * once to be linked, and when the cycles are out: the code the cache
 * holds 10 bytes shorter an exit.
 */
static void exit_x(uint16_t target, uint16_t l) {
#ifdef GGSWAN_MSX
    if (any_exit) {
        // (patch 595) the runtime is to go on in a block for SP anywhere
        // (drc.h MSX_ANY_PAD): said here, where the exit is not linked
        // yet or the cycles are out, and with the long form
        B(0xC6); B(0x06); W(SA(rec_pad) + MSX_ANY_PAD); B(1);   // mov byte [any], 1
        B(0xC7); B(0x06); W(ZA(pc)); W(target);              // mov word [pc], target
        set_link(l);
        jmp_near(env->exit_off);
        return;
    }
#endif
    if (env->exit_lnk_off && (!l || l == here() - 5)) {
        uint16_t to = l ? env->exit_lnk_off : env->exit_nl_off;
        B(0xE8); W((uint16_t) (to - (here() + 2)));      // call lnk / nl
        W(target);                                       // dw target
        return;
    }
    B(0xC7); B(0x06); W(ZA(pc)); W(target);              // mov word [pc], target
    set_link(l);
    jmp_near(env->exit_off);
}

/*
 * The flags an exit has to leave in AH (patch 524). Until then every exit
 * built all of them: LAHF, JO and AND AH before the cycles are counted
 * (in Pitfall II a seventh of the time spent in translated code, by the
 * cycle model of patch 523), mostly for nobody - the code a jump goes to
 * usually starts by loading something and comparing again. Now the two
 * addresses a block's last instruction can go on at (the jump's target
 * and the instruction after it; one of them for a JP, a CALL, a block cut
 * short) are looked at before the block is made (flags_need, below):
 * xn_need is what the code there reads of the flags before it writes
 * them. An exit to one of the two builds those, the liveness inside the
 * block starts from them (translate_1), and an exit to anywhere else
 * builds all the flags, as before. A flag left wrong is one that the
 * program cannot tell from the right one, whatever happens in between: an
 * interrupt's routine saves AF and gives it back, wrong bits included.
 */
static uint8_t xn_n;
static uint16_t xn_pc[2];
static uint8_t xn_need[2];
static uint8_t exit_need(uint16_t target) {
    for (uint8_t k = 0; k < xn_n; k++)
        if (xn_pc[k] == target)
            return xn_need[k];
    return FALL;
}

#ifndef __ia16__
// (the PC tests: what the block just made builds at an exit to target,
// and the addresses it knows of: FFFFh for none)
uint8_t drc_test_exit_need(uint16_t target) { return exit_need(target); }
uint16_t drc_test_exit_pc(uint8_t k) { return k < xn_n ? xn_pc[k] : 0xFFFFu; }
#endif

static uint8_t idle_block;
static uint16_t idle_target;   // (is_idle 2: the EI the loop goes through; 3: the JR back)
static void idle_exit(uint16_t target, uint16_t extra);
static void exit_const(uint16_t target, uint16_t extra) {
    if (idle_block == 3 && target == idle_target) {
        idle_exit(target, extra);
        return;
    }
    materialize_need(exit_need(target));
    sub_cycles(cyc + extra);
    // (z80.pc and the link are only needed by the runtime: a linked exit
    // is just SUB + JG + JMP)
    if (linkable(target)) {
        // (V30MZ: a branch not taken costs 1 cycle, a taken one about 4)
        B(0x7E); B(5);                        // jle X
        uint16_t l = here();
        B(0xEB); B(3);                        // L: jmp X until the runtime
        B(0x90); B(0x90); B(0x90);            // links it (near or far jump)
        exit_x(target, l);
    } else if (guarded(target)) {
        // to another slot: cycles left, then (slot 2: no cartridge RAM
        // there) the bank the link was made for; the CMPs come after the
        // JLE because they replace the flags of the SUB
        uint8_t slot = target >> 14;
        uint8_t *x1 = jcc8(0x7E), *x2 = 0;               // jle X
#ifdef GGSWAN_MSX
        (void) slot;
        B(0x80); B(0x3E); W(SA(msx_keys) + (target >> 13)); B(0xFF); // cmp byte [msx_keys + p8], bank (L-3)
#else
        if (slot == 2) {
            B(0x80); B(0x3E); W(SA(keys)); B(0);          // cmp byte [keys], 0
            x2 = jcc8(0x75);                              // jne X
        }
#ifdef GGSWAN_COLECO
        B(0x80); B(0x3E); W(SA(keys)); B(0xFF);           // cmp byte [keys], bank (L-3)
#else
        B(0x80); B(0x3E); W(SA(keys) + 1 + slot); B(0xFF);   // cmp byte [key], bank (L-3)
#endif
#endif
        uint8_t *x3 = jcc8(0x75);                         // jne X
        uint16_t l = here();
        B(0xEB); B(3);                                    // L: jmp X until the runtime
        B(0x90); B(0x90); B(0x90);                        // links it and sets the bank
        land8(x1); if (x2) land8(x2); land8(x3);          // X:
        exit_x(target, l);
    } else {
        exit_x(target, 0);
    }
}

// ways of exit_reg's inline cache (2 where a short jump goes over it)
static uint8_t pic_ways = 4;
static void exit_reg(uint8_t reg16, uint16_t extra) {
    materialize();
    // 4-way PIC worst case (after materialize()):
    //   sub_cycles (6) + jle X_CYC (2)
    //   + 4 * way (4 * 18 lform = 72; 4 * 11 non-lform = 44)
    //   + path D (mov si,reg 2 + jmp near 3 = 5)
    //   + X_CYC (8) + X_0..X_3 (8 + 8 + 8 + 6 = 30) + X_IC (5) + X_EXIT (7)
    //   = 135 bytes max (107 non-lform); guard >= 144 (9 B spare).
    // Fallback below: sub_cycles (6) + mov [pc],reg (4) + set_link (6) + jmp (3) = 19 bytes max.
    // (a block for SP anywhere: to the runtime - the inline cache and the
    // look-up routine find the ordinary blocks)
    if (env->dyn_off && !env->no_fast && !force_nolink && !ANY_SP && o_limit - o >= 144) {
        /*
         * 4-way polymorphic inline cache (PIC):
         * sub_cycles + jle X_CYC is hoisted once at the top so monomorphic
         * hits pay 0 extra cycles and cycle-exhausted exits skip all ways
         * with link = 0. Each unlinked way starts as:
         *   cmp reg, reg; nop x4 [; jmp +5; nop x5 (lform)] ; L_k: jmp X_k
         * (note L_k - 2 is 0x90 != 0x75, so drc_fast_reentry never clears
         * link on an unlinked PIC slot). On first hit, X_k sets link = L_k
         * and ic = slot + 1; ic_link() follows L_k -> X_k -> X_IC and
         * patches cmp reg, target; jne W_{k+1} [; bank check] + jmp target
         * (or EB skip on !ok). Misses past W3 jump to STUB_DYN_FAST with
         * SI = target PC and [cycles] > 0 already checked.
         */
#ifdef GGSWAN_MSX
        // MSX1: any RET / JP (HL) may return to any 8 KiB page whose slot/bank
        // can change: the 7-byte bank-check slot (ic_link patches msx_keys)
        uint8_t lform = 1;
#elif defined(GGSWAN_COLECO)
        uint8_t lform = c_cv_megacart && block_pc < 0xC000;
#else
        uint8_t lform = !FLAT && (block_pc >> 14) == 0;
#endif
        sub_cycles(cyc + extra);                             // sub word [cycles], n
        uint8_t *j_cyc = jcc8(0x7E);                         // jle X_CYC
        uint16_t l_off[4];
        uint8_t *j_l[4];
        uint8_t nw = pic_ways;
        for (uint8_t k = 0; k < nw; k++) {
            // 6B compare+branch slot (patched by ic_link to cmp reg,imm; jne W_{k+1})
            B(0x39); B(0xC0 | (reg16 << 3) | reg16);         // cmp reg, reg
            B(0x90); B(0x90); B(0x90); B(0x90);
            if (lform) {
                // 7B slot for bank check (or direct jmp target if no bank check)
                B(0xEB); B(0x05);
                B(0x90); B(0x90); B(0x90); B(0x90); B(0x90);
            }
            l_off[k] = here();
            j_l[k] = jcc8(0xEB);                             // L_k: jmp X_k
            B(0x90); B(0x90); B(0x90);
        }
        // Path D (4-way miss; [cycles] > 0 already checked)
        if (env->dyn_fast_off) {
            if (reg16 != X_SI) {
                B(0x89); B(0xC6 | (reg16 << 3));             // mov si, reg16
            }
            jmp_near(env->dyn_fast_off);
        } else {
            B(0x89); B(0x06 | (reg16 << 3)); W(ZA(pc));      // mov [pc], reg16
            jmp_near(env->dyn_off);
        }
        land8(j_cyc);                                        // X_CYC:
        set_link(0);
        uint8_t *j_cyc_exit = jcc8(0xEB);                    // jmp X_EXIT
        uint8_t *j_x[3];
        for (uint8_t k = 0; k < nw; k++) {
            land8(j_l[k]);                                   // X_k:
            set_link(l_off[k]);                              // mov word [link], L_k
            if (k < nw - 1)
                j_x[k] = jcc8(0xEB);                         // jmp X_IC
        }
        for (uint8_t k = 0; k < nw - 1; k++)
            land8(j_x[k]);                                   // X_IC:
        B(0xC6); B(0x06); W(SA(ic)); B(1 + (block_pc >> 14));   // mov byte [ic], slot + 1
        land8(j_cyc_exit);                                   // X_EXIT:
        B(0x89); B(0x06 | (reg16 << 3)); W(ZA(pc));          // mov [pc], reg16
        jmp_near(env->exit_off);
        return;
    }
    sub_cycles(cyc + extra);
    B(0x89); B(0x06 | (reg16 << 3)); W(ZA(pc));   // mov [pc], reg
    if (env->dyn_off && !ANY_SP) {
        jmp_near(env->dyn_off);   // look the next block up (drc_rt.c)
        return;
    }
    set_link(0);
    jmp_near(env->exit_off);
}

/* === Memory === */

static void emit_segtab_si(void) {
    B(0xC1); B(0xC6); B(ENV_SEGTAB_1K ? 0x07 : 0x04);    // rol si, 7 / 4
    B(0x83); B(0xE6); B(ENV_SEGTAB_1K ? 0x7E : 0x0E);    // and si, 7Eh / 0Eh
    B(0x8E); B(0x84); W(ENV_SEGTAB);                     // mov es, [si + segtab]
}
static void emit_segtab_di(void) {
    B(0xC1); B(0xC7); B(ENV_SEGTAB_1K ? 0x07 : 0x04);    // rol di, 7 / 4
    B(0x83); B(0xE7); B(ENV_SEGTAB_1K ? 0x7E : 0x0E);    // and di, 7Eh / 0Eh
    B(0x8E); B(0x85); W(ENV_SEGTAB);                     // mov es, [di + segtab]
}

// ES for the slot of BX (HL)
static void seg_hl(uint8_t live) {
    if (FLAT) { hl_es = 1; return; }
    if (hl_es == 1) return;
    clobber(live);
    if (hl_es == 2) {
        // after INC HL (LD E,(HL) / INC HL / LD D,(HL), everywhere): the
        // same slot unless HL has just entered the next 8 KiB
        B(0xF7); B(0xC3); W(ENV_SEGTAB_1K ? 0x03FFu : 0x1FFFu);
        if (COLD_FREE()) {
            // the next 8 KiB (rare): the segment in the cold tail
            uint8_t *j = jcc8(0x74);     // jz cold
            cold_add(j, here(), COLD_SEG_HL, 0, 0, 0, 0);
            hl_es = 1;
            return;
        }
        B(0x75); B(12);                  // jnz +12 (the same)
    }
    B(0x89); B(0xDE);                    // mov si, bx
    emit_segtab_si();
    hl_es = 1;
}

// ES for the slot of SI
static void seg_si(uint8_t live) {
    if (FLAT) return;
    clobber(live);
    hl_es = 0;
    B(0x89); B(0xF7);                    // mov di, si
    emit_segtab_di();
}

// SI = IX + d or IY + d
static void ix_addr(uint8_t pre, int8_t d) {
    B(0x8B); B(0x36); W(pre == 0xDD ? ZA(ixl) : ZA(iyl));   // mov si, [ix]
    if (d) { B(0x8D); B(0x74); B((uint8_t) d); }           // lea si, [si + d]
}

static void helper(uint8_t op) {
#ifdef GGSWAN_MSX
    // (msxswan: a write's helper is told the page of the block: a bank
    // switch of another page lets the run go on, drc_rt.c)
    if (op == DRC_H_WRITE) { B(0xC6); B(0x06); W(SA(rec_pad)); B((uint8_t) (block_pc >> 13)); }
#endif
    B(0xC6); B(0x06); W(SA(op)); B(op);   // mov byte [op], op
    call_near(env->helper_off);
    hl_es = 0;   // the mapping may have changed
}

/*
 * Cold tail (out-of-line slow paths placed after the block's final exit):
 * on the real V30MZ a taken branch costs 4-5 cycles while a not-taken one
 * costs 1. Moving the rare slow paths of work-RAM writes and (IX+d)/(IY+d)
 * accesses past the end of the block makes the common work-RAM case fall
 * straight through with zero taken branches and keeps hot code compact.
 * If a long block's jump to the cold tail would exceed rel8 (+127 bytes),
 * drc_translate() retries generation once with cold_off = 1 (inline paths).
 */

static void cold_add(uint8_t *jpos, uint16_t resume_off, uint8_t kind,
                     uint8_t a, uint8_t b, int8_t d, uint8_t imm) {
    if (cold_n >= MAX_COLD) {
        cold_fail = 1;
        return;
    }
    cold_t *c = &cold[cold_n++];
    c->jpos = jpos;
    c->jpos2 = 0;
    c->resume_off = resume_off;
    c->kind = kind;
    c->a = a;
    c->b = b;
    c->d = d;
    c->imm = imm;
}

// The interpreter for one instruction (not work RAM: rare) in the cold
// tail, reached by the two jumps of mem_check; 0: no room, inline
static int step_cold(uint8_t *j1, uint8_t *j2, uint16_t pc) {
    if (!COLD_FREE() || !j1) return 0;
    cold_add(j1, here(), COLD_STEP, (uint8_t) pc, (uint8_t) (pc >> 8), 0, 0);
    cold[cold_n - 1].jpos2 = j2;
    hl_es = 0;   // (as after the helper)
    return 1;
}

static void ix_far(int8_t d);
static const uint8_t alu_x86[8];
static void emit_sp_wr_wrap(uint8_t reg16, uint16_t imm);
static void emit_sp_rd_wrap(uint8_t reg16);
static void emit_sp_ex_wrap(uint8_t reg16);

static void cold_emit_all(void) {
    fkind = K_AH;
    cold_emitting = 1;
    for (uint8_t i = 0; i < cold_n; i++) {
        const cold_t *c = &cold[i];
        if (o + 48 >= o_limit || (uint16_t) (o - c->jpos - 1) > 127) {
            cold_fail = 1;
            return;
        }
        if (c->jpos2 && (uint16_t) (o - c->jpos2 - 1) > 127) {
            cold_fail = 1;
            return;
        }
        *c->jpos = (uint8_t) (o - c->jpos - 1);
        if (c->jpos2) *c->jpos2 = (uint8_t) (o - c->jpos2 - 1);
        switch (c->kind) {
        case COLD_WRITE:
#if defined(GGSWAN_MSX) && defined(MSX_LOW_RAM_NATIVE)
            /* Experimental Low-RAM fast path; no change to the IRAM hot path.
             * Address in BX or SI; DI scratch; slot key checked at execution. */
            if (!env->no_fast) {
                /*
                 * (Not E000h-FFFFh: the work RAM test before the jump here
                 * took those, so no page 7 test. ES for HL, hl_es 1, with
                 * the address in BX: its page's segment, 1000h for RAM,
                 * the page the key tests: written through it as it is, as
                 * L'Abbaye's and Thexder's LD B,(HL) / OR B / LD (HL),A.)
                 */
                uint8_t es_hl = c->a == X_BX && c->d == 1;
                B(0x89); B(0xC7 | (c->a << 3)); // mov di, addr
                B(0xC1); B(0xEF); B(13);       // shr di, 13
                B(0x80); B(0xBD); W(SA(msx_keys)); B(0xFF); // cmp byte [di+keys], FFh
                uint8_t *slow = jcc8(0x75);
                if (!es_hl) { B(0x06); B(0x68); W(0x1000); B(0x07); } // push es; push 1000h; pop es
                B(0x26);
                uint8_t rm = c->a == X_BX ? 7 : 4;
                if (c->b == 0xFF) { B(0xC6); B(rm); B(c->imm); }
                else { B(0x88); B(rm | (c->b << 3)); }
                if (!es_hl) B(0x07); // restore ES
                uint8_t *done = jcc8(0xEB);
                land8(slow);
                if (c->b == 0xFF) { B(0xC6); B(0x06); W(SA(val)); B(c->imm); }
                else { B(0x88); B(0x06 | (c->b << 3)); W(SA(val)); }
                B(0x89); B(0x06 | (c->a << 3)); W(SA(arg));
                helper(DRC_H_WRITE);
                if (c->d) seg_hl(0);
                land8(done);
                break;
            }
#endif
            if (c->b == 0xFF) { B(0xC6); B(0x06); W(SA(val)); B(c->imm); }
            else { B(0x88); B(0x06 | (c->b << 3)); W(SA(val)); }
            B(0x89); B(0x06 | (c->a << 3)); W(SA(arg));
            helper(DRC_H_WRITE);
            if (c->d) seg_hl(0);
            break;
        case COLD_IX_WR:
            if (c->d) { B(0x8D); B(0x74); B((uint8_t) c->d); }
#if defined(GGSWAN_MSX) && defined(MSX_LOW_RAM_NATIVE)
            if (!env->no_fast) {
                B(0x89); B(0xF7); // mov di, si
                B(0xC1); B(0xEF); B(13);
                B(0x83); B(0xFF); B(7); // page 7 is IRAM, not PSRAM
                uint8_t *top = jcc8(0x74);
                B(0x80); B(0xBD); W(SA(msx_keys)); B(0xFF);
                uint8_t *slow = jcc8(0x75);
                B(0x06); B(0x68); W(0x1000); B(0x07);
                B(0x26);
                if (c->a == 0xFF) { B(0xC6); B(0x04); B(c->imm); }
                else { B(0x88); B(0x04 | (c->a << 3)); }
                B(0x07);
                uint8_t *done = jcc8(0xEB);
                land8(top); land8(slow);
                if (c->a == 0xFF) { B(0xC6); B(0x06); W(SA(val)); B(c->imm); }
                else { B(0x88); B(0x06 | (c->a << 3)); W(SA(val)); }
                B(0x89); B(0x36); W(SA(arg));
                helper(DRC_H_WRITE);
                if (c->b) seg_hl(0);
                land8(done);
                break;
            }
#endif
            if (c->a == 0xFF) { B(0xC6); B(0x06); W(SA(val)); B(c->imm); }
            else { B(0x88); B(0x06 | (c->a << 3)); W(SA(val)); }
            B(0x89); B(0x36); W(SA(arg));
            helper(DRC_H_WRITE);
            if (c->b) seg_hl(0);
            break;
        case COLD_IX_LD:
            ix_far(c->d);
            B(0x26); B(0x8A); B(0x04 | (c->a << 3));       // mov r, es:[si]
            B(0x07);                                       // pop es
            break;
        case COLD_IX_ALU:
            ix_far(c->d);
            if (c->a == 1 || c->a == 3) B(0x9E);           // sahf (CF = Z80 C)
            B(0x26); B(alu_x86[c->a] + 2); B(0x04);        // op al, es:[si]
            B(0x07);                                       // pop es
            break;
        case COLD_SEG_HL:
            B(0x89); B(0xDE);                              // mov si, bx
            emit_segtab_si();
            break;
        case COLD_CRAM:
            B(0x88); B(0x06 | (c->a << 3)); W(SA(val));    // mov [val], src
            call_near(env->cram_off);
            break;
        case COLD_STEP:
            B(0xC7); B(0x06); W(SA(arg)); W(c->a | (c->b << 8));
            B(0xC6); B(0x06); W(SA(val)); B(1);
            helper(DRC_H_STEP);
            break;
        case COLD_HELPER:
            helper(c->a);
            break;
        case COLD_EI_EXIT:
            // EI with an interrupt waiting: out, the runtime takes it after
            // the next instruction (a: cycles, resume_off: next; no return)
            B(0xC6); B(0x06); W(ZA(ei_pending)); B(1);
            sub_cycles(c->a | (c->b << 8));
            exit_x(c->resume_off, 0);
            continue;
        case COLD_PSG:
            helper(DRC_H_PSG);
            break;
        case COLD_PV:
            B(0x80); B(0xE4); B(c->a);                     // and ah, mask
            B(0x80); B(0xCC); B(0x04);                     // or ah, 4 (P/V = 1)
            break;
        case COLD_IX_BIT:
            ix_far(c->d);
            B(0x26); B(0xF6); B(0x04); B(1 << c->a);       // test byte es:[si], mask
            B(0x07);                                       // pop es
            break;
        case COLD_SP_WR:
            emit_sp_wr_wrap(c->a, (uint16_t) (c->imm | ((uint16_t) c->b << 8)));
            break;
        case COLD_SP_RD:
            emit_sp_rd_wrap(c->a);
            break;
        case COLD_SP_EX:
            emit_sp_ex_wrap(c->a);
            break;
        }
        jmp_near(c->resume_off);
    }
}

/*
 * A cold island (patch 319): in a long block whose first cold jumps would
 * not reach the tail (rel8), the slow paths registered so far go here,
 * between two instructions, behind one jump over them: one taken jump for
 * a few slow paths, where the inline form (cold_off) took one for each
 * stack access and (IX+d) read (Donkey Kong's 9983h: 600 bytes, 20 taken
 * jumps a run). The translator's state is the hot path's after it.
 */
#define COLD_ISL_AT 40
static void cold_island(void) {
    uint8_t s_fkind = fkind, s_cf = cf_valid, s_hl = hl_es, s_nl = force_nolink;
    uint16_t s_cyc = cyc;
    B(0xE9); W(0);                                     // jmp over
    uint8_t *j = o - 2;
    cold_emit_all();
    uint16_t rel = (uint16_t) (o - (j + 2));
    j[0] = (uint8_t) rel; j[1] = (uint8_t) (rel >> 8);
    fkind = s_fkind; cf_valid = s_cf; hl_es = s_hl; force_nolink = s_nl; cyc = s_cyc;
    cold_emitting = 0;
    cold_n = 0;
}

/*
 * (IX + d) and (IY + d) in work RAM, where the games keep what they reach
 * this way (Sonic's objects: a fifth of its blocks start with DD or FD):
 * SI = IX, one comparison (IX + d in C000-DFFF: ix_ram_cmp), then the byte
 * in place at [SI + d + ram], 7 cycles with the jump against 12 through
 * the segment table, and ES left to HL.
 * Returns the jump to the direct access; the code after the call is the
 * other case (SI = IX: the caller adds d).
 */
// (The check of IX + d itself, d known here, and not one that holds for
// any d with IX 80h inside the work RAM's ends: msxswan first - Salamander's
// objects are at E000h-E07Fh, every LD (IX+d),r of theirs took the helper -
// and from patch 528 the others: Batman & Robin keeps a record at DFD0h,
// and its LD (IX+d),r were forty calls of the C helper a frame, a quarter
// of the frame with what a helper's call costs around it.)
static void ix_ram_cmp(int8_t d) {
    B(0x8D); B(0xBC); W((uint16_t) ((int16_t) d - (int16_t) ENV_RAM_BASE));   // lea di, [si + d - ram_base]
    B(0x81); B(0xFF); W(ENV_RAM_WIN);                      // cmp di, ram_win
}

static uint8_t *ix_ram(uint8_t pre, uint8_t live, int8_t d) {
    clobber(live);
    B(0x8B); B(0x36); W(pre == 0xDD ? ZA(ixl) : ZA(iyl));   // mov si, [ix]
    ix_ram_cmp(d);
    return jcc8(0x72);                                     // jb direct
}

static uint8_t *ix_ram_cold(uint8_t pre, uint8_t live, int8_t d) {
    clobber(live);
    B(0x8B); B(0x36); W(pre == 0xDD ? ZA(ixl) : ZA(iyl));   // mov si, [ix]
    ix_ram_cmp(d);
    return jcc8(0x73);                                     // jae cold
}

// !RAM_LINEAR: SI = IX/IY + d, DI = SI - ram_base; jumps on jcc_op after cmp di, ram_win
static uint8_t *ix_ram_masked(uint8_t pre, int8_t d, uint8_t live, uint8_t jcc_op) {
    clobber(live);
    ix_addr(pre, d);
    B(0x8D); B(0xBC); W((uint16_t) (0u - ENV_RAM_BASE));   // lea di, [si - ram_base]
    B(0x81); B(0xFF); W(ENV_RAM_WIN);                      // cmp di, ram_win
    return jcc8(jcc_op);
}

// the other case of a read: ES for SI + d, kept for HL (PUSH and POP)
static void ix_far(int8_t d) {
    B(0x06);                             // push es
    if (d) { B(0x8D); B(0x74); B((uint8_t) d); }   // lea si, [si + d]
    B(0x89); B(0xF7);                    // mov di, si
    emit_segtab_di();
}

// sfswan: a byte to the address in BX or SI (src: an 8-bit register, or
// 0xFF with imm): there, unless its 16 bytes have code in them (the
// helper then). x86 flags destroyed; uses DI.
static void flat_write(uint8_t addr_reg, uint8_t src, uint8_t imm) {
    B(0x89); B(addr_reg == X_BX ? 0xDF : 0xF7);         // mov di, bx / si
    B(0xC1); B(0xEF); B(SF_CMAP_SHIFT);                          // shr di, 4
    B(0x80); B(0xBD); W(FENV(cmap)); B(0);               // cmp byte [di + cmap], 0
    uint8_t *fast = jcc8(0x74);                         // je fast
#if defined(GGSWAN_ZX) && !defined(GGSWAN_HOST)
    // zxswan: 2, the picture (drc_rt.c sf_maps_clear): the byte stored,
    // its cell marked (zx_video.inc: 4000h-57FFh the cell ((a & 1800h) >>
    // 3) | (a & FFh), 5800h-5AFFh a - 5800h)
    uint8_t *scr_done = 0, *scr_same = 0;
    if (!env->no_fast) {
        uint8_t rm = addr_reg == X_BX ? 7 : 4;          // [bx] / [si]
        B(0x80); B(0xBD); W(FENV(cmap)); B(2);           // cmp byte [di + cmap], 2
        uint8_t *other = jcc8(0x75);                    // jne other
        // (the byte the picture has already: nothing stored, the cell
        // not marked - Atic Atac and Jet Pac draw their menus again
        // every frame, 900 bytes of them, and every cell was made again)
        B(0x26);
        if (src == 0xFF) { B(0x80); B(0x38 | rm); B(imm); }   // cmp byte es:[reg], imm
        else { B(0x38); B((src << 3) | rm); }           // cmp es:[reg], r
        scr_same = jcc8(0x74);                          // je done
        B(0x26);
        if (src == 0xFF) { B(0xC6); B(rm); B(imm); }    // mov es:[reg], imm
        else { B(0x88); B((src << 3) | rm); }           // mov es:[reg], r
        B(0x50);                                        // push ax
        B(0x89); B(0xC0 | (addr_reg << 3));             // mov ax, reg
        B(0x3D); W(0x5800);                             // cmp ax, 5800h
        uint8_t *attr = jcc8(0x73);                     // jae attr
        B(0x25); W(0x18FF);                             // and ax, 18FFh
        B(0xC0); B(0xEC); B(3);                         // shr ah, 3
        uint8_t *cell = jcc8(0xEB);                     // jmp cell
        land8(attr);
        B(0x2D); W(0x5800);                             // sub ax, 5800h
        land8(cell);
        B(0x97);                                        // xchg ax, di
        B(0x58);                                        // pop ax
        B(0xC6); B(0x85); W(ZX_DIRTY_ADDR); B(1);       // mov byte [di + dirty], 1
        B(0xC6); B(0x06); W(ZX_ANY_ADDR); B(1);         // mov byte [any], 1
        scr_done = jcc8(0xEB);                          // jmp done
        land8(other);
    }
#endif
    if (src == 0xFF) { B(0xC6); B(0x06); W(SA(val)); B(imm); }
    else { B(0x88); B(0x06 | (src << 3)); W(SA(val)); }
    B(0x89); B(0x06 | (addr_reg << 3)); W(SA(arg));     // mov [arg], reg
    flat_pc();
    helper(DRC_H_WRITE);
    uint8_t *done = jcc8(0xEB);
    land8(fast);
    uint8_t rm = addr_reg == X_BX ? 7 : 4;              // [bx] / [si]
    B(0x26);
    if (src == 0xFF) { B(0xC6); B(rm); B(imm); }
    else { B(0x88); B((src << 3) | rm); }
    land8(done);
#if defined(GGSWAN_ZX) && !defined(GGSWAN_HOST)
    if (scr_done) land8(scr_done);
    if (scr_same) land8(scr_same);
#endif
}

// Before the byte at the address in BX, SI or DX is changed where it is:
// the jumps taken when that can not be done (work RAM only; sfswan:
// anywhere but in code). *j2 may be none. x86 flags destroyed; sfswan: DI.
static uint8_t *mem_check(uint8_t reg, uint8_t **j2) {
    uint8_t *j1;
    if (FLAT) {
        B(0x89); B(0xC7 | (reg << 3));                  // mov di, reg
        B(0xC1); B(0xEF); B(SF_CMAP_SHIFT);                      // shr di, 4
        B(0x80); B(0xBD); W(FENV(cmap)); B(0);           // cmp byte [di + cmap], 0
        *j2 = 0;
        return jcc8(0x75);                              // jne slow
    }
    uint16_t lo = ENV_RAM_BASE, hi = ENV_RAM_END;
    if (reg == X_SI) {
        B(0x81); B(0xFE); W(lo); j1 = jcc8(0x72);       // cmp si, ram_base; jb slow
        if (hi) { B(0x81); B(0xFE); W(hi); *j2 = jcc8(0x73); } else *j2 = 0;
    } else {
        uint8_t m = reg == X_BX ? 0xFF : 0xFE;          // bh / dh
        B(0x80); B(m); B((uint8_t) (lo >> 8)); j1 = jcc8(0x72);
        if (hi) { B(0x80); B(m); B((uint8_t) (hi >> 8)); *j2 = jcc8(0x73); } else *j2 = 0;
    }
    return j1;
}

/*
 * RLC RRC RL RR SLA SRA SRL on a byte of RAM, [reg + disp] (rm: 7 BX, 4
 * SI): the x86 rotate or shift on it in place, then the Z80 flags in AH
 * (S Z P of the byte, H = N = 0, C). Flags in AH before it (materialize):
 * RL and RR take C from there. Gyruss turns its sprites with RL (IY+d) /
 * RR (HL), 145 of them a frame, each an interpreted step before (patch
 * 318: 70% of its time).
 */
static void mem_rot(uint8_t y, uint8_t rm, uint16_t disp) {
    static const uint8_t ext[8] = { 0, 1, 2, 3, 4, 7, 6, 5 };   // rol ror rcl rcr shl sar - shr
    if (y == 2 || y == 3) B(0x9E);                      // sahf: CF = C
    FLAT_ES(); B(0xD0); B(0x80 | (ext[y] << 3) | rm); W(disp);
    if (y <= 3) {
        // (rotates leave S Z P alone: from the byte)
        B(0x19); B(0xFF);                               // sbb di, di (C)
        FLAT_ES(); B(0xF6); B(0x80 | rm); W(disp); B(0xFF);   // test byte [mem], FFh
        B(0x9F);                                        // lahf
        B(0x80); B(0xE4); B(0xC4);                      // and ah, C4h
        B(0xD1); B(0xEF);                               // shr di, 1
        B(0x80); B(0xD4); B(0x00);                      // adc ah, 0
    } else {
        // (shifts set S Z P C as the Z80, H = N = 0)
        B(0x9F);                                        // lahf
        B(0x80); B(0xE4); B(0xC5);                      // and ah, C5h
    }
}

#if defined(GGSWAN_MSX) && defined(MSX_LOW_RAM_NATIVE)
/*
 * msxswan: RLC..SRL on a byte of the low RAM (slot 3's RAM below E000h, in
 * MSX_RAM_BANK behind the RAM window: segment 1000h), the address in BX
 * (rm 7) or SI (rm 4), when its 8 KiB page is slot 3's RAM (msx_keys FFh,
 * not page 7: the internal RAM's). The shift in place through ES, the
 * flags as mem_rot's; *slow: the jump taken otherwise. Uses DI. Thexder
 * turns its pictures with RL (IY+d) there before a level: 29,000 of them,
 * each an interpreted step (a dozen seconds on the WonderSwan).
 */
static void msx_low_rot(uint8_t y, uint8_t areg, uint8_t rm, uint8_t cycles, uint8_t **slow1, uint8_t **slow2) {
    static const uint8_t ext[8] = { 0, 1, 2, 3, 4, 7, 6, 5 };
    B(0x89); B(0xC7 | (areg << 3));                     // mov di, reg
    B(0xC1); B(0xEF); B(13);                            // shr di, 13
    B(0x83); B(0xFF); B(7);                             // cmp di, 7
    *slow1 = jcc8(0x74);                                // je slow
    B(0x80); B(0xBD); W(SA(msx_keys)); B(0xFF);         // cmp byte [di + keys], FFh
    *slow2 = jcc8(0x75);                                // jne slow
    B(0x06); B(0x68); W(0x1000); B(0x07);               // push es; push 1000h; pop es
    if (y == 2 || y == 3) B(0x9E);                      // sahf: CF = C
    B(0x26); B(0xD0); B((uint8_t) (rm | (ext[y] << 3)));   // es: rot/shift byte [reg]
    if (y <= 3) {
        B(0x19); B(0xFF);                               // sbb di, di (C)
        B(0x26); B(0xF6); B(rm); B(0xFF);               // test byte es:[reg], FFh
        B(0x9F);                                        // lahf
        B(0x80); B(0xE4); B(0xC4);                      // and ah, C4h
        B(0xD1); B(0xEF);                               // shr di, 1
        B(0x80); B(0xD4); B(0x00);                      // adc ah, 0
    } else {
        B(0x9F);                                        // lahf
        B(0x80); B(0xE4); B(0xC5);                      // and ah, C5h
    }
    B(0x07);                                            // pop es
    B(0x83); B(0x2E); W(SA(cycles)); B(cycles);
}
#endif

#if defined(GGSWAN_ZX) && !defined(GGSWAN_HOST)
// zxswan: the cell of a byte of the picture (zx_video.inc)
static uint16_t zx_cell(uint16_t a) {
    return a >= 0x5800 ? (uint16_t) (a - 0x5800) : (uint16_t) (((a & 0x1800) >> 3) | (a & 0xFF));
}
// a constant address in the picture, n bytes (1 or 2): when its code map
// says 2 (the picture, no code there) the store is done by the caller
// after this, the cells marked here; else to *slow. 0: not the picture
static int zx_const_screen(uint16_t addr, uint8_t n, uint8_t **slow, uint8_t **slow2) {
    *slow2 = 0;
    if (env->no_fast || addr < 0x4000 || (uint16_t) (addr + n - 1) >= 0x5B00)
        return 0;
    B(0x80); B(0x3E); W(FENV(cmap) + (addr >> SF_CMAP_SHIFT)); B(2);   // cmp byte [cmap + its 64 bytes], 2
    *slow = jcc8(0x75);                                                   // jne slow
    if (n == 2 && ((uint16_t) (addr + 1) >> SF_CMAP_SHIFT) != (addr >> SF_CMAP_SHIFT)) {
        B(0x80); B(0x3E); W(FENV(cmap) + ((uint16_t) (addr + 1) >> SF_CMAP_SHIFT)); B(2);
        *slow2 = jcc8(0x75);
    }
    B(0xC6); B(0x06); W(ZX_DIRTY_ADDR + zx_cell(addr)); B(1);            // mov byte [dirty + cell], 1
    if (n == 2 && zx_cell((uint16_t) (addr + 1)) != zx_cell(addr)) {
        B(0xC6); B(0x06); W(ZX_DIRTY_ADDR + zx_cell((uint16_t) (addr + 1))); B(1);
    }
    B(0xC6); B(0x06); W(ZX_ANY_ADDR); B(1);                               // mov byte [any], 1
    return 1;
}
#endif

// sfswan: a register's 16 bits to a constant address (LD (nn),HL): there,
// unless one of its two bytes is in 16 that have code (the helper then,
// byte by byte). x86 flags destroyed.
static void flat_write16(uint16_t addr, uint8_t xr, uint8_t live) {
    clobber(live);
#if defined(GGSWAN_ZX) && !defined(GGSWAN_HOST)
    uint8_t *zs1 = 0, *zs2 = 0, *zdone = 0;
    if (zx_const_screen(addr, 2, &zs1, &zs2)) {
        B(0x26); B(0x89); B(0x06 | (xr << 3)); W(addr);   // mov es:[addr], reg
        zdone = jcc8(0xEB);
        land8(zs1);
        if (zs2) land8(zs2);
    }
#endif
    uint8_t *slow = 0;
    if (((uint16_t) (addr + 1) >> SF_CMAP_SHIFT) != (addr >> SF_CMAP_SHIFT)) {
        B(0x80); B(0x3E); W(FENV(cmap) + ((uint16_t) (addr + 1) >> SF_CMAP_SHIFT)); B(0);
        slow = jcc8(0x75);                              // jne slow
    }
    B(0x80); B(0x3E); W(FENV(cmap) + (addr >> SF_CMAP_SHIFT)); B(0); // cmp byte [cmap + its 16 bytes], 0
    uint8_t *fast = jcc8(0x74);                         // je fast
    land8(slow);
    // (val is a byte, the helper's operation before it and its address
    // after it: the word at val for the low byte, at val - 1 for the high
    // one, the rest set afterwards)
    // (the first byte with the helper that never stops the block: the
    // second one is to be written too; it stops it for both)
    B(0x89); B(0x06 | (xr << 3)); W(SA(val));
    B(0xC7); B(0x06); W(SA(arg)); W(addr);
    helper(DRC_H_WRITE_MAP);
    B(0x89); B(0x06 | (xr << 3)); W(SA(val) - 1);
    B(0xC7); B(0x06); W(SA(arg)); W((uint16_t) (addr + 1));
    flat_pc();
    helper(DRC_H_WRITE);
    uint8_t *done = jcc8(0xEB);
    land8(fast);
    B(0x26); B(0x89); B(0x06 | (xr << 3)); W(addr);     // mov es:[addr], reg
    land8(done);
#if defined(GGSWAN_ZX) && !defined(GGSWAN_HOST)
    if (zdone) land8(zdone);
#endif
}

// LD (IX + d),r / n (src: x86 8-bit register, or 0xFF with imm)
static void ix_write(uint8_t pre, int8_t d, uint8_t src, uint8_t imm, uint8_t live) {
    if (FLAT) {
        clobber(live);
        ix_addr(pre, d);
        flat_write(X_SI, src, imm);
        return;
    }
    uint8_t keep = hl_es == 1;
    if (!RAM_LINEAR) {
        uint16_t ir = ENV_RAM_IRAM;
        if (!cold_off) {
            uint8_t *j = ix_ram_masked(pre, d, live, 0x73);          // jae cold
            B(0x81); B(0xE7); W(ENV_RAM_MASK);                       // and di, ram_mask
            if (src == 0xFF) { B(0xC6); B(0x85); W(ir); B(imm); }
            else { B(0x88); B(0x85 | (src << 3)); W(ir); }
            cold_add(j, here(), COLD_IX_WR, src, keep, 0, imm);
            hl_es = keep;
            return;
        }
        uint8_t *f = ix_ram_masked(pre, d, live, 0x72);              // jb fast
        if (src == 0xFF) { B(0xC6); B(0x06); W(SA(val)); B(imm); }
        else { B(0x88); B(0x06 | (src << 3)); W(SA(val)); }
        B(0x89); B(0x36); W(SA(arg));                                // mov [arg], si
        helper(DRC_H_WRITE);
        if (keep) seg_hl(0);
        uint8_t *done = jcc8(0xEB);
        land8(f);
        B(0x81); B(0xE7); W(ENV_RAM_MASK);                           // and di, ram_mask
        if (src == 0xFF) { B(0xC6); B(0x85); W(ir); B(imm); }
        else { B(0x88); B(0x85 | (src << 3)); W(ir); }
        land8(done);
        hl_es = keep;
        return;
    }
    uint16_t disp = (uint16_t) (d + (int16_t) env->ram_delta);
    if (!cold_off) {
        uint8_t *j = ix_ram_cold(pre, live, d);
        if (src == 0xFF) { B(0xC6); B(0x84); W(disp); B(imm); }
        else { B(0x88); B(0x84 | (src << 3)); W(disp); }
        cold_add(j, here(), COLD_IX_WR, src, keep, d, imm);
        hl_es = keep;
        return;
    }
    uint8_t *f = ix_ram(pre, live, d);
    if (d) { B(0x8D); B(0x74); B((uint8_t) d); }           // lea si, [si + d]
    if (src == 0xFF) { B(0xC6); B(0x06); W(SA(val)); B(imm); }
    else { B(0x88); B(0x06 | (src << 3)); W(SA(val)); }
    B(0x89); B(0x36); W(SA(arg));                           // mov [arg], si
    helper(DRC_H_WRITE);
    if (keep) seg_hl(0);   // (ES for HL again: both ways leave it so)
    uint8_t *done = jcc8(0xEB);
    land8(f);
    if (src == 0xFF) { B(0xC6); B(0x84); W(disp); B(imm); }
    else { B(0x88); B(0x84 | (src << 3)); W(disp); }
    land8(done);
    hl_es = keep;
}

/*
 * Write a byte to the address in BX (HL) or SI. src: x86 8-bit register,
 * or 0xFF with imm. Work RAM directly, anything else through the helper.
 */
static void write_byte(uint8_t addr_reg, uint8_t src, uint8_t imm, uint8_t live) {
    clobber(live);
    if (FLAT) {
        flat_write(addr_reg, src, imm);
        return;
    }
    uint16_t neg_base = (uint16_t) (0u - ENV_RAM_BASE);
    if (!env->no_fast) {
        /*
         * Work RAM first, reached by the jump taken (3 cycles; falling
         * into it and jumping over the helper's call afterwards was 5),
         * one comparison for SI too (C000-DFFF + 4000h wraps to
         * 0000-1FFF). And ES stays HL's: the other way sets it again
         * after the helper (a mapper register may have been written), so
         * that a copy loop (LD A,(HL) / LD (DE),A / INC HL / INC DE) does
         * not load it on every turn. (2, ES for HL - 1: still true, or
         * better.)
         */
        uint8_t keep = hl_es;
        uint16_t d = ENV_RAM_IRAM;
        if (addr_reg == X_BX) { B(0x8D); B(0xB7); W(neg_base); }        // lea si, [bx - ram_base]
        else { B(0x8D); B(0xBC); W(neg_base); }                         // lea di, [si - ram_base]
        B(0x81); B(addr_reg == X_BX ? 0xFE : 0xFF); W(ENV_RAM_WIN);     // cmp si / di, ram_win
        if (!cold_off) {
            uint8_t *slow = jcc8(0x73);                                 // jae cold
            uint8_t m = addr_reg == X_BX ? 0x84 : 0x85;
            if (!RAM_LINEAR) { B(0x81); B(addr_reg == X_BX ? 0xE6 : 0xE7); W(ENV_RAM_MASK); }
            if (src == 0xFF) { B(0xC6); B(m); W(d); B(imm); }
            else { B(0x88); B(m | (src << 3)); W(d); }
            cold_add(slow, here(), COLD_WRITE, addr_reg, src, (int8_t) keep, imm);
            hl_es = keep;
            return;
        }
        uint8_t *fast = jcc8(0x72);                                     // jb fast
        if (src == 0xFF) { B(0xC6); B(0x06); W(SA(val)); B(imm); }
        else { B(0x88); B(0x06 | (src << 3)); W(SA(val)); }
        B(0x89); B(0x06 | (addr_reg << 3)); W(SA(arg));                 // mov [arg], reg
        helper(DRC_H_WRITE);
        if (keep) seg_hl(0);
        uint8_t *done = jcc8(0xEB);
        land8(fast);
        // [si + d] with SI = BX - ram_base, or [di + d] with DI = SI - ram_base
        uint8_t m = addr_reg == X_BX ? 0x84 : 0x85;
        if (!RAM_LINEAR) { B(0x81); B(addr_reg == X_BX ? 0xE6 : 0xE7); W(ENV_RAM_MASK); }
        if (src == 0xFF) { B(0xC6); B(m); W(d); B(imm); }
        else { B(0x88); B(m | (src << 3)); W(d); }
        land8(done);
        hl_es = keep;
        return;
    }
    uint8_t rm = addr_reg == X_BX ? 7 : 4;   // [bx+d16] / [si+d16]
    uint8_t *j1, *j2, *j3;
    if (addr_reg == X_BX) {
        B(0x8D); B(0xB7); W(neg_base);                     // lea si, [bx - ram_base]
        B(0x81); B(0xFE); W(ENV_RAM_WIN); j1 = jcc8(0x73); // cmp si, ram_win; jae slow
        j2 = 0;
        uint16_t d = ENV_RAM_IRAM;
        if (!RAM_LINEAR) { B(0x81); B(0xE6); W(ENV_RAM_MASK); }
        if (src == 0xFF) { B(0xC6); B(0x84); W(d); B(imm); }
        else { B(0x88); B(0x84 | (src << 3)); W(d); }
    } else if (RAM_LINEAR) {
        B(0x81); B(0xFE); W(ENV_RAM_BASE); j1 = jcc8(0x72);
        j2 = 0;
        if (ENV_RAM_END) { B(0x81); B(0xFE); W(ENV_RAM_END); j2 = jcc8(0x73); }   // (msxswan: none, E000h-FFFFh)
        if (src == 0xFF) { B(0xC6); B(0x80 | rm); W(env->ram_delta); B(imm); }
        else { B(0x88); B(0x80 | (src << 3) | rm); W(env->ram_delta); }
    } else {
        B(0x8D); B(0xBC); W(neg_base);                     // lea di, [si - ram_base]
        B(0x81); B(0xFF); W(ENV_RAM_WIN); j1 = jcc8(0x73); // cmp di, ram_win; jae slow
        j2 = 0;
        B(0x81); B(0xE7); W(ENV_RAM_MASK);                 // and di, ram_mask
        uint16_t d = ENV_RAM_IRAM;
        if (src == 0xFF) { B(0xC6); B(0x85); W(d); B(imm); }
        else { B(0x88); B(0x85 | (src << 3)); W(d); }
    }
    j3 = jcc8(0xEB);
    land8(j1); if (j2) land8(j2);
    if (src == 0xFF) { B(0xC6); B(0x06); W(SA(val)); B(imm); }
    else { B(0x88); B(0x06 | (src << 3)); W(SA(val)); }
    B(0x89); B(0x06 | (addr_reg << 3)); W(SA(arg));   // mov [arg], reg
    helper(DRC_H_WRITE);
    land8(j3);
    if (addr_reg == X_BX) hl_es = 0;
#ifdef GGSWAN_COLECO
    if (c_cv_megacart) hl_es = 0;
#endif
}

/*
 * A mapper register write that leaves the block's own slot (and slot 0)
 * alone: the block may go on and its exits stay linked (links to the
 * other slots check the bank anyway). FFFC (cartridge RAM) and FFFF
 * change slot 2, FFFE slot 1, FFFD slot 0.
 */
static int map_write_safe(uint16_t addr) {
    if (env->codemasters) {
        if (addr >= 0xC000 || (addr & 0x3FFF)) return 1;
        uint8_t slot = addr >> 14;
        return slot != 0 && slot != (block_pc >> 14);
    }
    if (addr < 0xFFFC) return 1;
    uint8_t slot = addr == 0xFFFD ? 0 : addr == 0xFFFE ? 1 : 2;
    return slot != 0 && slot != (block_pc >> 14);
}

static void write_const(uint16_t addr, uint8_t src, uint8_t live) {
#if defined(GGSWAN_MSX) && defined(MSX_LOW_RAM_NATIVE)
    // (C000h-DFFFh only: below, the mappers' registers, which the native
    // bank switches further on take - Parodius's SCC writes went to the
    // helper with all of 0000h-DFFFh here)
    if (!env->no_fast && addr >= 0xC000u && addr < 0xE000u) {
        clobber(live);
        B(0x80); B(0x3E); W(SA(msx_keys) + (addr >> 13)); B(0xFF);
        uint8_t *slow = jcc8(0x75);
        B(0x06); B(0x68); W(0x1000); B(0x07);
        B(0x26); B(0x88); B(0x06 | (src << 3)); W(addr);
        B(0x07);
        uint8_t *done = jcc8(0xEB);
        land8(slow);
        B(0x88); B(0x06 | (src << 3)); W(SA(val));
        B(0xC7); B(0x06); W(SA(arg)); W(addr);
        helper(DRC_H_WRITE);
        if (hl_es) seg_hl(0);
        land8(done);
        return;
    }
#endif
    if (FLAT) {
        clobber(live);
#if defined(GGSWAN_ZX) && !defined(GGSWAN_HOST)
        uint8_t *zs1 = 0, *zs2 = 0, *zdone = 0;
        if (zx_const_screen(addr, 1, &zs1, &zs2)) {
            B(0x26);
            if (src == X_AX) { B(0xA2); }
            else { B(0x88); B(0x06 | (src << 3)); }
            W(addr);
            zdone = jcc8(0xEB);
            land8(zs1);
        }
#endif
        B(0x80); B(0x3E); W(FENV(cmap) + (addr >> SF_CMAP_SHIFT)); B(0);   // cmp byte [cmap + its 16 bytes], 0
        uint8_t *fast = jcc8(0x74);
        B(0x88); B(0x06 | (src << 3)); W(SA(val));
        B(0xC7); B(0x06); W(SA(arg)); W(addr);
        flat_pc();
        helper(DRC_H_WRITE);
        uint8_t *done = jcc8(0xEB);
        land8(fast);
        B(0x26);
        if (src == X_AX) { B(0xA2); }
        else { B(0x88); B(0x06 | (src << 3)); }
        W(addr);
        land8(done);
#if defined(GGSWAN_ZX) && !defined(GGSWAN_HOST)
        if (zdone) land8(zdone);
#endif
        return;
    }
    if ((uint16_t) (addr - ENV_RAM_BASE) < ENV_RAM_WIN
        || (env->codemasters && (uint16_t) (addr - ENV_RAM_BASE) < ENV_RAM_RWIN)) {
        uint16_t a = (uint16_t) ((addr & ENV_RAM_MASK) + ENV_RAM_IRAM);
        if (src == X_AX) { B(0xA2); }
        else { B(0x88); B(0x06 | (src << 3)); }
        W(a);
        return;
    }
#ifdef GGSWAN_COLECO
    if (c_cv_megacart && addr >= 0xFFC0) {
        // MegaCart: a write there selects the bank, as a read does (z80_write)
        clobber(live);
        B(0x88); B(0x06 | (src << 3)); W(SA(val));       // mov [val], src
        B(0xC7); B(0x06); W(SA(arg)); W(addr);           // mov word [arg], addr
        helper(DRC_H_WRITE);
        hl_es = 0;
        return;
    }
#endif
    if (c_rom_wr_ignore)
        return;   // writes outside work RAM (BIOS, expansion, ROM) are ignored
    clobber(live);
    uint8_t *same = 0;
#ifdef GGSWAN_MSX
    uint8_t *msx_done = 0;
    // msx_reg: the register (0-3, rec_pad[4 + reg], map_pend bit), the
    // first page it maps, how many (2: ASCII16)
    uint8_t msx_reg = 0xFF, msx_pg = 0, msx_np = 1;
    switch (env->no_fast ? 0 : env->msx_map_lin) {
    case MSX_LIN_SCC:
        if ((addr & 0x1800) == 0x1000 && addr >= 0x5000 && addr < 0xB800) {
            msx_reg = (uint8_t) ((addr - 0x5000) >> 13); msx_pg = (uint8_t) (addr >> 13);
        }
        break;
    case MSX_LIN_KONAMI:
        if (addr >= 0x6000 && addr < 0xC000) {
            msx_reg = (uint8_t) ((addr - 0x4000) >> 13); msx_pg = (uint8_t) (addr >> 13);
        }
        break;
    case MSX_LIN_ASCII8:
        if (addr >= 0x6000 && addr < 0x8000) {
            msx_reg = (uint8_t) ((addr >> 11) & 3); msx_pg = (uint8_t) (2 + msx_reg);
        }
        break;
    case MSX_LIN_ASCII16:
        if (addr >= 0x6000 && addr < 0x7800) {
            msx_reg = addr >= 0x7000 ? 2 : 0; msx_pg = (uint8_t) (2 + msx_reg); msx_np = 2;
        }
        break;
    }
    if (msx_reg != 0xFF && msx_pg != (block_pc >> 13)
        && (msx_np == 1 || msx_pg + 1 != (block_pc >> 13))) {
        /*
         * msxswan, a MegaROM of up to 128 KiB with a power of 2 of banks
         * (all its banks reached by a segment: the linear area, or ROM1 up
         * to 64 KiB): a bank register of other pages than the block's,
         * written here. The pages' segments and keys (when the register's
         * page and theirs show the cartridge: key 1..FCh), the value kept
         * in rec_pad[4 + reg] and map_pend bit reg: drc_map_sync writes it
         * again in C (z80_write, the mapper's state) before the next
         * helper, lookup or interpreter step. Konami SCC's 9000h with 3Fh
         * in its 6 low bits (the SCC on): the helper. Salamander: some 30
         * a frame.
         */
        uint8_t s = msx_reg, p = msx_pg, ap = (uint8_t) (addr >> 13);
        B(0x88); B(0x06 | (src << 3)); W(SA(rec_pad) + 4 + s);   // mov [rec_pad + 4 + s], src
        B(0x50);                                                 // push ax
        B(0xA0); W(SA(rec_pad) + 4 + s);                         // mov al, [rec_pad + 4 + s]
        uint8_t *h[4] = { 0, 0, 0, 0 };
        uint8_t nh = 0;
        if (env->msx_map_lin == MSX_LIN_SCC && s == 2) {
            B(0x88); B(0xC4);                                    // mov ah, al
            B(0x80); B(0xE4); B(0x3F);                           // and ah, 3Fh
            B(0x80); B(0xFC); B(0x3F);                           // cmp ah, 3Fh
            h[nh++] = jcc8(0x74);                                // je helper
        }
        // (the register's page, then the pages it maps: on the cartridge)
        for (uint8_t q = 0; q <= msx_np; q++) {
            uint8_t pg = q == 0 ? ap : (uint8_t) (p + q - 1);
            if (q > 0 && pg == ap)
                continue;
            B(0x8A); B(0x26); W(SA(msx_keys) + pg);              // mov ah, [msx_keys + pg]
            if (LOW_SP) {
                // (the cartridge's keys with MSX_LOW_KEY: 81h-FCh)
                B(0x80); B(0xEC); B(MSX_LOW_KEY + 1);            // sub ah, 81h
                B(0x80); B(0xFC); B(MSX_LOW_KEYS - 1);           // cmp ah, 7Ch
            } else {
                B(0xFE); B(0xCC);                                // dec ah
                B(0x80); B(0xFC); B(0xFC);                       // cmp ah, FCh
            }
            h[nh++] = jcc8(0x73);                                // jae helper (BIOS, empty, RAM)
        }
        if (msx_np == 2) { B(0xD0); B(0xE0); }                   // shl al, 1 (16 KiB banks)
        B(0x24); B(env->msx_bank_mask);                          // and al, mask (the bank)
        B(0x80); B(0x0E); W(SA(map_pend)); B((uint8_t) (1u << s));   // or byte [map_pend], 1 << s
        B(0x88); B(0xC4);                                        // mov ah, al
        if (LOW_SP) { B(0x80); B(0xC4); B(MSX_LOW_KEY + 1); }   // add ah, 81h (the key, flagged)
        else { B(0xFE); B(0xC4); }                               // inc ah
        B(0x88); B(0x26); W(SA(msx_keys) + p);                   // mov [msx_keys + p], ah
        if (msx_np == 2) {
            B(0xFE); B(0xC4);                                    // inc ah (the bank after it)
            B(0x88); B(0x26); W(SA(msx_keys) + p + 1);           // mov [msx_keys + p + 1], ah
        }
        B(0x88); B(0xC4);                                        // mov ah, al
        B(0x30); B(0xC0);                                        // xor al, al
        B(0xD1); B(0xE0);                                        // shl ax, 1 (bank << 9)
        B(0x05); W((uint16_t) (env->msx_bank_base - ((uint16_t) p << 9)));   // add ax, base - (p << 9)
        B(0xA3); W(SA(segtab) + 2u * p);                         // mov [segtab + 2p], ax
        if (msx_np == 2) { B(0xA3); W(SA(segtab) + 2u * (p + 1)); }   // (bank + 1, page + 1: the same)
        B(0x58);                                                 // pop ax
        msx_done = jcc8(0xEB);                                   // jmp done
        for (uint8_t i = 0; i < nh; i++)
            land8(h[i]);
        B(0x58);                                                 // pop ax
    }
#endif
    if (!env->codemasters && addr >= 0xFFFD && env->psg_queue) {
        // a bank register written with the bank it maps already (a
        // quarter of the mapper writes in Super Monaco GP II, Aladdin,
        // Shinobi): the RAM mirror only, no helper. drc_st.keys[1..3]: the
        // banks of slots 0-2 (as mapped, % ROM banks: a value past the ROM
        // takes the helper); slot 2 only while it is ROM (keys[0] == 0)
        uint8_t k = addr - 0xFFFC;
        uint8_t *other = 0;
        if (k == 3) {
            B(0x80); B(0x3E); W(SA(keys)); B(0);     // cmp byte [keys], 0
            other = jcc8(0x75);                      // jne helper
        }
        B(0x3A); B(0x06 | (src << 3)); W(SA(keys) + k);   // cmp r8, [keys + k]
        uint8_t *diff = jcc8(0x75);                  // jne helper
        B(0x88); B(0x06 | (src << 3)); W((addr & 0x1FFF) + 0xC000 + env->ram_delta);   // mirror
        same = jcc8(0xEB);                           // jmp done
        land8(other); land8(diff);
    } else if (env->codemasters && (addr == 0x4000 || addr == 0x8000) && env->psg_queue) {
        uint8_t k = 1 + (addr >> 14);                // keys[2] (slot 1) or keys[3] (slot 2)
        B(0x3A); B(0x06 | (src << 3)); W(SA(keys) + k);   // cmp r8, [keys + k]
        same = jcc8(0x74);                           // je done (same bank already mapped)
    }
    B(0x88); B(0x06 | (src << 3)); W(SA(val));
    uint8_t *mapped = 0;
    uint16_t map_off = env->codemasters
        ? (addr == 0x4000 ? env->map1_off : addr == 0x8000 ? env->map2_off : 0)
        : (addr == 0xFFFE ? env->map1_off : addr == 0xFFFF ? env->map2_off : 0);
    if (map_off && map_write_safe(addr)) {
        // another slot's bank (not slot 0, not the block's own): the
        // routine maps it (drc_rt.c), the C side later; carry: the helper
        call_near(map_off);
        mapped = jcc8(0x73);                         // jnc done
    }
    B(0xC7); B(0x06); W(SA(arg)); W(addr);
    uint8_t is_map = env->codemasters
        ? (addr < 0xC000 && !(addr & 0x3FFF))
        : (addr >= 0xFFFC);
    helper(is_map && map_write_safe(addr) ? DRC_H_WRITE_MAP : DRC_H_WRITE);
    land8(mapped);
    land8(same);
#ifdef GGSWAN_MSX
    if (msx_done) { land8(msx_done); hl_es = 0; }   // (HL's segment may be the page's)
#endif
}

// Read a byte from a constant address into an 8-bit register
static void read_const(uint16_t addr, uint8_t dst) {
    if (FLAT) {
        B(0x26);
        if (dst == X_AX) { B(0xA0); } else { B(0x8A); B(0x06 | (dst << 3)); }
        W(addr);
        return;
    }
    if ((uint16_t) (addr - ENV_RAM_BASE) < ENV_RAM_RWIN) {
        uint16_t a = (uint16_t) ((addr & ENV_RAM_MASK) + ENV_RAM_IRAM);
        if (dst == X_AX) { B(0xA0); } else { B(0x8A); B(0x06 | (dst << 3)); }
        W(a);
        return;
    }
#ifdef GGSWAN_COLECO
    if (c_cv_megacart && addr >= 0xFFC0) {
        clobber(0xFF);
        B(0xC7); B(0x06); W(SA(arg)); W(addr);       // mov word [arg], addr
        helper(DRC_H_CV_BANK);
        hl_es = 0;
        if (dst == X_AX) { B(0xA0); } else { B(0x8A); B(0x06 | (dst << 3)); }
        W(SA(val));
        return;
    }
#endif
    B(0x8E); B(0x06); W((uint16_t) (ENV_SEGTAB + (addr >> (ENV_SEGTAB_1K ? 10 : 13)) * 2));
    hl_es = 0;
    B(0x26);
    if (dst == X_AX) { B(0xA0); } else { B(0x8A); B(0x06 | (dst << 3)); }
    W(addr);
}

static void read_const16(uint16_t addr, uint8_t dst) {
    if (FLAT) {
        B(0x26); B(0x8B); B(0x06 | (dst << 3)); W(addr);
        return;
    }
    if ((uint16_t) (addr - ENV_RAM_BASE) < ENV_RAM_RWIN && (addr & ENV_RAM_MASK) < ENV_RAM_MASK) {
        B(0x8B); B(0x06 | (dst << 3)); W((uint16_t) ((addr & ENV_RAM_MASK) + ENV_RAM_IRAM));
        return;
    }
#ifdef GGSWAN_COLECO
    if (c_cv_megacart && addr >= 0xFFBF) {
        clobber(0xFF);
        if (addr == 0xFFBF) {
            B(0x8E); B(0x06); W((uint16_t) (ENV_SEGTAB + 63 * 2));
            B(0x26); B(0x8B); B(0x36); W(0xFFBF);        // mov si, es:[FFBFh]
            B(0x56);                                     // push si
        } else {
            B(0xC7); B(0x06); W(SA(arg)); W(addr);
            helper(DRC_H_CV_BANK);
            B(0xFF); B(0x36); W(SA(val));                // push word [val]
        }
        if (addr != 0xFFFF) {
            B(0xC7); B(0x06); W(SA(arg)); W((uint16_t) (addr + 1));
            helper(DRC_H_CV_BANK);
        }
        B(0x5F);                                         // pop di (low byte)
        B(0x50);                                         // push ax
        B(0x89); B(0xF8);                                // mov ax, di
        if (addr == 0xFFFF) {
            B(0x8E); B(0x06); W(ENV_SEGTAB);             // mov es, [segtab] (BIOS)
            B(0x26); B(0x8A); B(0x26); W(0x0000);        // mov ah, es:[0000h]
        } else {
            B(0x8A); B(0x26); W(SA(val));                // mov ah, [val]
        }
        B(0x89); B(0xC0 | dst);                          // mov dst, ax
        B(0x58);                                         // pop ax
        hl_es = 0;
        return;
    }
#endif
    // (the two bytes on two pages of the segment table - 1 KiB ones in
    // cvswan, 8 KiB elsewhere (patch 560: LD HL,(DFFFh) took its second
    // byte from past the page's segment): one at a time)
    if ((addr & (ENV_SEGTAB_1K ? 0x03FFu : 0x1FFFu)) == (ENV_SEGTAB_1K ? 0x03FFu : 0x1FFFu)) {
        B(0x50);                                         // push ax
        read_const(addr, 0);                             // mov al, [addr]
        read_const((uint16_t) (addr + 1), 4);            // mov ah, [addr + 1]
        B(0x89); B(0xC0 | dst);                          // mov dst, ax
        B(0x58);                                         // pop ax
        return;
    }
    B(0x8E); B(0x06); W((uint16_t) (ENV_SEGTAB + (addr >> (ENV_SEGTAB_1K ? 10 : 13)) * 2));
    hl_es = 0;
    B(0x26); B(0x8B); B(0x06 | (dst << 3)); W(addr);
}

/*
 * Fast path of a write to the VDP data port (VRAM; CRAM goes to *slow1).
 * The Game Gear VRAM is the WS tile memory: tile data needs nothing more;
 * name table writes also update the WS screen map (routine at
 * nt_stub_off), sprite table writes mark the sprites to be rebuilt.
 * src: x86 8-bit register. x86 flags destroyed; uses SI and DI.
 */
static void vram_fast(uint8_t src, uint8_t **slow1, uint8_t inl) {
    B(0x80); B(0x3E); W(VA(code)); B(3);                 // cmp byte [code], 3
    uint8_t *cram_end = 0;
    int8_t cram_cold = -1;
    if (env->cram_off && inl && COLD_FREE()) {
        // CRAM (rare: palettes): the routine in the cold tail
        uint8_t *j = jcc8(0x74);                         // je cold
        cram_cold = (int8_t) cold_n;
        cold_add(j, 0, COLD_CRAM, src, 0, 0, 0);         // (resume: at the end)
        *slow1 = 0;
    } else if (env->cram_off) {
        // CRAM: the routine (no slow path left)
        uint8_t *not_cram = jcc8(0x75);                  // jne
        B(0x88); B(0x06 | (src << 3)); W(SA(val));       // mov [val], src
        call_near(env->cram_off);
        cram_end = jcc8(0xEB);
        land8(not_cram);
        *slow1 = 0;
    } else {
        *slow1 = jcc8(0x74);                             // je slow (CRAM)
    }
    B(0x8B); B(0x36); W(VA(addr));                       // mov si, [addr]
    B(0x81); B(0xE6); W(0x3FFF);                         // and si, 3FFFh
    if (env->cls_off) {
        // the page class (main.c) first: tile data written here; the name
        // table, the sprite table, deferred writes (the log): the routine,
        // which stores the byte itself (from read_buffer)
        B(0x88); B(0x06 | (src << 3)); W(VA(read_buffer));   // mov [read_buffer], src
        B(0x89); B(0xF7);                                // mov di, si
        B(0xC1); B(0xEF); B(0x08);                       // shr di, 8
        B(0xF6); B(0x85); W(SA(vram_class)); B(0x0B);    // test byte [di + class], 0Bh
        uint8_t *plain = jcc8(0x74);                     // jz (tile data)
        // deferred, the byte after the last one logged (Sailor Moon S's
        // tiles, a byte an OUT, ~190 a frame): appended here, as the
        // routine's first case, without the call (in blocks: inl)
        uint8_t *r1 = 0, *r2 = 0, *r3 = 0, *done1 = 0, *done2 = 0, *done3 = 0;
        if (inl) {
            B(0xF6); B(0x85); W(SA(vram_class)); B(0x08); // test byte [di + class], 8
            uint8_t *live = jcc8(0x74);                  // jz live
            B(0x3B); B(0x36); W(SA(log_next));           // cmp si, [log_next]
            r2 = jcc8(0x75);                             // jne routine
            B(0x8B); B(0x3E); W(SA(log_top));            // mov di, [log_top]
            B(0x3B); B(0x3E); W(SA(log_end));            // cmp di, [log_end]
            r3 = jcc8(0x73);                             // jae routine
            B(0x88); B(0x05 | (src << 3));               // mov [di], src
            B(0x47);                                     // inc di
            B(0x89); B(0x3E); W(SA(log_top));            // mov [log_top], di
            B(0x8B); B(0x3E); W(SA(log_last));           // mov di, [log_last]
            B(0xFE); B(0x45); B(0x02);                   // inc byte [di + 2]
            B(0x80); B(0x7D); B(0x02); B(0xFF);          // cmp byte [di + 2], FFh
            uint8_t *full = jcc8(0x74);                  // je full
            B(0xFF); B(0x06); W(SA(log_next));           // inc word [log_next]
            done1 = jcc8(0xEB);
            land8(full);
            B(0xC7); B(0x06); W(SA(log_next)); W(0xFFFF); // mov word [log_next], FFFFh
            done2 = jcc8(0xEB);
            // live, the sprite table alone (Sonic sends its 64 Y and
            // the X and tile of each sprite in use a byte an OUT, every
            // frame): stored here, as the routine does (inl bit 1: OUT
            // (n),A; with it OUT (C),r's short jump over all this would
            // not reach)
            land8(live);
            if (inl & 2) {
                B(0xF6); B(0x85); W(SA(vram_class)); B(0x01); // test byte [di + class], 1
                r1 = jcc8(0x75);                         // jnz routine (name table)
                B(0x88); B(0x84 | (src << 3)); W(env->vram_addr);    // mov [si + vram], src
                B(0xC6); B(0x06); W(SA(sprites_dirty)); B(1);    // sprites_dirty = 1
                done3 = jcc8(0xEB);
            }
            land8(r1); land8(r2); land8(r3);
        }
        call_near(env->cls_off);
        uint8_t *done = jcc8(0xEB);
        land8(plain);
        B(0x88); B(0x84 | (src << 3)); W(env->vram_addr);    // mov [si + vram], src
        land8(done);
        if (done1) { land8(done1); land8(done2); land8(done3); }
        B(0x46);                                         // inc si
        B(0x81); B(0xE6); W(0x3FFF);                     // and si, 3FFFh
        B(0x89); B(0x36); W(VA(addr));                   // mov [addr], si
        B(0xC6); B(0x06); W(VA(latch_full)); B(0);       // mov byte [latch_full], 0
        land8(cram_end);
        if (cram_cold >= 0) cold[cram_cold].resume_off = here();
        return;
    }
    B(0x88); B(0x84 | (src << 3)); W(env->vram_addr);    // mov [si + vram], src
    B(0x88); B(0x06 | (src << 3)); W(VA(read_buffer));   // mov [read_buffer], src
    // the page class (main.c): 1 name table, 2 sprite table, 0 tile data
    B(0x89); B(0xF7);                                    // mov di, si
    B(0xC1); B(0xEF); B(0x08);                           // shr di, 8
    B(0xF6); B(0x85); W(SA(vram_class)); B(3);           // test byte [di + class], 3
    uint8_t *plain = jcc8(0x74);                         // jz (tile data)
    B(0xF6); B(0x85); W(SA(vram_class)); B(1);           // test byte [di + class], 1
    uint8_t *not_nt = jcc8(0x74);                        // jz
    call_near(env->nt_stub_off);                         // name table
    uint8_t *after = jcc8(0xEB);
    land8(not_nt);
    B(0xC6); B(0x06); W(SA(sprites_dirty)); B(1);        // sprites_dirty = 1
    land8(after);
    land8(plain);
    B(0x46);                                             // inc si
    B(0x81); B(0xE6); W(0x3FFF);                         // and si, 3FFFh
    B(0x89); B(0x36); W(VA(addr));                       // mov [addr], si
    B(0xC6); B(0x06); W(VA(latch_full)); B(0);           // mov byte [latch_full], 0
    land8(cram_end);
    if (cram_cold >= 0) cold[cram_cold].resume_off = here();
}

/*
 * Routine for a VRAM byte that is not plain tile data (at env->cls_off),
 * called by the VRAM paths before the byte is stored, with SI = VRAM
 * address, DI = its page, the byte in read_buffer. Deferred (class bit 3,
 * main.c): the byte goes to the log, joined to the last entry when it
 * follows it; a full log is written now (helper SYNC) and the byte goes to
 * the empty one. Otherwise (the sprite table, or X4 classes): stored, then
 * the name table routine or sprites_dirty = 1. Keeps SI and the registers.
 */
uint16_t drc_emit_cls_stub(const drc_env_t *e, uint8_t *out, uint16_t out_off) {
    env_cache(e);
    o = o_start = out; o_base = out_off;
    B(0xF6); B(0x85); W(SA(vram_class)); B(8);       // test byte [di + class], 8
    uint8_t *deferred = jcc8(0x75);                  // jnz deferred
    // live: stored, then the name table routine or sprites_dirty; the
    // byte already there: nothing to do (the screen map and the sprites
    // are those of VRAM as it is; Sonic sends a row and a column of its
    // map again on every frame it scrolls)
    B(0x50);                                         // push ax
    B(0xA0); W(VA(read_buffer));                     // mov al, [read_buffer]
    B(0x38); B(0x84); W(e->vram_addr);               // cmp [si + vram], al
    uint8_t *same = jcc8(0x74);                      // je same
    B(0x88); B(0x84); W(e->vram_addr);               // mov [si + vram], al
    B(0x58);                                         // pop ax
    B(0xF6); B(0x85); W(SA(vram_class)); B(1);       // test byte [di + class], 1
    uint8_t *sat = jcc8(0x74);                       // jz sat
    B(0xE9); W((uint16_t) (e->nt_stub_off - (o_base + (uint16_t) (o - o_start) + 2)));   // jmp NT
    land8(sat);
    B(0xC6); B(0x06); W(SA(sprites_dirty)); B(1);    // sprites_dirty = 1
    B(0xC3);                                         // ret
    land8(same);
    B(0x58);                                         // pop ax
    B(0xC3);                                         // ret
    land8(deferred);
    // the byte that follows the last entry this routine made (log_next):
    // joined to it without saving registers
    B(0x3B); B(0x36); W(SA(log_next));               // cmp si, [log_next]
    uint8_t *s1 = jcc8(0x75);                        // jne slow
    B(0x8B); B(0x3E); W(SA(log_top));                // mov di, [log_top]
    B(0x3B); B(0x3E); W(SA(log_end));                // cmp di, [log_end]
    uint8_t *s2 = jcc8(0x73);                        // jae slow
    B(0x50);                                         // push ax
    B(0xA0); W(VA(read_buffer));                     // mov al, [read_buffer]
    B(0x88); B(0x05);                                // mov [di], al
    B(0x58);                                         // pop ax
    B(0x47);                                         // inc di
    B(0x89); B(0x3E); W(SA(log_top));                // mov [log_top], di
    B(0x8B); B(0x3E); W(SA(log_last));               // mov di, [log_last]
    B(0xFE); B(0x45); B(0x02);                       // inc byte [di + 2]
    B(0x80); B(0x7D); B(0x02); B(0xFF);              // cmp byte [di + 2], 255
    uint8_t *f255 = jcc8(0x74);                      // je full entry
    B(0xFF); B(0x06); W(SA(log_next));               // inc word [log_next]
    B(0xC3);                                         // ret
    land8(f255);
    B(0xC7); B(0x06); W(SA(log_next)); W(0xFFFF);    // mov word [log_next], FFFFh
    B(0xC3);                                         // ret
    land8(s1); land8(s2);
    uint8_t *retry = o;
    B(0x50); B(0x53); B(0x51); B(0x57);              // push ax, bx, cx, di
    B(0xA0); W(VA(read_buffer));                     // mov al, [read_buffer] (the byte)
    B(0x8B); B(0x1E); W(SA(log_last));               // mov bx, [log_last]
    B(0x09); B(0xDB);                                // or bx, bx
    uint8_t *n1 = jcc8(0x74);                        // jz new
    B(0x8A); B(0x4F); B(0x02);                       // mov cl, [bx + 2] (length)
    B(0x30); B(0xED);                                // xor ch, ch
    B(0x80); B(0xF9); B(0xFF);                       // cmp cl, 255
    uint8_t *n2 = jcc8(0x74);                        // je new
    B(0x89); B(0xDF);                                // mov di, bx
    B(0x01); B(0xCF);                                // add di, cx
    B(0x83); B(0xC7); B(0x03);                       // add di, 3
    B(0x3B); B(0x3E); W(SA(log_top));                // cmp di, [log_top] (the last entry?)
    uint8_t *n3 = jcc8(0x75);                        // jne new
    B(0x8B); B(0x3F);                                // mov di, [bx] (its address)
    B(0x01); B(0xCF);                                // add di, cx
    B(0x39); B(0xF7);                                // cmp di, si (this byte follows it?)
    uint8_t *n4 = jcc8(0x75);                        // jne new
    B(0x8B); B(0x3E); W(SA(log_top));                // mov di, [log_top]
    B(0x3B); B(0x3E); W(SA(log_end));                // cmp di, [log_end]
    uint8_t *f1 = jcc8(0x73);                        // jae full
    B(0x88); B(0x05);                                // mov [di], al
    B(0x47);                                         // inc di
    B(0x89); B(0x3E); W(SA(log_top));                // mov [log_top], di
    B(0xFE); B(0x47); B(0x02);                       // inc byte [bx + 2]
    uint8_t *out1 = jcc8(0xEB);                      // jmp out
    // (here, in reach of the short jumps)
    land8(f1);
    uint8_t *full = o;
    B(0x5F); B(0x59); B(0x5B); B(0x58);              // full: pop di, cx, bx, ax
    B(0xC6); B(0x06); W(SA(op)); B(DRC_H_SYNC);      // mov byte [op], SYNC (the log to VRAM)
    call_near(e->helper_off);                        // (keeps SI, DI, ES, the registers)
    B(0xEB); B((uint8_t) (retry - (o + 1)));         // jmp retry
    land8(n1); land8(n2); land8(n3); land8(n4);
    B(0x8B); B(0x3E); W(SA(log_top));                // new: mov di, [log_top]
    B(0x89); B(0xFB);                                // mov bx, di
    B(0x83); B(0xC3); B(0x04);                       // add bx, 4
    B(0x3B); B(0x1E); W(SA(log_end));                // cmp bx, [log_end]
    B(0x77); B((uint8_t) (full - (o + 1)));          // ja full
    B(0x89); B(0x35);                                // mov [di], si (address)
    B(0xC6); B(0x45); B(0x02); B(0x01);              // mov byte [di + 2], 1
    B(0x88); B(0x45); B(0x03);                       // mov [di + 3], al
    B(0x89); B(0x3E); W(SA(log_last));               // mov [log_last], di
    B(0x89); B(0x1E); W(SA(log_top));                // mov [log_top], bx
    land8(out1);
    // out: the next byte joins this entry (log_next), unless it is full
    B(0x8B); B(0x1E); W(SA(log_last));               // mov bx, [log_last]
    B(0x89); B(0xF7);                                // mov di, si
    B(0x47);                                         // inc di
    B(0x80); B(0x7F); B(0x02); B(0xFF);              // cmp byte [bx + 2], 255
    B(0x75); B(0x03);                                // jne +3
    B(0xBF); W(0xFFFF);                              // mov di, FFFFh
    B(0x89); B(0x3E); W(SA(log_next));               // mov [log_next], di
    B(0x5F); B(0x59); B(0x5B); B(0x58);              // pop di, cx, bx, ax
    B(0xC3);                                         // ret
    return (uint16_t) (o - o_start);
}

/*
 * Routine for OUTI / OUTI that write one whole entry of the name table
 * (at env->ntw_off): Sonic sends a column and a row of its map this way
 * on every frame it scrolls, 54 entries, and through the run routine and
 * the name table routine each took about 200 cycles. Port BEh, not CRAM,
 * an even VRAM address in a page of the live name table alone, the two
 * bytes inside one 8 KiB page: the entry stored and converted (the name
 * table routine), or nothing at all when it is the one already there (the
 * screen map is the one of VRAM as it is), then address, read buffer,
 * latch, HL, B as two OUTIs leave them; CF = 0, AH = the last byte (as
 * the run routine). The same for two bytes of the sprite table (a
 * sprite's X and tile: Super Monaco GP II sends its 64 this way on every
 * frame), stored with sprites_dirty set, or nothing when they are there
 * already. Anything else: CF = 1, nothing done (the caller uses the run
 * routine). Uses SI, DI, ES.
 */
uint16_t drc_emit_ntw_stub(const drc_env_t *e, uint8_t *out, uint16_t out_off, uint16_t *entry_a) {
    env_cache(e);
    o = o_start = out; o_base = out_off;
    uint8_t *f[5]; uint8_t nf = 0;
    // (fail first, the jumps to it go backwards; the entry at + DRC_NTW_ENTRY)
    uint8_t *fail = o;
    B(0xF9);                                         // fail: stc
    B(0xC3);                                         // ret
#ifdef GGSWAN_HOST
#define NFAIL(op) do { if (o + 2 - fail > 128) { extern void abort(void); abort(); } \
        B(op); B((uint8_t) (fail - (o + 1))); } while (0)
#else
#define NFAIL(op) do { B(op); B((uint8_t) (fail - (o + 1))); } while (0)
#endif
    B(0x89); B(0xCE);                                // mov si, cx
    B(0x81); B(0xE6); W(0x00C1);                     // and si, C1h
    B(0x81); B(0xFE); W(0x0080);                     // cmp si, 80h (port BEh)
    NFAIL(0x75);                                      // jne fail
    B(0x80); B(0x3E); W(VA(code)); B(3);             // cmp byte [code], 3
    NFAIL(0x74);                                      // je fail (CRAM)
    B(0x8B); B(0x3E); W(VA(addr));                   // mov di, [addr]
    B(0x81); B(0xE7); W(0x3FFF);                     // and di, 3FFFh
    B(0xF7); B(0xC7); W(0x0001);                     // test di, 1
    NFAIL(0x75);                                      // jnz fail (not a whole entry)
    B(0x89); B(0xFE);                                // mov si, di
    B(0xC1); B(0xEE); B(0x08);                       // shr si, 8
    B(0x80); B(0xBC); W(SA(vram_class)); B(1);       // cmp byte [si + class], 1
    B(0x74); B(0x07);                                // je +7 (the name table)
    B(0x80); B(0xBC); W(SA(vram_class)); B(2);       // cmp byte [si + class], 2
    NFAIL(0x75);                                      // jne fail (not the sprite table either)
    B(0x89); B(0xDE);                                // mov si, bx
    B(0x81); B(0xE6); W(0x1FFF);                     // and si, 1FFFh
    B(0x81); B(0xFE); W(0x1FFE);                     // cmp si, 1FFEh
    NFAIL(0x77);                                      // ja fail (the page ends)
    B(0x89); B(0xDE);                                // mov si, bx
    B(0xC1); B(0xC6); B(0x04);                       // rol si, 4
    B(0x83); B(0xE6); B(0x0E);                       // and si, 14
    B(0x8E); B(0x84); W(SA(segtab));                 // mov es, [si + segtab]
    B(0x26); B(0x8B); B(0x37);                       // mov si, es:[bx] (the entry)
    B(0x83); B(0xC3); B(0x02);                       // add bx, 2
    B(0x80); B(0xED); B(0x02);                       // sub ch, 2
    B(0x26); B(0x8A); B(0x67); B(0xFF);              // mov ah, es:[bx - 1] (the last byte)
    B(0x88); B(0x26); W(VA(read_buffer));            // mov [read_buffer], ah
    B(0xC6); B(0x06); W(VA(latch_full)); B(0);       // mov byte [latch_full], 0
    uint8_t *tail = o;
    B(0x3B); B(0xB5); W(env->vram_addr);             // tail: cmp si, [di + vram]
    uint8_t *same = jcc8(0x74);                      // je same
    B(0x89); B(0xB5); W(env->vram_addr);             // mov [di + vram], si
    B(0x89); B(0xFE);                                // mov si, di
    B(0xC1); B(0xEE); B(0x08);                       // shr si, 8
    B(0x80); B(0xBC); W(SA(vram_class)); B(1);       // cmp byte [si + class], 1
    uint8_t *sat = jcc8(0x75);                       // jne sat
    B(0x89); B(0xFE);                                // mov si, di
    call_near(env->nt_stub_off);                     // (keeps the registers)
    uint8_t *same2 = jcc8(0xEB);                     // jmp same
    land8(sat);
    B(0xC6); B(0x06); W(SA(sprites_dirty)); B(1);    // sat: sprites_dirty = 1
    land8(same2);
    land8(same);
    B(0x83); B(0xC7); B(0x02);                       // add di, 2
    B(0x81); B(0xE7); W(0x3FFF);                     // and di, 3FFFh
    B(0x89); B(0x3E); W(VA(addr));                   // mov [addr], di
    B(0xF8);                                         // clc
    B(0xC3);                                         // ret
#undef NFAIL
    /*
     * The entry for OUTI / OUT (BEh),A: an entry whose tile comes from
     * (HL) and whose second byte is A. Columns draws its two wells this
     * way on every frame, six entries a row and some 200 a frame, the
     * same as the frame before but for the falling column; each took
     * about 250 cycles (the run routine for one byte, the name table
     * routine, the single write). The same conditions and results, AH =
     * the OUTI's byte.
     */
    *entry_a = (uint16_t) (o_base + (o - o_start));
    nf = 0;
    B(0x89); B(0xCE);                                // mov si, cx
    B(0x81); B(0xE6); W(0x00C1);                     // and si, C1h
    B(0x81); B(0xFE); W(0x0080);                     // cmp si, 80h (port BEh)
    f[nf++] = jcc8(0x75);                            // jne fail
    B(0x80); B(0x3E); W(VA(code)); B(3);             // cmp byte [code], 3
    f[nf++] = jcc8(0x74);                            // je fail (CRAM)
    B(0x8B); B(0x3E); W(VA(addr));                   // mov di, [addr]
    B(0x81); B(0xE7); W(0x3FFF);                     // and di, 3FFFh
    B(0xF7); B(0xC7); W(0x0001);                     // test di, 1
    f[nf++] = jcc8(0x75);                            // jnz fail (not a whole entry)
    B(0x89); B(0xFE);                                // mov si, di
    B(0xC1); B(0xEE); B(0x08);                       // shr si, 8
    B(0x80); B(0xBC); W(SA(vram_class)); B(1);       // cmp byte [si + class], 1
    B(0x74); B(0x07);                                // je +7 (the name table)
    B(0x80); B(0xBC); W(SA(vram_class)); B(2);       // cmp byte [si + class], 2
    f[nf++] = jcc8(0x75);                            // jne fail (not the sprite table either)
    B(0x89); B(0xDE);                                // mov si, bx
    B(0xC1); B(0xC6); B(0x04);                       // rol si, 4
    B(0x83); B(0xE6); B(0x0E);                       // and si, 14
    B(0x8E); B(0x84); W(SA(segtab));                 // mov es, [si + segtab]
    B(0x26); B(0x8A); B(0x27);                       // mov ah, es:[bx] (the tile)
    B(0x43);                                         // inc bx
    B(0xFE); B(0xCD);                                // dec ch
    B(0xA2); W(VA(read_buffer));                     // mov [read_buffer], al
    B(0xC6); B(0x06); W(VA(latch_full)); B(0);       // mov byte [latch_full], 0
    B(0x89); B(0xC6);                                // mov si, ax
    B(0xC1); B(0xC6); B(0x08);                       // rol si, 8 (A the second byte)
    B(0xE9); W((uint16_t) (tail - (o + 2)));         // jmp tail
    for (uint8_t i = 0; i < nf; i++) land8(f[i]);
    B(0xF9);                                         // stc
    B(0xC3);                                         // ret
    return (uint16_t) (o - o_start);
}

/*
 * Routine for OUTI / OUTI / OUTI / OUT (BEh),A (entered at env->trow_off):
 * a tile row whose fourth plane is A, the way Sonic (and Sega's other
 * games with 8-color sprites) upload their animated tiles; Sonic's own
 * are 192 rows in one frame, every nine or so. Through the run routine
 * and the single write each row made two entries in the log of deferred
 * tile bytes, of three bytes and of one, about 200 cycles. Port BEh, not
 * CRAM, the four VRAM bytes in deferred tile data, the three source
 * bytes inside one 8 KiB page, room in the log: the four bytes added to
 * the log's open entry when they follow it (up to 254 bytes an entry),
 * else as a new one, then address, read buffer, latch, HL, B as the four
 * instructions leave them; CF = 0, AH = the third byte (the last OUTI's:
 * the flags). Anything else: CF = 1, nothing done (the block runs the
 * instructions as usual). Uses SI, DI, ES.
 */
uint16_t drc_emit_trow_stub(const drc_env_t *e, uint8_t *out, uint16_t out_off) {
    env_cache(e);
    o = o_start = out; o_base = out_off;
    uint8_t *fail = o;
    B(0xF9);                                         // fail: stc
    B(0xC3);                                         // ret
#ifdef GGSWAN_HOST
#define TFAIL(op) do { if (o + 2 - fail > 128) { extern void abort(void); abort(); } \
        B(op); B((uint8_t) (fail - (o + 1))); } while (0)
#else
#define TFAIL(op) do { B(op); B((uint8_t) (fail - (o + 1))); } while (0)
#endif
    B(0x89); B(0xCE);                                // mov si, cx
    B(0x81); B(0xE6); W(0x00C1);                     // and si, C1h
    B(0x81); B(0xFE); W(0x0080);                     // cmp si, 80h (port BEh)
    TFAIL(0x75);                                     // jne fail
    B(0x80); B(0x3E); W(VA(code)); B(3);             // cmp byte [code], 3
    TFAIL(0x74);                                     // je fail (CRAM)
    B(0x89); B(0xDE);                                // mov si, bx
    B(0x81); B(0xE6); W(0x1FFF);                     // and si, 1FFFh
    B(0x81); B(0xFE); W(0x1FFD);                     // cmp si, 1FFDh
    TFAIL(0x77);                                     // ja fail (the page ends)
    B(0x8B); B(0x36); W(VA(addr));                   // mov si, [addr]
    B(0x81); B(0xE6); W(0x3FFF);                     // and si, 3FFFh
    B(0x89); B(0xF7);                                // mov di, si
    B(0xC1); B(0xEF); B(0x08);                       // shr di, 8
    B(0x80); B(0xBD); W(SA(vram_class)); B(8);       // cmp byte [di + class], 8
    TFAIL(0x75);                                     // jne fail
    B(0x8D); B(0x7C); B(0x03);                       // lea di, [si + 3]
    B(0xC1); B(0xEF); B(0x08);                       // shr di, 8
    B(0x80); B(0xBD); W(SA(vram_class)); B(8);       // cmp byte [di + class], 8
    TFAIL(0x75);                                     // jne fail
    B(0x8B); B(0x3E); W(SA(log_top));                // mov di, [log_top]
    B(0x3B); B(0x36); W(SA(log_next));               // cmp si, [log_next]
    uint8_t *new1 = jcc8(0x75);                      // jne new
    B(0x8B); B(0x36); W(SA(log_last));               // mov si, [log_last]
    B(0x80); B(0x7C); B(0x02); B(250);               // cmp byte [si + 2], 250
    uint8_t *new2 = jcc8(0x77);                      // ja new (it would fill up)
    B(0x83); B(0xC7); B(0x04);                       // add di, 4
    B(0x3B); B(0x3E); W(SA(log_end));                // cmp di, [log_end]
    uint8_t *full = jcc8(0x77);                      // ja fail (no room)
    B(0x89); B(0x3E); W(SA(log_top));                // mov [log_top], di
    B(0x83); B(0xEF); B(0x04);                       // sub di, 4
    B(0x80); B(0x44); B(0x02); B(0x04);              // add byte [si + 2], 4 (length)
    B(0x83); B(0x06); W(SA(log_next)); B(0x04);      // add word [log_next], 4
    uint8_t *copy = jcc8(0xEB);                      // jmp copy
    // (a second fail, in reach of the short jumps from here on)
    land8(full);
    fail = o;
    B(0xF9);                                         // fail: stc
    B(0xC3);                                         // ret
    land8(new1); land8(new2);
    B(0x8B); B(0x36); W(VA(addr));                   // new: mov si, [addr]
    B(0x81); B(0xE6); W(0x3FFF);                     // and si, 3FFFh
    B(0x83); B(0xC7); B(0x07);                       // add di, 7
    B(0x3B); B(0x3E); W(SA(log_end));                // cmp di, [log_end]
    TFAIL(0x77);                                     // ja fail (no room)
    B(0x89); B(0x3E); W(SA(log_top));                // mov [log_top], di
    B(0x83); B(0xEF); B(0x07);                       // sub di, 7
    B(0x89); B(0x3E); W(SA(log_last));               // mov [log_last], di (this entry)
    B(0x89); B(0x35);                                // mov [di], si (VRAM address)
    B(0xC6); B(0x45); B(0x02); B(0x04);              // mov byte [di + 2], 4 (length)
    B(0x83); B(0xC7); B(0x03);                       // add di, 3
    B(0x83); B(0xC6); B(0x04);                       // add si, 4
    B(0x89); B(0x36); W(SA(log_next));               // mov [log_next], si
    land8(copy);
    B(0x89); B(0xDE);                                // copy: mov si, bx
    B(0xC1); B(0xC6); B(0x04);                       // rol si, 4
    B(0x83); B(0xE6); B(0x0E);                       // and si, 14
    B(0x8E); B(0x84); W(SA(segtab));                 // mov es, [si + segtab]
    B(0x26); B(0x8B); B(0x37);                       // mov si, es:[bx]
    B(0x89); B(0x35);                                // mov [di], si
    B(0x26); B(0x8A); B(0x67); B(0x02);              // mov ah, es:[bx + 2]
    B(0x88); B(0x65); B(0x02);                       // mov [di + 2], ah
    B(0x88); B(0x45); B(0x03);                       // mov [di + 3], al (A)
    B(0x83); B(0xC3); B(0x03);                       // add bx, 3
    B(0x80); B(0xED); B(0x03);                       // sub ch, 3
    B(0x8B); B(0x36); W(VA(addr));                   // mov si, [addr]
    B(0x83); B(0xC6); B(0x04);                       // add si, 4
    B(0x81); B(0xE6); W(0x3FFF);                     // and si, 3FFFh
    B(0x89); B(0x36); W(VA(addr));                   // mov [addr], si
    B(0xA2); W(VA(read_buffer));                     // mov [read_buffer], al
    B(0xC6); B(0x06); W(VA(latch_full)); B(0);       // mov byte [latch_full], 0
    B(0xF8);                                         // clc
    B(0xC3);                                         // ret
#undef TFAIL
    return (uint16_t) (o - o_start);
}

/*
 * Routine for a run of OUTI (dec: OUTD), shared by the blocks of a code
 * bank. In: DI = k (OUTIs), SI = Z80 address of the run. VRAM uploads
 * through the fast path; returns CF = 0 with the flags of the last OUTI
 * in AH. Anything else (CRAM, another port): CF = 1, with val = OUTIs
 * left, arg = address of the first one left, their cycles added back to
 * the counter (the block calls the STEP helper). Uses SI, DI, ES.
 */
#define OUTI_SHORT 4   // runs up to this long: a byte loop instead of REP MOVSB

uint16_t drc_emit_run_stub(const drc_env_t *e, uint8_t *out, uint16_t out_off, uint8_t dec, uint16_t *one) {
    env_cache(e);
    o = o_start = out; o_base = out_off;
    uint8_t inc = dec ? 0xFF : 0x01;
    B(0x56);                                         // push si (address)
    B(0x57);                                         // push di (k)
    B(0x89); B(0xDE);                                // mov si, bx
    B(0xC1); B(0xC6); B(0x04);                       // rol si, 4
    B(0x83); B(0xE6); B(0x0E);                       // and si, 14
    B(0x8E); B(0x84); W(SA(segtab));                 // mov es, [si + segtab]
    B(0x89); B(0xCE);                                // mov si, cx
    B(0x81); B(0xE6); W(0x00C1);                     // and si, C1h
    B(0x81); B(0xFE); W(0x0080);                     // cmp si, 80h (port BEh)
    uint8_t *after_cmp = o;
    uint8_t *s0 = 0, *to_ctl = 0;
    if (!dec && !env->no_fast && env->ctl_off) {
        B(0x74); B(3);                               // je +3
        B(0xE9); W(0); to_ctl = o - 2;               // jmp CTL (at the end)
    } else
        s0 = jcc8(0x75);                             // jne slow
    uint8_t *to_fast = 0, *to_loop = 0;
    if (!dec && !env->no_fast) {
        B(0xE9); W(0); to_fast = o - 2;              // jmp FAST (at the end)
    } else {
        to_loop = jcc8(0xEB);                        // jmp loop
    }
    // slow (before the loop, in reach of its short jumps): the OUTIs
    // left (DI of them) for the interpreter
    uint8_t *slow1 = o;
    B(0x5F);                                         // pop di
    if (s0) land8(s0);
    uint8_t *slow0 = o;
    B(0x89); B(0x3E); W(SA(val));                    // mov [val], di (count)
    B(0x5E);                                         // pop si (k)
    B(0x29); B(0xFE);                                // sub si, di
    B(0xD1); B(0xE6);                                // shl si, 1
    B(0x89); B(0x36); W(SA(arg));                    // mov [arg], si
    B(0x5E);                                         // pop si (address)
    B(0x01); B(0x36); W(SA(arg));                    // add [arg], si
    B(0x89); B(0xFE);                                // mov si, di
    B(0xC1); B(0xE6); B(0x04);                       // shl si, 4
    B(0x01); B(0x36); W(SA(cycles));                 // add [cycles], si
    B(0xF9);                                         // stc
    B(0xC3);                                         // ret
    if (to_loop) land8(to_loop);
    uint8_t *loop = o;
    B(0x57);                                         // push di
    uint8_t *s1;
    B(0x26); B(0x8A); B(0x27);                       // mov ah, es:[bx]
    vram_fast(4 /* AH */, &s1, 0);   // (the routines: short)
    if (s1) *s1 = (uint8_t) (int8_t) (slow1 - (s1 + 1));   // (backwards)
    B(0x5F);                                         // pop di
    B(0xFE); B(0xCD);                                // dec ch
    B(0x8D); B(0x5F); B(inc);                        // lea bx, [bx +- 1]
    B(0xF7); B(0xC3); W(0x1FFF);                     // test bx, 1FFFh
    uint8_t *noseg = jcc8(0x75);                     // jnz: same ES
    B(0x89); B(0xDE);                                // mov si, bx
    B(0xC1); B(0xC6); B(0x04);                       // rol si, 4
    B(0x83); B(0xE6); B(0x0E);                       // and si, 14
    B(0x8E); B(0x84); W(SA(segtab));                 // mov es, [si + segtab]
    land8(noseg);
    B(0x4F);                                         // dec di
    uint8_t *end = jcc8(0x74);                       // jz end
    B(0xE9); W((uint16_t) (loop - (o + 2)));         // jmp loop
    land8(end);
    uint8_t *flags = o;
    // AH = the last byte: the caller makes the flags of the last OUTI from
    // it when they are live (run_flags), ~a third of the runs' fixed cost
    // in Aladdin's VRAM fill loop, whose flags are dead (OR A after)
    B(0x83); B(0xC4); B(0x04);                       // add sp, 4
    B(0xF8);                                         // clc
    B(0xC3);                                         // ret
#ifdef GGSWAN_HOST
    if (s1 && s1 - slow1 > 128) { extern void abort(void); abort(); }
#endif
    if (to_fast) {
        /*
         * FAST: the whole run to VRAM at once (rep movsb) when it is tile
         * data: not CRAM, no byte in the name table, no wrap at the end of
         * VRAM, the source inside one 8 KiB page. The same results as the
         * loop: VRAM, read buffer, address, latch, sprites to rebuild if it
         * touches the sprite table, HL, B, the flags of the last OUTI.
         */
        uint16_t fast_at = (uint16_t) (o - o_start);
        uint16_t rel = (uint16_t) (fast_at - (uint16_t) (to_fast + 2 - o_start));
        to_fast[0] = (uint8_t) rel;
        to_fast[1] = (uint8_t) (rel >> 8);
        B(0x80); B(0x3E); W(VA(code)); B(3);         // cmp byte [code], 3
        uint8_t *cram = 0;
        uint8_t *not_cram = jcc8(0x75);              // jne (VRAM)
#ifdef GGSWAN_SMS
        if (!dec) {
            /*
             * Master System CRAM (one byte a color, --BBGGRR, mapped to WS
             * color via WS_CRAM_TABLE at E600h): avoids calling STUB_CRAM
             * once per byte through the slow loop (Castle of Illusion).
             */
            B(0x52);                                 // push dx
            B(0x89); B(0xDA);                        // mov dx, bx
            B(0x81); B(0xE2); W(0x1FFF);             // and dx, 1FFFh
            B(0x01); B(0xFA);                        // add dx, di
            B(0x81); B(0xFA); W(0x2000);             // cmp dx, 2000h
            uint8_t *cr_ok = jcc8(0x76);             // jbe ok
            B(0x5A);                                 // pop dx
            B(0xE9); W((uint16_t) (loop - (o + 2))); // jmp loop
            land8(cr_ok);
            B(0x89); B(0xFA);                        // mov dx, di (k)
            B(0x28); B(0xD5);                        // sub ch, dl (B -= k)
            B(0x50);                                 // push ax (A)
            B(0x51);                                 // push cx (BC)
            B(0x89); B(0xF9);                        // mov cx, di (k)
            B(0x8B); B(0x16); W(VA(addr));           // mov dx, [addr]
            uint8_t *cr_loop = o;
            B(0x26); B(0x8A); B(0x07);               // mov al, es:[bx]
            B(0x43);                                 // inc bx
            B(0x88); B(0xC4);                        // mov ah, al (keep raw byte)
            B(0x24); B(0x3F);                        // and al, 3Fh
            B(0x89); B(0xD6);                        // mov si, dx
            B(0x83); B(0xE6); B(0x1F);               // and si, 1Fh
            B(0x88); B(0x84); W(VA(cram));           // mov [si + cram], al
            B(0xD1); B(0xE6);                        // shl si, 1
            B(0x89); B(0xC7);                        // mov di, ax
            B(0x81); B(0xE7); W(0x003F);             // and di, 3Fh
            B(0xD1); B(0xE7);                        // shl di, 1
            B(0x8B); B(0xBD); W(0xE600);             // mov di, [di + WS_CRAM_TABLE]
            B(0x89); B(0xBC); W(SA(pal));            // mov [si + pal], di
            B(0x42);                                 // inc dx
            B(0x49);                                 // dec cx
            B(0x75); B((uint8_t) (cr_loop - (o + 1)));   // jnz loop
            B(0x88); B(0x26); W(VA(read_buffer));    // mov [read_buffer], ah
            B(0x81); B(0xE2); W(0x3FFF);             // and dx, 3FFFh
            B(0x89); B(0x16); W(VA(addr));           // mov [addr], dx
            B(0xC6); B(0x06); W(VA(latch_full)); B(0);   // mov byte [latch_full], 0
            B(0xC6); B(0x06); W(SA(pal_dirty)); B(1);    // mov byte [pal_dirty], 1
            B(0x59);                                 // pop cx (BC)
            B(0x58);                                 // pop ax (A)
            B(0x8A); B(0x26); W(VA(read_buffer));    // mov ah, [read_buffer] (last byte)
            B(0x5A);                                 // pop dx (DE)
            B(0x83); B(0xC4); B(0x04);               // add sp, 4
            B(0xF8);                                 // clc
            B(0xC3);                                 // ret
        } else {
            cram = jcc8(0xEB);                       // (OUTD: the loop)
        }
#else
        if (!dec) {
            /*
             * CRAM (palette uploads, ~60 bytes a frame in Super Monaco GP):
             * the bytes here instead of one CRAM routine call each through
             * the loop. As put_cram (drc_rt.c): the even byte latched, the
             * odd one writes the color and its WS copy; read buffer,
             * address, latch, HL, B; AH = the last byte. The source inside
             * one 8 KiB page, else the loop.
             */
            B(0x52);                                 // push dx
            B(0x89); B(0xDA);                        // mov dx, bx
            B(0x81); B(0xE2); W(0x1FFF);             // and dx, 1FFFh
            B(0x01); B(0xFA);                        // add dx, di
            B(0x81); B(0xFA); W(0x2000);             // cmp dx, 2000h
            uint8_t *cr_ok = jcc8(0x76);             // jbe ok
            B(0x5A);                                 // pop dx
            B(0xE9); W((uint16_t) (loop - (o + 2))); // jmp loop
            land8(cr_ok);
            B(0x89); B(0xFA);                        // mov dx, di (k)
            B(0x28); B(0xD5);                        // sub ch, dl (B -= k)
            B(0x50);                                 // push ax (A)
            B(0x8B); B(0x16); W(VA(addr));           // mov dx, [addr]
            uint8_t *cr_loop = o;
            B(0x26); B(0x8A); B(0x07);               // mov al, es:[bx]
            B(0x43);                                 // inc bx
            B(0xA2); W(VA(read_buffer));             // mov [read_buffer], al
            B(0xF6); B(0xC2); B(0x01);               // test dl, 1
            uint8_t *cr_odd = jcc8(0x75);            // jnz odd
            B(0xA2); W(VA(cram_latch));              // mov [cram_latch], al
            uint8_t *cr_next = jcc8(0xEB);           // jmp next
            land8(cr_odd);
            B(0x24); B(0x0F);                        // and al, 0Fh
            B(0x89); B(0xD6);                        // mov si, dx
            B(0x83); B(0xE6); B(0x3F);               // and si, 3Fh
            B(0x88); B(0x84); W(VA(cram));           // mov [si + cram], al
            B(0x8A); B(0x26); W(VA(cram_latch));     // mov ah, [cram_latch]
            B(0x88); B(0xA4); W(VA(cram) - 1);       // mov [si + cram - 1], ah
            B(0x53);                                 // push bx
            B(0x88); B(0xE3);                        // mov bl, ah
            B(0x80); B(0xE3); B(0xF0);               // and bl, F0h (G)
            B(0x08); B(0xD8);                        // or al, bl (G B)
            B(0x80); B(0xE4); B(0x0F);               // and ah, 0Fh (R)
            B(0x5B);                                 // pop bx
            B(0x83); B(0xE6); B(0x3E);               // and si, 3Eh (color * 2)
#ifndef GGSWAN_SG1000
            // (not to the WS's palettes: with the frame, main.c pal_present)
            B(0x89); B(0x84); W(SA(pal));            // mov [si + pal], ax
            B(0xC6); B(0x06); W(SA(pal_dirty)); B(1);   // mov byte [pal_dirty], 1
#else
            // (sgswan: no color RAM, never run)
            B(0x89); B(0x84); W(0xFE00);             // mov [si + FE00h], ax
            B(0x83); B(0xFE); B(0x20);               // cmp si, 20h
            B(0x72); B(0x04);                        // jb +4
            B(0x89); B(0x84); W(0xFEE0);             // mov [si + FEE0h], ax
#endif
            land8(cr_next);
            B(0x42);                                 // inc dx
            B(0x81); B(0xE2); W(0x3FFF);             // and dx, 3FFFh
            B(0x4F);                                 // dec di
            B(0x75); B((uint8_t) (cr_loop - (o + 1)));   // jnz loop
            B(0x89); B(0x16); W(VA(addr));           // mov [addr], dx
            B(0xC6); B(0x06); W(VA(latch_full)); B(0);   // mov byte [latch_full], 0
            B(0x58);                                 // pop ax (A)
            B(0x8A); B(0x26); W(VA(read_buffer));    // mov ah, [read_buffer] (the last byte)
            B(0x5A);                                 // pop dx
            B(0x83); B(0xC4); B(0x04);               // add sp, 4
            B(0xF8);                                 // clc
            B(0xC3);                                 // ret
        } else {
            cram = jcc8(0xEB);                       // (OUTD: the loop)
        }
#endif
        land8(not_cram);
        B(0x52);                                     // push dx
        B(0x8B); B(0x36); W(VA(addr));               // mov si, [addr]
        B(0x81); B(0xE6); W(0x3FFF);                 // and si, 3FFFh (start)
        B(0x89); B(0xDA);                            // mov dx, bx
        B(0x81); B(0xE2); W(0x1FFF);                 // and dx, 1FFFh
        B(0x01); B(0xFA);                            // add dx, di
        B(0x81); B(0xFA); W(0x2000);                 // cmp dx, 2000h
        uint8_t *n2 = jcc8(0x77);                    // ja nofast (next page)
        // the classes of the first and last VRAM page (64: it wraps)
        B(0x57);                                     // push di (k)
        B(0x01); B(0xF7);                            // add di, si
        B(0x4F);                                     // dec di (last byte)
        B(0xC1); B(0xEF); B(0x08);                   // shr di, 8
        B(0x8A); B(0x95); W(SA(vram_class));         // mov dl, [di + class]
        B(0x89); B(0xF7);                            // mov di, si
        B(0xC1); B(0xEF); B(0x08);                   // shr di, 8
        B(0x0A); B(0x95); W(SA(vram_class));         // or dl, [di + class]
        B(0x5F);                                     // pop di
        uint8_t *n1, *n3 = 0, *n4 = 0, *logged = 0, *plain = 0;
        uint8_t *lbig = 0, *nbig = 0, *ntail = 0;   // (the long runs: at the end)
        if (e->cls_off) {
            /*
             * Deferred writes (class bit 3, main.c): the run goes to the
             * log instead of VRAM (the same results otherwise). Wrapping
             * at the end of VRAM, also touching the sprite table, or no
             * room in the log: the loop, byte by byte (the class routine).
             */
            B(0xF6); B(0xC2); B(0x10);               // test dl, 10h
            n1 = jcc8(0x75);                         // jnz nofast (wrap)
            B(0xF6); B(0xC2); B(0x08);               // test dl, 8
#ifndef GGSWAN_SG1000
            B(0x75); B(3);                           // jnz +3
            B(0xE9); W(0); uint8_t *live = o - 2;    // jmp live
#else
            uint8_t *live = jcc8(0x74);              // jz live
#endif
            B(0xF6); B(0xC2); B(0x03);               // test dl, 3
            n3 = jcc8(0x75);                         // jnz nofast (sprite table,
                                                     // or a run from tile data into
                                                     // the name table: the log copy
                                                     // does not update the map)
            B(0x89); B(0xFA);                        // mov dx, di (k)
            B(0x03); B(0x16); W(SA(log_top));        // add dx, [log_top]
            B(0x83); B(0xC2); B(0x03);               // add dx, 3
            B(0x3B); B(0x16); W(SA(log_end));        // cmp dx, [log_end]
            uint8_t *dolog = jcc8(0x76);             // jbe dolog
            land8(n1); land8(n2); land8(n3);
            uint8_t *nofast = o;
            B(0x5A);                                 // nofast: pop dx
            land8(cram);
            B(0xE9); W((uint16_t) (loop - (o + 2)));     // jmp loop
            land8(dolog);
#ifndef GGSWAN_SG1000
            // Append directly to the open deferred log entry when contiguous
            // (log_next == si and old_len + k <= 255), and keep log_next valid
            // so following OUT (BE),A / CLS writes stay on the fast path.
            B(0x3B); B(0x36); W(SA(log_next));       // cmp si, [log_next]
            uint8_t *dl_new1 = jcc8(0x75);           // jne new_ent
            B(0x56);                                 // push si (va)
            B(0x8B); B(0x36); W(SA(log_last));       // mov si, [log_last]
            B(0x8A); B(0x64); B(0x02);               // mov ah, [si + 2] (old_len)
            B(0x89); B(0xFA);                        // mov dx, di (dl = k)
            B(0x00); B(0xD4);                        // add ah, dl (new_len)
            uint8_t *dl_ovf = jcc8(0x72);            // jc new_pop (> 255)
            B(0x88); B(0x64); B(0x02);               // mov [si + 2], ah
            B(0x5E);                                 // pop si (va)
            B(0x8B); B(0x3E); W(SA(log_top));        // mov di, [log_top]
            B(0x01); B(0x16); W(SA(log_top));        // add [log_top], dx
            B(0x89); B(0x36); W(SA(log_next));       // mov [log_next], si
            B(0x01); B(0x16); W(SA(log_next));       // add [log_next], dx (va + k)
            B(0x80); B(0xFC); B(0xFF);               // cmp ah, 255
            uint8_t *dl_app = jcc8(0x75);            // jne app_go
            B(0xC7); B(0x06); W(SA(log_next)); W(0xFFFF);   // mov word [log_next], FFFFh
            uint8_t *dl_app2 = jcc8(0xEB);           // jmp app_go
            land8(dl_ovf);
            B(0x5E);                                 // pop si (va)
            B(0x89); B(0xFA);                        // mov dx, di (k)
            B(0x03); B(0x16); W(SA(log_top));        // add dx, [log_top]
            B(0x83); B(0xC2); B(0x03);               // add dx, 3
            land8(dl_new1);
#endif
            B(0x57);                                 // push di (k)
            B(0x8B); B(0x3E); W(SA(log_top));        // mov di, [log_top]
            B(0x89); B(0x16); W(SA(log_top));        // mov [log_top], dx
            B(0x89); B(0x3E); W(SA(log_last));       // mov [log_last], di (this entry)
#ifdef GGSWAN_SG1000
            B(0xC7); B(0x06); W(SA(log_next)); W(0xFFFF);   // mov word [log_next], FFFFh
#endif
            B(0x89); B(0x35);                        // mov [di], si (VRAM address)
            B(0x5A);                                 // pop dx (k)
#ifndef GGSWAN_SG1000
            B(0x89); B(0x36); W(SA(log_next));       // mov [log_next], si
            B(0x01); B(0x16); W(SA(log_next));       // add [log_next], dx (va + k)
#endif
            B(0x88); B(0x55); B(0x02);               // mov [di + 2], dl (length)
            B(0x83); B(0xC7); B(0x03);               // add di, 3
#ifndef GGSWAN_SG1000
            land8(dl_app); land8(dl_app2);
#endif
            B(0x28); B(0xD5);                        // sub ch, dl (B -= k)
            // a short run (Shinobi's OUTI / OUTI): a byte loop, cheaper
            // than setting up REP MOVSB with DS and ES swapped
            B(0x80); B(0xFA); B(OUTI_SHORT);         // cmp dl, OUTI_SHORT
            B(0x76); B(3);                           // jbe small
            B(0xE9); W(0); lbig = o - 2;             // jmp big (at the end)
            B(0x01); B(0xD6);                        // add si, dx (VRAM end)
            B(0x81); B(0xE6); W(0x3FFF);             // and si, 3FFFh
            B(0x89); B(0x36); W(VA(addr));           // mov [addr], si
            uint8_t *lsl = o;
            B(0x26); B(0x8A); B(0x27);               // L: mov ah, es:[bx]
            B(0x43);                                 // inc bx
            B(0x88); B(0x25);                        // mov [di], ah
            B(0x47);                                 // inc di
            B(0xFE); B(0xCA);                        // dec dl
            B(0x75); B((uint8_t) (lsl - (o + 1)));   // jnz L
            B(0x88); B(0x26); W(VA(read_buffer));    // mov [read_buffer], ah
            B(0xC6); B(0x06); W(VA(latch_full)); B(0);   // mov byte [latch_full], 0
            B(0x5A);                                 // pop dx
            B(0xE9); W((uint16_t) (flags - (o + 2)));    // jmp flags
#ifndef GGSWAN_SG1000
            { uint16_t r_ = (uint16_t) (o - (live + 2)); live[0] = (uint8_t) r_; live[1] = (uint8_t) (r_ >> 8); }
#else
            land8(live);
#endif
            B(0xF6); B(0xC2); B(0x03);               // test dl, 3 (name or sprite table)
            B(0x75); B(3);                           // jnz +3
            B(0xE9); W(0);                           // jmp plain (tile data, not deferred)
            plain = o - 2;
            B(0xF6); B(0xC2); B(0x01);               // test dl, 1 (name table)
            B(0x75); B(3);                           // jnz +3
            B(0xE9); W(0);                           // jmp not_nt (sprite table only)
            uint8_t *not_nt = o - 2;
            B(0xF6); B(0xC2); B(0x02);               // test dl, 2 (both)
#ifndef GGSWAN_SG1000
            B(0x74); B(3);                           // jz +3
            B(0xE9); W((uint16_t) (nofast - (o + 2)));   // jmp nofast
#else
#ifdef GGSWAN_HOST
            if (o + 2 - nofast > 128) { extern void abort(void); abort(); }   // (short jump too far)
#endif
            B(0x75); B((uint8_t) (nofast - (o + 1)));    // jnz nofast (backwards)
#endif
            /*
             * Name table (live): the run to VRAM at once, then the name
             * table routine once for each word it touched (it converts the
             * whole word), instead of the loop's class and name table
             * routines for every byte. Sonic writes its map entries as
             * runs of 2 OUTIs, ~50 a frame.
             */
            /*
             * First: the bytes already there? Then nothing to store or
             * convert (the screen map is the one of VRAM as it is). Games
             * send whole parts of the name table again on every frame:
             * Super Monaco GP II's screen before the race some 380 bytes
             * a frame, all the same, the name table routine once for
             * every two of them.
             */
            B(0x56);                                 // push si
            B(0x57);                                 // push di
            B(0x51);                                 // push cx
            B(0x89); B(0xF9);                        // mov cx, di (k)
            B(0x8D); B(0xBC); W(env->vram_addr);     // lea di, [si + vram]
            B(0x89); B(0xDE);                        // mov si, bx
            B(0x1E); B(0x06); B(0x1F); B(0x07);      // push ds; push es; pop ds; pop es
            B(0xFC);                                 // cld
#ifndef GGSWAN_SG1000
            B(0xF6); B(0xC1); B(0x01);               // test cl, 1
            B(0x75); B(0x06);                        // jnz +6 (odd: cmpsb)
            B(0xD1); B(0xE9);                        // shr cx, 1
            B(0xF3); B(0xA7);                        // repe cmpsw
            B(0xEB); B(0x02);                        // jmp +2
            B(0xF3); B(0xA6);                        // repe cmpsb
#else
            B(0xF3); B(0xA6);                        // repe cmpsb
#endif
            B(0x8A); B(0x64); B(0xFF);               // mov ah, [si - 1] (the last one compared)
            B(0x06); B(0x1F);                        // push es; pop ds (DS, ES: data)
            B(0x59);                                 // pop cx
            B(0x5F);                                 // pop di
            B(0x5E);                                 // pop si
            uint8_t *differ = jcc8(0x75);            // jne differ
            B(0x01); B(0xFB);                        // add bx, di (HL + k)
            B(0x89); B(0xFA);                        // mov dx, di
            B(0x28); B(0xD5);                        // sub ch, dl (B -= k)
            B(0x01); B(0xFE);                        // add si, di
            B(0x81); B(0xE6); W(0x3FFF);             // and si, 3FFFh
            B(0x89); B(0x36); W(VA(addr));           // mov [addr], si
            B(0x88); B(0x26); W(VA(read_buffer));    // mov [read_buffer], ah
            B(0xC6); B(0x06); W(VA(latch_full)); B(0);   // mov byte [latch_full], 0
            B(0x5A);                                 // pop dx
            B(0xE9); W((uint16_t) (flags - (o + 2)));    // jmp flags
            land8(differ);
            B(0x56);                                 // push si (ES: the source again)
            B(0x89); B(0xDE);                        // mov si, bx
            B(0xC1); B(0xC6); B(0x04);               // rol si, 4
            B(0x83); B(0xE6); B(0x0E);               // and si, 14
            B(0x8E); B(0x84); W(SA(segtab));         // mov es, [si + segtab]
            B(0x5E);                                 // pop si
#ifndef GGSWAN_SG1000
            if (e->nt_run_off) {
                // Batch word-aligned Name Table update: skips unchanged words
                // and caches nt_rows/prio_on per row instead of calling put_nt
                // on every word (~3.5x faster on changed words, ~10x on unchanged).
                call_near(e->nt_run_off);
                uint8_t *nt_slow = jcc8(0x72);       // jc nt_slow (odd start or length)
                B(0x5A);                             // pop dx
                B(0xE9); W((uint16_t) (flags - (o + 2)));    // jmp flags
                land8(nt_slow);
            }
#endif
            B(0x89); B(0xFA);                        // mov dx, di (k)
            B(0x28); B(0xD5);                        // sub ch, dl (B -= k)
            B(0x51);                                 // push cx
            B(0x56);                                 // push si (VRAM start)
            // a short run (Sonic's map entries): a byte loop
            B(0x83); B(0xFF); B(OUTI_SHORT);         // cmp di, OUTI_SHORT
            B(0x76); B(3);                           // jbe small
            B(0xE9); W(0); nbig = o - 2;             // jmp big (at the end)
            uint8_t *nsl = o;
            B(0x26); B(0x8A); B(0x27);               // L: mov ah, es:[bx]
            B(0x43);                                 // inc bx
            B(0x88); B(0xA4); W(env->vram_addr);     // mov [si + vram], ah
            B(0x46);                                 // inc si
            B(0x4F);                                 // dec di
            B(0x75); B((uint8_t) (nsl - (o + 1)));   // jnz L
            B(0x88); B(0x26); W(VA(read_buffer));    // mov [read_buffer], ah
            B(0xC6); B(0x06); W(VA(latch_full)); B(0);   // mov byte [latch_full], 0
            B(0x81); B(0xE6); W(0x3FFF);             // and si, 3FFFh
            B(0x89); B(0x36); W(VA(addr));           // mov [addr], si
            ntail = o;
            B(0x5E);                                 // tail: pop si (VRAM start)
            B(0x01); B(0xF2);                        // add dx, si (end)
            B(0x83); B(0xE6); B(0xFE);               // and si, FFFEh (its word)
            uint8_t *ntl = o;
            call_near(e->nt_stub_off);               // the word at SI to the map
            B(0x83); B(0xC6); B(0x02);               // add si, 2
            B(0x39); B(0xD6);                        // cmp si, dx
            B(0x72); B((uint8_t) (ntl - (o + 1)));   // jb ntl
            B(0x59);                                 // pop cx
            B(0x5A);                                 // pop dx
            B(0xE9); W((uint16_t) (flags - (o + 2)));    // jmp flags
            { uint16_t r_ = (uint16_t) (o - (not_nt + 2)); not_nt[0] = (uint8_t) r_; not_nt[1] = (uint8_t) (r_ >> 8); }
            (void) n4; (void) logged;
        } else {
            B(0xF6); B(0xC2); B(0x01);               // test dl, 1
            n1 = jcc8(0x75);                         // jnz nofast (name table, wrap)
            uint8_t *go = jcc8(0xEB);                // jmp go
            land8(n1); land8(n2);
            B(0x5A);                                 // nofast: pop dx
            land8(cram);
            B(0xE9); W((uint16_t) (loop - (o + 2)));     // jmp loop
            land8(go);
        }
        // sprite table touched: rebuild the sprites
        B(0xF6); B(0xC2); B(0x02);                   // test dl, 2
        uint8_t *clean = jcc8(0x74);                 // jz clean
        B(0xC6); B(0x06); W(SA(sprites_dirty)); B(1);   // sprites_dirty = 1
        land8(clean);
        if (plain) { uint16_t r_ = (uint16_t) (o - (plain + 2)); plain[0] = (uint8_t) r_; plain[1] = (uint8_t) (r_ >> 8); }
        B(0x89); B(0xFA);                            // mov dx, di (k)
        B(0x28); B(0xD5);                            // sub ch, dl (B -= k)
        // a short run (Super Monaco GP's sprite table): a byte loop
        B(0x83); B(0xFF); B(OUTI_SHORT);             // cmp di, OUTI_SHORT
        uint8_t *pbig = jcc8(0x77);                  // ja big
        uint8_t *psl = o;
        B(0x26); B(0x8A); B(0x27);                   // L: mov ah, es:[bx]
        B(0x43);                                     // inc bx
        B(0x88); B(0xA4); W(env->vram_addr);         // mov [si + vram], ah
        B(0x46);                                     // inc si
        B(0x4F);                                     // dec di
        B(0x75); B((uint8_t) (psl - (o + 1)));       // jnz L
        B(0x88); B(0x26); W(VA(read_buffer));        // mov [read_buffer], ah
        B(0xC6); B(0x06); W(VA(latch_full)); B(0);   // mov byte [latch_full], 0
        B(0x81); B(0xE6); W(0x3FFF);                 // and si, 3FFFh
        B(0x89); B(0x36); W(VA(addr));               // mov [addr], si
        B(0x5A);                                     // pop dx
        B(0xE9); W((uint16_t) (flags - (o + 2)));    // jmp flags
        land8(pbig);
        B(0x51);                                     // big: push cx
        B(0x89); B(0xF9);                            // mov cx, di (k)
        B(0x8D); B(0xBC); W(env->vram_addr);         // lea di, [si + vram]
        B(0x89); B(0xDE);                            // mov si, bx
        B(0x1E); B(0x06); B(0x1F); B(0x07);          // push ds; push es; pop ds; pop es
        B(0xFC);                                     // cld (forwards, whatever came before)
        B(0xD1); B(0xE9);                            // shr cx, 1
        B(0xF3); B(0xA5);                            // rep movsw
        B(0x73); B(0x01); B(0xA4);                   // jnc +1; movsb
        B(0x06); B(0x1F);                            // push es; pop ds (DS, ES: data)
        B(0x59);                                     // pop cx
        B(0x5A);                                     // pop dx
        B(0x89); B(0xF3);                            // mov bx, si (HL + k)
        B(0x8A); B(0x65); B(0xFF);                   // mov ah, [di - 1] (last byte)
        B(0x88); B(0x26); W(VA(read_buffer));        // mov [read_buffer], ah
        B(0xC6); B(0x06); W(VA(latch_full)); B(0);   // mov byte [latch_full], 0
        if (env->vram_addr & 0x3FFF) { B(0x81); B(0xEF); W(env->vram_addr); }   // sub di, vram
        B(0x81); B(0xE7); W(0x3FFF);                 // and di, 3FFFh (vram: a multiple of 4000h)
        B(0x89); B(0x3E); W(VA(addr));               // mov [addr], di
        B(0xE9); W((uint16_t) (flags - (o + 2)));    // jmp flags
        if (lbig) {
            // a long run to the log: REP MOVSB
            { uint16_t r_ = (uint16_t) (o - (lbig + 2)); lbig[0] = (uint8_t) r_; lbig[1] = (uint8_t) (r_ >> 8); }
            B(0x51);                                         // big: push cx
            B(0x89); B(0xD1);                                // mov cx, dx (k)
            B(0x56);                                         // push si (VRAM start)
            B(0x89); B(0xDE);                                // mov si, bx
            B(0x1E); B(0x06); B(0x1F); B(0x07);              // push ds; push es; pop ds; pop es
            B(0xFC);                                         // cld
            B(0xD1); B(0xE9);                                // shr cx, 1
            B(0xF3); B(0xA5);                                // rep movsw
            B(0x73); B(0x01); B(0xA4);                       // jnc +1; movsb
            B(0x06); B(0x1F);                                // push es; pop ds (DS, ES: data)
            B(0x8A); B(0x65); B(0xFF);                       // mov ah, [di - 1] (last byte)
            B(0x88); B(0x26); W(VA(read_buffer));            // mov [read_buffer], ah
            B(0xC6); B(0x06); W(VA(latch_full)); B(0);       // mov byte [latch_full], 0
            B(0x5F);                                         // pop di (VRAM start)
            B(0x01); B(0xF7);                                // add di, si
            B(0x29); B(0xDF);                                // sub di, bx (+ k)
            B(0x81); B(0xE7); W(0x3FFF);                     // and di, 3FFFh
            B(0x89); B(0x3E); W(VA(addr));                   // mov [addr], di
            B(0x89); B(0xF3);                                // mov bx, si (HL + k)
            B(0x59);                                         // pop cx
            B(0x5A);                                         // pop dx
            B(0xE9); W((uint16_t) (flags - (o + 2)));        // jmp flags
        }
        if (nbig) {
            // a long run to the name table: REP MOVSB, then the tail
            { uint16_t r_ = (uint16_t) (o - (nbig + 2)); nbig[0] = (uint8_t) r_; nbig[1] = (uint8_t) (r_ >> 8); }
            B(0x89); B(0xF9);                                // big: mov cx, di (k)
            B(0x8D); B(0xBC); W(env->vram_addr);             // lea di, [si + vram]
            B(0x89); B(0xDE);                                // mov si, bx
            B(0x1E); B(0x06); B(0x1F); B(0x07);              // push ds; push es; pop ds; pop es
            B(0xFC);                                         // cld
            B(0xD1); B(0xE9);                                // shr cx, 1
            B(0xF3); B(0xA5);                                // rep movsw
            B(0x73); B(0x01); B(0xA4);                       // jnc +1; movsb
            B(0x06); B(0x1F);                                // push es; pop ds (DS, ES: data)
            B(0x89); B(0xF3);                                // mov bx, si (HL + k)
            B(0x8A); B(0x65); B(0xFF);                       // mov ah, [di - 1] (last byte)
            B(0x88); B(0x26); W(VA(read_buffer));            // mov [read_buffer], ah
            B(0xC6); B(0x06); W(VA(latch_full)); B(0);       // mov byte [latch_full], 0
            if (env->vram_addr & 0x3FFF) { B(0x81); B(0xEF); W(env->vram_addr); }   // sub di, vram
            B(0x81); B(0xE7); W(0x3FFF);                     // and di, 3FFFh
            B(0x89); B(0x3E); W(VA(addr));                   // mov [addr], di
            B(0xE9); W((uint16_t) (ntail - (o + 2)));        // jmp tail
        }
    }
    if (to_ctl) {
        /*
         * CTL: to the VDP control port (Sailor Moon sends VRAM addresses
         * with OUTI / OUTI to BDh between its data pairs, ~7 rows a frame,
         * each a helper of ~2 WS lines): byte after byte through the OUT
         * (BFh),A routine; a byte it does not take (a register write C
         * must do) leaves the rest to the interpreter as the loop does.
         */
        uint16_t r_ = (uint16_t) (o - (to_ctl + 2));
        to_ctl[0] = (uint8_t) r_; to_ctl[1] = (uint8_t) (r_ >> 8);
        B(0x81); B(0xFE); W(0x0081);                 // cmp si, 81h (port BDh, BFh)
        B(0x74); B(3);                               // je +3
        B(0xE9); W((uint16_t) (slow0 - (o + 2)));    // jmp slow
        uint8_t *cl = o;
        B(0x57);                                     // L: push di
        B(0x50);                                     // push ax
        B(0x26); B(0x8A); B(0x07);                   // mov al, es:[bx]
        call_near(env->ctl_off);
        B(0xA2); W(SA(val));                         // mov [val], al (the last byte)
        B(0x58);                                     // pop ax
        B(0x73); B(3);                               // jnc +3
        B(0xE9); W((uint16_t) (slow1 - (o + 2)));    // jmp slow1 (this one and the rest)
        B(0x5F);                                     // pop di
        B(0xFE); B(0xCD);                            // dec ch
        B(0x43);                                     // inc bx
        B(0xF7); B(0xC3); W(0x1FFF);                 // test bx, 1FFFh
        uint8_t *nseg = jcc8(0x75);                  // jnz: same ES
        B(0x89); B(0xDE);                            // mov si, bx
        B(0xC1); B(0xC6); B(0x04);                   // rol si, 4
        B(0x83); B(0xE6); B(0x0E);                   // and si, 14
        B(0x8E); B(0x84); W(SA(segtab));             // mov es, [si + segtab]
        land8(nseg);
        B(0x4F);                                     // dec di
        B(0x75); B((uint8_t) (cl - (o + 1)));        // jnz L
        B(0x8A); B(0x26); W(SA(val));                // mov ah, [val]
        B(0xE9); W((uint16_t) (flags - (o + 2)));    // jmp flags
    }
    if (one) {
        /*
         * The entry for an OUTI alone (DI = 1): to port BEh straight to
         * the loop, a byte through the single write's code, which stores
         * it or logs it (added to the log's open entry) or calls the
         * class routine; the path above sets up a run first, classes of
         * its first and last page and a log entry of its own, and for
         * the name table converts the entry whatever it holds: about 130
         * instructions for the byte. Super Monaco GP II draws the screen
         * before the race with OUTIs one at a time, some 380 a frame.
         */
        *one = (uint16_t) (o_base + (o - o_start));
        B(0x56);                                     // push si (address)
        B(0x57);                                     // push di (k)
        B(0x89); B(0xDE);                            // mov si, bx
        B(0xC1); B(0xC6); B(0x04);                   // rol si, 4
        B(0x83); B(0xE6); B(0x0E);                   // and si, 14
        B(0x8E); B(0x84); W(SA(segtab));             // mov es, [si + segtab]
        B(0x89); B(0xCE);                            // mov si, cx
        B(0x81); B(0xE6); W(0x00C1);                 // and si, C1h
        B(0x81); B(0xFE); W(0x0080);                 // cmp si, 80h (port BEh)
        B(0x75); B(3);                               // jne +3
        B(0xE9); W((uint16_t) (loop - (o + 2)));     // jmp loop
        B(0xE9); W((uint16_t) (after_cmp - (o + 2)));    // jmp: the other ports, as above
    }
    return (uint16_t) (o - o_start);
}

/*
 * Routine for g groups of OUTI / OUTI / DEC L x 4 (Shinobi uploads its
 * tiles with that, unrolled: each pair of bytes from 2 below the one
 * before, to the next 2 VRAM bytes). In: DI = g, BX = HL, CX = BC. When
 * it is a plain VRAM upload (port BEh, not CRAM, L from 2 (g - 1) to FDh
 * so that no step crosses into H, a VRAM run of 2 g bytes in tile data,
 * the sprite table or the log, no wrap, room in the log): the bytes go
 * there in one go, as the OUTI routine would put them, with VRAM
 * address, read buffer, latch, B -= 2 g, L -= 2 g (H as it was), AH =
 * the last byte; returns CF = 0. Anything else: nothing changed, CF = 1
 * (the block runs the instructions one by one). The flags are left
 * undefined: the block calls it only where the next OUTI sets them all.
 */
uint16_t drc_emit_pairs_stub(const drc_env_t *e, uint8_t *out, uint16_t out_off) {
    env_cache(e);
    o = o_start = out; o_base = out_off;
    // (fail first, so that the jumps to it go backwards; the entry is at
    // + DRC_PAIRS_ENTRY)
    uint8_t *fail = o;
    B(0x5A);                                         // fail: pop dx
    B(0xF9);                                         // stc
    B(0xC3);                                         // ret
#ifdef GGSWAN_HOST
#define FAIL(op) do { if (o + 2 - fail > 128) { extern void abort(void); abort(); } \
        B(op); B((uint8_t) (fail - (o + 1))); } while (0)
#else
#define FAIL(op) do { B(op); B((uint8_t) (fail - (o + 1))); } while (0)
#endif
    B(0x52);                                         // push dx
    B(0x89); B(0xCE);                                // mov si, cx
    B(0x81); B(0xE6); W(0x00C1);                     // and si, C1h
    B(0x81); B(0xFE); W(0x0080);                     // cmp si, 80h (port BEh)
    FAIL(0x75);                                      // jne fail
    B(0x80); B(0x3E); W(VA(code)); B(3);             // cmp byte [code], 3
    FAIL(0x74);                                      // je fail (CRAM)
    B(0x80); B(0xFB); B(0xFD);                       // cmp bl, FDh
    FAIL(0x77);                                      // ja fail
    B(0x89); B(0xFA);                                // mov dx, di
    B(0x4A);                                         // dec dx
    B(0xD1); B(0xE2);                                // shl dx, 1 (2 (g - 1))
    B(0x38); B(0xD3);                                // cmp bl, dl
    FAIL(0x72);                                      // jb fail
    B(0x89); B(0xDE);                                // mov si, bx
    B(0xC1); B(0xC6); B(0x04);                       // rol si, 4
    B(0x83); B(0xE6); B(0x0E);                       // and si, 14
    B(0x8E); B(0x84); W(SA(segtab));                 // mov es, [si + segtab]
    B(0x8B); B(0x36); W(VA(addr));                   // mov si, [addr]
    B(0x81); B(0xE6); W(0x3FFF);                     // and si, 3FFFh (start)
    // the classes of the first and last VRAM page (64: it wraps)
    B(0x57);                                         // push di (g)
    B(0xD1); B(0xE7);                                // shl di, 1 (2 g)
    B(0x01); B(0xF7);                                // add di, si
    B(0x4F);                                         // dec di (last byte)
    B(0xC1); B(0xEF); B(0x08);                       // shr di, 8
    B(0x8A); B(0x95); W(SA(vram_class));             // mov dl, [di + class]
    B(0x89); B(0xF7);                                // mov di, si
    B(0xC1); B(0xEF); B(0x08);                       // shr di, 8
    B(0x0A); B(0x95); W(SA(vram_class));             // or dl, [di + class]
    B(0x5F);                                         // pop di
    B(0xF6); B(0xC2); B(0x11);                       // test dl, 11h (wrap, name table)
    FAIL(0x75);                                      // jnz fail
    B(0xF6); B(0xC2); B(0x08);                       // test dl, 8
    uint8_t *plain = jcc8(0x74);                     // jz plain
    B(0xF6); B(0xC2); B(0x02);                       // test dl, 2
    FAIL(0x75);                                      // jnz fail (sprite table and log)
    // to the log: an entry of VRAM address, length, the bytes
    B(0x89); B(0xFA);                                // mov dx, di
    B(0xD1); B(0xE2);                                // shl dx, 1 (2 g)
    B(0x03); B(0x16); W(SA(log_top));                // add dx, [log_top]
    B(0x83); B(0xC2); B(0x03);                       // add dx, 3
    B(0x3B); B(0x16); W(SA(log_end));                // cmp dx, [log_end]
    FAIL(0x77);                                      // ja fail (no room)
    B(0x57);                                         // push di (g)
    B(0x8B); B(0x3E); W(SA(log_top));                // mov di, [log_top]
    B(0x89); B(0x16); W(SA(log_top));                // mov [log_top], dx
    B(0x89); B(0x3E); W(SA(log_last));               // mov [log_last], di (this entry)
    B(0xC7); B(0x06); W(SA(log_next)); W(0xFFFF);    // mov word [log_next], FFFFh
    B(0x89); B(0x35);                                // mov [di], si (VRAM address)
    B(0x5A);                                         // pop dx (g)
    B(0x88); B(0xD4);                                // mov ah, dl
    B(0xD0); B(0xE4);                                // shl ah, 1
    B(0x88); B(0x65); B(0x02);                       // mov [di + 2], ah (length)
    B(0x83); B(0xC7); B(0x03);                       // add di, 3
    uint8_t *copy = jcc8(0xEB);                      // jmp copy
    land8(plain);
    B(0xF6); B(0xC2); B(0x02);                       // test dl, 2
    uint8_t *clean = jcc8(0x74);                     // jz clean
    B(0xC6); B(0x06); W(SA(sprites_dirty)); B(1);    // sprites_dirty = 1
    land8(clean);
    B(0x89); B(0xFA);                                // mov dx, di (g)
    B(0x8D); B(0xBC); W(env->vram_addr);             // lea di, [si + vram]
    land8(copy);
    // DI: where the bytes go, DX = g, SI = VRAM address
    B(0x01); B(0xD6);                                // add si, dx
    B(0x01); B(0xD6);                                // add si, dx
    B(0x81); B(0xE6); W(0x3FFF);                     // and si, 3FFFh
    B(0x89); B(0x36); W(VA(addr));                   // mov [addr], si
    B(0x28); B(0xD5);                                // sub ch, dl
    B(0x28); B(0xD5);                                // sub ch, dl (B -= 2 g)
    uint8_t *loop = o;
    B(0x26); B(0x8A); B(0x27);                       // L: mov ah, es:[bx]
    B(0x88); B(0x25);                                // mov [di], ah
    B(0x26); B(0x8A); B(0x67); B(0x01);              // mov ah, es:[bx + 1]
    B(0x88); B(0x65); B(0x01);                       // mov [di + 1], ah
    B(0x83); B(0xC7); B(0x02);                       // add di, 2
    B(0x80); B(0xEB); B(0x02);                       // sub bl, 2 (+ 2 - 4: L only)
    B(0x4A);                                         // dec dx
    B(0x75); B((uint8_t) (loop - (o + 1)));          // jnz L
    B(0x88); B(0x26); W(VA(read_buffer));            // mov [read_buffer], ah
    B(0xC6); B(0x06); W(VA(latch_full)); B(0);       // mov byte [latch_full], 0
    B(0x5A);                                         // pop dx
    B(0xF8);                                         // clc
    B(0xC3);                                         // ret
#undef FAIL
    return (uint16_t) (o - o_start);
}

/*
 * Routine for a run of LDI (dec: LDD) copying to work RAM. In: DI = k,
 * SI = Z80 address of the run, AH = F. Returns CF = 0 with the flags of
 * the last LDI in AH; a destination outside work RAM: CF = 1 as for
 * OUTI (the LDIs left for the STEP helper). Uses SI, DI, ES.
 */
/*
 * sfswan's: everything is RAM, so the whole run at once wherever it goes,
 * unless a 16 bytes it would write have code in them (the map of
 * flat_write) or it runs past the end of the memory: then none of it,
 * CF = 1, and the STEP helper does it all, looking at every byte. LDI:
 * REP MOVSB with DS = ES for the copy; LDD: byte by byte (the direction
 * flag is never set here: an interrupt's C code would find it).
 */
static uint16_t flat_ldi_stub(uint8_t dec) {
    B(0x56); B(0x57); B(0x50);                       // push si (address); push di (k); push ax
    B(0x89); B(0xD6);                                // mov si, dx
    B(0x89); B(0xD8);                                // mov ax, bx
    uint8_t *w0, *w1, *bad, *loop, *flags_j = 0;
    if (!dec) {
        B(0x01); B(0xFE); w0 = jcc8(0x72);           // add si, di; jc slow (past FFFFh)
        B(0x01); B(0xF8); w1 = jcc8(0x72);           // add ax, di; jc slow
        B(0x4E);                                     // dec si (the last byte written)
        B(0xC1); B(0xEE); B(SF_CMAP_SHIFT);                   // shr si, 4
        B(0x89); B(0xD0);                            // mov ax, dx
        B(0xC1); B(0xE8); B(SF_CMAP_SHIFT);                   // shr ax, 4
        B(0x29); B(0xC6);                            // sub si, ax
        B(0x96);                                     // xchg ax, si (SI: the first 16, AX: how many more)
    } else {
        B(0x29); B(0xFE); w0 = jcc8(0x72);           // sub si, di; jc slow (below 0000h)
        B(0x29); B(0xF8); w1 = jcc8(0x72);           // sub ax, di; jc slow
        B(0x46);                                     // inc si (the lowest byte written)
        B(0xC1); B(0xEE); B(SF_CMAP_SHIFT);                   // shr si, 4
        B(0x89); B(0xD0);                            // mov ax, dx
        B(0xC1); B(0xE8); B(SF_CMAP_SHIFT);                   // shr ax, 4
        B(0x29); B(0xF0);                            // sub ax, si
    }
    loop = o;
    B(0x80); B(0xBC); W(FENV(cmap)); B(0);            // cmp byte [si + cmap], 0
#if defined(GGSWAN_ZX) && !defined(GGSWAN_HOST)
    // (patch 590) zxswan: 2 in the map is the picture (flat_write). A run
    // that goes there, all of it or part, was the STEP helper's - a call
    // of the helper and zx_block_copy, 1,200 cycles for Bruce Lee RX's
    // LDIRs of 4 attributes, 13 of them a WS frame. Now it is copied
    // byte by byte by a routine of its own (drc_emit_zx_ldpic, below: no
    // room for it here). DI's top bit says that the picture is among the
    // bytes while the map is looked at (k is 64 at most); code there, or
    // the ROM (1), is still the helper's.
    uint8_t pic = 0;
    if (!dec && !env->no_fast) {
        pic = 1;
        uint8_t *next = jcc8(0x74);                  // je next
        B(0x80); B(0xBC); W(FENV(cmap)); B(2);        // cmp byte [si + cmap], 2
        bad = jcc8(0x75);                            // jne slow (code there, or the ROM)
        B(0x81); B(0xCF); W(0x8000);                 // or di, 8000h (the picture among them)
        land8(next);
    } else
#endif
    bad = jcc8(0x75);                                // jne slow (code there)
    B(0x46);                                         // inc si
    B(0x48);                                         // dec ax
    B(0x79); B((uint8_t) (loop - (o + 1)));          // jns loop
#if defined(GGSWAN_ZX) && !defined(GGSWAN_HOST)
    if (pic) {
        B(0x85); B(0xFF);                            // test di, di
        B(0x79); B(0x03);                            // jns +3
        jmp_near(DRC_ZX_LDPIC);                      // the picture among them: drc_emit_zx_ldpic
    }
#endif
    if (!dec) {
        B(0x51);                                     // push cx
        B(0x89); B(0xF9);                            // mov cx, di (k)
        B(0x89); B(0xF8);                            // mov ax, di
        B(0x89); B(0xDE);                            // mov si, bx
        B(0x89); B(0xD7);                            // mov di, dx
        B(0x1E); B(0x06); B(0x1F);                   // push ds; push es; pop ds
        B(0xFC);                                     // cld
        B(0xF3); B(0xA4);                            // rep movsb
        B(0x1F);                                     // pop ds
        B(0x89); B(0xF3);                            // mov bx, si (HL + k)
        B(0x89); B(0xFA);                            // mov dx, di (DE + k)
        B(0x59);                                     // pop cx
        B(0x29); B(0xC1);                            // sub cx, ax (BC - k)
    } else {
        uint8_t *bl = o;
        B(0x26); B(0x8A); B(0x07);                   // mov al, es:[bx]
        B(0x89); B(0xD6);                            // mov si, dx
        B(0x26); B(0x88); B(0x04);                   // mov es:[si], al
        B(0x4B); B(0x4A); B(0x49);                   // dec bx; dec dx; dec cx
        B(0x4F);                                     // dec di
        B(0x75); B((uint8_t) (bl - (o + 1)));        // jnz
    }
    (void) flags_j;
    // flags: S Z C kept, H = N = 0, P/V = BC != 0
    B(0x58);                                         // pop ax
    B(0x80); B(0xE4); B(0xC1);                       // and ah, C1h
    B(0x85); B(0xC9);                                // test cx, cx
    B(0x74); B(0x03); B(0x80); B(0xCC); B(0x04);     // jz +3; or ah, 4
    B(0x83); B(0xC4); B(0x04);                       // add sp, 4
    B(0xF8);                                         // clc
    B(0xC3);                                         // ret
    land8(w0); land8(w1); land8(bad);
#if defined(GGSWAN_ZX) && !defined(GGSWAN_HOST)
    if (pic) { B(0x81); B(0xE7); W(0x7FFF); }        // and di, 7FFFh (k: the picture's mark off)
#endif
    B(0x58);                                         // pop ax
    B(0x89); B(0x3E); W(SA(val));                    // mov [val], di (all of them left)
    B(0x5E);                                         // pop si (k)
    B(0x29); B(0xFE);                                // sub si, di
    B(0xD1); B(0xE6);                                // shl si, 1
    B(0x89); B(0x36); W(SA(arg));                    // mov [arg], si
    B(0x5E);                                         // pop si (address)
    B(0x01); B(0x36); W(SA(arg));                    // add [arg], si
    B(0x89); B(0xFE);                                // mov si, di
    B(0xC1); B(0xE6); B(0x04);                       // shl si, 4
    B(0x01); B(0x36); W(SA(cycles));                 // add [cycles], si
    B(0xF9);                                         // stc
    B(0xC3);                                         // ret
    return (uint16_t) (o - o_start);
}

#if defined(GGSWAN_ZX) && !defined(GGSWAN_HOST)
/*
 * (patch 590) zxswan: flat_ldi_stub's run with the picture in it, at
 * DRC_ZX_LDPIC (the routine itself has C0h bytes, and this did not fit).
 * As it is come to: DI = k with its top bit set, BX = HL, DX = DE, CX = BC,
 * ES the memory, on the stack AX, k and the run's address. The bytes one
 * by one, as flat_write stores one: a byte the memory has already is left
 * alone; another is stored and, in the picture, its cell marked. Ends as
 * the routine does, CF = 0 and the flags of the last LDI in AH.
 */
uint16_t drc_emit_zx_ldpic(const drc_env_t *e, uint8_t *out, uint16_t out_off) {
    env_cache(e);
    o = o_start = out; o_base = out_off;
    B(0x81); B(0xE7); W(0x7FFF);                 // and di, 7FFFh (k)
    B(0x51);                                     // push cx
    B(0x89); B(0xF9);                            // mov cx, di
    B(0x89); B(0xDE);                            // mov si, bx
    B(0x89); B(0xD7);                            // mov di, dx
    uint8_t *pl = o;
    B(0x26); B(0x8A); B(0x04);                   // L: mov al, es:[si]
    B(0x26); B(0x3A); B(0x05);                   // cmp al, es:[di]
    uint8_t *same = jcc8(0x74);                  // je same (the byte it has)
    B(0x26); B(0x88); B(0x05);                   // mov es:[di], al
    B(0x89); B(0xFB);                            // mov bx, di
    B(0x81); B(0xFB); W(0x5B00);                 // cmp bx, 5B00h
    uint8_t *past = jcc8(0x73);                  // jae same (past the picture)
    B(0x81); B(0xFB); W(0x5800);                 // cmp bx, 5800h
    uint8_t *attr = jcc8(0x73);                  // jae attr
    B(0x81); B(0xE3); W(0x18FF);                 // and bx, 18FFh
    B(0xC0); B(0xEF); B(3);                      // shr bh, 3
    uint8_t *cell = jcc8(0xEB);                  // jmp cell
    land8(attr);
    B(0x81); B(0xEB); W(0x5800);                 // sub bx, 5800h
    land8(cell);
    B(0xC6); B(0x87); W(ZX_DIRTY_ADDR); B(1);    // mov byte [bx + dirty], 1
    B(0xC6); B(0x06); W(ZX_ANY_ADDR); B(1);      // mov byte [any], 1
    land8(same); land8(past);
    B(0x46); B(0x47);                            // inc si; inc di
    B(0xE2); B((uint8_t) (pl - (o + 1)));        // loop L
    B(0x89); B(0xF3);                            // mov bx, si (HL + k)
    B(0x89); B(0xFA);                            // mov dx, di (DE + k)
    B(0x59);                                     // pop cx
    B(0x58); B(0x5E); B(0x56);                   // pop ax; pop si (k); push si
    B(0x29); B(0xF1);                            // sub cx, si (BC - k)
    // (the flags, as above: S Z C kept, H = N = 0, P/V = BC != 0)
    B(0x80); B(0xE4); B(0xC1);                   // and ah, C1h
    B(0x85); B(0xC9);                            // test cx, cx
    B(0x74); B(0x03); B(0x80); B(0xCC); B(0x04); // jz +3; or ah, 4
    // R + 2 a byte, as the interpreter that copied them before (bit 7 kept)
    B(0x50);                                     // push ax
    B(0x89); B(0xF0);                            // mov ax, si
    B(0xD1); B(0xE0);                            // shl ax, 1
    B(0x02); B(0x06); W(ZA(r));                  // add al, [r]
    B(0x24); B(0x7F);                            // and al, 7Fh
    B(0x8A); B(0x26); W(ZA(r));                  // mov ah, [r]
    B(0x80); B(0xE4); B(0x80);                   // and ah, 80h
    B(0x08); B(0xE0);                            // or al, ah
    B(0xA2); W(ZA(r));                           // mov [r], al
    B(0x58);                                     // pop ax
    B(0x83); B(0xC4); B(0x04);                   // add sp, 4
    B(0xF8);                                     // clc
    B(0xC3);                                     // ret
    return (uint16_t) (o - o_start);
}
#endif

uint16_t drc_emit_ldi_stub(const drc_env_t *e, uint8_t *out, uint16_t out_off, uint8_t dec) {
    env_cache(e);
    o = o_start = out; o_base = out_off;
    if (FLAT)
        return flat_ldi_stub(dec);
    B(0x56);                                         // push si (address)
    B(0x57);                                         // push di (k)
    B(0x50);                                         // push ax
    B(0x89); B(0xDE);                                // mov si, bx
    emit_segtab_si();
    uint8_t *to_fast = 0;
#ifndef GGSWAN_SG1000
    if (!env->no_fast) {
#else
    if (!dec && !env->no_fast) {
#endif
        B(0xE9); W(0); to_fast = o - 2;              // jmp FAST (at the end)
    }
    uint16_t src_mask = ENV_SEGTAB_1K ? 0x03FFu : 0x1FFFu;
    uint8_t *loop = o;
    B(0x80); B(0xFE); B((uint8_t) (ENV_RAM_BASE >> 8)); uint8_t *s0 = jcc8(0x72);
    uint8_t *s1 = 0;
    if (ENV_RAM_END) { B(0x80); B(0xFE); B((uint8_t) (ENV_RAM_END >> 8)); s1 = jcc8(0x73); }
    B(0x26); B(0x8A); B(0x27);                       // mov ah, es:[bx]
    B(0x89); B(0xD6);                                // mov si, dx
    if (!RAM_LINEAR) {
        B(0x81); B(0xE6); W(ENV_RAM_MASK);           // and si, ram_mask
        B(0x88); B(0xA4); W(ENV_RAM_IRAM);           // mov [si + ram_iram], ah
    } else {
        B(0x88); B(0xA4); W(env->ram_delta);         // mov [si + ram], ah
    }
    if (ENV_SEGTAB_1K && dec) {
        B(0x4A);                                     // dec dx
        B(0x49);                                     // dec cx
        B(0xF7); B(0xC3); W(src_mask);               // test bx, 03FFh (before dec)
        B(0x8D); B(0x5F); B(0xFF);                   // lea bx, [bx - 1] (keeps ZF)
    } else if (ENV_SEGTAB_1K) {
        B(0x43);                                     // inc bx
        B(0x42);                                     // inc dx
        B(0x49);                                     // dec cx
        B(0xF7); B(0xC3); W(src_mask);               // test bx, 03FFh
    } else {
        B(0x8D); B(0x5F); B(dec ? 0xFF : 0x01);      // lea bx, [bx +- 1]
        B(dec ? 0x4A : 0x42);                        // dec/inc dx
        B(0x49);                                     // dec cx
        B(0xF7); B(0xC3); W(0x1FFF);                 // test bx, 1FFFh
    }
    uint8_t *noseg = jcc8(0x75);                     // jnz: same ES
    B(0x89); B(0xDE);                                // mov si, bx
    emit_segtab_si();
    land8(noseg);
    B(0x4F);                                         // dec di
    {
        int16_t back = (int16_t) (loop - (o + 2));
#ifdef GGSWAN_HOST
        if (back < -128) { extern void abort(void); abort(); }
#endif
        B(0x75); B((uint8_t) back);                  // jnz loop
    }
    // flags: S Z C kept, H = N = 0, P/V = BC != 0
    uint8_t *flags = o;
    B(0x58);                                         // pop ax
    B(0x80); B(0xE4); B(0xC1);                       // and ah, C1h
    B(0x85); B(0xC9);                                // test cx, cx
    B(0x74); B(0x03); B(0x80); B(0xCC); B(0x04);     // jz +3; or ah, 4
    B(0x83); B(0xC4); B(0x04);                       // add sp, 4
    B(0xF8);                                         // clc
    B(0xC3);                                         // ret
    land8(s0); land8(s1);
    B(0x58);                                         // pop ax
    B(0x89); B(0x3E); W(SA(val));                    // mov [val], di (count)
    B(0x5E);                                         // pop si (k)
    B(0x29); B(0xFE);                                // sub si, di
    B(0xD1); B(0xE6);                                // shl si, 1
    B(0x89); B(0x36); W(SA(arg));                    // mov [arg], si
    B(0x5E);                                         // pop si (address)
    B(0x01); B(0x36); W(SA(arg));                    // add [arg], si
    B(0x89); B(0xFE);                                // mov si, di
    B(0xC1); B(0xE6); B(0x04);                       // shl si, 4
    B(0x01); B(0x36); W(SA(cycles));                 // add [cycles], si
    B(0xF9);                                         // stc
    B(0xC3);                                         // ret
    if (to_fast) {
        /*
         * FAST: the whole run at once (rep movsb copies byte after byte
         * forwards, as the LDIs do, overlapping or not) when the
         * destination stays inside work RAM and the source inside one
         * 8 KiB page. HL, DE += k, BC -= k, flags as the loop's.
         */
        uint16_t fast_at = (uint16_t) (o - o_start);
        uint16_t rel = (uint16_t) (fast_at - (uint16_t) (to_fast + 2 - o_start));
        to_fast[0] = (uint8_t) rel;
        to_fast[1] = (uint8_t) (rel >> 8);
#ifndef GGSWAN_SG1000
        if (!dec) {
            /*
             * LDI FAST (GG/SMS): REP MOVSW + optional MOVSB (2 cycles/byte)
             * when DE..DE+k-1 is in work RAM and HL..HL+k-1 in one 8 KiB page.
             * The sole case where word copy differs from byte-by-byte LDI is
             * RAM fill (HL >= C000h && ((DE - HL) & 1FFFh) == 1), handled with
             * REP STOSW + optional STOSB at the same 2 cycles/byte.
             */
            B(0x80); B(0xFE); B(0xC0);
            uint8_t *n1 = jcc8(0x72);                // jb loop (not work RAM)
            B(0x80); B(0xFE); B(0xE0);
            uint8_t *n0 = jcc8(0x73);                // jae loop (mirror/mapper)
            B(0x89); B(0xD6);                        // mov si, dx
            B(0x01); B(0xFE);                        // add si, di
            B(0x81); B(0xFE); W(0xE000);
            uint8_t *n2 = jcc8(0x77);                // ja loop (leaves work RAM)
            B(0x89); B(0xDE);                        // mov si, bx
            B(0x81); B(0xE6); W(0x1FFF);             // and si, 1FFFh
            B(0x01); B(0xFE);                        // add si, di
            B(0x81); B(0xFE); W(0x2000);
            uint8_t *n3 = jcc8(0x77);                // ja loop (next 8 KiB page)
            uint8_t *go_ldi = jcc8(0xEB);            // jmp go_ldi
            land8(n0); land8(n1); land8(n2); land8(n3);
            B(0xE9); W((uint16_t) (loop - (o + 2))); // jmp loop
            land8(go_ldi);
            B(0x51);                                 // push cx (save BC)
            B(0x89); B(0xF9);                        // mov cx, di (k)
            B(0x89); B(0xF8);                        // mov ax, di (k)
            B(0x89); B(0xD7);                        // mov di, dx
            B(0x81); B(0xC7); W(env->ram_delta);     // add di, ram_delta
            // Check 1-byte forward overlap fill: HL >= C000h && ((DE - HL) & 1FFFh) == 1
            B(0x81); B(0xFB); W(0xC000);             // cmp bx, C000h
            uint8_t *do_mov = jcc8(0x72);            // jb do_mov (ROM -> RAM)
            B(0x89); B(0xD6);                        // mov si, dx
            B(0x29); B(0xDE);                        // sub si, bx (DE - HL)
            B(0x81); B(0xE6); W(0x1FFF);             // and si, 1FFFh
            B(0x83); B(0xFE); B(1);                  // cmp si, 1
            uint8_t *do_mov2 = jcc8(0x75);           // jne do_mov
            B(0x50);                                 // push ax (k)
            B(0x26); B(0x8A); B(0x07);               // mov al, es:[bx]
            B(0x88); B(0xC4);                        // mov ah, al
            B(0x1E); B(0x07);                        // push ds; pop es (ES = 0)
            B(0xFC);                                 // cld
            B(0xD1); B(0xE9);                        // shr cx, 1
            B(0xF3); B(0xAB);                        // rep stosw
            B(0x73); B(0x01); B(0xAA);               // jnc +1; stosb
            B(0x58);                                 // pop ax (k)
            uint8_t *adv = jcc8(0xEB);               // jmp adv
            land8(do_mov); land8(do_mov2);
            B(0x89); B(0xDE);                        // mov si, bx
            B(0x1E); B(0x06); B(0x1F); B(0x07);      // push ds; push es; pop ds; pop es
            B(0xFC);                                 // cld
            B(0xD1); B(0xE9);                        // shr cx, 1
            B(0xF3); B(0xA5);                        // rep movsw
            B(0x73); B(0x01); B(0xA4);               // jnc +1; movsb
            B(0x06); B(0x1F);                        // push es; pop ds (DS = ES = 0)
            land8(adv);
            B(0x01); B(0xC3);                        // add bx, ax (HL += k)
            B(0x01); B(0xC2);                        // add dx, ax (DE += k)
            B(0x59);                                 // pop cx
            B(0x29); B(0xC1);                        // sub cx, ax (BC -= k)
            B(0xE9); W((uint16_t) (flags - (o + 2))); // jmp flags
        } else {
            /*
             * LDD FAST (GG/SMS): avoids the ~31 cycles/byte loop when
             * DE-k+1..DE stays in work RAM and HL-k+1..HL stays in one 8 KiB
             * slice. Disjoint (ROM->RAM or |hl_off - de_off| >= k) or equal
             * runs copy forwards with CLD + REP MOVSW (DF always 0!); backward
             * fill (HL >= C000h && hl_off - de_off == 1) uses REP STOSW.
             */
            B(0x80); B(0xFE); B(0xC0);
            uint8_t *n1 = jcc8(0x72);                // jb loop (not work RAM)
            B(0x80); B(0xFE); B(0xE0);
            uint8_t *n0 = jcc8(0x73);                // jae loop (mirror/mapper)
            B(0x89); B(0xD6);                        // mov si, dx
            B(0x81); B(0xE6); W(0x1FFF);             // and si, 1FFFh (de_off)
            B(0x46);                                 // inc si (de_off + 1)
            B(0x39); B(0xFE);                        // cmp si, di (de_off + 1 >= k?)
            uint8_t *n2 = jcc8(0x72);                // jb loop (underflows C000h)
            B(0x89); B(0xDE);                        // mov si, bx
            B(0x81); B(0xE6); W(0x1FFF);             // and si, 1FFFh (hl_off)
            B(0x46);                                 // inc si (hl_off + 1)
            B(0x39); B(0xFE);                        // cmp si, di (hl_off + 1 >= k?)
            uint8_t *n3 = jcc8(0x72);                // jb loop (crosses 8 KiB page)
            uint8_t *n4 = 0, *n5 = 0;
            B(0x81); B(0xFB); W(0xC000);             // cmp bx, C000h
            uint8_t *d_mov0 = jcc8(0x72);            // jb d_mov (ROM -> RAM: disjoint)
            B(0x89); B(0xDE);                        // mov si, bx
            B(0x81); B(0xE6); W(0x1FFF);             // and si, 1FFFh (hl_off)
            B(0x89); B(0xD0);                        // mov ax, dx
            B(0x25); W(0x1FFF);                      // and ax, 1FFFh (de_off)
            B(0x29); B(0xC6);                        // sub si, ax (hl_off - de_off)
            uint8_t *d_mov1 = jcc8(0x74);            // je d_mov (same addr)
            uint8_t *d_neg = jcc8(0x7C);             // jl d_neg (de_off > hl_off)
            B(0x83); B(0xFE); B(1);                  // cmp si, 1
            uint8_t *d_fill = jcc8(0x74);            // je d_fill (backward fill!)
            B(0x39); B(0xFE);                        // cmp si, di (hl_off - de_off >= k?)
            n4 = jcc8(0x72);                         // jb loop (overlap: byte loop)
            uint8_t *d_mov2 = jcc8(0xEB);            // jmp d_mov
            land8(d_neg);
            B(0xF7); B(0xDE);                        // neg si (de_off - hl_off > 0)
            B(0x39); B(0xFE);                        // cmp si, di (de_off - hl_off >= k?)
            n5 = jcc8(0x72);                         // jb loop (overlap: byte loop)
            uint8_t *d_mov3 = jcc8(0xEB);            // jmp d_mov
            land8(n0); land8(n1); land8(n2); land8(n3); land8(n4); land8(n5);
            B(0xE9); W((uint16_t) (loop - (o + 2))); // jmp loop
            land8(d_mov0); land8(d_mov1); land8(d_mov2); land8(d_mov3);
            B(0x51);                                 // push cx
            B(0x89); B(0xF9);                        // mov cx, di (k)
            B(0x89); B(0xF8);                        // mov ax, di (k)
            B(0x89); B(0xDE);                        // mov si, bx
            B(0x29); B(0xC6);                        // sub si, ax
            B(0x46);                                 // inc si (HL - k + 1)
            B(0x89); B(0xD7);                        // mov di, dx
            B(0x29); B(0xC7);                        // sub di, ax
            B(0x81); B(0xC7); W((uint16_t) (env->ram_delta + 1));   // add di, ram_delta + 1
            B(0x1E); B(0x06); B(0x1F); B(0x07);      // push ds; push es; pop ds; pop es
            B(0xFC);                                 // cld
            B(0xD1); B(0xE9);                        // shr cx, 1
            B(0xF3); B(0xA5);                        // rep movsw
            B(0x73); B(0x01); B(0xA4);               // jnc +1; movsb
            B(0x06); B(0x1F);                        // push es; pop ds (DS = ES = 0)
            uint8_t *d_adv = jcc8(0xEB);             // jmp d_adv
            land8(d_fill);
            B(0x51);                                 // push cx
            B(0x89); B(0xF9);                        // mov cx, di (k)
            B(0x57);                                 // push di (k)
            B(0x89); B(0xD0);                        // mov ax, dx
            B(0x29); B(0xF8);                        // sub ax, di
            B(0x05); W((uint16_t) (env->ram_delta + 1)); // add ax, ram_delta + 1
            B(0x89); B(0xC7);                        // mov di, ax (DE - k + 1 + ram)
            B(0x26); B(0x8A); B(0x07);               // mov al, es:[bx]
            B(0x88); B(0xC4);                        // mov ah, al
            B(0x1E); B(0x07);                        // push ds; pop es (ES = 0)
            B(0xFC);                                 // cld
            B(0xD1); B(0xE9);                        // shr cx, 1
            B(0xF3); B(0xAB);                        // rep stosw
            B(0x73); B(0x01); B(0xAA);               // jnc +1; stosb
            B(0x58);                                 // pop ax (k)
            land8(d_adv);
            B(0x29); B(0xC3);                        // sub bx, ax (HL -= k)
            B(0x29); B(0xC2);                        // sub dx, ax (DE -= k)
            B(0x59);                                 // pop cx
            B(0x29); B(0xC1);                        // sub cx, ax (BC -= k)
            B(0xE9); W((uint16_t) (flags - (o + 2))); // jmp flags
        }
#else
        B(0x80); B(0xFE); B((uint8_t) (ENV_RAM_BASE >> 8));
        uint8_t *n1 = jcc8(0x72);                    // jb loop (not work RAM)
        uint8_t *n0 = 0;
        if (ENV_RAM_END) {
            B(0x80); B(0xFE); B((uint8_t) (ENV_RAM_END >> 8));
            n0 = jcc8(0x73);                         // jae loop (mirror, mapper:
        }                                            // DE + k could also wrap)
        B(0x89); B(0xD6);                            // mov si, dx
        if (!RAM_LINEAR) { B(0x81); B(0xE6); W(ENV_RAM_MASK); }
        B(0x01); B(0xFE);                            // add si, di
        uint8_t *n2;
        if (RAM_LINEAR && !ENV_RAM_END) {
            n2 = jcc8(0x72);                         // jc loop (msxswan: past FFFFh)
        } else {
            B(0x81); B(0xFE); W(RAM_LINEAR ? ENV_RAM_END : (uint16_t) (ENV_RAM_MASK + 1u));
            n2 = jcc8(0x77);                         // ja loop (leaves it)
        }
        B(0x89); B(0xDE);                            // mov si, bx
        B(0x81); B(0xE6); W(src_mask);               // and si, 1FFFh / 03FFh
        B(0x01); B(0xFE);                            // add si, di
        B(0x81); B(0xFE); W((uint16_t) (src_mask + 1u));
        uint8_t *n3 = jcc8(0x77);                    // ja loop (next page)
        B(0x51);                                     // push cx
        B(0x89); B(0xF9);                            // mov cx, di (k)
        B(0x89); B(0xD7);                            // mov di, dx
        if (!RAM_LINEAR) {
            B(0x81); B(0xE7); W(ENV_RAM_MASK);       // and di, ram_mask
            B(0x81); B(0xC7); W(ENV_RAM_IRAM);       // add di, ram_iram
        } else {
            B(0x81); B(0xC7); W(env->ram_delta);     // add di, ram
        }
        B(0x89); B(0xDE);                            // mov si, bx
        B(0x1E); B(0x06); B(0x1F); B(0x07);          // push ds; push es; pop ds; pop es
        B(0xFC);                                     // cld (forwards, whatever came before)
        B(0xF3); B(0xA4);                            // rep movsb
        B(0x06); B(0x1F);                            // push es; pop ds (DS, ES: data)
        B(0x89); B(0xF0);                            // mov ax, si
        B(0x29); B(0xD8);                            // sub ax, bx (k)
        B(0x89); B(0xF3);                            // mov bx, si (HL + k)
        B(0x01); B(0xC2);                            // add dx, ax (DE + k)
        B(0x59);                                     // pop cx
        B(0x29); B(0xC1);                            // sub cx, ax (BC - k)
        B(0xE9); W((uint16_t) (flags - (o + 2)));    // jmp flags
#ifdef GGSWAN_MSX
        /*
         * msxswan: a destination in the low RAM (0000h-DFFFh, a page of
         * the slot of the RAM: key FFh), the run inside one page, the
         * source inside one: rep movsb through the RAM window (segment
         * 1000h, the Z80's addresses), as the writes of MSX_LOW_RAM_NATIVE
         * (byte after byte forwards: the same as the LDIs, overlapping or
         * not). Saves the STEP helper for Salamander's LDIRs of 2 bytes,
         * some 650 a frame in play.
         */
        land8(n1);
        B(0x89); B(0xD6);                            // mov si, dx
        B(0xC1); B(0xEE); B(13);                     // shr si, 13 (the page)
        B(0x80); B(0xBC); W(SA(msx_keys)); B(0xFF);  // cmp byte [si + msx_keys], FFh
        uint8_t *m0 = jcc8(0x75);                    // jne loop
        B(0x89); B(0xD6);                            // mov si, dx
        B(0x81); B(0xE6); W(0x1FFF);                 // and si, 1FFFh
        B(0x01); B(0xFE);                            // add si, di
        B(0x81); B(0xFE); W(0x2000);
        uint8_t *m1 = jcc8(0x77);                    // ja loop (next page)
        B(0x89); B(0xDE);                            // mov si, bx
        B(0x81); B(0xE6); W(0x1FFF);                 // and si, 1FFFh
        B(0x01); B(0xFE);                            // add si, di
        B(0x81); B(0xFE); W(0x2000);
        uint8_t *m2 = jcc8(0x77);                    // ja loop (next page)
        B(0x51);                                     // push cx
        B(0x89); B(0xF9);                            // mov cx, di (k)
        B(0x89); B(0xD7);                            // mov di, dx
        B(0x89); B(0xDE);                            // mov si, bx
        B(0x1E); B(0x06); B(0x1F);                   // push ds; push es; pop ds (the source's)
        B(0x68); W(0x1000); B(0x07);                 // push 1000h; pop es (the RAM window)
        B(0xFC);                                     // cld
        B(0xF3); B(0xA4);                            // rep movsb
        B(0x1F);                                     // pop ds (data)
        B(0x1E); B(0x07);                            // push ds; pop es
        B(0x89); B(0xF0);                            // mov ax, si
        B(0x29); B(0xD8);                            // sub ax, bx (k)
        B(0x89); B(0xF3);                            // mov bx, si (HL + k)
        B(0x01); B(0xC2);                            // add dx, ax (DE + k)
        B(0x59);                                     // pop cx
        B(0x29); B(0xC1);                            // sub cx, ax (BC - k)
        B(0xE9); W((uint16_t) (flags - (o + 2)));    // jmp flags
        land8(m0); land8(m1); land8(m2);
        land8(n0); land8(n2); land8(n3);
#else
        land8(n0); land8(n1); land8(n2); land8(n3);
#endif
        B(0xE9); W((uint16_t) (loop - (o + 2)));     // jmp loop
#endif
    }
    return (uint16_t) (o - o_start);
}

/*
 * Routine for OUT (BFh),A: the VDP control port. AL = byte. The first byte
 * is latched; the second sets address and code (and for a read, the
 * prefetch). Register writes (code 2): CF = 1, the caller uses the helper.
 * Uses SI; AL, AH kept.
 */
/*
 * IN A,(7Eh) (the V counter; and its even mirrors 40h-7Eh): AL = the
 * counter as z80_in (gg_current_line: frame position / 228, at most 261;
 * past DAh, 6 less), the position as the CTL routine finds it (frame_given
 * - left_base - [cycles]); AH and the others kept. CF = 1: not plain (as
 * there: fl_off, frame_given past 16 bits), the caller uses the helper.
 * Sailor Moon S's loading screens read it ~100 times a frame.
 */
#ifndef GGSWAN_SG1000
/*
 * ggswan, smsswan: the same result with no division when the position is
 * inside the last line started - line_pos - 228 <= pos < line_pos, where
 * line_pos is started * 228 (gg.c, set_started; the LINE routine): the
 * line is started - 1. That is where a line interrupt's handler reads the
 * counter (OutRun's does at every interrupt, 67 reads a frame: 84 cycles
 * each by the cycle model, 15 of them the DIV). Anywhere else the
 * division, as before. The position without a jump taken in the usual
 * case (left above 0 and not above frame_given: no borrow); DX pushed for
 * the division only; AH put back through the stack (AL stored over the
 * AX pushed).
 */
uint16_t drc_emit_vcnt_stub(const drc_env_t *e, uint8_t *out, uint16_t out_off) {
    env_cache(e);
    o = o_start = out; o_base = out_off;
    B(0x80); B(0x3E); W(SA(fl_off)); B(0);           // cmp byte [fl_off], 0
    uint8_t *c1 = jcc8(0x75);                        // jne C
    B(0x83); B(0x3E); W(VA(frame_given) + 2); B(0);  // cmp word [frame_given + 2], 0
    uint8_t *c2 = jcc8(0x75);                        // jne C
    B(0x57); B(0x50);                                // push di, ax
    B(0x8B); B(0x3E); W(SA(left_base));              // mov di, [left_base]
    B(0x03); B(0x3E); W(SA(cycles));                 // add di, [cycles] (left)
    B(0xA1); W(VA(frame_given));                     // mov ax, [frame_given]
    // pos = frame_given - left, or 0 with left above 0 and above
    // frame_given: a borrow, and left not 0 or less
    B(0x29); B(0xF8);                                // sub ax, di
    uint8_t *p1 = jcc8(0x73);                        // jnc P
    B(0x85); B(0xFF);                                // test di, di
    uint8_t *p2 = jcc8(0x7E);                        // jle P
    B(0x31); B(0xC0);                                // xor ax, ax
    land8(p1); land8(p2);                            // P:
    B(0x8B); B(0x3E); W(VA(line_pos));               // mov di, [line_pos]
    B(0x29); B(0xC7);                                // sub di, ax (line_pos - pos)
    uint8_t *d1 = jcc8(0x76);                        // jbe D (the line not started yet)
    B(0x81); B(0xFF); W(GG_CYCLES_PER_LINE);         // cmp di, 228
    uint8_t *d2 = jcc8(0x77);                        // ja D (a line before the last started)
    B(0xA1); W(VA(started));                         // mov ax, [started]
    B(0x48);                                         // dec ax (the line)
    uint8_t *have = o;                               // J: AX = the line, 261 at most
#ifdef GGSWAN_SMS
    B(0x3B); B(0x06); W(VA(vcnt_max));               // cmp ax, [vcnt_max] (DAh or EAh)
#else
    B(0x3D); W(0xDA);                                // cmp ax, DAh
#endif
    B(0x76); B(0x03);                                // jbe +3
    B(0x2D); W(6);                                   // sub ax, 6
    B(0x89); B(0xE7);                                // mov di, sp
    B(0x36); B(0x88); B(0x05);                       // mov ss:[di], al (the AX pushed: AH as it was)
    B(0x58); B(0x5F);                                // pop ax, di
    B(0xF8); B(0xC3);                                // clc; ret
    land8(c1); land8(c2);
    B(0xF9); B(0xC3);                                // C: stc; ret
    land8(d1); land8(d2);                            // D:
    B(0x52);                                         // push dx
    B(0x31); B(0xD2);                                // xor dx, dx
    B(0xBF); W(GG_CYCLES_PER_LINE);                  // mov di, 228
    B(0xF7); B(0xF7);                                // div di (ax = line)
    B(0x5A);                                         // pop dx
    B(0x3D); W(GG_LINES - 1);                        // cmp ax, 261
    B(0x76); B((uint8_t) (have - (o + 1)));          // jbe J
    B(0xB8); W(GG_LINES - 1);                        // mov ax, 261
    B(0xEB); B((uint8_t) (have - (o + 1)));          // jmp J
    return (uint16_t) (o - o_start);
}
#else
uint16_t drc_emit_vcnt_stub(const drc_env_t *e, uint8_t *out, uint16_t out_off) {
    env_cache(e);
    o = o_start = out; o_base = out_off;
    B(0x80); B(0x3E); W(SA(fl_off)); B(0);           // cmp byte [fl_off], 0
    uint8_t *c1 = jcc8(0x75);                        // jne C
    B(0x83); B(0x3E); W(VA(frame_given) + 2); B(0);  // cmp word [frame_given + 2], 0
    uint8_t *go = jcc8(0x74);                        // je go
    land8(c1);
    B(0xF9); B(0xC3);                                // stc; ret
    land8(go);
    B(0x52); B(0x57); B(0x50);                       // push dx, di, ax
    B(0x8B); B(0x3E); W(SA(left_base));              // mov di, [left_base]
    B(0x03); B(0x3E); W(SA(cycles));                 // add di, [cycles] (left)
    B(0xA1); W(VA(frame_given));                     // mov ax, [frame_given]
    B(0x85); B(0xFF);                                // test di, di
    B(0x7E); B(0x08);                                // jle +8 (sub)
    B(0x39); B(0xC7);                                // cmp di, ax
    B(0x76); B(0x04);                                // jbe +4 (sub)
    B(0x31); B(0xC0);                                // xor ax, ax
    B(0xEB); B(0x02);                                // jmp +2
    B(0x29); B(0xF8);                                // sub ax, di (pos)
    B(0x31); B(0xD2);                                // xor dx, dx
    B(0xBF); W(GG_CYCLES_PER_LINE);                  // mov di, 228
    B(0xF7); B(0xF7);                                // div di (ax = line)
    B(0x3D); W(GG_LINES - 1);                        // cmp ax, 261
    B(0x76); B(0x03);                                // jbe +3
    B(0xB8); W(GG_LINES - 1);                        // mov ax, 261
#ifdef GGSWAN_SMS
    B(0x3B); B(0x06); W(VA(vcnt_max));               // cmp ax, [vcnt_max] (DAh or EAh)
#else
    B(0x3D); W(0xDA);                                // cmp ax, DAh
#endif
    B(0x76); B(0x03);                                // jbe +3
    B(0x2D); W(6);                                   // sub ax, 6
    B(0x88); B(0xC2);                                // mov dl, al
    B(0x58);                                         // pop ax
    B(0x88); B(0xD0);                                // mov al, dl
    B(0x5F); B(0x5A);                                // pop di, dx
    B(0xF8); B(0xC3);                                // clc; ret
    return (uint16_t) (o - o_start);
}
#endif

/*
 * Routine for IN A,(7Eh) / (CP n | AND A | OR A) / (JR|JP) cc back
 * (at env->vwait_off): skips in O(1) all T-cycle turns whose V counter
 * keeps the loop going, stopping before the first turn that changes the
 * condition or exhausts [cycles] (or would wrap 16-bit pos/left).
 * In: SI = n | (cc << 8) | (T << 10), where cc = 0..3 (NZ/Z/NC/C) and
 * T = cycles per taken turn (25, 27, 28, or 30).
 * Keeps AX, BX, CX, DX, BP, DS, ES; uses SI, DI and x86 flags.
 */
uint16_t drc_emit_vwait_stub(const drc_env_t *e, uint8_t *out, uint16_t out_off) {
    env_cache(e);
    o = o_start = out; o_base = out_off;
#ifdef GGSWAN_HOST
#define VW_JBACK(op, dst) do { int16_t r_ = (int16_t) ((dst) - (o + 2)); \
        if (r_ < -128 || r_ > 127) { extern void abort(void); abort(); } \
        B(op); B((uint8_t) r_); } while (0)
#else
#define VW_JBACK(op, dst) do { B(op); B((uint8_t) ((dst) - (o + 1))); } while (0)
#endif
    B(0x80); B(0x3E); W(SA(fl_off)); B(0);           // cmp byte [fl_off], 0
    uint8_t *e1 = jcc8(0x75);                        // jne early_ret
    B(0x83); B(0x3E); W(VA(frame_given) + 2); B(0);  // cmp word [frame_given + 2], 0
    uint8_t *e2 = jcc8(0x75);                        // jne early_ret
    B(0x83); B(0x3E); W(SA(cycles)); B(0);           // cmp word [cycles], 0
    uint8_t *go = jcc8(0x7F);                        // jg go
    land8(e1); land8(e2);
    B(0xC3);                                         // early_ret: ret
    land8(go);

    B(0x50); B(0x53); B(0x51); B(0x52); B(0x55);     // push ax, bx, cx, dx, bp
    B(0x89); B(0xF3);                                // mov bx, si (BL = n, BH = cc | (T << 2))
    B(0x8B); B(0x0E); W(SA(cycles));                 // mov cx, [cycles] (cur_cyc > 0)
    B(0x8B); B(0x3E); W(SA(left_base));              // mov di, [left_base]
    B(0x01); B(0xCF);                                // add di, cx (DI = left = left_base + cur_cyc)
    B(0xA1); W(VA(frame_given));                     // mov ax, [frame_given] (fg)
    B(0x85); B(0xFF);                                // test di, di
    uint8_t *pos_ok = jcc8(0x7E);                    // jle pos_ok
    B(0x39); B(0xC7);                                // cmp di, ax
    uint8_t *bail0 = jcc8(0x77);                     // ja bail (di > 0 && di > fg: k = 0)
    land8(pos_ok);
    B(0x29); B(0xF8);                                // sub ax, di (AX = pos = fg - di)

    // BP = max_skip = min(cur_cyc - 1, (uint16_t)(di + 8000h), FFFFh - pos)
    B(0x89); B(0xCD);                                // mov bp, cx
    B(0x4D);                                         // dec bp (cur_cyc - 1)
    B(0x81); B(0xC7); W(0x8000);                     // add di, 8000h (di_room)
    B(0x39); B(0xFD);                                // cmp bp, di
    B(0x76); B(0x02); B(0x89); B(0xFD);              // jbe +2; mov bp, di
    B(0x89); B(0xC7); B(0xF7); B(0xD7);              // mov di, ax; not di (FFFFh - pos)
    B(0x39); B(0xFD);                                // cmp bp, di
    B(0x76); B(0x02); B(0x89); B(0xFD);              // jbe +2; mov bp, di

    // DI = pos, SI = line = min(pos / 228, 261), DX = vmax, AL = vcnt(line)
    B(0x89); B(0xC7);                                // mov di, ax (DI = pos)
    B(0x31); B(0xD2);                                // xor dx, dx
    B(0xBE); W(GG_CYCLES_PER_LINE);                  // mov si, 228
    B(0xF7); B(0xF6);                                // div si (AX = pos / 228)
    B(0x3D); W(GG_LINES - 1);                        // cmp ax, 261
    B(0x76); B(0x03); B(0xB8); W(GG_LINES - 1);      // jbe +3; mov ax, 261
    B(0x89); B(0xC6);                                // mov si, ax (SI = line)
#ifdef GGSWAN_SMS
    B(0x8B); B(0x16); W(VA(vcnt_max));               // mov dx, [vcnt_max] (DAh or EAh)
#else
    B(0xBA); W(0xDA);                                // mov dx, DAh
#endif
    B(0x39); B(0xD0);                                // cmp ax, dx
    B(0x76); B(0x03); B(0x2D); W(6);                 // jbe +3; sub ax, 6 (AL = v)

    // Dispatch on cc = BH & 3 (fast path: cc == 0 JR/JP NZ)
    B(0x88); B(0xFC);                                // mov ah, bh
    B(0x80); B(0xE4); B(0x03);                       // and ah, 3
    uint8_t *chk123 = jcc8(0x75);                    // jnz chk123
    // cc == 0 (NZ): taken iff v != n
    B(0x38); B(0xD8);                                // cmp al, bl
    uint8_t *bail1 = jcc8(0x74);                     // je bail (already stopped)
    B(0x88); B(0xD8);                                // mov al, bl
    B(0x30); B(0xE4);                                // xor ah, ah (AX = n)
    B(0x39); B(0xC6);                                // cmp si, ax (line < n ?)
    uint8_t *nz_s2 = jcc8(0x73);                     // jae nz_seg2
    B(0x39); B(0xD0);                                // cmp ax, dx (n <= vmax ?)
    uint8_t *hs0 = jcc8(0x76);                       // jbe have_stop
    land8(nz_s2);
    B(0x83); B(0xC0); B(6);                          // add ax, 6 (n + 6)
    B(0x39); B(0xD0);                                // cmp ax, dx (n + 6 > vmax ?)
    uint8_t *ns0 = jcc8(0x76);                       // jbe no_stop
    B(0x39); B(0xF0);                                // cmp ax, si (n + 6 > line ?)
    uint8_t *hs1 = jcc8(0x77);                       // ja have_stop
    uint8_t *ns1 = jcc8(0xEB);                       // jmp no_stop

    // bail (reachable by short jumps from prologue, cc == 0, and cc == 1..3)
    land8(bail0); land8(bail1);
    uint8_t *bail_lbl = o;
    B(0x5D); B(0x5A); B(0x59); B(0x5B); B(0x58);     // bail: pop bp, dx, cx, bx, ax
    B(0xC3);                                         // ret

    // cc == 1 (Z), 2 (NC), 3 (C)
    land8(chk123);
    B(0x80); B(0xFC); B(2);                          // cmp ah, 2
    uint8_t *chk_z = jcc8(0x72);                     // jb chk_z (cc == 1)
    uint8_t *chk_nc = jcc8(0x74);                    // je chk_nc (cc == 2)
    // cc == 3 (C): taken iff v < n
    B(0x38); B(0xD8);                                // cmp al, bl
    VW_JBACK(0x73, bail_lbl);                        // jae bail
    B(0x88); B(0xD8);                                // mov al, bl
    B(0x30); B(0xE4);                                // xor ah, ah (AX = n)
    B(0x39); B(0xD6);                                // cmp si, dx (line <= vmax ?)
    uint8_t *c_s2 = jcc8(0x77);                      // ja c_seg2
    B(0x39); B(0xD0);                                // cmp ax, dx (n <= vmax ?)
    uint8_t *hs2 = jcc8(0x76);                       // jbe have_stop
    land8(c_s2);
    B(0x83); B(0xC0); B(6);                          // add ax, 6
    uint8_t *hs3 = jcc8(0xEB);                       // jmp have_stop

    // cc == 2 (NC): taken iff v >= n
    land8(chk_nc);
    B(0x38); B(0xD8);                                // cmp al, bl
    VW_JBACK(0x72, bail_lbl);                        // jb bail
    B(0x39); B(0xD6);                                // cmp si, dx (line <= vmax ?)
    uint8_t *ns2 = jcc8(0x77);                       // ja no_stop
    B(0x89); B(0xD0);                                // mov ax, dx (vmax)
    B(0x83); B(0xE8); B(5);                          // sub ax, 5 (vmax - 5)
    B(0x38); B(0xD8);                                // cmp al, bl (vmax - 5 < n ?)
    uint8_t *ns3 = jcc8(0x73);                       // jae no_stop
    B(0x89); B(0xD0);                                // mov ax, dx
    B(0x40);                                         // inc ax (vmax + 1)
    uint8_t *hs4 = jcc8(0xEB);                       // jmp have_stop

    // cc == 1 (Z): taken iff v == n
    land8(chk_z);
    B(0x38); B(0xD8);                                // cmp al, bl
    VW_JBACK(0x75, bail_lbl);                        // jne bail
    B(0x89); B(0xF0);                                // mov ax, si
    B(0x40);                                         // inc ax (line + 1)
    B(0x3D); W(GG_LINES);                            // cmp ax, 262
    uint8_t *ns4 = jcc8(0x73);                       // jae no_stop

    // have_stop: AX = stop_line (1..261), DI = pos, BP = max_skip
    land8(hs0); land8(hs1); land8(hs2); land8(hs3); land8(hs4);
    B(0x6B); B(0xC0); B(57);                         // imul ax, ax, 57
    B(0xC1); B(0xE0); B(2);                          // shl ax, 2 (stop_line * 228)
    B(0x29); B(0xF8);                                // sub ax, di (delta = target_pos - pos)
    B(0x88); B(0xFB);                                // mov bl, bh
    B(0xC0); B(0xEB); B(2);                          // shr bl, 2
    B(0x30); B(0xFF);                                // xor bh, bh (BX = T)
    B(0x01); B(0xD8);                                // add ax, bx
    B(0x48);                                         // dec ax (u = delta + T - 1)
    B(0x89); B(0xC6);                                // mov si, ax (SI = u)
    B(0x31); B(0xD2);                                // xor dx, dx
    B(0xF7); B(0xF3);                                // div bx (DX = u % T)
    B(0x29); B(0xD6);                                // sub si, dx (SI = skip = k * T)
    B(0x39); B(0xEE);                                // cmp si, bp (skip <= max_skip ?)
    uint8_t *apply_j = jcc8(0x76);                   // jbe apply_skip
    uint8_t *clamp_j = jcc8(0xEB);                   // jmp clamp_with_bx

    // no_stop: unpack T into BX, then skip floor(max_skip / T) * T
    land8(ns0); land8(ns1); land8(ns2); land8(ns3); land8(ns4);
    B(0x88); B(0xFB);                                // mov bl, bh
    B(0xC0); B(0xEB); B(2);                          // shr bl, 2
    B(0x30); B(0xFF);                                // xor bh, bh (BX = T)
    land8(clamp_j);
    B(0x89); B(0xE8);                                // mov ax, bp (max_skip)
    B(0x31); B(0xD2);                                // xor dx, dx
    B(0xF7); B(0xF3);                                // div bx (DX = max_skip % T)
    B(0x89); B(0xEE);                                // mov si, bp
    B(0x29); B(0xD6);                                // sub si, dx (SI = floor(max_skip / T) * T)
    land8(apply_j);
    B(0x29); B(0xF1);                                // sub cx, si (cur_cyc -= skip)
    B(0x89); B(0x0E); W(SA(cycles));                 // mov [cycles], cx
    B(0x5D); B(0x5A); B(0x59); B(0x5B); B(0x58);     // pop bp, dx, cx, bx, ax
    B(0xC3);                                         // ret
#undef VW_JBACK
    return (uint16_t) (o - o_start);
}

#ifdef GGSWAN_SG1000
/*
 * sgswan: the TMS9918A's ports without the C helper (gg.c: vdp_write_data,
 * vdp_read_data, vdp_read_status, vdp_write_control). The VRAM is at
 * SG_VRAM_SEG:SG_VRAM_OFF (the RAM window, main.c); a byte that changes
 * marks what the screen is made from again (sg_video.inc). AL the byte in
 * or out; SI, DI, ES and the flags used, the rest kept.
 */
#define VS(field) ((uint16_t) (env->sg_vdp + offsetof(gg_vdp_t, field)))
// (sfswan: the VRAM is read through another segment, env->sf_vseg, a ROM
// window on its bank; ES is the memory's again afterwards)
static void sg_vram_es(void) {
#ifdef GGSWAN_MSX
    B(0xBF); W(env->msx_vseg ? env->msx_vseg : SG_VRAM_SEG);
#else
    B(0xBF); W(FLAT ? FENV(sf_vseg) : SG_VRAM_SEG);   // mov di, the VRAM's segment
#endif
    B(0x8E); B(0xC7);                                // mov es, di
}
static void sg_vram_done(void) {
    if (!FLAT)
        return;
    B(0xBF); W(SG_VRAM_SEG);                         // mov di, the memory's segment
    B(0x8E); B(0xC7);                                // mov es, di (the flags kept)
}
#ifndef GGSWAN_MSX
// sfswan: the RAM window on a PSRAM bank (AX kept)
static void sf_ram_bank(uint16_t bank) {
    B(0x50);                                         // push ax
    B(0xB8); W(bank);                                // mov ax, bank
    B(0xE7); B(0xD0);                                // out D0h, ax
    B(0x58);                                         // pop ax
}
#endif
#ifdef GGSWAN_MSX
// msxswan: the RAM window on the VRAM's bank (1) or back on the RAM's (0),
// AX kept (the run stubs below: the VRAM is written through it)
static void msx_win_vram(uint8_t on) {
    if (env->msx_vbank == 0xFFFF)
        return;
    B(0x50);                                         // push ax
    B(0xB8); W(on ? env->msx_vbank : env->msx_rbank); // mov ax, bank
    B(0xE7); B(0xD0);                                // out D0h, ax
    B(0x58);                                         // pop ax
}
#endif
static void sg_addr_next(void) {
    B(0x46);                                         // inc si
    B(0x81); B(0xE6); W(0x3FFF);                     // and si, 3FFFh
    B(0x89); B(0x36); W(VS(addr));                   // mov [addr], si
}
uint16_t drc_emit_sg_stubs(const drc_env_t *e, uint8_t *out, uint16_t out_off, uint16_t *at) {
    env_cache(e);
    o = o_start = out; o_base = out_off;
    // the data port, out: always VRAM
    at[0] = here();
    B(0x8B); B(0x36); W(VS(addr));                   // mov si, [addr]
    sg_vram_es();
    B(0x26); B(0x38); B(0x84); W(SG_VRAM_OFF);       // cmp es:[si + vram], al
    sg_vram_done();
    uint8_t *same = jcc8(0x74);                      // je same
#ifdef GGSWAN_MSX
    if (env->msx_vbank != 0xFFFF) {
        B(0xBF); W(SG_VRAM_SEG); B(0x8E); B(0xC7);   // mov di, 1000h; mov es, di (DI dead after)
        B(0x97);                                     // xchg ax, di (preserve AL/AH without stack)
        B(0xB8); W(env->msx_vbank); B(0xE7); B(0xD0);// mov ax, msx_vbank; out D0h, ax
        B(0x97);                                     // xchg ax, di
        B(0x26); B(0x88); B(0x84); W(SG_VRAM_OFF);   // mov es:[si + vram], al
        B(0x97);                                     // xchg ax, di
        B(0xB8); W(env->msx_rbank); B(0xE7); B(0xD0);// mov ax, msx_rbank; out D0h, ax
        B(0x97);                                     // xchg ax, di
    } else {
        B(0x26); B(0x88); B(0x84); W(SG_VRAM_OFF);   // mov es:[si + vram], al
    }
#else
    if (FLAT && FENV(sf_vbank) != 0xFFFF) {
        // (sfswan: written through the RAM window, moved to the VRAM's
        // bank for the byte: the same segment as the memory's)
        sf_ram_bank(FENV(sf_vbank));
        B(0x26); B(0x88); B(0x84); W(SG_VRAM_OFF);   // mov es:[si + vram], al
        sf_ram_bank(FENV(sf_rbank));
    } else if (FLAT) {
        // (the PC tools: no banks, the read segment can be written)
        sg_vram_es();
        B(0x26); B(0x88); B(0x84); W(SG_VRAM_OFF);
        sg_vram_done();
    } else {
    B(0x26); B(0x88); B(0x84); W(SG_VRAM_OFF);       // mov es:[si + vram], al
    }
#endif
    B(0x89); B(0xF7);                                // mov di, si
    B(0xC1); B(0xEF); B(0x04);                       // shr di, 4
    // If this 16-byte strip is already dirty, page[] and any are already 1
    // (sg_video.inc always clears dirty[p*32..+31] together with page[p])
    B(0x80); B(0xBD); W(SG_DIRTY_ADDR); B(0);        // cmp byte [di + dirty], 0
    uint8_t *dirty_ok = jcc8(0x75);                  // jne dirty_ok
    B(0xC6); B(0x85); W(SG_DIRTY_ADDR); B(1);        // mov byte [di + dirty], 1
    B(0xC1); B(0xEF); B(0x05);                       // shr di, 5
    B(0xC6); B(0x85); W(SG_PAGE_ADDR); B(1);         // mov byte [di + page], 1
    B(0xC6); B(0x06); W(SG_ANY_ADDR); B(1);          // mov byte [any], 1
    land8(dirty_ok);
    land8(same);
    B(0xA2); W(VS(read_buffer));                     // mov [read_buffer], al
    sg_addr_next();
    B(0xC6); B(0x06); W(VS(latch_full)); B(0);       // latch_full = 0
    B(0xC3);                                         // ret
    // the data port, in: the byte read ahead, the next one read
    at[1] = here();
    B(0x8B); B(0x36); W(VS(addr));                   // mov si, [addr]
    sg_vram_es();
    B(0x26); B(0x8A); B(0x84); W(SG_VRAM_OFF);       // mov al, es:[si + vram]
    sg_vram_done();
    B(0x86); B(0x06); W(VS(read_buffer));            // xchg al, [read_buffer]
    sg_addr_next();
    B(0xC6); B(0x06); W(VS(latch_full)); B(0);       // latch_full = 0
    B(0xC3);                                         // ret
    // the status: bits 0-4 are 1 without a fifth sprite; read, it clears
    at[2] = here();
    B(0xA0); W(VS(status));                          // mov al, [status]
    B(0xA8); B(0x40);                                // test al, 40h
    B(0x75); B(0x02);                                // jnz +2
    B(0x0C); B(0x1F);                                // or al, 1Fh
    B(0xC6); B(0x06); W(VS(status)); B(0);           // status = 0
    B(0xC6); B(0x06); W(VS(line_pending)); B(0);     // line_pending = 0
    B(0xC6); B(0x06); W(VS(latch_full)); B(0);       // latch_full = 0
    B(0xC6); B(0x06); W(ZA(irq)); B(0);              // (no request left)
    B(0xC3);                                         // ret
    // the control port: byte 1 latches low address; byte 2 sets address
    // (read/write) or updates registers R2..R7 (and unchanged R0/R1) inline.
    // Only changed R0/R1 (or R1 turning on display for first time in frame)
    // return CF = 1 for the C helper.
    at[3] = here();
    B(0x80); B(0x3E); W(VS(latch_full)); B(0);       // cmp byte [latch_full], 0
    uint8_t *second = jcc8(0x75);                    // jne second
    B(0xA2); W(VS(latch));                           // mov [latch], al
    B(0xA2); W(VS(addr));                            // mov [addr], al (low byte)
    B(0xC6); B(0x06); W(VS(latch_full)); B(1);       // latch_full = 1
    B(0xF8); B(0xC3);                                // clc; ret
    land8(second);
    B(0xA8); B(0x80);                                // test al, 80h
    uint8_t *regw = jcc8(0x75);                      // jnz reg_write
    // Address setup: [addr] low byte already holds [latch] from byte 1
    B(0x50);                                         // push ax
    B(0xC6); B(0x06); W(VS(latch_full)); B(0);       // latch_full = 0
    B(0x88); B(0xC4);                                // mov ah, al
    B(0x80); B(0xE4); B(0x3F);                       // and ah, 3Fh
    B(0x88); B(0x26); W(VS(addr) + 1);               // mov [addr + 1], ah
    B(0xA8); B(0x40);                                // test al, 40h
    uint8_t *is_rd = jcc8(0x74);                     // jz is_read
    B(0xC6); B(0x06); W(VS(code)); B(1);             // mov byte [code], 1
    B(0x58);                                         // pop ax
    B(0xF8); B(0xC3);                                // clc; ret
    land8(is_rd);
    B(0xC6); B(0x06); W(VS(code)); B(0);             // mov byte [code], 0
    B(0x8B); B(0x36); W(VS(addr));                   // mov si, [addr]
    sg_vram_es();
    B(0x26); B(0x8A); B(0x84); W(SG_VRAM_OFF);       // mov al, es:[si + vram]
    sg_vram_done();
    B(0xA2); W(VS(read_buffer));                     // mov [read_buffer], al
    sg_addr_next();
    B(0x58);                                         // pop ax
    B(0xF8); B(0xC3);                                // clc; ret
    land8(regw);
    // Register write: gg_platform_vdp_reg is a no-op on TMS9918A DRC targets;
    // R2..R7 have no IRQ/break/reg1_frame side effects.
    B(0x89); B(0xC6);                                // mov si, ax
    B(0x83); B(0xE6); B(0x07);                       // and si, 7
    B(0x50);                                         // push ax
    B(0x8A); B(0x26); W(VS(latch));                  // mov ah, [latch]
    B(0x83); B(0xFE); B(0x02);                       // cmp si, 2
    uint8_t *reg_ok = jcc8(0x73);                    // jae reg_commit
    // R0 or R1: safe inline only if value unchanged (and for R1, display bit
    // not turning on before reg1_frame recorded it)
    B(0x3A); B(0xA4); W(VS(reg));                    // cmp ah, [si + reg]
    uint8_t *reg_slow1 = jcc8(0x75);                 // jne reg_slow
    B(0x85); B(0xF6);                                // test si, si (r == 0?)
    uint8_t *reg_ok0 = jcc8(0x74);                   // jz reg_commit
    B(0xF6); B(0xC4); B(0x40);                       // test ah, 40h
    uint8_t *reg_ok1 = jcc8(0x74);                   // jz reg_commit
    B(0xF6); B(0x06); W(VS(reg1_frame)); B(0x40);    // test byte [reg1_frame], 40h
    uint8_t *reg_ok2 = jcc8(0x75);                   // jnz reg_commit
    land8(reg_slow1);
    B(0x58);                                         // pop ax
    B(0xF9); B(0xC3);                                // stc; ret
    land8(reg_ok); land8(reg_ok0); land8(reg_ok1); land8(reg_ok2);
    B(0x88); B(0xA4); W(VS(reg));                    // mov [si + reg], ah
    B(0xC6); B(0x06); W(VS(latch_full)); B(0);       // latch_full = 0
    B(0xC6); B(0x06); W(VS(code)); B(2);             // code = 2
    B(0x88); B(0xC4);                                // mov ah, al
    B(0x80); B(0xE4); B(0x3F);                       // and ah, 3Fh
    B(0x88); B(0x26); W(VS(addr) + 1);               // mov [addr + 1], ah (low byte already latch)
    B(0x58);                                         // pop ax
    B(0xF8); B(0xC3);                                // clc; ret

    // Bulk VRAM copy/fill stubs (non-FLAT only: SG-1000 and ColecoVision)
    if (FLAT) {
        at[4] = 0;
        at[5] = 0;
        return (uint16_t) (o - o_start);
    }
    // at[4] sg_out_run_off: copy DI bytes (1..255) from Z80 [BX..] to VRAM.
    // Preserves AX, CX, DX, BP; advances BX += k, updates VRAM/dirty/page/any,
    // read_buffer, addr, latch_full = 0, returns CF = 0. On source page cross,
    // VRAM wrap, or MegaCart top page: leaves state untouched, returns CF = 1.
    at[4] = here();
    {
        uint16_t smask = ENV_SEGTAB_1K ? 0x03FFu : 0x1FFFu;
        B(0x89); B(0xDE);                            // mov si, bx
        B(0x81); B(0xE6); W(smask);                  // and si, smask
        B(0x01); B(0xFE);                            // add si, di
        B(0x81); B(0xFE); W((uint16_t) (smask + 1u)); // cmp si, smask + 1
        uint8_t *b0 = jcc8(0x77);                    // ja bail
        uint8_t *b1 = 0;
#ifdef GGSWAN_MSX
        // (an empty slot: not here; a source in the RAM window, the
        // MSX's low RAM, is copied to IRAM first, below: the window is
        // the VRAM's while copying)
        B(0x89); B(0xDE);                            // mov si, bx
        B(0xC1); B(0xC6); B(0x03);                   // rol si, 3
        B(0x83); B(0xE6); B(0x07);                   // and si, 7 (the page)
        B(0x80); B(0xBC); W(SA(msx_keys)); B(0xFD);  // cmp byte [si + msx_keys], FDh
        b1 = jcc8(0x74);                             // je bail
#endif
        if (c_cv_megacart) {
            B(0x81); B(0xFB); W(0xFC00);             // cmp bx, FC00h
            b1 = jcc8(0x73);                         // jae bail
        }
        B(0x8B); B(0x36); W(VS(addr));               // mov si, [addr]
        B(0x81); B(0xE6); W(0x3FFF);                 // and si, 3FFFh (va)
        B(0x50);                                     // push ax
        B(0x89); B(0xF0);                            // mov ax, si
        B(0x01); B(0xF8);                            // add ax, di (va + k)
        B(0x3D); W(0x4000);                          // cmp ax, 4000h
        uint8_t *ok = jcc8(0x76);                    // jbe ok
        B(0x58);                                     // pop ax
        land8(b0);
        if (b1) land8(b1);
        B(0xF9); B(0xC3);                            // stc; ret
        land8(ok);
        B(0x25); W(0x3FFF);                          // and ax, 3FFFh
        B(0xA3); W(VS(addr));                        // mov [addr], ax
        B(0xC6); B(0x06); W(VS(latch_full)); B(0);   // latch_full = 0
        B(0x51);                                     // push cx (save BC)
        B(0x89); B(0xF9);                            // mov cx, di (k)
        B(0x89); B(0xF7);                            // mov di, si (va)
        B(0x81); B(0xC7); W(SG_VRAM_OFF);            // add di, C000h
        B(0x89); B(0xDE);                            // mov si, bx (HL)
        B(0xC1); B(0xC6); B(ENV_SEGTAB_1K ? 0x07 : 0x04); // rol si, 7 / 4
        B(0x83); B(0xE6); B(ENV_SEGTAB_1K ? 0x7E : 0x0E); // and si, 7Eh / 0Eh
        B(0x8B); B(0xB4); W(ENV_SEGTAB);             // mov si, [si + segtab]
#ifdef GGSWAN_MSX
        uint8_t msx_stage = env->msx_vbank != 0xFFFF && env->msx_tmp_addr;
        if (msx_stage) {
            // (msxswan: a source in the low RAM, segment 1000h, the RAM
            // window: the run copied to the IRAM buffer first, HL then
            // moved back by [arg])
            B(0xC7); B(0x06); W(SA(arg)); W(0);      // mov word [arg], 0
            B(0x81); B(0xFE); W(0x1000);             // cmp si, 1000h
            uint8_t *direct = jcc8(0x75);            // jne direct
            B(0x89); B(0xD8);                        // mov ax, bx
            B(0x2D); W(env->msx_tmp_addr);           // sub ax, tmp
            B(0xA3); W(SA(arg));                     // mov [arg], ax
            B(0x51); B(0x57);                        // push cx; push di
            B(0x1E); B(0x07);                        // push ds; pop es (ES = 0)
            B(0xBF); W(env->msx_tmp_addr);           // mov di, tmp
            B(0x1E);                                 // push ds
            B(0x8E); B(0xDE);                        // mov ds, si (1000h)
            B(0x89); B(0xDE);                        // mov si, bx
            B(0xFC);                                 // cld
            B(0xF3); B(0xA4);                        // rep movsb
            B(0x1F);                                 // pop ds
            B(0x5F); B(0x59);                        // pop di; pop cx
            B(0xBB); W(env->msx_tmp_addr);           // mov bx, tmp
            B(0x31); B(0xF6);                        // xor si, si (segment 0)
            land8(direct);
        }
#endif
#ifdef GGSWAN_MSX
        // (msxswan: the RAM window on the VRAM's bank; the PC tools, no
        // banks: the VRAM's own segment, as the data port's routine)
        B(0xB8); W(env->msx_vbank == 0xFFFF && env->msx_vseg ? env->msx_vseg : SG_VRAM_SEG);
        B(0x8E); B(0xC0);                            // mov es, ax
        msx_win_vram(1);
#else
        B(0xB8); W(SG_VRAM_SEG);                     // mov ax, 1000h
        B(0x8E); B(0xC0);                            // mov es, ax
#endif
        B(0x1E);                                     // push ds
        B(0x8E); B(0xDE);                            // mov ds, si (src_seg)
        B(0x89); B(0xDE);                            // mov si, bx (HL)
        B(0xFC);                                     // cld
        B(0xF3); B(0xA6);                            // repe cmpsb
        uint8_t *same_run = jcc8(0x74);              // je all_same
        B(0x4E);                                     // dec si
        B(0x4F);                                     // dec di
        B(0x41);                                     // inc cx
        B(0x89); B(0xF8);                            // mov ax, di (first_diff_di)
        B(0xD1); B(0xE9);                            // shr cx, 1
        B(0xF3); B(0xA5);                            // rep movsw
        B(0x73); B(0x01); B(0xA4);                   // jnc +1; movsb
#ifdef GGSWAN_MSX
        msx_win_vram(0);
#endif
        B(0x8A); B(0x5C); B(0xFF);                   // mov bl, [si - 1] (last byte)
        B(0x1F);                                     // pop ds (DS = 0)
        B(0x88); B(0x1E); W(VS(read_buffer));        // mov [read_buffer], bl
        B(0x89); B(0xF3);                            // mov bx, si (HL + k)
#ifdef GGSWAN_MSX
        if (msx_stage) { B(0x03); B(0x1E); W(SA(arg)); }   // add bx, [arg] (staged: back to HL + k)
#endif
        B(0x4F);                                     // dec di (last_di)
        B(0x25); W(0x3FFF);                          // and ax, 3FFFh (first_diff_va)
        B(0x81); B(0xE7); W(0x3FFF);                 // and di, 3FFFh (last_va)
        B(0xC1); B(0xE8); B(4);                      // shr ax, 4 (d0)
        B(0xC1); B(0xEF); B(4);                      // shr di, 4 (d1)
        B(0x89); B(0xF9);                            // mov cx, di
        B(0x29); B(0xC1);                            // sub cx, ax
        B(0x41);                                     // inc cx (d1 - d0 + 1)
        B(0x89); B(0xC6);                            // mov si, ax (d0)
        B(0xC1); B(0xEE); B(5);                      // shr si, 5 (p0)
        B(0xC6); B(0x84); W(SG_PAGE_ADDR); B(1);     // mov byte [si + page], 1
        B(0x89); B(0xFE);                            // mov si, di (d1)
        B(0xC1); B(0xEE); B(5);                      // shr si, 5 (p1)
        B(0xC6); B(0x84); W(SG_PAGE_ADDR); B(1);     // mov byte [si + page], 1
        B(0xC6); B(0x06); W(SG_ANY_ADDR); B(1);      // mov byte [any], 1
        B(0x89); B(0xC7);                            // mov di, ax (d0)
        B(0x81); B(0xC7); W(SG_DIRTY_ADDR);          // add di, dirty
        B(0x1E); B(0x07);                            // push ds; pop es (ES = 0)
        B(0xB0); B(1);                               // mov al, 1
        B(0xF3); B(0xAA);                            // rep stosb
        B(0x59);                                     // pop cx
        B(0x58);                                     // pop ax
        B(0xF8); B(0xC3);                            // clc; ret
        land8(same_run);
#ifdef GGSWAN_MSX
        msx_win_vram(0);
#endif
        B(0x8A); B(0x5C); B(0xFF);                   // mov bl, [si - 1] (last byte)
        B(0x1F);                                     // pop ds (DS = 0)
        B(0x88); B(0x1E); W(VS(read_buffer));        // mov [read_buffer], bl
        B(0x89); B(0xF3);                            // mov bx, si (HL + k)
#ifdef GGSWAN_MSX
        if (msx_stage) { B(0x03); B(0x1E); W(SA(arg)); }   // add bx, [arg] (staged: back to HL + k)
#endif
        B(0x59);                                     // pop cx
        B(0x58);                                     // pop ax
        B(0xF8); B(0xC3);                            // clc; ret
    }

    // at[5] sg_fill_run_off: fill DI bytes (1..255) of VRAM with AL.
    // Preserves AX, BX, CX, DX, BP; updates VRAM/dirty/page/any, read_buffer,
    // addr, latch_full = 0, returns CF = 0. On VRAM wrap: CF = 1, state intact.
    at[5] = here();
    {
        B(0x8B); B(0x36); W(VS(addr));               // mov si, [addr]
        B(0x81); B(0xE6); W(0x3FFF);                 // and si, 3FFFh (va)
        B(0x50);                                     // push ax
        B(0x89); B(0xF0);                            // mov ax, si
        B(0x01); B(0xF8);                            // add ax, di (va + k)
        B(0x3D); W(0x4000);                          // cmp ax, 4000h
        uint8_t *ok = jcc8(0x76);                    // jbe ok
        B(0x58);                                     // pop ax
        B(0xF9); B(0xC3);                            // stc; ret
        land8(ok);
        B(0x25); W(0x3FFF);                          // and ax, 3FFFh
        B(0xA3); W(VS(addr));                        // mov [addr], ax
        B(0xC6); B(0x06); W(VS(latch_full)); B(0);   // latch_full = 0
#ifdef GGSWAN_MSX
        // (msxswan: the RAM window on the VRAM's bank; the PC tools, no
        // banks: the VRAM's own segment, as the data port's routine)
        B(0xB8); W(env->msx_vbank == 0xFFFF && env->msx_vseg ? env->msx_vseg : SG_VRAM_SEG);
        B(0x8E); B(0xC0);                            // mov es, ax
        msx_win_vram(1);
#else
        B(0xB8); W(SG_VRAM_SEG);                     // mov ax, 1000h
        B(0x8E); B(0xC0);                            // mov es, ax
#endif
        B(0x58); B(0x50);                            // pop ax; push ax (restore AL)
        B(0xA2); W(VS(read_buffer));                 // mov [read_buffer], al
        B(0x51);                                     // push cx
        B(0x89); B(0xF9);                            // mov cx, di (k)
        B(0x89); B(0xF7);                            // mov di, si (va)
        B(0x81); B(0xC7); W(SG_VRAM_OFF);            // add di, C000h
        B(0xFC);                                     // cld
        B(0xF3); B(0xAE);                            // repe scasb
        uint8_t *same_fill = jcc8(0x74);             // je all_same
        B(0x4F);                                     // dec di
        B(0x41);                                     // inc cx
        B(0x89); B(0xFE);                            // mov si, di (first_diff_di)
        B(0x88); B(0xC4);                            // mov ah, al
        B(0xD1); B(0xE9);                            // shr cx, 1
        B(0xF3); B(0xAB);                            // rep stosw
        B(0x73); B(0x01); B(0xAA);                   // jnc +1; stosb
#ifdef GGSWAN_MSX
        msx_win_vram(0);
#endif
        B(0x4F);                                     // dec di (last_di)
        B(0x81); B(0xE6); W(0x3FFF);                 // and si, 3FFFh (first_diff_va)
        B(0x81); B(0xE7); W(0x3FFF);                 // and di, 3FFFh (last_va)
        B(0xC1); B(0xEE); B(4);                      // shr si, 4 (d0)
        B(0xC1); B(0xEF); B(4);                      // shr di, 4 (d1)
        B(0x89); B(0xF9);                            // mov cx, di
        B(0x29); B(0xF1);                            // sub cx, si
        B(0x41);                                     // inc cx (d1 - d0 + 1)
        B(0x89); B(0xF0);                            // mov ax, si (d0)
        B(0xC1); B(0xE8); B(5);                      // shr ax, 5 (p0)
        B(0x96);                                     // xchg ax, si (SI = p0, AX = d0)
        B(0xC6); B(0x84); W(SG_PAGE_ADDR); B(1);     // mov byte [si + page], 1
        B(0x89); B(0xFE);                            // mov si, di (d1)
        B(0xC1); B(0xEE); B(5);                      // shr si, 5 (p1)
        B(0xC6); B(0x84); W(SG_PAGE_ADDR); B(1);     // mov byte [si + page], 1
        B(0xC6); B(0x06); W(SG_ANY_ADDR); B(1);      // mov byte [any], 1
        B(0x89); B(0xC7);                            // mov di, ax (d0)
        B(0x81); B(0xC7); W(SG_DIRTY_ADDR);          // add di, dirty
        B(0x1E); B(0x07);                            // push ds; pop es (ES = 0)
        B(0xB0); B(1);                               // mov al, 1
        B(0xF3); B(0xAA);                            // rep stosb
        land8(same_fill);
#ifdef GGSWAN_MSX
        msx_win_vram(0);
#endif
        B(0x59);                                     // pop cx
        B(0x58);                                     // pop ax
        B(0xF8); B(0xC3);                            // clc; ret
    }
    return (uint16_t) (o - o_start);
}
#endif

uint16_t drc_ctl_second;   // (the routine's offset of its second-byte part, from its start)
uint16_t drc_emit_ctl_stub(const drc_env_t *e, uint8_t *out, uint16_t out_off) {
    env_cache(e);
    o = o_start = out; o_base = out_off;
    B(0x80); B(0x3E); W(VA(latch_full)); B(0);       // cmp byte [latch_full], 0
    uint8_t *second = jcc8(0x75);                    // jne second
    B(0xA2); W(VA(latch));                           // mov [latch], al
    B(0xA2); W(VA(addr));                            // mov [addr], al (low byte)
    B(0xC6); B(0x06); W(VA(latch_full)); B(1);       // latch_full = 1
    B(0xF8); B(0xC3);                                // clc; ret
    uint8_t *slow = o;
    B(0xF9); B(0xC3);                                // stc; ret
    land8(second);
    drc_ctl_second = (uint16_t) (o - o_start);
    B(0x89); B(0xC6);                                // mov si, ax
    B(0x81); B(0xE6); W(0x00C0);                     // and si, C0h
    B(0x81); B(0xFE); W(0x0080);                     // cmp si, 80h (register)
    uint8_t *regw = jcc8(0x74);                      // je reg
    B(0x50);                                         // push ax
    B(0xC6); B(0x06); W(VA(latch_full)); B(0);       // latch_full = 0
    B(0x88); B(0xC4);                                // mov ah, al
    B(0xC0); B(0xEC); B(0x06);                       // shr ah, 6
    B(0x88); B(0x26); W(VA(code));                   // mov [code], ah
    B(0x88); B(0xC4);                                // mov ah, al
    B(0x80); B(0xE4); B(0x3F);                       // and ah, 3Fh
    B(0x88); B(0x26); W(VA(addr) + 1);               // mov [addr + 1], ah (low byte already latch)
    B(0xA8); B(0xC0);                                // test al, C0h
    uint8_t *done = jcc8(0x75);                      // jnz done (not a read)
    if (e->cls_off) {
        // deferred tile writes (main.c): written first
        B(0x80); B(0x3E); W(SA(defer)); B(0);        // cmp byte [defer], 0
        uint8_t *nd = jcc8(0x74);                    // je
        B(0xC6); B(0x06); W(SA(op)); B(DRC_H_SYNC);  // mov byte [op], SYNC
        call_near(e->helper_off);
        land8(nd);
    }
    B(0x8B); B(0x36); W(VA(addr));                   // mov si, [addr]
    B(0x8A); B(0xA4); W(env->vram_addr);             // mov ah, [si + vram]
    B(0x88); B(0x26); W(VA(read_buffer));            // mov [read_buffer], ah
    B(0x46);                                         // inc si
    B(0x81); B(0xE6); W(0x3FFF);                     // and si, 3FFFh
    B(0x89); B(0x36); W(VA(addr));                   // mov [addr], si
    land8(done);
    B(0x58);                                         // pop ax
    B(0xF8); B(0xC3);                                // clc; ret
    // register write: register 8 (horizontal scroll) with the value of the
    // last split recorded changes nothing else: done here; others: C
    land8(regw);
    B(0x89); B(0xC6);                                // mov si, ax
    B(0x83); B(0xE6); B(0x0F);                       // and si, 0Fh
    B(0x50);                                         // push ax
    B(0x8A); B(0x26); W(VA(latch));                  // mov ah, [latch]
    B(0x83); B(0xFE); B(0x08);                       // cmp si, 8
    uint8_t *r8 = jcc8(0x74);                        // je reg8
    // another register with the value it has: nothing to do but the latch
    // (registers 0, 9, 10 are written again with the same value a few
    // times a frame by Aladdin, the Monaco games: a helper each before)
    B(0x83); B(0xFE); B(0x0B);                       // cmp si, 11
    uint8_t *ns1 = jcc8(0x73);                       // jae notsame
    B(0x3A); B(0xA4); W(VA(reg));                    // cmp ah, [si + reg]
    uint8_t *ns2 = jcc8(0x75);                       // jne differs
    uint8_t *same_r = jcc8(0xEB);                    // jmp same
#ifdef GGSWAN_SG1000
    // (the TMS9918A's builds have their own routine, not this one: as it was)
    land8(ns1); land8(ns2);
    B(0x58);                                         // pop ax
    {
        int16_t back = (int16_t) (slow - (o + 2));
#ifdef GGSWAN_HOST
        if (back < -128) { extern void abort(void); abort(); }
#endif
        B(0xEB); B((uint8_t) back);                  // jmp slow
    }
#else
    land8(ns1);
    uint8_t *notsame = o, *same_r10 = 0;
    B(0x58);                                         // pop ax
    {
        int16_t back = (int16_t) (slow - (o + 2));
#ifdef GGSWAN_HOST
        if (back < -128) { extern void abort(void); abort(); }
#endif
        B(0xEB); B((uint8_t) back);                  // jmp slow
    }
    land8(ns2);
    /*
     * Register 10, the line counter's reload, with another value while the
     * line interrupt is on (register 0, bit 4): stored, and that is all
     * (patch 536). C plans the timing again for it (z80_break, gg.c) - the
     * block's next exit back to C, event_step, the rest of the run with
     * the routines off - but the plan is the line where the counter
     * reaches 0, which this value does not move: it is read when the
     * counter is reloaded there (vdp_lines; the LINE routine reads the
     * register too). With the interrupt off the lines are started many at
     * a time, with the value of that moment for all the reloads among
     * them: C then, as before. Super Monaco GP II writes it five times a
     * frame for its road (lines 39, 79, 119, 160 and 193), OutRun twice.
     * One case is not as it was. Below the picture the counter is
     * reloaded at every line, and the stop in C started the lines up to
     * the write: after a write during the frame's last line, a second one
     * before the frame's end was seen (the block ran past it) came too
     * late for the next frame's first reload. Now it is taken, as it was
     * already with no write on the last line. Neither is the VDP's value,
     * the register at the start of that line (host/r10test.py).
     * (After the jump back to slow, which is as far as a short jump goes:
     * the host build stops there, the WonderSwan's does not check.)
     */
    if (!env->no_fast) {
        B(0x83); B(0xFE); B(0x0A);                   // cmp si, 10
        B(0x75); B((uint8_t) (notsame - (o + 1)));   // jne notsame
        B(0xF6); B(0x06); W(VA(reg)); B(0x10);       // test byte [reg], 10h
        B(0x74); B((uint8_t) (notsame - (o + 1)));   // jz notsame
        B(0x88); B(0x26); W(VA(reg) + 10);           // mov [reg + 10], ah
        same_r10 = jcc8(0xEB);                       // jmp same
    } else {
        B(0xEB); B((uint8_t) (notsame - (o + 1)));   // jmp notsame
    }
#endif
    land8(r8);
    B(0x3A); B(0x26); W(SA(hs_last));                // cmp ah, [hs_last]
    uint8_t *diff = jcc8(0x75);                      // jne differ
    B(0x88); B(0x26); W(VA(reg) + 8);                // mov [reg + 8], ah
    land8(same_r);
#ifndef GGSWAN_SG1000
    land8(same_r10);
#endif
    B(0x88); B(0x26); W(VA(addr));                   // mov [addr], ah
    B(0x88); B(0xC4);                                // mov ah, al
    B(0x80); B(0xE4); B(0x3F);                       // and ah, 3Fh
    B(0x88); B(0x26); W(VA(addr) + 1);               // mov [addr + 1], ah
    B(0xC6); B(0x06); W(VA(code)); B(2);             // code = 2
    B(0xC6); B(0x06); W(VA(latch_full)); B(0);       // latch_full = 0
    B(0x58);                                         // pop ax
    B(0xF8); B(0xC3);                                // clc; ret
    land8(diff);
    if (!env->no_fast) {
        /*
         * A new value: the register write as above, then main.c's
         * hscroll_write here: the split is recorded at the line after the
         * current one (frame position = frame_given - left, left =
         * left_base + [cycles]; as gg_current_line). AH = the value.
         */
        // (C when the frame position is not plain: fl_off is set after a
        // remap, whose [cycles] start below 0 again, and the like)
        B(0x80); B(0x3E); W(SA(fl_off)); B(0);       // cmp byte [fl_off], 0
        uint8_t *c1 = jcc8(0x75);                    // jne C
        // (no room for another split: C, which makes some)
        B(0x80); B(0x3E); W(SA(rec_n)); B(DRC_MAX_SPLITS);   // cmp byte [rec_n], MAX
        uint8_t *c0 = jcc8(0x73);                    // jae C
        B(0x83); B(0x3E); W(VA(frame_given) + 2); B(0);   // cmp word [frame_given + 2], 0
        uint8_t *small = jcc8(0x74);                 // je go
        land8(c1); land8(c0);
        B(0x58);                                     // pop ax
        B(0xF9); B(0xC3);                            // stc; ret (C)
        land8(small);
        B(0x52);                                     // push dx
        B(0xB2); B(16);                              // mov dl, 16
        B(0x28); B(0xE2);                            // sub dl, ah (v = 16 - value)
        B(0x88); B(0x26); W(VA(reg) + 8);            // mov [reg + 8], ah
        B(0x88); B(0x26); W(VA(addr));               // mov [addr], ah
        B(0x88); B(0xC4);                            // mov ah, al
        B(0x80); B(0xE4); B(0x3F);                   // and ah, 3Fh
        B(0x88); B(0x26); W(VA(addr) + 1);           // mov [addr + 1], ah
        B(0xC6); B(0x06); W(VA(code)); B(2);         // code = 2
        B(0xC6); B(0x06); W(VA(latch_full)); B(0);   // latch_full = 0
        // (AX is free now: popped at the end)
        B(0xA0); W(SA(rec_n));                       // mov al, [rec_n]
        B(0x30); B(0xE4);                            // xor ah, ah
        B(0x89); B(0xC6);                            // mov si, ax (n)
        B(0x3A); B(0x94); W(SA(rec_val) - 1);        // cmp dl, [si + rec_val - 1]
        uint8_t *same = jcc8(0x74);                  // je done (the last split's value)
        // frame position (0 if left > frame_given: frame_pos)
        B(0x8B); B(0x3E); W(SA(left_base));          // mov di, [left_base]
        B(0x03); B(0x3E); W(SA(cycles));             // add di, [cycles] (left)
        B(0xA1); W(VA(frame_given));                 // mov ax, [frame_given]
        B(0x85); B(0xFF);                            // test di, di
        B(0x7E); B(0x08);                            // jle +8 (sub)
        B(0x39); B(0xC7);                            // cmp di, ax
        B(0x76); B(0x04);                            // jbe +4 (sub)
        B(0x31); B(0xC0);                            // xor ax, ax
        B(0xEB); B(0x02);                            // jmp +2
        B(0x29); B(0xF8);                            // sub ax, di (pos)
        B(0x52);                                     // push dx
        B(0x31); B(0xD2);                            // xor dx, dx
        B(0xBF); W(GG_CYCLES_PER_LINE);              // mov di, 228
        B(0xF7); B(0xF7);                            // div di (ax = line)
        B(0x5A);                                     // pop dx
        B(0x3D); W(GG_LINES - 1);                    // cmp ax, 261
        B(0x76); B(0x03);                            // jbe +3
        B(0xB8); W(GG_LINES - 1);                    // mov ax, 261
        B(0x40);                                     // inc ax (the next line)
        B(0x3D); W(GG_REC_Y);                        // cmp ax, VIEW_Y
        uint8_t *inview = jcc8(0x77);                // ja inview
        // before the view: the value for its first line
        B(0x88); B(0x16); W(SA(rec_val));            // mov [rec_val], dl
        B(0xC6); B(0x06); W(SA(rec_n)); B(1);        // rec_n = 1
        uint8_t *last1 = jcc8(0xEB);                 // jmp set_last
        land8(inview);
        B(0x2D); W(GG_REC_Y);                        // sub ax, VIEW_Y (y)
#ifdef GGSWAN_SMS
        B(0x3B); B(0x06); W(VA(active));             // cmp ax, [active] (192 or 224)
#else
        B(0x3D); W(GG_REC_H);                        // cmp ax, VIEW_H
#endif
        uint8_t *below = jcc8(0x73);                 // jae below
        B(0x83); B(0xFE); B(1);                      // cmp si, 1
        uint8_t *app1 = jcc8(0x76);                  // jbe append
        B(0x3A); B(0x84); W(SA(rec_line) - 1);       // cmp al, [si + rec_line - 1]
        uint8_t *app2 = jcc8(0x75);                  // jne append
        B(0x88); B(0x94); W(SA(rec_val) - 1);        // mov [si + rec_val - 1], dl (same line)
        uint8_t *last2 = jcc8(0xEB);                 // jmp set_last
        land8(app1); land8(app2);
        B(0x88); B(0x84); W(SA(rec_line));           // mov [si + rec_line], al
        B(0x88); B(0x94); W(SA(rec_val));            // mov [si + rec_val], dl
        B(0xFE); B(0x06); W(SA(rec_n));              // inc byte [rec_n]
        uint8_t *out = jcc8(0xEB);                   // (appended: jmp set_last)
        // below the view: after it (line 169 on, the frame was presented
        // at the start of line 168, main.c) the value for the next frame's
        // first line; before it, nothing
        land8(below);
#ifdef GGSWAN_SMS
        B(0x3B); B(0x06); W(VA(present_p1));         // cmp ax, [present + 1]
#else
        B(0x3D); W(GG_PRESENT_LINE + 1 - GG_REC_Y);  // cmp ax, 169 - VIEW_Y
#endif
        uint8_t *mid = jcc8(0x72);                   // jb done
        B(0x88); B(0x16); W(SA(rec_val));            // mov [rec_val], dl
        B(0xC6); B(0x06); W(SA(rec_n)); B(1);        // rec_n = 1
        land8(out);
        land8(last1); land8(last2);
        B(0x8A); B(0x26); W(VA(latch));              // mov ah, [latch] (value)
        B(0x88); B(0x26); W(SA(hs_last));            // mov [hs_last], ah
        land8(same); land8(mid);
        B(0x5A);                                     // pop dx
        B(0x58);                                     // pop ax
        B(0xF8); B(0xC3);                            // clc; ret
    }
    B(0x58);                                         // pop ax
    B(0xF9); B(0xC3);                                // stc; ret
    return (uint16_t) (o - o_start);
}

/* === Decoder === */

// the Z80 bytes, as z80_read: through a pointer kept for the span it
// covers (z80_read_span), not a far call each. On the WS z80_read was 13-17%
// of the translation time (the device build run in Unicorn, Shinobi's
// blocks), every byte read several times. Reset at each block.
static const uint8_t GGFAR *rd_ptr;
static uint16_t rd_base, rd_len;
// (a far call each was still 13% of the time on the WS, patch 77: inline,
// the refill out of line)
static __attribute__((noinline)) void rd_refill(uint16_t a) {
    rd_ptr = z80_read_span(a, &rd_len);
    rd_base = a;
}
static inline __attribute__((always_inline)) uint8_t rd(uint16_t a) {
    uint16_t k = a - rd_base;
    if (k >= rd_len) {
        rd_refill(a);
        k = 0;
    }
    return rd_ptr[k];
}

static int is_cond_true_flag(uint8_t cc) {
    static const uint8_t m[4] = { FZ, FC, FP, FS };
    return m[cc >> 1];
}

// Fill in the instruction at pc. Returns 0 if the block must end before it.
static uint8_t decode_look;   // flags_need's: decode() must not record anything
#ifdef GGSWAN_MSX
static void decode_1(uint16_t pc, ins_t *I);
/*
 * (patch 595) What a block for SP anywhere may hold (drc.h MSX_ANY_KEY):
 * loads, arithmetic, jumps, POP (stack_read_any), the loads of SP - not
 * what writes through SP or takes a return address from it, nor ports,
 * repeats, EI, HALT: the block ends before those (T_STOP) and the
 * interpreter runs them.
 */
static uint8_t any_holds(const ins_t *I) {
    uint8_t op = I->op;
    if (I->pre == 0xCB)
        return 1;
    if (I->pre == 0xED)
        return (op & 0xC7) == 0x43      // LD (nn),rr / LD rr,(nn)
            || (op & 0xC7) == 0x42      // SBC HL,rr / ADC HL,rr
            || op == 0x44               // NEG
            || op == 0x47 || op == 0x4F || op == 0x57 || op == 0x5F   // LD I,A / R,A / A,I / A,R
            || op == 0x67 || op == 0x6F;                              // RRD, RLD
    if (I->pre == 0xDD || I->pre == 0xFD)
        return (op < 0xC0 && op != 0x76) || I->cb
            || op == 0xE1 || op == 0xE9 || op == 0xF9;   // POP IX, JP (IX), LD SP,IX
    if (op < 0xC0)
        return op != 0x76;
    switch (op & 7) {
    case 1: return op != 0xC9;          // POP, EXX, JP (HL), LD SP,HL (not RET)
    case 2: return 1;                   // JP cc,nn
    case 3: return op == 0xC3 || op == 0xEB || op == 0xF3;   // JP nn, EX DE,HL, DI
    case 6: return 1;                   // ADD A,n ... CP n
    }
    return 0;                           // RET cc, CALL, PUSH, RST
}
static void decode(uint16_t pc, ins_t *I) {
    decode_1(pc, I);
    if (ANY_SP && !any_holds(I)) {
        I->term = T_STOP;
        I->step = 0;
    }
}
static void decode_1(uint16_t pc, ins_t *I) {
#else
static void decode(uint16_t pc, ins_t *I) {
#endif
    uint8_t op = rd(pc);
    I->pc = pc; I->pre = 0; I->cb = 0; I->d = 0; I->nn = 0;
    I->fread = 0; I->fwrite = 0; I->term = T_NONE; I->step = 0; I->count = 1;
    I->len = 1; I->op = op;

    if (op == 0xCB) {
        I->pre = 0xCB; I->op = op = rd(pc + 1); I->len = 2;
        uint8_t r = op & 7;
        if (op < 0x40) {
            // (SLL, undocumented: the interpreter's; RLC..SRL (HL): RAM
            // directly, otherwise interpreted, as SET/RES (HL))
            if ((op & 0xF8) == 0x30) { I->step = 1; return; }
            I->fwrite = FALL;
            if ((op & 0xF0) == 0x10) I->fread = FC;   // RL, RR
        } else if (op < 0x80) {
            I->fwrite = FZ | FH | FP | FN | FS;
        } else if (r == 6) {
            // SET/RES (HL): RAM directly, otherwise interpreted
        }
        return;
    }

    if (op == 0xED) {
        I->pre = 0xED; I->op = op = rd(pc + 1); I->len = 2;
        switch (op) {
        case 0x44: I->fwrite = FALL; return;                        // NEG
        case 0x47: return;                                          // LD I,A
        case 0x57: I->fwrite = FALL & ~FC; I->fread = FC; return;   // LD A,I
        case 0x5F:                                                  // LD A,R
            if (env->no_fast) { I->step = 1; return; }
            I->fwrite = FALL & ~FC; I->fread = FC; return;
        case 0x67: case 0x6F:                                       // RRD, RLD
            if (env->no_fast) { I->step = 1; return; }
            I->fwrite = FALL & ~FC; I->fread = FC; return;
        case 0x43: case 0x53: case 0x73:                            // LD (nn),rr
            I->nn = rd(pc + 2) | (rd(pc + 3) << 8); I->len = 4;
#if !defined(GGSWAN_MSX) && !defined(GGSWAN_COLECO) && !defined(GGSWAN_SG1000)
            // (ggswan, smsswan: BC or DE to the mapper's registers - both
            // banks at once, LD (FFFEh),BC: Batman & Robin, some three a
            // frame - as LD (nn),HL: two bytes written and the block
            // ended. With the interpreter, patches up to 528, the block
            // went on with what it had read before the banks changed.)
            if (!FLAT && op != 0x73 && !env->no_fast && !env->codemasters && I->nn >= 0xFFFBu) {
                I->term = T_END_AFTER;
                return;
            }
#endif
            if (!FLAT && !((uint16_t) (I->nn - ENV_RAM_BASE) < ENV_RAM_WIN
                           && (I->nn & ENV_RAM_MASK) < ENV_RAM_MASK))
                I->step = 1;
            return;
        case 0x4B: case 0x5B: case 0x7B:                            // LD rr,(nn)
            I->nn = rd(pc + 2) | (rd(pc + 3) << 8); I->len = 4;
            if (op == 0x7B) I->term = T_END_AFTER;                  // (SP: sp_loaded_exit)
            return;
        case 0x45: case 0x4D: case 0x55: case 0x5D:
        case 0x65: case 0x6D: case 0x75: case 0x7D:                 // RETN, RETI
            I->term = T_END; return;
        }
        if ((op & 0xC7) == 0x42) {                                  // SBC/ADC HL,rr
            I->fwrite = FALL; I->fread = FC; return;
        }
#ifdef GGSWAN_SG1000
        if ((op == 0xA2 || op == 0xAA || op == 0xA3 || op == 0xAB) && env->sg_out_off && !FLAT) {
            // sgswan: a run of INI, IND, OUTI or OUTD, with the
            // TMS9918A's data port (sg_block_io)
            uint8_t k = 1;
            while (k < 64 && rd(pc + k * 2) == 0xED && rd(pc + k * 2 + 1) == op) k++;
            I->len = k * 2; I->count = k; I->fwrite = FALL;
            return;
        }
        if ((op == 0xB2 || op == 0xB3) && env->sg_out_off && !FLAT) {
            // INIR, OTIR: up to 64 bytes a turn
            I->term = T_END; I->fwrite = FALL;
            return;
        }
#endif
        if (op == 0xA3 && env->outi_off && !env->no_fast) {
            /*
             * OUTI / JR NZ back to it (or JP NZ): OTIR written as a loop,
             * in Sega's older games (Shinobi, Columns, Batman Returns, Alex
             * Kidd). As two instructions each turn was a block and a call
             * of the OUTI routine for one byte, about 126 cycles: Shinobi
             * sends 53 bytes a frame this way. Translated as OTIR (op B3h,
             * the routine with up to 32 bytes at a time) with the loop's
             * length and cycles: nn = those of a turn, d = how many less
             * the last one takes (the jump not taken).
             */
            uint8_t j = rd(pc + 2);
            if (j == 0x20 && rd(pc + 3) == 0xFC) {
                I->op = 0xB3; I->len = 4; I->nn = 16 + 12; I->d = 5;
                I->term = T_END; I->fwrite = FALL; return;
            }
            if (j == 0xC2 && (uint16_t) (rd(pc + 3) | (rd(pc + 4) << 8)) == pc) {
                I->op = 0xB3; I->len = 5; I->nn = 16 + 10; I->d = 0;
                I->term = T_END; I->fwrite = FALL; return;
            }
            /*
             * OUTI / PUSH BC / POP BC / OUTI / PUSH BC / POP BC / JP NZ
             * back to the first: two bytes a turn with a wait after each.
             * Ayrton Senna's Super Monaco GP II shows Senna's helmet as
             * two pictures in turn, a frame each: it writes the whole name
             * table, 720 bytes, every frame through this loop - each OUTI
             * a call of the routine for one byte and a name table byte
             * alone, 250 cycles: 195,000 cycles a frame, 12 frames a
             * second. As OTIR too (len 11): an even number of bytes a
             * turn, up to 64, 42 cycles each (16 + 11 + 10, and half the
             * jump's 10), and the last PUSH BC's word left under the
             * stack.
             */
            if (j == 0xC5 && rd(pc + 3) == 0xC1 && rd(pc + 4) == 0xED && rd(pc + 5) == 0xA3
                && rd(pc + 6) == 0xC5 && rd(pc + 7) == 0xC1 && rd(pc + 8) == 0xC2
                && (uint16_t) (rd(pc + 9) | (rd(pc + 10) << 8)) == pc) {
                I->op = 0xB3; I->len = 11; I->nn = 42; I->d = 0;
                I->term = T_END; I->fwrite = FALL; return;
            }
        }
        if (op == 0xA0 || op == 0xA8 || op == 0xA3 || op == 0xAB) {
            // LDI LDD OUTI OUTD: games unroll long runs of them (VRAM
            // uploads); a run is one interpreted step of n instructions
            uint8_t k = 1;
            while (k < 64 && rd(pc + k * 2) == 0xED && rd(pc + k * 2 + 1) == op) k++;
            I->len = k * 2; I->count = k;
            if ((op == 0xA3 || op == 0xAB) && env->vdp_addr)
                I->fwrite = FALL;   // native loop (VRAM uploads), see emit
            else if ((op == 0xA0 || op == 0xA8) && env->ldi_off)
                I->fwrite = FH | FP | FN;   // native loop (to work RAM)
            else
                I->step = 1;
            return;
        }
        if ((op & 0xC7) == 0x41 && op != 0x71) {                            // OUT (C),r
            // (msxswan: C = A8h, the PPI's slots, ends the block at run
            // time, see emit; any other port goes on)
            return;
        }
        if ((op == 0xA1 || op == 0xA9) && !FLAT && !env->no_fast) {
            // CPI, CPD: native single-byte compare
            I->fread = FC; I->fwrite = FS | FZ | FH | FP | FN; return;
        }
        if ((op == 0xB1 || op == 0xB9) && !FLAT && !env->no_fast) {
            // CPIR, CPDR: native block compare (up to 64 bytes per turn, DF = 0 always)
            I->term = T_END; I->fread = FC; I->fwrite = FS | FZ | FH | FP | FN; return;
        }
        if ((op == 0xB0 || op == 0xB8) && env->ldi_off) {
            // LDIR, LDDR to work RAM: native, 64 bytes per turn
            I->term = T_END; I->fwrite = FH | FP | FN; return;
        }
        if (op == 0xB3 && env->outi_off && !env->no_fast) {
            // OTIR: the OUTI routine, 64 bytes per turn
            I->nn = 21; I->d = 5;
            I->term = T_END; I->fwrite = FALL; return;
        }
        if (op >= 0xB0 && op <= 0xBB && !(op & 4)) {
            // LDIR, CPIR, INIR, OTIR...: the interpreter runs them between
            // blocks, so that long ones still let interrupts happen
            I->term = T_STOP; return;
        }
#if defined(GGSWAN_ZX) && !defined(GGSWAN_HOST)
        if ((op & 0xC7) == 0x40 && op != 0x70 && FLAT && !env->no_fast
            && !(op == 0x78 && rd(pc + 2) == 0x3C && rd(pc + 3) == 0x28)) {
            // zxswan: IN r,(C) by the IN helper, BC the port (see emit);
            // IN A,(C) / INC A / JR Z, a wait for the picture on the
            // floating bus, stays a step (drc_rt.c: its turns at once)
            I->fwrite = FALL & ~FC; I->fread = FC;
            return;
        }
#endif
        // everything else: block instructions, I/O, LD A,I... interpreted
        I->step = 1;
        if (op == 0x63 || op == 0x6B) { I->len = 4; }   // LD (nn),HL / LD HL,(nn) (ED form)
        else if ((op & 0xC7) == 0x43) { I->len = 4; }
        return;
    }

    if (op == 0xDD || op == 0xFD) {
        uint8_t op2 = rd(pc + 1);
        I->pre = op; I->op = op2; I->len = 2;
        if (op2 == 0xCB) {
            I->cb = 1; I->d = (int8_t) rd(pc + 2); I->op = op2 = rd(pc + 3); I->len = 4;
            if (op2 >= 0x40 && op2 < 0x80 && (op2 & 7) == 6) {
                I->fwrite = FZ | FH | FP | FN | FS;   // BIT b,(IX+d)
                return;
            }
            if (op2 >= 0x80 && (op2 & 7) == 6) return;   // SET/RES b,(IX+d)
            if (op2 < 0x40 && (op2 & 7) == 6 && (op2 & 0xF8) != 0x30) {
                I->fwrite = FALL;                        // RLC..SRL (IX+d)
                if ((op2 & 0xF0) == 0x10) I->fread = FC; // RL, RR
                return;
            }
            I->step = 1;                                 // SLL, the register copies
            return;
        }
        switch (op2) {
        case 0x21: case 0x22: case 0x2A:                              // LD IX,nn / (nn)
            I->nn = rd(pc + 2) | (rd(pc + 3) << 8); I->len = 4;
            if (!FLAT && op2 == 0x22 && !((uint16_t) (I->nn - ENV_RAM_BASE) < ENV_RAM_WIN
                                          && (I->nn & ENV_RAM_MASK) < ENV_RAM_MASK))
                I->step = 1;
            return;
        case 0x23: case 0x2B: case 0xE1: case 0xE5: case 0xF9: case 0xE3:
            if (op2 == 0xF9) I->term = T_END_AFTER;                   // LD SP,IX (sp_loaded_exit)
            return;
        case 0xE9: I->term = T_END; return;                           // JP (IX)
        case 0x09: case 0x19: case 0x29: case 0x39:                   // ADD IX,rr
            I->fwrite = FH | FN | FC; I->fread = FS | FZ | FP; return;
        case 0x36:                                                    // LD (IX+d),n
            I->d = (int8_t) rd(pc + 2); I->nn = rd(pc + 3); I->len = 4; return;
        case 0x34: case 0x35:                                         // INC/DEC (IX+d)
            I->d = (int8_t) rd(pc + 2); I->len = 3;
            I->fwrite = FS | FZ | FH | FP | FN; I->fread = FC; return;   // (as INC/DEC (HL))
        }
        if ((op2 >= 0x46 && op2 <= 0x7E && (op2 & 7) == 6 && op2 != 0x76)    // LD r,(IX+d)
            || (op2 >= 0x70 && op2 <= 0x77 && op2 != 0x76)) {              // LD (IX+d),r
            I->d = (int8_t) rd(pc + 2); I->len = 3; return;
        }
        if (op2 >= 0x86 && op2 <= 0xBE && (op2 & 7) == 6) {             // ALU A,(IX+d)
            I->d = (int8_t) rd(pc + 2); I->len = 3; I->fwrite = FALL;
            if (op2 == 0x8E || op2 == 0x9E) I->fread = FC;
            return;
        }
        // the undocumented halves IXH/IXL (IYH/IYL): H and L of a plain
        // opcode read as them. Aladdin's palette fades loop on LD IXL,A and
        // OR IXL: each ended its block, then the interpreter between blocks
        // (~20 dispatches a frame). LD r,IXh / LD IXh,r / ALU A,IXh native
        // (drc_emit), INC, DEC and LD n too (patch 546); LD IXh,IXl and
        // the rest stepped in the block.
        {
            uint8_t x2 = op2 >> 6, y2 = (op2 >> 3) & 7, z2 = op2 & 7;
            uint8_t hy = y2 == 4 || y2 == 5, hz = z2 == 4 || z2 == 5;
            if (x2 == 1 && op2 != 0x76 && (hy || hz) && y2 != 6 && z2 != 6) {
                if (hy && hz) I->step = 1;                         // LD IXh,IXl
                return;                                            // LD r,IXh / LD IXh,r
            }
            if (x2 == 2 && hz) {                                   // ALU A,IXh
                I->fwrite = FALL;
                if (y2 == 1 || y2 == 3) I->fread = FC;
                return;
            }
            if (x2 == 0 && hy && (z2 == 4 || z2 == 5 || z2 == 6)) {   // INC/DEC/LD IXh(,n)
                // in the block too since patch 546 (Chuckie Egg counts
                // the columns and rows of everything it draws in IXL and
                // IXH: DEC IXL / JR NZ, each turn an interpreted step)
                if (z2 == 6) { I->nn = rd(pc + 2); I->len = 3; }
                else I->fwrite = FS | FZ | FH | FP | FN;                // (as INC r, DEC r)
                return;
            }
        }
        // other DD/FD forms, or a prefix on a plain opcode: left to the
        // interpreter, between blocks
        I->term = T_STOP;
        return;
    }

    // unprefixed
    uint8_t x = op >> 6, y = (op >> 3) & 7, z = op & 7;
    switch (x) {
    case 1:
        if (op == 0x76) I->term = T_STOP;   // HALT
        return;   // LD r,r'
    case 2:
        I->fwrite = FALL;
        if (y == 1 || y == 3) I->fread = FC;
        return;
    case 0:
        switch (z) {
        case 0:
            if (y == 0) return;                                   // NOP
            if (y == 1) { I->fread = FALL; I->fwrite = FALL; return; }   // EX AF,AF'
            I->nn = rd(pc + 1); I->len = 2; I->term = T_END;      // DJNZ, JR
            if (y >= 4) I->fread = is_cond_true_flag(y - 4);
            return;
        case 1:
            if (y & 1) { I->fwrite = FH | FN | FC; I->fread = FS | FZ | FP; return; }   // ADD HL,rr
            I->nn = rd(pc + 1) | (rd(pc + 2) << 8); I->len = 3;                      // LD rr,nn
            if (y == 6 && !SP_IN_RAM(I->nn)) I->term = T_END_AFTER;                  // (SP: sp_loaded_exit)
            return;
        case 2:
            if (y >= 4) { I->nn = rd(pc + 1) | (rd(pc + 2) << 8); I->len = 3;
                          if (y == 4 || y == 6) {
#ifdef GGSWAN_MSX
                              // MegaROM mapper writes live in 4000h-BFFFh
                              if (I->nn >= 0x4000 && I->nn < 0xC000) I->term = T_END_AFTER;
#else
                              // LD (nn),HL / LD (nn),A: a mapper write ends the block
                              if (!env->codemasters && !c_rom_wr_ignore && I->nn >= 0xFFFC - (y == 4)) I->term = T_END_AFTER;
#endif
#ifdef GGSWAN_SMS
                              // (the Codemasters mapper's: 0000h, 4000h, 8000h)
                              if (env->codemasters) {
                                  uint16_t hi = (uint16_t) (I->nn + 1u);
                                  if ((!(I->nn & 0x3FFF) && I->nn < 0xC000)
                                      || (y == 4 && !(hi & 0x3FFF) && hi < 0xC000))
                                      I->term = T_END_AFTER;
                              }
#endif
                          } }
            return;
        case 3: return;                                       // INC/DEC rr
        case 4: case 5:                                       // INC/DEC r
            I->fwrite = FS | FZ | FH | FP | FN;
            if (y == 6) I->fread = FC;   // (HL): kept through AH
            return;
        case 6: I->nn = rd(pc + 1); I->len = 2; return;       // LD r,n
        case 7:
            switch (y) {
            case 0: case 1: case 2: case 3:                   // RLCA RRCA RLA RRA
                // (S, Z, P go through unchanged: live after = live before;
                // emit reads them from AH only when they are live)
                I->fwrite = FH | FN | FC; I->fread = y >= 2 ? FC : 0; return;
            case 4: I->fwrite = FALL; I->fread = FC | FN | FH; return;   // DAA
            case 5: I->fwrite = FH | FN; I->fread = FS | FZ | FP | FC; return;   // CPL
            case 6: I->fwrite = FH | FN | FC; I->fread = FS | FZ | FP; return;   // SCF
            case 7: I->fwrite = FH | FN | FC; I->fread = FS | FZ | FP | FC; return; // CCF
            }
        }
        return;
    case 3:
        switch (z) {
        case 0: I->term = T_END; I->fread = is_cond_true_flag(y); return;   // RET cc
        case 1:
            if (y == 1 || y == 5) { I->term = T_END; return; }   // RET, JP (HL)
            if (y == 3) return;                                  // EXX
            if (y == 7) { I->term = T_END_AFTER; return; }       // LD SP,HL (sp_loaded_exit)
            if (y == 2 || y == 0 || y == 4) return;              // POP
            I->fwrite = FALL;                                    // POP AF
            return;
        case 2: case 4:
            I->nn = rd(pc + 1) | (rd(pc + 2) << 8); I->len = 3; I->term = T_END;
            I->fread = is_cond_true_flag(y);
            return;
        case 3:
            switch (y) {
            case 0: I->nn = rd(pc + 1) | (rd(pc + 2) << 8); I->len = 3; I->term = T_END; return;
            case 2: case 3: I->nn = rd(pc + 1); I->len = 2;           // OUT (n),A / IN A,(n)
#ifdef GGSWAN_MSX
                if (y == 2 && I->nn == 0xA8) I->term = T_END_AFTER;   // PPI primary slot select
#endif
#ifndef GGSWAN_SG1000
                // (a read of the VDP status: does the game test the
                // sprite collision flag after it? gg.c)
                if (y == 3 && (I->nn & 0xC1) == 0x81 && !decode_look)
                    gg_status_read_at(pc + 2);
#endif
                return;
            case 4: case 5: return;                                   // EX (SP),HL / EX DE,HL
            case 6: return;                                           // DI
            case 7: I->fread = FALL; return;   // EI (flags all live: the block may exit there)
            }
            return;
        case 5:
            if (y == 1) { I->nn = rd(pc + 1) | (rd(pc + 2) << 8); I->len = 3; I->term = T_END; return; }
            if (y == 6) { I->fread = FALL; return; }   // PUSH AF
            return;                                     // PUSH rr
        case 6:
            I->nn = rd(pc + 1); I->len = 2; I->fwrite = FALL;
            if (y == 1 || y == 3) I->fread = FC;
            return;
        case 7: I->term = T_END; return;   // RST
        }
    }
}

#ifdef GGSWAN_SG_STAT_LAZY
// (patch 518) Is this an IN A,(n) of the TMS9918A's status?
static uint8_t sg_stat_is_read(const ins_t *I) {
    return !I->pre && I->op == 0xDB && (I->nn & (ENV_VDP_PMASK | 1)) == (ENV_VDP_PVAL | 1);
}
// One being translated while the sprites' bits of the status are not
// worked out (gg.c, gg.coll_used): is what it reads looked at? Followed by
// a RET it reads for its caller, whoever that is each time: the code asks
// as it runs, by where it returns to (I->dyn 1; emit_stat_ask). Otherwise
// the code after it says, now - or says that it hands the status on to
// its caller, and then too the code asks as it runs (I->dyn 3).
static void sg_stat_decoded(ins_t *I) {
    if (gg.coll_used || !sg_stat_is_read(I))
        return;
    if (rd((uint16_t) (I->pc + 2)) == 0xC9) {
        I->dyn = 1;
    } else {
        uint8_t r = sg_status_unused_at((uint16_t) (I->pc + 2));
        if (!r)
            sg_status_wanted();
        else if (r == 2)
            I->dyn = 3;
    }
}
#endif

/* === Code generation === */

static const uint8_t alu_x86[8] = { 0x00, 0x10, 0x28, 0x18, 0x20, 0x30, 0x08, 0x38 };
static const uint8_t alu_kind[8] = { K_ADD, K_ADD, K_SUB, K_SUB, K_AND, K_OR, K_OR, K_SUB };

static void alu_done(uint8_t y) { fkind = alu_kind[y]; cf_valid = 1; }

// Conditional jump to a label when Z80 condition cc is true
static uint8_t *jcond(uint8_t cc) {
    uint8_t f = cc >> 1, want = cc & 1;   // want: flag set
    if (fkind == K_AH) {
        static const uint8_t m[4] = { FZ, FC, FP, FS };
        B(0xF6); B(0xC4); B(m[f]);            // test ah, mask
        return jcc8(want ? 0x75 : 0x74);      // jnz / jz
    }
    uint8_t opc;
    switch (f) {
    case 0: opc = 0x74; break;   // jz
    case 1: opc = 0x72; break;   // jc
    case 2: opc = (fkind == K_AND || fkind == K_OR) ? 0x7A : 0x70; break;   // jp / jo
    default: opc = 0x78; break;  // js
    }
    return jcc8(want ? opc : opc ^ 1);
}

static void inc_dec_flags(uint8_t dec, uint8_t live_c) {
    if (fkind == K_AH) {
        if (live_c) { B(0x9E); cf_valid = 1; }   // sahf
        else cf_valid = 0;
    } else if (fkind == K_INC || fkind == K_DEC) {
        // cf_valid unchanged
    } else {
        cf_valid = 1;
    }
    (void) dec;
}


/*
 * Wait loops: a block that only reads memory into registers and tests it,
 * then jumps back to its start (waiting for an interrupt to change a
 * variable, or JR $). Every turn does the same as the one before until
 * an interrupt, and interrupts only arrive between runs: the loop can end
 * the run at once, as if it had spun until then.
 */

static int idle_body(const ins_t *I) {
    uint8_t op = I->op;
    if (I->step) return 0;   // (interpreted: not known to be harmless)
    if (I->pre == 0xCB) return op >= 0x40 && op < 0x80;          // BIT b,r / (HL)
    if (I->pre == 0xDD || I->pre == 0xFD) {
        // BIT b,(IX+d) (Sonic waits for its frame interrupt with
        // BIT 0,(IY+0) / JR Z: a quarter of its time on the title screen,
        // 7% in the game); LD r,(IX+d), r not H or L
        if (I->cb) return (op & 0xC0) == 0x40;
        return op == 0x7E || op == 0x46 || op == 0x4E || op == 0x56 || op == 0x5E;
    }
    if (I->pre) return 0;
    return op == 0x00                                            // NOP
        || op == 0xFB                                            // EI (Spinball: EI / LD A,(nn) / CP B / JR NZ)
        // LD BC/DE/HL,nn, LD B/C/D/E/H/L,n: the same value every turn
        // (Battle Out Run's wait for its frame: LD HL,nn / LD A,(HL) /
        // OR A / JP Z, an eighth of its time)
        || op == 0x01 || op == 0x11 || op == 0x21
        || op == 0x06 || op == 0x0E || op == 0x16 || op == 0x1E || op == 0x26 || op == 0x2E
        || op == 0x3A || op == 0x7E || op == 0x0A || op == 0x1A  // LD A,(nn) (HL) (BC) (DE)
        || op == 0x46 || op == 0x4E || op == 0x56 || op == 0x5E  // LD B/C/D/E,(HL)
        || (op >= 0xA0 && op <= 0xA7) || op == 0xE6              // AND (x & m twice = once)
        || (op >= 0xB0 && op <= 0xBF) || op == 0xF6 || op == 0xFE;   // OR, CP
}

static int idle_rest(int n);
static int idle_exact(int n);
static int is_idle(int n, uint16_t pc, uint8_t ram) {
    const ins_t *L = &ins[n - 1];
    uint16_t target;
    if (L->pre) return 0;
    if (L->op == 0x20 || L->op == 0x28 || L->op == 0x30 || L->op == 0x38 || (L->op & 0xC7) == 0xC2) {
        // the loop's way out, the way back after it: LD A,(nn) / OR A /
        // JR Z,out / JR back (Batman Returns, a quarter of its time): the
        // block ends at the JR Z, its "not taken" exit is the wait
        uint16_t next = L->pc + ((L->op & 0xC7) == 0xC2 ? 3 : 2);
        if (!ram && (next >> 14) == (pc >> 14) && ROM_CODE_ADDR(next)
                && ((rd(next) == 0x18 && (uint16_t) (next + 2 + (int8_t) rd(next + 1)) == pc)
                    || (rd(next) == 0xC3 && (rd(next + 1) | (rd(next + 2) << 8)) == pc))
                && idle_rest(n - 1)) {
            idle_target = next;
            return 3;
        }
    }
    if (L->op == 0x18 || (L->op >= 0x20 && L->op <= 0x38 && !(L->op & 7)))
        target = (uint16_t) (L->pc + 2 + (int8_t) L->nn);       // JR, JR cc
    else if (L->op == 0xC3 || (L->op & 0xC7) == 0xC2)
        target = L->nn;                                          // JP, JP cc
    else
        return 0;
    if (target != pc) {
        // a loop through EI / JP pc (or JR back) in the same ROM slot, the
        // body here starting with DI, Super Tennis' (Agassi) wait for its
        // frame interrupt: DI / LD A,(nn) / CP n / JR NZ,x ... x: EI / JP
        // (three quarters of its time)
        if (ram || (target >> 14) != (pc >> 14) || !ROM_CODE_ADDR(target)
                || ins[0].pre || ins[0].op != 0xF3 || rd(target) != 0xFB)
            return 0;
        uint8_t j = rd(target + 1);
        if (!((j == 0xC3 && (rd(target + 2) | (rd(target + 3) << 8)) == pc)
              || (j == 0x18 && (uint16_t) (target + 3 + (int8_t) rd(target + 2)) == pc)))
            return 0;
        for (int i = 1; i < n - 1; i++)
            if (!idle_body(&ins[i])) return 0;
        idle_target = target;
        return 2;
    }
    if (idle_rest(n - 1))
        return 1;
    // (patch 590) LD HL,nn / SRL (HL) / JR NC,back (or JP NC): a wait for
    // a byte an interrupt's routine sets. While the byte is 0 a turn
    // leaves it 0 and the carry clear, as the turn before did: the jump is
    // taken with Z then (a byte of 1 gives 0 as well, but with the carry:
    // out of the loop). Taken without Z there are bits still on their way
    // out, an ordinary turn (branch_to). Bruce Lee RX waits for its frame
    // so, C7ABh: a quarter of all the cycles, by the simulator.
    if (!env->no_fast && n == 3 && !ins[0].pre && ins[0].op == 0x21
            && ins[1].pre == 0xCB && ins[1].op == 0x3E && (L->op == 0x30 || L->op == 0xD2)
            && !(ins[0].step | ins[1].step | L->step | ins[0].dyn | ins[1].dyn | L->dyn
                 | ins[0].tmpl | ins[1].tmpl | L->tmpl | ins[0].trace | ins[1].trace | L->trace))
        return 5;
    return !env->no_fast && idle_exact(n - 1) ? 4 : 0;
}

// Wait loop that reloads A from memory on every turn and then transforms only
// A and flags without writing memory or modifying any other register (e.g.
// Micro Machines 808E: LD A,(D6D3) / DEC A / JR NZ,808E). Every taken turn
// produces the exact same A and flags as the first, so exact_idle_exit() can
// skip all remaining turns in the current budget with exact cycle remainder.
static int idle_exact(int n) {
    uint8_t a_reloaded = 0;
    for (int i = 0; i < n; i++) {
        const ins_t *I = &ins[i];
        uint8_t op = I->op;
        if (I->step || I->dyn || I->trace)
            return 0;
        if (!I->pre && (op == 0x3A || op == 0x7E || op == 0x0A || op == 0x1A)) {
            a_reloaded = 1;
            continue;
        }
        if ((I->pre == 0xDD || I->pre == 0xFD) && !I->cb && op == 0x7E) {
            a_reloaded = 1;
            continue;
        }
#ifdef GGSWAN_SG1000
        // IN A,(status) of the TMS9918A: its frame flag (and the sprites'
        // ones) are set at the frame's line only, between two runs; a
        // second read gives what the first left (it clears them). The
        // built-in ColecoVision BIOS's logo waits so, IN A,(BFh) / RLA /
        // JR NC, three seconds; Donkey Kong too
        if (!I->pre && op == 0xDB && (I->nn & (ENV_VDP_PMASK | 1)) == (ENV_VDP_PVAL | 1)) {
            a_reloaded = 1;
            continue;
        }
#endif
        if (!a_reloaded) {
            // Before A is reloaded: only NOP, EI, or loads into B/C/D/E
            if (!I->pre && (op == 0x00 || op == 0xFB
                            || op == 0x46 || op == 0x4E || op == 0x56 || op == 0x5E))
                continue;
            if ((I->pre == 0xDD || I->pre == 0xFD) && !I->cb
                && (op == 0x46 || op == 0x4E || op == 0x56 || op == 0x5E))
                continue;
            return 0;
        }
        if (idle_body(I))
            continue;
        if (!I->pre && (op == 0x07 || op == 0x0F || op == 0x17 || op == 0x1F))
            continue;   // RLCA, RRCA, RLA, RRA (A from A: reloaded each turn; S Z P kept)
        if (!I->pre && (op == 0x3C || op == 0x3D || op == 0x2F          // INC A, DEC A, CPL
                        || op == 0xC6 || op == 0xD6 || op == 0xEE       // ADD/SUB/XOR n
                        || (op >= 0x80 && op <= 0x87)                   // ADD A,r/(HL)
                        || (op >= 0x90 && op <= 0x97)                   // SUB r/(HL)
                        || (op >= 0xA8 && op <= 0xAF)))                 // XOR r/(HL)
            continue;
        return 0;
    }
    return a_reloaded;
}

// the first n instructions only read and test
static int idle_rest(int n) {
    uint16_t pc = ins[0].pc;
    (void) pc;
    for (int i = 0; i < n; i++) {
        const ins_t *I = &ins[i];
        // a conditional branch out of the loop (its end): Batman Returns'
        // LD A,(nn) / OR A / JR Z,out / JR back (a third of its time)
        if (!I->pre && (I->op == 0x20 || I->op == 0x28 || I->op == 0x30 || I->op == 0x38
                        || (I->op & 0xC7) == 0xC2))
            continue;
        if (!idle_body(I)) {
#ifdef GGSWAN_HOST
            extern char *getenv(const char *);
            extern int printf(const char *, ...);
            if (getenv("GGSWAN_IDLELOG")) printf("NOIDLE %04X n %d at %d: %02X %02X\n", pc, n, i, I->pre, I->op);
#endif
            return 0;
        }
    }
#ifdef GGSWAN_HOST
    {
        extern char *getenv(const char *);
        extern int printf(const char *, ...);
        if (getenv("GGSWAN_IDLELOG")) printf("IDLE %04X n %d\n", pc, n + 1);
    }
#endif
    return 1;
}

// wait loop: end the run (cycles left: none)
static void idle_exit(uint16_t target, uint16_t extra) {
    materialize_need(exit_need(target));
    sub_cycles(cyc + extra);
    if (idle_block == 2) {
        // DI ... EI / JP: an interrupt already waiting is taken right after
        // the EI's next instruction, not at the next event (ChatGPT's
        // review of 89-98)
        B(0x7E); B(0x0D);                     // jle +13
        B(0x80); B(0x3E); W(ZA(irq)); B(0);   // cmp byte [irq], 0
        B(0x75); B(0x06);                     // jne +6
    } else {
        B(0x7E); B(0x06);                     // jle +6
    }
    B(0xC7); B(0x06); W(SA(cycles)); W(0);    // mov word [cycles], 0
    exit_x(target, 0);
}

// Exact-cycle wait loop exit: after the first taken turn, skips all remaining
// turns in the current cycle budget while leaving [cycles] identical to running
// the loop turn by turn: new_cycles = ((cycles - 1) % step) + 1 - step.
// (patch 590: idle_turn_more, the cycles of a turn that its instructions
// count by themselves, not in cyc - a shift of (HL), 15: the turn is that
// much longer than what is taken off here. 0 but for is_idle's 5)
static uint8_t idle_turn_more;
static void exact_idle_exit(uint16_t target, uint16_t extra) {
    uint16_t step = (uint16_t) (cyc + extra);
    materialize_need(exit_need(target));
    sub_cycles(step);
    step = (uint16_t) (step + idle_turn_more);
    uint8_t *done = jcc8(0x7E);                      // jle done (already <= 0)
    B(0x50); B(0x52);                                // push ax; push dx
    B(0xA1); W(SA(cycles));                          // mov ax, [cycles] (> 0)
    B(0x48);                                         // dec ax (>= 0)
    B(0x31); B(0xD2);                                // xor dx, dx
    B(0xBE); W(step);                                // mov si, step
    B(0xF7); B(0xF6);                                // div si (dx = (cycles - 1) % step)
    B(0x42);                                         // inc dx
    if (step < 128) { B(0x83); B(0xEA); B((uint8_t) step); }
    else { B(0x81); B(0xEA); W(step); }              // sub dx, step
    B(0x89); B(0x16); W(SA(cycles));                 // mov [cycles], dx
    B(0x5A); B(0x58);                                // pop dx; pop ax
    land8(done);
    exit_x(target, 0);
}

/*
 * A wait loop that also turns a counter: Super Tennis' (Agassi) main loop,
 * some 136 turns a frame, a fifth of its time:
 *   back: DI / LD A,(flag) / CP n / JR NZ,ei        (block 1, idle 2)
 *   pc:   LD A,(cnt) / INC A / AND 3 / LD (cnt),A / RL A / ADD A,lo /
 *         LD L,A / LD H,hi / LD E,(HL) / INC HL / LD D,(HL) / PUSH DE /
 *         POP IY / LD A,(IY+d1) / CP (IY+d2) / JR Z,ei   (block 2)
 *   ei:   EI / JP back
 * Each turn looks at one of 4 objects (pointers in ROM); while none of them
 * changed (IY+d1 == IY+d2 for all 4), a turn only moves cnt on by one. At
 * the JR Z taken, with flag still n and no interrupt waiting, whole turns
 * are skipped: m of them, cnt += m (mod 4), cycles -= m T, leaving at least
 * one full turn and the one the run stops in to run for real (registers,
 * the stack byte PUSH DE writes, R and where the run stops: as turn by turn)
 */
static uint8_t rr_poll;
static uint16_t rr_target, rr_flag, rr_cnt, rr_obj[4];
static uint8_t rr_n, rr_d1, rr_d2;

static uint16_t rr_ram(uint16_t a) { return (uint16_t) ((a & 0x1FFF) + 0xC000 + env->ram_delta); }

static uint8_t rr_poll_match(int n, uint16_t pc) {
#ifdef GGSWAN_COLECO
    (void) n; (void) pc;
    return 0;
#else
    static const uint8_t sig[] = {
        0x3A, 0, 0, 0x3C, 0xE6, 0x03, 0x32, 0, 0, 0xCB, 0x17, 0xC6, 0,
        0x6F, 0x26, 0, 0x5E, 0x23, 0x56, 0xD5, 0xFD, 0xE1,
        0xFD, 0x7E, 0, 0xFD, 0xBE, 0, 0x28 };
    if (n != 16 || pc < 8 || (pc & 0x3FFF) > 0x3FC0 || ins[n - 1].pc != (uint16_t) (pc + 28))
        return 0;
    for (uint8_t k = 0; k < sizeof sig; k++)
        if (sig[k] && rd(pc + k) != sig[k]) return 0;
    uint16_t cnt = rd(pc + 1) | (rd(pc + 2) << 8);
    if (cnt < 0xC000 || (rd(pc + 7) | (rd(pc + 8) << 8)) != cnt) return 0;
    uint16_t ei = (uint16_t) (pc + 30 + (int8_t) rd(pc + 29));
    uint16_t back = (uint16_t) (pc - 8);
    if ((ei >> 14) != (pc >> 14) || !ROM_CODE_ADDR(ei)
            || rd(ei) != 0xFB || rd(ei + 1) != 0xC3 || (rd(ei + 2) | (rd(ei + 3) << 8)) != back)
        return 0;
    if (rd(back) != 0xF3 || rd(back + 1) != 0x3A || rd(back + 4) != 0xFE || rd(back + 6) != 0x20
            || (uint16_t) (back + 8 + (int8_t) rd(back + 7)) != ei)
        return 0;
    uint16_t flag = rd(back + 2) | (rd(back + 3) << 8);
    uint16_t tab = (uint16_t) ((rd(pc + 15) << 8) | rd(pc + 12));
    uint8_t d1 = rd(pc + 24), d2 = rd(pc + 27);
    if (flag < 0xC000 || (rd(pc + 12) & 0x80) || d1 > 0x7F || d2 > 0x7F
            || (tab >> 14) != (pc >> 14) || !ROM_CODE_ADDR(tab))
        return 0;
    for (uint8_t k = 0; k < 4; k++) {
        uint16_t o = rd(tab + 2 * k) | (rd(tab + 2 * k + 1) << 8);
        if (o < 0xC000 || o > 0xDF00) return 0;
        rr_obj[k] = o;
    }
    rr_target = ei; rr_flag = flag; rr_cnt = cnt; rr_n = rd(back + 5);
    rr_d1 = d1; rr_d2 = d2;
#ifdef GGSWAN_HOST
    { extern char *getenv(const char *); extern int printf(const char *, ...);
      if (getenv("GGSWAN_IDLELOG")) printf("RRPOLL %04X\n", pc); }
#endif
    return 1;
#endif
}

static void rr_poll_skip(uint16_t extra) {
    // T: block 1 not taken (DI 4, LD A,(nn) 13, CP n 7, JR NZ 7), this
    // block, EI 4 / JP 10
    uint16_t t = (uint16_t) (31 + cyc + extra + 14);
    if (cyc + extra != 158) return;      // (the block as matched, counted in one go)
    materialize();
    uint8_t *no[8];
    uint8_t k = 0;
    B(0x80); B(0x3E); W(ZA(irq)); B(0);                  // cmp byte [irq], 0
    no[k++] = jcc8(0x75);                                // jne no
    B(0x80); B(0x3E); W(rr_ram(rr_flag)); B(rr_n);       // cmp byte [flag], n
    no[k++] = jcc8(0x75);                                // jne no
    B(0x8B); B(0x36); W(SA(cycles));                     // mov si, [cycles]
    B(0x81); B(0xEE); W((uint16_t) (cyc + extra + 1));   // sub si, block + 1 (c - 1)
    B(0x81); B(0xFE); W((uint16_t) (2 * t));             // cmp si, 2 T
    no[k++] = jcc8(0x7C);                                // jl no (no whole turn to skip)
    B(0x50);                                             // push ax
    uint8_t *nop[4];
    for (uint8_t j = 0; j < 4; j++) {
        B(0xA0); W(rr_ram((uint16_t) (rr_obj[j] + rr_d1)));        // mov al, [o + d1]
        B(0x3A); B(0x06); W(rr_ram((uint16_t) (rr_obj[j] + rr_d2)));   // cmp al, [o + d2]
        nop[j] = jcc8(0x75);                             // jne pop
    }
    B(0x52);                                             // push dx
    B(0x89); B(0xF0);                                    // mov ax, si
    B(0x31); B(0xD2);                                    // xor dx, dx
    B(0xBE); W(t);                                       // mov si, T
    B(0xF7); B(0xF6);                                    // div si (ax = (c - 1) / T >= 2)
    B(0x48);                                             // dec ax (m)
    B(0x69); B(0xF0); W(t);                              // imul si, ax, T
    B(0x29); B(0x36); W(SA(cycles));                     // sub [cycles], si
    B(0x02); B(0x06); W(rr_ram(rr_cnt));                 // add al, [cnt]
    B(0x24); B(0x03);                                    // and al, 3
    B(0xA2); W(rr_ram(rr_cnt));                          // mov [cnt], al
    B(0x5A);                                             // pop dx
    for (uint8_t j = 0; j < 4; j++) land8(nop[j]);
    B(0x58);                                             // pop ax
    for (uint8_t j = 0; j < k; j++) land8(no[j]);
}

// Taken branch to target: loop back inside the block when possible
static void branch_to(uint16_t target, uint16_t extra) {
    if (rr_poll && target == rr_target) rr_poll_skip(extra);
    if ((idle_block == 1 && target == block_pc) || (idle_block == 2 && target == idle_target)) {
        idle_exit(target, extra);
        return;
    }
    if (idle_block == 4 && target == block_pc) {
        exact_idle_exit(target, extra);
        return;
    }
    if (idle_block == 5 && target == block_pc) {
        // (patch 590, is_idle 5: the jump back taken, NC. With Z as well
        // the byte was 0 and is 0 - the wait: every turn from here leaves
        // what this one did, and the run ends with the cycles the turns
        // would have left, as in 4. The flags are SRL (HL)'s, in AH; its
        // 15 cycles it has counted itself, they are not in cyc)
        uint8_t s_fkind = fkind, s_cf = cf_valid, s_hl = hl_es;
        uint16_t s_cyc = cyc;
        uint8_t *nz = jcond(0);              // NZ: an ordinary turn
        idle_turn_more = 15;
        exact_idle_exit(target, extra);
        idle_turn_more = 0;
        land8(nz);
        fkind = s_fkind; cf_valid = s_cf; hl_es = s_hl; cyc = s_cyc;
    }
    if (target == block_pc) {
        materialize_need(exit_need(target));
        sub_cycles(cyc + extra);
        // jg block start, else exit with the cycles already counted
        int16_t rel = (int16_t) (block_start_off - (here() + 2));
        if (rel >= -128) { B(0x7F); B((uint8_t) rel); }
        else { B(0x7E); B(0x03); jmp_near(block_start_off); }
        exit_x(target, 0);
        return;
    }
    exit_const(target, extra);
}

/*
 * After an instruction that loaded SP (BP here). The translated code
 * reaches the stack in place, [bp + ram_delta]: the work RAM, C000-DFFF,
 * in IRAM. With SP anywhere else (the RAM's mirror at E000h, a table in
 * ROM read with POPs, the cartridge RAM) those were other bytes of IRAM:
 * the font, the tiles. So the block ends here, and with SP outside
 * C002h-E000h at an exit that is never linked: the runtime goes on with
 * the interpreter until SP is back (drc_rt.c, SP_OK). bad: known when
 * translating (LD SP,nn).
 */
static void sp_loaded_exit(uint16_t next, uint8_t bad) {
    if (FLAT) {   // (the stack is reached wherever it is)
#ifdef GGSWAN_ZX
        // (zxswan: but not marked where it is the picture. There the exit
        // is never linked, and the runtime goes on with the interpreter
        // until SP is out of it - patch 562; a linked exit went straight
        // on to translated PUSHes)
        if (!bad) {
            materialize();
            B(0x8D); B(0xB6); W((uint16_t) (0u - 0x4000u));   // lea si, [bp - 4000h]
            B(0x81); B(0xFE); W(0x1B01u);                    // cmp si, 1B01h
            uint8_t *out = jcc8(0x76);                        // jbe out (in the picture)
            exit_const(next, 0);
            land8(out);
        }
        force_nolink = 1;
#endif
        exit_const(next, 0);
        return;
    }
#ifdef GGSWAN_MSX
    if (ANY_SP) {
        // (patch 595, a block for SP anywhere) SP where the blocks this
        // one was reached from want it - the low RAM for those of the low
        // RAM, E002h-FFFEh for the ordinary ones: on with them, an
        // ordinary exit, looked at each time it is taken. Anywhere else:
        // on with a block like this one.
        if (!bad) {
            materialize();
            if (LOW_SP) {
                B(0x8D); B(0xB6); W((uint16_t) (0u - MSX_LOW_LO));        // lea si, [bp - lo]
                B(0x81); B(0xFE); W((uint16_t) (MSX_LOW_HI - MSX_LOW_LO)); // cmp si, hi - lo
            } else {
                B(0x8D); B(0xB6); W((uint16_t) (0u - 0xE002u));
                B(0x81); B(0xFE); W(0x1FFCu);
            }
            uint8_t *stay = jcc8(0x77);                   // ja stay
            any_exit = 0;
            exit_const(next, 0);
            any_exit = 1;
            land8(stay);
        }
        exit_const(next, 0);
        return;
    }
#endif
    if (!bad) {
        materialize();
#ifdef GGSWAN_MSX
        if (LOW_SP) {
            // (out of low RAM: back to the runtime, which takes the
            // ordinary blocks again with SP in E002h-FFFEh)
            B(0x8D); B(0xB6); W((uint16_t) (0u - MSX_LOW_LO));
            B(0x81); B(0xFE); W((uint16_t) (MSX_LOW_HI - MSX_LOW_LO));
        } else {
            B(0x8D); B(0xB6); W((uint16_t) (0u - 0xE002u));
            B(0x81); B(0xFE); W(0x1FFCu);
        }
#else
        B(0x8D); B(0xB6); W((uint16_t) (0u - (ENV_RAM_BASE + 2u)));
        B(0x81); B(0xFE); W((uint16_t) (ENV_RAM_WIN - 2u));
#endif
        uint8_t *out = jcc8(0x77);                        // ja out
        exit_const(next, 0);
        land8(out);
    }
#ifdef GGSWAN_MSX
    // (patch 595) SP elsewhere, in the cartridge's code: on in a block made
    // for SP anywhere, when the cartridge has them (drc.h MSX_ANY_KEY) -
    // an exit that is linked, to such a block. Before: back to the
    // runtime each time, and the interpreter until SP was back.
    if (env->any_on && (uint16_t) (next - 0x4000u) < 0x8000u) {
        any_exit = 1;
        exit_const(next, 0);
        any_exit = 0;
        return;
    }
#endif
    force_nolink = 1;
    exit_const(next, 0);
}

static void emit_sp_wr_wrap(uint8_t reg16, uint16_t imm) {
    uint16_t a_lo = (uint16_t) (ENV_RAM_IRAM + ENV_RAM_MASK), a_hi = ENV_RAM_IRAM;
    if (reg16 == 0xFF) {
        B(0xC6); B(0x06); W(a_lo); B((uint8_t) imm);
        B(0xC6); B(0x06); W(a_hi); B((uint8_t) (imm >> 8));
    } else if (reg16 == X_SI) {
        B(0x50); B(0x89); B(0xF0);                         // push ax; mov ax, si
        B(0xA2); W(a_lo);                                  // mov [a_lo], al
        B(0x88); B(0x26); W(a_hi);                         // mov [a_hi], ah
        B(0x58);                                           // pop ax
    } else {
        B(0x88); B(0x06 | (reg16 << 3)); W(a_lo);          // mov [a_lo], r_lo
        B(0x88); B(0x06 | ((reg16 + 4) << 3)); W(a_hi);    // mov [a_hi], r_hi
    }
}

static void emit_sp_rd_wrap(uint8_t reg16) {
    uint16_t a_lo = (uint16_t) (ENV_RAM_IRAM + ENV_RAM_MASK), a_hi = ENV_RAM_IRAM;
    if (reg16 == X_SI) {
        B(0x50);                                           // push ax
        B(0xA0); W(a_lo);                                  // mov al, [a_lo]
        B(0x8A); B(0x26); W(a_hi);                         // mov ah, [a_hi]
        B(0x89); B(0xC6);                                  // mov si, ax
        B(0x58);                                           // pop ax
    } else {
        B(0x8A); B(0x06 | (reg16 << 3)); W(a_lo);          // mov r_lo, [a_lo]
        B(0x8A); B(0x06 | ((reg16 + 4) << 3)); W(a_hi);    // mov r_hi, [a_hi]
    }
}

static void emit_sp_ex_wrap(uint8_t reg16) {
    uint16_t a_lo = (uint16_t) (ENV_RAM_IRAM + ENV_RAM_MASK), a_hi = ENV_RAM_IRAM;
    if (reg16 == X_SI) {
        B(0x50); B(0x89); B(0xF0);                         // push ax; mov ax, si
        B(0x86); B(0x06); W(a_lo);                         // xchg al, [a_lo]
        B(0x86); B(0x26); W(a_hi);                         // xchg ah, [a_hi]
        B(0x89); B(0xC6); B(0x58);                         // mov si, ax; pop ax
    } else {
        B(0x86); B(0x06 | (reg16 << 3)); W(a_lo);          // xchg r_lo, [a_lo]
        B(0x86); B(0x06 | ((reg16 + 4) << 3)); W(a_hi);    // xchg r_hi, [a_hi]
    }
}

/*
 * One stack check a block (!RAM_LINEAR: ColecoVision, SG-1000). The work
 * RAM is mirrored (1 KiB, 03FFh), so each stack word took a check (the
 * page, the split at the end of RAM): about a fifth of Burgertime's
 * translated code. drc_translate makes such a block twice, one after the
 * other in the cache: first with sp_fast, for SP in the page it is in
 * when translated (sp_page: SP - 1 and down, mirror included), every
 * stack word at [bp + ram_iram - sp_page] with no check; then the usual
 * code, with 4 bytes before both: jmp slow / nop. The block starts there
 * (entry 4: table offsets stay even)
 * with
 *   lea di,[bp + lo - sp_page] / cmp di, ram_mask - (hi - lo) / ja jmp_slow
 * lo..hi: the bytes the block reaches from its BP at entry (sp_delta,
 * counted by bp_add), patched in at the end. A loop back to the block's
 * start goes through it again. Only with 2 stack words or more reached so
 * (else the usual code alone). An instruction that changes SP otherwise
 * (LD SP, INC/DEC SP, one the interpreter runs) ends the count: the
 * stack words after it take the usual code.
 */
static uint8_t sp_fast, sp_known;   // (sp_known: and the guard is there)
static int16_t sp_delta, sp_lo, sp_hi;
static uint8_t sp_count;
static uint16_t sp_page, sp_guard;

static void bp_add(int8_t d) {
    B(0x8D); B(0x6E); B((uint8_t) d);                      // lea bp, [bp + d]
    sp_delta = (int16_t) (sp_delta + d);
    if (sp_delta < -0x100 || sp_delta > 0x100) sp_known = 0;
}

// the stack word at BP is reached without a check (and the bytes counted)
static uint8_t sp_direct(void) {
    if (!sp_fast || !sp_known) return 0;
    if (sp_delta < sp_lo) sp_lo = sp_delta;
    if (sp_delta + 1 > sp_hi) sp_hi = (int16_t) (sp_delta + 1);
    if (sp_count < 255) sp_count++;
    return 1;
}

#define SP_FAST_DISP ((uint16_t) (ENV_RAM_IRAM - sp_page))

static void sp_guard_emit(void) {
    sp_known = 1; sp_delta = 0; sp_lo = 0x7FFF; sp_hi = -0x7FFF; sp_count = 0;
    sp_guard = (uint16_t) (o - o_start);
    B(0x8D); B(0xBE); W(0);                                // lea di, [bp + lo - page]
    B(0x81); B(0xFF); W(0);                                // cmp di, mask - (hi - lo)
    B(0x77); B(0);                                         // ja (the jmp to the usual code, before)
}

// SP changed in a way not counted (before the instruction)
static uint8_t sp_changes(const ins_t *I) {
    if (I->step) return 1;
    if (I->pre == 0) return I->op == 0x31 || I->op == 0x33 || I->op == 0x3B || I->op == 0xF9;
    if (I->pre == 0xED) return I->op == 0x7B;
    if (I->pre == 0xDD || I->pre == 0xFD) return I->op == 0xF9;
    return 0;
}

/*
 * !RAM_LINEAR: DI for a stack word at BP, and ZF set when the word is split
 * across the end of RAM (BP & ram_mask == ram_mask):
 *   mov di, bp / or di, ~ram_mask / inc di
 * DI is then (BP & ram_mask) + 1 - (ram_mask + 1) (mod 64K), so the word
 * is at [di + ram_iram + ram_mask]. 9 bytes, the and / cmp form took 12
 * (ram_mask is 2^k - 1 in every build: 03FFh, 1FFFh)
 */
#define SP_DISP ((uint16_t) (ENV_RAM_IRAM + ENV_RAM_MASK))

static void sp_check(void) {
    B(0x89); B(0xEF);                                      // mov di, bp
    B(0x81); B(0xCF); W((uint16_t) ~ENV_RAM_MASK);         // or di, ~ram_mask
    B(0x47);                                               // inc di (ZF: split word)
}

// Stack word accesses at [bp]. When !RAM_LINEAR, masks BP with ram_mask and
// splits the 03FFh boundary write/read across ram_iram+ram_mask and ram_iram
// so the byte after RAM (open bus at 8400h) is never touched. Callers must
// preserve live x86 flags (clobber/materialize) before calling when !RAM_LINEAR.
/*
 * LOW_SP: the stack word at 1000h:SP (the RAM window: the Z80's RAM pages
 * at their addresses), ES:[bp] after push 1000h / pop es (no flags, no
 * register; 4 bytes). ES stays so (hl_es 3) through a run of PUSHes and
 * POPs (translate_1): POP DE / POP BC / POP HL load it once.
 */
static void es_low(void) {
    if (hl_es == 3) return;
    B(0x68); W(0x1000); B(0x07);                         // push 1000h; pop es
    hl_es = 3;
}

static void stack_write(uint8_t reg16, uint16_t imm) {
    if (LOW_SP) {
        es_low();
        if (reg16 == 0xFF) { B(0x26); B(0xC7); B(0x46); B(0); W(imm); }      // mov word es:[bp], imm
        else { B(0x26); B(0x89); B(0x46 | (reg16 << 3)); B(0); }            // mov es:[bp], r
        return;
    }
    if (RAM_LINEAR) {
        FLAT_ES();
        if (reg16 == 0xFF) { B(0xC7); B(0x86); W(env->ram_delta); W(imm); }
        else { B(0x89); B(0x86 | (reg16 << 3)); W(env->ram_delta); }
        return;
    }
    if (sp_direct()) {
        if (reg16 == 0xFF) { B(0xC7); B(0x86); W(SP_FAST_DISP); W(imm); }
        else { B(0x89); B(0x86 | (reg16 << 3)); W(SP_FAST_DISP); }
        return;
    }
    sp_check();
    if (COLD_FREE()) {
        uint8_t *j = jcc8(0x74);                           // je cold
        if (reg16 == 0xFF) { B(0xC7); B(0x85); W(SP_DISP); W(imm); }
        else { B(0x89); B(0x85 | (reg16 << 3)); W(SP_DISP); }
        cold_add(j, here(), COLD_SP_WR, reg16, (uint8_t) (imm >> 8), 0, (uint8_t) imm);
        return;
    }
    uint8_t *wrap = jcc8(0x74);
    if (reg16 == 0xFF) { B(0xC7); B(0x85); W(SP_DISP); W(imm); }
    else { B(0x89); B(0x85 | (reg16 << 3)); W(SP_DISP); }
    uint8_t *done = jcc8(0xEB);
    land8(wrap);
    emit_sp_wr_wrap(reg16, imm);
    land8(done);
}

#ifdef GGSWAN_MSX
// (patch 595) ANY_SP: the word wherever SP is - ES from the page of BP, as
// a read through HL (seg_hl), and when BP is the last byte of an 8 KiB
// page the high byte from the next one. The x86 flags are not kept:
// clobber() or materialize() before it.
static void stack_read_any(uint8_t reg16) {
    B(0x89); B(0xEF);                                      // mov di, bp
    emit_segtab_di();                                      // mov es, [the page's segment]
    hl_es = 0;
    B(0x26); B(0x8B); B(0x46 | (reg16 << 3)); B(0);        // mov r, es:[bp]
    B(0x8D); B(0x7E); B(0x01);                             // lea di, [bp + 1]
    B(0xF7); B(0xC7); W(ENV_SEGTAB_1K ? 0x03FFu : 0x1FFFu);   // test di, 1FFFh
    uint8_t *one = jcc8(0x75);                             // jnz one (a page holds both bytes)
    B(0x57);                                               // push di
    emit_segtab_di();
    B(0x5F);                                               // pop di
    if (reg16 == X_SI) {
        B(0x50); B(0x89); B(0xF0);                         // push ax; mov ax, si
        B(0x26); B(0x8A); B(0x25);                         // mov ah, es:[di]
        B(0x89); B(0xC6); B(0x58);                         // mov si, ax; pop ax
    } else {
        B(0x26); B(0x8A); B(0x05 | ((reg16 + 4) << 3));    // mov r_hi, es:[di]
    }
    land8(one);
}
#endif

static void stack_read(uint8_t reg16) {
#ifdef GGSWAN_MSX
    if (ANY_SP) { stack_read_any(reg16); return; }
#endif
    if (LOW_SP) {
        es_low();
        B(0x26); B(0x8B); B(0x46 | (reg16 << 3)); B(0);                      // mov r, es:[bp]
        return;
    }
    if (RAM_LINEAR) {
        FLAT_ES(); B(0x8B); B(0x86 | (reg16 << 3)); W(env->ram_delta);
        return;
    }
    if (sp_direct()) { B(0x8B); B(0x86 | (reg16 << 3)); W(SP_FAST_DISP); return; }
    sp_check();
    if (COLD_FREE()) {
        uint8_t *j = jcc8(0x74);                           // je cold
        B(0x8B); B(0x85 | (reg16 << 3)); W(SP_DISP);
        cold_add(j, here(), COLD_SP_RD, reg16, 0, 0, 0);
        return;
    }
    uint8_t *wrap = jcc8(0x74);
    B(0x8B); B(0x85 | (reg16 << 3)); W(SP_DISP);
    uint8_t *done = jcc8(0xEB);
    land8(wrap);
    emit_sp_rd_wrap(reg16);
    land8(done);
}

#ifdef GGSWAN_SG_STAT_LAZY
// (patch 518) Before a routine that reads the TMS9918A's status for its
// callers does so (IN A,(n) / RET; the ColecoVision BIOS's READ_REGISTER
// done natively), while the status' sprite bits are not being worked out
// (gg.c, gg.coll_used): is where this returns to - the word at the Z80's
// SP - one of the places known not to look at them? If not the helper
// finds out (DRC_H_SG_STAT; val 0), and has them worked out from now on -
// this frame's too, before the status is read - when it cannot tell. A
// block made once they are worked out has none of this. The x86 flags
// are not kept; SI is that word after it when si_after says so.
// at not 0: the read is of code that hands the status on to its own
// caller (at: the place after the read): the helper every time (val 1),
// which goes by the return addresses on the stack.
static void emit_stat_ask(uint8_t si_after, uint16_t at) {
    uint8_t *go[DRC_ST_OK_N + 1], *ask;
    if (at) {
        if (gg.coll_used)
            return;
        B(0x80); B(0x3E); W(SA(rec_pad) + DRC_ST_WANT_PAD); B(1);    // cmp byte [what is known], 1
        go[0] = jcc8(0x74);                                          // je go (1: they are worked out)
        B(0xC7); B(0x06); W(SA(arg)); W(at);                         // mov word [arg], at
        B(0xC6); B(0x06); W(SA(val)); B(1);                          // mov byte [val], 1
        helper(DRC_H_SG_STAT);
        land8(go[0]);
        return;
    }
    if (gg.coll_used && !si_after)
        return;
    stack_read(X_SI);
    if (gg.coll_used)
        return;
    B(0x80); B(0x3E); W(SA(rec_pad) + DRC_ST_WANT_PAD); B(1);        // cmp byte [what is known], 1
    go[0] = jcc8(0x74);                                              // je go (1: they are worked out)
    ask = jcc8(0x72);                                                // jb ask (0: no place yet)
    for (uint8_t k = 0; k < DRC_ST_OK_N; k++) {
        B(0x3B); B(0x36); W(SA(rec_pad) + DRC_ST_OK_PAD + 2 * k);    // cmp si, [ok + 2k]
        go[k + 1] = jcc8(0x74);                                      // je go
    }
    land8(ask);
    B(0x89); B(0x36); W(SA(arg));                                    // mov [arg], si
    B(0xC6); B(0x06); W(SA(val)); B(0);                              // mov byte [val], 0
    helper(DRC_H_SG_STAT);
    if (si_after)
        stack_read(X_SI);
    for (uint8_t k = 0; k <= DRC_ST_OK_N; k++) land8(go[k]);
}
#endif

static void stack_xchg(uint8_t reg16) {
    if (LOW_SP) {
        es_low();
        B(0x26); B(0x87); B(0x46 | (reg16 << 3)); B(0);                      // xchg r, es:[bp]
        return;
    }
    if (RAM_LINEAR) {
        FLAT_ES(); B(0x87); B(0x86 | (reg16 << 3)); W(env->ram_delta);
        return;
    }
    if (sp_direct()) { B(0x87); B(0x86 | (reg16 << 3)); W(SP_FAST_DISP); return; }
    sp_check();
    if (COLD_FREE()) {
        uint8_t *j = jcc8(0x74);                           // je cold
        B(0x87); B(0x85 | (reg16 << 3)); W(SP_DISP);
        cold_add(j, here(), COLD_SP_EX, reg16, 0, 0, 0);
        return;
    }
    uint8_t *wrap = jcc8(0x74);
    B(0x87); B(0x85 | (reg16 << 3)); W(SP_DISP);
    uint8_t *done = jcc8(0xEB);
    land8(wrap);
    emit_sp_ex_wrap(reg16);
    land8(done);
}

static void push_imm(uint16_t value) {
    bp_add(-2);                                  // lea bp, [bp-2]
    stack_write(0xFF, value);
}

// After a call to the OUTI/OUTD run routine (CF = 1: the rest to the
// helper, which makes the flags; CF = 0: AH = the last byte): the flags of
// the last OUTI, S and Z from B, N from bit 7 of the byte, only when live
static void run_flags(uint8_t h, int live) {
    if (!live && COLD_FREE()) {
        // (the jump first, then the place the tail comes back to: written
        // as one call, the place was taken before the jump, the tail came
        // back to the jump itself and the carry after the helper said
        // whether it was done again)
        uint8_t *cold = jcc8(0x72);                      // jc cold
        cold_add(cold, here(), COLD_HELPER, h, 0, 0, 0);
        hl_es = 0;                                       // (as after the helper)
        return;
    }
    if (!live) {
        uint8_t *done = jcc8(0x73);                      // jnc done
        helper(h);                                       // the OUTIs left (CRAM, other ports)
        land8(done);
        return;
    }
    uint8_t *slow = jcc8(0x72);                          // jc slow
    B(0x88); B(0x26); W(SA(val));                        // mov [val], ah
    B(0x84); B(0xED);                                    // test ch, ch
    B(0x9F);                                             // lahf
    B(0x80); B(0xE4); B(0xC0);                           // and ah, C0h
    B(0xF6); B(0x06); W(SA(val)); B(0x80);               // test byte [val], 80h
    B(0x74); B(0x03); B(0x80); B(0xCC); B(0x02);         // jz +3; or ah, 2
    if (COLD_FREE()) {
        // the OUTIs left (rare): the helper in the cold tail
        cold_add(slow, here(), COLD_HELPER, h, 0, 0, 0);
        hl_es = 0;
        return;
    }
    uint8_t *done = jcc8(0xEB);                          // jmp done
    land8(slow);
    helper(h);                                           // the OUTIs left (CRAM, other ports)
    land8(done);
}

#ifdef GGSWAN_SG1000
/*
 * sgswan: INI, IND, OUTI, OUTD (a run of them) and INIR, OTIR with the
 * TMS9918A's data port (C: 80h-BEh, even), a loop around the port's
 * routine (drc_emit_sg_stubs): the way games fill the VRAM and read it
 * back (Doki Doki Penguin Land: some 110 of them a frame, each an
 * interpreted step before). INI's bytes go to the work RAM in place.
 * Another port, or INI to somewhere else: the interpreter, as before.
 * Flags as the Game Gear's runs (run_flags): S and Z of B, N bit 7 of the
 * last byte. INIR and OTIR: up to 64 bytes, then the instruction again
 * (the cycles checked in between, as OTIR's on the Game Gear).
 */
static int sg_block_io(int i) {
    ins_t *I = &ins[i];
    uint8_t op = I->op;
    uint8_t in = !(op & 1), rep_ = (op & 0x10) != 0, down = (op & 0x08) != 0;
    uint16_t last = in ? SA(val) : VS(read_buffer);
    uint8_t *slow0, *slow1 = 0, *slow2 = 0;
    if (rep_) {
        materialize();
        B(0x89); B(0xCF);                                // mov di, cx
        B(0xC1); B(0xEF); B(0x08);                       // shr di, 8 (B)
        B(0x4F);                                         // dec di
        B(0x83); B(0xFF); B(63);                         // cmp di, 63
        B(0x72); B(0x03); B(0xBF); W(63);                // jb +3; mov di, 63
        B(0x47);                                         // inc di (B = 0: 64)
    } else {
        clobber(0);
        B(0xBF); W(I->count);                            // mov di, k
    }
    B(0x89); B(0xCE);                                    // mov si, cx
    B(0x81); B(0xE6); W((uint16_t) (ENV_VDP_PMASK | 1)); // and si, C1h / E1h
    B(0x81); B(0xFE); W(ENV_VDP_PVAL);                   // cmp si, 80h / A0h (the data port)
    slow0 = jcc8(0x75);                                  // jne slow
    if (in) {
        // the bytes' place: all of them in work RAM
        B(0x8D); B(0xB7); W((uint16_t) (0u - ENV_RAM_BASE));
        B(0x81); B(0xFE); W(ENV_RAM_WIN);
        slow1 = jcc8(0x73);                              // jae slow
        if (down) {
            B(0x46);                                     // inc si
            B(0x39); B(0xFE);                            // cmp si, di
            slow2 = jcc8(0x72);                          // jb slow (below C000h)
        } else {
            B(0x01); B(0xFE);                            // add si, di
            B(0x81); B(0xFE); W(ENV_RAM_WIN);
            slow2 = jcc8(0x77);                          // ja slow (past DFFFh)
        }
    }
    if (rep_)
        B(0x57);                                         // push di (the turns, for the cycles)
    B(0x89); B(0x3E); W(SA(arg));                        // mov [arg], di
    B(0x50);                                             // push ax (A)
    uint8_t *bulk_done = 0;
    if (!in && !down && (rep_ || I->count >= 2) && env->sg_out_run_off) {
        // Fast bulk VRAM run (repe cmpsb + rep movsw); CF = 1 falls through
        // into the byte-by-byte loop with BX/CX/DI untouched.
        // (k over the call on the stack, not read back from [arg]: patch
        // 561. msxswan's routine on the console keeps its own sum there -
        // the run staged from the RAM window, drc_emit_sg_stubs - so B
        // lost nothing, or the wrong count, after a run of OUTI: four of
        // them left B at 4. Not on the PC, where that part is off.)
        B(0x57);                                         // push di (k)
        call_near(env->sg_out_run_off);
        uint8_t *bulk_fb = jcc8(0x72);                   // jc fallback
        B(0x58);                                         // pop ax (k)
        B(0x28); B(0xC5);                                // sub ch, al (B -= k)
        bulk_done = jcc8(0xEB);                          // jmp bulk_done
        land8(bulk_fb);
        B(0x5F);                                         // pop di (k)
        B(0x89); B(0x3E); W(SA(arg));                    // mov [arg], di (the loop's count again)
    }
    uint8_t *loop = o;
    if (in) {
        call_near(env->sg_in_off);
        if (!RAM_LINEAR) {
            B(0x89); B(0xDE);                            // mov si, bx
            B(0x81); B(0xE6); W(ENV_RAM_MASK);           // and si, ram_mask
            B(0x88); B(0x84); W(ENV_RAM_IRAM);           // mov [si + ram_iram], al
        } else {
            FLAT_ES(); B(0x88); B(0x87); W(env->ram_delta);
        }
    } else {
        B(0x89); B(0xDE);                                // mov si, bx
        emit_segtab_si();
        B(0x26); B(0x8A); B(0x07);                       // mov al, es:[bx]
        call_near(env->sg_out_off);
    }
    B(down ? 0x4B : 0x43);                               // dec / inc bx
    B(0xFE); B(0xCD);                                    // dec ch
    B(0xFF); B(0x0E); W(SA(arg));                        // dec word [arg]
    B(0x75); B((uint8_t) (loop - (o + 1)));              // jnz loop
    if (in) {
        B(0xA2); W(SA(val));                             // mov [val], al (the last byte)
    }
    if (bulk_done) land8(bulk_done);
    B(0x58);                                             // pop ax
    B(0x84); B(0xED);                                    // test ch, ch
    B(0x9F);                                             // lahf
    B(0x80); B(0xE4); B(0xC0);                           // and ah, C0h
    B(0xF6); B(0x06); W(last); B(0x80);                  // test byte [last], 80h
    B(0x74); B(0x03); B(0x80); B(0xCC); B(0x02);         // jz +3; or ah, 2
    fkind = K_AH; hl_es = 0;
    if (!rep_) {
        uint8_t *done = jcc8(0xEB);                      // jmp done
        land8(slow0);
        if (slow1) { land8(slow1); land8(slow2); }
#ifdef GGSWAN_COLECO
        // ColecoVision: step through the interpreter so an NMI raised by a
        // VDP control write aborts the block at the exact instruction
        B(0xC7); B(0x06); W(SA(rec_pad)); W(cyc);
        B(0xC6); B(0x06); W(SA(val)); B(I->count);
        B(0xC7); B(0x06); W(SA(arg)); W(I->pc);
        helper(DRC_H_STEP);
        B(0x81); B(0x06); W(SA(cycles)); W(16 * I->count);   // add word [cycles], 16 k
#else
#ifdef GGSWAN_MSX
        // (patch 545) one OUTI to the PSG's data port (C = A1h) with the
        // value the register has: nothing to write - HL and B moved and
        // the flags made here, as the data port's way above makes them;
        // no helper (see OUT (C),r: L'Abbaye des Morts)
        uint8_t *psg_done = 0;
        if (!in && !down && I->count == 1 && !env->no_fast) {
            B(0x80); B(0xF9); B(0xA1);                       // cmp cl, A1h
            uint8_t *n1 = jcc8(0x75);                        // jne: the helper
            B(0x8B); B(0x3E); W(SA(msx_psg_idx));            // mov di, [msx_psg_idx]
            B(0x83); B(0xE7); B(0x0F);                       // and di, 0Fh
            B(0x83); B(0xFF); B(13);                         // cmp di, 13
            uint8_t *n2 = jcc8(0x73);                        // jae: the helper (R13 on)
            B(0x89); B(0xDE);                                // mov si, bx
            B(0xC1); B(0xC6); B(0x04);                       // rol si, 4
            B(0x83); B(0xE6); B(0x0E);                       // and si, 14
            B(0x8E); B(0x84); W(SA(segtab));                 // mov es, [si + segtab]
            B(0x50);                                         // push ax
            B(0x26); B(0x8A); B(0x07);                       // mov al, es:[bx]
            B(0x3A); B(0x85); W(SA(msx_psg_reg));            // cmp al, [di + msx_psg_reg]
            B(0xA2); W(SA(val));                             // mov [val], al (the flags kept)
            B(0x58);                                         // pop ax
            uint8_t *n3 = jcc8(0x75);                        // jne: the helper (it changes the register)
            B(0x43);                                         // inc bx
            B(0xFE); B(0xCD);                                // dec ch
            B(0x9F);                                         // lahf (S and Z of B)
            B(0x80); B(0xE4); B(0xC0);                       // and ah, C0h
            B(0xF6); B(0x06); W(SA(val)); B(0x80);           // test byte [val], 80h
            B(0x74); B(0x03); B(0x80); B(0xCC); B(0x02);     // jz +3; or ah, 2
            psg_done = jcc8(0xEB);                           // jmp done
            land8(n1); land8(n2); land8(n3);
        }
#endif
        // (the helper counts their cycles: not twice). Out, to another
        // port (the control port, the PSG): in C as the Game Gear's runs,
        // not as a step of the interpreter, which leaves the interrupt
        // request as it was before (a register written may raise it)
        B(0x81); B(0x06); W(SA(cycles)); W(16 * I->count);   // add word [cycles], 16 k
        B(0xC6); B(0x06); W(SA(val)); B(I->count);
        if (in) {
            B(0xC7); B(0x06); W(SA(arg)); W(I->pc);
            helper(DRC_H_STEP);
        } else {
            helper(down ? DRC_H_OUTD_RUN : DRC_H_OUTI_RUN);
        }
#endif
#ifdef GGSWAN_MSX
        land8(psg_done);
#endif
        land8(done);
        cyc += 16 * I->count;
        return 1;
    }
    // (the slow way is past the two exits below, which can be long: more
    // than a short jump reaches. So the short jumps above go to a near
    // jump here, which the fast way jumps over)
    uint8_t *over = jcc8(0xEB);                          // jmp short over
    land8(slow0);
    if (slow1) { land8(slow1); land8(slow2); }
    B(0xE9); uint8_t *slow_near = o; W(0);               // jmp near slow
    land8(over);
    B(0x5E);                                             // pop si (the turns)
    B(0x6B); B(0xF6); B(21);                             // imul si, si, 21
    B(0x29); B(0x36); W(SA(cycles));                     // sub [cycles], si
    B(0x84); B(0xED);                                    // test ch, ch
    uint8_t *fin = jcc8(0x74);                           // jz fin
    exit_const(I->pc, 0);                                // more to do
    land8(fin);
    B(0x83); B(0x06); W(SA(cycles)); B(5);               // add word [cycles], 5 (the last: 16)
    exit_const(I->pc + 2, 0);
    {
        uint16_t rel = (uint16_t) (o - (slow_near + 2));
        slow_near[0] = (uint8_t) rel;
        slow_near[1] = (uint8_t) (rel >> 8);
    }
#ifndef GGSWAN_COLECO
    if (!in) {
        // OTIR to another port (The Castle sets the registers this way):
        // this turn's bytes in C (see above), then as the other way
        B(0x57);                                         // push di (the turns)
        B(0x97);                                         // xchg ax, di
        B(0xA2); W(SA(val));                             // mov [val], al
        B(0x97);                                         // xchg ax, di
        B(0xC1); B(0xE7); B(0x04);                       // shl di, 4
        B(0x01); B(0x3E); W(SA(cycles));                 // add [cycles], di (the helper takes 16 each)
        helper(DRC_H_OUTI_RUN);
        fkind = K_AH;
        B(0x5E);                                         // pop si (the turns)
        B(0x6B); B(0xF6); B(21);                         // imul si, si, 21
        B(0x29); B(0x36); W(SA(cycles));                 // sub [cycles], si
        B(0x84); B(0xED);                                // test ch, ch
        uint8_t *fin2 = jcc8(0x74);                      // jz fin
        exit_const(I->pc, 0);
        land8(fin2);
        B(0x83); B(0x06); W(SA(cycles)); B(5);           // add word [cycles], 5
        exit_const(I->pc + 2, 0);
        return 1;
    }
#endif
    // INIR: all of it by the interpreter (it repeats the instruction itself)
#ifdef GGSWAN_COLECO
    B(0xC7); B(0x06); W(SA(rec_pad)); W(cyc);
#endif
    B(0xC7); B(0x06); W(SA(arg)); W(I->pc);
    B(0xC6); B(0x06); W(SA(val)); B(1);
    helper(DRC_H_STEP);
    fkind = K_AH;
    exit_const(I->pc + 2, 0);
    return 1;
}
#endif

// Returns 0 if the instruction could not be emitted (block ends before it)
static int emit1(int i);

static int emit(int i) {
    // (ES for HL - 1, after INC HL: for the next instruction only, if it
    // reads (HL); one that changes L would hide the step into the next
    // 8 KiB from seg_hl's test)
    uint8_t pend = hl_es == 2;
    int r = emit1(i);
    // (LD (HL),r and LD (HL),n use no ES and leave HL alone)
    if (pend && hl_es == 2 && !(ins[i].pre == 0 && (ins[i].op == 0x36 || (ins[i].op >= 0x70 && ins[i].op <= 0x77))))
        hl_es = 0;
    return r;
}

static int emit1(int i) {
    ins_t *I = &ins[i];
    // flags whose current value is still needed: read by this instruction,
    // or needed later and not rewritten by it
    uint8_t live = (live_out[i] & ~I->fwrite) | I->fread;
    uint8_t op = I->op;
    uint16_t next = I->pc + I->len;
#ifdef GGSWAN_SF7000
    flat_next = next;
#endif

    if (I->trace) {
        if (I->trace == 1) {   // the block goes on at the target
            cyc += op == 0x18 ? 12 : 10;
            return 1;
        }
        if (I->trace == 2) {   // CALL nn, routine inline: push the return address
            if (!RAM_LINEAR) clobber(live);
            push_imm(next);
            cyc += 17;
            return 1;
        }
        // I->trace == 3: its RET: go on inline if it returns to the CALL
        materialize();
        stack_read(X_SI);
        bp_add(2);                 // lea bp, [bp+2]
        B(0x81); B(0xFE); W(I->nn);                // cmp si, return address
        uint8_t *same = jcc8(0x74);                // je: inline
        // (2 ways: the je goes over it, 83 bytes at most with the slot 0
        // form; 4 are 135)
        pic_ways = 2;
        exit_reg(X_SI, 10);                        // (the stack was changed)
        pic_ways = 4;
        land8(same);
        fkind = K_AH;
        cyc += 10;
        return 1;
    }

#ifdef GGSWAN_COLECO
    /*
     * cvswan, IN r,(C) with C not known when the block is made (known: the
     * decoder's d = 3, below): the port looked at here. A controller's,
     * E0h-FFh: the byte as z80_in has it - controller 2 FFh, controller 1
     * from drc_st.cv_in by the mode - into r, S Z P from it, H N 0, C kept;
     * R and the cycles as the interpreter's step leaves them (R + 2, bit 7
     * kept; 12 cycles). Any other port: the step, as before. Cabbage Patch
     * Kids reads the joystick with LD C,FCh / JR Z,+2 / LD C,FFh / IN A,(C)
     * and again after a CALL - the IN first in its block both times: two
     * steps a frame, 3% of the console's time by its profile.
     * The code as a string of bytes with the addresses put in (tr_put,
     * tr_w: patch 527 - a B() a byte was 480 bytes of the plugin):
     *   00 cmp cl, E0h / jb slow (the string's end)
     *   05 and ah, 1 / push ax                       (C; A)
     *   09 mov al, [r] / mov ah, al / and ah, 80h / add al, 2 / and al, 7Fh
     *      / or al, ah / mov [r], al
     *   1A mov al, FFh / test cl, 2 / jnz +8
     *   21 mov si, [cv_ctrl] / mov al, [si + cv_in]
     *   29 mov r, al                                 (A: mov al, al)
     *   2B test al, al / lahf / and ah, C4h / mov si, sp / or ah, ss:[si + 1]
     *   37 mov al, ss:[si]                           (A: three NOPs)
     *   3A pop si / sub word [cycles], 12 / jmp done
     */
    uint8_t *cv_in_done = 0;
    if (I->step && I->pre == 0xED && (op & 0xC7) == 0x40 && op != 0x70 && I->count == 1
        && !I->dyn && !env->no_fast) {
        static const uint8_t GGFAR tr_cvin[0x42] = {
            0x80, 0xF9, 0xE0, 0x72, 0x3D, 0x80, 0xE4, 0x01, 0x50, 0xA0, 0x00, 0x00,
            0x88, 0xC4, 0x80, 0xE4, 0x80, 0x04, 0x02, 0x24, 0x7F, 0x08, 0xE0, 0xA2,
            0x00, 0x00, 0xB0, 0xFF, 0xF6, 0xC1, 0x02, 0x75, 0x08, 0x8B, 0x36, 0x00,
            0x00, 0x8A, 0x84, 0x00, 0x00, 0x88, 0xC0, 0x84, 0xC0, 0x9F, 0x80, 0xE4,
            0xC4, 0x89, 0xE6, 0x36, 0x0A, 0x64, 0x01, 0x36, 0x8A, 0x04, 0x5E, 0x83,
            0x2E, 0x00, 0x00, 0x0C, 0xEB, 0x00 };
        uint8_t dst = r8x[(op >> 3) & 7];
        materialize();
        uint8_t *t = o;
        tr_put(tr_cvin, sizeof(tr_cvin));
        tr_w(t + 0x0A, ZA(r)); tr_w(t + 0x18, ZA(r));
        tr_w(t + 0x23, SA(cv_ctrl)); tr_w(t + 0x27, SA(cv_in));
        tr_w(t + 0x3D, SA(cycles));
        if (dst) {
            t[0x2A] |= dst;
        } else {
            tr_w(t + 0x37, 0x9090); t[0x39] = 0x90;
        }
        cv_in_done = t + 0x41;
    }
#endif
    if (I->step) {
#ifdef GGSWAN_SF7000
        if (I->tmpl == 2) {
            // (the operand as the memory has it now: ES is the Z80's 64
            // KiB in these builds. A load: no flag, nothing to settle)
            if ((op & 0xC7) == 0x06) {
                uint8_t r = (op >> 3) & 7;
                B(0x26); B(0x8A); B(0x06 | (r8x[r] << 3)); W((uint16_t) (I->pc + 1));   // mov r8, es:[pc + 1]
                if (r == 4) hl_es = 0;
                cyc += 7;
            } else {
                uint8_t rr = (op >> 4) & 3;
                B(0x26); B(0x8B); B(0x06 | (r16x[rr] << 3)); W((uint16_t) (I->pc + 1)); // mov r16, es:[pc + 1]
                if (rr == 2) hl_es = 0;
                cyc += 10;
            }
            return 1;
        }
        uint8_t *t_done[3] = { 0, 0, 0 };
        if (I->tmpl == 3) {
            // (the flags in AH first: each way leaves them there, the
            // NOP's as they were. The cycles are taken off here, as the
            // step takes its own: 4, or 7)
            static const uint8_t t_ops[3] = { 0x00, 0xAE, 0xB6 };
            materialize();
            for (uint8_t k = 0; k < 3; k++) {
                B(0x26); B(0x80); B(0x3E); W(I->pc); B(t_ops[k]);    // cmp byte es:[pc], the opcode
                uint8_t *no = jcc8(0x75);                             // jne the next one
                B(0x83); B(0x2E); W(SA(cycles)); B(k ? 7 : 4);        // sub word [cycles], n
                if (k) {
                    B(0x26); B(k == 1 ? 0x32 : 0x0A); B(0x07);        // xor / or al, es:[bx]
                    fkind = K_OR;
                    materialize();
                }
                B(0xE9); W(0); t_done[k] = o - 2;                     // jmp done
                land8(no);
            }
        }
#endif
        materialize();
        B(0xC7); B(0x06); W(SA(arg)); W(I->pc);
        B(0xC6); B(0x06); W(SA(val)); B(I->count);   // instructions
#ifdef GGSWAN_COLECO
        B(0xC7); B(0x06); W(SA(rec_pad)); W(cyc);
#endif
        helper(DRC_H_STEP);
        fkind = K_AH;
#ifdef GGSWAN_COLECO
        if (cv_in_done) { land8(cv_in_done); hl_es = 0; }
#endif
        if (I->dyn == 2) {
            // (sfswan, an instruction that gets written: on with the
            // block only if it left the Z80 at the next one)
            B(0x81); B(0x3E); W(ZA(pc)); W(next);        // cmp word [pc], next
            uint8_t *on = jcc8(0x74);                    // je on
            sub_cycles(cyc);
            set_link(0);
            jmp_near(env->exit_off);
            land8(on);
        }
#ifdef GGSWAN_SF7000
        for (uint8_t k = 0; k < 3; k++)
            if (t_done[k]) {
                uint16_t rel = (uint16_t) (o - (t_done[k] + 2));
                t_done[k][0] = (uint8_t) rel;
                t_done[k][1] = (uint8_t) (rel >> 8);
            }
#endif
        if (I->term == T_END_AFTER) { force_nolink = 1; exit_const(next, 0); }
        return 1;
    }

    if (!I->pre)
        goto unprefixed;

    if (I->pre == 0xCB) {
        uint8_t r = op & 7, b = (op >> 3) & 7;
        uint8_t xr = r8x[r];
        if (r == 4) hl_es = 0;   // H changes (except BIT: harmless; L: the same slot)
        if (op < 0x40 && r == 6) {
            // RLC..SRL (HL): RAM directly, anything else with the
            // interpreter (as SET/RES (HL))
            materialize();
            uint8_t *j2, *j1 = mem_check(X_BX, &j2);
            if (!RAM_LINEAR) {
                B(0x89); B(0xDE);                       // mov si, bx
                B(0x81); B(0xE6); W(ENV_RAM_MASK);      // and si, ram_mask
            }
            mem_rot(op >> 3, RAM_LINEAR ? 7 : 4, RAM_LINEAR ? (uint16_t) env->ram_delta : ENV_RAM_IRAM);
            B(0x83); B(0x2E); W(SA(cycles)); B(15);
#if defined(GGSWAN_MSX) && defined(MSX_LOW_RAM_NATIVE)
            if (!env->no_fast) {
                // (msxswan: (HL) in the low RAM, msx_low_rot)
                uint8_t *jd = jcc8(0xEB);
                land8(j1); land8(j2);
                msx_low_rot(op >> 3, X_BX, 7, 15, &j1, &j2);
                uint8_t *jd2 = jcc8(0xEB);
                if (!step_cold(j1, j2, I->pc)) {
                    uint8_t *j3 = jcc8(0xEB);
                    land8(j1); land8(j2);
                    B(0xC7); B(0x06); W(SA(arg)); W(I->pc);
                    B(0xC6); B(0x06); W(SA(val)); B(1);
                    helper(DRC_H_STEP);
                    land8(j3);
                }
                land8(jd); land8(jd2);
                hl_es = 0;
                fkind = K_AH;
                return 1;
            }
#endif
#ifdef GGSWAN_ZX
            if (FLAT && RAM_LINEAR && !env->no_fast) {
                // zxswan: the ROM (0000h-3FFFh) is read, not written: the
                // byte (two, as a word) kept on the stack and put back
                // after the shift, its flags those of the Z80 (Arkanoid's
                // delay loops: SRA (HL) with HL 0000h, 900 a frame, each
                // an interpreted step before)
                uint8_t *jd = jcc8(0xEB);                // jmp done
                land8(j1);
                // the picture (code map 2: DI its index, mem_check): the
                // shift in place, the cell marked (as flat_write; AH, the
                // flags, kept). Commando scrolls with RL (HL) there, 860
                // a frame, each an interpreted step before
                B(0x80); B(0xBD); W(FENV(cmap)); B(2);   // cmp byte [di + cmap], 2
                uint8_t *notscr = jcc8(0x75);            // jne notscr
                mem_rot(op >> 3, 7, (uint16_t) env->ram_delta);
                B(0x50);                                 // push ax
                B(0x89); B(0xD8);                        // mov ax, bx
                B(0x3D); W(0x5800);                      // cmp ax, 5800h
                uint8_t *attr = jcc8(0x73);              // jae attr
                B(0x25); W(0x18FF);                      // and ax, 18FFh
                B(0xC0); B(0xEC); B(3);                  // shr ah, 3
                uint8_t *cell = jcc8(0xEB);              // jmp cell
                land8(attr);
                B(0x2D); W(0x5800);                      // sub ax, 5800h
                land8(cell);
                B(0x97);                                 // xchg ax, di
                B(0x58);                                 // pop ax
                B(0xC6); B(0x85); W(ZX_DIRTY_ADDR); B(1);   // mov byte [di + dirty], 1
                B(0xC6); B(0x06); W(ZX_ANY_ADDR); B(1);  // mov byte [any], 1
                B(0x83); B(0x2E); W(SA(cycles)); B(15);
                land8(jd);                               // (RAM's, here: a short jump reaches)
                uint8_t *jd2 = jcc8(0xEB);               // jmp done
                land8(notscr);
                B(0x80); B(0xFF); B(0x40);               // cmp bh, 40h
                j1 = jcc8(0x73);                         // jae slow
                B(0x26); B(0xFF); B(0xB7); W((uint16_t) env->ram_delta);   // push word es:[bx + d]
                mem_rot(op >> 3, 7, (uint16_t) env->ram_delta);
                B(0x26); B(0x8F); B(0x87); W((uint16_t) env->ram_delta);   // pop word es:[bx + d]
                B(0x83); B(0x2E); W(SA(cycles)); B(15);
                if (!step_cold(j1, j2, I->pc)) {
                    uint8_t *j3 = jcc8(0xEB);
                    land8(j1);
                    B(0xC7); B(0x06); W(SA(arg)); W(I->pc);
                    B(0xC6); B(0x06); W(SA(val)); B(1);
                    helper(DRC_H_STEP);
                    land8(j3);
                }
                land8(jd2);
                hl_es = 0;
                fkind = K_AH;
                return 1;
            }
#endif
            if (!step_cold(j1, j2, I->pc)) {
                uint8_t *j3 = jcc8(0xEB);
                land8(j1); land8(j2);
                B(0xC7); B(0x06); W(SA(arg)); W(I->pc);
                B(0xC6); B(0x06); W(SA(val)); B(1);
                helper(DRC_H_STEP);
                land8(j3);
            }
            hl_es = 0;
            fkind = K_AH;
            return 1;
        }
        if (op < 0x40) {
            uint8_t y = op >> 3;
            if (y <= 3) {
                // RLC RRC RL RR: rol ror rcl rcr
                if (y >= 2) {
                    if (fkind == K_AH) B(0x9E);   // sahf: CF = C
                }
                B(0xD0); B(0xC0 | (y << 3) | xr);
                if (!env->no_fast && !(live_out[i] & (FS | FZ | FP | FH | FN))) {
                    // only C is read after it (a chain of rotates through
                    // carry, 16/32-bit shifts): it stays in x86 CF
                    fkind = K_CARRY; cf_valid = 1;
                    cyc += 8;
                    return 1;
                }
                B(0x19); B(0xF6);                 // sbb si, si
                B(0x84); B(0xC0 | (xr << 3) | xr);// test r, r
                B(0x9F);                          // lahf
                B(0x80); B(0xE4); B(0xC4);        // and ah, C4h
                B(0xD1); B(0xEE);                 // shr si, 1
                B(0x80); B(0xD4); B(0x00);        // adc ah, 0
            } else {
                static const uint8_t sh[8] = { 0, 0, 0, 0, 4, 7, 0, 5 };   // SLA SRA - SRL
                B(0xD0); B(0xC0 | (sh[y] << 3) | xr);
                if (env->no_fast) {
                    B(0x9F); B(0x80); B(0xE4); B(0xC5);   // lahf; and ah, C5h
                    fkind = K_AH;
                    cyc += 8;
                    return 1;
                }
                // x86 shl/sar/shr by 1 set S, Z, P, C as the Z80 (H = N
                // = 0): the flags of an OR, kept in the x86 flags
                fkind = K_OR; cf_valid = 1;
                cyc += 8;
                return 1;
            }
            fkind = K_AH;
            cyc += 8;
            return 1;
        }
        if (op < 0x80) {
            // BIT b,r / BIT b,(HL)
            if (!env->no_fast && !(live_out[i] & (FALL & ~FZ))) {
                // only Z is read after it (BIT + JR/JP Z/NZ): TEST sets
                // x86 ZF = Z80 Z directly, no AH bit-twiddling or branch
                clobber(0);
                if (r == 6) seg_hl(0);
                if (r == 6) { B(0x26); B(0xF6); B(0x07); B(1 << b); }
                else { B(0xF6); B(0xC0 | xr); B(1 << b); }
                fkind = K_OR; cf_valid = 0;
                cyc += r == 6 ? 12 : 8;
                return 1;
            }
            need_ah(live);
            if (r == 6) seg_hl(live);
            B(0x80); B(0xE4); B(0x01);           // and ah, 1
            B(0x80); B(0xCC); B(0x10);           // or ah, 10h
            if (r == 6) { B(0x26); B(0xF6); B(0x07); B(1 << b); }
            else { B(0xF6); B(0xC0 | xr); B(1 << b); }
            if (b == 7) {
                B(0x75); B(0x05); B(0x80); B(0xCC); B(0x44); B(0xEB); B(0x03);
                B(0x80); B(0xCC); B(0x80);
            } else {
                B(0x75); B(0x03); B(0x80); B(0xCC); B(0x44);
            }
            fkind = K_AH;
            cyc += r == 6 ? 12 : 8;
            return 1;
        }
        // SET / RES
        uint8_t set = op >= 0xC0;
        uint8_t imm = set ? (1 << b) : (uint8_t) ~(1 << b);
        clobber(live);
        if (r != 6) {
            B(0x80); B((set ? 0xC8 : 0xE0) | xr); B(imm);
            cyc += 8;
            return 1;
        }
        // (HL): RAM directly, anything else with the interpreter
        materialize();
        uint8_t *j2, *j1 = mem_check(X_BX, &j2);
        if (!RAM_LINEAR) {
            B(0x89); B(0xDE);
            B(0x81); B(0xE6); W(ENV_RAM_MASK);
        }
        uint8_t rrm = RAM_LINEAR ? 0x87 : 0x84;
        uint16_t rdisp = RAM_LINEAR ? (uint16_t) env->ram_delta : ENV_RAM_IRAM;
        FLAT_ES(); B(0x80); B(rrm | (set ? 0x08 : 0x20)); W(rdisp); B(imm);
        B(0x83); B(0x2E); W(SA(cycles)); B(15);
        if (!step_cold(j1, j2, I->pc)) {
            uint8_t *j3 = jcc8(0xEB);
            land8(j1); land8(j2);
            B(0xC7); B(0x06); W(SA(arg)); W(I->pc);
            B(0xC6); B(0x06); W(SA(val)); B(1);
            helper(DRC_H_STEP);
            land8(j3);
        }
        hl_es = 0;
        return 1;
    }

    if (I->pre == 0xED) {
#ifdef GGSWAN_SG1000
        if (env->sg_out_off && !FLAT && (op & 0xE6) == 0xA2)   // INI, IND, OUTI, OUTD, INIR, INDR, OTIR, OTDR
            if (op == 0xA2 || op == 0xAA || op == 0xA3 || op == 0xAB || op == 0xB2 || op == 0xB3)
                return sg_block_io(i);
#endif
        switch (op) {
        case 0x45: case 0x4D: case 0x55: case 0x5D:
        case 0x65: case 0x6D: case 0x75: case 0x7D:   // RETN, RETI: IFF1 = IFF2, return
            if (!RAM_LINEAR) materialize();
            B(0x50);                                  // push ax
            B(0xA0); W(ZA(iff2));                     // mov al, [iff2]
            B(0xA2); W(ZA(iff1));                     // mov [iff1], al
            B(0x58);                                  // pop ax
            stack_read(X_SI);
            bp_add(2);                // lea bp, [bp + 2]
            cyc += 14;
            // back to the runtime: an interrupt may be pending now
            materialize();
            sub_cycles(cyc);
            B(0x89); B(0x36); W(ZA(pc));              // mov [pc], si
            set_link(0);
            jmp_near(env->exit_off);
            return 1;
        case 0x67: case 0x6F: {
            // RRD / RLD: the 12 bits A low, (HL) rotated by a nibble
            // (Sailor Moon S unpacks its graphics with them: 160 a frame,
            // each an interpreted step before). Work RAM directly, anything
            // else with the interpreter, as SET/RES (HL). Flags: S Z P of
            // the new A, H = N = 0, C kept; in AH.
            materialize();
            uint8_t *j2, *j1 = mem_check(X_BX, &j2);
            if (!RAM_LINEAR) {
                B(0x89); B(0xDE);                     // mov si, bx
                B(0x81); B(0xE6); W(ENV_RAM_MASK);    // and si, ram_mask
            }
            uint8_t rrm = RAM_LINEAR ? 0x07 : 0x04;
            uint16_t rdisp = RAM_LINEAR ? (uint16_t) env->ram_delta : ENV_RAM_IRAM;
            B(0x89); B(0xC7);                         // mov di, ax (F, A)
            if (op == 0x67) {
                // AX = 0 : A low : (HL), rotated right: AL = A low : (HL) high
                // (the new (HL)), AH high nibble = (HL) low (the new A low)
                B(0x88); B(0xC4);                     // mov ah, al
                B(0x80); B(0xE4); B(0x0F);            // and ah, 0Fh
                FLAT_ES(); B(0x8A); B(0x80 | rrm); W(rdisp);     // mov al, [bx/si + ram]
                B(0xC1); B(0xC8); B(0x04);            // ror ax, 4
                FLAT_ES(); B(0x88); B(0x80 | rrm); W(rdisp);     // mov [bx/si + ram], al
                B(0x88); B(0xE0);                     // mov al, ah
                B(0xC0); B(0xE8); B(0x04);            // shr al, 4
            } else {
                // AX = (HL) : A low : 0, rotated left: AH = (HL) low : A low
                // (the new (HL)), AL low nibble = (HL) high (the new A low)
                FLAT_ES(); B(0x8A); B(0xA0 | rrm); W(rdisp);     // mov ah, [bx/si + ram]
                B(0xC0); B(0xE0); B(0x04);            // shl al, 4
                B(0xC1); B(0xC0); B(0x04);            // rol ax, 4
                FLAT_ES(); B(0x88); B(0xA0 | rrm); W(rdisp);     // mov [bx/si + ram], ah
                B(0x24); B(0x0F);                     // and al, 0Fh
            }
            if (!(live_out[i] & FALL)) {
                // flags dead after it (Sailor Moon S: RRD / OR C): A only
                B(0x81); B(0xE7); W(0x00F0);          // and di, 00F0h (A high)
                B(0x09); B(0xF8);                     // or ax, di (AH: stale flags)
                B(0x83); B(0x2E); W(SA(cycles)); B(18);   // sub word [cycles], 18
                uint8_t *j4 = jcc8(0xEB);
                land8(j1); land8(j2);
                B(0xC7); B(0x06); W(SA(arg)); W(I->pc);
                B(0xC6); B(0x06); W(SA(val)); B(1);
                helper(DRC_H_STEP);
                land8(j4);
                hl_es = 0;
                fkind = K_AH;
                return 1;
            }
            B(0x89); B(0xFE);                         // mov si, di
            B(0x81); B(0xE6); W(0x00F0);              // and si, 00F0h (A high)
            B(0x09); B(0xF0);                         // or ax, si
            B(0x89); B(0xFE);                         // mov si, di
            B(0x81); B(0xE6); W(0x0100);              // and si, 0100h (C)
            B(0x08); B(0xC0);                         // or al, al (S Z P)
            B(0x9F);                                  // lahf
            B(0x80); B(0xE4); B(0xC4);                // and ah, C4h (S Z P)
            B(0x09); B(0xF0);                         // or ax, si (C)
            B(0x83); B(0x2E); W(SA(cycles)); B(18);   // sub word [cycles], 18
            uint8_t *j3 = jcc8(0xEB);
            land8(j1); land8(j2);
            B(0xC7); B(0x06); W(SA(arg)); W(I->pc);
            B(0xC6); B(0x06); W(SA(val)); B(1);
            helper(DRC_H_STEP);
            land8(j3);
            hl_es = 0;
            fkind = K_AH;
            return 1;
        }
        case 0x47:   // LD I,A (Wonder Boy III keeps a value in I)
            B(0xA2); W(ZA(i));                        // mov [i], al
            cyc += 9;
            return 1;
        case 0x57:   // LD A,I: S Z (and bits 5, 3) from I, P/V = IFF2, C kept
            clobber(live);
            B(0xA0); W(ZA(i));                        // mov al, [i]
            B(0x80); B(0xE4); B(0x01);                // and ah, 1 (C)
            B(0x89); B(0xC6);                         // mov si, ax
            B(0x81); B(0xE6); W(0x00A8);              // and si, 0A8h (S, 5, 3)
            B(0xC1); B(0xE6); B(0x08);                // shl si, 8
            B(0x09); B(0xF0);                         // or ax, si
            B(0x84); B(0xC0);                         // test al, al
            B(0x75); B(0x03);                         // jnz +3
            B(0x80); B(0xCC); B(0x40);                // or ah, 40h (Z)
            B(0x80); B(0x3E); W(ZA(iff2)); B(0);      // cmp byte [iff2], 0
            B(0x74); B(0x03);                         // je +3
            B(0x80); B(0xCC); B(0x04);                // or ah, 4 (P/V)
            fkind = K_AH;
            cyc += 9;
            return 1;
        case 0x40: case 0x48: case 0x50: case 0x58: case 0x60: case 0x68: case 0x78:
#if defined(GGSWAN_ZX) && !defined(GGSWAN_HOST)
            if (FLAT && !env->no_fast) {
                // zxswan: IN r,(C) by the IN helper with BC (B the port's
                // A8-A15: the keyboard's rows, the Kempston, the floating
                // bus: zx.c z80_in), each before an interpreted step
                // (Arkanoid's raster waits: 420 a frame); into r, S Z P
                // from it, H N 0, C kept
                uint8_t dst = r8x[(op >> 3) & 7];
                clobber(live);
                B(0x80); B(0xE4); B(0x01);                      // and ah, 1 (C)
                B(0x50);                                        // push ax
                uint8_t *fb_have = 0;
                if (env->zxfb_off) {
                    // (patch 576) the floating bus - C odd and its bit 5
                    // set, zx.c z80_in - by the routine in the stubs,
                    // which works out the ULA's byte as z80_in does and
                    // calls nothing: Arkanoid's sound routine reads it
                    // 90 times a frame (84AEh), each the helper's 600
                    // cycles before. Carry from it: not now (the cycles
                    // are being counted another way: the helper)
                    B(0x88); B(0xC8);                           // mov al, cl
                    B(0x24); B(0x21);                           // and al, 21h
                    B(0x3C); B(0x21);                           // cmp al, 21h
                    uint8_t *fb_no = jcc8(0x75);                // jne the helper
                    call_near(env->zxfb_off);
                    fb_have = jcc8(0x73);                       // jnc have
                    land8(fb_no);
                }
                B(0x89); B(0x0E); W(SA(arg));                   // mov [arg], cx
                helper(DRC_H_IN);
                B(0xA0); W(SA(val));                            // mov al, [val]
                if (fb_have) land8(fb_have);
                if (dst) { B(0x88); B(0xC0 | dst); }            // mov r, al
                B(0x84); B(0xC0);                               // test al, al
                B(0x9F);                                        // lahf (S Z P: as the Z80's)
                B(0x80); B(0xE4); B(0xC4);                      // and ah, C4h
                B(0x89); B(0xE6);                               // mov si, sp
                B(0x36); B(0x0A); B(0x64); B(0x01);             // or ah, ss:[si + 1] (C)
                if (dst) { B(0x36); B(0x8A); B(0x04); }         // mov al, ss:[si] (A)
                B(0x5E);                                        // pop si
                if (dst == X_BX || dst == 7) hl_es = 0;
                fkind = K_AH;
                cyc += 12;
                return 1;
            }
#endif
#ifdef GGSWAN_COLECO
            if (I->d == 3) {
                // IN r,(C), C a controller port (known: the decoder): as
                // IN A,(n) there, into r; S Z P from it, H N 0, C kept
                uint8_t dst = r8x[(op >> 3) & 7];
                clobber(live);
                B(0x80); B(0xE4); B(0x01);                      // and ah, 1 (C)
                B(0x50);                                        // push ax
                if (I->nn & 2) {
                    B(0xB0); B(0xFF);                           // mov al, FFh (controller 2: none)
                } else {
                    B(0x8B); B(0x36); W(SA(cv_ctrl));           // mov si, [cv_ctrl]
                    B(0x8A); B(0x84); W(SA(cv_in));             // mov al, [si + cv_in]
                }
                if (dst) { B(0x88); B(0xC0 | dst); }            // mov r, al
                B(0x84); B(0xC0);                               // test al, al
                B(0x9F);                                        // lahf (S Z P: as the Z80's)
                B(0x80); B(0xE4); B(0xC4);                      // and ah, C4h
                B(0x89); B(0xE6);                               // mov si, sp
                B(0x36); B(0x0A); B(0x64); B(0x01);             // or ah, ss:[si + 1] (C)
                if (dst) { B(0x36); B(0x8A); B(0x04); }         // mov al, ss:[si] (A)
                B(0x5E);                                        // pop si
                if (dst == X_BX || dst == 7) hl_es = 0;
                fkind = K_AH;
                cyc += 12;
                return 1;
            }
#endif
            if (I->d == 1) {
                // IN r,(C), C the VDP data port (known: see the decoder):
                // the prefetched byte as IN A,(BEh), into r; S Z P from it,
                // H N 0, C kept
                uint8_t dst = r8x[(op >> 3) & 7];
                clobber(live);
                B(0x80); B(0xE4); B(0x01);                      // and ah, 1 (C)
                B(0x50);                                        // push ax
                if (env->cls_off) {
                    B(0x80); B(0x3E); W(SA(defer)); B(0);       // cmp byte [defer], 0
                    uint8_t *nd = jcc8(0x74);                   // je
                    B(0xC6); B(0x06); W(SA(op)); B(DRC_H_SYNC); // mov byte [op], SYNC
                    call_near(env->helper_off);
                    land8(nd);
                    hl_es = 0;
                }
                B(0x8B); B(0x36); W(VA(addr));                  // mov si, [addr]
                B(0x8A); B(0x84); W(env->vram_addr);            // mov al, [si + vram]
                B(0x86); B(0x06); W(VA(read_buffer));           // xchg al, [read_buffer]
                B(0x46);                                        // inc si
                B(0x81); B(0xE6); W(0x3FFF);                    // and si, 3FFFh
                B(0x89); B(0x36); W(VA(addr));                  // mov [addr], si
                B(0xC6); B(0x06); W(VA(latch_full)); B(0);      // latch_full = 0
                if (dst) { B(0x88); B(0xC0 | dst); }            // mov r, al
                B(0x84); B(0xC0);                               // test al, al
                B(0x9F);                                        // lahf (S Z P: as the Z80's)
                B(0x80); B(0xE4); B(0xC4);                      // and ah, C4h
                B(0x89); B(0xE6);                               // mov si, sp
                B(0x36); B(0x0A); B(0x64); B(0x01);             // or ah, ss:[si + 1] (C)
                if (dst) { B(0x36); B(0x8A); B(0x04); }         // mov al, ss:[si] (A)
                B(0x5E);                                        // pop si
                if (dst == X_BX || dst == 7) hl_es = 0;
                fkind = K_AH;
                cyc += 12;
                return 1;
            }
            return 0;
        case 0x5F:   // LD A,R: as the interpreter (the step it was, ~1800
                     // a minute in Aladdin): R + 2 (the two opcode
                     // fetches, bit 7 kept), A = R, flags as LD A,I. The
                     // translated code does not count R otherwise: the
                     // cycles left to the next event (their low byte)
                     // stand for the instructions since the last time,
                     // or R would go 2, 4, 6... for a game that draws
                     // its random numbers from it. left_base + [cycles]
                     // (patch 557), not [cycles] alone: a run of more
                     // than 30,000 cycles starts its count at 30,000
                     // wherever the dispatcher was last entered, so R
                     // was one thing with the blocks linked and another
                     // without (The Addams Family, Game Gear: its
                     // random numbers from frame 2,012 of a test).
            clobber(live);
            B(0x50);                                  // push ax
            B(0xA0); W(ZA(r));                        // mov al, [r]
            B(0x88); B(0xC4);                         // mov ah, al
            B(0x80); B(0xE4); B(0x80);                // and ah, 80h
            B(0x04); B(0x02);                         // add al, 2
            B(0x2A); B(0x06); W(SA(cycles));          // sub al, [cycles]
            B(0x2A); B(0x06); W(SA(left_base));       // sub al, [left_base]
            B(0x24); B(0x7F);                         // and al, 7Fh
            B(0x08); B(0xE0);                         // or al, ah
            B(0xA2); W(ZA(r));                        // mov [r], al
            B(0x58);                                  // pop ax
            B(0xA0); W(ZA(r));                        // mov al, [r]
            B(0x80); B(0xE4); B(0x01);                // and ah, 1 (C)
            B(0x89); B(0xC6);                         // mov si, ax
            B(0x81); B(0xE6); W(0x00A8);              // and si, 0A8h (S, 5, 3)
            B(0xC1); B(0xE6); B(0x08);                // shl si, 8
            B(0x09); B(0xF0);                         // or ax, si
            B(0x84); B(0xC0);                         // test al, al
            B(0x75); B(0x03);                         // jnz +3
            B(0x80); B(0xCC); B(0x40);                // or ah, 40h (Z)
            B(0x80); B(0x3E); W(ZA(iff2)); B(0);      // cmp byte [iff2], 0
            B(0x74); B(0x03);                         // je +3
            B(0x80); B(0xCC); B(0x04);                // or ah, 4 (P/V)
            fkind = K_AH;
            cyc += 9;
            return 1;
        case 0x44:   // NEG
            B(0xF6); B(0xD8);
            fkind = K_SUB; cf_valid = 1; cyc += 8;
            return 1;
        case 0x41: case 0x49: case 0x51: case 0x59: case 0x61: case 0x69: case 0x79: {   // OUT (C),r
#ifdef GGSWAN_COLECO
            materialize();   // VDP control write may abort the block on NMI
#else
            clobber(live);
#endif
            uint8_t src = r8x[(op >> 3) & 7];
#ifdef GGSWAN_MSX
            {
                /*
                 * msxswan: C = A8h (the PPI's port A, the slots): the
                 * helper, then the block ends (other slots may be mapped
                 * in, this one's too). Any other port (the VDP's: Super
                 * Bubble Bobble's uploads, LD A,(HL) / INC HL / OUT (C),A
                 * / ... / JP NZ) goes on in the block; all of them ended
                 * it up to patch 333, a trip to the runtime a byte.
                 */
                materialize();
                B(0x80); B(0xF9); B(0xA8);                   // cmp cl, A8h
                uint8_t *not_ppi = jcc8(0x75);               // jne not_ppi
                B(0x88); B(0x06 | (src << 3)); W(SA(val));   // mov [val], r
                B(0xC7); B(0x06); W(SA(arg)); W(0x00A8);     // mov word [arg], A8h
                helper(DRC_H_OUT);
                uint8_t keep_nolink = force_nolink;
                force_nolink = 1;
                exit_const(next, 12);
                force_nolink = keep_nolink;
                land8(not_ppi);
            }
            /*
             * (patch 545) C = A0h, A1h: the PSG, as OUT (n),A's below -
             * the register chosen, and a value that is the one the
             * register has, here; the helper for a value that changes it
             * and for R13 on. L'Abbaye des Morts writes its thirteen
             * registers every frame in a loop (OUT (C),A / INC C / OUTI /
             * DEC C / INC A / CP 13 / JR NZ): 22 helpers a frame, a fifth
             * of its frame, nearly all for values already there.
             */
            uint8_t *psg_j1 = 0, *psg_j2 = 0;
            if (!env->no_fast) {
                B(0x80); B(0xF9); B(0xA0);                   // cmp cl, A0h
                uint8_t *na0 = jcc8(0x75);                   // jne na0
                B(0x88); B(0x06 | (src << 3)); W(SA(msx_psg_idx));   // mov [msx_psg_idx], r
                B(0xE9); W(0); psg_j1 = o - 2;               // jmp done
                land8(na0);
                B(0x80); B(0xF9); B(0xA1);                   // cmp cl, A1h
                uint8_t *na1 = jcc8(0x75);                   // jne na1
                B(0x8B); B(0x36); W(SA(msx_psg_idx));        // mov si, [msx_psg_idx]
                B(0x83); B(0xE6); B(0x0F);                   // and si, 0Fh
                B(0x83); B(0xFE); B(13);                     // cmp si, 13
                uint8_t *h13 = jcc8(0x73);                   // jae: the helper
                B(0x3A); B(0x84 | (src << 3)); W(SA(msx_psg_reg));   // cmp r, [si + msx_psg_reg]
                uint8_t *chg = jcc8(0x75);                   // jne: the helper
                B(0xE9); W(0); psg_j2 = o - 2;               // jmp done
                land8(h13); land8(chg); land8(na1);
            }
#endif
#if defined(GGSWAN_MSX) && defined(MSX_DRC_IO_FAST)
            /* MSX_R8_KNOWN_OUT_BEGIN: constant port proven within this block. */
            if (I->d == 2 && msx_known_out(I->nn, I->pre, op)) {
                if (I->nn == 0xA0 || I->nn == 0xAA) {
                    B(0x88); B(0x06 | (src << 3));
                    W(I->nn == 0xA0 ? SA(msx_psg_idx) : SA(msx_ppi_c));
                } else {
                    /* Match the immediate OUT A1 optimization, but for any
                     * source register. R13 retriggers even when unchanged;
                     * R14 is read-only in this MSX core. R15 stays on helper. */
                    B(0x8B); B(0x36); W(SA(msx_psg_idx));
                    B(0x83); B(0xE6); B(0x0F);
                    B(0x83); B(0xFE); B(13);
                    uint8_t *special = jcc8(0x73);
                    B(0x3A); B(0x84 | (src << 3)); W(SA(msx_psg_reg));
                    uint8_t *same = jcc8(0x74);
                    land8(special);
                    B(0x83); B(0xFE); B(14);
                    uint8_t *readonly = jcc8(0x74);
                    B(0x88); B(0x06 | (src << 3)); W(SA(val));
                    B(0xC7); B(0x06); W(SA(arg)); W(0x00A1);
                    helper(DRC_H_OUT);
                    land8(same); land8(readonly);
                    hl_es = 0;
                }
                cyc += 12;
                return 1;
            }
            /* MSX_R8_KNOWN_OUT_END */
#endif
            uint8_t *s0 = 0, *s1 = 0, *s2 = 0, *done = 0, *done2 = 0;
#ifdef GGSWAN_SG1000
            if (env->sg_out_off) {
                // the TMS9918A's ports (SG: 80h-BFh, CV: A0h-BFh)
                B(0x89); B(0xCE);                        // mov si, cx
                B(0x81); B(0xE6); W((uint16_t) (ENV_VDP_PMASK | 1));
                B(0x81); B(0xFE); W(ENV_VDP_PVAL);
                s0 = jcc8(0x75);
                if (src) { B(0x50); B(0x88); B(0xC0 | (src << 3)); }   // push ax; mov al, r
                call_near(env->sg_out_off);
                if (src) B(0x58);                        // pop ax
                done = jcc8(0xEB);
                land8(s0);
                B(0x81); B(0xFE); W((uint16_t) (ENV_VDP_PVAL | 1));
                s2 = jcc8(0x75);
                if (src) { B(0x50); B(0x88); B(0xC0 | (src << 3)); }   // push ax; mov al, r
                call_near(env->sg_ctl_off);
                if (src) B(0x58);                        // pop ax
                done2 = jcc8(0x73);                      // jnc done
                land8(s2);
                hl_es = 0;
            }
#endif
            if (env->vdp_addr) {
                B(0x89); B(0xCE);                        // mov si, cx
                B(0x81); B(0xE6); W(0x00C1);             // and si, C1h
                B(0x81); B(0xFE); W(0x0080);             // cmp si, 80h (VDP data)
                s0 = jcc8(0x75);
                vram_fast(src, &s1, 1);
                done = jcc8(0xEB);
                land8(s0);
                if (env->ctl_off) {
                    B(0x81); B(0xFE); W(0x0081);         // cmp si, 81h (VDP control)
                    s2 = jcc8(0x75);
                    if (src) { B(0x50); B(0x88); B(0xC0 | (src << 3)); }   // push ax; mov al, r
                    call_near(env->ctl_off);
                    if (src) B(0x58);                    // pop ax
                    done2 = jcc8(0x73);                  // jnc done
                    land8(s2);
                }
                land8(s1);
            }
#if !defined(GGSWAN_MSX) && !defined(GGSWAN_COLECO) && !defined(GGSWAN_SG1000)
            uint8_t *psg_done = 0;
            if (env->psg_queue) {
                // (ggswan, smsswan, patch 530: the PSG's ports, queued as
                // OUT (n),A's are - GG Aleste 3's sound driver is LD C,7Fh
                // / OUT (C),A, four a frame and the C helper for each: 7%
                // of the console's time by its profile)
                B(0x89); B(0xCE);                        // mov si, cx
                B(0x81); B(0xE6); W(0x00FF);             // and si, FFh (the port)
                B(0x83); B(0xEE); B(ENV_PSG_LO);         // sub si, the first
                B(0x83); B(0xFE); B((uint8_t) (ENV_PSG_HI - ENV_PSG_LO));   // cmp si, the last - the first
                uint8_t *other = jcc8(0x77);             // ja other
                B(0x8B); B(0x36); W(SA(psg_n));          // mov si, [psg_n]
                B(0x88); B(0x84 | (src << 3)); W(SA(psg_q));   // mov [si + psg_q], r
                B(0x46);                                 // inc si
                B(0x89); B(0x36); W(SA(psg_n));          // mov [psg_n], si
                B(0x81); B(0xFE); W(DRC_PSG_Q);          // cmp si, DRC_PSG_Q
                uint8_t *room = jcc8(0x72);              // jb room
                helper(DRC_H_PSG);                       // (full: written now)
                land8(room);
                psg_done = jcc8(0xEB);                   // jmp done
                land8(other);
            }
#endif
            B(0x88); B(0x06 | (src << 3)); W(SA(val));
#ifdef GGSWAN_ZX
            B(0x89); B(0x0E); W(SA(arg));                // mov [arg], cx (zxswan: B the port's A8-A15)
#else
            B(0x88); B(0x0E); W(SA(arg));
#endif
#ifdef GGSWAN_COLECO
            B(0xC7); B(0x06); W(ZA(pc)); W(next);        // for immediate NMI exit (CV3c)
            B(0xC7); B(0x06); W(SA(rec_pad)); W((uint16_t) (cyc + 12));
#endif
            helper(DRC_H_OUT);
            if (done) land8(done);
            if (done2) land8(done2);
#ifdef GGSWAN_MSX
            if (psg_j1) { uint16_t d_ = (uint16_t) (o - (psg_j1 + 2)); psg_j1[0] = (uint8_t) d_; psg_j1[1] = (uint8_t) (d_ >> 8); }
            if (psg_j2) { uint16_t d_ = (uint16_t) (o - (psg_j2 + 2)); psg_j2[0] = (uint8_t) d_; psg_j2[1] = (uint8_t) (d_ >> 8); }
#endif
#if !defined(GGSWAN_MSX) && !defined(GGSWAN_COLECO) && !defined(GGSWAN_SG1000)
            if (psg_done) land8(psg_done);
#endif
            cyc += 12;
#ifdef GGSWAN_MSX
            // (a write to the PPI's port A8h maps other slots in: the
            // block ends here, and the runtime goes on with what is there)
            if (I->term == T_END_AFTER) { force_nolink = 1; exit_const(next, 0); }
#endif
            return 1;
        }
        case 0x42: case 0x52: case 0x62: case 0x72:     // SBC HL,rr
        case 0x4A: case 0x5A: case 0x6A: case 0x7A: {   // ADC HL,rr
            uint8_t rr = (op >> 4) & 3, sbc = !(op & 8);
            need_cf();                                       // (CF = C)
            if (!env->no_fast && !(live_out[i] & FH)) {
                // H not read: x86 SBB / ADC gives S, Z, overflow (P/V), C
                // as the Z80's; the flags stay in x86 flags (Gemini)
                B(sbc ? 0x19 : 0x11); B(0xC3 | (r16x[rr] << 3));  // sbb/adc bx, rr
                fkind = sbc ? K_SUB : K_ADD; cf_valid = 1; hl_es = 0;
                cyc += 15;
                return 1;
            }
            if (rr != 2) { B(0x89); B(0xDE); }               // mov si, bx
            B(sbc ? 0x19 : 0x11); B(0xC3 | (r16x[rr] << 3));  // sbb/adc bx, rr
            {
                uint8_t mask = sbc ? 0xC3 : 0xC1;            // (lahf: bit 1 = 1, N = sbc)
                B(0x9F);                                     // lahf (S Z C)
                if ((live_out[i] & FP) && COLD_FREE()) {
                    uint8_t *j = jcc8(0x70);                 // jo cold
                    B(0x80); B(0xE4); B(mask);               // and ah, mask (V = 0)
                    cold_add(j, here(), COLD_PV, mask, 0, 0, 0);
                } else if (live_out[i] & FP) {
                    B(0x70); B(0x05);                        // jo +5
                    B(0x80); B(0xE4); B(mask);               // and ah, mask (V = 0)
                    B(0xEB); B(0x06);                        // jmp +6
                    B(0x80); B(0xE4); B(mask);               // and ah, mask
                    B(0x80); B(0xCC); B(0x04);               // or ah, 4 (V = 1)
                } else {
                    B(0x80); B(0xE4); B(mask);               // and ah, mask (V not read)
                }
            }
            if (rr == 2) {
                B(0xF7); B(0xC3); W(0x1000);                 // test bx, 1000h
            } else {
                B(0x31); B(0xC6 | (r16x[rr] << 3));          // xor si, rr
                B(0x31); B(0xDE);                            // xor si, bx
                B(0xF7); B(0xC6); W(0x1000);                 // test si, 1000h
            }
            B(0x74); B(0x03); B(0x80); B(0xCC); B(0x10);     // jz +3; or ah, 10h (H)
            fkind = K_AH; hl_es = 0;
            cyc += 15;
            return 1;
        }
        case 0xA0: case 0xA8: {   // a run of LDI / LDD (routine in the stubs)
            if (I->count == 1 && !env->no_fast) {
                /*
                 * One alone, to work RAM: here. Through the routine it
                 * was some 55 instructions for the byte (the registers
                 * saved, the run's checks, REP MOVSB set up, the flags):
                 * Sonic's map loop has four of them in each turn, about
                 * 60 a frame while playing. S, Z, C kept, H = N = 0,
                 * P/V = BC != 0, only if a flag is read afterwards (AH is
                 * then the byte's way from ROM to RAM).
                 */
                uint8_t after = live_out[i] & FALL;
                clobber(live);
                seg_hl(0);
                uint8_t *s1, *s0 = mem_check(X_DX, &s1);
                B(0x89); B(0xD6);                            // mov si, dx
                if (!RAM_LINEAR) { B(0x81); B(0xE6); W(ENV_RAM_MASK); }
                uint16_t rdisp = RAM_LINEAR ? (uint16_t) env->ram_delta : ENV_RAM_IRAM;
                if (after) {
                    B(0x50);                                 // push ax
                    B(0x26); B(0x8A); B(0x07);               // mov al, es:[bx]
                    FLAT_ES(); B(0x88); B(0x84); W(rdisp);   // mov [si + ram], al
                    B(0x58);                                 // pop ax
                } else {
                    B(0x26); B(0x8A); B(0x27);               // mov ah, es:[bx]
                    FLAT_ES(); B(0x88); B(0xA4); W(rdisp);   // mov [si + ram], ah
                }
                B(op == 0xA0 ? 0x43 : 0x4B);                 // inc / dec bx
                B(op == 0xA0 ? 0x42 : 0x4A);                 // inc / dec dx
                if (after) { B(0x80); B(0xE4); B(0xC1); }    // and ah, C1h
                B(0x49);                                     // dec cx
                if (after) { B(0x74); B(0x03); B(0x80); B(0xCC); B(0x04); }   // jz +3; or ah, 4
                uint8_t *fin = jcc8(0xEB);                   // jmp fin
                // (the destination elsewhere: the routine, which leaves
                // it to the interpreter)
                land8(s0); land8(s1);
                B(0xBF); W(1);                               // mov di, 1
                B(0xBE); W(I->pc);                           // mov si, pc
                call_near(op == 0xA0 ? env->ldi_off : env->ldi_off + DRC_LDD_DELTA);
                uint8_t *done = jcc8(0x73);                  // jnc done
                helper(DRC_H_STEP);
                land8(done);
                land8(fin);
                fkind = K_AH; hl_es = 0;
                cyc += 16;
                return 1;
            }
            materialize();
            B(0xBF); W(I->count);                            // mov di, k
            B(0xBE); W(I->pc);                               // mov si, pc
            call_near(op == 0xA0 ? env->ldi_off : env->ldi_off + DRC_LDD_DELTA);
            if (COLD_FREE()) {
                // the LDIs left (not work RAM: rare): the cold tail
                // (the jump first: see run_flags)
                uint8_t *cold = jcc8(0x72);                  // jc cold
                cold_add(cold, here(), COLD_HELPER, DRC_H_STEP, 0, 0, 0);
            } else {
                uint8_t *done = jcc8(0x73);                  // jnc done
                helper(DRC_H_STEP);                          // the LDIs left
                land8(done);
            }
            fkind = K_AH; hl_es = 0;
            cyc += 16 * I->count;
            return 1;
        }
        case 0xA1: case 0xA9: {   // CPI / CPD: single-byte compare
            materialize();
            uint8_t *mc_slow = 0;
            if (c_cv_megacart) {
                B(0x81); B(0xFB); W(0xFFC0);                 // cmp bx, FFC0h
                mc_slow = jcc8(0x73);                        // jae mc_slow
            }
            seg_hl(0);
            B(0x89); B(0xC6);                                // mov si, ax (save old C in bit 8)
            B(0x81); B(0xE6); W(0x0100);                     // and si, 0100h
            B(0x26); B(0x3A); B(0x07);                       // cmp al, es:[bx]
            B(0x9F);                                         // lahf (S Z H, bit 1 = N = 1)
            B(0x80); B(0xE4); B(0xD2);                       // and ah, D2h (S Z H N=1)
            B(0x09); B(0xF0);                                // or ax, si (restore old C)
            // R + 2, as the interpreter's step that ran it before (bit 7 kept)
            B(0x50);                                         // push ax
            B(0xA0); W(ZA(r));                               // mov al, [r]
            B(0x88); B(0xC4);                                // mov ah, al
            B(0x80); B(0xE4); B(0x80);                       // and ah, 80h
            B(0x04); B(0x02);                                // add al, 2
            B(0x24); B(0x7F);                                // and al, 7Fh
            B(0x08); B(0xE0);                                // or al, ah
            B(0xA2); W(ZA(r));                               // mov [r], al
            B(0x58);                                         // pop ax
            B(op == 0xA1 ? 0x43 : 0x4B);                     // inc / dec bx (HL)
            B(0x49);                                         // dec cx (BC)
            B(0x74); B(0x03);                                // jz +3
            B(0x80); B(0xCC); B(0x04);                       // or ah, 4 (P/V = BC != 0)
            if (mc_slow) {
                B(0x83); B(0x2E); W(SA(cycles)); B(16);      // sub word [cycles], 16
                uint8_t *done_mc = jcc8(0xEB);               // jmp done
                land8(mc_slow);
                B(0xC7); B(0x06); W(SA(arg)); W(I->pc);
                B(0xC6); B(0x06); W(SA(val)); B(1);
                helper(DRC_H_STEP);
                land8(done_mc);
            } else {
                cyc += 16;
            }
            fkind = K_AH;
            hl_es = (op == 0xA1 && !c_cv_megacart) ? 2 : 0;
            return 1;
        }
        case 0xB1: case 0xB9: {   // CPIR / CPDR: block compare, up to 64/turn, DF = 0 always
            materialize();
            uint16_t smask = ENV_SEGTAB_1K ? 0x03FFu : 0x1FFFu;
            uint8_t *mc_near = 0;
            if (c_cv_megacart) {
                // MegaCart bank-switch window FFC0h-FFFFh lives in page >= FC00h
                B(0x81); B(0xFB); W(0xFC00);                 // cmp bx, FC00h
                B(0x72); B(0x03);                            // jb +3 (fast path)
                B(0xE9); mc_near = o; W(0);                  // jmp near mc_slow
            }
            // SI = min(BC == 0 ? 65536 : BC, 64)
            B(0x89); B(0xCE);                                // mov si, cx
            B(0x4E);                                         // dec si
            B(0x83); B(0xFE); B(63);                         // cmp si, 63
            B(0x72); B(0x03); B(0xBE); W(63);                // jb +3; mov si, 63
            B(0x46);                                         // inc si (1..64)
            // Cap SI to remaining bytes in current segtab page
            B(0x89); B(0xDF);                                // mov di, bx
            B(0x81); B(0xE7); W(smask);                      // and di, smask
            if (op == 0xB1) {
                B(0xF7); B(0xDF);                            // neg di
                B(0x81); B(0xC7); W((uint16_t) (smask + 1u)); // add di, smask + 1
            } else {
                B(0x47);                                     // inc di ((BX & smask) + 1)
            }
            B(0x39); B(0xFE);                                // cmp si, di
            B(0x76); B(0x02); B(0x89); B(0xFE);              // jbe +2; mov si, di
            // near the end of the run (less than 64 turns of cycles left):
            // one turn, so that the events come where the interpreter had them
            B(0x81); B(0x3E); W(SA(cycles)); W(64 * 21);     // cmp word [cycles], 1344
            B(0x7D); B(0x03); B(0xBE); W(1);                 // jge +3; mov si, 1
            // Load ES = segtab[BX's page]
            B(0x89); B(0xDF);                                // mov di, bx
            emit_segtab_di();
            B(0x51);                                         // push cx (save original BC)
            B(0x89); B(0xF1);                                // mov cx, si (k: 1..64)
            B(0x89); B(0xDF);                                // mov di, bx (HL)
            if (op == 0xB1) {
                B(0xFC);                                     // cld (DF = 0)
                B(0xF2); B(0xAE);                            // repne scasb
            } else {
                // CPDR with DF = 0 always (interrupt-safe!): LEA and LOOPNE preserve flags
                B(0x26); B(0x3A); B(0x05);                   // lp: cmp al, es:[di]
                B(0x8D); B(0x7D); B(0xFF);                   //     lea di, [di - 1]
                B(0xE0); B(0xF8);                            //     loopne lp (-8)
            }
            B(0x89); B(0xC3);                                // mov bx, ax (save old C in bit 8)
            B(0x9F);                                         // lahf (S Z H, bit 1 = N = 1)
            B(0x81); B(0xE3); W(0x0100);                     // and bx, 0100h
            B(0x80); B(0xE4); B(0xD2);                       // and ah, D2h
            B(0x09); B(0xD8);                                // or ax, bx (restore old C)
            B(0x89); B(0xFB);                                // mov bx, di (new HL)
            B(0x29); B(0xCE);                                // sub si, cx (n_done: 1..k)
            B(0x59);                                         // pop cx (original BC)
            B(0x29); B(0xF1);                                // sub cx, si (new BC)
            B(0x74); B(0x03);                                // jz +3
            B(0x80); B(0xCC); B(0x04);                       // or ah, 4 (P/V = new BC != 0)
            // R + 2 a turn, as the interpreter that ran them before (bit 7 kept)
            B(0x50);                                         // push ax
            B(0x89); B(0xF0);                                // mov ax, si
            B(0xD1); B(0xE0);                                // shl ax, 1
            B(0x02); B(0x06); W(ZA(r));                      // add al, [r]
            B(0x24); B(0x7F);                                // and al, 7Fh
            B(0x8A); B(0x26); W(ZA(r));                      // mov ah, [r]
            B(0x80); B(0xE4); B(0x80);                       // and ah, 80h
            B(0x08); B(0xE0);                                // or al, ah
            B(0xA2); W(ZA(r));                               // mov [r], al
            B(0x58);                                         // pop ax
            B(0x6B); B(0xF6); B(21);                         // imul si, si, 21
            B(0x29); B(0x36); W(SA(cycles));                 // sub [cycles], si
            fkind = K_AH; hl_es = 0;
            B(0xF6); B(0xC4); B(0x40);                       // test ah, 40h (match?)
            uint8_t *fin1 = jcc8(0x75);                      // jnz fin
            B(0x85); B(0xC9);                                // test cx, cx (BC == 0?)
            uint8_t *fin2 = jcc8(0x74);                      // jz fin
            exit_const(I->pc, 0);                            // more to scan
            land8(fin1); land8(fin2);
            B(0x83); B(0x06); W(SA(cycles)); B(5);           // add word [cycles], 5 (last: 16)
            exit_const(I->pc + 2, 0);
            if (mc_near) {
                uint16_t rel = (uint16_t) (o - (mc_near + 2));
                mc_near[0] = (uint8_t) rel;
                mc_near[1] = (uint8_t) (rel >> 8);
                B(0xC7); B(0x06); W(SA(val)); W(1);
                B(0xC7); B(0x06); W(SA(arg)); W(I->pc);
                helper(DRC_H_STEP);
                fkind = K_AH;
                exit_const(I->pc + 2, 0);
            }
            return 1;
        }
        case 0xB0: case 0xB8: {   // LDIR / LDDR (the LDI routine, up to 64 per turn)
            materialize();
            B(0x89); B(0xCF);                                // mov di, cx
            B(0x4F);                                         // dec di
            B(0x83); B(0xFF); B(63);                         // cmp di, 63
            B(0x72); B(0x03); B(0xBF); W(63);                // jb +3; mov di, 63
            B(0x47);                                         // inc di (BC = 0: 64)
            B(0x57);                                         // push di (k)
            B(0xBE); W(I->pc);                               // mov si, pc
            call_near(op == 0xB0 ? env->ldi_off : env->ldi_off + DRC_LDD_DELTA);
            B(0x5E);                                         // pop si (k)
            uint8_t *slow = jcc8(0x72);                      // jc slow
            B(0x6B); B(0xF6); B(21);                         // imul si, si, 21
            B(0x29); B(0x36); W(SA(cycles));                 // sub [cycles], si
            fkind = K_AH;
            B(0x85); B(0xC9);                                // test cx, cx
            uint8_t *fin = jcc8(0x74);                       // jz fin
            exit_const(I->pc, 0);                            // more to copy
            land8(fin);
            B(0x83); B(0x06); W(SA(cycles)); B(5);           // add [cycles], 5 (the last: 16)
            exit_const(I->pc + 2, 0);
            // destination outside work RAM: the ones done, then the rest
            // with the interpreter
            land8(slow);
            // (val is a byte, the one after it the low byte of arg, where
            // the routine has put an address: read as a word, the cycles
            // were off by 21 * 256 times that byte, up or down: a game
            // lost or gained most of a frame at every such LDIR)
            B(0x8B); B(0x3E); W(SA(val));                    // mov di, [val]
            B(0x81); B(0xE7); W(0x00FF);                     // and di, FFh (the ones left)
            B(0x29); B(0xFE);                                // sub si, di (done)
            B(0x6B); B(0xF6); B(21);                         // imul si, si, 21
            B(0xC1); B(0xE7); B(0x04);                       // shl di, 4
            B(0x01); B(0xFE);                                // add si, di (undo the routine's)
            B(0x29); B(0x36); W(SA(cycles));                 // sub [cycles], si
            B(0xC7); B(0x06); W(SA(val)); W(1);              // val = 1
            B(0xC7); B(0x06); W(SA(arg)); W(I->pc);          // arg = pc
            helper(DRC_H_STEP);
            fkind = K_AH;
            // (the step is not one turn: the interpreter goes on until
            // the instruction is over, BC = 0. The block went back to the
            // instruction, which found BC = 0 and copied 64 KiB more,
            // through all of the memory: any LDIR or LDDR to the
            // cartridge RAM or to ROM, in all three builds up to patch
            // 143 (sgswan's The Castle fills its cartridge RAM this way,
            // and stopped for a third of a minute with its memory
            // overwritten: how it was found). mkldirtest.py)
#ifdef GGSWAN_MSX
            // (msxswan: the step stops when the run's cycles are over, as
            // the interpreter does between turns: on at z80.pc, which is
            // the instruction again if it is not over. The low 56 KiB of
            // RAM are not work RAM here, so this path is a common one,
            // and the whole of a long one at once ran past the 16-bit
            // count of the cycles)
            B(0x8B); B(0x36); W(ZA(pc));                     // mov si, [z80.pc]
            exit_reg(X_SI, 0);
#else
            exit_const(I->pc + 2, 0);
#endif
            return 1;
        }
        case 0xB3: {   // OTIR (the OUTI routine, up to 64 per turn)
            // (also OUTI / JR NZ or JP NZ back to it, see decode: up to
            // 32 per turn, their cycles in nn and d)
            uint8_t pairs = I->len == 11;                    // (OUTI / PUSH BC / POP BC twice / JP NZ)
            uint8_t most = I->len == 2 || pairs ? 64 : 32;
            materialize();
            if (pairs) {
                // B odd (the loop would go round past zero), or the bytes
                // to send reach the word the PUSH BCs write (65 bytes from
                // HL, in the work RAM or its mirror: they would be read
                // before they are written): this OUTI by the interpreter,
                // and on at the PUSH BC after it, where the instructions
                // are translated one by one
                uint8_t es0 = hl_es;
                B(0x89); B(0xEE);                            // mov si, bp
                B(0x29); B(0xDE);                            // sub si, bx
                B(0x4E);                                     // dec si (SP - 1 - HL)
                B(0x81); B(0xE6); W(0x1FFF);                 // and si, 1FFFh
                B(0x83); B(0xFE); B(most + 1);               // cmp si, 65
                uint8_t *near_sp = jcc8(0x72);               // jb slow
                B(0xF6); B(0xC5); B(0x01);                   // test ch, 1
                uint8_t *even = jcc8(0x74);                  // jz even
                land8(near_sp);
                B(0xC7); B(0x06); W(SA(arg)); W(I->pc);
                B(0xC6); B(0x06); W(SA(val)); B(1);
                helper(DRC_H_STEP);
                exit_const(I->pc + 2, 0);
                land8(even);
                hl_es = es0;
            }
            B(0x89); B(0xCF);                                // mov di, cx
            B(0xC1); B(0xEF); B(0x08);                       // shr di, 8 (B)
            B(0x4F);                                         // dec di
            B(0x83); B(0xFF); B(most - 1);                   // cmp di, 63
            B(0x72); B(0x03); B(0xBF); W(most - 1);          // jb +3; mov di, 63
            B(0x47);                                         // inc di (B = 0: 64)
            if (I->len != 2) {
                // the loop: no more turns than the cycles left pay for
                // (cycles / 32 + 1, their 28 or 26 each: it ends less
                // than a turn past them, as the block for each turn did;
                // an interrupt is taken where it was)
                B(0x8B); B(0x36); W(SA(cycles));             // mov si, [cycles]
                if (cyc) { B(0x81); B(0xEE); W(cyc); }       // sub si, the block's so far
                uint8_t *all = 0;
                if (pairs) {
                    // (the pairs the cycles left pay for, 84 each: times
                    // 3 / 256, never more than there are - the turn ends
                    // with cycles left then and the loop comes back - and
                    // one more. Enough for the 64 bytes: no limit, and the
                    // product stays in 16 bits - the lines of the vertical
                    // blank are given all at once, 16,000 cycles)
                    B(0x81); B(0xFE); W(64 * 42);            // cmp si, 2688
                    all = jcc8(0x7D);                        // jge all
                    B(0x6B); B(0xF6); B(0x03);               // imul si, si, 3
                    B(0xC1); B(0xFE); B(0x08);               // sar si, 8
                } else {
                    B(0xC1); B(0xFE); B(0x05);               // sar si, 5
                }
                B(0x46);                                     // inc si
                B(0x83); B(0xFE); B(0x01);                   // cmp si, 1
                B(0x7D); B(0x03); B(0xBE); W(1);             // jge +3; mov si, 1
                if (pairs) { B(0xD1); B(0xE6); }             // shl si, 1 (bytes)
                B(0x39); B(0xF7);                            // cmp di, si
                B(0x76); B(0x02); B(0x89); B(0xF7);          // jbe +2; mov di, si
                land8(all);
            }
            B(0x57);                                         // push di (k)
            B(0xBE); W(I->pc);                               // mov si, pc
            call_near(env->outi_off);
            run_flags(DRC_H_OUTI_RUN, 1);
            B(0x5E);                                         // pop si (k)
            B(0x6B); B(0xF6); B((uint8_t) I->nn);            // imul si, si, 21
            B(0x29); B(0x36); W(SA(cycles));                 // sub [cycles], si
            fkind = K_AH; hl_es = 0;
            if (pairs) {
                // PUSH BC / POP BC after the last OUTI: BC under the stack
                bp_add(-2);
                stack_write(r16x[0], 0);
                bp_add(2);
            }
            B(0x84); B(0xED);                                // test ch, ch
            uint8_t *fin = jcc8(0x74);                       // jz fin
            exit_const(I->pc, 0);                            // more to send
            land8(fin);
            if (I->d) {
                B(0x83); B(0x06); W(SA(cycles)); B((uint8_t) I->d);   // add [cycles], 5 (the last: 16)
            }
            exit_const(I->pc + I->len, 0);
            return 1;
        }
        case 0xA3: case 0xAB: {   // a run of OUTI / OUTD (routine in the stubs)
            clobber(0);
            uint8_t *ntw = 0;
            if (op == 0xA3 && I->count == 2 && env->ntw_off) {
                // two: a name table entry, most often (its own routine)
                call_near(env->ntw_off);
                ntw = jcc8(0x73);                            // jnc done
            }
            B(0xBF); W(I->count);                            // mov di, k
            B(0xBE); W(I->pc);                               // mov si, pc
            call_near(op != 0xA3 ? env->outi_off + DRC_OUTD_DELTA
                : I->count == 1 && env->outi1_off ? env->outi1_off : env->outi_off);
            land8(ntw);   // (CF = 0, as from the run routine)
            run_flags(op == 0xA3 ? DRC_H_OUTI_RUN : DRC_H_OUTD_RUN, live_out[i] & FALL);
            fkind = K_AH; hl_es = 0;
            cyc += 16 * I->count;
            return 1;
        }
        case 0x43: case 0x53: case 0x73: {   // LD (nn),rr
            uint8_t xr = r16x[(op >> 4) & 3];
            if (FLAT) {
                flat_write16(I->nn, xr, live);
                cyc += 20;
                return 1;
            }
            if ((uint16_t) (I->nn - ENV_RAM_BASE) < ENV_RAM_WIN
                && (I->nn & ENV_RAM_MASK) < ENV_RAM_MASK) {
                B(0x89); B(0x06 | (xr << 3)); W((uint16_t) ((I->nn & ENV_RAM_MASK) + ENV_RAM_IRAM));
                cyc += 20;
                return 1;
            }
#if !defined(GGSWAN_MSX) && !defined(GGSWAN_COLECO) && !defined(GGSWAN_SG1000)
            if (I->term == T_END_AFTER && (xr == X_CX || xr == X_DX)) {
                // (the mapper's registers: decode. R first, as the
                // interpreter left it - its two opcode fetches, bit 7
                // kept: Batman & Robin draws its random numbers from R,
                // and translated code counts R nowhere else - then the low
                // byte and the high one: CL and CH, or DL and DH)
                clobber(live);
                B(0x50);                                  // push ax
                B(0xA0); W(ZA(r));                        // mov al, [r]
                B(0x88); B(0xC4);                         // mov ah, al
                B(0x80); B(0xE4); B(0x80);                // and ah, 80h
                B(0x04); B(0x02);                         // add al, 2
                B(0x24); B(0x7F);                         // and al, 7Fh
                B(0x08); B(0xE0);                         // or al, ah
                B(0xA2); W(ZA(r));                        // mov [r], al
                B(0x58);                                  // pop ax
                write_const(I->nn, xr, live);
                write_const((uint16_t) (I->nn + 1), (uint8_t) (xr + 4), live);
                cyc += 20;
                force_nolink = !(map_write_safe(I->nn) && map_write_safe((uint16_t) (I->nn + 1)));
                exit_const(next, 0);
                return 1;
            }
#endif
            return 0;
        }
        case 0x4B: case 0x5B: case 0x7B: {   // LD rr,(nn)
            read_const16(I->nn, r16x[(op >> 4) & 3]);
            if (op == 0x6B) hl_es = 0;
            cyc += 20;
            if (op == 0x7B) sp_loaded_exit(next, 0);
            return 1;
        }
        }
        return 0;
    }

    if (I->pre == 0xDD || I->pre == 0xFD) {
        uint16_t ixa = I->pre == 0xDD ? ZA(ixl) : ZA(iyl);
        if (I->cb) {
            uint8_t b = (op >> 3) & 7;
            if (op < 0x40) {
                // RLC..SRL (IX+d): RAM directly, anything else with the
                // interpreter (as SET/RES b,(IX+d))
                materialize();
                ix_addr(I->pre, I->d);
                uint8_t *j2, *j1 = mem_check(X_SI, &j2);
                if (!RAM_LINEAR) { B(0x81); B(0xE6); W(ENV_RAM_MASK); }
                mem_rot(op >> 3, 4, RAM_LINEAR ? (uint16_t) env->ram_delta : ENV_RAM_IRAM);
                B(0x83); B(0x2E); W(SA(cycles)); B(23);
#if defined(GGSWAN_MSX) && defined(MSX_LOW_RAM_NATIVE)
                if (!env->no_fast) {
                    uint8_t *jd = jcc8(0xEB);            // jmp done
                    land8(j1); land8(j2);
                    msx_low_rot(op >> 3, X_SI, 4, 23, &j1, &j2);
                    uint8_t *jd2 = jcc8(0xEB);
                    if (!step_cold(j1, j2, I->pc)) {
                        uint8_t *j3 = jcc8(0xEB);
                        land8(j1); land8(j2);
                        B(0xC7); B(0x06); W(SA(arg)); W(I->pc);
                        B(0xC6); B(0x06); W(SA(val)); B(1);
                        helper(DRC_H_STEP);
                        land8(j3);
                    }
                    land8(jd); land8(jd2);
                    fkind = K_AH;
                    return 1;
                }
#endif
                if (!step_cold(j1, j2, I->pc)) {
                    uint8_t *j3 = jcc8(0xEB);
                    land8(j1); land8(j2);
                    B(0xC7); B(0x06); W(SA(arg)); W(I->pc);
                    B(0xC6); B(0x06); W(SA(val)); B(1);
                    helper(DRC_H_STEP);
                    land8(j3);
                }
                fkind = K_AH;
                return 1;
            }
            if (op < 0x80) {   // BIT b,(IX+d)
                uint8_t z_only = !env->no_fast && !(live_out[i] & (FALL & ~FZ));
                if (z_only) {
                    clobber(0);
                } else {
                    need_ah(live);
                    B(0x80); B(0xE4); B(0x01);               // and ah, 1
                    B(0x80); B(0xCC); B(0x10);               // or ah, 10h
                }
                if (env->no_fast || FLAT) {
                    ix_addr(I->pre, I->d);
                    seg_si(0);
                    B(0x26); B(0xF6); B(0x04); B(1 << b);
                } else if (!RAM_LINEAR && !cold_off) {
                    uint8_t *j = ix_ram_masked(I->pre, I->d, 0, 0x73);
                    B(0x81); B(0xE7); W(ENV_RAM_MASK);
                    B(0xF6); B(0x85); W(ENV_RAM_IRAM); B(1 << b);
                    cold_add(j, here(), COLD_IX_BIT, b, 0, 0, 0);
                } else if (!RAM_LINEAR) {
                    uint8_t *f = ix_ram_masked(I->pre, I->d, 0, 0x72);
                    ix_far(0);
                    B(0x26); B(0xF6); B(0x04); B(1 << b);
                    B(0x07);
                    uint8_t *done = jcc8(0xEB);
                    land8(f);
                    B(0x81); B(0xE7); W(ENV_RAM_MASK);
                    B(0xF6); B(0x85); W(ENV_RAM_IRAM); B(1 << b);
                    land8(done);
                } else if (!cold_off) {
                    uint8_t *j = ix_ram_cold(I->pre, 0, I->d);
                    B(0xF6); B(0x84); W((uint16_t) (I->d + (int16_t) env->ram_delta)); B(1 << b);
                    cold_add(j, here(), COLD_IX_BIT, b, 0, I->d, 0);
                } else {
                    uint8_t *f = ix_ram(I->pre, 0, I->d);
                    ix_far(I->d);
                    B(0x26); B(0xF6); B(0x04); B(1 << b);    // test byte es:[si], mask
                    B(0x07);                                 // pop es
                    uint8_t *done = jcc8(0xEB);
                    land8(f);
                    FLAT_ES(); B(0xF6); B(0x84); W((uint16_t) (I->d + (int16_t) env->ram_delta)); B(1 << b);
                    land8(done);
                }
                if (z_only) {
                    fkind = K_OR; cf_valid = 0;
                    cyc += 20;
                    return 1;
                }
                if (b == 7) {
                    B(0x75); B(0x05); B(0x80); B(0xCC); B(0x44); B(0xEB); B(0x03);
                    B(0x80); B(0xCC); B(0x80);
                } else {
                    B(0x75); B(0x03); B(0x80); B(0xCC); B(0x44);
                }
                fkind = K_AH;
                cyc += 20;
                return 1;
            }
            // SET/RES b,(IX+d)
            uint8_t set = op >= 0xC0;
            uint8_t imm = set ? (1 << b) : (uint8_t) ~(1 << b);
            materialize();
            ix_addr(I->pre, I->d);
            uint8_t *j2, *j1 = mem_check(X_SI, &j2);
            if (!RAM_LINEAR) { B(0x81); B(0xE6); W(ENV_RAM_MASK); }
            uint16_t rdisp = RAM_LINEAR ? (uint16_t) env->ram_delta : ENV_RAM_IRAM;
            FLAT_ES(); B(0x80); B(0x84 | (set ? 0x08 : 0x20)); W(rdisp); B(imm);
            B(0x83); B(0x2E); W(SA(cycles)); B(23);
            if (!step_cold(j1, j2, I->pc)) {
                uint8_t *j3 = jcc8(0xEB);
                land8(j1); land8(j2);
                B(0xC7); B(0x06); W(SA(arg)); W(I->pc);
                B(0xC6); B(0x06); W(SA(val)); B(1);
                helper(DRC_H_STEP);
                land8(j3);
            }
            return 1;
        }
        switch (op) {
        case 0x21: B(0xC7); B(0x06); W(ixa); W(I->nn); cyc += 14; return 1;
        case 0x2A: read_const16(I->nn, X_SI); B(0x89); B(0x36); W(ixa); cyc += 20; return 1;
        case 0x22:
            if (FLAT) {
                clobber(live);
                B(0x8B); B(0x36); W(ixa);
                flat_write16(I->nn, X_SI, 0);
                cyc += 20;
                return 1;
            }
            if ((uint16_t) (I->nn - ENV_RAM_BASE) < ENV_RAM_WIN
                && (I->nn & ENV_RAM_MASK) < ENV_RAM_MASK) {
                B(0x8B); B(0x36); W(ixa);
                B(0x89); B(0x36); W((uint16_t) ((I->nn & ENV_RAM_MASK) + ENV_RAM_IRAM));
                cyc += 20;
                return 1;
            }
            return 0;
        case 0x23: case 0x2B:
            clobber(live);
            B(0xFF); B(op == 0x23 ? 0x06 : 0x0E); W(ixa);   // inc/dec word [ix]
            cyc += 10;
            return 1;
        case 0xE5:   // PUSH IX
            if (!RAM_LINEAR) clobber(live);
            B(0x8B); B(0x36); W(ixa);
            bp_add(-2);
            stack_write(X_SI, 0);
            cyc += 15;
            return 1;
        case 0xE1:   // POP IX
            if (!RAM_LINEAR || ANY_SP) clobber(live);
            stack_read(X_SI);
            bp_add(2);
            B(0x89); B(0x36); W(ixa);
            cyc += 14;
            return 1;
        case 0xE3:   // EX (SP),IX
            if (!RAM_LINEAR) clobber(live);
            B(0x8B); B(0x36); W(ixa);
            stack_xchg(X_SI);
            B(0x89); B(0x36); W(ixa);
            cyc += 23;
            return 1;
        case 0xF9: B(0x8B); B(0x2E); W(ixa); cyc += 10; sp_loaded_exit(next, 0); return 1;   // LD SP,IX
        case 0xE9:   // JP (IX)
            B(0x8B); B(0x36); W(ixa);
            cyc += 8;
            exit_reg(X_SI, 0);
            return 1;
        case 0x09: case 0x19: case 0x29: case 0x39: {   // ADD IX,rr
            uint8_t rr = (op >> 4) & 3;
            if (!env->no_fast && !(live_out[i] & (FS | FZ | FP | FH | FN))) {
                // only C read afterwards: in place (Gemini)
                clobber(0);
                if (rr == 2) { B(0xD1); B(0x26); W(ixa); }                // shl word [ix], 1
                else { B(0x01); B(0x06 | (r16x[rr] << 3)); W(ixa); }      // add [ix], rr
                fkind = K_CARRY; cf_valid = 1;
                cyc += 15;
                return 1;
            }
            uint8_t hl = (live_out[i] & FH) != 0;        // (H read afterwards)
            need_ah(live);
            B(0x8B); B(0x3E); W(ixa);                    // mov di, [ix]
            B(0x80); B(0xE4); B(0xC4);                   // and ah, C4h
            if (hl) { B(0x89); B(0xFE); }                // mov si, di
            if (rr == 2) { B(0x01); B(0xFF); }           // add di, di
            else { B(0x01); B(0xC7 | (r16x[rr] << 3)); } // add di, rr
            B(0x80); B(0xD4); B(0x00);                   // adc ah, 0
            if (hl) {
                if (rr == 2) {
                    B(0xF7); B(0xC6); W(0x0800);         // test si, 0800h
                } else {
                    B(0x31); B(0xC6 | (r16x[rr] << 3));  // xor si, rr
                    B(0x31); B(0xFE);                    // xor si, di
                    B(0xF7); B(0xC6); W(0x1000);
                }
                B(0x74); B(0x03); B(0x80); B(0xCC); B(0x10);
            }
            B(0x89); B(0x3E); W(ixa);
            fkind = K_AH;
            cyc += 15;
            return 1;
        }
        case 0x34: case 0x35: {   // INC/DEC (IX+d): work RAM directly
            uint8_t dec = op == 0x35;
            materialize();
            ix_addr(I->pre, I->d);
            uint8_t *j2, *j1 = mem_check(X_SI, &j2);
            if (!RAM_LINEAR) { B(0x81); B(0xE6); W(ENV_RAM_MASK); }
            B(0x9E);                                              // sahf
            uint16_t rdisp = RAM_LINEAR ? (uint16_t) env->ram_delta : ENV_RAM_IRAM;
            FLAT_ES(); B(0xFE); B(0x84 | (dec ? 0x08 : 0)); W(rdisp);   // inc/dec byte [si+d]
            fkind = dec ? K_DEC : K_INC; cf_valid = 1;
            materialize();
            B(0x83); B(0x2E); W(SA(cycles)); B(23);
            if (!step_cold(j1, j2, I->pc)) {
                uint8_t *j3 = jcc8(0xEB);
                land8(j1); land8(j2);
                B(0xC7); B(0x06); W(SA(arg)); W(I->pc);
                B(0xC6); B(0x06); W(SA(val)); B(1);
                helper(DRC_H_STEP);
                land8(j3);
            }
            fkind = K_AH;
            return 1;
        }
        case 0x36:   // LD (IX+d),n
            if (env->no_fast) {
                ix_addr(I->pre, I->d);
                write_byte(X_SI, 0xFF, I->nn, live);
            } else
                ix_write(I->pre, I->d, 0xFF, I->nn, live);
            cyc += 19;
            return 1;
        }
        if (op >= 0x70 && op <= 0x77) {   // LD (IX+d),r
            if (env->no_fast) {
                ix_addr(I->pre, I->d);
                write_byte(X_SI, r8x[op & 7], 0, live);
            } else
                ix_write(I->pre, I->d, r8x[op & 7], 0, live);
            cyc += 19;
            return 1;
        }
        if ((op & 7) == 6 && op >= 0x46 && op <= 0x7E) {   // LD r,(IX+d)
            uint8_t dst = r8x[(op >> 3) & 7];
            if (env->no_fast || FLAT) {
                ix_addr(I->pre, I->d);
                seg_si(live);
                B(0x26); B(0x8A); B(0x04 | (dst << 3));
            } else if (!RAM_LINEAR && !cold_off) {
                uint8_t *j = ix_ram_masked(I->pre, I->d, live, 0x73);
                B(0x81); B(0xE7); W(ENV_RAM_MASK);
                B(0x8A); B(0x85 | (dst << 3)); W(ENV_RAM_IRAM);
                cold_add(j, here(), COLD_IX_LD, dst, 0, 0, 0);
            } else if (!RAM_LINEAR) {
                uint8_t *f = ix_ram_masked(I->pre, I->d, live, 0x72);
                ix_far(0);
                B(0x26); B(0x8A); B(0x04 | (dst << 3));
                B(0x07);
                uint8_t *done = jcc8(0xEB);
                land8(f);
                B(0x81); B(0xE7); W(ENV_RAM_MASK);
                B(0x8A); B(0x85 | (dst << 3)); W(ENV_RAM_IRAM);
                land8(done);
            } else if (!cold_off) {
                uint8_t *j = ix_ram_cold(I->pre, live, I->d);
                B(0x8A); B(0x84 | (dst << 3)); W((uint16_t) (I->d + (int16_t) env->ram_delta));
                cold_add(j, here(), COLD_IX_LD, dst, 0, I->d, 0);
            } else {
                uint8_t *f = ix_ram(I->pre, live, I->d);
                ix_far(I->d);
                B(0x26); B(0x8A); B(0x04 | (dst << 3));      // mov r, es:[si]
                B(0x07);                                     // pop es
                uint8_t *done = jcc8(0xEB);
                land8(f);
                FLAT_ES(); B(0x8A); B(0x84 | (dst << 3)); W((uint16_t) (I->d + (int16_t) env->ram_delta));
                land8(done);
            }
            if (dst == X_BX || dst == 7) hl_es = 0;
            cyc += 19;
            return 1;
        }
        {
            // IXH/IXL (decode): the byte in z80_t (ixh after ixl)
            uint8_t x2 = op >> 6, y2 = (op >> 3) & 7, z2 = op & 7;
            uint8_t hy = y2 == 4 || y2 == 5, hz = z2 == 4 || z2 == 5;
            if (x2 == 1 && (hy || hz) && !(hy && hz) && y2 != 6 && z2 != 6) {
                if (hz) {   // LD r,IXh
                    B(0x8A); B(0x06 | (r8x[y2] << 3)); W(ixa + (z2 == 4));
                } else {    // LD IXh,r
                    B(0x88); B(0x06 | (r8x[z2] << 3)); W(ixa + (y2 == 4));
                }
                cyc += 8;
                return 1;
            }
            if (x2 == 2 && hz) {   // ALU A,IXh
                if (y2 == 1 || y2 == 3) need_cf();
                B(alu_x86[y2] + 2); B(0x06); W(ixa + (z2 == 4));
                alu_done(y2);
                cyc += 8;
                return 1;
            }
            if (x2 == 0 && hy && z2 == 6) {   // LD IXh,n
                B(0xC6); B(0x06); W(ixa + (y2 == 4)); B((uint8_t) I->nn);   // mov byte [ixh], n
                cyc += 11;
                return 1;
            }
            if (x2 == 0 && hy && (z2 == 4 || z2 == 5)) {   // INC IXh, DEC IXh
                uint8_t dec = z2 == 5;
                inc_dec_flags(dec, live_out[i] & FC);
                B(0xFE); B(dec ? 0x0E : 0x06); W(ixa + (y2 == 4));   // inc/dec byte [ixh]
                fkind = dec ? K_DEC : K_INC;
                cyc += 8;
                return 1;
            }
        }
        if (op >= 0x86 && op <= 0xBE) {   // ALU A,(IX+d)
            uint8_t y = (op >> 3) & 7;
            if (env->no_fast || FLAT) {
                ix_addr(I->pre, I->d);
                seg_si(live);
                if (y == 1 || y == 3) need_cf();
                B(0x26); B(alu_x86[y] + 2); B(0x04);
            } else if (!RAM_LINEAR && !cold_off) {
                uint8_t *j = ix_ram_masked(I->pre, I->d, live, 0x73);
                B(0x81); B(0xE7); W(ENV_RAM_MASK);
                if (y == 1 || y == 3) need_cf();
                B(alu_x86[y] + 2); B(0x85); W(ENV_RAM_IRAM);
                cold_add(j, here(), COLD_IX_ALU, y, 0, 0, 0);
            } else if (!RAM_LINEAR) {
                uint8_t *f = ix_ram_masked(I->pre, I->d, live, 0x72);
                ix_far(0);
                if (y == 1 || y == 3) need_cf();
                B(0x26); B(alu_x86[y] + 2); B(0x04);
                B(0x07);
                uint8_t *done = jcc8(0xEB);
                land8(f);
                B(0x81); B(0xE7); W(ENV_RAM_MASK);
                if (y == 1 || y == 3) need_cf();
                B(alu_x86[y] + 2); B(0x85); W(ENV_RAM_IRAM);
                land8(done);
            } else if (!cold_off) {
                uint8_t *j = ix_ram_cold(I->pre, live, I->d);
                if (y == 1 || y == 3) need_cf();
                B(alu_x86[y] + 2); B(0x84); W((uint16_t) (I->d + (int16_t) env->ram_delta));
                cold_add(j, here(), COLD_IX_ALU, y, 0, I->d, 0);
            } else {
                // (POP ES and the jump leave the operation's flags alone)
                uint8_t *f = ix_ram(I->pre, live, I->d);
                ix_far(I->d);
                if (y == 1 || y == 3) need_cf();
                B(0x26); B(alu_x86[y] + 2); B(0x04);         // op al, es:[si]
                B(0x07);                                     // pop es
                uint8_t *done = jcc8(0xEB);
                land8(f);
                if (y == 1 || y == 3) need_cf();
                FLAT_ES(); B(alu_x86[y] + 2); B(0x84); W((uint16_t) (I->d + (int16_t) env->ram_delta));
                land8(done);
            }
            alu_done(y);
            cyc += 19;
            return 1;
        }
        return 0;
    }

unprefixed:;
    uint8_t x = op >> 6, y = (op >> 3) & 7, z = op & 7;
    switch (x) {
    case 1: {   // LD r,r'
        if (z == 6) {
            seg_hl(live);
            B(0x26); B(0x8A); B(0x07 | (r8x[y] << 3));
            if (y == 4) hl_es = 0;   // (L: the same slot)
            cyc += 7;
        } else if (y == 6) {
            write_byte(X_BX, r8x[z], 0, live);
            cyc += 7;
        } else {
            if (y != z) { B(0x8A); B(0xC0 | (r8x[y] << 3) | r8x[z]); }
            if (y == 4) hl_es = 0;   // (L: the same slot)
            cyc += 4;
        }
        return 1;
    }
    case 2:   // ALU A,r
        if (z == 6) {
            seg_hl(live);
            if (y == 1 || y == 3) need_cf();
            B(0x26); B(alu_x86[y] + 2); B(0x07);
            cyc += 7;
        } else {
            if (y == 1 || y == 3) need_cf();
            B(alu_x86[y] + 2); B(0xC0 | r8x[z]);
            cyc += 4;
        }
        alu_done(y);
        return 1;
    case 0:
        switch (z) {
        case 0:
            if (y == 0) { cyc += 4; return 1; }
            if (y == 1) {   // EX AF,AF'
                materialize();
                // (three MOVs: 3 cycles, XCHG with memory takes 5)
                B(0x8B); B(0x36); W(ZA(a_));         // mov si, [af']
                B(0xA3); W(ZA(a_));                  // mov [af'], ax
                B(0x89); B(0xF0);                    // mov ax, si
                cyc += 4;
                return 1;
            }
            {
                uint16_t target = next + (int8_t) I->nn;
                if (y == 2 && I->nn == 0xFE && !env->no_fast) {
                    /*
                     * DJNZ $: a delay of B steps (Sailor Moon S times its
                     * voice samples with it, ~570 a frame): in one go,
                     * 13 (B - 1) + 8 cycles, B = 0 (B = 0 at the start:
                     * 256 steps), the flags as they were
                     */
                    clobber(live);
                    B(0x89); B(0xCE);                    // mov si, cx
                    B(0xC1); B(0xEE); B(0x08);           // shr si, 8 (B)
                    B(0x4E);                             // dec si
                    B(0x81); B(0xE6); W(0x00FF);         // and si, FFh (B - 1, 0: 255)
                    B(0x6B); B(0xF6); B(13);             // imul si, si, 13
                    B(0x29); B(0x36); W(SA(cycles));     // sub [cycles], si
                    B(0xB5); B(0x00);                    // mov ch, 0
                    cf_valid = 0;
                    exit_const(next, 8);
                    return 1;
                }
                if (y == 2) {   // DJNZ
                    clobber(live);
                    B(0xFE); B(0xCD);            // dec ch
                    uint8_t *j = jcc8(0x74);     // jz: not taken
                    branch_to(target, 13);
                    land8(j);
                    exit_const(next, 8);
                    return 1;
                }
#ifdef GGSWAN_SF7000
                if (y == 3 && I->tmpl) {
                    // JR e, e as the memory has it now (I->tmpl): the
                    // address after it and e, signed
                    materialize();
                    B(0x26); B(0x8B); B(0x36); W((uint16_t) (I->pc + 1));     // mov si, es:[pc + 1]
                    B(0x81); B(0xE6); W(0x00FF);                               // and si, 00FFh
                    B(0x81); B(0xF6); W(0x0080);                               // xor si, 0080h
                    B(0x81); B(0xC6); W((uint16_t) (I->pc + 2 - 0x80));        // add si, pc + 2 - 80h
                    exit_reg(X_SI, 12);
                    return 1;
                }
#endif
                if (y == 3) { branch_to(target, 12); return 1; }   // JR
                if (target == block_pc) {
                    // a loop: going on (the common case) falls through
                    uint8_t *j = jcond((y - 4) ^ 1);
                    uint8_t save_kind = fkind;
                    branch_to(target, 12);
                    land8(j);
                    fkind = save_kind;
                    exit_const(next, 7);
                    return 1;
                }
                uint8_t *j = jcond(y - 4);
                // not taken
                uint8_t save_kind = fkind;
                exit_const(next, 7);
                land8(j);
                fkind = save_kind;
                branch_to(target, 12);
                return 1;
            }
        case 1:
            if (y & 1) {   // ADD HL,rr
                uint8_t rr = y >> 1;
                hl_es = 0;
                if (!(live_out[i] & (FS | FZ | FP | FH | FN))) {
                    clobber(0);
                    B(0x01); B(0xC3 | (r16x[rr] << 3));   // add bx, rr
                    fkind = K_ADD; cf_valid = 1;
                    cyc += 11;
                    return 1;
                }
                uint8_t hl = (live_out[i] & FH) != 0;      // (H read afterwards)
                need_ah(live);
                B(0x80); B(0xE4); B(0xC4);
                if (hl) { B(0x89); B(0xDE); }              // mov si, bx
                B(0x01); B(0xC3 | (r16x[rr] << 3));        // add bx, rr
                B(0x80); B(0xD4); B(0x00);
                if (hl) {
                    if (rr == 2) {
                        B(0xF7); B(0xC6); W(0x0800);
                    } else {
                        B(0x31); B(0xC6 | (r16x[rr] << 3));
                        B(0x31); B(0xDE);
                        B(0xF7); B(0xC6); W(0x1000);
                    }
                    B(0x74); B(0x03); B(0x80); B(0xCC); B(0x10);
                }
                fkind = K_AH;
                cyc += 11;
                return 1;
            }
            B(0xB8 + r16x[y >> 1]); W(I->nn);   // LD rr,nn
            if (y == 4) hl_es = 0;
            cyc += 10;
            if (I->term == T_END_AFTER) sp_loaded_exit(next, 1);   // (SP out of the work RAM)
            return 1;
        case 2:
            switch (y) {
            case 0: case 2: {   // LD (BC),A / LD (DE),A
                B(0x89); B(y ? 0xD6 : 0xCE);   // mov si, dx / cx
                write_byte(X_SI, X_AX, 0, live);
                cyc += 7;
                return 1;
            }
            case 1: case 3: {   // LD A,(BC) / (DE)
                B(0x89); B(y == 3 ? 0xD6 : 0xCE);
                seg_si(live);
                B(0x26); B(0x8A); B(0x04);
                cyc += 7;
                return 1;
            }
            case 4:   // LD (nn),HL
                if (FLAT) {
                    flat_write16(I->nn, X_BX, live);
                } else if ((uint16_t) (I->nn - ENV_RAM_BASE) < ENV_RAM_WIN
                           && (I->nn & ENV_RAM_MASK) < ENV_RAM_MASK) {
                    B(0x89); B(0x1E); W((uint16_t) ((I->nn & ENV_RAM_MASK) + ENV_RAM_IRAM));
                } else {
                    write_const(I->nn, X_BX, live);
                    write_const((uint16_t) (I->nn + 1), 7, live);
                }
                cyc += 16;
                if (I->term == T_END_AFTER) {
                    force_nolink = !(map_write_safe(I->nn) && map_write_safe(I->nn + 1));
                    exit_const(next, 0);
                }
                return 1;
            case 5:   // LD HL,(nn)
                read_const16(I->nn, X_BX);
                hl_es = 0;
                cyc += 16;
                return 1;
            case 6:   // LD (nn),A
                write_const(I->nn, X_AX, live);
                cyc += 13;
                if (I->term == T_END_AFTER) { force_nolink = !map_write_safe(I->nn); exit_const(next, 0); }
                return 1;
            case 7:   // LD A,(nn)
                if (I->dyn) {
                    // (self-modifying code in RAM: the address as it is now)
                    FLAT_ES(); B(0x8B); B(0x36); W((uint16_t) (I->pc + 1 + env->ram_delta));   // mov si, [operand]
                    seg_si(live);
                    B(0x26); B(0x8A); B(0x04);                    // mov al, es:[si]
                } else
                    read_const(I->nn, X_AX);
                cyc += 13;
                return 1;
            }
            return 0;
        case 3: {   // INC/DEC rr
            uint8_t rr = y >> 1, dec = y & 1;
            uint8_t xr = r16x[rr];
            if (xr == X_BX || xr == X_BP) {
                B(0x8D); B(xr == X_BX ? 0x5F : 0x6E); B(dec ? 0xFF : 0x01);
                if (xr == X_BX) hl_es = (!dec && hl_es == 1 && !env->no_fast) ? 2 : 0;
            } else if (fkind != K_AH && live) {
                // keep the x86 flags: xchg, lea, xchg
                B(0x87); B(0xC3 | (xr << 3));
                B(0x8D); B(0x5F); B(dec ? 0xFF : 0x01);
                B(0x87); B(0xC3 | (xr << 3));
            } else {
                clobber(0);
                B((dec ? 0x48 : 0x40) + xr);
            }
            cyc += 6;
            return 1;
        }
        case 4: case 5: {   // INC/DEC r
            uint8_t dec = z == 5;
            if (y == 6) {
                // (HL): RAM directly, anything else with the interpreter
                materialize();
                uint8_t *j2, *j1 = mem_check(X_BX, &j2);
                if (!RAM_LINEAR) {
                    B(0x89); B(0xDE);
                    B(0x81); B(0xE6); W(ENV_RAM_MASK);
                }
                B(0x9E);                                              // sahf
                uint8_t rrm = RAM_LINEAR ? 0x87 : 0x84;
                uint16_t rdisp = RAM_LINEAR ? (uint16_t) env->ram_delta : ENV_RAM_IRAM;
                FLAT_ES(); B(0xFE); B(rrm | (dec ? 0x08 : 0)); W(rdisp);
                fkind = dec ? K_DEC : K_INC; cf_valid = 1;
                materialize();
                B(0x83); B(0x2E); W(SA(cycles)); B(11);
                if (!step_cold(j1, j2, I->pc)) {
                    uint8_t *j3 = jcc8(0xEB);
                    land8(j1); land8(j2);
                    B(0xC7); B(0x06); W(SA(arg)); W(I->pc);
                    B(0xC6); B(0x06); W(SA(val)); B(1);
                    helper(DRC_H_STEP);
                    land8(j3);
                }
                fkind = K_AH;
                return 1;
            }
            inc_dec_flags(dec, live_out[i] & FC);
            B(0xFE); B((dec ? 0xC8 : 0xC0) | r8x[y]);
            fkind = dec ? K_DEC : K_INC;
            if (y == 4) hl_es = 0;   // (L: the same slot)
            cyc += 4;
            return 1;
        }
        case 6:   // LD r,n
            if (y == 6) { write_byte(X_BX, 0xFF, I->nn, live); cyc += 10; return 1; }
            B(0xB0 + r8x[y]); B(I->nn);
            if (y == 4) hl_es = 0;   // (L: the same slot)
            cyc += 7;
            return 1;
        case 7:
            switch (y) {
            case 0: case 1: case 2: case 3: {
                static const uint8_t rot[4] = { 0xC0, 0xC8, 0xD0, 0xD8 };   // rol ror rcl rcr al
                if (!env->no_fast && !(live_out[i] & (FS | FZ | FP | FH | FN))) {
                    // only C is read after it: it stays in x86 CF
                    if (y >= 2) need_cf();
                    B(0xD0); B(rot[y]);
                    fkind = K_CARRY; cf_valid = 1;
                    cyc += 4;
                    return 1;
                }
                need_ah(live);
                B(0x80); B(0xE4); B(y >= 2 ? 0xC5 : 0xC4);
                B(0x9E);
                B(0xD0); B(rot[y]);
                B(0x9F);
                B(0x80); B(0xE4); B(0xD5);
                fkind = K_AH;
                cyc += 4;
                return 1;
            }
            case 4: {   // DAA
                /*
                 * As core/z80.c daa(): the correction (6 if H or the low
                 * digit > 9, 60h if C or A > 99h) added (N = 0) or taken
                 * off (N = 1); C as the correction's 60h; H: the low digit
                 * > 9 (adding), H and the low digit < 6 (taking off); S Z
                 * P of A; N kept. Checked on its 4096 inputs against the
                 * interpreter (patch 321). AX = AF in and out; SI, DI.
                 * Enduro Racer counts its time with it, interpreted 7
                 * times a frame before.
                 */
                static const uint8_t daa_x86[115] = {
                    0x89, 0xC6, 0x31, 0xFF, 0x88, 0xC4, 0x80, 0xE4, 0x0F, 0x80, 0xFC, 0x0A, 0x72, 0x08, 0x81, 0xCF,
                    0x00, 0x10, 0xB4, 0x06, 0xEB, 0x1D, 0x80, 0xFC, 0x06, 0xB4, 0x00, 0x73, 0x0E, 0xF7, 0xC6, 0x00,
                    0x10, 0x74, 0x10, 0x81, 0xCF, 0x00, 0x20, 0xB4, 0x06, 0xEB, 0x08, 0xF7, 0xC6, 0x00, 0x10, 0x74,
                    0x02, 0xB4, 0x06, 0xF7, 0xC6, 0x00, 0x01, 0x75, 0x04, 0x3C, 0x9A, 0x72, 0x07, 0x80, 0xCC, 0x60,
                    0x81, 0xCF, 0x00, 0x01, 0xF7, 0xC6, 0x00, 0x02, 0x75, 0x08, 0x00, 0xE0, 0x81, 0xE7, 0x00, 0x11,
                    0xEB, 0x10, 0x28, 0xE0, 0x81, 0xE7, 0x00, 0x21, 0xF7, 0xC7, 0x00, 0x20, 0x74, 0x04, 0x81, 0xF7,
                    0x00, 0x30, 0x08, 0xC0, 0x9F, 0x80, 0xE4, 0xC4, 0xF7, 0xC6, 0x00, 0x02, 0x74, 0x03, 0x80, 0xCC,
                    0x02, 0x09, 0xF8
                };
                need_ah(live);
                for (uint8_t k = 0; k < sizeof daa_x86; k++) B(daa_x86[k]);
                fkind = K_AH;
                cyc += 4;
                return 1;
            }
            case 5:   // CPL
                need_ah(live);
                B(0xF6); B(0xD0);
                B(0x80); B(0xCC); B(0x12);
                cyc += 4;
                return 1;
            case 6:   // SCF
                need_ah(live);
                B(0x80); B(0xE4); B(0xC4);
                B(0x80); B(0xCC); B(0x01);
                cyc += 4;
                return 1;
            case 7:   // CCF
                need_ah(live);
                B(0x80); B(0xE4); B(0xC5);
                B(0xF6); B(0xC4); B(0x01);
                B(0x74); B(0x03); B(0x80); B(0xCC); B(0x10);
                B(0x80); B(0xF4); B(0x01);
                cyc += 4;
                return 1;
            }
            return 0;
        }
        return 0;
    case 3:
        switch (z) {
        case 0: {   // RET cc
            uint8_t *j = jcond(y);
            uint8_t save_kind = fkind;
            exit_const(next, 5);
            land8(j);
            fkind = save_kind;
            if (!RAM_LINEAR) materialize();
            stack_read(X_SI);
            bp_add(2);
            exit_reg(X_SI, 11);
            return 1;
        }
        case 1:
            if (y == 1) {   // RET
                if (!RAM_LINEAR) materialize();
                stack_read(X_SI);
                bp_add(2);
                exit_reg(X_SI, 10);
                return 1;
            }
            if (y == 5) { exit_reg(X_BX, 4); return 1; }   // JP (HL)
            if (y == 3) {   // EXX
                // (MOVs: 9 cycles in all, three XCHGs with memory 15)
                B(0x8B); B(0x36); W(ZA(c_)); B(0x89); B(0x0E); W(ZA(c_)); B(0x89); B(0xF1);   // bc'
                B(0x8B); B(0x36); W(ZA(e_)); B(0x89); B(0x16); W(ZA(e_)); B(0x89); B(0xF2);   // de'
                B(0x8B); B(0x36); W(ZA(l_)); B(0x89); B(0x1E); W(ZA(l_)); B(0x89); B(0xF3);   // hl'
                hl_es = 0;
                cyc += 4;
                return 1;
            }
            if (y == 7) { B(0x89); B(0xDD); cyc += 6; sp_loaded_exit(next, 0); return 1; }   // LD SP,HL
            // POP
            if (y == 6) {
                stack_read(X_AX);
                B(0x86); B(0xC4);                      // xchg al, ah
                fkind = K_AH;
            } else {
                if (!RAM_LINEAR || ANY_SP) clobber(live);
                uint8_t xr = r16x[y >> 1];
                stack_read(xr);
                if (xr == X_BX) hl_es = 0;
            }
            bp_add(2);
            cyc += 10;
            return 1;
        case 2: {   // JP cc,nn
            if (I->nn == block_pc) {
                // a loop: going on (the common case) falls through
                uint8_t *j = jcond(y ^ 1);
                uint8_t save_kind = fkind;
                branch_to(I->nn, 10);
                land8(j);
                fkind = save_kind;
                exit_const(next, 10);
                return 1;
            }
            uint8_t *j = jcond(y);
            uint8_t save_kind = fkind;
            exit_const(next, 10);
            land8(j);
            fkind = save_kind;
            branch_to(I->nn, 10);
            return 1;
        }
        case 3:
            switch (y) {
            case 0: branch_to(I->nn, 10); return 1;   // JP nn
            case 2: {   // OUT (n),A
#if !defined(GGSWAN_MSX) && !defined(GGSWAN_COLECO) && !defined(GGSWAN_SG1000)
                // (ggswan, smsswan: a port with nothing behind it - z80_out,
                // gg.c: C0h-FFh; below 40h all but the Game Gear's 06h, the
                // stereo register, and the Master System's odd ones, its
                // I/O control - is its 11 cycles alone. Super Monaco GP
                // II's joypad routine has LD A,07h / OUT (DEh),A, a helper
                // every time, two or three a frame)
                if (!env->no_fast && (I->nn >= 0xC0
#ifdef GGSWAN_SMS
                                      || (I->nn < 0x40 && !(I->nn & 1))
#else
                                      || (I->nn < 0x40 && I->nn != 0x06)
#endif
                    )) {
                    cyc += 11;
                    return 1;
                }
#endif
#if defined(GGSWAN_ZX) && !defined(GGSWAN_HOST)
                if (!env->no_fast) {
                    // zxswan: an odd port is nothing; an even one the
                    // ULA (zx.c z80_out): the byte kept (zx.fe), and when
                    // the speaker's bit changed, its T-state in the
                    // frame's log (T / 4: zx_e2, the slice's end / 2,
                    // less the cycles left / 2 - drc_st.cycles: the
                    // slices are under 30000, drc_rt.c, so it is all
                    // that is left - at the block's start)
                    if (!(I->nn & 1)) {
                        clobber(live);
                        B(0x50);                                       // push ax
                        B(0x32); B(0x06); W((uint16_t) (uintptr_t) &zx.fe);   // xor al, [zx.fe]
                        B(0xA8); B(0x10);                              // test al, 10h
                        B(0x58);                                       // pop ax
                        B(0xA2); W((uint16_t) (uintptr_t) &zx.fe);     // mov [zx.fe], al
                        uint8_t *same = jcc8(0x74);                    // jz same
                        B(0x80); B(0x36); W((uint16_t) (uintptr_t) &zx.ear); B(1);   // xor byte [zx.ear], 1
                        B(0x8B); B(0x36); W((uint16_t) (uintptr_t) &zx.beep_n);      // mov si, [zx.beep_n]
                        B(0x81); B(0xFE); W(ZX_BEEP_MAX);              // cmp si, ZX_BEEP_MAX
                        uint8_t *full = jcc8(0x73);                    // jae full
                        B(0xFF); B(0x06); W((uint16_t) (uintptr_t) &zx.beep_n);      // inc word [zx.beep_n]
                        B(0xD1); B(0xE6);                              // shl si, 1
                        B(0x50);                                       // push ax
                        B(0xA1); W(SA(cycles));                        // mov ax, [cycles]
                        B(0xD1); B(0xF8);                              // sar ax, 1
                        B(0xF7); B(0xD8);                              // neg ax
                        B(0x03); B(0x06); W((uint16_t) (uintptr_t) &zx_e2);          // add ax, [zx_e2]
                        B(0xD1); B(0xE8);                              // shr ax, 1
                        B(0x89); B(0x84); W((uint16_t) (uintptr_t) zx.beep_t);       // mov [si + beep_t], ax
                        B(0x58);                                       // pop ax
                        land8(full);
                        land8(same);
                        hl_es = 0;
                    }
                    cyc += 11;
                    return 1;
                }
#endif
#ifdef GGSWAN_MSX
                if (!env->no_fast) {
                    if (I->nn == 0xA0) {
                        B(0xA2); W(SA(msx_psg_idx));     // mov [msx_psg_idx], al (flags untouched)
                        cyc += 11;
                        return 1;
                    }
                    if (I->nn == 0xAA) {
                        B(0xA2); W(SA(msx_ppi_c));       // mov [msx_ppi_c], al (flags untouched)
                        cyc += 11;
                        return 1;
                    }
#ifdef MSX_DRC_IO_FAST
                    if (I->nn == 0xA8) {
                        /* Same primary slot latch: no remap or helper required.
                         * Keep T_END_AFTER for changed values. */
                        clobber(live);
                        B(0x3A); B(0x06); W(SA(msx_ppi_a));
                        uint8_t *same = jcc8(0x74);
                        B(0xA2); W(SA(val));
                        B(0xC7); B(0x06); W(SA(arg)); W(0x00A8);
                        helper(DRC_H_OUT);
                        land8(same);
                        hl_es = 0;
                        cyc += 11;
                        return 1;
                    }
#endif
                    if (I->nn == 0xA1) {
                        clobber(live);
                        B(0x8B); B(0x36); W(SA(msx_psg_idx)); // mov si, [msx_psg_idx]
                        B(0x83); B(0xE6); B(0x0F);            // and si, 0Fh
                        // (R15, the joystick port's select: only its mirror,
                        // which IN A,(A2h) reads here, and map_pend bit 4:
                        // drc_map_sync gives it to C. C-BIOS's GTSTCK and
                        // GTTRIG write it each call: Super Bubble Bobble,
                        // some 80 helpers a frame)
                        B(0x83); B(0xFE); B(15);              // cmp si, 15
                        uint8_t *n15 = jcc8(0x75);            // jne n15
                        B(0xA2); W(SA(msx_psg_r15));          // mov [msx_psg_r15], al
                        B(0x80); B(0x0E); W(SA(map_pend)); B(0x10);   // or byte [map_pend], 10h
                        uint8_t *r15 = jcc8(0xEB);            // jmp skip
                        land8(n15);
                        B(0x83); B(0xFE); B(13);              // cmp si, 13 (R13, R14 via helper)
                        uint8_t *h1 = jcc8(0x73);             // jae do_helper
                        B(0x3A); B(0x84); W(SA(msx_psg_reg)); // cmp al, [si + msx_psg_reg]
                        uint8_t *skip = jcc8(0x74);           // je skip
                        land8(h1);
                        B(0xA2); W(SA(val));
                        B(0xC7); B(0x06); W(SA(arg)); W(0x00A1);
                        helper(DRC_H_OUT);
                        land8(skip);
                        land8(r15);
                        cyc += 11;
                        return 1;
                    }
                }
#endif
#ifdef GGSWAN_SMS
                // (smsswan: the even ports, 3E; the odd ones are 3F, kept)
                if (env->ctl_off && I->nn < 0x40 && !(I->nn & 1)) {
#else
                if (env->ctl_off && I->nn < 0x40 && I->nn != 0x06) {
#endif
                    cyc += 11;   // (ports 00-3F but 06: nothing to do, see z80_out)
                    return 1;
                }
#ifdef GGSWAN_COLECO
                if (!env->no_fast && (I->nn & 0xE0) == 0x80) {
                    B(0xC6); B(0x06); W(SA(cv_ctrl)); B(0);   // mov byte [cv_ctrl], 0 (keypad)
                    cyc += 11;
                    return 1;
                }
                if (!env->no_fast && (I->nn & 0xE0) == 0xC0) {
                    B(0xC6); B(0x06); W(SA(cv_ctrl)); B(1);   // mov byte [cv_ctrl], 1 (joystick)
                    cyc += 11;
                    return 1;
                }
                if ((I->nn & (ENV_VDP_PMASK | 1)) == (ENV_VDP_PVAL | 1))
                    materialize();   // VDP control write may abort the block on NMI
                else
                    clobber(live);
#else
                clobber(live);
#endif
                if (env->psg_queue && I->nn >= ENV_PSG_LO && I->nn <= ENV_PSG_HI) {
                    // PSG: queued (main.c writes the queue at the end of the
                    // frame, or here when full): Sailor Moon S plays samples
                    // with hundreds of volume writes a frame, each a helper
                    B(0x8B); B(0x36); W(SA(psg_n));      // mov si, [psg_n]
                    B(0x88); B(0x84); W(SA(psg_q));      // mov [si + psg_q], al
                    B(0x46);                             // inc si
                    B(0x89); B(0x36); W(SA(psg_n));      // mov [psg_n], si
                    B(0x81); B(0xFE); W(DRC_PSG_Q);      // cmp si, DRC_PSG_Q
                    if (COLD_FREE()) {
                        // full (once in DRC_PSG_Q writes): the helper in
                        // the cold tail
                        uint8_t *full = jcc8(0x73);      // jae cold
                        cold_add(full, here(), COLD_PSG, 0, 0, 0, 0);
                        hl_es = 0;                       // (as after helper)
                    } else {
                        uint8_t *room = jcc8(0x72);      // jb room
                        helper(DRC_H_PSG);
                        land8(room);
                    }
                    cyc += 11;
                    return 1;
                }
                uint8_t *s1 = 0, *done = 0, *first = 0;
#ifdef GGSWAN_SG1000
                if (env->sg_out_off && (I->nn & (ENV_VDP_PMASK | 1)) == ENV_VDP_PVAL) {
                    call_near(env->sg_out_off);           // TMS9918A data port
                    hl_es = 0;
                    cyc += 11;
                    return 1;
                }
                if (env->sg_ctl_off && (I->nn & (ENV_VDP_PMASK | 1)) == (ENV_VDP_PVAL | 1)) {
                    call_near(env->sg_ctl_off);           // TMS9918A control port
                    hl_es = 0;
                    done = jcc8(0x73);                    // jnc done
                }
#endif
                if (env->vdp_addr && (I->nn & 0xC1) == 0x80) {
                    vram_fast(X_AX, &s1, 3);
                    if (!s1) {
                        // (no slow path: the helper below is never reached;
                        // the routines may call helpers: ES as after one)
                        hl_es = 0;
                        cyc += 11;
                        return 1;
                    }
                    done = jcc8(0xEB);
                    land8(s1);
                } else if (env->ctl2_off && (I->nn & 0xC1) == 0x81) {
                    // VDP control port: the first byte of a pair here (the
                    // routine's own first lines, without its call and
                    // return: patch 555), the second through the routine
                    B(0x80); B(0x3E); W(VA(latch_full)); B(0);    // cmp byte [latch_full], 0
                    uint8_t *second = jcc8(0x75);                 // jne second
                    B(0xA2); W(VA(latch));                        // mov [latch], al
                    B(0xA2); W(VA(addr));                         // mov [addr], al (low byte)
                    B(0xC6); B(0x06); W(VA(latch_full)); B(1);    // latch_full = 1
                    first = jcc8(0xEB);                           // jmp done
                    land8(second);
                    call_near(env->ctl2_off);
                    done = jcc8(0x73);                            // jnc done
                } else if (env->ctl_off && (I->nn & 0xC1) == 0x81) {
                    call_near(env->ctl_off);              // VDP control port
                    done = jcc8(0x73);                    // jnc done
                }
                B(0xA2); W(SA(val));
                B(0xC7); B(0x06); W(SA(arg)); W(I->nn);
#ifdef GGSWAN_ZX
                B(0xA2); W(SA(arg) + 1);                  // mov [arg + 1], al (zxswan: the port's A8-A15)
#endif
#ifdef GGSWAN_COLECO
                // VDP control register write may raise NMI immediately (CV3c)
                if ((I->nn & (ENV_VDP_PMASK | 1)) == (ENV_VDP_PVAL | 1)) {
                    B(0xC7); B(0x06); W(ZA(pc)); W(next);
                    B(0xC7); B(0x06); W(SA(rec_pad)); W((uint16_t) (cyc + 11));
                }
#endif
                helper(DRC_H_OUT);
                if (done) land8(done);
                if (first) land8(first);
                cyc += 11;
#ifdef GGSWAN_MSX
                if (I->term == T_END_AFTER) { force_nolink = 1; exit_const(next, 0); }   // (OUT (A8h),A)
#endif
                return 1;
            }
            case 3:   // IN A,(n)
#if defined(GGSWAN_ZX) && !defined(GGSWAN_HOST)
                if (!env->no_fast && !(I->nn & 1)) {
                    // zxswan: the ULA, the keyboard's rows A selects (the
                    // table of the frame's keys, main.c) and EAR (bit 6:
                    // the speaker's bit, zx.c z80_in)
                    clobber(live);
                    B(0x89); B(0xC7);                                 // mov di, ax
                    B(0x81); B(0xE7); W(0x00FF);                      // and di, FFh
                    B(0x8A); B(0x85); W(ZX_KEYTAB_ADDR);              // mov al, [di + keytab]
                    B(0xF6); B(0x06); W((uint16_t) (uintptr_t) &zx.ear); B(1);   // test byte [zx.ear], 1
                    B(0x74); B(0x02);                                 // jz +2
                    B(0x0C); B(0x40);                                 // or al, 40h
                    cyc += 11;
                    return 1;
                }
                if (!env->no_fast && (I->nn & 0x21) == 0x01) {
                    // (A5 = 0: the Kempston joystick)
                    B(0xA0); W((uint16_t) (uintptr_t) &zx.kempston);  // mov al, [zx.kempston]
                    cyc += 11;
                    return 1;
                }
#endif
#ifdef GGSWAN_MSX
                if (!env->no_fast) {
                    if (I->nn == 0xA8) {
                        B(0xA0); W(SA(msx_ppi_a));       // mov al, [msx_ppi_a] (flags untouched)
                        cyc += 11;
                        return 1;
                    }
                    if (I->nn == 0xAA) {
                        B(0xA0); W(SA(msx_ppi_c));       // mov al, [msx_ppi_c] (flags untouched)
                        cyc += 11;
                        return 1;
                    }
                    if (I->nn == 0xA9) {
                        clobber(live);
                        B(0x8B); B(0x36); W(SA(msx_ppi_c));   // mov si, [msx_ppi_c]
                        B(0x83); B(0xE6); B(0x0F);            // and si, 0Fh
                        B(0xB0); B(0xFF);                     // mov al, FFh
                        B(0x83); B(0xFE); B(11);              // cmp si, 11
                        B(0x73); B(4);                        // jae +4
                        B(0x8A); B(0x84); W(SA(msx_key_row)); // mov al, [si + msx_key_row]
                        cyc += 11;
                        return 1;
                    }
                    if (I->nn == 0xA2) {
                        clobber(live);
                        B(0x8B); B(0x36); W(SA(msx_psg_idx)); // mov si, [msx_psg_idx]
                        B(0x83); B(0xE6); B(0x0F);            // and si, 0Fh
                        B(0x83); B(0xFE); B(14);              // cmp si, 14
                        uint8_t *not14 = jcc8(0x75);          // jne not14
                        B(0xB0); B(0xFF);                     // mov al, FFh (joy 2 idle)
                        B(0xF6); B(0x06); W(SA(msx_psg_r15)); B(0x40); // test byte [msx_psg_r15], 40h
                        uint8_t *j2 = jcc8(0x75);             // jnz done
                        B(0xA0); W(SA(msx_joy_in));           // mov al, [msx_joy_in]
                        uint8_t *d14 = jcc8(0xEB);            // jmp done
                        land8(not14);
                        B(0x83); B(0xFE); B(15);              // cmp si, 15
                        uint8_t *not15 = jcc8(0x75);          // jne reg0_13
                        B(0xA0); W(SA(msx_psg_r15));          // mov al, [msx_psg_r15]
                        uint8_t *d15 = jcc8(0xEB);            // jmp done
                        land8(not15);
                        B(0x8A); B(0x84); W(SA(msx_psg_reg)); // mov al, [si + msx_psg_reg]
                        land8(j2);
                        land8(d14);
                        land8(d15);
                        cyc += 11;
                        return 1;
                    }
                }
#endif
#ifdef GGSWAN_COLECO
                if (!env->no_fast && I->nn >= 0xE0) {
                    // the controllers: 2 (A1 = 1) not there, FFh; 1 by its
                    // mode (drc_rt.c: cv_in). IN A,(n) leaves the flags
                    if (I->nn & 2) {
                        B(0xB0); B(0xFF);                      // mov al, FFh
                    } else {
                        B(0x8B); B(0x36); W(SA(cv_ctrl));      // mov si, [cv_ctrl] (0 or 1)
                        B(0x8A); B(0x84); W(SA(cv_in));        // mov al, [si + cv_in]
                    }
                    cyc += 11;
                    return 1;
                }
#endif
#if defined(GGSWAN_SF7000) && !defined(GGSWAN_ZX)
                // Disk BASIC's sector loop at its head (drc_rt.c,
                // DRC_H_SF_FDC): the bytes moved at once, then this turn
                if (I->nn == 0xE0 && !env->no_fast) {
                    static const uint8_t sector_loop[11] = { 0xDB, 0xE0, 0x07, 0x30, 0xFB,
                        0xA3, 0xC8, 0xED, 0xA2, 0x20, 0xF5 };
                    uint8_t k = 0;
                    while (k < 11 && rd((uint16_t) (I->pc + k)) == sector_loop[k])
                        k++;
                    if (k == 11) {
                        clobber(live);
                        helper(DRC_H_SF_FDC);
                    }
                }
#endif
#ifndef GGSWAN_ZX
                if (FLAT && I->nn == 0xE4) {
                    // sfswan: port A of the SF-7000's 8255 (the disk's
                    // index hole, the controller's interrupt). Disk
                    // BASIC polls it in loops of thousands of turns
                    // (the disk's speed, each time the motor starts):
                    // the value from drc_state_t while the runtime says
                    // that time alone can not change it (keys_in[0]: for
                    // the cycles the block was given; drc_rt.c), else
                    // the helper
                    clobber(live);
                    B(0x80); B(0x3E); W(SA(keys_in)); B(0);                // cmp byte [keys_in], 0
                    uint8_t *slow = jcc8(0x74);                            // je slow
                    B(0xA0); W(SA(keys_in) + 1);                           // mov al, [keys_in + 1]
                    uint8_t *done = jcc8(0xEB);
                    land8(slow);
                    B(0xC7); B(0x06); W(SA(arg)); W(I->nn);
                    helper(DRC_H_IN);
                    B(0xA0); W(SA(val));                                   // mov al, [val]
                    land8(done);
                    cyc += 11;
                    return 1;
                }
#endif
#if defined(GGSWAN_SMS) || defined(GGSWAN_SG1000)
                // smsswan: DC only (DD has the TH lines: z80_in); 00-3F FFh
                // (sgswan: the same joypad port; the rest by the helper)
                if (env->pad_in && I->nn >= 0xC0 && !(I->nn & 1)) {
                    B(0xA0); W(SA(keys_in) + 1);                           // mov al, [keys_in + 1]
                    cyc += 11;
                    return 1;
                }
                if (env->ctl_off && I->nn < 0x40) {
                    B(0xB0); B(0xFF);                                      // mov al, FFh
                    cyc += 11;
                    return 1;
                }
                if (0) {
#else
                if (env->pad_in && (I->nn == 0x00 || I->nn >= 0xC0)) {
#endif
                    // Start, the joypad (and its odd mirrors: FFh), as
                    // z80_in, from drc_state_t: no helper
                    if (I->nn & 1) { B(0xB0); B(0xFF); }                 // mov al, FFh
                    else { B(0xA0); W(SA(keys_in) + (I->nn != 0x00)); }     // mov al, [keys_in + n]
                    cyc += 11;
                    return 1;
                }
                if (env->ctl_off && I->nn >= 0x01 && I->nn < 0x40) {
                    // fixed values (z80_in): 01 7F, 03 and 05 00, the others FF
                    uint8_t n = I->nn;
                    B(0xB0); B(n == 1 ? 0x7F : (n == 3 || n == 5) ? 0x00 : 0xFF);   // mov al, value
                    cyc += 11;
                    return 1;
                }
                clobber(live);
#ifdef GGSWAN_SG_STAT_LAZY
                if (I->dyn)
                    emit_stat_ask(0, I->dyn == 3 ? (uint16_t) (I->pc + 2) : 0);   // (the status, read for a caller)
#endif
#ifdef GGSWAN_SG1000
                if (env->sg_in_off && (I->nn & ENV_VDP_PMASK) == ENV_VDP_PVAL) {
                    // the TMS9918A's data port, or its status
                    call_near((I->nn & 1) ? env->sg_st_off : env->sg_in_off);
                    hl_es = 0;
                    cyc += 11;
                    return 1;
                }
#endif
                if (env->vcnt_off && (I->nn & 0xC0) == 0x40) {
                    // (after clobber: the routine's DIV and compares)
                    if (I->nn & 1) {
                        B(0xB0); B(0x80);                    // H counter: mov al, 80h (z80_in)
                    } else {
                        // the V counter: the routine, or the helper
                        call_near(env->vcnt_off);
                        uint8_t *ok = jcc8(0x73);            // jnc done
                        B(0xC7); B(0x06); W(SA(arg)); W(I->nn);
                        helper(DRC_H_IN);
                        B(0xA0); W(SA(val));                 // mov al, [val]
                        land8(ok);
                    }
                    cyc += 11;
                    return 1;
                }
                if (env->vdp_addr && env->ctl_off && (I->nn & 0xC1) == 0x80) {
                    // VDP data port: the prefetched byte, prefetch the next
                    if (env->cls_off) {
                        // deferred tile writes (main.c): written first
                        B(0x80); B(0x3E); W(SA(defer)); B(0);       // cmp byte [defer], 0
                        uint8_t *nd = jcc8(0x74);                   // je
                        B(0xC6); B(0x06); W(SA(op)); B(DRC_H_SYNC); // mov byte [op], SYNC
                        call_near(env->helper_off);
                        land8(nd);
                        hl_es = 0;
                    }
                    B(0x8B); B(0x36); W(VA(addr));                  // mov si, [addr]
                    B(0x8A); B(0x84); W(env->vram_addr);            // mov al, [si + vram]
                    B(0x86); B(0x06); W(VA(read_buffer));           // xchg al, [read_buffer]
                    B(0x46);                                        // inc si
                    B(0x81); B(0xE6); W(0x3FFF);                    // and si, 3FFFh
                    B(0x89); B(0x36); W(VA(addr));                  // mov [addr], si
                    B(0xC6); B(0x06); W(VA(latch_full)); B(0);      // latch_full = 0
                    cyc += 11;
                    return 1;
                }
                if (env->vdp_addr && env->ctl_off && (I->nn & 0xC1) == 0x81) {
                    // VDP status: read it, then the interrupt requests clear
                    B(0xA0); W(VA(status));                         // mov al, [status]
                    B(0x0C); B(0x1F);                               // or al, 1Fh
                    B(0xC6); B(0x06); W(VA(status)); B(0);          // status = 0
                    B(0xC6); B(0x06); W(VA(line_pending)); B(0);    // line_pending = 0
                    B(0xC6); B(0x06); W(VA(latch_full)); B(0);      // latch_full = 0
                    B(0xC6); B(0x06); W(ZA(irq)); B(0);             // (no request left)
                    cyc += 11;
                    return 1;
                }
                B(0xC7); B(0x06); W(SA(arg)); W(I->nn);
#ifdef GGSWAN_ZX
                B(0xA2); W(SA(arg) + 1);                  // mov [arg + 1], al (zxswan: the port's A8-A15)
#endif
                helper(DRC_H_IN);
                B(0xA0); W(SA(val));
                cyc += 11;
                return 1;
            case 6:   // DI
                B(0xC7); B(0x06); W(ZA(iff1)); W(0);   // iff1 = iff2 = 0
                cyc += 4;
                return 1;
            case 7: {   // EI
                // an interrupt waiting: exit, the runtime takes it after the
                // next instruction; otherwise none can arrive before the
                // end of the block (only between runs): go on
                B(0xC7); B(0x06); W(ZA(iff1)); W(0x0101);
                cyc += 4;
                materialize();
                B(0x80); B(0x3E); W(ZA(irq)); B(0);       // cmp byte [irq], 0
                if (COLD_FREE() && !(idle_block == 3 && next == idle_target)) {
                    // (no interrupt waiting: the common case falls through)
                    cold_add(jcc8(0x75), next, COLD_EI_EXIT,
                             (uint8_t) cyc, (uint8_t) (cyc >> 8), 0, 0);
                } else {
                    uint8_t *go = jcc8(0x74);             // je go
                    B(0xC6); B(0x06); W(ZA(ei_pending)); B(1);
                    force_nolink = 1;
                    exit_const(next, 0);
                    force_nolink = 0;
                    land8(go);
                }
                fkind = K_AH;
                return 1;
            }
            case 4:   // EX (SP),HL
                if (!RAM_LINEAR) clobber(live);
                stack_xchg(X_BX);
                hl_es = 0;
                cyc += 19;
                return 1;
            case 5:   // EX DE,HL
                B(0x87); B(0xD3);
                hl_es = 0;
                cyc += 4;
                return 1;
            }
            return 0;
        case 4: {   // CALL cc,nn
            uint8_t *j = jcond(y);
            uint8_t save_kind = fkind;
            exit_const(next, 10);
            land8(j);
            fkind = save_kind;
            if (!RAM_LINEAR) clobber(exit_need(I->nn));
            push_imm(next);
            exit_const(I->nn, 17);
            return 1;
        }
        case 5:
            if (y == 1) {   // CALL nn
                if (!RAM_LINEAR) clobber(exit_need(I->nn));
                push_imm(next);
                exit_const(I->nn, 17);
                return 1;
            }
            // PUSH
            if (y != 6 && !RAM_LINEAR) clobber(live);
            bp_add(-2);
            if (y == 6) {
                materialize();
                B(0x86); B(0xC4);                          // xchg al, ah
                stack_write(X_AX, 0);
                B(0x86); B(0xC4);
            } else {
                stack_write(r16x[y >> 1], 0);
            }
            cyc += 11;
            return 1;
        case 6:   // ALU A,n
            if (y == 1 || y == 3) need_cf();
            B(alu_x86[y] + 4); B(I->nn);
            alu_done(y);
            cyc += 7;
            return 1;
        case 7:   // RST
            if (!RAM_LINEAR) materialize();
            push_imm(next);
            exit_const(y << 3, 11);
            return 1;
        }
    }
    return 0;
}

/*
 * Code in RAM. A constant write into the block's own bytes is allowed only
 * for the address of a later LD A,(nn) (read at run time then, see emit);
 * anything else: not translated. The other bytes are checked every time the
 * block is entered.
 */
#define RAM_BLOCK_MAX 24
#define CALL_INLINE_MAX 12   // instructions of an inline routine (RET included)
#ifdef __ia16__
#define ram_mask ((uint8_t*) (0xE000 + MAX_INSTR * (sizeof(ins_t) + 1)))
#else
static uint8_t ram_mask[RAM_BLOCK_MAX];   // 1: byte not checked
#endif

static int ram_smc(int n, uint16_t pc, uint16_t end) {
    memset(ram_mask, 0, RAM_BLOCK_MAX);
    for (int i = 0; i < n; i++) {
        const ins_t *I = &ins[i];
        uint16_t t; uint8_t w;
        if (I->pre == 0 && I->op == 0x32) { t = I->nn; w = 1; }          // LD (nn),A
        else if (I->pre == 0 && I->op == 0x22) { t = I->nn; w = 2; }     // LD (nn),HL
        else if ((I->pre == 0xED && (I->op & 0xC7) == 0x43)
                 || ((I->pre == 0xDD || I->pre == 0xFD) && !I->cb && I->op == 0x22)) { t = I->nn; w = 2; }
        else continue;
        for (uint8_t k = 0; k < w; k++) {
            uint16_t a = t + k;
            if (a < pc || a >= end) continue;
            int j;
            for (j = i + 1; j < n; j++)
                if (a >= ins[j].pc && a < ins[j].pc + ins[j].len) break;
            if (j == n || ins[j].pre || ins[j].op != 0x3A || a == ins[j].pc)
                return 0;
            ins[j].dyn = 1;
            ram_mask[a - pc] = 1;
        }
    }
    return 1;
}

// at the start of a block in RAM: are its bytes still the translated ones?
static void ram_check(uint16_t pc, uint16_t end) {
    uint8_t *fail[RAM_BLOCK_MAX];
    int nf = 0;
    if (end - pc > RAM_BLOCK_MAX) {
        // a block of OUTIs only (translate): all words ED A3
        B(0x50);                                         // push ax
        B(0x51);                                         // push cx
        B(0x1E); B(0x07);                                // push ds; pop es
        B(0xBF); W((uint16_t) (pc + env->ram_delta));    // mov di, start
        B(0xB9); W((uint16_t) ((end - pc) / 2));         // mov cx, words
        B(0xB8); W(0xA3ED);                              // mov ax, A3EDh (ED A3)
        B(0xFC);                                         // cld
        B(0xF3); B(0xAF);                                // repe scasw
        B(0x59);                                         // pop cx
        B(0x58);                                         // pop ax
        fail[nf++] = jcc8(0x75);                         // jne fail
        hl_es = 0;
        goto checked;
    }
    uint16_t a = pc;
    while (a < end) {
        uint8_t k = a - pc;
        uint16_t ia = (uint16_t) (a + env->ram_delta);
        if (a + 1 < end && !ram_mask[k] && !ram_mask[k + 1]) {
            B(0x81); B(0x3E); W(ia); B(rd(a)); B(rd(a + 1));    // cmp word [ia], bytes
            a += 2;
        } else {
            if (!ram_mask[k]) { B(0x80); B(0x3E); W(ia); B(rd(a)); }   // cmp byte [ia], byte
            else { a++; continue; }
            a++;
        }
        fail[nf++] = jcc8(0x75);                                 // jne fail
    }
checked:;
    uint8_t *body = jcc8(0xEB);
    for (int i = 0; i < nf; i++) land8(fail[i]);
    // changed: back to the runtime, which leaves this address to the interpreter
    B(0xC6); B(0x06); W(SA(ram_fail)); B(1);
    if (env->exit_c_off) {
        // (straight to the exits' common part: the line routine never sees
        // ram_fail set, and has no test for it - patch 555)
        B(0xC7); B(0x06); W(ZA(pc)); W(pc);              // mov word [pc], pc
        set_link(0);
        B(0xC6); B(0x06); W(SA(reason)); B(0);           // reason = 0 (as EXIT)
        jmp_near(env->exit_c_off);
    } else
        exit_x(pc, 0);
    land8(body);
}

/*
 * OUTI / OUTI / DEC L x 4, again and again (Shinobi's tile uploads,
 * 0720-0950h): returns how many of these groups starting at ins[i] go to
 * the pairs routine (0: none). The last group of the row is left to the
 * usual code: the flags it leaves are the ones that count, and those of
 * the groups before are overwritten by its OUTIs.
 */
static int is_group(int j) {
    if (ins[j].pre != 0xED || ins[j].op != 0xA3 || ins[j].count != 2 || ins[j].dyn || ins[j].trace)
        return 0;
    for (int k = 1; k <= 4; k++)
        if (ins[j + k].pre || ins[j + k].op != 0x2D || ins[j + k].term || ins[j + k].trace)
            return 0;
    return 1;
}

static int pairs_at(int i, int n) {
    if (!env->pairs_off || env->no_fast || ANY_SP)
        return 0;
    int g = 0;
    while (i + 5 * g + 5 <= n && g < 60 && is_group(i + 5 * g))
        g++;
    return g >= 3 ? g - 1 : 0;
}

static int emit(int i);

// the g groups at ins[i]: the pairs routine, or (CF = 1) the instructions
// one by one; both leave the same state (flags dead: the next OUTI)
static int emit_pairs(int i, int g) {
    clobber(0);
    B(0xBF); W(g);                                   // mov di, g
    call_near(env->pairs_off);
    B(0x72); B(3);                                   // jc +3
    B(0xE9); W(0);                                   // jmp done
    uint8_t *done = o - 2;
    uint16_t cyc0 = cyc;
    for (int j = i; j < i + 5 * g; j++)
        if (!emit(j))
            return 0;
    clobber(0);
    uint16_t r = (uint16_t) (o - (done + 2));
    done[0] = (uint8_t) r; done[1] = (uint8_t) (r >> 8);
    fkind = K_AH; cf_valid = 0; hl_es = 0;
    cyc = cyc0 + 48 * g;
    return 1;
}

// OUTI x 3 / OUT (BEh),A at ins[i]: a tile row for the row routine; OUTI
// / OUT (BEh),A: a name table entry for its routine (returns the routine,
// 0: neither)
static uint16_t row_at(int i, int n) {
    if (env->no_fast || i + 1 >= n)
        return 0;
    const ins_t *a = &ins[i], *b = &ins[i + 1];
    if (!(a->pre == 0xED && a->op == 0xA3 && !a->dyn && !a->trace && !a->term
          && b->pre == 0 && b->op == 0xD3 && (b->nn & 0xC1) == 0x80 && !b->dyn && !b->trace && !b->term))
        return 0;
    return a->count == 3 ? env->trow_off : a->count == 1 ? env->ntwa_off : 0;
}

// the routine (at off), or (CF = 1) the two instructions as usual; both
// leave the same state: the OUTIs' flags in AH if they are read
// afterwards (OUT changes none)
static int emit_row(int i, uint16_t off) {
    clobber(0);
    call_near(off);
    uint8_t *usual = jcc8(0x72);                     // jc usual
    if (live_out[i] & FALL) {
        // (as run_flags: S and Z of B, N of the last byte)
        B(0x88); B(0x26); W(SA(val));                // mov [val], ah
        B(0x84); B(0xED);                            // test ch, ch
        B(0x9F);                                     // lahf
        B(0x80); B(0xE4); B(0xC0);                   // and ah, C0h
        B(0xF6); B(0x06); W(SA(val)); B(0x80);       // test byte [val], 80h
        B(0x74); B(0x03); B(0x80); B(0xCC); B(0x02); // jz +3; or ah, 2
    }
    B(0xE9); W(0);                                   // jmp done
    uint8_t *done = o - 2;
    land8(usual);
    if (!emit(i) || !emit(i + 1))
        return 0;
    uint16_t r = (uint16_t) (o - (done + 2));
    done[0] = (uint8_t) r; done[1] = (uint8_t) (r >> 8);
    return 1;
}

/*
 * 2-byte VDP data write pair (typically a Name Table word):
 *   OUT (BEh),A  /  [PUSH AF / POP AF]  /  (LD A,(nn) | LD A,n)  /  OUT (BEh),A
 * or
 *   OUT (BEh),A  /  PUSH AF  /  (LD A,(nn) | LD A,n)  /  OUT (BEh),A  /  POP AF
 * Covers Sonic SMS 05D5 (5.9% + CLS), Sonic GG 0638 (1.2%) & 0549 (1.5%),
 * and Micro Machines 917B (0.9%) & D9AC (0.5%).
 * Fast path (not CRAM, even VRAM address, live class 0/1/2): compares the
 * 16-bit word against VRAM, skips unchanged entries completely, and calls
 * nt_stub_off at most once instead of two vram_fast + two cls_off calls.
 * Kind bits: bit 0 = LD A,(nn) (vs LD A,n), bit 1 = has PUSH AF, bit 2 = POP AF after.
 */
static int ntpair_at(int i, int n, uint8_t *out_kind, uint16_t *out_arg) {
    // (LOW_SP: its PUSH AF is written at [bp + ram], not in low RAM)
    if (FLAT || env->no_fast || LOW_SP || !env->vdp_addr || !env->nt_stub_off || i + 3 > n)
        return 0;
    const ins_t *I = &ins[i];
    if (I->pre || I->op != 0xD3 || (I->nn & 0xC1) != 0x80
        || I->dyn || I->trace || I->step || I->term)
        return 0;
    int j = i + 1;
    uint8_t kind = 0;
    if (j + 3 < n && !ins[j].pre && ins[j].op == 0xF5
        && !ins[j].dyn && !ins[j].trace && !ins[j].step && !ins[j].term) {
        kind |= 2;   // has PUSH AF
        if (!ins[j + 1].pre && ins[j + 1].op == 0xF1
            && !ins[j + 1].dyn && !ins[j + 1].trace && !ins[j + 1].step && !ins[j + 1].term) {
            j += 2;          // PUSH AF / POP AF delay before LD A
        } else {
            kind |= 4;       // PUSH AF before, POP AF after second OUT
            j += 1;
        }
    }
    if (j + 1 >= n)
        return 0;
    const ins_t *ld = &ins[j];
    if (ld->pre || ld->dyn || ld->trace || ld->step || ld->term)
        return 0;
    uint16_t arg;
    if (ld->op == 0x3A && ld->nn >= 0xC000) {
        kind |= 1;           // LD A,(nn) in work RAM / mirror
        arg = ld->nn;
    } else if (ld->op == 0x3E) {
        arg = ld->nn & 0xFF; // LD A,n
    } else {
        return 0;
    }
    j++;
    const ins_t *o2 = &ins[j];
    if (o2->pre || o2->op != 0xD3 || (o2->nn & 0xC1) != 0x80
        || o2->dyn || o2->trace || o2->step || o2->term)
        return 0;
    j++;
    if (kind & 4) {
        if (j >= n)
            return 0;
        const ins_t *pop = &ins[j];
        if (pop->pre || pop->op != 0xF1 || pop->dyn || pop->trace || pop->step || pop->term)
            return 0;
        j++;
    }
    *out_kind = kind;
    *out_arg = arg;
    return j - i;
}

static int emit_ntpair(int i, int span, uint8_t kind, uint16_t arg) {
    uint8_t has_push = (kind & 2) != 0;
    uint8_t pop_after = (kind & 4) != 0;
    uint8_t is_mem = (kind & 1) != 0;
    if (has_push)
        materialize();
    else
        clobber(live_out[i + span - 1]);
    hl_es = 0;

    uint8_t *f[4];
    uint8_t nf = 0;
    // 1. Not CRAM, even VRAM address, live class 0 (plain), 1 (NT), or 2 (SAT)
    B(0x80); B(0x3E); W(VA(code)); B(3);                 // cmp byte [code], 3
    f[nf++] = jcc8(0x74);                                // je fail
    B(0x8B); B(0x3E); W(VA(addr));                       // mov di, [addr]
    B(0x81); B(0xE7); W(0x3FFF);                         // and di, 3FFFh
    B(0xF7); B(0xC7); W(0x0001);                         // test di, 1
    f[nf++] = jcc8(0x75);                                // jnz fail
    B(0x89); B(0xFE);                                    // mov si, di
    B(0xC1); B(0xEE); B(8);                              // shr si, 8
    B(0x80); B(0xBC); W(SA(vram_class)); B(2);           // cmp byte [si + class], 2
    f[nf++] = jcc8(0x77);                                // ja fail (deferred / wrap / both)

    // 2. Observable stack write of PUSH AF (before reading LD A,(nn) in case of aliasing)
    if (has_push) {
        uint16_t sp_disp = (uint16_t) (env->ram_delta - 2);
        B(0x86); B(0xC4);                                // xchg al, ah
        B(0x89); B(0x86); W(sp_disp);                    // mov [bp + ram - 2], ax
        B(0x86); B(0xC4);                                // xchg al, ah
    }
    // 3. Build 16-bit entry AX = (hi << 8) | lo, keeping Z80 F:lo on stack
    B(0x50);                                             // push ax (F : byte0)
    if (is_mem) {
        uint16_t a = (uint16_t) ((arg & 0x1FFF) + 0xC000 + env->ram_delta);
        B(0x8A); B(0x26); W(a);                          // mov ah, [a]
    } else {
        B(0xB4); B((uint8_t) arg);                       // mov ah, imm
    }
    B(0x88); B(0x26); W(VA(read_buffer));                // mov [read_buffer], ah
    B(0xC6); B(0x06); W(VA(latch_full)); B(0);           // mov byte [latch_full], 0
    B(0x3B); B(0x85); W(env->vram_addr);                 // cmp ax, [di + vram]
    uint8_t *same = jcc8(0x74);                          // je same (already there!)
    B(0x89); B(0x85); W(env->vram_addr);                 // mov [di + vram], ax
    B(0x80); B(0xBC); W(SA(vram_class)); B(1);           // cmp byte [si + class], 1
    uint8_t *plain = jcc8(0x72);                         // jb same (class 0: plain tile data)
    uint8_t *sat = jcc8(0x77);                           // ja sat  (class 2: SAT)
    B(0x89); B(0xFE);                                    // mov si, di
    call_near(env->nt_stub_off);                         // convert NT word once (keeps regs)
    uint8_t *after_nt = jcc8(0xEB);                      // jmp same
    land8(sat);
    B(0xC6); B(0x06); W(SA(sprites_dirty)); B(1);        // sprites_dirty = 1
    land8(same); land8(plain); land8(after_nt);
    B(0x83); B(0xC7); B(2);                              // add di, 2
    B(0x81); B(0xE7); W(0x3FFF);                         // and di, 3FFFh
    B(0x89); B(0x3E); W(VA(addr));                       // mov [addr], di
    B(0x58);                                             // pop ax (AH = saved F, AL = byte0)
    if (!pop_after) {
        B(0xA0); W(VA(read_buffer));                     // mov al, [read_buffer] (AL = byte1)
    }
    B(0xE9); W(0);                                       // jmp done
    uint8_t *to_done = o - 2;

    // 4. Fallback: emit original instructions inline (cold_off = 1)
    for (uint8_t m = 0; m < nf; m++) land8(f[m]);
    uint8_t saved_cold = cold_off;
    uint16_t cyc0 = cyc;
    cold_off = 1;
    fkind = K_AH; cf_valid = 0; hl_es = 0;
    for (int j = i; j < i + span; j++)
        if (!emit(j)) {
            cold_off = saved_cold;
            return 0;
        }
    clobber(live_out[i + span - 1]);
    cold_off = saved_cold;
    {
        uint16_t r_ = (uint16_t) (o - (to_done + 2));
        to_done[0] = (uint8_t) r_;
        to_done[1] = (uint8_t) (r_ >> 8);
    }
    fkind = K_AH; cf_valid = 0; hl_es = 0;
    cyc = (uint16_t) (cyc0 + 22 + (has_push ? 21 : 0) + (is_mem ? 13 : 7));
    return 1;
}

/*
 * Sonic DJNZ VRAM upload loops (exact burst up to the final turn):
 *   kind 1 (05E5, n=7): LD A,(HL)/OUT (BE),A/INC HL x 2 / DJNZ $ (2 bytes/turn, T=61)
 *   kind 2 (0382/0383, n=8): LD A,(HL)/OUT (BE),A/INC L x 2/LD A,(HL)/OUT (BE),A/INC L/DJNZ $ (2 bytes/turn, T=61)
 *   kind 3 (0355/0356, n=4): LD A,(HL)/OUT (BE),A/ADD HL,DE/DJNZ $ (1 byte/turn, T=42)
 *   kind 4 (Sonic Spinball GG 1481, SMS 14DE, n=5): LD A,(HL)/OUT (BE),A/INC HL/
 *     NOP/DJNZ $ (1 byte/turn, T=41)
 * Preserves AH (Z80 F) on every path; final turn runs normally for exact flags,
 * read_buffer, and interrupt timing.
 */
static void emit_vdjnz(int n) {
    if (FLAT || env->no_fast || !env->vdp_addr || !env->cls_off)
        return;
    for (int k = 0; k < n; k++)
        if (ins[k].pre || ins[k].step || ins[k].dyn || ins[k].trace)
            return;
    if (ins[0].op != 0x7E || ins[1].op != 0xD3 || (ins[1].nn & 0xC1) != 0x80
        || ins[n - 1].op != 0x10)
        return;
    uint16_t tgt = (uint16_t) (ins[n - 1].pc + 2 + (int8_t) ins[n - 1].nn);
    if (tgt != ins[0].pc)
        return;
    uint8_t kind = 0, bpt = 2, step = 61;
    if (n == 7 && ins[2].op == 0x23 && ins[3].op == 0x7E
        && ins[4].op == 0xD3 && (ins[4].nn & 0xC1) == 0x80 && ins[5].op == 0x23) {
        kind = 1;
    } else if (n == 8 && ins[2].op == 0x2C && ins[3].op == 0x2C && ins[4].op == 0x7E
               && ins[5].op == 0xD3 && (ins[5].nn & 0xC1) == 0x80 && ins[6].op == 0x2C) {
        kind = 2;
    } else if (n == 4 && ins[2].op == 0x19) {
        kind = 3; bpt = 1; step = 42;
    } else if (n == 5 && ins[2].op == 0x23 && ins[3].op == 0x00) {
        kind = 4; bpt = 1; step = 41;
    } else {
        return;
    }
    uint8_t max_k = bpt == 2 ? 127 : 254;
#if !defined(GGSWAN_SMS) && !defined(GGSWAN_SG1000)
    // Game Gear CRAM burst (Sonic GG 05E5: 2 bytes/turn = 1 color/turn)
    uint8_t cram_burst = (kind == 1 && env->cram_off != 0);
#else
    uint8_t cram_burst = 0;
#endif

    // Fast checks before push ax (zero stack traffic on early bail)
    uint8_t *e[6];
    uint8_t ne = 0;
    if (!cram_burst) {
        B(0x80); B(0x3E); W(VA(code)); B(3);             // cmp byte [code], 3
        e[ne++] = jcc8(0x74);                            // je early_done
    }
    B(0x8B); B(0x3E); W(SA(cycles));                     // mov di, [cycles]
    B(0x83); B(0xFF); B(step);                           // cmp di, step
    e[ne++] = jcc8(0x7E);                                // jle early_done
    B(0x89); B(0xCE);                                    // mov si, cx
    B(0xC1); B(0xEE); B(8);                              // shr si, 8 (B)
    B(0x4E);                                             // dec si
    B(0x81); B(0xE6); W(0x00FF);                         // and si, FFh (M = (uint8_t)(B - 1))
    B(0x83); B(0xFE); B(2);                              // cmp si, 2
    e[ne++] = jcc8(0x72);                                // jb early_done
    B(0x81); B(0xFE); W(max_k);                          // cmp si, max_k
    B(0x76); B(3); B(0xBE); W(max_k);                    // jbe +3; mov si, max_k
    if (kind == 1) {
        // Cap k so [BX .. BX + 2*k - 1] stays inside current 8 KiB slice
        B(0x89); B(0xDF);                                // mov di, bx
        B(0x81); B(0xE7); W(0x1FFF);                     // and di, 1FFFh
        B(0xF7); B(0xDF);                                // neg di
        B(0x81); B(0xC7); W(0x2000);                     // add di, 2000h (slice_rem)
        B(0xD1); B(0xEF);                                // shr di, 1 (turns in slice)
        B(0x39); B(0xFE);                                // cmp si, di
        B(0x76); B(2); B(0x89); B(0xFE);                 // jbe +2; mov si, di
        B(0x83); B(0xFE); B(2);                          // cmp si, 2
        e[ne++] = jcc8(0x72);                            // jb early_done
    } else if (kind == 3) {
        // Only small non-negative stride DE <= 32, and check (BX & 1FFFh) + k*DE <= 2000h
        B(0x83); B(0xFA); B(32);                         // cmp dx, 32
        e[ne++] = jcc8(0x77);                            // ja early_done
        B(0x50); B(0x52);                                // push ax; push dx
        B(0x89); B(0xF0);                                // mov ax, si (k <= 254)
        B(0xF7); B(0xE2);                                // mul dx (AX = k * DE <= 8128, DX = 0)
        B(0x89); B(0xDF);                                // mov di, bx
        B(0x81); B(0xE7); W(0x1FFF);                     // and di, 1FFFh
        B(0x01); B(0xC7);                                // add di, ax
        B(0x5A); B(0x58);                                // pop dx; pop ax
        B(0x81); B(0xFF); W(0x2000);                     // cmp di, 2000h
        e[ne++] = jcc8(0x77);                            // ja early_done
    } else if (kind == 4) {
        // (BX & 1FFFh) + k <= 2000h: the k bytes inside the current 8 KiB slice
        B(0x89); B(0xDF);                                // mov di, bx
        B(0x81); B(0xE7); W(0x1FFF);                     // and di, 1FFFh
        B(0x01); B(0xF7);                                // add di, si
        B(0x81); B(0xFF); W(0x2000);                     // cmp di, 2000h
        e[ne++] = jcc8(0x77);                            // ja early_done
    }
    uint8_t *enter_body = jcc8(0xEB);                    // jmp enter_body

    // Mid-point early trampoline (no ax pushed yet)
    for (uint8_t m = 0; m < ne; m++) land8(e[m]);
    B(0xE9); W(0);                                       // jmp done_nopop
    uint8_t *to_done_nopop = o - 2;

    land8(enter_body);
    B(0x50);                                             // push ax (preserve Z80 F in AH!)
    uint8_t *d[5];
    uint8_t nd = 0;
    // VRAM/CRAM address (AX = va)
    B(0xA1); W(VA(addr));                                // mov ax, [addr]
    B(0x25); W(0x3FFF);                                  // and ax, 3FFFh
#if !defined(GGSWAN_SMS) && !defined(GGSWAN_SG1000)
    uint8_t *to_cram = 0;
    if (cram_burst) {
        B(0x80); B(0x3E); W(VA(code)); B(3);             // cmp byte [code], 3
        uint8_t *is_vram = jcc8(0x75);                   // jne is_vram
        B(0xA8); B(0x01);                                // test al, 1 (must be even)
        d[nd++] = jcc8(0x75);                            // jnz done_pop
        B(0xE9); W(0);                                   // jmp do_cram
        to_cram = o - 2;
        land8(is_vram);
    }
#endif
    // VRAM class of current 256-byte page
    B(0x89); B(0xC7);                                    // mov di, ax
    B(0xC1); B(0xEF); B(8);                              // shr di, 8
    B(0xF6); B(0x85); W(SA(vram_class)); B(0x11);        // test byte [di + class], 11h (NT/wrap)
    d[nd++] = jcc8(0x75);                                // jnz done_pop
    B(0xF6); B(0x85); W(SA(vram_class)); B(0x08);        // test byte [di + class], 8 (deferred)
    uint8_t *live_ok = jcc8(0x74);                       // jz live_ok
    B(0xF6); B(0x85); W(SA(vram_class)); B(0x02);        // test byte [di + class], 2 (SAT+defer?)
    d[nd++] = jcc8(0x75);                                // jnz done_pop
    // Deferred: cap SI to (log_end - log_top - 3) / bpt
    B(0x8B); B(0x3E); W(SA(log_end));                    // mov di, [log_end]
    B(0x2B); B(0x3E); W(SA(log_top));                    // sub di, [log_top]
    B(0x83); B(0xFF); B((uint8_t) (3 + 2 * bpt));        // cmp di, 3 + 2*bpt
    d[nd++] = jcc8(0x72);                                // jb done_pop
    B(0x83); B(0xEF); B(3);                              // sub di, 3
    if (bpt == 2) { B(0xD1); B(0xEF); }                  // shr di, 1
    B(0x39); B(0xFE);                                    // cmp si, di
    B(0x76); B(2); B(0x89); B(0xFE);                     // jbe +2; mov si, di
    land8(live_ok);
    // Cap SI to page_rem / bpt so all bpt*k bytes stay inside this 256-byte VRAM page
    B(0x89); B(0xC7);                                    // mov di, ax
    B(0xF7); B(0xD7);                                    // not di
    B(0x81); B(0xE7); W(0x00FF);                         // and di, 00FFh
    B(0x47);                                             // inc di (256 - lo)
    if (bpt == 2) { B(0xD1); B(0xEF); }                  // shr di, 1
    B(0x39); B(0xFE);                                    // cmp si, di
    B(0x76); B(2); B(0x89); B(0xFE);                     // jbe +2; mov si, di
    B(0x83); B(0xFE); B(2);                              // cmp si, 2
    d[nd++] = jcc8(0x72);                                // jb done_pop
    uint8_t *cont = jcc8(0xEB);                          // jmp cont

    // Mid-point trampoline to done_pop (ax IS pushed)
    for (uint8_t m = 0; m < nd; m++) land8(d[m]);
    B(0xE9); W(0);                                       // jmp done_pop
    uint8_t *to_done_pop = o - 2;

    land8(cont);
    // Cycle budget cap: fast path without DIV when k * step < cycles
    B(0x50);                                             // push ax (va)
    B(0x6B); B(0xFE); B(step);                           // imul di, si, step
    B(0xA1); W(SA(cycles));                              // mov ax, [cycles]
    B(0x39); B(0xF8);                                    // cmp ax, di
    uint8_t *cyc_ok = jcc8(0x7F);                        // jg cyc_ok
    B(0x48);                                             // dec ax (cycles - 1 >= step)
    B(0x52);                                             // push dx
    B(0x31); B(0xD2);                                    // xor dx, dx
    B(0xBE); W(step);                                    // mov si, step
    B(0xF7); B(0xF6);                                    // div si (AX = k_max >= 1)
    B(0x89); B(0xC6);                                    // mov si, ax (k = k_max)
    B(0x6B); B(0xFE); B(step);                           // imul di, si, step
    B(0x5A);                                             // pop dx
    land8(cyc_ok);
    B(0x58);                                             // pop ax (va)

    // Commit cycles, B (CH -= k), VDP addr, latch_full
    B(0x29); B(0x3E); W(SA(cycles));                     // sub [cycles], di
    B(0x50);                                             // push ax (va)
    B(0x89); B(0xF0);                                    // mov ax, si
    B(0x28); B(0xC5);                                    // sub ch, al (B -= k)
    B(0x58);                                             // pop ax (va)
    B(0x89); B(0xF7);                                    // mov di, si
    if (bpt == 2) { B(0xD1); B(0xE7); }                  // shl di, 1 (bytes = k * bpt)
    B(0x01); B(0xC7);                                    // add di, ax
    B(0x81); B(0xE7); W(0x3FFF);                         // and di, 3FFFh
    B(0x89); B(0x3E); W(VA(addr));                       // mov [addr], di
    B(0xC6); B(0x06); W(VA(latch_full)); B(0);           // mov byte [latch_full], 0

    // Destination DI in IRAM (deferred log entry vs live VRAM/SAT)
    B(0x89); B(0xC7);                                    // mov di, ax
    B(0xC1); B(0xEF); B(8);                              // shr di, 8
    B(0xF6); B(0x85); W(SA(vram_class)); B(0x08);        // test byte [di + class], 8
    uint8_t *live_dst = jcc8(0x74);                      // jz live_dst
    B(0x8B); B(0x3E); W(SA(log_top));                    // mov di, [log_top]
    B(0x89); B(0x3E); W(SA(log_last));                   // mov [log_last], di
    B(0x89); B(0x05);                                    // mov [di], ax (va)
    B(0x56);                                             // push si (k)
    if (bpt == 2) { B(0xD1); B(0xE6); }                  // shl si, 1 (bytes)
    B(0x01); B(0xF0);                                    // add ax, si (va + bytes)
    B(0xA3); W(SA(log_next));                            // mov [log_next], ax
    B(0x89); B(0xF0);                                    // mov ax, si
    B(0x88); B(0x45); B(0x02);                           // mov [di + 2], al (length)
    B(0x83); B(0xC7); B(3);                              // add di, 3
    B(0x01); B(0xF8);                                    // add ax, di (new log_top)
    B(0xA3); W(SA(log_top));                             // mov [log_top], ax
    B(0x5E);                                             // pop si (k)
    uint8_t *do_copy = jcc8(0xEB);                       // jmp do_copy
    land8(live_dst);
    B(0xF6); B(0x85); W(SA(vram_class)); B(0x02);        // test byte [di + class], 2 (SAT)
    uint8_t *not_sat = jcc8(0x74);                       // jz not_sat
    B(0xC6); B(0x06); W(SA(sprites_dirty)); B(1);        // sprites_dirty = 1
    land8(not_sat);
    B(0x89); B(0xC7);                                    // mov di, ax (va)
    B(0x81); B(0xC7); W(env->vram_addr);                 // add di, vram_addr

    // Copy k turns from ES:[BX] to DS:[DI]
    land8(do_copy);
    B(0x56);                                             // push si (k)
    B(0x89); B(0xDE);                                    // mov si, bx
    B(0xC1); B(0xC6); B(4);                              // rol si, 4
    B(0x83); B(0xE6); B(14);                             // and si, 14
    B(0x8E); B(0x84); W(SA(segtab));                     // mov es, [si + segtab]
    B(0x5E);                                             // pop si (k)
    B(0x51);                                             // push cx (save BC)
    B(0x89); B(0xF1);                                    // mov cx, si (k)
    if (kind == 1 || kind == 4) {
        B(0x89); B(0xDE);                                // mov si, bx
        B(0x1E); B(0x06); B(0x1F); B(0x07);              // push ds; push es; pop ds; pop es
        B(0xFC);                                         // cld
        if (kind == 1) { B(0xF3); B(0xA5); }             // rep movsw (2*k bytes)
        else { B(0xF3); B(0xA4); }                       // rep movsb (k bytes)
        B(0x06); B(0x1F);                                // push es; pop ds (DS = 0)
        B(0x89); B(0xF3);                                // mov bx, si (HL + bytes)
    } else if (kind == 2) {
        uint8_t *lp = o;
        B(0x26); B(0x8A); B(0x07);                       // L: mov al, es:[bx]
        B(0x88); B(0x05);                                // mov [di], al
        B(0x80); B(0xC3); B(2);                          // add bl, 2 (wraps BL mod 256)
        B(0x26); B(0x8A); B(0x07);                       // mov al, es:[bx]
        B(0x88); B(0x45); B(1);                          // mov [di + 1], al
        B(0xFE); B(0xC3);                                // inc bl (wraps BL mod 256)
        B(0x83); B(0xC7); B(2);                          // add di, 2
        B(0x49);                                         // dec cx
        B(0x75); B((uint8_t) (lp - (o + 1)));            // jnz L
    } else {
        uint8_t *lp = o;
        B(0x26); B(0x8A); B(0x07);                       // L: mov al, es:[bx]
        B(0x88); B(0x05);                                // mov [di], al
        B(0x47);                                         // inc di
        B(0x01); B(0xD3);                                // add bx, dx
        B(0x49);                                         // dec cx
        B(0x75); B((uint8_t) (lp - (o + 1)));            // jnz L
    }
    B(0x59);                                             // pop cx (restore BC)
#if !defined(GGSWAN_SMS) && !defined(GGSWAN_SG1000)
    uint8_t *vram_to_pop = 0;
    if (to_cram) {
        B(0xE9); W(0);                                   // jmp done_pop
        vram_to_pop = o - 2;
        uint16_t rc = (uint16_t) (o - (to_cram + 2));
        to_cram[0] = (uint8_t) rc;
        to_cram[1] = (uint8_t) (rc >> 8);
        // do_cram: AX = even va, SI = k (2..127), BX = HL (2*k bytes in slice)
        // Cycle budget cap: fast path without DIV when k * 61 < cycles
        B(0x50);                                         // push ax (va)
        B(0x6B); B(0xFE); B(61);                         // imul di, si, 61
        B(0xA1); W(SA(cycles));                          // mov ax, [cycles]
        B(0x39); B(0xF8);                                // cmp ax, di
        uint8_t *cr_cyc_ok = jcc8(0x7F);                 // jg cr_cyc_ok
        B(0x48);                                         // dec ax (cycles - 1 >= 61)
        B(0x52);                                         // push dx
        B(0x31); B(0xD2);                                // xor dx, dx
        B(0xBE); W(61);                                  // mov si, 61
        B(0xF7); B(0xF6);                                // div si (AX = k_max >= 1)
        B(0x89); B(0xC6);                                // mov si, ax
        B(0x6B); B(0xFE); B(61);                         // imul di, si, 61
        B(0x5A);                                         // pop dx
        land8(cr_cyc_ok);
        B(0x58);                                         // pop ax (va)
        // Commit cycles, B (CH -= k), VDP addr, latch_full, pal_dirty
        B(0x29); B(0x3E); W(SA(cycles));                 // sub [cycles], di
        B(0x50);                                         // push ax (va)
        B(0x89); B(0xF0);                                // mov ax, si
        B(0x28); B(0xC5);                                // sub ch, al (B -= k)
        B(0x58);                                         // pop ax (va)
        B(0x89); B(0xF7);                                // mov di, si
        B(0xD1); B(0xE7);                                // shl di, 1 (2 * k)
        B(0x01); B(0xC7);                                // add di, ax
        B(0x81); B(0xE7); W(0x3FFF);                     // and di, 3FFFh
        B(0x89); B(0x3E); W(VA(addr));                   // mov [addr], di
        B(0xC6); B(0x06); W(VA(latch_full)); B(0);       // mov byte [latch_full], 0
        // Convert k 12-bit GG colors from ES:[BX] into vdp.cram and drc_st.pal
        B(0x89); B(0xC7);                                // mov di, ax (va)
        B(0x83); B(0xE7); B(0x3E);                       // and di, 3Eh
        B(0x56);                                         // push si (k)
        B(0x89); B(0xDE);                                // mov si, bx
        B(0xC1); B(0xC6); B(4);                          // rol si, 4
        B(0x83); B(0xE6); B(14);                         // and si, 14
        B(0x8E); B(0x84); W(SA(segtab));                 // mov es, [si + segtab]
        B(0x5E);                                         // pop si (k)
        // Fast path: if all k words fit in 64-byte CRAM and already match, skip conversion
        B(0x89); B(0xF0);                                // mov ax, si (k)
        B(0xD1); B(0xE0);                                // shl ax, 1 (2 * k)
        B(0x01); B(0xF8);                                // add ax, di ((va & 3Eh) + 2*k)
        B(0x83); B(0xF8); B(64);                         // cmp ax, 64
        uint8_t *cr_wrap = jcc8(0x77);                   // ja do_clp
        B(0x51); B(0x56); B(0x57);                       // push cx, si, di
        B(0x89); B(0xF1);                                // mov cx, si (k words)
        B(0x89); B(0xDE);                                // mov si, bx
        B(0x81); B(0xC7); W(VA(cram));                   // add di, cram
        B(0x06); B(0x1E); B(0x06); B(0x1F); B(0x07);     // push es; push ds; push es; pop ds; pop es
        B(0xFC);                                         // cld
        B(0xF3); B(0xA7);                                // repe cmpsw
        B(0x06); B(0x1F); B(0x07);                       // push es; pop ds; pop es (keeps ZF)
        B(0x5F); B(0x5E); B(0x59);                       // pop di, si, cx (keeps ZF)
        uint8_t *cr_diff = jcc8(0x75);                   // jne do_clp
        B(0x01); B(0xF3); B(0x01); B(0xF3);              // add bx, si; add bx, si (HL += 2*k)
        uint8_t *cr_same = jcc8(0xEB);                   // jmp cram_done
        land8(cr_wrap); land8(cr_diff);
        B(0x51);                                         // push cx (save BC)
        B(0x89); B(0xF1);                                // mov cx, si (k)
        uint8_t *clp = o;
        B(0x26); B(0x8B); B(0x07);                       // clp: mov ax, es:[bx]
        B(0x80); B(0xE4); B(0x0F);                       // and ah, 0Fh
        B(0x3B); B(0x85); W(VA(cram));                   // cmp ax, [di + cram]
        uint8_t *csame = jcc8(0x74);                     // je csame
        B(0x89); B(0x85); W(VA(cram));                   // mov [di + cram], ax
        B(0x86); B(0xC4);                                // xchg al, ah
        B(0x89); B(0xC6);                                // mov si, ax
        B(0x25); W(0x0F0F);                              // and ax, 0F0Fh
        B(0x81); B(0xE6); W(0xF000);                     // and si, F000h
        B(0xC1); B(0xEE); B(8);                          // shr si, 8
        B(0x09); B(0xF0);                                // or ax, si
        B(0x89); B(0x85); W(SA(pal));                    // mov [di + pal], ax
        B(0xC6); B(0x06); W(SA(pal_dirty)); B(1);        // mov byte [pal_dirty], 1
        land8(csame);
        B(0x83); B(0xC3); B(2);                          // add bx, 2
        B(0x83); B(0xC7); B(2);                          // add di, 2
        B(0x83); B(0xE7); B(0x3E);                       // and di, 3Eh
        B(0x49);                                         // dec cx
        B(0x75); B((uint8_t) (clp - (o + 1)));           // jnz clp
        B(0x59);                                         // pop cx (restore BC)
        land8(cr_same);
    }
    if (vram_to_pop) {
        uint16_t rv = (uint16_t) (o - (vram_to_pop + 2));
        vram_to_pop[0] = (uint8_t) rv;
        vram_to_pop[1] = (uint8_t) (rv >> 8);
    }
#endif
    {
        uint16_t r_ = (uint16_t) (o - (to_done_pop + 2));
        to_done_pop[0] = (uint8_t) r_;
        to_done_pop[1] = (uint8_t) (r_ >> 8);
    }
    B(0x58);                                             // done_pop: pop ax (restore Z80 F!)
    {
        uint16_t r_ = (uint16_t) (o - (to_done_nopop + 2));
        to_done_nopop[0] = (uint8_t) r_;
        to_done_nopop[1] = (uint8_t) (r_ >> 8);
    }
}

/*
 * Consecutive LD A,(rr) / OUT (BEh),A / INC rr steps (with optional
 * PUSH rr2 / POP rr2 delay pairs in between): Sonic GG's compressed tile
 * loader (04C0, 048E, 04B9, ~23% of the frame) writes 4-byte tile rows
 * this way, taking ~420 cycles per row via 4 separate vram_fast + seg_hl
 * / seg_si + 3 PUSH/POP delays.
 *
 * Returns how many instructions from ins[i] form a run of k >= 3 bytes
 * (0: none), filling *out_k (bytes, 3..8), *out_src (x86 16-bit reg:
 * X_BX/X_CX/X_DX), *out_push_reg (0xFF if none, else X_CX/X_DX/X_BX of
 * the last PUSH/POP pair), *out_push_delta (how much src advanced after
 * that last PUSH if push_reg == src, else 0), and *out_np (count of
 * PUSH/POP pairs, for exact Z80 cycle accounting).
 */
static int vcopy_at(int i, int n, uint8_t *out_k, uint8_t *out_src,
                    uint8_t *out_push_reg, uint8_t *out_push_delta, uint8_t *out_np) {
    // (LOW_SP: its last PUSH is written at [bp + ram], not in low RAM)
    if (FLAT || env->no_fast || LOW_SP || !env->vdp_addr || !env->cls_off || i + 9 > n)
        return 0;
    const ins_t *I = &ins[i];
    if (I->pre || I->dyn || I->trace || I->step || I->term)
        return 0;
    uint8_t ld_op = I->op, inc_op, src_reg;
    if (ld_op == 0x7E) { inc_op = 0x23; src_reg = X_BX; }        // HL
    else if (ld_op == 0x0A) { inc_op = 0x03; src_reg = X_CX; }   // BC
    else if (ld_op == 0x1A) { inc_op = 0x13; src_reg = X_DX; }   // DE
    else return 0;

    int j = i;
    uint8_t k = 0, np = 0, push_reg = 0xFF, last_push_step = 0;
    while (k < 8 && j + 3 <= n) {
        const ins_t *a = &ins[j], *b = &ins[j + 1], *c = &ins[j + 2];
        if (a->pre || a->op != ld_op || a->dyn || a->trace || a->step || a->term)
            break;
        if (b->pre || b->op != 0xD3 || (b->nn & 0xC1) != 0x80
            || b->dyn || b->trace || b->step || b->term)
            break;
        if (c->pre || c->op != inc_op || c->dyn || c->trace || c->step || c->term)
            break;
        j += 3;
        k++;
        // Optional PUSH rr2 / POP rr2 delay pair (BC, DE, or HL)
        if (j + 2 <= n) {
            const ins_t *p = &ins[j], *q = &ins[j + 1];
            if (!p->pre && !q->pre && !p->dyn && !q->dyn && !p->trace && !q->trace
                && !p->step && !q->step && !p->term && !q->term
                && ((p->op == 0xC5 && q->op == 0xC1)
                    || (p->op == 0xD5 && q->op == 0xD1)
                    || (p->op == 0xE5 && q->op == 0xE1))) {
                push_reg = r16x[(p->op >> 4) & 3];
                last_push_step = k;   // src has been incremented k times here
                np++;
                j += 2;
            }
        }
    }
    if (k < 3)
        return 0;
    *out_k = k;
    *out_src = src_reg;
    *out_push_reg = push_reg;
    *out_push_delta = (push_reg == src_reg) ? (uint8_t) (k - last_push_step) : 0;
    *out_np = np;
    return j - i;
}

static int emit_vcopy(int i, int span, uint8_t k, uint8_t src_reg,
                      uint8_t push_reg, uint8_t push_delta, uint8_t np) {
    // None of LD A,(rr), OUT (BE),A, INC rr, PUSH/POP rr2 alters Z80 flags:
    // materialize into AH if any flag is live after the run, then keep AH untouched.
    clobber(live_out[i + span - 1]);
    hl_es = 0;

    uint8_t *f[6];
    uint8_t nf = 0;
    // 1. Not CRAM
    B(0x80); B(0x3E); W(VA(code)); B(3);                 // cmp byte [code], 3
    f[nf++] = jcc8(0x74);                                // je fail
    // 2. Source [src .. src + k - 1] stays inside one 8 KiB slice
    B(0x89); B(0xC6 | (src_reg << 3));                   // mov si, src
    B(0x81); B(0xE6); W(0x1FFF);                         // and si, 1FFFh
    B(0x81); B(0xFE); W((uint16_t) (0x2000 - k));        // cmp si, 2000h - k
    f[nf++] = jcc8(0x77);                                // ja fail
    // 3. If PUSH/POP present, ensure [src .. src + k - 1] does not overlap
    //    [SP - 2 .. SP - 1] modulo 8 KiB (covers the E000-FFFF work RAM mirror)
    if (push_reg != 0xFF) {
        B(0x8D); B(0x76); B(0xFF);                       // lea si, [bp - 1]
        B(0x29); B(0xC6 | (src_reg << 3));               // sub si, src
        B(0x81); B(0xE6); W(0x1FFF);                     // and si, 1FFFh
        B(0x83); B(0xFE); B(k);                          // cmp si, k
        f[nf++] = jcc8(0x76);                            // jbe fail
    }
    // 4. VRAM address and page classes of first and last byte (AL is dead: overwritten by LD A,(rr))
    B(0x8B); B(0x36); W(VA(addr));                       // mov si, [addr]
    B(0x81); B(0xE6); W(0x3FFF);                         // and si, 3FFFh
    B(0x89); B(0xF7);                                    // mov di, si
    B(0xC1); B(0xEF); B(8);                              // shr di, 8
    B(0x8A); B(0x85); W(SA(vram_class));                 // mov al, [di + class]
    B(0x8D); B(0x7C); B((uint8_t) (k - 1));              // lea di, [si + k - 1]
    B(0xC1); B(0xEF); B(8);                              // shr di, 8
    B(0x0A); B(0x85); W(SA(vram_class));                 // or al, [di + class]
    B(0xA8); B(0x13);                                    // test al, 13h (wrap, NT, SAT)
    f[nf++] = jcc8(0x75);                                // jnz fail
    // 5. Deferred log (bit 3 set) vs plain VRAM (class == 0)
    B(0xA8); B(0x08);                                    // test al, 8
    uint8_t *plain = jcc8(0x74);                         // jz plain_vram
    // Deferred: try appending to open log entry (log_next)
    B(0x8B); B(0x3E); W(SA(log_top));                    // mov di, [log_top]
    B(0x3B); B(0x36); W(SA(log_next));                   // cmp si, [log_next]
    uint8_t *new1 = jcc8(0x75);                          // jne new_entry
    B(0x8B); B(0x36); W(SA(log_last));                   // mov si, [log_last]
    B(0x80); B(0x7C); B(0x02); B((uint8_t) (254 - k));   // cmp byte [si + 2], 254 - k
    uint8_t *new2 = jcc8(0x77);                          // ja new_entry
    B(0x83); B(0xC7); B(k);                              // add di, k
    B(0x3B); B(0x3E); W(SA(log_end));                    // cmp di, [log_end]
    f[nf++] = jcc8(0x77);                                // ja fail (log full -> fallback)
    B(0x89); B(0x3E); W(SA(log_top));                    // mov [log_top], di
    B(0x83); B(0xEF); B(k);                              // sub di, k (DI = dst in log)
    B(0x80); B(0x44); B(0x02); B(k);                     // add byte [si + 2], k
    B(0x83); B(0x06); W(SA(log_next)); B(k);             // add word [log_next], k
    uint8_t *copy1 = jcc8(0xEB);                         // jmp copy_bytes

    // Mid-point trampoline to fallback (reachable by short jumps both forward and backward)
    for (uint8_t m = 0; m < nf; m++) land8(f[m]);
    uint8_t *fail_tramp = o;
    B(0xE9); W(0);                                       // jmp fallback
    uint8_t *to_fallback = o - 2;

    // New log entry
    land8(new1); land8(new2);
    B(0x8B); B(0x36); W(VA(addr));                       // mov si, [addr]
    B(0x81); B(0xE6); W(0x3FFF);                         // and si, 3FFFh
    B(0x83); B(0xC7); B((uint8_t) (k + 3));              // add di, k + 3
    B(0x3B); B(0x3E); W(SA(log_end));                    // cmp di, [log_end]
    B(0x77); B((uint8_t) (fail_tramp - (o + 1)));        // ja fail_tramp (backwards)
    B(0x89); B(0x3E); W(SA(log_top));                    // mov [log_top], di
    B(0x83); B(0xEF); B((uint8_t) (k + 3));              // sub di, k + 3
    B(0x89); B(0x3E); W(SA(log_last));                   // mov [log_last], di
    B(0x89); B(0x35);                                    // mov [di], si (VRAM addr)
    B(0xC6); B(0x45); B(0x02); B(k);                     // mov byte [di + 2], k
    B(0x83); B(0xC7); B(0x03);                           // add di, 3 (DI = dst in log)
    B(0x83); B(0xC6); B(k);                              // add si, k
    B(0x89); B(0x36); W(SA(log_next));                   // mov [log_next], si
    uint8_t *copy2 = jcc8(0xEB);                         // jmp copy_bytes

    // Plain VRAM (not deferred)
    land8(plain);
    B(0x8D); B(0xBC); W(env->vram_addr);                 // lea di, [si + vram]

    // Copy k bytes from ES:[src] to DS:[di], advance src += k, set AL = last byte
    land8(copy1); land8(copy2);
    if (src_reg != X_BX) { B(0x87); B(0xC3 | (src_reg << 3)); }   // xchg bx, src
    B(0x89); B(0xDE);                                    // mov si, bx
    B(0xC1); B(0xC6); B(4);                              // rol si, 4
    B(0x83); B(0xE6); B(14);                             // and si, 14
    B(0x8E); B(0x84); W(SA(segtab));                     // mov es, [si + segtab]
    for (uint8_t m = 0; m + 1 < k; m += 2) {
        if (m == 0) {
            B(0x26); B(0x8B); B(0x37);                   // mov si, es:[bx]
            B(0x89); B(0x35);                            // mov [di], si
        } else {
            B(0x26); B(0x8B); B(0x77); B(m);             // mov si, es:[bx + m]
            B(0x89); B(0x75); B(m);                      // mov [di + m], si
        }
    }
    if (k & 1) {
        B(0x26); B(0x8A); B(0x47); B((uint8_t) (k - 1)); // mov al, es:[bx + k - 1]
        B(0x88); B(0x45); B((uint8_t) (k - 1));          // mov [di + k - 1], al
    } else {
        B(0x26); B(0x8A); B(0x47); B((uint8_t) (k - 1)); // mov al, es:[bx + k - 1]
    }
    B(0x83); B(0xC3); B(k);                              // add bx, k
    if (src_reg != X_BX) { B(0x87); B(0xC3 | (src_reg << 3)); }   // xchg bx, src
    // Update VDP addr, read_buffer, latch_full
    B(0x8B); B(0x36); W(VA(addr));                       // mov si, [addr]
    B(0x83); B(0xC6); B(k);                              // add si, k
    B(0x81); B(0xE6); W(0x3FFF);                         // and si, 3FFFh
    B(0x89); B(0x36); W(VA(addr));                       // mov [addr], si
    B(0xA2); W(VA(read_buffer));                         // mov [read_buffer], al
    B(0xC6); B(0x06); W(VA(latch_full)); B(0);           // mov byte [latch_full], 0
    // Observable stack write of the last PUSH rr2 / POP rr2 delay pair
    if (push_reg != 0xFF) {
        uint16_t sp_disp = (uint16_t) (env->ram_delta - 2);
        if (push_delta == 0) {
            B(0x89); B(0x86 | (push_reg << 3)); W(sp_disp);       // mov [bp + ram - 2], rr2
        } else if (push_reg == X_BX) {
            B(0x8D); B(0x77); B((uint8_t) (0u - push_delta));     // lea si, [bx - delta]
            B(0x89); B(0xB6); W(sp_disp);                         // mov [bp + ram - 2], si
        } else {
            B(0x89); B(0xC6 | (push_reg << 3));                   // mov si, rr2
            B(0x83); B(0xEE); B(push_delta);                      // sub si, delta
            B(0x89); B(0xB6); W(sp_disp);                         // mov [bp + ram - 2], si
        }
    }
    B(0xE9); W(0);                                       // jmp done
    uint8_t *to_done = o - 2;

    // Fallback: emit the original instructions (inline cold paths to avoid
    // blowing the block's rel8 cold tail on a never-taken fallback)
    {
        uint16_t r_ = (uint16_t) (o - (to_fallback + 2));
        to_fallback[0] = (uint8_t) r_;
        to_fallback[1] = (uint8_t) (r_ >> 8);
    }
    uint8_t saved_cold = cold_off;
    uint16_t cyc0 = cyc;
    cold_off = 1;
    fkind = K_AH; cf_valid = 0; hl_es = 0;
    for (int j = i; j < i + span; j++)
        if (!emit(j)) {
            cold_off = saved_cold;
            return 0;
        }
    clobber(live_out[i + span - 1]);
    cold_off = saved_cold;
    {
        uint16_t r_ = (uint16_t) (o - (to_done + 2));
        to_done[0] = (uint8_t) r_;
        to_done[1] = (uint8_t) (r_ >> 8);
    }
    fkind = K_AH; cf_valid = 0; hl_es = 0;
    cyc = (uint16_t) (cyc0 + k * 24 + np * 21);
    return 1;
}

/*
 * Constant VRAM fill loop:
 *   (XOR A | LD A,n | LD A,r) / OUT (BEh),A / DEC rr / LD A,hi|lo / OR lo|hi / (JR|JP) NZ,start
 * (Micro Machines B340 and B351: ~9.5% of the pre-G10a frame, ~16% after G10a).
 * Skips k = min((uint16_t)(rr - 1), 254, page_rem, log_room, floor((cycles - 1) / T))
 * full turns using REP STOSW/STOSB (one 256-byte VRAM page at a time, no wrap),
 * then falls into the normal 1-turn body so the final turn leaves exact A, flags,
 * rr, VDP state, and interrupt timing.
 */
static void emit_vfill(void) {
    if (FLAT || env->no_fast || !env->vdp_addr)
        return;
    for (int k = 0; k < 6; k++) {
        if (ins[k].pre || ins[k].step || ins[k].trace || ins[k].dyn)
            return;
        if (k < 5 && ins[k].term != T_NONE)
            return;
    }
    // ins[1]: OUT (BEh),A (VDP data port and mirrors)
    if (ins[1].op != 0xD3 || (ins[1].nn & 0xC1) != 0x80)
        return;
    // ins[2]: DEC BC (0B), DEC DE (1B), or DEC HL (2B)
    uint8_t rr_idx;
    if (ins[2].op == 0x0B) rr_idx = 0;
    else if (ins[2].op == 0x1B) rr_idx = 1;
    else if (ins[2].op == 0x2B) rr_idx = 2;
    else return;
    // ins[3..4]: LD A,hi / OR lo (or LD A,lo / OR hi)
    uint8_t hi_z = (uint8_t) (rr_idx * 2), lo_z = (uint8_t) (hi_z + 1);
    if (!((ins[3].op == (0x78 | hi_z) && ins[4].op == (0xB0 | lo_z))
          || (ins[3].op == (0x78 | lo_z) && ins[4].op == (0xB0 | hi_z))))
        return;
    // ins[5]: JR NZ,start (20h) or JP NZ,start (C2h)
    uint8_t is_jr;
    if (ins[5].op == 0x20 && (uint16_t) (ins[5].pc + 2 + (int8_t) ins[5].nn) == ins[0].pc)
        is_jr = 1;
    else if (ins[5].op == 0xC2 && ins[5].nn == ins[0].pc)
        is_jr = 0;
    else
        return;
    // ins[0]: XOR A (AFh), LD A,n (3Eh), or LD A,r (78h..7Dh, r not in counter rr)
    uint8_t fill_kind, fill_val = 0, fill_xr = 0;
    uint8_t op0 = ins[0].op;
    if (op0 == 0xAF) {
        fill_kind = 0;
    } else if (op0 == 0x3E) {
        fill_kind = 1;
        fill_val = (uint8_t) ins[0].nn;
    } else if (op0 >= 0x78 && op0 <= 0x7D && ((op0 & 7) >> 1) != rr_idx) {
        fill_kind = 2;
        fill_xr = r8x[op0 & 7];
    } else {
        return;
    }

    uint8_t T = (uint8_t) ((fill_kind == 1 ? 7 : 4) + 11 + 6 + 4 + 4 + (is_jr ? 12 : 10));
    uint8_t rr_reg = r16x[rr_idx];

    // AH holds the Z80 flags at block entry and is used below for the page
    // class: saved here, restored at the end (on every path)
    B(0x88); B(0x26); W(SA(arg));                        // mov [arg], ah
    // Guard: need cycles > T, not CRAM, and rr != 1 (M = (uint16_t)(rr - 1) > 0)
    B(0x8B); B(0x3E); W(SA(cycles));                     // mov di, [cycles]
    B(0x83); B(0xFF); B(T);                              // cmp di, T
    uint8_t *d0 = jcc8(0x7E);                            // jle done0
    B(0x80); B(0x3E); W(VA(code)); B(3);                 // cmp byte [code], 3
    uint8_t *d1 = jcc8(0x74);                            // je done0 (CRAM)
    B(0x89); B(0xC6 | (rr_reg << 3));                    // mov si, rr
    B(0x4E);                                             // dec si (M = (uint16_t)(rr - 1))
    uint8_t *d2 = jcc8(0x74);                            // jz done0 (rr == 1)
    B(0x81); B(0xFE); W(254);                            // cmp si, 254
    B(0x76); B(0x03); B(0xBE); W(254);                   // jbe +3; mov si, 254

    // Check VRAM page class and clamp SI to remaining bytes in this 256-byte page
    B(0xA1); W(VA(addr));                                // mov ax, [addr]
    B(0x25); W(0x3FFF);                                  // and ax, 3FFFh (va)
    B(0x89); B(0xC7);                                    // mov di, ax
    B(0xC1); B(0xEF); B(8);                              // shr di, 8 (page 0..63)
    B(0x8A); B(0xA5); W(SA(vram_class));                 // mov ah, [di + class]
    B(0xF6); B(0xC4); B(0x01);                           // test ah, 1 (name table)
    uint8_t *d3 = jcc8(0x75);                            // jnz done0
    B(0x89); B(0xC7);                                    // mov di, ax
    B(0x81); B(0xE7); W(0x00FF);                         // and di, 00FFh (va & FFh)
    B(0xF7); B(0xDF);                                    // neg di
    B(0x81); B(0xC7); W(0x0100);                         // add di, 0100h (page_rem = 1..256)
    B(0x39); B(0xFE);                                    // cmp si, di
    B(0x76); B(0x02); B(0x89); B(0xFE);                  // jbe +2; mov si, di

    // If deferred (bit 3 of AH), clamp SI to available log payload room
    B(0xF6); B(0xC4); B(0x08);                           // test ah, 8
    uint8_t *live_j = jcc8(0x74);                        // jz check_cycles
    B(0xF6); B(0xC4); B(0x02);                           // test ah, 2 (defensive)
    uint8_t *d4 = jcc8(0x75);                            // jnz done0
    B(0x8B); B(0x3E); W(SA(log_end));                    // mov di, [log_end]
    B(0x2B); B(0x3E); W(SA(log_top));                    // sub di, [log_top]
    uint8_t *d5 = jcc8(0x72);                            // jb done0
    B(0x83); B(0xFF); B(4);                              // cmp di, 4
    uint8_t *d6 = jcc8(0x72);                            // jb done0
    B(0x83); B(0xEF); B(3);                              // sub di, 3 (max payload >= 1)
    B(0x39); B(0xFE);                                    // cmp si, di
    B(0x76); B(0x02); B(0x89); B(0xFE);                  // jbe +2; mov si, di
    uint8_t *to_chk = jcc8(0xEB);                        // jmp check_cycles

    // Mid-point bailout trampoline (within rel8 of d0..d6)
    land8(d0); land8(d1); land8(d2); land8(d3); land8(d4); land8(d5); land8(d6);
    B(0xE9); W(0);                                       // jmp done
    uint8_t *to_done = o - 2;

    // Budget check: fast path without DIV when k * T < [cycles]
    land8(live_j); land8(to_chk);
    B(0x6B); B(0xFE); B(T);                              // imul di, si, T (<= 11176)
    B(0x39); B(0x3E); W(SA(cycles));                     // cmp [cycles], di
    uint8_t *have_k = jcc8(0x7F);                        // jg have_k
    B(0x50); B(0x52);                                    // push ax (AH=class); push dx (Z80 DE)
    B(0xA1); W(SA(cycles));                              // mov ax, [cycles]
    B(0x48);                                             // dec ax (cycles - 1 >= T)
    B(0x31); B(0xD2);                                    // xor dx, dx
    B(0xBF); W(T);                                       // mov di, T
    B(0xF7); B(0xF7);                                    // div di (AX = k_max >= 1)
    B(0x89); B(0xC6);                                    // mov si, ax
    B(0x6B); B(0xFE); B(T);                              // imul di, si, T
    B(0x5A); B(0x58);                                    // pop dx; pop ax

    // Apply cycles and rr updates, then set up DI = destination in log or VRAM
    land8(have_k);
    B(0x29); B(0x3E); W(SA(cycles));                     // sub [cycles], di
    B(0x29); B(0xF0 | rr_reg);                           // sub rr, si
    B(0xF6); B(0xC4); B(0x08);                           // test ah, 8
    uint8_t *do_live = jcc8(0x74);                       // jz do_live

    // Deferred log entry: [addr(2), len(1), k bytes]
    B(0xA1); W(VA(addr));                                // mov ax, [addr]
    B(0x25); W(0x3FFF);                                  // and ax, 3FFFh (va)
    B(0x8B); B(0x3E); W(SA(log_top));                    // mov di, [log_top]
    B(0x89); B(0x3E); W(SA(log_last));                   // mov [log_last], di
    B(0x89); B(0x05);                                    // mov [di], ax (va)
    B(0x01); B(0xF0);                                    // add ax, si (va + k)
    B(0x25); W(0x3FFF);                                  // and ax, 3FFFh
    B(0xA3); W(VA(addr));                                // mov [addr], ax
    B(0x89); B(0xF0);                                    // mov ax, si (AL = k)
    B(0x88); B(0x45); B(0x02);                           // mov [di + 2], al
    B(0x83); B(0xC7); B(0x03);                           // add di, 3 (dst in log)
    B(0x89); B(0xF8);                                    // mov ax, di
    B(0x01); B(0xF0);                                    // add ax, si (old_top + 3 + k)
    B(0xA3); W(SA(log_top));                             // mov [log_top], ax
    B(0xC7); B(0x06); W(SA(log_next)); W(0xFFFF);        // mov word [log_next], FFFFh
    uint8_t *to_fill = jcc8(0xEB);                       // jmp do_fill

    // Live VRAM (plain tile data or sprite table)
    land8(do_live);
    B(0xF6); B(0xC4); B(0x02);                           // test ah, 2 (sprite table)
    B(0x74); B(0x05);                                    // jz +5
    B(0xC6); B(0x06); W(SA(sprites_dirty)); B(1);        // mov byte [sprites_dirty], 1
    B(0x8B); B(0x3E); W(VA(addr));                       // mov di, [addr]
    B(0x81); B(0xE7); W(0x3FFF);                         // and di, 3FFFh (va)
    B(0x89); B(0xF8);                                    // mov ax, di
    B(0x01); B(0xF0);                                    // add ax, si (va + k)
    B(0x25); W(0x3FFF);                                  // and ax, 3FFFh
    B(0xA3); W(VA(addr));                                // mov [addr], ax
    B(0x81); B(0xC7); W(env->vram_addr);                 // add di, vram_addr

    // Fill k bytes at ES:DI (DS = ES = 0) using REP STOSW + optional STOSB
    land8(to_fill);
    if (fill_kind == 0) { B(0xB0); B(0); }               // mov al, 0
    else if (fill_kind == 1) { B(0xB0); B(fill_val); }   // mov al, imm
    else { B(0x88); B(0xC0 | (fill_xr << 3)); }          // mov al, r
    B(0xA2); W(VA(read_buffer));                         // mov [read_buffer], al
    B(0xC6); B(0x06); W(VA(latch_full)); B(0);           // mov byte [latch_full], 0
    B(0x51);                                             // push cx
    B(0x89); B(0xF1);                                    // mov cx, si (k)
    B(0x1E); B(0x07);                                    // push ds; pop es
    B(0xFC);                                             // cld
    B(0x88); B(0xC4);                                    // mov ah, al
    B(0xD1); B(0xE9);                                    // shr cx, 1
    B(0xF3); B(0xAB);                                    // rep stosw
    B(0x73); B(0x01);                                    // jnc +1
    B(0xAA);                                             // stosb
    B(0x59);                                             // pop cx

    {
        uint16_t r_ = (uint16_t) (o - (to_done + 2));
        to_done[0] = (uint8_t) r_;
        to_done[1] = (uint8_t) (r_ >> 8);
    }
    B(0x8A); B(0x26); W(SA(arg));                        // done: mov ah, [arg]
}

/*
 * Sonic 1 (SMS 3539-355F) software sprite-buffer builder loop:
 *   EXX / LD A,H / AND A / JR NZ,+1Bh /
 *   LD A,(BC) / CP n / JR NC,+16h /
 *   LD DE,(nn) / LD A,L / LD (DE),A / INC E / EXX / LD A,E / EXX /
 *   LD (DE),A / INC E / LD A,(BC) / LD (DE),A / INC E / LD (nn),DE / INC (IY+d) /
 *   INC BC / LD DE,00ss / ADD HL,DE / EXX / DJNZ -40
 * Runs up to min((uint8_t)(B - 1), slice_rem) full taken turns while cycles > 203
 * (stopping before the final turn and before any intermediate block exit can run
 * out of cycles), then falls through to normal code at 3539 for exact final-turn
 * flags, registers, and interrupt timing. Preserves AX (AL and Z80 F in AH) on
 * every path.
 */
#ifndef GGSWAN_COLECO
static uint8_t sonic_sat_match(uint16_t pc, uint16_t *out_ptr, int8_t *out_iyd,
                               uint8_t *out_cmp, uint8_t *out_step) {
    if (FLAT || env->no_fast || pc > 0x3FD0)
        return 0;
    for (int k = 0; k < 4; k++)
        if (ins[k].step || ins[k].dyn || ins[k].trace)
            return 0;
    static const uint8_t h0[5] = { 0xD9, 0x7C, 0xA7, 0x20, 0x1B };
    static const uint8_t mid[11] = { 0x7D, 0x12, 0x1C, 0xD9, 0x7B, 0xD9, 0x12, 0x1C, 0x0A, 0x12, 0x1C };
    for (int k = 0; k < 5; k++)
        if (rd((uint16_t) (pc + k)) != h0[k]) return 0;
    if (rd((uint16_t) (pc + 5)) != 0x0A || rd((uint16_t) (pc + 6)) != 0xFE
        || rd((uint16_t) (pc + 8)) != 0x30 || rd((uint16_t) (pc + 9)) != 0x16)
        return 0;
    if (rd((uint16_t) (pc + 10)) != 0xED || rd((uint16_t) (pc + 11)) != 0x5B)
        return 0;
    uint16_t nn_ptr = (uint16_t) (rd((uint16_t) (pc + 12)) | (rd((uint16_t) (pc + 13)) << 8));
    if (nn_ptr < 0xC000 || (nn_ptr & 0x1FFF) >= 0x1FFF)
        return 0;
    for (int k = 0; k < 11; k++)
        if (rd((uint16_t) (pc + 14 + k)) != mid[k]) return 0;
    if (rd((uint16_t) (pc + 25)) != 0xED || rd((uint16_t) (pc + 26)) != 0x53)
        return 0;
    if ((uint16_t) (rd((uint16_t) (pc + 27)) | (rd((uint16_t) (pc + 28)) << 8)) != nn_ptr)
        return 0;
    if (rd((uint16_t) (pc + 29)) != 0xFD || rd((uint16_t) (pc + 30)) != 0x34)
        return 0;
    if (rd((uint16_t) (pc + 32)) != 0x03 || rd((uint16_t) (pc + 33)) != 0x11
        || rd((uint16_t) (pc + 35)) != 0x00 || rd((uint16_t) (pc + 36)) != 0x19
        || rd((uint16_t) (pc + 37)) != 0xD9 || rd((uint16_t) (pc + 38)) != 0x10
        || rd((uint16_t) (pc + 39)) != 0xD8)
        return 0;
    *out_ptr = nn_ptr;
    *out_iyd = (int8_t) rd((uint16_t) (pc + 31));
    *out_cmp = rd((uint16_t) (pc + 7));
    *out_step = rd((uint16_t) (pc + 34));
    return 1;
}
#endif

static void emit_sonic_sat(uint16_t nn_ptr, int8_t iyd, uint8_t cmp_imm, uint8_t step_x) {
    if (o + 320 >= o_limit)
        return;
    uint16_t a_ptr = (uint16_t) ((nn_ptr & 0x1FFF) + 0xC000 + env->ram_delta);

    // 1. Fast checks before pushing anything (zero stack traffic on early bail;
    //    B == 1 exits on the very first compare without touching memory)
    uint8_t *e[8];
    uint8_t ne = 0;
    B(0x80); B(0xFD); B(1);                              // cmp ch, 1 (B == 1?)
    e[ne++] = jcc8(0x74);                                // je early_done
    B(0x81); B(0x3E); W(SA(cycles)); W(203);             // cmp word [cycles], 203
    e[ne++] = jcc8(0x7E);                                // jle early_done
    // BC' (tile source) must be in ROM (< C000h)
    B(0x8B); B(0x3E); W(ZA(c_));                         // mov di, [bc']
    B(0x81); B(0xFF); W(0xC000);                         // cmp di, C000h
    e[ne++] = jcc8(0x73);                                // jae early_done
    // IY + iyd must be in work RAM (C000h-DFFFh) and not overlap nn_ptr..nn_ptr+1
    B(0x8B); B(0x3E); W(ZA(iyl));                        // mov di, [iy]
    if (iyd) { B(0x8D); B(0x7D); B((uint8_t) iyd); }     // lea di, [di + iyd]
    B(0x81); B(0xFF); W(0xC000);                         // cmp di, C000h
    e[ne++] = jcc8(0x72);                                // jb early_done
    B(0x81); B(0xFF); W(0xE000);                         // cmp di, E000h
    e[ne++] = jcc8(0x73);                                // jae early_done
    B(0x8D); B(0xBD); W((uint16_t) (0u - nn_ptr));       // lea di, [di - nn_ptr]
    B(0x83); B(0xFF); B(2);                              // cmp di, 2
    e[ne++] = jcc8(0x72);                                // jb early_done
    // Output pointer [a_ptr] must be in work RAM (C000h-DFFFh)
    B(0x8B); B(0x3E); W(a_ptr);                          // mov di, [a_ptr]
    B(0x81); B(0xFF); W(0xC000);                         // cmp di, C000h
    e[ne++] = jcc8(0x72);                                // jb early_done
    B(0x81); B(0xFF); W(0xE000);                         // cmp di, E000h
    e[ne++] = jcc8(0x73);                                // jae early_done
    // Cap M = min((uint8_t)(B - 1), 127, slice_rem) so M * 203 <= 25781 < 32767
    B(0x89); B(0xCE);                                    // mov si, cx
    B(0xC1); B(0xEE); B(8);                              // shr si, 8 (B)
    B(0x4E);                                             // dec si
    B(0x81); B(0xE6); W(0x00FF);                         // and si, FFh (M)
    B(0x83); B(0xFE); B(127);                            // cmp si, 127
    B(0x76); B(3); B(0xBE); W(127);                      // jbe +3; mov si, 127
    B(0x8B); B(0x3E); W(ZA(c_));                         // mov di, [bc']
    B(0x81); B(0xE7); W(0x1FFF);                         // and di, 1FFFh
    B(0xF7); B(0xDF);                                    // neg di
    B(0x81); B(0xC7); W(0x2000);                         // add di, 2000h (slice_rem)
    B(0x39); B(0xFE);                                    // cmp si, di
    B(0x76); B(2); B(0x89); B(0xFE);                     // jbe +2; mov si, di
    uint8_t *enter = jcc8(0xEB);                         // jmp enter

    // Early trampoline (nothing pushed)
    for (uint8_t m = 0; m < ne; m++) land8(e[m]);
    B(0xE9); W(0);                                       // jmp done_nopop
    uint8_t *to_done_nopop = o - 2;

    // 2. Save Z80 regs (zero local stack frame: all loop state stays in registers!)
    //    Saved on stack: [sp+0]=bp [sp+2]=dx [sp+4]=cl [sp+5]=ch(B) [sp+6]=bx [sp+8]=ax
    land8(enter);
    B(0x50); B(0x53); B(0x51); B(0x52); B(0x55);         // push ax, bx, cx, dx, bp
    // Budget cap: k = min(SI, floor((cycles - 1) / 203)); fast path skips DIV
    B(0x69); B(0xFE); W(203);                            // imul di, si, 203 (<= 25781)
    B(0x39); B(0x3E); W(SA(cycles));                     // cmp [cycles], di
    uint8_t *cyc_ok = jcc8(0x7F);                        // jg cyc_ok
    B(0x52);                                             // push dx (save Y in DL)
    B(0xA1); W(SA(cycles));                              // mov ax, [cycles]
    B(0x48);                                             // dec ax (cycles - 1 >= 203)
    B(0x31); B(0xD2);                                    // xor dx, dx
    B(0xBE); W(203);                                     // mov si, 203
    B(0xF7); B(0xF6);                                    // div si (AX = k_max >= 1)
    B(0x89); B(0xC6);                                    // mov si, ax
    B(0x5A);                                             // pop dx (restore Y in DL)
    land8(cyc_ok);
    B(0x89); B(0x36); W(SA(arg));                        // mov [arg], si (k)
    // Register allocation in inner loop:
    //   CH = Y (main E), CL = turns_left, DX = HL', BX = ptr, ES:SI = BC',
    //   BP = iy_iram (SS = DS = 0), DI = cyc_used
    B(0x89); B(0xF1);                                    // mov cx, si (CL = k)
    B(0x88); B(0xD5);                                    // mov ch, dl (CH = Y)
    B(0x8B); B(0x1E); W(a_ptr);                          // mov bx, [a_ptr] (ptr)
    B(0x8B); B(0x2E); W(ZA(iyl));                        // mov bp, [iy]
    B(0x81); B(0xC5); W((uint16_t) ((int16_t) iyd + env->ram_delta)); // add bp, iyd + ram
    B(0x8B); B(0x16); W(ZA(l_));                         // mov dx, [hl'] (DH=H', DL=L')
    B(0x8B); B(0x36); W(ZA(c_));                         // mov si, [bc'] (tile ptr)
    B(0x89); B(0xF7);                                    // mov di, si
    B(0xC1); B(0xC7); B(4);                              // rol di, 4
    B(0x83); B(0xE7); B(14);                             // and di, 14
    B(0x8E); B(0x85); W(SA(segtab));                     // mov es, [di + segtab]
    B(0x31); B(0xFF);                                    // xor di, di (cyc_used = 0)

    // 3. Register-only inner loop (zero stack accesses per turn)
    uint16_t lp_off = here();
    B(0x84); B(0xF6);                                    // test dh, dh (H' == 0?)
    uint8_t *sk_h = jcc8(0x75);                          // jne skip_h
    B(0x26); B(0x8A); B(0x04);                           // mov al, es:[si] (tile)
    B(0x3C); B(cmp_imm);                                 // cmp al, cmp_imm (FEh)
    uint8_t *sk_t = jcc8(0x73);                          // jae skip_t
    // Emit sprite (203 cycles): guard no BL wrap and no overlap with nn_ptr..nn_ptr+1
    B(0x80); B(0xFB); B(0xFD);                           // cmp bl, FDh
    uint8_t *b1 = jcc8(0x77);                            // ja burst_end
    B(0x81); B(0xFB); W((uint16_t) (nn_ptr - 2));        // cmp bx, nn_ptr - 2
    uint8_t *no_ov = jcc8(0x72);                         // jb no_ov
    B(0x81); B(0xFB); W((uint16_t) (nn_ptr + 1));        // cmp bx, nn_ptr + 1
    uint8_t *b2 = jcc8(0x76);                            // jbe burst_end
    land8(no_ov);
    B(0x88); B(0x87); W((uint16_t) (env->ram_delta + 2)); // mov [bx + ram + 2], al (tile)
    B(0x88); B(0xD0);                                    // mov al, dl (L')
    B(0x88); B(0xEC);                                    // mov ah, ch (Y)
    B(0x89); B(0x87); W(env->ram_delta);                 // mov [bx + ram], ax (X, Y)
    B(0x83); B(0xC3); B(3);                              // add bx, 3
    B(0xFE); B(0x46); B(0);                              // inc byte [bp + 0] (iy_iram)
    B(0x81); B(0xC7); W(203);                            // add di, 203
    uint8_t *n1 = jcc8(0xEB);                            // jmp next_turn
    land8(sk_h);
    B(0x83); B(0xC7); B(68);                             // add di, 68
    uint8_t *n2 = jcc8(0xEB);                            // jmp next_turn
    land8(sk_t);
    B(0x83); B(0xC7); B(89);                             // add di, 89
    land8(n1); land8(n2);
    B(0x46);                                             // inc si (BC'++)
    B(0x83); B(0xC2); B(step_x);                         // add dx, step_x (HL' += 8)
    B(0xFE); B(0xC9);                                    // dec cl
    B(0x75); B((uint8_t) (lp_off - (here() + 1)));       // jnz lp

    // 4. Commit if done > 0
    land8(b1); land8(b2);
    B(0xA0); W(SA(arg));                                 // mov al, [arg] (k)
    B(0x28); B(0xC8);                                    // sub al, cl (done)
    uint8_t *no_c = jcc8(0x74);                          // jz no_commit
    B(0x29); B(0x3E); W(SA(cycles));                     // sub [cycles], di
    B(0x89); B(0x36); W(ZA(c_));                         // mov [bc'], si
    B(0xC7); B(0x06); W(ZA(e_)); W(step_x);              // mov word [de'], step_x
    B(0x89); B(0x16); W(ZA(l_));                         // mov [hl'], dx
    B(0x89); B(0x1E); W(a_ptr);                          // mov [a_ptr], bx
    B(0x89); B(0xE5);                                    // mov bp, sp
    B(0x28); B(0x46); B(5);                              // sub [bp + 5], al (saved Z80 B -= done)
    land8(no_c);
    B(0x5D); B(0x5A); B(0x59); B(0x5B); B(0x58);         // pop bp, dx, cx, bx, ax
    {
        uint16_t r_ = (uint16_t) (o - (to_done_nopop + 2));
        to_done_nopop[0] = (uint8_t) r_;
        to_done_nopop[1] = (uint8_t) (r_ >> 8);
    }
}

/*
 * Sonic 1 (SMS 3543-3555) 3-byte SAT entry writer on the final turn of 3539:
 *   LD DE,(nn) / LD A,L / LD (DE),A / INC E / EXX / LD A,E / EXX /
 *   LD (DE),A / INC E / LD A,(BC) / LD (DE),A / INC E / LD (nn),DE
 * Eliminates the 2 EXX swaps and 3 separate work-RAM checks when BC < C000h,
 * [nn] in C000h-DFFFh with lo <= FDh and disjoint from nn..nn+1.
 * Only triggers when S/Z/H/P/N are dead after LD (nn),DE (3556 INC (IY+10)
 * overwrites them, reading only C which none of these 13 instructions modifies).
 * Preserves AH on every path.
 */
static int sms_sat3_at(int i, int n, uint16_t *out_nn) {
    if (FLAT || env->no_fast || i + 13 > n || (live_out[i + 12] & ~FC))
        return 0;
    static const uint8_t pat[11] = {
        0x7D, 0x12, 0x1C, 0xD9, 0x7B, 0xD9, 0x12, 0x1C, 0x0A, 0x12, 0x1C
    };
    if (ins[i].pre != 0xED || ins[i].op != 0x5B || ins[i].step || ins[i].dyn || ins[i].trace || ins[i].term)
        return 0;
    uint16_t nn = ins[i].nn;
    if (nn < 0xC000 || (nn & 0x1FFF) >= 0x1FFF)
        return 0;
    for (int k = 0; k < 11; k++) {
        const ins_t *I = &ins[i + 1 + k];
        if (I->pre || I->op != pat[k] || I->step || I->dyn || I->trace || I->term)
            return 0;
    }
    const ins_t *L = &ins[i + 12];
    if (L->pre != 0xED || L->op != 0x53 || L->nn != nn || L->step || L->dyn || L->trace || L->term)
        return 0;
    *out_nn = nn;
    return 13;
}

static int emit_sms_sat3(int i, uint16_t nn) {
    clobber(live_out[i + 12]);
    hl_es = 0;
    uint16_t a_ptr = (uint16_t) ((nn & 0x1FFF) + 0xC000 + env->ram_delta);
    uint8_t *f[5];
    uint8_t nf = 0;
    // 1. Guards before modifying AL, DX, or memory (preserves AL & AH on fallback)
    B(0x81); B(0xF9); W(0xC000);                         // cmp cx, C000h (BC in ROM)
    f[nf++] = jcc8(0x73);                                // jae fail
    B(0x8B); B(0x3E); W(a_ptr);                          // mov di, [a_ptr]
    B(0x8D); B(0xB5); W(0x4000);                         // lea si, [di + 4000h]
    B(0x81); B(0xFE); W(0x2000);                         // cmp si, 2000h
    f[nf++] = jcc8(0x73);                                // jae fail (not work RAM)
    B(0x89); B(0xFE);                                    // mov si, di
    B(0x81); B(0xE6); W(0x00FF);                         // and si, 00FFh
    B(0x81); B(0xFE); W(0x00FD);                         // cmp si, 00FDh
    f[nf++] = jcc8(0x77);                                // ja fail (E would wrap)
    B(0x81); B(0xFF); W((uint16_t) (nn - 2));            // cmp di, nn - 2
    uint8_t *no_ov = jcc8(0x72);                         // jb no_ov
    B(0x81); B(0xFF); W((uint16_t) (nn + 1));            // cmp di, nn + 1
    f[nf++] = jcc8(0x76);                                // jbe fail (overlap nn)
    land8(no_ov);
    // 2. Fast commit (preserves AH = C flag; sets AL = (BC) and DX = ptr + 3)
    B(0x89); B(0xCE);                                    // mov si, cx
    B(0xC1); B(0xC6); B(4);                              // rol si, 4
    B(0x83); B(0xE6); B(14);                             // and si, 14
    B(0x8E); B(0x84); W(SA(segtab));                     // mov es, [si + segtab]
    B(0x89); B(0xCE);                                    // mov si, cx
    B(0x88); B(0x9D); W(env->ram_delta);                 // mov [di + ram], bl (L)
    B(0xA0); W(ZA(e_));                                  // mov al, [e'] (Y)
    B(0x88); B(0x85); W((uint16_t) (env->ram_delta + 1)); // mov [di + ram + 1], al
    B(0x26); B(0x8A); B(0x04);                           // mov al, es:[si] ((BC))
    B(0x88); B(0x85); W((uint16_t) (env->ram_delta + 2)); // mov [di + ram + 2], al
    B(0x83); B(0xC7); B(3);                              // add di, 3
    B(0x89); B(0xFA);                                    // mov dx, di (DE = ptr + 3)
    B(0x89); B(0x3E); W(a_ptr);                          // mov [a_ptr], di
    B(0xE9); W(0);                                       // jmp done
    uint8_t *to_done = o - 2;

    // 3. Fallback: emit original 13 instructions inline (cold_off = 1)
    for (uint8_t m = 0; m < nf; m++) land8(f[m]);
    uint8_t saved_cold = cold_off;
    uint16_t cyc0 = cyc;
    cold_off = 1;
    fkind = K_AH; cf_valid = 0; hl_es = 0;
    for (int j = i; j < i + 13; j++)
        if (!emit(j)) {
            cold_off = saved_cold;
            return 0;
        }
    clobber(live_out[i + 12]);
    cold_off = saved_cold;
    {
        uint16_t r_ = (uint16_t) (o - (to_done + 2));
        to_done[0] = (uint8_t) r_;
        to_done[1] = (uint8_t) (r_ >> 8);
    }
    fkind = K_AH; cf_valid = 0; hl_es = 0;
    cyc = (uint16_t) (cyc0 + 96);
    return 1;
}

/*
 * Shift-and-add multiplication loop (Sonic SMS 46DE/46E3/46E4, Sonic GG 46DE):
 *   RL C / (JP NC,pc+6 | JR NC,+1) / ADD HL,DE / ADD HL,HL / DJNZ pc
 * Runs k = min((uint8_t)(B - 1), floor((cycles - 1) / (base + delta))) full
 * taken turns in a tight 7-instruction x86 loop carrying CF directly from
 * ADD HL,HL into the next RCL CL,1, then falls through to execute the final
 * turn normally (exact HL, C, B, all 6 flags, and interrupt timing).
 * Preserves AL and AH (updating only bit 0 = C when k >= 1, which RL C reads).
 */
static uint8_t rlc_mul_match(uint16_t pc, uint8_t *out_base, uint8_t *out_delta) {
    if (FLAT || env->no_fast || ins[0].step || ins[1].step || ins[0].dyn || ins[1].dyn
        || ins[0].trace || ins[1].trace)
        return 0;
    uint8_t is_jr;
    uint16_t q;
    if (ins[1].op == 0xD2) {
        if (ins[1].nn != (uint16_t) (pc + 6))
            return 0;
        is_jr = 0;
        q = (uint16_t) (pc + 5);
    } else if (ins[1].op == 0x30) {
        if ((ins[1].nn & 0xFF) != 0x01)
            return 0;
        is_jr = 1;
        q = (uint16_t) (pc + 4);
    } else {
        return 0;
    }
    // Whole loop (8 or 9 bytes) must stay in the same 16 KiB ROM slot
    if (pc >= 0xC000 || ((pc ^ (uint16_t) (q + 3)) & 0xC000))
        return 0;
    if (rd(q) != 0x19 || rd((uint16_t) (q + 1)) != 0x29 || rd((uint16_t) (q + 2)) != 0x10)
        return 0;
    if ((uint16_t) (q + 4 + (int8_t) rd((uint16_t) (q + 3))) != pc)
        return 0;
    *out_base = is_jr ? 44 : 42;
    *out_delta = is_jr ? 6 : 11;
    return 1;
}

static void emit_rlc_mul(uint8_t base, uint8_t delta) {
    uint8_t max_step = (uint8_t) (base + delta);
    // Fast bail when B == 1 (M == 0) or not enough cycles for a guaranteed turn
    B(0x80); B(0xFD); B(1);                              // cmp ch, 1
    uint8_t *d0 = jcc8(0x74);                            // je done
    B(0x83); B(0x3E); W(SA(cycles)); B(max_step);        // cmp word [cycles], max_step
    uint8_t *d1 = jcc8(0x7E);                            // jle done
    // M = (uint8_t)(B - 1) in SI (1..255); fast path skips DIV when M * max_step < cycles
    B(0x89); B(0xCE);                                    // mov si, cx
    B(0xC1); B(0xEE); B(8);                              // shr si, 8 (B)
    B(0x4E);                                             // dec si
    B(0x81); B(0xE6); W(0x00FF);                         // and si, FFh (M)
    B(0x6B); B(0xFE); B(max_step);                       // imul di, si, max_step (<= 13515)
    B(0x39); B(0x3E); W(SA(cycles));                     // cmp [cycles], di
    uint8_t *have_k = jcc8(0x7F);                        // jg have_k
    B(0x50); B(0x52);                                    // push ax; push dx
    B(0xA1); W(SA(cycles));                              // mov ax, [cycles]
    B(0x48);                                             // dec ax (cycles - 1 >= max_step)
    B(0x31); B(0xD2);                                    // xor dx, dx
    B(0xBE); W(max_step);                                // mov si, max_step
    B(0xF7); B(0xF6);                                    // div si (AX = k_max >= 1)
    B(0x89); B(0xC6);                                    // mov si, ax
    B(0x5A); B(0x58);                                    // pop dx; pop ax
    land8(have_k);
    // Commit B -= k, set DI = k, SI = k * base, load CF from AH (Z80 C)
    B(0x89); B(0x36); W(SA(arg));                        // mov [arg], si
    B(0x2A); B(0x2E); W(SA(arg));                        // sub ch, [arg] (B -= k)
    B(0x89); B(0xF7);                                    // mov di, si (k)
    B(0x6B); B(0xF6); B(base);                           // imul si, si, base
    B(0x9E);                                             // sahf (CF = Z80 C)
    uint16_t lp_off = here();
    B(0xD0); B(0xD1);                                    // lp: rcl cl, 1
    B(0x73); B(5);                                       // jnc +5
    B(0x01); B(0xD3);                                    // add bx, dx
    B(0x8D); B(0x74); B(delta);                          // lea si, [si + delta] (keeps CF!)
    B(0x01); B(0xDB);                                    // add bx, bx (sets CF for next rcl!)
    B(0x4F);                                             // dec di (keeps CF!)
    B(0x75); B((uint8_t) (lp_off - (here() + 1)));       // jnz lp (keeps CF!)
    // Write final CF back to AH bit 0 (preserving AL and AH bits 1..7), subtract cycles
    B(0x72); B(5);                                       // jc +5
    B(0x80); B(0xE4); B(0xFE);                           // and ah, FEh
    B(0xEB); B(3);                                       // jmp +3
    B(0x80); B(0xCC); B(0x01);                           // or ah, 1
    B(0x29); B(0x36); W(SA(cycles));                     // sub [cycles], si
    land8(d0); land8(d1);
}

/*
 * Sonic 1 (GG 2F33-2F44) 3-byte SAT entry writer via 6 EXX toggles:
 *   LD A,L / EXX / LD (HL),A / INC L / EXX /
 *   LD A,H / EXX / LD (HL),A / INC L / EXX /
 *   LD A,(BC) / EXX / LD (HL),A / INC L / INC (IY+d) / EXX
 * Eliminates all 6 EXX swaps (54 x86 insns) and 3 separate work-RAM checks when
 * BC < C000h, HL' in C000h-DFFFh with L' <= FDh, and IY+d in C000h-DFFFh.
 * Only triggers when flags after the 16 instructions are dead (2F47 ADD A,L).
 * Preserves AH on every path.
 */
static int gg_sat3_at(int i, int n, int8_t *out_iyd) {
    if (FLAT || env->no_fast || i + 16 > n || live_out[i + 15])
        return 0;
    static const uint8_t pat[14] = {
        0x7D, 0xD9, 0x77, 0x2C, 0xD9,
        0x7C, 0xD9, 0x77, 0x2C, 0xD9,
        0x0A, 0xD9, 0x77, 0x2C
    };
    for (int k = 0; k < 16; k++) {
        const ins_t *I = &ins[i + k];
        if (I->step || I->dyn || I->trace || I->term)
            return 0;
        if (k < 14) {
            if (I->pre || I->op != pat[k]) return 0;
        } else if (k == 14) {
            if (I->pre != 0xFD || I->cb || I->op != 0x34) return 0;
        } else {
            if (I->pre || I->op != 0xD9) return 0;
        }
    }
    *out_iyd = ins[i + 14].d;
    return 16;
}

static int emit_gg_sat3(int i, int8_t iyd) {
    clobber(0);
    hl_es = 0;
    uint8_t *f[4];
    uint8_t nf = 0;
    // 1. All guards before modifying AL or memory (preserves AL & AH on fallback)
    B(0x81); B(0xF9); W(0xC000);                         // cmp cx, C000h (BC in ROM)
    f[nf++] = jcc8(0x73);                                // jae fail
    B(0x8B); B(0x3E); W(ZA(l_));                         // mov di, [hl']
    B(0x8D); B(0xB5); W(0x4000);                         // lea si, [di + 4000h]
    B(0x81); B(0xFE); W(0x2000);                         // cmp si, 2000h
    f[nf++] = jcc8(0x73);                                // jae fail (HL' not work RAM)
    B(0x80); B(0x3E); W(ZA(l_)); B(0xFD);                // cmp byte [l_], FDh
    f[nf++] = jcc8(0x77);                                // ja fail (L' would wrap)
    B(0x8B); B(0x36); W(ZA(iyl));                        // mov si, [iy]
    B(0x8D); B(0xB4); W((uint16_t) (0x4000 + (int16_t) iyd)); // lea si, [si + iyd + 4000h]
    B(0x81); B(0xFE); W(0x2000);                         // cmp si, 2000h
    f[nf++] = jcc8(0x73);                                // jae fail (IY+d not work RAM)
    // 2. Fast commit (in exact Z80 order: [HL'..HL'+2], then INC (IY+d))
    B(0x56);                                             // push si ((IY+d) - C000h)
    B(0x89); B(0xCE);                                    // mov si, cx (BC)
    B(0xC1); B(0xC6); B(4);                              // rol si, 4
    B(0x83); B(0xE6); B(14);                             // and si, 14
    B(0x8E); B(0x84); W(SA(segtab));                     // mov es, [si + segtab]
    B(0x89); B(0xCE);                                    // mov si, cx
    B(0x26); B(0x8A); B(0x04);                           // mov al, es:[si] ((BC))
    B(0x89); B(0x9D); W(env->ram_delta);                 // mov [di + ram], bx (L, H)
    B(0x88); B(0x85); W((uint16_t) (env->ram_delta + 2)); // mov [di + ram + 2], al
    B(0x80); B(0x06); W(ZA(l_)); B(3);                   // add byte [l_], 3
    B(0x5E);                                             // pop si
    B(0xFE); B(0x84); W((uint16_t) (env->ram_delta + 0xC000)); // inc byte [si + 8000h]
    B(0x83); B(0x2E); W(SA(cycles)); B(23);              // sub word [cycles], 23 (as emit INC (IY+d))
    B(0xE9); W(0);                                       // jmp done
    uint8_t *to_done = o - 2;

    // 3. Fallback: emit original 16 instructions inline (cold_off = 1)
    for (uint8_t m = 0; m < nf; m++) land8(f[m]);
    uint8_t saved_cold = cold_off;
    uint16_t cyc0 = cyc;
    cold_off = 1;
    fkind = K_AH; cf_valid = 0; hl_es = 0;
    for (int j = i; j < i + 16; j++)
        if (!emit(j)) {
            cold_off = saved_cold;
            return 0;
        }
    clobber(0);
    cold_off = saved_cold;
    {
        uint16_t r_ = (uint16_t) (o - (to_done + 2));
        to_done[0] = (uint8_t) r_;
        to_done[1] = (uint8_t) (r_ >> 8);
    }
    fkind = K_AH; cf_valid = 0; hl_es = 0;
    cyc = (uint16_t) (cyc0 + 72);                        // 95 total (23 subtracted inline for INC (IY+d))
    return 1;
}

/*
 * 3-plane OTIR + 4th constant-byte tile-row upload loop:
 *   (LD B,3 / LD C,BEh | LD BC,03BEh) / OTIR /
 *   (XOR A | LD A,n) / OUT (BEh),A / DEC DE / (LD A,D / OR E | LD A,E / OR D) / (JR|JP) NZ,start
 * (Micro Machines D974 + D97A: ~18% of the frame including STUB_OUTI and STUB_CLS).
 * Matches when decoding the OTIR header block; checks that the trailing 6
 * instructions fit in the same slot (and within RAM_BLOCK_MAX if in work RAM,
 * extending ram_check to cover all bytes). At block entry, skips k full turns
 * into VRAM or a single deferred log entry, then falls through to execute the
 * final turn normally (exact B, C, F, read_buffer, and interrupt timing).
 */
static uint8_t otir_trow_match(int n, uint16_t pc, uint16_t p, uint8_t ram,
                               uint8_t *out_fill, uint8_t *out_step, uint16_t *out_end) {
    if (FLAT || env->no_fast || !env->vdp_addr || !env->cls_off)
        return 0;
    if (n == 3) {
        if (ins[0].pre || ins[1].pre || ins[2].pre != 0xED || ins[2].op != 0xB3 || ins[2].len != 2)
            return 0;
        if (ins[0].step || ins[1].step || ins[2].step || ins[0].dyn || ins[1].dyn || ins[2].dyn)
            return 0;
        if (ins[0].op == 0x06 && ins[0].nn == 3 && ins[1].op == 0x0E && (ins[1].nn & 0xC1) == 0x80)
            ;   // LD B,3 / LD C,BEh
        else if (ins[0].op == 0x0E && (ins[0].nn & 0xC1) == 0x80 && ins[1].op == 0x06 && ins[1].nn == 3)
            ;   // LD C,BEh / LD B,3
        else
            return 0;
    } else if (n == 2) {
        if (ins[0].pre || ins[0].op != 0x01 || ins[0].step || ins[0].dyn)
            return 0;
        if (((ins[0].nn >> 8) != 3) || ((ins[0].nn & 0xC1) != 0x80))
            return 0;
        if (ins[1].pre != 0xED || ins[1].op != 0xB3 || ins[1].len != 2 || ins[1].step || ins[1].dyn)
            return 0;
    } else {
        return 0;
    }
    // Peek the 6 trailing instructions starting at p (same 16 KiB slot, and within RAM_BLOCK_MAX if RAM)
    if (((p ^ pc) & 0xC000) || (ram && p >= 0xDFC0))
        return 0;
    uint16_t q = p;
    uint8_t op0 = rd(q);
    uint8_t fill, t_fill;
    if (op0 == 0xAF) { fill = 0; t_fill = 4; q += 1; }
    else if (op0 == 0x3E) { fill = rd(q + 1); t_fill = 7; q += 2; }
    else return 0;
    if (rd(q) != 0xD3 || (rd(q + 1) & 0xC1) != 0x80)
        return 0;
    q += 2;
    if (rd(q) != 0x1B)   // DEC DE
        return 0;
    q += 1;
    uint8_t ld_a = rd(q), or_r = rd(q + 1);
    if (!((ld_a == 0x7A && or_r == 0xB3) || (ld_a == 0x7B && or_r == 0xB2)))
        return 0;
    q += 2;
    uint8_t br = rd(q);
    uint8_t t_br;
    if (br == 0x20) {
        if ((uint16_t) (q + 2 + (int8_t) rd(q + 1)) != pc)
            return 0;
        t_br = 12;
        q += 2;
    } else if (br == 0xC2) {
        if ((uint16_t) (rd(q + 1) | (rd(q + 2) << 8)) != pc)
            return 0;
        t_br = 10;
        q += 3;
    } else {
        return 0;
    }
    if ((((q - 1) ^ pc) & 0xC000) || (ram && (uint16_t) (q - pc) > RAM_BLOCK_MAX))
        return 0;
    *out_fill = fill;
    *out_step = (uint8_t) ((n == 3 ? 14 : 10) + 58 + t_fill + 11 + 6 + 4 + 4 + t_br);
    *out_end = q;
    return 1;
}

static void emit_otir_trow(uint8_t fill, uint8_t step) {
    // Fast checks before push ax (preserves AX on early bailout)
    uint8_t *e[5];
    uint8_t ne = 0;
    B(0x80); B(0x3E); W(VA(code)); B(3);                 // cmp byte [code], 3
    e[ne++] = jcc8(0x74);                                // je early_done
    B(0x8B); B(0x3E); W(SA(cycles));                     // mov di, [cycles]
    B(0x83); B(0xFF); B(step);                           // cmp di, step
    e[ne++] = jcc8(0x7E);                                // jle early_done
    B(0x89); B(0xD6);                                    // mov si, dx (DE)
    B(0x4E);                                             // dec si (M = (uint16_t)(DE - 1))
    B(0x83); B(0xFE); B(2);                              // cmp si, 2
    e[ne++] = jcc8(0x72);                                // jb early_done
    B(0x83); B(0xFE); B(63);                             // cmp si, 63 (4*63 = 252 <= 254)
    B(0x76); B(3); B(0xBE); W(63);                       // jbe +3; mov si, 63
    // Cap k so [BX .. BX + 3*k - 1] stays inside current 8 KiB slice (zero DIV)
    B(0x89); B(0xDF);                                    // mov di, bx
    B(0x81); B(0xE7); W(0x1FFF);                         // and di, 1FFFh
    B(0xF7); B(0xDF);                                    // neg di
    B(0x81); B(0xC7); W(0x2000);                         // add di, 2000h (slice_rem)
    B(0x81); B(0xFF); W(189);                            // cmp di, 189 (3 * 63)
    uint8_t *sl_ok = jcc8(0x73);                         // jae sl_ok
    B(0xC1); B(0xEF); B(2);                              // shr di, 2 (<= slice_rem / 3)
    B(0x39); B(0xFE);                                    // cmp si, di
    B(0x76); B(2); B(0x89); B(0xFE);                     // jbe +2; mov si, di
    B(0x83); B(0xFE); B(2);                              // cmp si, 2
    e[ne++] = jcc8(0x72);                                // jb early_done
    land8(sl_ok);
    uint8_t *enter_body = jcc8(0xEB);                    // jmp enter_body

    // Mid-point early trampoline (no ax pushed yet)
    for (uint8_t m = 0; m < ne; m++) land8(e[m]);
    B(0xE9); W(0);                                       // jmp done_nopop
    uint8_t *to_done_nopop = o - 2;

    land8(enter_body);
    B(0x50);                                             // push ax (preserve AL and Z80 F in AH)
    uint8_t *d[4];
    uint8_t nd = 0;
    // VRAM address & class of current 256-byte page (AX = va)
    B(0xA1); W(VA(addr));                                // mov ax, [addr]
    B(0x25); W(0x3FFF);                                  // and ax, 3FFFh
    B(0x89); B(0xC7);                                    // mov di, ax
    B(0xC1); B(0xEF); B(8);                              // shr di, 8
    B(0xF6); B(0x85); W(SA(vram_class)); B(0x11);        // test byte [di + class], 11h (NT/wrap)
    d[nd++] = jcc8(0x75);                                // jnz done_pop
    B(0xF6); B(0x85); W(SA(vram_class)); B(0x08);        // test byte [di + class], 8 (deferred)
    uint8_t *live_ok = jcc8(0x74);                       // jz live_ok
    B(0xF6); B(0x85); W(SA(vram_class)); B(0x02);        // test byte [di + class], 2 (SAT+defer?)
    d[nd++] = jcc8(0x75);                                // jnz done_pop
    // Deferred: cap SI to (log_end - log_top - 3) / 4 (need >= 11 bytes for k >= 2)
    B(0x8B); B(0x3E); W(SA(log_end));                    // mov di, [log_end]
    B(0x2B); B(0x3E); W(SA(log_top));                    // sub di, [log_top]
    B(0x83); B(0xFF); B(11);                             // cmp di, 11
    d[nd++] = jcc8(0x72);                                // jb done_pop
    B(0x83); B(0xEF); B(3);                              // sub di, 3
    B(0xC1); B(0xEF); B(2);                              // shr di, 2
    B(0x39); B(0xFE);                                    // cmp si, di
    B(0x76); B(2); B(0x89); B(0xFE);                     // jbe +2; mov si, di
    land8(live_ok);
    // Cap SI to page_rem / 4 so all 4*k bytes stay inside this 256-byte VRAM page
    B(0x89); B(0xC7);                                    // mov di, ax
    B(0xF7); B(0xD7);                                    // not di
    B(0x81); B(0xE7); W(0x00FF);                         // and di, 00FFh
    B(0x47);                                             // inc di (256 - lo)
    B(0xC1); B(0xEF); B(2);                              // shr di, 2
    B(0x39); B(0xFE);                                    // cmp si, di
    B(0x76); B(2); B(0x89); B(0xFE);                     // jbe +2; mov si, di
    B(0x83); B(0xFE); B(2);                              // cmp si, 2
    d[nd++] = jcc8(0x72);                                // jb done_pop
    uint8_t *cont = jcc8(0xEB);                          // jmp cont

    // Mid-point trampoline to done_pop (ax IS pushed)
    for (uint8_t m = 0; m < nd; m++) land8(d[m]);
    B(0xE9); W(0);                                       // jmp done_pop
    uint8_t *to_done_pop = o - 2;

    land8(cont);
    // Cycle budget cap: fast path without DIV when k * step < cycles
    B(0x50);                                             // push ax (va)
    B(0x6B); B(0xFE); B(step);                           // imul di, si, step (<= 63 * 116 = 7308)
    B(0xA1); W(SA(cycles));                              // mov ax, [cycles]
    B(0x39); B(0xF8);                                    // cmp ax, di
    uint8_t *cyc_ok = jcc8(0x7F);                        // jg cyc_ok
    B(0x48);                                             // dec ax (cycles - 1 >= step)
    B(0x52);                                             // push dx
    B(0x31); B(0xD2);                                    // xor dx, dx
    B(0xBE); W(step);                                    // mov si, step
    B(0xF7); B(0xF6);                                    // div si (AX = k_max >= 1)
    B(0x89); B(0xC6);                                    // mov si, ax (k = k_max)
    B(0x6B); B(0xFE); B(step);                           // imul di, si, step
    B(0x5A);                                             // pop dx
    land8(cyc_ok);
    B(0x58);                                             // pop ax (va)

    // Commit cycles, DE (DX -= k), VDP addr, latch_full
    B(0x29); B(0x3E); W(SA(cycles));                     // sub [cycles], di
    B(0x29); B(0xF2);                                    // sub dx, si (DE -= k)
    B(0x89); B(0xF7);                                    // mov di, si
    B(0xC1); B(0xE7); B(2);                              // shl di, 2 (bytes = 4 * k)
    B(0x01); B(0xC7);                                    // add di, ax
    B(0x81); B(0xE7); W(0x3FFF);                         // and di, 3FFFh
    B(0x89); B(0x3E); W(VA(addr));                       // mov [addr], di
    B(0xC6); B(0x06); W(VA(latch_full)); B(0);           // mov byte [latch_full], 0

    // Destination DI in IRAM (deferred log entry vs live VRAM/SAT)
    B(0x89); B(0xC7);                                    // mov di, ax
    B(0xC1); B(0xEF); B(8);                              // shr di, 8
    B(0xF6); B(0x85); W(SA(vram_class)); B(0x08);        // test byte [di + class], 8
    uint8_t *live_dst = jcc8(0x74);                      // jz live_dst
    B(0x8B); B(0x3E); W(SA(log_top));                    // mov di, [log_top]
    B(0x89); B(0x3E); W(SA(log_last));                   // mov [log_last], di
    B(0x89); B(0x05);                                    // mov [di], ax (va)
    B(0x56);                                             // push si (k)
    B(0xC1); B(0xE6); B(2);                              // shl si, 2 (bytes = 4 * k)
    B(0x01); B(0xF0);                                    // add ax, si (va + 4*k)
    B(0xA3); W(SA(log_next));                            // mov [log_next], ax
    B(0x89); B(0xF0);                                    // mov ax, si
    B(0x88); B(0x45); B(0x02);                           // mov [di + 2], al (length)
    B(0x83); B(0xC7); B(3);                              // add di, 3
    B(0x01); B(0xF8);                                    // add ax, di (new log_top)
    B(0xA3); W(SA(log_top));                             // mov [log_top], ax
    B(0x5E);                                             // pop si (k)
    uint8_t *do_copy = jcc8(0xEB);                       // jmp do_copy
    land8(live_dst);
    B(0xF6); B(0x85); W(SA(vram_class)); B(0x02);        // test byte [di + class], 2 (SAT)
    uint8_t *not_sat = jcc8(0x74);                       // jz not_sat
    B(0xC6); B(0x06); W(SA(sprites_dirty)); B(1);        // sprites_dirty = 1
    land8(not_sat);
    B(0x89); B(0xC7);                                    // mov di, ax (va)
    B(0x81); B(0xC7); W(env->vram_addr);                 // add di, vram_addr

    // Copy k rows: 3 bytes from ES:[BX] + 1 constant fill byte to DS:[DI]
    land8(do_copy);
    B(0x56);                                             // push si (k)
    B(0x89); B(0xDE);                                    // mov si, bx
    B(0xC1); B(0xC6); B(4);                              // rol si, 4
    B(0x83); B(0xE6); B(14);                             // and si, 14
    B(0x8E); B(0x84); W(SA(segtab));                     // mov es, [si + segtab]
    B(0x5E);                                             // pop si (k)
    B(0x51);                                             // push cx (save BC)
    B(0x89); B(0xF1);                                    // mov cx, si (k)
    uint8_t *lp = o;
    B(0x26); B(0x8B); B(0x07);                           // lp: mov ax, es:[bx]
    B(0x89); B(0x05);                                    // mov [di], ax
    B(0x26); B(0x8A); B(0x47); B(2);                     // mov al, es:[bx + 2]
    B(0x88); B(0x45); B(2);                              // mov [di + 2], al
    B(0xC6); B(0x45); B(3); B(fill);                     // mov byte [di + 3], fill
    B(0x83); B(0xC3); B(3);                              // add bx, 3
    B(0x83); B(0xC7); B(4);                              // add di, 4
    B(0x49);                                             // dec cx
    B(0x75); B((uint8_t) (lp - (o + 1)));                // jnz lp
    B(0x59);                                             // pop cx (restore BC)
    // Burst ran k >= 1 turns: restore AH, set AL = D | E (exact A after turn k)
    B(0x58);                                             // pop ax
    B(0x88); B(0xF0);                                    // mov al, dh
    B(0x08); B(0xD0);                                    // or al, dl
    B(0xEB); B(0x01);                                    // jmp done_nopop
    {
        uint16_t r_ = (uint16_t) (o - (to_done_pop + 2));
        to_done_pop[0] = (uint8_t) r_;
        to_done_pop[1] = (uint8_t) (r_ >> 8);
    }
    B(0x58);                                             // done_pop: pop ax (restore AL & Z80 F)
    {
        uint16_t r_ = (uint16_t) (o - (to_done_nopop + 2));
        to_done_nopop[0] = (uint8_t) r_;
        to_done_nopop[1] = (uint8_t) (r_ >> 8);
    }
}

#ifdef GGSWAN_SG1000
/*
 * TMS9918A OUTI VRAM upload loops (SG-1000 & ColecoVision):
 *   OUTI / [0..4 NOPs] / (JR|JP) NZ,start
 * When C addresses the VDP data port, B != 1, and cycles > step, transfer
 * k = min(B-1, page_rem, vram_rem, floor((cycles-1)/step)) bytes via the shared
 * sg_out_run_off stub (REPE CMPSB + REP MOVSW). Always leaves >= 1 final turn.
 */
static void emit_sg_outi_loop(int n) {
    if (FLAT || env->no_fast || !env->sg_out_run_off || o_limit - o < 256)
        return;
    if (ins[0].count != 1 || ins[0].step || ins[0].dyn || ins[0].trace || ins[0].term)
        return;
    for (int k = 1; k < n - 1; k++)
        if (ins[k].pre || ins[k].op != 0x00 || ins[k].step || ins[k].dyn || ins[k].trace || ins[k].term)
            return;
    const ins_t *L = &ins[n - 1];
    if (L->pre || L->step || L->dyn || L->trace)
        return;
    uint8_t is_jr;
    if (L->op == 0x20 && (uint16_t) (L->pc + 2 + (int8_t) L->nn) == ins[0].pc)
        is_jr = 1;
    else if (L->op == 0xC2 && L->nn == ins[0].pc)
        is_jr = 0;
    else
        return;
    uint8_t step = (uint8_t) (16 + 4 * (n - 2) + (is_jr ? 12 : 10));
    uint16_t smask = ENV_SEGTAB_1K ? 0x03FFu : 0x1FFFu;

    // Fast checks before push ax (zero stack traffic on early bail; AX untouched)
    B(0x89); B(0xCE);                                    // mov si, cx
    B(0x81); B(0xE6); W((uint16_t) (ENV_VDP_PMASK | 1)); // and si, C1h / E1h
    B(0x81); B(0xFE); W(ENV_VDP_PVAL);                   // cmp si, 80h / A0h
    uint8_t *e0 = jcc8(0x75);                            // jne early_done
    B(0x8B); B(0x3E); W(SA(cycles));                     // mov di, [cycles]
    B(0x83); B(0xFF); B(step);                           // cmp di, step
    uint8_t *e1 = jcc8(0x7E);                            // jle early_done
    B(0x89); B(0xCE);                                    // mov si, cx
    B(0xC1); B(0xEE); B(8);                              // shr si, 8 (B)
    B(0x4E);                                             // dec si
    B(0x81); B(0xE6); W(0x00FF);                         // and si, FFh (M = (uint8_t)(B - 1))
    uint8_t *e2 = jcc8(0x74);                            // jz early_done (B == 1)
    uint8_t *e3 = 0;
    if (c_cv_megacart) {
        B(0x81); B(0xFB); W(0xFC00);                     // cmp bx, FC00h
        e3 = jcc8(0x73);                                 // jae early_done
    }
    // Cap k to remaining bytes in current source page
    B(0x89); B(0xDF);                                    // mov di, bx
    B(0x81); B(0xE7); W(smask);                          // and di, smask
    B(0xF7); B(0xDF);                                    // neg di
    B(0x81); B(0xC7); W((uint16_t) (smask + 1u));        // add di, smask + 1
    B(0x39); B(0xFE);                                    // cmp si, di
    B(0x76); B(2); B(0x89); B(0xFE);                     // jbe +2; mov si, di
    uint8_t *e4 = 0;
#ifdef GGSWAN_MSX
    // (msxswan: a source in an empty slot is not copied by
    // sg_out_run_off)
    B(0x89); B(0xDF);                                    // mov di, bx (HL)
    B(0xC1); B(0xC7); B(0x03);                           // rol di, 3
    B(0x83); B(0xE7); B(0x07);                           // and di, 7 (the page)
    B(0x80); B(0xBD); W(SA(msx_keys)); B(0xFD);          // cmp byte [di + msx_keys], FDh
    e4 = jcc8(0x74);                                     // je early_done
#endif
    uint8_t *enter_body = jcc8(0xEB);                    // jmp enter_body

    land8(e0); land8(e1); land8(e2);
    if (e3) land8(e3);
    if (e4) land8(e4);
    B(0xE9); W(0);                                       // jmp done_nopop
    uint8_t *to_done_nopop = o - 2;

    land8(enter_body);
    B(0x50);                                             // push ax (preserve AL and Z80 F)
    // Cap k to remaining bytes before VRAM wrap (1..16384)
    B(0xA1); W(VS(addr));                                // mov ax, [addr]
    B(0x25); W(0x3FFF);                                  // and ax, 3FFFh (va)
    B(0xBF); W(0x4000);                                  // mov di, 4000h
    B(0x29); B(0xC7);                                    // sub di, ax (vram_rem)
    B(0x39); B(0xFE);                                    // cmp si, di
    B(0x76); B(2); B(0x89); B(0xFE);                     // jbe +2; mov si, di

    // Cycle budget cap: fast path without DIV when k * step < cycles
    B(0x6B); B(0xFE); B(step);                           // imul di, si, step (<= 255 * 44)
    B(0xA1); W(SA(cycles));                              // mov ax, [cycles]
    B(0x39); B(0xF8);                                    // cmp ax, di
    uint8_t *cyc_ok = jcc8(0x7F);                        // jg cyc_ok
    B(0x48);                                             // dec ax (cycles - 1 >= step)
    B(0x52);                                             // push dx
    B(0x31); B(0xD2);                                    // xor dx, dx
    B(0xBE); W(step);                                    // mov si, step
    B(0xF7); B(0xF6);                                    // div si (AX = k_max >= 1)
    B(0x89); B(0xC6);                                    // mov si, ax (k = k_max)
    B(0x6B); B(0xFE); B(step);                           // imul di, si, step
    B(0x5A);                                             // pop dx
    land8(cyc_ok);

    // Commit cycles, B (CH -= k), and delegate bulk VRAM copy to sg_out_run_off
    B(0x29); B(0x3E); W(SA(cycles));                     // sub [cycles], di
    B(0x89); B(0xF0);                                    // mov ax, si
    B(0x28); B(0xC5);                                    // sub ch, al (B -= k)
    B(0x89); B(0xF7);                                    // mov di, si (k: 1..255)
    call_near(env->sg_out_run_off);
    B(0x58);                                             // pop ax (restore AL & Z80 F)
    {
        uint16_t r_ = (uint16_t) (o - (to_done_nopop + 2));
        to_done_nopop[0] = (uint8_t) r_;
        to_done_nopop[1] = (uint8_t) (r_ >> 8);
    }
}

/*
 * TMS9918A bulk VRAM upload / fill loops (SG-1000 & ColecoVision):
 *   1. LD A,(HL) / OUT (data),A / INC HL / [0..4 NOPs] / DJNZ start  (or INC HL before OUT)
 *   2. OUT (data),A / [0..4 NOPs] / DJNZ start
 *   3. LD A,(HL) / OUT (data),A / INC HL / DEC rr / LD A,hi / OR lo / (JR|JP) NZ,start
 *   4. (XOR A | LD A,n | LD A,r) / OUT (data),A / DEC rr / LD A,hi / OR lo / (JR|JP) NZ,start
 * Bursts up to 255 turns via sg_out_run_off / sg_fill_run_off, always leaving
 * >= 1 final turn for exact final A, flags, and exit.
 * Patch 525, Pitfall II's (BEEF, BEE0, BDEA: with the stub that takes a byte
 * at a time, a third of its frame):
 *   2b. OUT (data),A / INC HL (or INC DE, or NOPs) / DJNZ start: the pointer
 *       goes on by the turns done
 *   1b. LD A,(DE) / [OR C] / OUT (data),A / INC DE / DJNZ start: the copy
 *       with DE for HL (BX and DX change places around it); with OR C, only
 *       while C is 0
 *   3b. LD A,(HL) / OUT (data),A / INC HL / INC DE / DEC BC / LD A,C / OR B /
 *       (JR|JP) NZ,start: DE goes on by the turns done
 */
static inline uint8_t is_sg_vdp_out_ins(const ins_t *I) {
    return !I->pre && I->op == 0xD3
        && (I->nn & (ENV_VDP_PMASK | 1)) == ENV_VDP_PVAL;
}
static void emit_sg_vram_loop(int n) {
    if (FLAT || env->no_fast || !env->sg_out_run_off || !env->sg_fill_run_off
        || n < 2 || n > 8 || o_limit - o < 280)
        return;
    for (int k = 0; k < n; k++)
        if (ins[k].step || ins[k].dyn || ins[k].trace || (k < n - 1 && ins[k].term))
            return;

    uint8_t is_copy = 0, is_16 = 0, fill_kind = 0, fill_val = 0, step = 0;
    uint8_t src_de = 0, or_c = 0, add_hl = 0, add_de = 0;   // (patch 525)
    const ins_t *L = &ins[n - 1];
    if (L->pre)
        return;

    if (L->op == 0x10 && (uint16_t) (L->pc + 2 + (int8_t) L->nn) == ins[0].pc) {
        // DJNZ back to ins[0]
        if (n >= 4 && !ins[0].pre && ins[0].op == 0x7E
            && ((is_sg_vdp_out_ins(&ins[1]) && !ins[2].pre && ins[2].op == 0x23)
                || (!ins[1].pre && ins[1].op == 0x23 && is_sg_vdp_out_ins(&ins[2])))) {
            for (int k = 3; k < n - 1; k++)
                if (ins[k].pre || ins[k].op != 0x00)
                    return;
            is_copy = 1;
            step = (uint8_t) (37 + 4 * (n - 4));
        } else if ((n == 4 || n == 5) && !ins[0].pre && ins[0].op == 0x1A
                   && (n == 4 || (!ins[1].pre && ins[1].op == 0xB1))
                   && is_sg_vdp_out_ins(&ins[n - 3]) && !ins[n - 2].pre && ins[n - 2].op == 0x13) {
            // LD A,(DE) / [OR C] / OUT / INC DE / DJNZ
            is_copy = 1;
            src_de = 1;
            or_c = n == 5;
            step = (uint8_t) (7 + (or_c ? 4 : 0) + 11 + 6 + 13);
        } else if (n <= 6 && is_sg_vdp_out_ins(&ins[0])) {
            // (between OUT and DJNZ: NOPs, INC HL and INC DE, each INC once)
            step = 24;
            for (int k = 1; k < n - 1; k++) {
                if (ins[k].pre)
                    return;
                if (ins[k].op == 0x00) step += 4;
                else if (ins[k].op == 0x23 && !add_hl) { add_hl = 1; step += 6; }
                else if (ins[k].op == 0x13 && !add_de) { add_de = 1; step += 6; }
                else return;
            }
            is_copy = 0;
            fill_kind = 0; // byte already in AL
        } else {
            return;
        }
    } else if ((n == 6 || n == 7 || n == 8)
               && ((L->op == 0x20 && (uint16_t) (L->pc + 2 + (int8_t) L->nn) == ins[0].pc)
                   || (L->op == 0xC2 && L->nn == ins[0].pc))) {
        uint8_t is_jr = (L->op == 0x20);
        int di = n - 4; // DEC rr index (3 for copy, 2 for fill)
        if (ins[di].pre || ins[di + 1].pre || ins[di + 2].pre)
            return;
        uint8_t dop = ins[di].op, a0 = ins[di + 1].op, a1 = ins[di + 2].op;
        if (dop == 0x0B && ((a0 == 0x78 && a1 == 0xB1) || (a0 == 0x79 && a1 == 0xB0)))
            is_16 = 1; // BC
        else if (dop == 0x1B && ((a0 == 0x7A && a1 == 0xB3) || (a0 == 0x7B && a1 == 0xB2)))
            is_16 = 2; // DE
        else
            return;
        if (n >= 7) {
            if (ins[0].pre || ins[0].op != 0x7E)
                return;
            if (!((is_sg_vdp_out_ins(&ins[1]) && !ins[2].pre && ins[2].op == 0x23)
                  || (!ins[1].pre && ins[1].op == 0x23 && is_sg_vdp_out_ins(&ins[2]))))
                return;
            is_copy = 1;
            step = (uint8_t) (7 + 11 + 6 + 6 + 4 + 4 + (is_jr ? 12 : 10));
            if (n == 8) {
                // (INC DE before DEC BC)
                if (is_16 != 1 || ins[3].pre || ins[3].op != 0x13)
                    return;
                add_de = 1;
                step += 6;
            }
        } else {
            if (ins[0].pre || !is_sg_vdp_out_ins(&ins[1]))
                return;
            uint8_t op0 = ins[0].op, c0;
            if (op0 == 0xAF) {
                fill_kind = 1; fill_val = 0; c0 = 4;
            } else if (op0 == 0x3E) {
                fill_kind = 1; fill_val = (uint8_t) ins[0].nn; c0 = 7;
            } else if (op0 >= 0x78 && op0 <= 0x7D) {
                uint8_t r = (uint8_t) (op0 - 0x78);
                if ((is_16 == 1 && r <= 1) || (is_16 == 2 && (r == 2 || r == 3)))
                    return; // register modified by DEC rr
                fill_kind = 2; fill_val = r; c0 = 4;
            } else {
                return;
            }
            is_copy = 0;
            step = (uint8_t) (c0 + 11 + 6 + 4 + 4 + (is_jr ? 12 : 10));
        }
    } else {
        return;
    }

    uint16_t smask = ENV_SEGTAB_1K ? 0x03FFu : 0x1FFFu;

    // (the source in DE: as HL from here to the end)
    if (src_de) { B(0x87); B(0xDA); }                    // xchg bx, dx
    // Fast guards before push ax
    B(0x8B); B(0x3E); W(SA(cycles));                     // mov di, [cycles]
    B(0x83); B(0xFF); B(step);                           // cmp di, step
    uint8_t *e0 = jcc8(0x7E);                            // jle early_done
    if (!is_16) {
        B(0x89); B(0xCE);                                // mov si, cx
        B(0xC1); B(0xEE); B(8);                          // shr si, 8 (B)
        B(0x4E);                                         // dec si
        B(0x81); B(0xE6); W(0x00FF);                     // and si, FFh (M = (uint8_t)(B - 1))
    } else {
        B(0x89); B(is_16 == 1 ? 0xCE : 0xD6);            // mov si, cx / dx
        B(0x4E);                                         // dec si (M = cnt - 1)
    }
    uint8_t *e1 = jcc8(0x74);                            // jz early_done (cnt == 1)
    uint8_t *e4 = 0;
    if (or_c) {
        B(0x84); B(0xC9);                                // test cl, cl
        e4 = jcc8(0x75);                                 // jnz early_done (OR C changes the bytes)
    }
    if (is_16) {
        B(0x81); B(0xFE); W(255);                        // cmp si, 255
        B(0x76); B(3); B(0xBE); W(255);                  // jbe +3; mov si, 255
    }
    uint8_t *e2 = 0;
    if (is_copy) {
        if (c_cv_megacart) {
            B(0x81); B(0xFB); W(0xFC00);                 // cmp bx, FC00h
            e2 = jcc8(0x73);                             // jae early_done
        }
        B(0x89); B(0xDF);                                // mov di, bx
        B(0x81); B(0xE7); W(smask);                      // and di, smask
        B(0xF7); B(0xDF);                                // neg di
        B(0x81); B(0xC7); W((uint16_t) (smask + 1u));    // add di, smask + 1
        B(0x39); B(0xFE);                                // cmp si, di
        B(0x76); B(2); B(0x89); B(0xFE);                 // jbe +2; mov si, di
    }
    uint8_t *e3 = 0;
#ifdef GGSWAN_MSX
    if (is_copy) {
        // (msxswan: not from an empty slot, as emit_sg_outi_loop)
        B(0x89); B(0xDF);                                // mov di, bx (HL)
        B(0xC1); B(0xC7); B(0x03);                       // rol di, 3
        B(0x83); B(0xE7); B(0x07);                       // and di, 7 (the page)
        B(0x80); B(0xBD); W(SA(msx_keys)); B(0xFD);      // cmp byte [di + msx_keys], FDh
        e3 = jcc8(0x74);                                 // je early_done
    }
#endif
    uint8_t *enter_body = jcc8(0xEB);                    // jmp enter_body

    land8(e0); land8(e1);
    if (e2) land8(e2);
    if (e3) land8(e3);
    if (e4) land8(e4);
    B(0xE9); W(0);                                       // jmp done_nopop
    uint8_t *to_done_nopop = o - 2;

    land8(enter_body);
    B(0x50);                                             // push ax (preserve AL & Z80 F)
    // Cap SI to remaining bytes before VRAM wrap (1..16384)
    B(0xA1); W(VS(addr));                                // mov ax, [addr]
    B(0x25); W(0x3FFF);                                  // and ax, 3FFFh (va)
    B(0xBF); W(0x4000);                                  // mov di, 4000h
    B(0x29); B(0xC7);                                    // sub di, ax (vram_rem)
    B(0x39); B(0xFE);                                    // cmp si, di
    B(0x76); B(2); B(0x89); B(0xFE);                     // jbe +2; mov si, di

    // Cycle budget cap: fast path without DIV when k * step < cycles
    B(0x6B); B(0xFE); B(step);                           // imul di, si, step (<= 255 * 53)
    B(0xA1); W(SA(cycles));                              // mov ax, [cycles]
    B(0x39); B(0xF8);                                    // cmp ax, di
    uint8_t *cyc_ok = jcc8(0x7F);                        // jg cyc_ok
    B(0x48);                                             // dec ax (cycles - 1 >= step)
    B(0x52);                                             // push dx
    B(0x31); B(0xD2);                                    // xor dx, dx
    B(0xBE); W(step);                                    // mov si, step
    B(0xF7); B(0xF6);                                    // div si (AX = k_max >= 1)
    B(0x89); B(0xC6);                                    // mov si, ax (k = k_max)
    B(0x6B); B(0xFE); B(step);                           // imul di, si, step
    B(0x5A);                                             // pop dx
    land8(cyc_ok);

    // Commit cycles and counter
    B(0x29); B(0x3E); W(SA(cycles));                     // sub [cycles], di
    if (!is_16) {
        B(0x89); B(0xF0);                                // mov ax, si
        B(0x28); B(0xC5);                                // sub ch, al (B -= k)
    } else {
        B(0x29); B(is_16 == 1 ? 0xF1 : 0xF2);            // sub cx/dx, si
    }
    // (the pointers the turns only step: on by k; the flags are in AH)
    if (add_hl) { B(0x01); B(0xF3); }                    // add bx, si
    if (add_de) { B(0x01); B(0xF2); }                    // add dx, si
    B(0x89); B(0xF7);                                    // mov di, si (k: 1..255)
    if (is_copy) {
        call_near(env->sg_out_run_off);
    } else {
        if (fill_kind == 0) {
            B(0x58); B(0x50);                            // pop ax; push ax (restore AL)
        } else if (fill_kind == 1) {
            B(0xB0); B(fill_val);                        // mov al, imm
        } else {
            static const uint8_t rm_r8[6] = { 0xE8, 0xC8, 0xF0, 0xD0, 0xF8, 0xD8 };
            B(0x88); B(rm_r8[fill_val]);                 // mov al, ch/cl/dh/dl/bh/bl
        }
        call_near(env->sg_fill_run_off);
    }
    B(0x58);                                             // pop ax (restore AL & Z80 F)
    {
        uint16_t r_ = (uint16_t) (o - (to_done_nopop + 2));
        to_done_nopop[0] = (uint8_t) r_;
        to_done_nopop[1] = (uint8_t) (r_ >> 8);
    }
    if (src_de) { B(0x87); B(0xDA); }                    // xchg bx, dx (every way ends here)
}
#endif
#ifdef GGSWAN_COLECO

// For what is told by the bytes of a routine and done by bytes kept as
// they are (emit_cv_text_run): the plugins have little room left, and rd()
// and B() in line are thirty and eight bytes each time.
static __attribute__((noinline)) uint8_t rd_n(uint16_t a) { return rd(a); }
static __attribute__((noinline)) uint16_t rd_w(uint16_t a) {
    return (uint16_t) (rd_n(a) | (rd_n((uint16_t) (a + 1)) << 8));
}
// (are the bytes at a those of s: n of them in a row, or, pairs, n times an
// offset and the byte there)
static __attribute__((noinline)) uint8_t sig_is(uint16_t a, const uint8_t GGFAR *s, uint8_t n, uint8_t pairs) {
    for (uint8_t k = 0; k < n; k++) {
        uint8_t off = pairs ? *s++ : k;
        if (rd_n((uint16_t) (a + off)) != *s++)
            return 0;
    }
    return 1;
}
static __attribute__((noinline)) void tr_put(const uint8_t GGFAR *s, uint8_t n) {
    while (n--)
        B(*s++);
}
static __attribute__((noinline)) void tr_w(uint8_t *p, uint16_t x) {
    p[0] = (uint8_t) x;
    p[1] = (uint8_t) (x >> 8);
}

/*
 * Cabbage Patch Kids' text: a loop that sends the VRAM one byte a turn
 * through a routine that sets the address, sends the byte, reads the
 * status, with DI and EI around it (patch 527; A126h and 8054h; 278
 * cycles of the Z80 a byte, eight blocks, 40% of the frame while the game
 * is played):
 *   P:    LD A,(HL) / INC HL / LD B,A / INC B / JR Z,end      FFh: the end
 *         INC B / JR NZ,+8 ... INC B / JR NZ,+4 ... INC B / JR NZ,+4 ...
 *                                              FEh, FDh, FCh: other codes
 *         CALL T / INC DE / JR P
 *   T:    DI / PUSH AF / SET 6,D / CALL U / JR V
 *   U:    LD A,E / OUT (BFh),A / LD A,D / OUT (BFh),A / RET
 *   V:    RES 6,D / POP AF / OUT (BEh),A / PUSH AF / IN A,(BFh) / POP AF /
 *         EI / RET
 * Before the block at P: of the bytes below FCh in a row at (HL), all but
 * the last - and no more than the cycles left, the VRAM's end and the
 * source's page allow - go to the VRAM at DE through sg_out_run_off, and
 * HL, DE and the cycles go on by as many turns. The last one takes the
 * loop as it is: the address, the status, the interrupts, the bytes the
 * routine leaves under the stack and the registers are what its turn
 * leaves, as after every turn. Not with a byte of the control port
 * waiting (latch_full), DE at 4000h or more, or an interrupt asked for.
 */
static void emit_cv_text_run(uint16_t pc) {
    // (an offset and the byte there: the loop at P, the routine at T; U
    // and V whole)
    static const uint8_t GGFAR sig_p[26] = { 6, 0x04, 7, 0x20, 8, 0x08, 17, 0x04, 18, 0x20, 19, 0x04,
                                             24, 0x04, 25, 0x20, 26, 0x04, 31, 0xCD, 34, 0x13, 35, 0x18, 36, 0xDB };
    static const uint8_t GGFAR sig_t[12] = { 0, 0xF3, 1, 0xF5, 2, 0xCB, 3, 0xF2, 4, 0xCD, 7, 0x18 };
    static const uint8_t GGFAR sig_uv[18] = { 0x7B, 0xD3, 0xBF, 0x7A, 0xD3, 0xBF, 0xC9,
                                              0xCB, 0xB2, 0xF1, 0xD3, 0xBE, 0xF5, 0xDB, 0xBF, 0xF1, 0xFB, 0xC9 };
    /*
     * What is done before the block, as bytes (the plugin has 6 KiB left of
     * its 256, and a B() for each byte is eight of them), the addresses
     * put in after:
     *     cmp byte [latch_full], 0 / jne done
     *     test dh, C0h / jnz done                  (DE below 4000h)
     *     cmp byte [z80.irq], 0 / jne done
     *     mov di, [cycles] / cmp di, 278 / jle done
     *     mov si, bx / rol si, 7 or 4 / and si, 7Eh or 0Eh
     *     mov es, [si + segtab]            (the source's segment)
     *     cmp byte es:[bx], FCh / jae done
     *     cmp byte es:[bx + 1], FCh / jae done
     *                                      (two bytes at least, or it is
     *                                      not worth the division: the runs
     *                                      are short, most turns end here)
     *     push ax / push dx
     *     lea ax, [di - 1] / xor dx, dx / mov si, 278 / div si / pop dx
     *                                      (ax: the turns the cycles allow)
     *     mov si, 4000h / sub si, dx / cmp ax, si / jbe +2 / mov ax, si
     *                                      (and the VRAM's end)
     *     mov si, bx / and si, smask / neg si / add si, smask + 1 / dec si
     *     cmp ax, si / jbe +2 / mov ax, si (and the source's page, less the
     *                                      byte after the run, read too)
     *     test ax, ax / jz none
     *     mov di, bx / mov si, ax / inc si
     *   scan: cmp byte es:[di], FCh / jae stop / inc di / dec si / jnz scan
     *   stop: sub di, bx / dec di / jle none  (the bytes in a row that are
     *                                      not codes, but the last)
     *     mov [addr], dx / push di
     *     call sg_out_run_off              (HL on by as many; CF: not done)
     *     pop di / jc none
     *     add dx, di / imul di, di, 278 / sub [cycles], di
     *   none: pop ax
     *   done:
     */
    static const uint8_t GGFAR tr_a[131] = {
        0x80, 0x3E, 0x00, 0x00, 0x00, 0x75, 0x31, 0xF6, 0xC6, 0xC0, 0x75, 0x2C, 0x80, 0x3E, 0x00, 0x00,
        0x00, 0x75, 0x25, 0x8B, 0x3E, 0x00, 0x00, 0x81, 0xFF, 0x16, 0x01, 0x7E, 0x1B, 0x89, 0xDE, 0xC1,
        0xC6, 0x00, 0x83, 0xE6, 0x00, 0x8E, 0x84, 0x00, 0x00, 0x26, 0x80, 0x3F, 0xFC, 0x73, 0x09, 0x26,
        0x80, 0x7F, 0x01, 0xFC, 0x73, 0x02, 0xEB, 0x03, 0xE9, 0x00, 0x00, 0x50, 0x52, 0x8D, 0x45, 0xFF,
        0x31, 0xD2, 0xBE, 0x16, 0x01, 0xF7, 0xF6, 0x5A, 0xBE, 0x00, 0x40, 0x29, 0xD6, 0x39, 0xF0, 0x76,
        0x02, 0x89, 0xF0, 0x89, 0xDE, 0x81, 0xE6, 0x00, 0x00, 0xF7, 0xDE, 0x81, 0xC6, 0x00, 0x00, 0x4E,
        0x39, 0xF0, 0x76, 0x02, 0x89, 0xF0, 0x85, 0xC0, 0x74, 0x29, 0x89, 0xDF, 0x89, 0xC6, 0x46, 0x26,
        0x80, 0x3D, 0xFC, 0x73, 0x04, 0x47, 0x4E, 0x75, 0xF6, 0x29, 0xDF, 0x4F, 0x7E, 0x15, 0x89, 0x16,
        0x00, 0x00, 0x57 };
    static const uint8_t GGFAR tr_b[14] = {
        0x5F, 0x72, 0x0A, 0x01, 0xFA, 0x69, 0xFF, 0x16, 0x01, 0x29, 0x3E, 0x00, 0x00, 0x58 };
    if (FLAT || env->no_fast || ANY_SP || !env->sg_out_run_off || idle_block || c_cv_megacart || o_limit - o < 200)
        return;
    for (uint8_t k = 0; k < 5; k++)
        if (ins[k].step || ins[k].dyn || ins[k].trace)
            return;
    // (all of it in the ROM below C000h)
    if (pc < 0x8000u || pc > 0xBF00u || !sig_is(pc, sig_p, 13, 1))
        return;
    uint16_t t = rd_w((uint16_t) (pc + 32));
    if (t < 0x8000u || t > 0xBF00u || !sig_is(t, sig_t, 6, 1))
        return;
    uint16_t u = rd_w((uint16_t) (t + 5));
    uint16_t v = (uint16_t) (t + 9 + (int8_t) rd_n((uint16_t) (t + 8)));
    if (u < 0x8000u || u > 0xBF00u || v < 0x8000u || v > 0xBF00u
        || !sig_is(u, sig_uv, 7, 0) || !sig_is(v, sig_uv + 7, 11, 0))
        return;

    uint16_t smask = ENV_SEGTAB_1K ? 0x03FFu : 0x1FFFu;
    uint8_t *p = o;
    tr_put(tr_a, 131);
    tr_w(p + 2, VS(latch_full));
    tr_w(p + 14, ZA(irq));
    tr_w(p + 21, SA(cycles));
    p[33] = ENV_SEGTAB_1K ? 0x07 : 0x04;
    p[36] = ENV_SEGTAB_1K ? 0x7E : 0x0E;
    tr_w(p + 39, ENV_SEGTAB);
    tr_w(p + 57, 89);                                    // (jmp done: to the end of the second part)
    tr_w(p + 87, smask);
    tr_w(p + 93, (uint16_t) (smask + 1u));
    tr_w(p + 128, VS(addr));
    call_near(env->sg_out_run_off);
    p = o;
    tr_put(tr_b, 14);
    tr_w(p + 11, SA(cycles));
    hl_es = 0;
}

/*
 * ColecoVision BIOS / game table-search loops (e.g. OS7 10D6 + 10DA):
 *   BIT b,(HL) / (JR|JP) (NZ|Z),exit   [block 1, n = 2]
 *   ADD HL,DE / (DEC C|DEC B) / (JR|JP) NZ,start  (or ADD HL,DE / DJNZ start)
 * Scans ahead in a tight V30MZ loop for up to k = min(M, k_cyc, k_page) full
 * non-matching iterations, updating HL, counter (C or B), cycles, and Z80 C
 * (from the last ADD HL,DE via cmp bx, dx). Preserves AX (AL = A, AH = F) when
 * 0 turns are skipped; the final turn (match, counter == 1, or cycle/page
 * boundary) falls through into the normal block for exact flags and timing.
 */
static void emit_cv_bit_search(uint16_t pc, uint16_t q) {
    if (FLAT || env->no_fast || idle_block || o_limit - o < 256)
        return;
    if (ins[0].step || ins[0].dyn || ins[0].trace
        || ins[1].step || ins[1].dyn || ins[1].trace)
        return;
    if (((q ^ pc) & 0xC000) || !ROM_CODE_ADDR(q) || q > 0xFFFB)
        return;
    if (rd(q) != 0x19)                                   // ADD HL,DE (11T)
        return;
    uint8_t op_cnt = rd(q + 1);
    uint8_t is_b = 0, t_tail;
    uint16_t q_end;
    if (op_cnt == 0x10) {                                // DJNZ pc (13T taken)
        if ((uint16_t) (q + 3 + (int8_t) rd(q + 2)) != pc)
            return;
        is_b = 1;
        t_tail = 13;
        q_end = (uint16_t) (q + 3);
    } else if (op_cnt == 0x05 || op_cnt == 0x0D) {       // DEC B / DEC C (4T)
        uint8_t br = rd(q + 2);
        if (br == 0x20) {                                // JR NZ,pc (12T taken)
            if ((uint16_t) (q + 4 + (int8_t) rd(q + 3)) != pc)
                return;
            t_tail = 4 + 12;
            q_end = (uint16_t) (q + 4);
        } else if (br == 0xC2) {                         // JP NZ,pc (10T taken)
            if ((uint16_t) (rd(q + 3) | (rd(q + 4) << 8)) != pc)
                return;
            t_tail = 4 + 10;
            q_end = (uint16_t) (q + 5);
        } else {
            return;
        }
        is_b = (op_cnt == 0x05);
    } else {
        return;
    }
    if ((((q_end - 1) ^ pc) & 0xC000) || !ROM_CODE_ADDR(q_end - 1))
        return;

    uint8_t mask = (uint8_t) (1u << ((ins[0].op >> 3) & 7));
    uint8_t exit_on_nz = (ins[1].op == 0x20 || ins[1].op == 0xC2);
    uint8_t t_br1 = (ins[1].op == 0x20 || ins[1].op == 0x28) ? 7 : 10;
    uint8_t step = (uint8_t) (12 + t_br1 + 11 + t_tail);
    uint16_t smask = ENV_SEGTAB_1K ? 0x03FFu : 0x1FFFu;

    // Fast guards before push ax (zero stack traffic on early bail; AX untouched)
    B(0x8B); B(0x3E); W(SA(cycles));                     // mov di, [cycles]
    B(0x83); B(0xFF); B(step);                           // cmp di, step
    uint8_t *e0 = jcc8(0x7E);                            // jle early_done
    B(0x89); B(0xCE);                                    // mov si, cx
    if (is_b) { B(0xC1); B(0xEE); B(8); }                // shr si, 8 (B)
    B(0x4E);                                             // dec si
    B(0x81); B(0xE6); W(0x00FF);                         // and si, FFh (M = (uint8_t)(r - 1))
    uint8_t *e1 = jcc8(0x74);                            // jz early_done (r == 1)
    B(0x83); B(0xFA); B(127);                            // cmp dx, 127 (small non-negative stride)
    uint8_t *e2 = jcc8(0x77);                            // ja early_done
    B(0x89); B(0xDF);                                    // mov di, bx
    emit_segtab_di();                                    // ES = segment for BX's 1 KiB page
    B(0x26); B(0xF6); B(0x07); B(mask);                  // test byte es:[bx], mask
    uint8_t *e3 = jcc8(exit_on_nz ? 0x75 : 0x74);        // jnz/jz early_done (already matches)
    uint8_t *enter_body = jcc8(0xEB);                    // jmp enter_body

    land8(e0); land8(e1); land8(e2); land8(e3);
    B(0xE9); W(0);                                       // jmp done_nopop
    uint8_t *to_done_nopop = o - 2;

    land8(enter_body);
    B(0x50);                                             // push ax (preserve AL = A, AH = F)

    // Cycle budget cap: fast path without DIV when M * step < cycles
    B(0x6B); B(0xFE); B(step);                           // imul di, si, step (<= 255 * 49)
    B(0xA1); W(SA(cycles));                              // mov ax, [cycles]
    B(0x39); B(0xF8);                                    // cmp ax, di
    uint8_t *cyc_ok = jcc8(0x7F);                        // jg cyc_ok
    B(0x48);                                             // dec ax (cycles - 1 >= step)
    B(0x52);                                             // push dx
    B(0x31); B(0xD2);                                    // xor dx, dx
    B(0xBE); W(step);                                    // mov si, step
    B(0xF7); B(0xF6);                                    // div si (AX = k_max >= 1)
    B(0x89); B(0xC6);                                    // mov si, ax (SI = k_max)
    B(0x5A);                                             // pop dx
    land8(cyc_ok);

    // 1 KiB page cap: all reads BX + t*DX (0 <= t < SI) stay in current page
    B(0x52);                                             // push dx
    B(0x89); B(0xF0);                                    // mov ax, si
    B(0x48);                                             // dec ax (SI - 1)
    B(0xF7); B(0xE2);                                    // mul dx (AX = (SI - 1) * DX <= 32258)
    B(0x89); B(0xDF);                                    // mov di, bx
    B(0xF7); B(0xD7);                                    // not di
    B(0x81); B(0xE7); W(smask);                          // and di, 03FFh (max_off in page)
    B(0x39); B(0xF8);                                    // cmp ax, di
    uint8_t *page_ok = jcc8(0x76);                       // jbe page_ok
    B(0x5A);                                             // pop dx (orig DX > 0)
    B(0x52);                                             // push dx
    B(0x89); B(0xF8);                                    // mov ax, di (max_off)
    B(0x89); B(0xD7);                                    // mov di, dx (orig DX)
    B(0x31); B(0xD2);                                    // xor dx, dx
    B(0xF7); B(0xF7);                                    // div di (AX = max_off / orig_DX)
    B(0x40);                                             // inc ax (>= 1)
    B(0x89); B(0xC6);                                    // mov si, ax
    land8(page_ok);
    B(0x5A);                                             // pop dx

    // Inner search loop (ES already loaded for BX; guaranteed k >= 1)
    B(0x89); B(0xF7);                                    // mov di, si (countdown)
    uint8_t *lp = o;
    B(0x01); B(0xD3);                                    // lp: add bx, dx
    B(0x4F);                                             // dec di
    uint8_t *lp_done = jcc8(0x74);                       // jz lp_done
    B(0x26); B(0xF6); B(0x07); B(mask);                  // test byte es:[bx], mask
    B(exit_on_nz ? 0x74 : 0x75); B((uint8_t) (lp - (o + 1)));   // jz/jnz lp
    land8(lp_done);

    // Commit k = SI - DI turns: counter -= k, cycles -= k * step, Z80 C = carry(bx_prev + dx)
    B(0x29); B(0xFE);                                    // sub si, di (k >= 1)
    B(0x89); B(0xF0);                                    // mov ax, si
    B(0x28); B(is_b ? 0xC5 : 0xC1);                      // sub ch/cl, al
    B(0x6B); B(0xFE); B(step);                           // imul di, si, step
    B(0x29); B(0x3E); W(SA(cycles));                     // sub [cycles], di
    B(0x58);                                             // pop ax (restore AL = A, AH = F)
    B(0x80); B(0xE4); B(0xFE);                           // and ah, FEh
    B(0x39); B(0xD3);                                    // cmp bx, dx (CF = carry of last add bx, dx)
    B(0x80); B(0xD4); B(0x00);                           // adc ah, 0

    {
        uint16_t r_ = (uint16_t) (o - (to_done_nopop + 2));
        to_done_nopop[0] = (uint8_t) r_;
        to_done_nopop[1] = (uint8_t) (r_ >> 8);
    }
}
#endif

/*
 * Sonic 1 (GG 0467 / SMS 0466) compressed tile loader burst:
 *   Reads a 1-bit-per-row bitmap at (nn_bmp) using row_index = (nn_tot) - BC
 *   and an 8-byte bitmask table at nn_tab (MSB-first or LSB-first):
 *     bit == 0: 4 raw bytes from (BC') -> OUT (BEh),A x 4          (391 Z80 cycles)
 *     bit == 1: 1-byte (< F0h) or 2-byte (>= F0h) index from (DE')
 *               into 4-byte dictionary at (nn_dic) -> OUT x 4      (492 / 519 Z80 cycles)
 *   Loops via DEC BC / LD A,B / OR C / JP NZ,start.
 * Runs up to 63 full taken turns (stopping before the final turn and while
 * cycles > 519 so no intermediate block exit or interrupt can occur mid-burst),
 * writing all 4*done bytes into one deferred log entry or live VRAM page, then
 * falls through to normal code for exact final-turn state and interrupt timing.
 * Preserves AX (AL and Z80 F in AH), BX, DX, BP on every path.
 */
// (the pads between the OUTs: NOP / NOP, 39 cycles a row less than PUSH / POP)
static uint8_t sonic_nop_pads;
#ifndef GGSWAN_COLECO
static uint8_t sonic_tile_match(uint16_t pc, uint16_t *out_tot, uint16_t *out_bmp,
                                uint16_t *out_dic, uint8_t *out_lsb) {
    if (FLAT || env->no_fast || !env->vdp_addr || !env->cls_off || pc > 0x3F80)
        return 0;
    uint8_t pads = 0;
    // Common header (+00..+26): LD HL,(tot) / XOR A / SBC HL,BC / PUSH HL / LD D,A /
    // LD A,L / AND 7 / LD E,A / LD HL,tab / ADD HL,DE / LD A,(HL) / POP DE /
    // (SRL D / RR E) x 3 / LD HL,(bmp) / ADD HL,DE / LD E,A / LD A,(HL) / AND E / JR NZ,+21h
    static const uint8_t h1[9] = { 0xAF, 0xED, 0x42, 0xE5, 0x57, 0x7D, 0xE6, 0x07, 0x5F };
    static const uint8_t h2[15] = { 0x19, 0x7E, 0xD1, 0xCB, 0x3A, 0xCB, 0x1B, 0xCB, 0x3A,
                                    0xCB, 0x1B, 0xCB, 0x3A, 0xCB, 0x1B };
    static const uint8_t h3[6] = { 0x19, 0x5F, 0x7E, 0xA3, 0x20, 0x21 };
    if (rd(pc) != 0x2A || rd(pc + 12) != 0x21 || rd(pc + 30) != 0x2A)
        return 0;
    for (int k = 0; k < 9; k++)
        if (rd((uint16_t) (pc + 3 + k)) != h1[k]) return 0;
    for (int k = 0; k < 15; k++)
        if (rd((uint16_t) (pc + 15 + k)) != h2[k]) return 0;
    for (int k = 0; k < 6; k++)
        if (rd((uint16_t) (pc + 33 + k)) != h3[k]) return 0;
    uint16_t nn_tot = (uint16_t) (rd((uint16_t) (pc + 1)) | (rd((uint16_t) (pc + 2)) << 8));
    uint16_t nn_tab = (uint16_t) (rd((uint16_t) (pc + 13)) | (rd((uint16_t) (pc + 14)) << 8));
    uint16_t nn_bmp = (uint16_t) (rd((uint16_t) (pc + 31)) | (rd((uint16_t) (pc + 32)) << 8));
    if (nn_tot < 0xC000 || (nn_tot & 0x1FFF) >= 0x1FFF) return 0;
    if (nn_bmp < 0xC000 || (nn_bmp & 0x1FFF) >= 0x1FFF) return 0;
    if (nn_tab > 0x3FF8) return 0;

    // Raw branch (+27..+44): EXX / 4x(LD A,(BC); OUT (BE),A; INC BC; [PUSH/POP]) / EXX / DEC BC / LD A,B; OR C / JP NZ,pc
    if (rd((uint16_t) (pc + 0x27)) != 0xD9 || rd((uint16_t) (pc + 0x3E)) != 0xD9
        || rd((uint16_t) (pc + 0x3F)) != 0x0B || rd((uint16_t) (pc + 0x42)) != 0xC2)
        return 0;
    for (int s = 0; s < 4; s++) {
        uint16_t q = (uint16_t) (pc + 0x28 + s * 6);
        if (rd(q) != 0x0A || rd((uint16_t) (q + 1)) != 0xD3
            || (rd((uint16_t) (q + 2)) & 0xC1) != 0x80 || rd((uint16_t) (q + 3)) != 0x03)
            return 0;
        if (s < 3) {
            uint8_t p0 = rd((uint16_t) (q + 4)), p1 = rd((uint16_t) (q + 5));
            uint8_t pad = (p0 == 0x00 && p1 == 0x00) ? 1
                : ((p0 == 0xC5 && p1 == 0xC1) || (p0 == 0xD5 && p1 == 0xD1) || (p0 == 0xE5 && p1 == 0xE1)) ? 2 : 0;
            if (!pad || (pads && pad != pads))
                return 0;   // (all six pads alike: NOP / NOP, Sonic SMS; PUSH / POP, Sonic GG)
            pads = pad;
        }
    }
    {
        uint8_t a0 = rd((uint16_t) (pc + 0x40)), a1 = rd((uint16_t) (pc + 0x41));
        if (!((a0 == 0x78 && a1 == 0xB1) || (a0 == 0x79 && a1 == 0xB0)))
            return 0;
        if ((uint16_t) (rd((uint16_t) (pc + 0x43)) | (rd((uint16_t) (pc + 0x44)) << 8)) != pc)
            return 0;
    }

    // Dict branch (+48..+7C): index decode + 4x(LD A,(HL); OUT (BE),A; INC HL; [PUSH/POP]) / DEC BC / ... / JP NZ,pc
    static const uint8_t d1[22] = {
        0xD9, 0x1A, 0x13, 0xD9, 0x26, 0x00, 0xFE, 0xF0, 0x38, 0x07,
        0xD6, 0xF0, 0x67, 0xD9, 0x1A, 0x13, 0xD9,
        0x6F, 0x29, 0x29, 0xED, 0x5B
    };
    for (int k = 0; k < 22; k++)
        if (rd((uint16_t) (pc + 0x48 + k)) != d1[k]) return 0;
    if (rd((uint16_t) (pc + 0x60)) != 0x19)
        return 0;
    uint16_t nn_dic = (uint16_t) (rd((uint16_t) (pc + 0x5E)) | (rd((uint16_t) (pc + 0x5F)) << 8));
    if (nn_dic < 0xC000 || (nn_dic & 0x1FFF) >= 0x1FFF)
        return 0;
    for (int s = 0; s < 4; s++) {
        uint16_t q = (uint16_t) (pc + 0x61 + s * 6);
        if (rd(q) != 0x7E || rd((uint16_t) (q + 1)) != 0xD3
            || (rd((uint16_t) (q + 2)) & 0xC1) != 0x80 || rd((uint16_t) (q + 3)) != 0x23)
            return 0;
        if (s < 3) {
            uint8_t p0 = rd((uint16_t) (q + 4)), p1 = rd((uint16_t) (q + 5));
            uint8_t pad = (p0 == 0x00 && p1 == 0x00) ? 1
                : ((p0 == 0xC5 && p1 == 0xC1) || (p0 == 0xD5 && p1 == 0xD1) || (p0 == 0xE5 && p1 == 0xE1)) ? 2 : 0;
            if (!pad || (pads && pad != pads))
                return 0;   // (all six pads alike: NOP / NOP, Sonic SMS; PUSH / POP, Sonic GG)
            pads = pad;
        }
    }
    if (rd((uint16_t) (pc + 0x77)) != 0x0B || rd((uint16_t) (pc + 0x7A)) != 0xC2)
        return 0;
    {
        uint8_t a0 = rd((uint16_t) (pc + 0x78)), a1 = rd((uint16_t) (pc + 0x79));
        if (!((a0 == 0x78 && a1 == 0xB1) || (a0 == 0x79 && a1 == 0xB0)))
            return 0;
        if ((uint16_t) (rd((uint16_t) (pc + 0x7B)) | (rd((uint16_t) (pc + 0x7C)) << 8)) != pc)
            return 0;
    }

    // Verify the 8-byte bitmask table in fixed slot 0 ROM (MSB-first or LSB-first)
    uint8_t msb = 1, lsb = 1;
    for (int b = 0; b < 8; b++) {
        uint8_t v = rd((uint16_t) (nn_tab + b));
        if (v != (uint8_t) (0x80u >> b)) msb = 0;
        if (v != (uint8_t) (1u << b)) lsb = 0;
    }
    if (!msb && !lsb)
        return 0;

    *out_tot = (uint16_t) ((nn_tot & 0x1FFF) + 0xC000 + env->ram_delta);
    *out_bmp = (uint16_t) ((nn_bmp & 0x1FFF) + 0xC000 + env->ram_delta);
    *out_dic = (uint16_t) ((nn_dic & 0x1FFF) + 0xC000 + env->ram_delta);
    *out_lsb = lsb;
    sonic_nop_pads = pads == 1;
    return 1;
}
#endif

static void emit_sonic_tile(uint16_t a_tot, uint16_t a_bmp, uint16_t a_dic, uint8_t lsb) {
    if (o + 768 >= o_limit)
        return;
    uint16_t t_raw = sonic_nop_pads ? 352 : 391;
    uint16_t max_step = sonic_nop_pads ? 480 : 519;

    // 1. Fast checks before pushing anything (zero stack traffic on early bail)
    uint8_t *e[7];
    uint8_t ne = 0;
    B(0x80); B(0x3E); W(VA(code)); B(3);                 // cmp byte [code], 3
    e[ne++] = jcc8(0x74);                                // je early_done
    B(0x81); B(0x3E); W(SA(cycles)); W(max_step);        // cmp word [cycles], max_step
    e[ne++] = jcc8(0x7E);                                // jle early_done
    B(0x89); B(0xCE);                                    // mov si, cx (BC)
    B(0x4E);                                             // dec si (M = (uint16_t)(BC - 1))
    B(0x83); B(0xFE); B(2);                              // cmp si, 2
    e[ne++] = jcc8(0x72);                                // jb early_done
    B(0x83); B(0xFE); B(63);                             // cmp si, 63 (4*63 = 252 <= 254)
    B(0x76); B(3); B(0xBE); W(63);                       // jbe +3; mov si, 63
    // Cap SI so raw_ptr (BC') stays in its 16 KiB ROM slot (< C000h)
    B(0x8B); B(0x3E); W(ZA(c_));                         // mov di, [bc']
    B(0x81); B(0xFF); W(0xC000);                         // cmp di, C000h
    e[ne++] = jcc8(0x73);                                // jae early_done
    B(0x81); B(0xE7); W(0x3FFF);                         // and di, 3FFFh
    B(0xF7); B(0xDF);                                    // neg di
    B(0x81); B(0xC7); W(0x4000);                         // add di, 4000h (slot_rem)
    B(0xC1); B(0xEF); B(2);                              // shr di, 2 (raw rows in slot)
    B(0x39); B(0xFE);                                    // cmp si, di
    B(0x76); B(2); B(0x89); B(0xFE);                     // jbe +2; mov si, di
    // Cap SI so idx_ptr (DE') stays in its 16 KiB ROM slot (< C000h, <= 2 bytes/row)
    B(0x8B); B(0x3E); W(ZA(e_));                         // mov di, [de']
    B(0x81); B(0xFF); W(0xC000);                         // cmp di, C000h
    e[ne++] = jcc8(0x73);                                // jae early_done
    B(0x81); B(0xE7); W(0x3FFF);                         // and di, 3FFFh
    B(0xF7); B(0xDF);                                    // neg di
    B(0x81); B(0xC7); W(0x4000);                         // add di, 4000h
    B(0xD1); B(0xEF);                                    // shr di, 1 (2-byte indices in slot)
    B(0x39); B(0xFE);                                    // cmp si, di
    B(0x76); B(2); B(0x89); B(0xFE);                     // jbe +2; mov si, di
    B(0x83); B(0xFE); B(2);                              // cmp si, 2
    e[ne++] = jcc8(0x72);                                // jb early_done
    uint8_t *enter_body = jcc8(0xEB);                    // jmp enter_body

    // Early trampoline (nothing pushed)
    for (uint8_t m = 0; m < ne; m++) land8(e[m]);
    B(0xE9); W(0);                                       // jmp done_nopop
    uint8_t *to_done_nopop = o - 2;

    // 2. Save Z80 regs; verify all 4 ROM pointers share one contiguous 16 KiB slot
    //    (so ES stays constant across the entire inner loop: zero segment reloads!)
    land8(enter_body);
    B(0x50); B(0x53); B(0x51); B(0x52); B(0x55);         // push ax, bx, cx, dx, bp
    uint8_t *d[9];
    uint8_t nd = 0;
    // row_index0 = [a_tot] - BC; bmp_start = [a_bmp] + (row_index0 >> 3)
    B(0xA1); W(a_tot);                                   // mov ax, [a_tot]
    B(0x29); B(0xC8);                                    // sub ax, cx (row_index0)
    B(0x3D); W(0xFF80);                                  // cmp ax, FF80h
    d[nd++] = jcc8(0x77);                                // ja done_pop
    B(0x89); B(0xC3);                                    // mov bx, ax
    B(0xC1); B(0xEB); B(3);                              // shr bx, 3
    B(0x03); B(0x1E); W(a_bmp);                          // add bx, [a_bmp] (bmp_start)
    d[nd++] = jcc8(0x72);                                // jc done_pop (wrap)
    // Shared 16 KiB ROM slot check: raw_ptr, idx_ptr, bmp_start, dict_base all same top 2 bits
    B(0x8B); B(0x16); W(ZA(c_));                         // mov dx, [bc'] (raw_ptr)
    B(0x89); B(0xD7);                                    // mov di, dx
    B(0x33); B(0x3E); W(ZA(e_));                         // xor di, [de']
    B(0xF7); B(0xC7); W(0xC000);                         // test di, C000h
    d[nd++] = jcc8(0x75);                                // jnz done_pop
    B(0x89); B(0xD7);                                    // mov di, dx
    B(0x31); B(0xDF);                                    // xor di, bx (bmp_start)
    B(0xF7); B(0xC7); W(0xC000);                         // test di, C000h
    d[nd++] = jcc8(0x75);                                // jnz done_pop
    B(0x89); B(0xD7);                                    // mov di, dx
    B(0x33); B(0x3E); W(a_dic);                          // xor di, [a_dic]
    B(0xF7); B(0xC7); W(0xC000);                         // test di, C000h
    d[nd++] = jcc8(0x75);                                // jnz done_pop
    // Verify both 8 KiB halves of this 16 KiB slot map to the same segment in segtab
    B(0x89); B(0xD7);                                    // mov di, dx
    B(0xC1); B(0xC7); B(4);                              // rol di, 4
    B(0x83); B(0xE7); B(12);                             // and di, 12 (slot * 4)
    B(0x8E); B(0x85); W(SA(segtab));                     // mov es, [di + segtab]
    B(0x8C); B(0xC2);                                    // mov dx, es (slot seg)
    B(0x3B); B(0x95); W(SA(segtab) + 2);                 // cmp dx, [di + segtab + 2]
    d[nd++] = jcc8(0x75);                                // jnz done_pop
    // Guard bmp_start + 8 and dict_base + 3 inside 16 KiB slot
    B(0x89); B(0xDF);                                    // mov di, bx
    B(0x81); B(0xE7); W(0x3FFF);                         // and di, 3FFFh
    B(0x81); B(0xFF); W(0x3FF7);                         // cmp di, 3FF7h
    d[nd++] = jcc8(0x77);                                // ja done_pop
    B(0x8B); B(0x3E); W(a_dic);                          // mov di, [a_dic]
    B(0x81); B(0xE7); W(0x3FFF);                         // and di, 3FFFh
    B(0x81); B(0xFF); W(0x3FFC);                         // cmp di, 3FFCh
    d[nd++] = jcc8(0x77);                                // ja done_pop
    // Initial bit mask in DH, initial bmp byte in DL
    B(0x88); B(0xC1);                                    // mov cl, al
    B(0x80); B(0xE1); B(0x07);                           // and cl, 7
    B(0xB6); B(lsb ? 0x01 : 0x80);                       // mov dh, 01h / 80h
    B(0xD2); B(lsb ? 0xE6 : 0xEE);                       // shl/shr dh, cl
    B(0x26); B(0x8A); B(0x17);                           // mov dl, es:[bx]
    uint8_t *vram_chk = jcc8(0xEB);                      // jmp vram_chk

    // Mid-point trampoline to done_pop (reachable forward from d[] and backward from vram_chk)
    for (uint8_t m = 0; m < nd; m++) land8(d[m]);
    uint8_t *pop_tramp = o;
    B(0xE9); W(0);                                       // jmp done_pop
    uint8_t *to_done_pop = o - 2;

    land8(vram_chk);
    // VRAM address & class of current 256-byte page (AX = va0)
    B(0xA1); W(VA(addr));                                // mov ax, [addr]
    B(0x25); W(0x3FFF);                                  // and ax, 3FFFh
    B(0x89); B(0xC7);                                    // mov di, ax
    B(0xC1); B(0xEF); B(8);                              // shr di, 8
    B(0xF6); B(0x85); W(SA(vram_class)); B(0x11);        // test byte [di + class], 11h
    B(0x75); B((uint8_t) (pop_tramp - (o + 1)));         // jnz pop_tramp
    B(0xF6); B(0x85); W(SA(vram_class)); B(0x08);        // test byte [di + class], 8
    uint8_t *live_ok = jcc8(0x74);                       // jz live_ok
    B(0xF6); B(0x85); W(SA(vram_class)); B(0x02);        // test byte [di + class], 2
    B(0x75); B((uint8_t) (pop_tramp - (o + 1)));         // jnz pop_tramp
    B(0x8B); B(0x3E); W(SA(log_end));                    // mov di, [log_end]
    B(0x2B); B(0x3E); W(SA(log_top));                    // sub di, [log_top]
    B(0x72); B((uint8_t) (pop_tramp - (o + 1)));         // jb pop_tramp
    B(0x83); B(0xFF); B(11);                             // cmp di, 11 (3 + 4*2)
    B(0x72); B((uint8_t) (pop_tramp - (o + 1)));         // jb pop_tramp
    B(0x83); B(0xEF); B(3);                              // sub di, 3
    B(0xC1); B(0xEF); B(2);                              // shr di, 2
    B(0x39); B(0xFE);                                    // cmp si, di
    B(0x76); B(2); B(0x89); B(0xFE);                     // jbe +2; mov si, di
    land8(live_ok);
    B(0x89); B(0xC7);                                    // mov di, ax
    B(0xF7); B(0xD7);                                    // not di
    B(0x81); B(0xE7); W(0x00FF);                         // and di, 00FFh
    B(0x47);                                             // inc di (256 - lo)
    B(0xC1); B(0xEF); B(2);                              // shr di, 2
    B(0x39); B(0xFE);                                    // cmp si, di
    B(0x76); B(2); B(0x89); B(0xFE);                     // jbe +2; mov si, di
    B(0x83); B(0xFE); B(2);                              // cmp si, 2
    B(0x72); B((uint8_t) (pop_tramp - (o + 1)));         // jb pop_tramp

    // 3. Local frame (18 bytes at [bp+0..17]; saved BP/DX/CX/BX/AX at [bp+18..26]):
    //    [bp+0]=raw_ptr [bp+2]=dict_base [bp+4]=max_dict_off [bp+6]=bmp_ptr
    //    [bp+8]=dict2_cnt(B) [bp+9]=pass_k(B) [bp+10]=rem_rows [bp+12]=cycles_left
    //    [bp+14]=va0 [bp+16]=total_done
    B(0x83); B(0xEC); B(18);                             // sub sp, 18
    B(0x89); B(0xE5);                                    // mov bp, sp
    B(0x89); B(0x46); B(14);                             // mov [bp+14], ax (va0)
    B(0x89); B(0x76); B(10);                             // mov [bp+10], si (rem_rows)
    B(0x89); B(0x5E); B(6);                              // mov [bp+6], bx (bmp_ptr)
    B(0xC7); B(0x46); B(16); W(0);                       // mov word [bp+16], 0 (total_done)
    B(0x8B); B(0x36); W(SA(cycles));                     // mov si, [cycles]
    B(0x89); B(0x76); B(12);                             // mov [bp+12], si (cycles_left)
    B(0x8B); B(0x36); W(ZA(c_));                         // mov si, [bc']
    B(0x89); B(0x76); B(0);                              // mov [bp+0], si (raw_ptr)
    B(0x8B); B(0x36); W(a_dic);                          // mov si, [a_dic]
    B(0x89); B(0x76); B(2);                              // mov [bp+2], si (dict_base)
    B(0x81); B(0xE6); W(0x3FFF);                         // and si, 3FFFh (<= 3FFCh)
    B(0xF7); B(0xDE);                                    // neg si
    B(0x81); B(0xC6); W(0x3FFC);                         // add si, 3FFCh (max_dict_off)
    B(0x89); B(0x76); B(4);                              // mov [bp+4], si
    // Destination DI in IRAM (log_top + 3 vs va0 + vram_addr); BX = idx_ptr (DE')
    B(0x89); B(0xC7);                                    // mov di, ax (va0)
    B(0xC1); B(0xEF); B(8);                              // shr di, 8
    B(0xF6); B(0x85); W(SA(vram_class)); B(0x08);        // test byte [di + class], 8
    uint8_t *dst_live = jcc8(0x74);                      // jz dst_live
    B(0x8B); B(0x3E); W(SA(log_top));                    // mov di, [log_top]
    B(0x83); B(0xC7); B(3);                              // add di, 3
    uint8_t *dst_set = jcc8(0xEB);                       // jmp dst_set
    land8(dst_live);
    B(0x89); B(0xC7);                                    // mov di, ax (va0)
    B(0x81); B(0xC7); W(env->vram_addr);                 // add di, vram_addr
    land8(dst_set);
    B(0x8B); B(0x1E); W(ZA(e_));                         // mov bx, [de'] (idx_ptr)

    // 4. Outer pass loop: pre-cap pass_k = min(rem_rows, floor((cycles_left - 1) / max_step))
    //    so the inner row loop needs ZERO cycle checks and ZERO segment reloads!
    uint16_t pass_loop_off = here();
    B(0x8B); B(0x76); B(10);                             // mov si, [bp+10] (rem_rows)
    B(0x69); B(0xC6); W(max_step);                       // imul ax, si, max_step (<= 63*519 = 32697)
    B(0x39); B(0x46); B(12);                             // cmp [bp+12], ax (cycles_left > rem * max_step?)
    uint8_t *pk_ok = jcc8(0x7F);                         // jg pk_ok
    B(0x52);                                             // push dx (save bmp_byte/mask)
    B(0x8B); B(0x46); B(12);                             // mov ax, [bp+12] (cycles_left > max_step)
    B(0x48);                                             // dec ax
    B(0x31); B(0xD2);                                    // xor dx, dx
    B(0xBE); W(max_step);                                // mov si, max_step
    B(0xF7); B(0xF6);                                    // div si (AX = k_max >= 1)
    B(0x89); B(0xC6);                                    // mov si, ax
    B(0x5A);                                             // pop dx
    land8(pk_ok);
    B(0x89); B(0xF1);                                    // mov cx, si (CL = pass_k, CH = 0 dict_rows)
    B(0x88); B(0x4E); B(9);                              // mov [bp+9], cl (pass_k)
    B(0xC6); B(0x46); B(8); B(0);                        // mov byte [bp+8], 0 (dict2_cnt)

    // 5. Ultra-tight inner row loop (ES=ROM constant, BX=idx_ptr, DI=dst, DX=bmp, CL=left, CH=dicts)
    uint16_t row_loop_off = here();
    B(0x84); B(0xF2);                                    // test dl, dh
    uint8_t *raw_j = jcc8(0x74);                         // jz raw_row (not taken 63%!)
    // Dict row (1-byte falls straight through with zero taken jumps)
    B(0x26); B(0x8A); B(0x07);                           // mov al, es:[bx]
    B(0x30); B(0xE4);                                    // xor ah, ah
    B(0x3C); B(0xF0);                                    // cmp al, F0h
    uint8_t *d2_j = jcc8(0x73);                          // jae dict_2byte (not taken 80%!)
    B(0xC1); B(0xE0); B(2);                              // shl ax, 2
    B(0x3B); B(0x46); B(4);                              // cmp ax, [bp+4] (max_dict_off)
    uint8_t *bail1 = jcc8(0x77);                         // ja bail_pass
    B(0x43);                                             // inc bx (commit idx_ptr += 1)
    uint16_t dict_copy_off = here();
    B(0x89); B(0xC6);                                    // dict_copy: mov si, ax
    B(0x03); B(0x76); B(2);                              // add si, [bp+2] (dict_base)
    B(0x26); B(0x8B); B(0x04);                           // mov ax, es:[si]
    B(0x89); B(0x05);                                    // mov [di], ax
    B(0x26); B(0x8B); B(0x44); B(2);                     // mov ax, es:[si+2]
    B(0x89); B(0x45); B(2);                              // mov [di+2], ax
    B(0xFE); B(0xC5);                                    // inc ch (dict_rows++)
    uint16_t row_next_off = here();
    B(0x83); B(0xC7); B(4);                              // row_next: add di, 4
    B(0xFE); B(0xC9);                                    // dec cl
    uint8_t *pd_j = jcc8(0x74);                          // jz pass_done
    B(0xD0); B(lsb ? 0xE6 : 0xEE);                       // shl/shr dh, 1
    B(0x75); B((uint8_t) (row_loop_off - (here() + 1))); // jnz row_loop (short!)
    B(0xB6); B(lsb ? 0x01 : 0x80);                       // mov dh, 01h / 80h
    B(0x8B); B(0x76); B(6);                              // mov si, [bp+6] (bmp_ptr)
    B(0x46);                                             // inc si
    B(0x89); B(0x76); B(6);                              // mov [bp+6], si
    B(0x26); B(0x8A); B(0x14);                           // mov dl, es:[si]
    B(0xEB); B((uint8_t) (row_loop_off - (here() + 1))); // jmp row_loop (short!)

    // Raw row (37% of rows)
    land8(raw_j);
    B(0x8B); B(0x76); B(0);                              // mov si, [bp+0] (raw_ptr)
    B(0x26); B(0x8B); B(0x04);                           // mov ax, es:[si]
    B(0x89); B(0x05);                                    // mov [di], ax
    B(0x26); B(0x8B); B(0x44); B(2);                     // mov ax, es:[si+2]
    B(0x89); B(0x45); B(2);                              // mov [di+2], ax
    B(0x83); B(0xC6); B(4);                              // add si, 4
    B(0x89); B(0x76); B(0);                              // mov [bp+0], si
    B(0xEB); B((uint8_t) (row_next_off - (here() + 1))); // jmp row_next (short!)

    // 2-byte dictionary index (12% of rows)
    land8(d2_j);
    B(0x2C); B(0xF0);                                    // sub al, F0h
    B(0x88); B(0xC4);                                    // mov ah, al
    B(0x26); B(0x8A); B(0x47); B(1);                     // mov al, es:[bx+1] (peek before commit)
    B(0xC1); B(0xE0); B(2);                              // shl ax, 2
    B(0x3B); B(0x46); B(4);                              // cmp ax, [bp+4]
    uint8_t *bail2 = jcc8(0x77);                         // ja bail_pass
    B(0x83); B(0xC3); B(2);                              // add bx, 2 (commit idx_ptr += 2)
    B(0xFE); B(0x46); B(8);                              // inc byte [bp+8] (dict2_cnt++)
    B(0xEB); B((uint8_t) (dict_copy_off - (here() + 1)));// jmp dict_copy (short!)

    // 6. Pass accounting: done = pass_k - CL; subtract exact cycles for this pass
    land8(bail1); land8(bail2);
    B(0xC7); B(0x46); B(10); W(0);                       // bail_pass: rem_rows = 0 (stop after commit)
    land8(pd_j);
    B(0x8A); B(0x46); B(9);                              // mov al, [bp+9] (pass_k)
    B(0x28); B(0xC8);                                    // sub al, cl (done)
    uint8_t *p_zero = jcc8(0x74);                        // jz commit_all
    B(0x30); B(0xE4);                                    // xor ah, ah (AX = done)
    B(0x01); B(0x46); B(16);                             // add [bp+16], ax (total_done += done)
    B(0x29); B(0x46); B(10);                             // sub [bp+10], ax (rem_rows -= done)
    // cyc_pass = done * t_raw + dict_rows * 101 + dict2_cnt * 27
    B(0x69); B(0xC0); W(t_raw);                          // imul ax, ax, t_raw
    B(0x89); B(0xC6);                                    // mov si, ax
    B(0x88); B(0xE8);                                    // mov al, ch (dict_rows)
    B(0x30); B(0xE4);                                    // xor ah, ah
    B(0x6B); B(0xC0); B(101);                            // imul ax, ax, 101
    B(0x01); B(0xC6);                                    // add si, ax
    B(0x8A); B(0x46); B(8);                              // mov al, [bp+8] (dict2_cnt)
    B(0x30); B(0xE4);                                    // xor ah, ah
    B(0x6B); B(0xC0); B(27);                             // imul ax, ax, 27
    B(0x01); B(0xC6);                                    // add si, ax
    B(0x29); B(0x76); B(12);                             // sub [bp+12], si (cycles_left -= cyc_pass)
    // Start another pass if rem_rows > 0 and cycles_left > max_step
    B(0x83); B(0x7E); B(10); B(0);                       // cmp word [bp+10], 0 (signed > 0)
    uint8_t *c_all1 = jcc8(0x7E);                        // jle commit_all
    B(0x81); B(0x7E); B(12); W(max_step);                // cmp word [bp+12], max_step
    uint8_t *c_all2 = jcc8(0x7E);                        // jle commit_all
    // Advance bmp bit from last row of finished pass before entering next pass
    B(0xD0); B(lsb ? 0xE6 : 0xEE);                       // shl/shr dh, 1
    uint8_t *adv_ok = jcc8(0x75);                        // jnz next_pass
    B(0xB6); B(lsb ? 0x01 : 0x80);                       // mov dh, 01h / 80h
    B(0x8B); B(0x76); B(6);                              // mov si, [bp+6]
    B(0x46);                                             // inc si
    B(0x89); B(0x76); B(6);                              // mov [bp+6], si
    B(0x26); B(0x8A); B(0x14);                           // mov dl, es:[si]
    land8(adv_ok);
    jmp_near(pass_loop_off);                             // jmp pass_loop

    // 7. Commit all total_done rows once
    land8(p_zero); land8(c_all1); land8(c_all2);
    B(0x8B); B(0x76); B(16);                             // mov si, [bp+16] (total_done)
    B(0x85); B(0xF6);                                    // test si, si
    uint8_t *no_commit = jcc8(0x74);                     // jz no_commit
    B(0x89); B(0x1E); W(ZA(e_));                         // mov [de'], bx (idx_ptr)
    B(0x8B); B(0x46); B(12);                             // mov ax, [bp+12]
    B(0xA3); W(SA(cycles));                              // mov [cycles], ax
    B(0x8B); B(0x46); B(0);                              // mov ax, [bp+0]
    B(0xA3); W(ZA(c_));                                  // mov [bc'], ax (raw_ptr)
    B(0x8A); B(0x45); B(0xFF);                           // mov al, [di - 1]
    B(0xA2); W(VA(read_buffer));                         // mov [read_buffer], al
    B(0xC6); B(0x06); W(VA(latch_full)); B(0);           // mov byte [latch_full], 0
    B(0x8B); B(0x46); B(14);                             // mov ax, [bp+14] (va0)
    B(0x89); B(0xF3);                                    // mov bx, si (total_done)
    B(0xC1); B(0xE3); B(2);                              // shl bx, 2 (bytes = 4 * total_done)
    B(0x89); B(0xC7);                                    // mov di, ax
    B(0x01); B(0xDF);                                    // add di, bx
    B(0x81); B(0xE7); W(0x3FFF);                         // and di, 3FFFh
    B(0x89); B(0x3E); W(VA(addr));                       // mov [addr], di
    B(0x89); B(0xC7);                                    // mov di, ax
    B(0xC1); B(0xEF); B(8);                              // shr di, 8
    B(0xF6); B(0x85); W(SA(vram_class)); B(0x08);        // test byte [di + class], 8
    uint8_t *c_live = jcc8(0x74);                        // jz commit_live
    B(0x8B); B(0x3E); W(SA(log_top));                    // mov di, [log_top]
    B(0x89); B(0x3E); W(SA(log_last));                   // mov [log_last], di
    B(0x89); B(0x05);                                    // mov [di], ax (va0)
    B(0x88); B(0x5D); B(2);                              // mov [di+2], bl (bytes)
    B(0x01); B(0xD8);                                    // add ax, bx (va0 + bytes)
    B(0xA3); W(SA(log_next));                            // mov [log_next], ax
    B(0x83); B(0xC7); B(3);                              // add di, 3
    B(0x01); B(0xDF);                                    // add di, bx
    B(0x89); B(0x3E); W(SA(log_top));                    // mov [log_top], di
    uint8_t *c_bc = jcc8(0xEB);                          // jmp commit_bc
    land8(c_live);
    B(0xF6); B(0x85); W(SA(vram_class)); B(0x02);        // test byte [di + class], 2 (SAT)
    uint8_t *c_nosat = jcc8(0x74);                       // jz commit_bc
    B(0xC6); B(0x06); W(SA(sprites_dirty)); B(1);        // sprites_dirty = 1
    land8(c_bc); land8(c_nosat);
    B(0x29); B(0x76); B(22);                             // sub [bp+22], si (saved Z80 BC -= total_done)

    land8(no_commit);
    B(0x83); B(0xC4); B(18);                             // add sp, 18
    {
        uint16_t r_ = (uint16_t) (o - (to_done_pop + 2));
        to_done_pop[0] = (uint8_t) r_;
        to_done_pop[1] = (uint8_t) (r_ >> 8);
    }
    B(0x5D); B(0x5A); B(0x59); B(0x5B); B(0x58);         // done_pop: pop bp, dx, cx, bx, ax
    {
        uint16_t r_ = (uint16_t) (o - (to_done_nopop + 2));
        to_done_nopop[0] = (uint8_t) r_;
        to_done_nopop[1] = (uint8_t) (r_ >> 8);
    }
}

#ifdef GGSWAN_COLECO
// (the public entries, and the write queue's loop inside WRITER: patch 597)
#define CV_WRITER(a) (c_cv_writer && (a) == c_cv_writer)
#define CV_HLE(a) (c_cv_hle && (cv_hle_entry(a) || CV_WRITER(a)))

// Advance Z80 R (low 7 bits) by a constant M1 fetch count; preserves all regs.
static void cv_emit_r_add(uint8_t m1) {
    B(0x50);                                             // push ax
    B(0xA0); W(ZA(r));                                   // mov al, [z80.r]
    B(0x88); B(0xC4);                                    // mov ah, al
    B(0x04); B(m1);                                      // add al, m1
    B(0x25); W(0x807Fu);                                 // and ax, 807Fh
    B(0x08); B(0xE0);                                    // or al, ah
    B(0xA2); W(ZA(r));                                   // mov [z80.r], al
    B(0x58);                                             // pop ax
}

// Inline V30MZ TEST_SIGNAL (1FD0h), matching cv_bios.asm exactly (regs,
// flags, T-states and R). Falls back to bios_target if TIMER_TABLE_BASE
// is outside work RAM (6000h..7CFFh).
static void emit_cv_test_signal(uint16_t bios_target) {
    uint16_t ram = ENV_RAM_IRAM;
    uint16_t tbase = (uint16_t) (ram + (0x73D3u & ENV_RAM_MASK));

    B(0x8B); B(0x36); W(tbase);                          // mov si, [TIMER_TABLE_BASE]
    B(0x8D); B(0xBC); W(0xA000u);                        // lea di, [si - 6000h]
    B(0x81); B(0xFF); W(0x1D00u);                        // cmp di, 1D00h
    uint8_t *j_fb = jcc8(0x73);                          // jae fallback

    // The return address CALL timer_entry leaves below SP, as the Z80 code
    // (when the stack is in RAM); (bp - 6002h) & 3FFh == (bp - 2) & 3FFh.
    B(0x8D); B(0xBE); W(0xA000u - 2);                    // lea di, [bp - 6002h]
    B(0x81); B(0xFF); W(0x1FFEu);                        // cmp di, 1FFEh
    uint8_t *j_nos = jcc8(0x77);                         // both bytes must be in RAM
    B(0x81); B(0xE7); W(ENV_RAM_MASK);                   // and di, 03FFh
    B(0x81); B(0xFF); W(ENV_RAM_MASK);                   // word would cross the 1 KiB mirror
    uint8_t *j_split = jcc8(0x74);
    B(0xC7); B(0x85); W(ram); W((uint16_t) (bios_target + 3));   // mov word [di + ram], ret

    B(0x89); B(0xF3);                                    // mov bx, si (HL = base)
    B(0x81); B(0xE6); W(ENV_RAM_MASK);                   // and si, 03FFh
    B(0x30); B(0xE4);                                    // xor ah, ah (AX = n)
    B(0x89); B(0xC1);                                    // mov cx, ax (CX = n)
    uint8_t *j_zero = jcc8(0xE3);                        // jcxz found_zero

    // DX = 3 * n; check once whether base_off + 3 * n stays within 1 KiB IRAM
    B(0x89); B(0xC2);                                    // mov dx, ax
    B(0x01); B(0xD2);                                    // add dx, dx (2 * n)
    B(0x01); B(0xC2);                                    // add dx, ax (3 * n)
    B(0x89); B(0xF7);                                    // mov di, si
    B(0x01); B(0xD7);                                    // add di, dx (base_off + 3 * n)
    B(0x81); B(0xFF); W((uint16_t) (ENV_RAM_MASK + 1));  // cmp di, 0400h
    uint8_t *j_sw = jcc8(0x73);                          // jae slow_wrap
    B(0x81); B(0xC6); W(ram);                            // add si, ram

    // Fast no-wrap te_1 search loop, unrolled 2x (SI points directly into IRAM)
    B(0xD1); B(0xE9);                                    // shr cx, 1 (CF = n & 1)
    uint8_t *j_even = jcc8(0x73);                        // jnc lp2
    B(0xF6); B(0x04); B(0x10);                           // test byte [si], 10h
    uint8_t *j_nfo = jcc8(0x75);                         // jnz nf_odd
    B(0x83); B(0xC6); B(0x03);                           // add si, 3
    uint8_t *j_one_ok = jcc8(0xE3);                      // jcxz found_n_gt_0

    land8(j_even);
    uint8_t *lp2 = o;
    B(0xF6); B(0x04); B(0x10);                           // test byte [si], 10h
    uint8_t *j_nfe = jcc8(0x75);                         // jnz nf_even
    B(0xF6); B(0x44); B(0x03); B(0x10);                  // test byte [si + 3], 10h
    B(0x8D); B(0x74); B(0x06);                           // lea si, [si + 6] (preserves ZF)
    B(0xE1); B((uint8_t) (lp2 - (o + 1)));               // loopz lp2
    uint8_t *j_nfs = jcc8(0x75);                         // jnz nf_second

    // Found with n > 0 (CX == 0, AX == n, DX == 3 * n):
    // DI = 48 * n = (3 * n) << 4, DL = (7 * n) mod 256 = 6 * n + n.
    // The +3 T and +2 M over n == 0 are folded into found_common constants.
    land8(j_one_ok);
    uint8_t *found_n_gt_0 = o;
    B(0x01); B(0xD3);                                    // add bx, dx (HL = base + 3 * n)
    B(0x89); B(0xD7);                                    // mov di, dx
    B(0xC1); B(0xE7); B(0x04);                           // shl di, 4 (48 * n)
    B(0x00); B(0xD2);                                    // add dl, dl (6 * n mod 256)
    B(0x00); B(0xC2);                                    // add dl, al (7 * n mod 256)

    // found_common: SI = entry ptr in IRAM, BX = HL, CX = 0, DI = extra T - 3, DL = extra M - 2
    uint8_t *found_common = o;
    B(0x8A); B(0x04);                                    // mov al, [si]
    B(0xA8); B(0xA0);                                    // test al, A0h (free or done?)
    uint8_t *j_sp = jcc8(0x75);                          // jnz ts_special
    // Hot path: active and not done (bit 5 == 0, bit 7 == 0)
    B(0x81); B(0xC7); W(146);                            // add di, 143 + 3
    B(0x80); B(0xC2); B(19);                             // add dl, 17 + 2
    B(0xE9); uint8_t *j_nd_fin = o; W(0);                // jmp near fin_zero

    // Let the BIOS handle an unusual table or stack before any store.
    land8(j_fb); land8(j_nos); land8(j_split);
    cv_emit_r_add(1);                                    // public JP
    exit_const(bios_target, 10);                         // fallback: JP target

    // Cold: n == 0; preload -3 T and -2 M to cancel the folded offsets
    land8(j_zero);
    B(0x81); B(0xC6); W(ram);                            // add si, ram
    B(0xBF); W(0xFFFDu);                                 // mov di, -3
    B(0xB2); B(0xFE);                                    // mov dl, -2
    B(0xEB); B((uint8_t) (found_common - (o + 1)));      // jmp found_common

    // Cold: wrap-safe te_1 loop when base_off + 3 * n >= 0400h
    land8(j_sw);
    uint8_t *sw = o;
    B(0xF6); B(0x84); W(ram); B(0x10);                   // test byte [si + ram], 10h
    uint8_t *j_sw_nf = jcc8(0x75);                       // jnz nf_common
    B(0x83); B(0xC6); B(0x03);                           // add si, 3
    B(0x81); B(0xE6); W(ENV_RAM_MASK);                   // and si, 03FFh
    B(0xE2); B((uint8_t) (sw - (o + 1)));                // loop slow_wrap
    B(0x81); B(0xC6); W(ram);                            // add si, ram
    B(0xEB); B((uint8_t) (found_n_gt_0 - (o + 1)));      // jmp found_n_gt_0

    // Cold: not found (bit 4 set at step k = n - C)
    land8(j_nfo);
    B(0x89); B(0xC1);                                    // mov cx, ax (C = n, k = 0)
    uint8_t *j_nfo_c = jcc8(0xEB);                       // jmp nf_common
    land8(j_nfe);
    B(0x01); B(0xC9);                                    // add cx, cx (C = 2 * cx)
    uint8_t *j_nfe_c = jcc8(0xEB);                       // jmp nf_common
    land8(j_nfs);
    B(0x01); B(0xC9);                                    // add cx, cx
    B(0x41);                                             // inc cx (C = 2 * cx + 1)
    land8(j_sw_nf); land8(j_nfo_c); land8(j_nfe_c);
    B(0x28); B(0xC8);                                    // sub al, cl (AX = k)
    B(0x89); B(0xC2);                                    // mov dx, ax
    B(0x01); B(0xD2);                                    // add dx, dx (2 * k)
    B(0x01); B(0xC2);                                    // add dx, ax (3 * k)
    B(0x01); B(0xD3);                                    // add bx, dx (HL = base + 3 * k)
    B(0x89); B(0xD7);                                    // mov di, dx
    B(0xC1); B(0xE7); B(0x04);                           // shl di, 4 (48 * k)
    B(0x83); B(0xC7); B(126);                            // add di, 126
    B(0x00); B(0xD2);                                    // add dl, dl (6 * k mod 256)
    B(0x00); B(0xC2);                                    // add dl, al (7 * k mod 256)
    B(0x80); B(0xC2); B(15);                             // add dl, 15
    uint8_t *j_nf_fin = jcc8(0xEB);                      // jmp fin_zero

    // Cold: free (bit 5) or done (bit 7)
    land8(j_sp);
    B(0xA8); B(0x20);                                    // test al, 20h (free?)
    uint8_t *j_done = jcc8(0x74);                        // jz ts_done
    B(0x83); B(0xC7); B(127);                            // add di, 124 + 3
    B(0x80); B(0xC2); B(16);                             // add dl, 14 + 2
    uint8_t *j_free_fin = jcc8(0xEB);                    // jmp fin_zero

    land8(j_done);
    B(0x24); B(0x7F);                                    // and al, 7Fh (res 7)
    B(0xA8); B(0x40);                                    // test al, 40h (repeating?)
    uint8_t *j_rep = jcc8(0x75);                         // jnz ts_rep
    B(0x0C); B(0x20);                                    // or al, 20h (set 5)
    B(0x88); B(0x04);                                    // mov [si], al
    B(0x81); B(0xC7); W(194);                            // add di, 191 + 3
    B(0x80); B(0xC2); B(27);                             // add dl, 25 + 2
    uint8_t *j_one = jcc8(0xEB);                         // jmp fin_one

    land8(j_rep);
    B(0x88); B(0x04);                                    // mov [si], al
    B(0x81); B(0xC7); W(184);                            // add di, 181 + 3
    B(0x80); B(0xC2); B(25);                             // add dl, 23 + 2

    land8(j_one);
    B(0xB8); W(0x0001u);                                 // mov ax, 0001h (A=1, F=0)
    uint8_t *j_fin_one = jcc8(0xEB);                     // jmp finish

    // finish: deduct T-states, update R, set DE = 3, pop return PC
    {
        uint16_t rel = (uint16_t) (o - (j_nd_fin + 2));
        j_nd_fin[0] = (uint8_t) rel;
        j_nd_fin[1] = (uint8_t) (rel >> 8);
    }
    land8(j_nf_fin); land8(j_free_fin);
    B(0xB8); W(0x4400u);                                 // mov ax, 4400h (A=0, F=Z|P)
    land8(j_fin_one);
    B(0x29); B(0x3E); W(SA(cycles));                     // sub [cycles], di
    B(0x8A); B(0x36); W(ZA(r));                          // mov dh, [z80.r]
    B(0x00); B(0xF2);                                    // add dl, dh
    B(0x81); B(0xE2); W(0x807Fu);                        // and dx, 807Fh
    B(0x08); B(0xF2);                                    // or dl, dh
    B(0x88); B(0x16); W(ZA(r));                          // mov [z80.r], dl
    B(0xBA); W(0x0003u);                                 // mov dx, 3 (DE = 3)
    stack_read(X_SI);
    bp_add(2);                           // lea bp, [bp + 2]
    exit_reg(X_SI, 0);
}

// Inline V30MZ TIME_MGR (1FD3h), matching cv_bios.asm exactly (short and
// long timers, regs, flags including H and bits 5/3, T-states and R).
// Falls back to bios_target if TIMER_TABLE_BASE is outside 6000h..7BFFh.
static void emit_cv_time_mgr(uint16_t bios_target) {
    uint16_t ram = ENV_RAM_IRAM;
    uint16_t tbase = (uint16_t) (ram + (0x73D3u & ENV_RAM_MASK));

    B(0x8B); B(0x36); W(tbase);                          // mov si, [TIMER_TABLE_BASE]
    B(0x8D); B(0xBC); W(0xA000u);                        // lea di, [si - 6000h]
    B(0x81); B(0xFF); W(0x1C00u);                        // cmp di, 1C00h
    uint8_t *j_ok = jcc8(0x72);                          // jb ok
    exit_const(bios_target, 10);                         // fallback: JP target
    land8(j_ok);

    // Save Z80 BC; DI = cyc, CL = r_inc, CH = c_flag, BX = HL, SI = HL & 3FFh
    B(0x51);                                             // push cx
    B(0x89); B(0xF3);                                    // mov bx, si
    B(0x81); B(0xE6); W(ENV_RAM_MASK);                   // and si, 03FFh
    B(0xBF); W(26);                                      // mov di, 26 (jp + ld hl)
    B(0x88); B(0xE5);                                    // mov ch, ah
    B(0x80); B(0xE5); B(0x01);                           // and ch, 1 (C flag)
    B(0xB1); B(2);                                       // mov cl, 2 (M1)

    uint8_t *tm_loop = o;
    B(0x8A); B(0x84); W(ram);                            // mov al, [si + ram]
    B(0xA8); B(0x20);                                    // test al, 20h (free?)
    uint8_t *j_free = jcc8(0x75);                        // jnz tm_free
    B(0xA8); B(0x08);                                    // test al, 08h (long?)
    B(0x74); B(3);                                       // jz +3 (short)
    B(0xE9); uint8_t *j_long = o; W(0);                  // jmp near tm_long

    // Short timer
    B(0x46);                                             // inc si
    B(0x81); B(0xE6); W(ENV_RAM_MASK);                   // and si, 03FFh
    B(0xFE); B(0x8C); W(ram);                            // dec byte [si + ram]
    uint8_t *j_snz = jcc8(0x75);                         // jnz short_nz
    B(0x4E);                                             // dec si
    B(0x81); B(0xE6); W(ENV_RAM_MASK);                   // and si, 03FFh
    B(0x80); B(0x8C); W(ram); B(0x80);                   // or byte [si + ram], 80h
    B(0xA8); B(0x40);                                    // test al, 40h (repeating?)
    uint8_t *j_srep = jcc8(0x75);                        // jnz short_rep
    B(0x83); B(0xC7); B(118);                            // add di, 118
    B(0x80); B(0xC1); B(18);                             // add cl, 18
    uint8_t *j_n1 = jcc8(0xEB);                          // jmp tm_next

    land8(j_srep);
    B(0x83); B(0xC6); B(2);                              // add si, 2
    B(0x81); B(0xE6); W(ENV_RAM_MASK);                   // and si, 03FFh
    B(0x8A); B(0x84); W(ram);                            // mov al, [si + ram]
    B(0x4E);                                             // dec si
    B(0x81); B(0xE6); W(ENV_RAM_MASK);                   // and si, 03FFh
    B(0x88); B(0x84); W(ram);                            // mov [si + ram], al
    B(0x4E);                                             // dec si
    B(0x81); B(0xE6); W(ENV_RAM_MASK);                   // and si, 03FFh
    B(0x81); B(0xC7); W(139);                            // add di, 139
    B(0x80); B(0xC1); B(22);                             // add cl, 22
    uint8_t *j_n2 = jcc8(0xEB);                          // jmp tm_next

    land8(j_snz);
    B(0x4E);                                             // dec si
    B(0x81); B(0xE6); W(ENV_RAM_MASK);                   // and si, 03FFh
    B(0x83); B(0xC7); B(72);                             // add di, 72
    B(0x80); B(0xC1); B(11);                             // add cl, 11
    uint8_t *j_n3 = jcc8(0xEB);                          // jmp tm_next

    land8(j_free);
    B(0x83); B(0xC7); B(27);                             // add di, 27
    B(0x80); B(0xC1); B(4);                              // add cl, 4

    // tm_next: check bit 4 (last entry)
    uint8_t *tm_next = o;
    land8(j_n1); land8(j_n2); land8(j_n3);
    B(0xF6); B(0x84); W(ram); B(0x10);                   // test byte [si + ram], 10h
    uint8_t *j_done = jcc8(0x75);                        // jnz tm_done
    B(0x83); B(0xC7); B(47);                             // add di, 47
    B(0x80); B(0xC1); B(7);                              // add cl, 7
    B(0x83); B(0xC3); B(3);                              // add bx, 3
    B(0x83); B(0xC6); B(3);                              // add si, 3
    B(0x81); B(0xE6); W(ENV_RAM_MASK);                   // and si, 03FFh
    B(0xE9); W((uint16_t) (tm_loop - (o + 2)));          // jmp near tm_loop

    land8(j_done);
    B(0x83); B(0xC7); B(23);                             // add di, 23
    B(0x80); B(0xC1); B(3);                              // add cl, 3
    B(0x88); B(0xFC);                                    // mov ah, bh
    B(0x80); B(0xE4); B(0x28);                           // and ah, 28h (bits 5/3 of H)
    B(0x80); B(0xCC); B(0x10);                           // or ah, 10h (H flag)
    B(0x08); B(0xEC);                                    // or ah, ch (C flag)
    B(0x29); B(0x3E); W(SA(cycles));                     // sub [cycles], di
    B(0x8A); B(0x2E); W(ZA(r));                          // mov ch, [z80.r]
    B(0x00); B(0xE9);                                    // add cl, ch
    B(0x81); B(0xE1); W(0x807Fu);                        // and cx, 807Fh
    B(0x08); B(0xE9);                                    // or cl, ch
    B(0x88); B(0x0E); W(ZA(r));                          // mov [z80.r], cl
    B(0x59);                                             // pop cx (restore BC)
    stack_read(X_SI);
    bp_add(2);                           // lea bp, [bp + 2]
    exit_reg(X_SI, 0);

    // Out-of-line long timer handler (keeps hot short-timer loop compact)
    {
        uint16_t rel = (uint16_t) (o - (j_long + 2));
        j_long[0] = (uint8_t) rel;
        j_long[1] = (uint8_t) (rel >> 8);
    }
    B(0x56);                                             // push si (entry_off)
    B(0x83); B(0xC7); B(67);                             // add di, 67
    B(0x80); B(0xC1); B(11);                             // add cl, 11
    B(0x46);                                             // inc si
    B(0x81); B(0xE6); W(ENV_RAM_MASK);                   // and si, 03FFh
    B(0xA8); B(0x40);                                    // test al, 40h (repeating?)
    uint8_t *j_l1 = jcc8(0x74);                          // jz long_oneshot
    B(0x83); B(0xC7); B(31);                             // add di, 31
    B(0x80); B(0xC1); B(5);                              // add cl, 5
    B(0x8A); B(0x94); W(ram);                            // mov dl, [si + ram]
    B(0x46);                                             // inc si
    B(0x81); B(0xE6); W(ENV_RAM_MASK);                   // and si, 03FFh
    B(0x8A); B(0xB4); W(ram);                            // mov dh, [si + ram]
    B(0x89); B(0xD6);                                    // mov si, dx
    B(0x81); B(0xE6); W(ENV_RAM_MASK);                   // and si, 03FFh
    uint8_t *j_ldec = jcc8(0xEB);                        // jmp long_dec

    land8(j_l1);
    B(0x83); B(0xC7); B(12);                             // add di, 12
    B(0x80); B(0xC1); B(1);                              // add cl, 1

    land8(j_ldec);
    B(0x8A); B(0x94); W(ram);                            // mov dl, [si + ram]
    B(0x46);                                             // inc si
    B(0x81); B(0xE6); W(ENV_RAM_MASK);                   // and si, 03FFh
    B(0x8A); B(0xB4); W(ram);                            // mov dh, [si + ram]
    B(0x4A);                                             // dec dx
    B(0x88); B(0xB4); W(ram);                            // mov [si + ram], dh
    B(0x4E);                                             // dec si
    B(0x81); B(0xE6); W(ENV_RAM_MASK);                   // and si, 03FFh
    B(0x88); B(0x94); W(ram);                            // mov [si + ram], dl
    B(0x88); B(0xF0);                                    // mov al, dh
    B(0x08); B(0xD0);                                    // or al, dl
    B(0x30); B(0xED);                                    // xor ch, ch (c_flag = 0)
    B(0x83); B(0xC7); B(54);                             // add di, 54
    B(0x80); B(0xC1); B(9);                              // add cl, 9
    B(0x85); B(0xD2);                                    // test dx, dx
    uint8_t *j_lnz = jcc8(0x75);                         // jnz long_nz

    B(0x83); B(0xC7); B(72);                             // add di, 72
    B(0x80); B(0xC1); B(7);                              // add cl, 7
    B(0x58);                                             // pop ax (entry_off)
    B(0x96);                                             // xchg ax, si (SI=entry, AX=p)
    B(0x80); B(0x8C); W(ram); B(0x80);                   // or byte [si + ram], 80h
    B(0xF6); B(0x84); W(ram); B(0x40);                   // test byte [si + ram], 40h
    uint8_t *j_lrep = jcc8(0x75);                        // jnz long_rep
    B(0x30); B(0xC0);                                    // xor al, al
    B(0x83); B(0xC7); B(34);                             // add di, 34
    B(0x80); B(0xC1); B(3);                              // add cl, 3
    B(0xE9); W((uint16_t) (tm_next - (o + 2)));          // jmp near tm_next

    land8(j_lrep);
    B(0x56);                                             // push si (entry_off)
    B(0x89); B(0xC6);                                    // mov si, ax (p & 3FFh)
    B(0x83); B(0xC6); B(2);                              // add si, 2
    B(0x81); B(0xE6); W(ENV_RAM_MASK);                   // and si, 03FFh
    B(0x8A); B(0x94); W(ram);                            // mov dl, [si + ram]
    B(0x46);                                             // inc si
    B(0x81); B(0xE6); W(ENV_RAM_MASK);                   // and si, 03FFh
    B(0x8A); B(0xB4); W(ram);                            // mov dh, [si + ram]
    B(0x83); B(0xEE); B(3);                              // sub si, 3
    B(0x81); B(0xE6); W(ENV_RAM_MASK);                   // and si, 03FFh
    B(0x88); B(0x94); W(ram);                            // mov [si + ram], dl
    B(0x46);                                             // inc si
    B(0x81); B(0xE6); W(ENV_RAM_MASK);                   // and si, 03FFh
    B(0x88); B(0xB4); W(ram);                            // mov [si + ram], dh
    B(0x5E);                                             // pop si (entry_off)
    B(0x30); B(0xC0);                                    // xor al, al
    B(0x83); B(0xC7); B(93);                             // add di, 93
    B(0x80); B(0xC1); B(13);                             // add cl, 13
    B(0xE9); W((uint16_t) (tm_next - (o + 2)));          // jmp near tm_next

    land8(j_lnz);
    B(0x5E);                                             // pop si (entry_off)
    B(0x83); B(0xC7); B(34);                             // add di, 34
    B(0x80); B(0xC1); B(3);                              // add cl, 3
    B(0xE9); W((uint16_t) (tm_next - (o + 2)));          // jmp near tm_next
}

// Inline V30MZ READ_REGISTER (1FDCh): call TMS9918A status stub, R += 3, RET.
static void emit_cv_read_register(void) {
    cv_emit_r_add(3);
#ifdef GGSWAN_SG_STAT_LAZY
    emit_stat_ask(1, 0);
#else
    stack_read(X_SI);
#endif
    call_near(env->sg_st_off);
    bp_add(2);                           // lea bp, [bp + 2]
    exit_reg(X_SI, 31);
}

// Inline V30MZ RAND_GEN (1FFDh): 16-bit LFSR at RAND_NUM (73C8h), R += 12, RET.
static void emit_cv_rand_gen(void) {
    uint16_t r_iram = (uint16_t) (ENV_RAM_IRAM + (0x73C8u & ENV_RAM_MASK));
    B(0x8B); B(0x1E); W(r_iram);                         // mov bx, [RAND_NUM]
    B(0x88); B(0xF8);                                    // mov al, bh
    B(0xD0); B(0xC0);                                    // rol al, 1
    B(0x30); B(0xF8);                                    // xor al, bh
    B(0xD0); B(0xD8);                                    // rcr al, 1
    B(0xD1); B(0xD3);                                    // rcl bx, 1
    B(0x89); B(0x1E); W(r_iram);                         // mov [RAND_NUM], bx
    B(0x84); B(0xFF);                                    // test bh, bh
    B(0x9F);                                             // lahf
    B(0x80); B(0xE4); B(0xC4);                           // and ah, C4h (S, Z, P)
    B(0x88); B(0xF8);                                    // mov al, bh
    B(0x24); B(0x28);                                    // and al, 28h (bits 5/3)
    B(0x08); B(0xC4);                                    // or ah, al
    B(0x88); B(0xD8);                                    // mov al, bl (A = L)
    cv_emit_r_add(13);
    stack_read(X_SI);
    bp_add(2);                           // lea bp, [bp + 2]
    exit_reg(X_SI, 95);
}

// VBlank poll: skip only complete taken turns with an already clear status.
// The final turn is still the ordinary translated code (including CALL/RET).
// Only the built-in BIOS is eligible; the BIOS NATIVE switch also gates this.
static void emit_cv_vblank_prefix(uint16_t pc, int n, uint16_t out_max) {
    if (!c_cv_hle || env->no_fast || !env->sg_st_off || out_max < 420
        || ENV_RAM_MASK != 0x03FFu || pc < 0x8000u || pc > 0xFFB8u
        || (pc & 0x3FFFu) > 0x3FF8u || (c_cv_megacart && pc >= 0xC000u))
        return;
    uint8_t call = rd(pc) == 0xCD;
    if (call) {
        if (n != 1 || ins[0].trace || rd(pc + 1) != 0xDC || rd(pc + 2) != 0x1F)
            return;
        if (rd(0x1FDCu) != 0xC3) return;
        uint16_t t = rd(0x1FDDu) | ((uint16_t) rd(0x1FDEu) << 8);
        if (t > 0x1FFDu || rd(t) != 0xDB || rd(t + 1) != 0xBF || rd(t + 2) != 0xC9)
            return;
    } else if (n != 3 || rd(pc) != 0xDB || rd(pc + 1) != 0xBF) {
        return;
    }
    uint16_t q = pc + (call ? 3 : 2);
    uint8_t op = rd(q++), test_t, test_m = 1, keep, a, f, jr, jp;
    if (op == 0xE6 && rd(q) == 0x80) {                  // AND 80h / Z
        q++; test_t = 7; keep = 0; a = 0; f = 0x54; jr = 0x28; jp = 0xCA;
    } else if (op == 0xFE && rd(q) == 0x80) {           // CP 80h / C
        q++; test_t = 7; keep = 0; a = 0x1F; f = 0x87; jr = 0x38; jp = 0xDA;
    } else if (op == 0xCB && rd(q) == 0x7F) {           // BIT 7,A / Z
        q++; test_t = 8; test_m = 2; keep = 1; a = 0x1F; f = 0x5C; jr = 0x28; jp = 0xCA;
    } else if (op == 0xB7 || op == 0xA7) {              // OR A / AND A / P
        test_t = 4; keep = 0; a = 0x1F; f = op == 0xB7 ? 0x08 : 0x18; jr = 0; jp = 0xF2;
    } else if (op == 0x07) {                            // RLCA / NC
        test_t = 4; keep = 0xC4; a = 0x3E; f = 0x28; jr = 0x30; jp = 0xD2;
    } else return;
    uint8_t j = rd(q), bt;
    if (jr && j == jr && (uint16_t) (q + 2 + (int8_t) rd(q + 1)) == pc)
        bt = 12;
    else if (j == jp && (uint16_t) (rd(q + 1) | ((uint16_t) rd(q + 2) << 8)) == pc)
        bt = 10;
    else return;
    // CALL 17 + public JP 10 + IN 11 + RET 10; direct IN 11.
    uint8_t step = (call ? 48 : 11) + test_t + bt;
    uint8_t m1 = (call ? 4 : 1) + test_m + 1;
    uint8_t *bad[4], nb = 0;
    B(0x83); B(0x3E); W(SA(cycles)); B(step);           // cmp [cycles], step
    bad[nb++] = jcc8(0x7E);                             // jle normal
    B(0x80); B(0x3E); W(VS(status)); B(0);               // cmp [status],0
    bad[nb++] = jcc8(0x75);                             // jne normal (real read)
    if (call) {
        B(0x8D); B(0xBE); W(0x9FFEu);                  // lea di,[bp-6002h]
        B(0x81); B(0xFF); W(0x1FFEu);                  // both pushed bytes in RAM
        bad[nb++] = jcc8(0x77);
        B(0x81); B(0xE7); W(ENV_RAM_MASK);              // physical offset of SP-2
        B(0x81); B(0xFF); W(ENV_RAM_MASK);
        bad[nb++] = jcc8(0x74);                         // no word across mirror
        B(0xC7); B(0x85); W(ENV_RAM_IRAM); W(pc + 3);   // residual CALL return
    }
    // k = floor((cycles-1)/step): leave a positive budget for the real turn.
    B(0x50); B(0x52);                                   // push ax; push dx
    B(0xA1); W(SA(cycles)); B(0x48);                    // mov ax,[cycles]; dec ax
    B(0x31); B(0xD2);                                   // xor dx,dx
    B(0xBE); W(step); B(0xF7); B(0xF6);                 // mov si,step; div si
    B(0x6B); B(0xF0); B(step);                          // imul si,ax,step
    B(0x29); B(0x36); W(SA(cycles));                    // sub [cycles],si
    B(0x6B); B(0xC0); B(m1);                            // imul ax,ax,m1
    B(0x8A); B(0x16); W(ZA(r));                         // mov dl,[r]
    B(0x88); B(0xD6);                                   // mov dh,dl
    B(0x80); B(0xE6); B(0x80);                          // and dh,80h
    B(0x00); B(0xC2);                                   // add dl,al
    B(0x80); B(0xE2); B(0x7F);                          // and dl,7Fh
    B(0x08); B(0xF2);                                   // or dl,dh
    B(0x88); B(0x16); W(ZA(r));                         // mov [r],dl
    B(0x5A); B(0x58);                                   // pop dx; pop ax
    call_near(env->sg_st_off);                          // clear latch/line/IRQ once
    if (keep) {
        B(0x80); B(0xE4); B(keep);                     // keep C or S/Z/PV
        B(0x80); B(0xCC); B(f);                        // or ah,flags
        B(0xB0); B(a);                                 // mov al,result
    } else {
        B(0xB8); W(a | ((uint16_t) f << 8));           // mov ax,result and flags
    }
    for (uint8_t i = 0; i < nb; i++) land8(bad[i]);
}

// WR_SPR_NM_TBL (1FC4h): four-byte indexed records, all in work RAM.
// The guards restrict the burst to one dirty tile per record and an
// ordinary VDP address command. Resume at ws_1 before an event boundary.
static void emit_cv_wr_spr(uint16_t target, uint16_t order, uint16_t local) {
    uint16_t ram = ENV_RAM_IRAM;
    uint16_t mask = ENV_RAM_MASK;
    uint16_t va = ram + (0x73F2u & mask);
    uint8_t *bad[5];
    B(0x80); B(0x3E); W(VS(latch_full)); B(0);            // cmp [latch_full],0
    bad[0] = jcc8(0x75);
    B(0x8B); B(0x36); W(va);                             // mov si,[VRAM_ADDR_TABLE]
    B(0xF7); B(0xC6); W(0x8003u);                        // test si,8003h
    bad[1] = jcc8(0x75);
    B(0x8D); B(0xBE); W(0x9FFCu);                        // lea di,[bp-6004h]
    B(0x81); B(0xFF); W(0x1FFAu);                        // cmp di,1FFAh
    bad[2] = jcc8(0x77);
    B(0x89); B(0xEF);                                    // mov di,bp
    B(0x81); B(0xE7); W(mask);
    B(0x83); B(0xEF); B(4);                              // sub di,4
    B(0x81); B(0xFF); W(0x03FAu);                        // cmp di,03FAh
    bad[3] = jcc8(0x77);
    B(0x81); B(0x3E); W(SA(cycles)); W(134);             // cmp word [cycles],134
    bad[4] = jcc8(0x7C);
    uint8_t *enter = jcc8(0xEB);
    for (uint8_t i = 0; i < 5; i++) land8(bad[i]);
    cv_emit_r_add(1);
    exit_const(target, 10);                             // original public JP
    land8(enter);

    // The BIOS loads both HL and DE once before ws_1 (patch 343).
    B(0x88); B(0xC5);                                    // mov ch,al
    B(0x89); B(0xF2);                                    // mov dx,si
    B(0xC7); B(0x85); W(ram + 2); W(target + 8);          // [SP-2] = CALL return
    B(0x88); B(0xD0);                                    // mov al,dl
    call_near(env->sg_ctl_off);
    B(0x88); B(0xF0);                                    // mov al,dh
    B(0x0C); B(0x40);                                    // or al,40h
    call_near(env->sg_ctl_off);
    B(0x84); B(0xC0); B(0x9F);                           // test al,al / lahf
    B(0x80); B(0xE4); B(0xC4);                           // and ah,C4h
    B(0x52); B(0x88); B(0xC2);                           // push dx / mov dl,al
    B(0x80); B(0xE2); B(0x28); B(0x08); B(0xD4);         // and dl,28h / or ah,dl
    B(0x5A);                                             // pop dx
    B(0xBB); W(order);                                   // mov bx,order (HL)
    B(0xBA); W(local);                                   // ld de,(LOCAL_SPR_TABLE)
    sub_cycles(134);
    cv_emit_r_add(14);
    sg_vram_es();

    uint16_t resume = (uint16_t) (target + 15);          // ws_1: PUSH BC
    uint16_t loop = here();
    B(0x81); B(0x3E); W(SA(cycles)); W(202);             // 197 + 5 for last DJNZ and RET
    uint8_t *enough = jcc8(0x7D);                        // jge record
    exit_const(resume, 0);
    land8(enough);

    B(0x50);                                             // save A,F on host stack
    B(0x89); B(0xEF); B(0x81); B(0xE7); W(mask);          // di = SP & mask
    B(0x89); B(0xDE); B(0x81); B(0xE6); W(mask);          // si = HL & mask
    B(0x89); B(0xF0); B(0x29); B(0xF8);                  // mov ax,si / sub ax,di
    B(0x3D); W(0xFFFCu);                                 // cmp ax,-4
    uint8_t *hl_stk = jcc8(0x73);                        // jae bail (HL in [SP-4..SP-1])
    B(0x31); B(0xC0);                                    // xor ax,ax
    B(0x8A); B(0x84); W(ram);                            // mov al,[si+RAM]
    B(0xC1); B(0xE0); B(2);                              // shl ax,2
    B(0x05); W(local & mask);                            // add ax,local offset
    B(0x25); W(mask);                                    // and ax,mask
    B(0x89); B(0xC6);                                    // mov si,ax
    // A record across the end of the 1 KiB RAM (its mirror), or HL inside
    // [SP-4..SP-1]: let the BIOS run this one and the rest from ws_1
    // without modifying [SP-4..SP-1] beforehand.
    B(0x81); B(0xFE); W(0x03FDu);                        // cmp si,03FDh
    uint8_t *rec_ok = jcc8(0x72);                        // jb rec_ok
    land8(hl_stk);
    B(0x58);                                             // restore A,F
    exit_const(resume, 0);
    land8(rec_ok);
    // PUSH BC / PUSH HL leave these bytes even after the POPs.
    B(0x89); B(0x8D); W(ram - 2);                        // mov [di+RAM-2],cx
    B(0x89); B(0x9D); W(ram - 4);                        // mov [di+RAM-4],bx
    B(0x8B); B(0x84); W(ram);                            // mov ax,[si+RAM]
    B(0x8B); B(0x94); W(ram + 2);                        // mov dx,[si+RAM+2]
    B(0x8B); B(0x3E); W(VS(addr));                       // mov di,[VDP.addr]
    B(0x26); B(0x39); B(0x85); W(SG_VRAM_OFF);            // cmp es:[di+VRAM],ax
    uint8_t *changed = jcc8(0x75);
    B(0x26); B(0x39); B(0x95); W(SG_VRAM_OFF + 2);        // cmp es:[di+VRAM+2],dx
    uint8_t *same = jcc8(0x74);
    land8(changed);
    B(0x26); B(0x89); B(0x85); W(SG_VRAM_OFF);            // mov es:[di+VRAM],ax
    B(0x26); B(0x89); B(0x95); W(SG_VRAM_OFF + 2);        // mov es:[di+VRAM+2],dx
    B(0x89); B(0xFE);                                    // mov si,di
    B(0xC1); B(0xEE); B(4);                              // shr si,4
    B(0xC6); B(0x84); W(SG_DIRTY_ADDR); B(1);
    B(0xC1); B(0xEE); B(5);                              // shr si,5
    B(0xC6); B(0x84); W(SG_PAGE_ADDR); B(1);
    B(0xC6); B(0x06); W(SG_ANY_ADDR); B(1);
    land8(same);
    B(0x83); B(0xC7); B(4);                              // add di,4
    B(0x81); B(0xE7); W(0x3FFFu);
    B(0x89); B(0x3E); W(VS(addr));
    B(0x88); B(0x36); W(VS(read_buffer));                // last OTIR byte = DH
    // Latch is already clear; no port reads or control writes in ws_1.
    B(0x58);                                             // restore A
    B(0xB4); B(0x40);                                    // F = Z (OTIR ends with B=0)
    B(0xF6); B(0xC6); B(0x80);                           // test dh,80h
    B(0x74); B(3); B(0x80); B(0xCC); B(2);               // jz +3 / or ah,N
    B(0xBA); W(local);                                   // DE = LOCAL_SPR_TABLE
    B(0x43); B(0xFE); B(0xCD);                           // inc bx / dec ch
    sub_cycles(197);
    cv_emit_r_add(20);
    B(0x84); B(0xED);                                    // test ch,ch
    uint8_t *last = jcc8(0x74);
    jmp_near(loop);
    land8(last);
    sub_cycles(5);                                      // DJNZ 8T not 13T, RET 10T
    cv_emit_r_add(1);
    stack_read(X_SI);
    bp_add(2);                              // lea bp,[bp+2]
    exit_reg(X_SI, 0);
}

// cvswan: native block for a hooked BIOS entry (inline V30MZ x86 for short
// routines, DRC_H_CV_HLE C helper for long ones). Returns 0 to fall back to
// normal Z80 translation.
static int emit_cv_hle(uint16_t pc, uint8_t *out, uint16_t out_off, uint16_t out_max, drc_result_t *res) {
    // TIME_MGR emits the long-timer path after exit_reg (575 bytes
    // including the four-way MegaCart exit in the host build).
    // (WRITER's loop is not a jump of the table: the helper's block below)
    if (out_max < 512 || (pc == 0x1FD3 && out_max < 608) || (rd(pc) != 0xC3 && !CV_WRITER(pc)))
        return 0;
    if (pc == 0x1FDC && !env->sg_st_off)
        return 0;
    uint16_t bios_target = (uint16_t) (rd((uint16_t) (pc + 1))
                                       | ((uint16_t) rd((uint16_t) (pc + 2)) << 8));
    uint16_t order = 0, local = 0;
    if (pc == 0x1FC4) {
        // worst case (WR_SPR ~445B + 4-way exit_reg 135B = 580B)
        if (out_max < 608 || !env->sg_ctl_off || ENV_RAM_MASK != 0x03FFu || FLAT)
            return 0;
        // Fixed cartridge header (including MegaCart's fixed slot).
        local = (uint16_t) (rd(0x8002) | ((uint16_t) rd(0x8003) << 8));
        order = (uint16_t) (rd(0x8004) | ((uint16_t) rd(0x8005) << 8));
        if (order < 0x6000u || order > 0x7F00u ||
            local < 0x6000u || local > 0x7C00u)
            return 0;
    }
    cold_off = 1;
    o = o_start = out; o_base = out_off; o_limit = out + out_max;
    block_start_off = out_off; block_pc = pc;
    fkind = K_AH; cf_valid = 0; hl_es = 0; cyc = 0;
    force_nolink = 0; idle_block = 0;
    cold_n = 0; cold_fail = 0; cold_emitting = 0;
    switch (pc) {
    case 0x1FC4: emit_cv_wr_spr(bios_target, order, local); break;
    case 0x1FD0: emit_cv_test_signal(bios_target); break;
    case 0x1FD3: emit_cv_time_mgr(bios_target); break;
    case 0x1FDC: emit_cv_read_register(); break;
    case 0x1FFD: emit_cv_rand_gen(); break;
    default:
        B(0xC7); B(0x06); W(SA(arg)); W(pc);             // mov word [arg], pc
        helper(DRC_H_CV_HLE);
        B(0x8B); B(0x36); W(ZA(pc));                     // mov si, [z80.pc]
        exit_reg(X_SI, 0);
        break;
    }
    res->length = (uint16_t) (o - o_start);
    res->z80_instr = 1;
    res->z80_end = (uint16_t) (pc + 3);
    return 1;
}
#endif

#ifdef GGSWAN_MSX
#define MSX_HLE(a) (env->msx_hle && msx_hle_entry(a))
#ifdef MSX_BIOS_FILL_SLICE
#define MSX_FILL_BOUNDARY(a) ((a) == 0x0271u)
#else
#define MSX_FILL_BOUNDARY(a) 0
#endif
#ifdef MSX_BIOS_COPY_SLICE
#define MSX_COPY_BOUNDARY(a) ((a) == 0x0286u || (a) == 0x029Cu)
#else
#define MSX_COPY_BOUNDARY(a) 0
#endif
#define MSX_SLICE_BOUNDARY(a) (MSX_FILL_BOUNDARY(a) || MSX_COPY_BOUNDARY(a))
static int emit_msx_hle(uint16_t pc, uint8_t *out, uint16_t out_off, uint16_t out_max, drc_result_t *res) {
    if (out_max < 64 || rd(pc) != 0xC3)
        return 0;
    cold_off = 1;
    o = o_start = out; o_base = out_off; o_limit = out + out_max;
    block_start_off = out_off; block_pc = pc;
    fkind = K_AH; cf_valid = 0; hl_es = 0; cyc = 0;
    force_nolink = 0; idle_block = 0;
    cold_n = 0; cold_fail = 0; cold_emitting = 0;
    B(0xC7); B(0x06); W(SA(arg)); W(pc);                 // mov word [arg], pc
    helper(DRC_H_MSX_HLE);
    B(0x8B); B(0x36); W(ZA(pc));                         // mov si, [z80.pc]
    exit_reg(X_SI, 0);
    res->length = (uint16_t) (o - o_start);
    res->z80_instr = 1;
    res->z80_end = (uint16_t) (pc + 3);
    return 1;
}
#endif

/* === The flags the code at an address reads (patch 524; see xn_need) === */

#define NEED_STEPS 12   // instructions looked at from an address, all ways together
#define NEED_WAYS 3     // ways put aside at conditional jumps

/*
 * May the code at a be looked at for the block at from: is what is there
 * now what runs whenever the block's exit is taken? ROM in the block's
 * own slot (its bank is the block's key) or in the slot that never
 * changes (ggswan, smsswan: slot 0, and a change of it throws all the
 * blocks away, main.c gg_platform_bank); cvswan: the BIOS and the
 * cartridge, but a BIOS routine done here (CV_HLE: its block is not made
 * from the Z80 code) and the MegaCart's bank from outside it; msxswan: the
 * block's 8 KiB page, for a block in the cartridge's pages (the BIOS has
 * loops the runtime does in one go by their address). Never RAM, never
 * sfswan and zxswan (one memory, all of it RAM).
 */
static uint8_t need_at(uint16_t a, uint16_t from) {
#ifdef GGSWAN_COLECO
    return ROM_CODE_ADDR(a) && !CV_HLE(a) && !(c_cv_megacart && a >= 0xC000u && from < 0xC000u);
#elif defined(GGSWAN_MSX)
    return from >= 0x4000u && a < 0xC000u && !((a ^ from) & 0xE000u)
        && !MSX_HLE(a) && !MSX_SLICE_BOUNDARY(a);
#else
    return ROM_CODE_ADDR(a) && (a < 0x4000u || !((a ^ from) & 0xC000u));
#endif
}

// What an instruction reads of the flags. decode()'s fread has more: the
// flags an instruction only keeps, where the code made for it wants them
// in AH (ADD HL,rr: S, Z, P/V; INC (HL): C; CPL, SCF, LD A,I...). Kept is
// not read: the next instruction that reads or writes them says.
static uint8_t need_fread(const ins_t *S) {
    uint8_t op = S->op;
    if (!S->fread)
        return 0;
    if (S->pre == 0) {
        if ((op & 0xCF) == 0x09 || op == 0x34 || op == 0x35 || op == 0x2F || op == 0x37)
            return 0;                       // ADD HL,rr; INC/DEC (HL); CPL; SCF
        if (op == 0x3F) return FC;          // CCF
    } else if ((S->pre == 0xDD || S->pre == 0xFD) && !S->cb) {
        if ((op & 0xCF) == 0x09 || op == 0x34 || op == 0x35)
            return 0;                       // ADD IX,rr; INC/DEC (IX+d)
    } else if (S->pre == 0xED) {
        if (op == 0x57 || op == 0x5F || op == 0x67 || op == 0x6F || op == 0xA1 || op == 0xA9)
            return 0;                       // LD A,I; LD A,R; RRD; RLD; CPI; CPD
    }
    return S->fread;
}

/*
 * The instructions without a prefix as flags_need wants them, by their
 * first byte: what they do in bits 2-6 (NQ_*), the length in bits 0-1;
 * 0: decode() has it (DD, ED, FD; LD (nn),A and LD (nn),HL: the mapper;
 * LD SP,nn; CB is in the code). A table and no call of decode() (a far
 * call that fills twenty fields): with decode() for every instruction a
 * block took a tenth longer to make. The same as decode() and need_fread
 * have them: host/drctest.py --scan asks drc_test_quick for every byte,
 * and checks what flags_need says with the interpreter.
 */
enum {
    NQ_NONE = 0,   // nothing to the flags: LD, INC rr, EX DE,HL, EXX, NOP, DI, IN A,(n), OUT (n),A
    NQ_ALL,        // writes them all: ADD, SUB, AND, XOR, OR, CP
    NQ_ALLC,       // the same and reads C: ADC, SBC
    NQ_NOC,        // writes all but C: INC r, DEC r
    NQ_HNC,        // writes H, N, C: ADD HL,rr; RLCA; RRCA; SCF
    NQ_PUSH, NQ_POP, NQ_POPAF,
    NQ_HNCC,       // reads C, writes H, N, C: RLA, RRA, CCF
    NQ_DAA,        // reads C, N, H, writes all
    NQ_CPL,        // writes H, N
    NQ_SPX,        // INC SP, DEC SP, EX (SP),HL: the stack is not as a CALL left it
    NQ_JR, NQ_JRC, NQ_JP, NQ_JPC, NQ_CALL, NQ_CALLC, NQ_RET, NQ_RETC,
    NQ_READ        // the looking ends here, what is not written yet counts as read:
                   // PUSH AF, EX AF,AF', EI, HALT, JP (HL), LD SP,HL, RST
};
static const uint8_t GGFAR need_q[256] = {
    0x01, 0x03, 0x01, 0x01, 0x0D, 0x0D, 0x02, 0x11, 0x51, 0x11, 0x01, 0x01, 0x0D, 0x0D, 0x02, 0x11,
    0x36, 0x03, 0x01, 0x01, 0x0D, 0x0D, 0x02, 0x21, 0x32, 0x11, 0x01, 0x01, 0x0D, 0x0D, 0x02, 0x21,
    0x36, 0x03, 0x00, 0x01, 0x0D, 0x0D, 0x02, 0x25, 0x36, 0x11, 0x03, 0x01, 0x0D, 0x0D, 0x02, 0x29,
    0x36, 0x00, 0x00, 0x2D, 0x0D, 0x0D, 0x02, 0x11, 0x36, 0x11, 0x03, 0x2D, 0x0D, 0x0D, 0x02, 0x21,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x51, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
    0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x09, 0x09, 0x09, 0x09, 0x09, 0x09, 0x09, 0x09,
    0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x09, 0x09, 0x09, 0x09, 0x09, 0x09, 0x09, 0x09,
    0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05,
    0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05,
    0x4D, 0x19, 0x3F, 0x3B, 0x47, 0x15, 0x06, 0x51, 0x4D, 0x49, 0x3F, 0x00, 0x47, 0x43, 0x0A, 0x51,
    0x4D, 0x19, 0x3F, 0x02, 0x47, 0x15, 0x06, 0x51, 0x4D, 0x01, 0x3F, 0x02, 0x47, 0x00, 0x0A, 0x51,
    0x4D, 0x19, 0x3F, 0x2D, 0x47, 0x15, 0x06, 0x51, 0x4D, 0x51, 0x3F, 0x01, 0x47, 0x00, 0x06, 0x51,
    0x4D, 0x1D, 0x3F, 0x01, 0x47, 0x51, 0x06, 0x51, 0x4D, 0x51, 0x3F, 0x51, 0x47, 0x00, 0x06, 0x51,
};

/*
 * The flags the code at pc reads before it writes them, for an exit of the
 * block at from: the instructions from pc on, through JR, JP and CALL, both
 * ways of a conditional jump, and back from a called routine that leaves
 * the stack as it found it (PUSH and POP in pairs) - NEED_STEPS
 * instructions in all. Where the looking ends before every flag has been
 * written - no steps left, an instruction the interpreter runs, a RET or
 * JP (HL) to who knows where, a mapper write, an address need_at refuses -
 * the flags not written yet count as read.
 */
static uint8_t flags_need(uint16_t pc, uint16_t from) {
    static const uint8_t cc_flag[4] = { FZ, FC, FP, FS };
    ins_t S;
    uint16_t w_pc[NEED_WAYS], w_ret[NEED_WAYS], ret = 0;
    uint8_t w_wr[NEED_WAYS];
    int8_t w_sd[NEED_WAYS], sd = -1;   // sd: words pushed since the CALL (-1: no CALL, or lost)
    uint8_t ways = 0, steps = NEED_STEPS, need = 0, wr = 0;
    // (ask: need_at for pc - after a jump, in another 8 KiB than the
    // instruction before, among cvswan's BIOS entries; not for every
    // instruction in a row. room: the bytes from pc to the end of its 8 KiB)
    uint8_t ask = 1;
    decode_look = 1;
    for (;;) {
        if (((need | wr) & FALL) == FALL) {
            // this way is settled: another one put aside?
            if (!ways || need == FALL) break;
            ways--;
            pc = w_pc[ways]; wr = w_wr[ways]; sd = w_sd[ways]; ret = w_ret[ways];
            ask = 1;
            continue;
        }
        if (!steps || (ask && !need_at(pc, from))) { need |= FALL & (uint8_t) ~wr; continue; }
        steps--;
        uint16_t room = (uint16_t) (~pc & 0x1FFFu);
        uint8_t b = rd(pc);
        uint8_t q = need_q[b], kind, len, op = b;
        uint16_t t = 0;
        uint8_t sp = 0;   // the stack: 1 a PUSH, 2 a POP, 3 SP moved or its top touched another way
#ifdef GGSWAN_MSX
        if (b == 0xD3) q = 0;   // (OUT (A8h),A: the slots - decode() ends the looking there)
#endif
        if (q) {
            kind = q >> 2;
            len = q & 3;
        } else if (b == 0xCB) {
            // RLC ... SRL (SLL: the interpreter's), BIT, RES, SET
            uint8_t c = rd((uint16_t) (pc + 1));
            len = 2;
            kind = c >= 0x80 ? NQ_NONE : c >= 0x40 ? NQ_NOC
                 : (c & 0xF8) == 0x30 ? NQ_READ : (c & 0xF0) == 0x10 ? NQ_ALLC : NQ_ALL;
        } else {
            decode(pc, &S);
            len = S.len;
            if (S.step || S.term == T_STOP || S.term == T_END_AFTER || (uint16_t) (len - 1) > room
#ifdef GGSWAN_MSX
                || (S.pre == 0xED && (S.op & 0xC7) == 0x41)   // (OUT (C),r: the slots, if C is A8h)
#endif
               ) {
                need |= FALL & (uint8_t) ~wr;
                continue;
            }
            need |= need_fread(&S) & FALL & (uint8_t) ~wr;
            wr |= S.fwrite;
            if (S.term != T_NONE) {
                // (of these only RETI, RETN, JP (IX) and the block
                // instructions end a block: to anywhere, or the runtime's)
                need |= FALL & (uint8_t) ~wr;
                continue;
            }
            kind = NQ_NONE;
            // (PUSH IX and POP IX as PUSH and POP; LD SP,nn; EX (SP),IX. LD SP,HL
            // and the like ended the looking above.)
            op = S.op;
            if (S.pre == 0xDD || S.pre == 0xFD) {
                if (S.cb) op = 0;
            } else if (S.pre) {
                op = 0;
            }
            if (op == 0xE5) sp = 1;
            else if (op == 0xE1) sp = 2;
            else if (op == 0x31 || op == 0xE3) sp = 3;
        }
        // (an instruction over the end of its 8 KiB: not looked at)
        if ((uint16_t) (len - 1) > room) { need |= FALL & (uint8_t) ~wr; continue; }
        uint16_t nx = (uint16_t) (pc + len);
        uint8_t fork = 0;
        switch (kind) {
        case NQ_ALLC: need |= FC & (uint8_t) ~wr; wr = FALL; break;
        case NQ_ALL: wr = FALL; break;
        case NQ_NOC: wr |= FALL & ~FC; break;
        case NQ_HNCC: need |= FC & (uint8_t) ~wr; wr |= FH | FN | FC; break;
        case NQ_HNC: wr |= FH | FN | FC; break;
        case NQ_DAA: need |= (FC | FN | FH) & (uint8_t) ~wr; wr = FALL; break;
        case NQ_CPL: wr |= FH | FN; break;
        case NQ_PUSH: sp = 1; break;
        case NQ_POPAF: wr = FALL; sp = 2; break;
        case NQ_POP: sp = 2; break;
        case NQ_SPX: sp = 3; break;
        case NQ_READ: need |= FALL & (uint8_t) ~wr; continue;
        case NQ_JRC:
            if (op != 0x10) need |= cc_flag[(op >> 4) & 1] & (uint8_t) ~wr;   // (DJNZ: none)
            fork = 1;
            // fall through
        case NQ_JR:
            t = (uint16_t) (nx + (int8_t) rd((uint16_t) (pc + 1)));
            break;
        case NQ_JPC: case NQ_CALLC:
            need |= cc_flag[(op >> 4) & 3] & (uint8_t) ~wr;
            fork = 1;
            // fall through
        case NQ_JP: case NQ_CALL:
            t = (uint16_t) (rd((uint16_t) (pc + 1)) | (rd((uint16_t) (pc + 2)) << 8));
            break;
        case NQ_RETC:
            need |= cc_flag[(op >> 4) & 3] & (uint8_t) ~wr;
            fork = 1;
            // fall through
        case NQ_RET:
            if (sd != 0) { need |= FALL & (uint8_t) ~wr; continue; }
            t = ret;
            break;
        }
        if (kind >= NQ_JR) {
            if (fork) {
                // the other way (the next instruction) for later
                if (ways == NEED_WAYS) { need |= FALL & (uint8_t) ~wr; continue; }
                w_pc[ways] = nx; w_wr[ways] = wr; w_sd[ways] = sd; w_ret[ways] = ret;
                ways++;
            }
            if (kind == NQ_CALL || kind == NQ_CALLC) {
                // into the routine: its RET comes back here, if this is
                // the first CALL on the way (else: lost)
                if (sd < 0 && !ret) { sd = 0; ret = nx; }
                else sd = -1;
            } else if (kind >= NQ_RET) {
                sd = -1;   // (returned: no routine any more; ret stays, no second one)
            }
            pc = t;
            ask = 1;
            continue;
        }
        if (sp && sd >= 0) {
            // the stack since the CALL: PUSH and POP counted, anything
            // else: lost
            if (sp == 1) {
                if (++sd > 100) sd = -1;
            } else if (sp == 2) {
                sd--;   // (a POP with nothing pushed takes the return address: -1)
            } else {
                sd = -1;
            }
        }
        ask = len > room;
#ifdef GGSWAN_COLECO
        if ((nx & 0xFFC0u) == 0x1FC0u || CV_WRITER(nx)) ask = 1;   // (1FC0h-1FFFh, WRITER's loop: where CV_HLE's are)
#endif
        pc = nx;
    }
    decode_look = 0;
    return need;
}

// xn_need's entry for an address the block's end can go on at. (nc: what
// flags_need said in this drc_translate - a block with the stack's check
// is made twice.)
static uint8_t nc_n;
static uint16_t nc_pc[2];
static uint8_t nc_need[2];
static uint8_t need_add(uint16_t t, uint16_t from) {
    uint8_t k, v;
    for (k = 0; k < xn_n; k++)
        if (xn_pc[k] == t)
            return xn_need[k];
    for (k = 0; k < nc_n && nc_pc[k] != t; k++) {}
    if (k < nc_n) {
        v = nc_need[k];
    } else {
        v = flags_need(t, from);
        if (nc_n < 2) { nc_pc[nc_n] = t; nc_need[nc_n] = v; nc_n++; }
    }
    xn_pc[xn_n] = t;
    xn_need[xn_n] = v;
    xn_n++;
    return v;
}

static int translate_1(const drc_env_t *e, uint16_t pc, uint8_t *out,
                       uint16_t out_off, uint16_t out_max, drc_result_t *res) {
    env_cache(e);
    rd_len = 0;   // (the mapping may have changed since the last block)
    xn_n = 0;     // (no exit's flags known: all of them)
    // code in work RAM (C000-DFFF): short blocks that check their own bytes
    // when entered (see ram_check)
    // (sfswan: all of it is RAM, and none of it is "a block in RAM": no
    // check of its bytes at the start, the writes are looked at instead)
#ifdef GGSWAN_COLECO
    // ColecoVision: BIOS (0000h-1FFFh) and ROM (8000h-FFFFh) only
    if (!ROM_CODE_ADDR(pc)) return 0;
    if (CV_HLE(pc) && emit_cv_hle(pc, out, out_off, out_max, res))
        return 1;
    uint8_t ram = 0;
#elif defined(GGSWAN_MSX)
    // MSX1: ROM/BIOS in 0000h-BFFFh, plus self-checking work RAM in E000h-FFBFh
    uint8_t ram = pc >= 0xE000;
    if (ram && (!env->ram_blocks || pc >= 0xFFC0)) return 0;
    if (!ram && pc >= 0xC000) return 0;
    if (MSX_FILL_BOUNDARY(pc) && rd(pc) == 0xD3 && rd(pc + 1) == 0x98
        && rd(pc + 2) == 0x05 && rd(pc + 3) == 0x20 && rd(pc + 4) == 0xFB)
        return 0; // handled at runtime or by the ordinary interpreter
    if (MSX_COPY_BOUNDARY(pc) && rd(pc) == 0xED
        && rd(pc + 1) == (pc == 0x0286u ? 0xA2 : 0xA3)
        && rd(pc + 2) == 0xC2 && rd(pc + 3) == (uint8_t)pc && rd(pc + 4) == (uint8_t)(pc >> 8))
        return 0; // runtime bounded copy, or normal interpreter
    if (env->msx_hle && msx_hle_entry(pc) && emit_msx_hle(pc, out, out_off, out_max, res))
        return 1;
#else
    uint8_t ram = pc >= 0xC000 && !FLAT;
#endif
    uint8_t long_run = 0;   // a block in RAM of OUTIs only, longer than RAM_BLOCK_MAX
#ifndef GGSWAN_MSX
    if (ram && (!env->ram_blocks || pc >= 0xDFC0)) return 0;
#endif
    // decode
    int n = 0;
    uint16_t p = pc;
    // every instruction fits in 96 bytes of x86 code: stop early enough
    int max_n;
    if (out_max >= 128 + MAX_INSTR * 96) {
        max_n = MAX_INSTR;
    } else if (out_max <= 128) {
        max_n = 0;
    } else {
        uint16_t q = (uint16_t) (out_max - 128) >> 5;
        max_n = (int) ((uint16_t) (q * 171u) >> 9);
    }
    uint8_t inlined = 0;
    int c_known = -1;   // C as set by LD C,n earlier in the block (-1: not known)
    ins_t *K = ins;
#ifdef GGSWAN_MSX
    any_stop = 0;
#endif
    while (n < max_n) {
        // stay inside the block's 16 KiB slot (or slot 0, through a jump)
#ifdef GGSWAN_COLECO
        if (n && (!ROM_CODE_ADDR(p) || (((p ^ pc) & 0xC000) && !(p < 0x2000 && ins[n - 1].trace)))) break;
        if (n && CV_HLE(p)) break;   // (its own block)
#elif defined(GGSWAN_MSX)
        if (n && (((p ^ pc) & 0xE000) || MSX_HLE(p) || MSX_SLICE_BOUNDARY(p))) break;
#else
        if (n && ((p ^ pc) & 0xC000) && !(p < 0x4000 && !ram)) break;
#endif
        if (ram && p - pc > RAM_BLOCK_MAX - 4) break;
        // a long block stops where one already translated starts, and links
        // to it: Shinobi uploads tiles with an unrolled OUTI / OUTI / DEC L
        // x4 routine (0720-0950h) entered at 221 different points, each a
        // new block of 48 instructions: 60% of all it translated
        if (n >= 8 && !ram && env->known_start && env->known_start(p)) break;
        decode(p, K);
#ifdef GGSWAN_SG_STAT_LAZY
        sg_stat_decoded(K);
#endif
#ifdef GGSWAN_MSX
        /* The block key only covers its initial 8K page. This also covers
         * coalesced runs of instructions and 16-bit address wraparound. */
        if ((uint16_t) (p & 0x1FFFu) + K->len > 0x2000u) {
#ifdef MSX_ED_PAGE_CLIP
            uint8_t k = msx_clip_ed_run(p, K->pre, K->op, K->len, K->count);
            if (!k) break;
            K->count = k;
            K->len = (uint8_t)(2u * k);
#else
            break;
#endif
        }
#endif
        K->dyn = 0;
        K->trace = 0;
        K->tmpl = 0;
#ifdef GGSWAN_SF7000
        if (env->smc && env->smc(p, K->len)) {
            if (K->pre == 0 && K->op == 0x18 && !env->smc(p, 1) && !env->no_fast) {
                // JR e, its e written and not its opcode (patch 565: a
                // jump into a row of shifts or copies, the distance set
                // before each use - Sabre Wulf's and Atic Atac's sprites;
                // between blocks it was the dispatcher's and the
                // interpreter's every time): translated, e read from the
                // memory as it runs and the place looked up (exit_reg's
                // four ways). Its e is not marked as code (translate's
                // end), so writing it again is a helper's call, no more
                K->tmpl = 1;
            } else {
                // sfswan: a byte of it gets written by the program: the
                // interpreter's, in the block if it is a plain one (each LDI
                // or OUTI of a run one step), else between blocks
                if (K->term != T_NONE)
                    break;
                K->step = 1;
                K->dyn = 2;
                // (patch 569) LD BC/DE/HL,nn and LD r,n with the operand
                // written and not the opcode - a variable kept in the
                // instruction that loads it, Jet Pac's end of its list
                // of objects at 69B4h, nine times a frame. Still a step
                // for whoever looks at the block (nothing is taken for
                // known: its value is not), but emit() loads the
                // register from the instruction's bytes, no helper
                if (K->pre == 0 && !env->smc(p, 1) && !env->no_fast
                        && (((K->op & 0xCF) == 0x01 && K->op != 0x31)
                            || ((K->op & 0xC7) == 0x06 && K->op != 0x36)))
                    K->tmpl = 2;
                // (patch 571) ...or the opcode itself, of a one-byte
                // instruction that is now a NOP, an XOR (HL) or an OR
                // (HL): Atic Atac draws the pictures of a room through
                // loops whose third instruction is one of the three,
                // stored there before the loop by how the picture is
                // to be drawn (99D7h and seven more). emit() tests
                // which it is now and does it in place; anything else
                // found there is the step, as before
                else if (K->pre == 0 && K->len == 1 && !env->no_fast
                         && (K->op == 0x00 || K->op == 0xAE || K->op == 0xB6))
                    K->tmpl = 3;
            }
        }
#endif
        if (ram) {
            if (n == 0 && K->pre == 0xED && K->op == 0xA3 && K->count > RAM_BLOCK_MAX / 2
                && !env->no_fast) {
                // a block in RAM made only of a run of OUTIs (Aladdin's
                // unrolled VRAM upload at C6FF-C7F8, entered at any of them):
                // the whole run, its bytes checked by one REPE SCASW
                // (ram_check) instead of one compare per OUTI; the block ends
                // after it. The same as the blocks of 12 OUTIs it replaces
                // (translate): whole pieces of 12 unless the run ends here (64:
                // more may follow), none starting from DFC0 (interpreted)
                uint8_t k = K->count;
                if (k == 64) k = 60;
#ifdef GGSWAN_MSX
                uint16_t pieces = (uint16_t) ((0xFFC0u - pc + 23u) / 24u);
#else
                uint16_t pieces = (uint16_t) ((0xDFC0 - pc + 23) / 24);
#endif
                if (pieces < 6 && k > 12 * pieces) k = (uint8_t) (12 * pieces);
                K->count = k;
                K->len = k * 2;
                long_run = k > RAM_BLOCK_MAX / 2;
                n = 1;
                p += K->len;
                break;
            }
            if (p + K->len - pc > RAM_BLOCK_MAX) {
                // a run of LDI/OUTI... (up to 128 bytes) longer than a block
                // in RAM may be (ram_check checks at most RAM_BLOCK_MAX
                // bytes): only the part that fits, the rest in the next block
                uint8_t room = (uint8_t) (RAM_BLOCK_MAX - (p - pc));
                if (K->count > 1 && room >= 2) {
                    K->count = room / 2;
                    K->len = K->count * 2;
                } else {
                    break;
                }
            }
        }
        // IN r,(C) with C known (LD C,n, then only instructions that
        // leave C alone): the VDP data port natively, as IN A,(n)
        // (Aladdin reads VRAM with LD C,BEh / IN C,(C): a step each,
        // ~3 a frame). d = 1 marks it (emit).
        if (c_known >= 0) {
            if (K->pre == 0xED && (K->op & 0xC7) == 0x40 && K->op != 0x70
                && (c_known & 0xC1) == 0x80 && env->vdp_addr && env->ctl_off && !env->no_fast) {
                K->step = 0; K->count = 0; K->nn = (uint16_t) c_known; K->d = 1;
                K->fwrite = FALL & ~FC; K->fread = FC;
            }
#ifdef GGSWAN_COLECO
            // (the controllers, E0h-FFh: from drc_st.cv_in as IN A,(n);
            // Q*bert reads them with IN A,(C), some 70 a frame)
            if (K->pre == 0xED && (K->op & 0xC7) == 0x40 && K->op != 0x70
                && c_known >= 0xE0 && !env->no_fast) {
                K->step = 0; K->count = 0; K->nn = (uint16_t) c_known; K->d = 3;
                K->fwrite = FALL & ~FC; K->fread = FC;
            }
#endif
#if defined(GGSWAN_MSX) && defined(MSX_DRC_IO_FAST)
            if (!env->no_fast && !K->step && !K->dyn && !K->trace &&
                K->term == T_END_AFTER && msx_known_out(c_known, K->pre, K->op)) {
                K->nn = (uint16_t)c_known; K->d = 2;
                K->term = T_NONE; // A0/A1/AA cannot change primary slots or ROM banks
            } else if (!K->step && !K->dyn && !K->trace && K->term == T_NONE &&
                       (msx_preserves_c_imm(K->pre, K->op)
#ifdef MSX_C_REG_PROPAGATE
                        || msx_preserves_c_reg(K->pre, K->op)
#endif
                       )) {
                // keep the constant C across proven register-only operations
            } else
#endif
            if (K->pre != 0)
                c_known = -1;
            else if (K->op == 0x0E) c_known = K->nn;
            else if (K->op == 0x01) c_known = K->nn & 0xFF;
            else if (K->op != 0x00 && K->op != 0xF3 && K->op != 0xD5 && K->op != 0xE5
                     && K->op != 0xF5 && K->op != 0xC5 && K->op != 0xD1 && K->op != 0xE1
                     && K->op != 0xF1)
                c_known = -1;
        } else if (K->pre == 0 && (K->op == 0x0E || K->op == 0x01)) {
            c_known = K->nn & 0xFF;
        }
#ifdef GGSWAN_MSX
        if (K->term == T_STOP && ANY_SP) { any_stop = 1; any_stop_pc = p; }
#endif
        if (K->term == T_STOP) break;
        p += K->len;
        n++;
        if (K->term == T_NONE) {
            if (ZX_TRAP(p)) break;   // (zxswan: the tape loader, the runtime's)
            K++;
            continue;
        }
        if (K->term == T_END_AFTER) break;
        // K->term == T_END
        if (!ram && K->pre == 0) {
            if (!env->no_trace && (K->op == 0xC3 || K->op == 0x18) && !K->tmpl && n < max_n - 1) {
                // JP nn / JR e: go on at the target, unless it leaves slot 0 and
                // the block's slot, or is already in the block (a loop)
                uint16_t t = K->op == 0xC3 ? K->nn : (uint16_t) (K->pc + 2 + (int8_t) K->nn);
#ifdef GGSWAN_COLECO
                int seen = !ROM_CODE_ADDR(t) || (((t ^ pc) & 0xC000) && t >= 0x2000) || CV_HLE(t);
#elif defined(GGSWAN_MSX)
                int seen = t >= 0xC000 || ((t ^ pc) & 0xE000) || MSX_HLE(t) || MSX_SLICE_BOUNDARY(t);
#else
                int seen = t >= 0xC000 || ((t ^ pc) & 0xC000 && t >= 0x4000) || ZX_TRAP(t);
#endif
                if (!seen) {
                    for (const ins_t *S = ins; S <= K; S++)
                        if (S->pc == t) { seen = 1; break; }
                }
                if (!seen) {
                    K->term = T_NONE;
                    K->trace = 1;
                    p = t;
                    K++;
                    continue;
                }
            }
#ifdef GGSWAN_COLECO
            if (!env->no_inline && K->op == 0xCD && !inlined && n + CALL_INLINE_MAX + 2 < max_n
                && ROM_CODE_ADDR(K->nn) && !(((K->nn ^ pc) & 0xC000) && K->nn >= 0x2000) && !CV_HLE(K->nn)) {
#elif defined(GGSWAN_MSX)
            if (!env->no_inline && K->op == 0xCD && !inlined && n + CALL_INLINE_MAX + 2 < max_n
                && !((K->nn ^ pc) & 0xE000) && K->nn < 0xC000 && !MSX_HLE(K->nn) && !MSX_SLICE_BOUNDARY(K->nn)) {
#else
            if (!env->no_inline && K->op == 0xCD && !inlined && n + CALL_INLINE_MAX + 2 < max_n
                && !(((K->nn ^ pc) & 0xC000) && K->nn >= 0x4000) && K->nn < 0xC000 && !ZX_TRAP(K->nn)) {
#endif
                // CALL nn to a short routine (no jumps out of it, ends with RET):
                // its instructions follow inline (once per block)
                uint16_t q = K->nn;
                ins_t *C = K + 1;
                int k, ok = 0;
                for (k = 0; k <= CALL_INLINE_MAX; k++, C++) {
#ifdef GGSWAN_COLECO
                    if (!ROM_CODE_ADDR(q) || (((q ^ pc) & 0xC000) && q >= 0x2000) || CV_HLE(q)) break;
#elif defined(GGSWAN_MSX)
                    if (((q ^ pc) & 0xE000) || MSX_HLE(q) || MSX_SLICE_BOUNDARY(q)) break;
#else
                    if (((q ^ pc) & 0xC000) && q >= 0x4000) break;
#endif
                    decode(q, C);
#ifdef GGSWAN_SG_STAT_LAZY
                    if (sg_stat_is_read(C)) break;   // (a routine that reads the status: its own block, looked at there)
#endif
#ifdef GGSWAN_MSX
                    if ((uint16_t) (q & 0x1FFFu) + C->len > 0x2000u) break;
#endif
                    C->dyn = 0;
                    C->trace = 0;
                    if (C->pre == 0 && C->op == 0xC9) { ok = 1; break; }
                    if (C->term != T_NONE || C->step) break;
                    q += C->len;
                }
                if (ok) {
                    inlined = 1;
                    K->term = T_NONE;
                    K->trace = 2;
                    C->term = T_NONE;
                    C->trace = 3;
                    C->nn = K->pc + 3;
                    C->fread = FALL;   // (the flags are needed if it does not return here)
                    n += k + 1;
                    p = K->pc + 3;
                    K = C + 1;
                    continue;
                }
            }
        }
        break;
    }
    if (n == 0) return 0;
    uint16_t end = p;
    if (ram && !ram_smc(n, pc, end)) return 0;

    // liveness of the flags. At the end of the block: what the code it
    // goes on at reads (xn_need), where that can be told - the last
    // instruction a JR, JP, DJNZ or CALL, or the block cut short; all of
    // them otherwise (a RET, a JP (HL): to anywhere), as before patch 524.
    // A RET cc: all too, but its exit to the next instruction builds
    // only what is read there.
    // (Not looked at for a block that writes no flag: they stay in AH
    // from its start to its exits, and nothing is built whatever is read.)
    uint8_t live = FALL, writes = 0;
    for (int i = 0; i < n; i++)
        writes |= ins[i].fwrite;
    if (writes && env->flag_need && !env->no_fast && !ram && !FLAT) {
        const ins_t *L = &ins[n - 1];
        uint8_t op = L->op;
        if (L->term == T_NONE) {
            // (the address as at "fell off the end", below)
            uint16_t t = L->pc + L->len;
            if (L->trace == 1) t = op == 0xC3 ? L->nn : (uint16_t) (L->pc + 2 + (int8_t) L->nn);
            if (L->trace == 3) t = L->nn;
            live = need_add(t, pc);
        } else if (L->term == T_END && !L->pre) {
            uint16_t next = L->pc + L->len;
            if (op == 0x18) {                                           // JR e
                live = need_add((uint16_t) (next + (int8_t) L->nn), pc);
            } else if (op == 0x10 || (op & 0xE7) == 0x20) {             // DJNZ, JR cc
                live = need_add((uint16_t) (next + (int8_t) L->nn), pc);
                live |= need_add(next, pc);
            } else if (op == 0xC3 || op == 0xCD) {                      // JP nn, CALL nn
                live = need_add(L->nn, pc);
            } else if ((op & 0xC7) == 0xC2 || (op & 0xC7) == 0xC4) {    // JP cc, CALL cc
                live = need_add(L->nn, pc);
                live |= need_add(next, pc);
            } else if ((op & 0xC7) == 0xC0) {                           // RET cc
                need_add(next, pc);
            }
        }
    }
    uint8_t end_live = live;
    for (int i = n - 1; i >= 0; i--) {
        live_out[i] = live;
        if (ins[i].term == T_END) live = end_live;
        live = (live & ~ins[i].fwrite) | ins[i].fread;
        if (ins[i].step) live = FALL;
    }

    uint8_t sonic_sat = 0, ss_cmp = 0, ss_step = 0;
    int8_t ss_iyd = 0;
    uint16_t ss_ptr = 0;
    // (cvswan, patch 597: not the two loops of Sonic the Hedgehog's own
    // cartridge, here and below: its code at its addresses, the Game
    // Gear's RAM and video chip - never a ColecoVision's, where only the
    // BIOS is under 4000h - and the plugin's 256 KiB had no room left
    // for the native WRITER: 10.8 KiB given back)
#ifndef GGSWAN_COLECO
    if (!ram && pc <= 0x3FD0 && n == 4 && !ins[0].pre && ins[0].op == 0xD9
        && !ins[1].pre && ins[1].op == 0x7C && !ins[2].pre && ins[2].op == 0xA7 && !ins[3].pre && ins[3].op == 0x20)
        sonic_sat = sonic_sat_match(pc, &ss_ptr, &ss_iyd, &ss_cmp, &ss_step);
#endif
    uint8_t rlc_mul = 0, rm_base = 0, rm_delta = 0;
    if (!ram && n == 2 && ins[0].pre == 0xCB && ins[0].op == 0x11
        && !ins[1].pre && (ins[1].op == 0xD2 || ins[1].op == 0x30))
        rlc_mul = rlc_mul_match(pc, &rm_base, &rm_delta);
    uint8_t otir_trow = 0, otir_fill = 0, otir_step = 0;
    uint16_t check_end = end;
    if ((n == 2 || n == 3) && ins[n - 1].pre == 0xED && ins[n - 1].op == 0xB3 && ins[n - 1].len == 2)
        otir_trow = otir_trow_match(n, pc, end, ram, &otir_fill, &otir_step, &check_end);
    uint8_t sonic_tile = 0, st_lsb = 0;
    uint16_t st_tot = 0, st_bmp = 0, st_dic = 0;
#ifndef GGSWAN_COLECO
    if (!ram && pc <= 0x3F80 && n >= 10 && !ins[0].pre && ins[0].op == 0x2A
        && !ins[1].pre && ins[1].op == 0xAF && ins[2].pre == 0xED && ins[2].op == 0x42)
        sonic_tile = sonic_tile_match(pc, &st_tot, &st_bmp, &st_dic, &st_lsb);
#endif

    // generate
    idle_block = is_idle(n, pc, ram);
    rr_poll = !ram && rr_poll_match(n, pc);
    cold_off = env->no_fast;
    cold_isl = 0;
retry_gen:
    o = o_start = out; o_base = out_off; o_limit = out + out_max;
    block_start_off = out_off; block_pc = pc;
    fkind = K_AH; cf_valid = 0; hl_es = 0; cyc = 0;
    force_nolink = 0;
#ifdef GGSWAN_MSX
    any_exit = ANY_SP;   // (every exit of a block for SP anywhere, but those that say otherwise)
#endif
    cold_n = 0; cold_fail = 0; cold_emitting = 0;
    if (sp_fast) sp_guard_emit();
    if (ram) ram_check(pc, check_end);
#ifdef GGSWAN_COLECO
    if (!ram && !long_run) emit_cv_vblank_prefix(pc, n, out_max);
#endif
    if (long_run) {
        // the blocks of 12 OUTIs this one replaces would each have ended the
        // run when the cycles ran out: so only when the cycles of all the
        // pieces but the last leave some; else the first 12, then the
        // block after them (the same again)
        uint8_t k = ins[0].count, r = (uint8_t) (k - 12 * ((k - 1) / 12));
        B(0x81); B(0x3E); W(SA(cycles)); W(16 * (k - r));   // cmp word [cycles], cycles
        uint8_t *whole = jcc8(0x7F);                         // jg whole
        ins[0].count = 12; ins[0].len = 24;
        if (!emit(0))
            return 0;
        exit_const(pc + 24, 0);
        land8(whole);
        fkind = K_AH; cf_valid = 0; hl_es = 0; cyc = 0;
        ins[0].count = k; ins[0].len = k * 2;
    }
    int i;
    // IN A,(7Eh) / (CP n | AND A | OR A) / (JR|JP) cc back here: waiting for
    // a line (Sonic Spinball, Micro Machines C049): skip the turns whose V
    // counter keeps the loop going, then run the final turn as usual
    if (n == 3 && env->vcnt_off && !env->no_fast && ins[0].pre == 0 && ins[0].op == 0xDB
        && (ins[0].nn & 0xC1) == 0x40
        && ins[1].pre == 0 && (ins[1].op == 0xFE || ins[1].op == 0xA7 || ins[1].op == 0xB7)
        && ins[2].pre == 0 && ((ins[2].op & 0xE7) == 0x20 || (ins[2].op & 0xE7) == 0xC2)) {
        uint8_t is_jr = (ins[2].op & 0xE7) == 0x20;
        uint16_t tgt = is_jr ? (uint16_t) (ins[2].pc + 2 + (int8_t) ins[2].nn) : ins[2].nn;
        if (tgt == ins[0].pc) {
            uint8_t is_cp = ins[1].op == 0xFE;
            uint8_t step = (uint8_t) (11 + (is_cp ? 7 : 4) + (is_jr ? 12 : 10));
            uint16_t varg = (uint16_t) (is_cp ? (ins[1].nn & 0xFF) : 0)
                          | (uint16_t) (((ins[2].op >> 3) & 3) << 8);
            if (env->vwait_off) {
                B(0xBE); W((uint16_t) (varg | ((uint16_t) step << 10)));   // mov si, n | (cc << 8) | (step << 10)
                call_near(env->vwait_off);
            } else if (step == 30) {
                B(0xC7); B(0x06); W(SA(arg)); W(varg);
                helper(DRC_H_VWAIT);
            }
        }
    }
    // DEC r / JR NZ (or JP NZ) back here: exact delay loop (Castle of
    // Illusion 06E8: DEC A / JR NZ, 255 turns/frame). Skip k = min((uint8_t)(r - 1),
    // floor((cycles - 1) / T)) full taken turns so the final turn runs normally
    // with exact register value, flags, and interrupt timing.
    if (n == 2 && !env->no_fast && !ins[0].step && !ins[1].step
        && ins[0].pre == 0 && (ins[0].op & 0xC7) == 0x05 && ins[0].op != 0x35
        && ins[1].pre == 0 && (ins[1].op == 0x20 || ins[1].op == 0xC2)) {
        uint8_t is_jr = ins[1].op == 0x20;
        uint16_t tgt = is_jr ? (uint16_t) (ins[1].pc + 2 + (int8_t) ins[1].nn) : ins[1].nn;
        if (tgt == ins[0].pc) {
            uint8_t xr = r8x[(ins[0].op >> 3) & 7];
            uint8_t r16 = xr & 3;
            uint8_t hi = xr >= 4;
            if (is_jr) {
                // T = 16 cycles/turn (power of two: shift only, no DIV)
                B(0x8B); B(0x3E); W(SA(cycles));             // mov di, [cycles]
                B(0x83); B(0xFF); B(16);                     // cmp di, 16
                uint8_t *done = jcc8(0x7E);                  // jle done (k_max = 0)
                B(0x4F);                                     // dec di (cycles - 1 >= 16)
                B(0xC1); B(0xEF); B(4);                      // shr di, 4 (k_max)
                B(0x89); B(0xC6 | (r16 << 3));               // mov si, r16
                if (hi) { B(0xC1); B(0xEE); B(8); }          // shr si, 8
                B(0x4E);                                     // dec si
                B(0x81); B(0xE6); W(0x00FF);                 // and si, FFh (M = (uint8_t)(r - 1))
                B(0x39); B(0xFE);                            // cmp si, di
                B(0x76); B(0x02); B(0x89); B(0xFE);          // jbe +2; mov si, di (k = min(M, k_max))
                B(0x89); B(0x36); W(SA(arg));                // mov [arg], si
                B(0x2A); B(0x06 | (xr << 3)); W(SA(arg));    // sub xr, [arg]
                B(0xC1); B(0xE6); B(4);                      // shl si, 4 (k * 16)
                B(0x29); B(0x36); W(SA(cycles));             // sub [cycles], si
                land8(done);
            } else {
                // T = 14 cycles/turn: fast path without DIV when M * 14 < cycles
                B(0x8B); B(0x3E); W(SA(cycles));             // mov di, [cycles]
                B(0x83); B(0xFF); B(14);                     // cmp di, 14
                uint8_t *done = jcc8(0x7E);                  // jle done (k_max = 0)
                B(0x89); B(0xC6 | (r16 << 3));               // mov si, r16
                if (hi) { B(0xC1); B(0xEE); B(8); }          // shr si, 8
                B(0x4E);                                     // dec si
                B(0x81); B(0xE6); W(0x00FF);                 // and si, FFh (M)
                B(0x6B); B(0xFE); B(14);                     // imul di, si, 14 (M * 14 <= 3570)
                B(0x39); B(0x3E); W(SA(cycles));             // cmp [cycles], di
                uint8_t *apply = jcc8(0x7F);                 // jg apply (M * 14 < cycles: k = M)
                B(0x50); B(0x52);                            // push ax; push dx
                B(0xA1); W(SA(cycles));                      // mov ax, [cycles]
                B(0x48);                                     // dec ax (cycles - 1 >= 14)
                B(0x31); B(0xD2);                            // xor dx, dx
                B(0xBE); W(14);                              // mov si, 14
                B(0xF7); B(0xF6);                            // div si (AX = k_max)
                B(0x89); B(0xC6);                            // mov si, ax (k = k_max)
                B(0x6B); B(0xFE); B(14);                     // imul di, si, 14 (k * 14)
                B(0x5A); B(0x58);                            // pop dx; pop ax
                land8(apply);
                B(0x89); B(0x36); W(SA(arg));                // mov [arg], si
                B(0x2A); B(0x06 | (xr << 3)); W(SA(arg));    // sub xr, [arg]
                B(0x29); B(0x3E); W(SA(cycles));             // sub [cycles], di
                land8(done);
            }
        }
    }
#ifdef GGSWAN_COLECO
    // LD D,0 / LD E,B / DEC DE / LD A,D / OR E / JR NZ,-5 here, and after
    // it DEC HL / LD A,H / OR L / JR NZ back to the LD D,0: a delay in a
    // delay (patch 526: Congo Bongo's 8630, HL turns of B turns; while the
    // game is played it is entered with B at 4 or so a hundred times a
    // frame, a sixth of the frame). A turn of the outer loop is 26 B + 32
    // cycles and leaves nothing that the next does not set again: k =
    // min((uint16_t) (HL - 1), (cycles - 1) / (26 B + 32)) of them are taken
    // off HL and the cycles at once; the last, or the one the cycles end
    // in, runs as it is. Not with B = 0 (65536 turns of the inner loop).
    if (n == 6 && !env->no_fast && !ram && !FLAT && o_limit - o >= 64
        && !ins[0].pre && ins[0].op == 0x16 && (ins[0].nn & 0xFF) == 0
        && !ins[1].pre && ins[1].op == 0x58 && !ins[2].pre && ins[2].op == 0x1B
        && !ins[3].pre && ins[3].op == 0x7A && !ins[4].pre && ins[4].op == 0xB3
        && !ins[5].pre && ins[5].op == 0x20 && (uint16_t) (ins[5].pc + 2 + (int8_t) ins[5].nn) == ins[2].pc
        && !ins[0].step && !ins[1].step && !ins[2].step && !ins[3].step && !ins[4].step && !ins[5].step
        && (uint16_t) (~pc & 0x1FFFu) >= 13
        && rd((uint16_t) (pc + 8)) == 0x2B && rd((uint16_t) (pc + 9)) == 0x7C
        && rd((uint16_t) (pc + 10)) == 0xB5 && rd((uint16_t) (pc + 11)) == 0x20
        && rd((uint16_t) (pc + 12)) == 0xF3) {
        B(0x84); B(0xED);                                // test ch, ch (B)
        uint8_t *d0 = jcc8(0x74);                        // jz done
        B(0x89); B(0xDE);                                // mov si, bx
        B(0x4E);                                         // dec si (the turns before the last; HL = 0 is 65536)
        uint8_t *d1 = jcc8(0x74);                        // jz done
        B(0x8B); B(0x3E); W(SA(cycles));                 // mov di, [cycles]
        B(0x50); B(0x52);                                // push ax; push dx
        B(0xB0); B(26);                                  // mov al, 26
        B(0xF6); B(0xE5);                                // mul ch (ax = 26 B)
        B(0x83); B(0xC0); B(32);                         // add ax, 32 (T: 58..6662)
        B(0x39); B(0xC7);                                // cmp di, ax
        uint8_t *d2 = jcc8(0x7E);                        // jle none (no whole turn in the cycles left)
        B(0x50);                                         // push ax (T)
        B(0x97);                                         // xchg ax, di (ax = cycles, di = T)
        B(0x48);                                         // dec ax
        B(0x31); B(0xD2);                                // xor dx, dx
        B(0xF7); B(0xF7);                                // div di (ax = (cycles - 1) / T >= 1)
        B(0x39); B(0xF0);                                // cmp ax, si
        B(0x76); B(0x02); B(0x89); B(0xF0);              // jbe +2; mov ax, si (k = the smaller)
        B(0x29); B(0xC3);                                // sub bx, ax (HL -= k)
        B(0x5A);                                         // pop dx (T)
        B(0xF7); B(0xE2);                                // mul dx (ax = k T < cycles)
        B(0x29); B(0x06); W(SA(cycles));                 // sub [cycles], ax
        land8(d2);
        B(0x5A); B(0x58);                                // pop dx; pop ax
        land8(d0); land8(d1);
        hl_es = 0;
    }
#endif
    // (XOR A | LD A,n | LD A,r) / OUT (BEh),A / DEC rr / LD A,hi / OR lo /
    // (JR|JP) NZ back here: constant VRAM fill (Micro Machines B340, B351)
    if (n == 6)
        emit_vfill();
    // LD A,(HL) / OUT (BEh),A / ... / DJNZ back here: Sonic's VRAM upload
    // loops (05E5, 0382/0383, 0355/0356)
    if ((n == 4 || n == 5 || n == 7 || n == 8) && !ins[0].pre && ins[0].op == 0x7E
        && !ins[1].pre && ins[1].op == 0xD3 && !ins[n - 1].pre && ins[n - 1].op == 0x10)
        emit_vdjnz(n);
    if (sonic_sat)
        emit_sonic_sat(ss_ptr, ss_iyd, ss_cmp, ss_step);
    if (rlc_mul)
        emit_rlc_mul(rm_base, rm_delta);
    if (otir_trow)
        emit_otir_trow(otir_fill, otir_step);
#ifdef GGSWAN_SG1000
    if (n >= 2 && n <= 6 && ins[0].pre == 0xED && ins[0].op == 0xA3
        && !ins[n - 1].pre && (ins[n - 1].op == 0x20 || ins[n - 1].op == 0xC2))
        emit_sg_outi_loop(n);
    else if (n >= 2 && n <= 8 && !ins[n - 1].pre
             && (ins[n - 1].op == 0x10 || ins[n - 1].op == 0x20 || ins[n - 1].op == 0xC2))
        emit_sg_vram_loop(n);
#endif
#ifdef GGSWAN_COLECO
    if (n == 2 && ins[0].pre == 0xCB && (ins[0].op & 0xC7) == 0x46
        && !ins[1].pre && (ins[1].op == 0x20 || ins[1].op == 0x28
                           || ins[1].op == 0xC2 || ins[1].op == 0xCA))
        emit_cv_bit_search(pc, end);
    // LD A,(HL) / INC HL / LD B,A / INC B / JR Z: Cabbage Patch Kids' text
    if (n == 5 && !ins[0].pre && ins[0].op == 0x7E && !ins[1].pre && ins[1].op == 0x23
        && !ins[2].pre && ins[2].op == 0x47 && !ins[3].pre && ins[3].op == 0x04
        && !ins[4].pre && ins[4].op == 0x28)
        emit_cv_text_run(pc);
#endif
    if (sonic_tile)
        emit_sonic_tile(st_tot, st_bmp, st_dic, st_lsb);
    {
        const ins_t *I = ins;
        for (i = 0; i < n; i++, I++) {
            if (sp_fast && sp_changes(I)) sp_known = 0;
            // (LOW_SP: ES = 1000h kept only through a run of PUSH and POP;
            // anything else may load ES on paths of its own)
            if (hl_es == 3 && !(I->pre == 0 || I->pre == 0xDD || I->pre == 0xFD)) hl_es = 0;
            if (hl_es == 3 && (I->trace || I->step || I->dyn || (I->op & 0xCB) != 0xC1)) hl_es = 0;
            // (before an instruction that may leave the block, whose exit
            // can be longer than the jumps reach, an island in any case)
            if (cold_isl && cold_n && !cold_fail
                && ((uint16_t) (o - cold[0].jpos) > COLD_ISL_AT || I->trace || I->term || i == n - 1))
                cold_island();
            if (I->pre == 0xED && I->op == 0xA3) {
                uint16_t row = row_at(i, n);
                if (row) {
                    if (!emit_row(i, row))
                        return 0;
                    i++;
                    I++;
                    continue;
                }
                int g = pairs_at(i, n);
                if (g) {
                    if (!emit_pairs(i, g))
                        return 0;
                    i += 5 * g - 1;
                    I += 5 * g - 1;
                    continue;
                }
            } else if (I->pre == 0 && (I->op == 0x7E || I->op == 0x0A || I->op == 0x1A)
                       && i + 9 <= n && I[1].pre == 0 && I[1].op == 0xD3) {
                uint8_t vk, vsrc, vpr, vpd, vnp;
                int vspan = vcopy_at(i, n, &vk, &vsrc, &vpr, &vpd, &vnp);
                if (vspan) {
                    if (!emit_vcopy(i, vspan, vk, vsrc, vpr, vpd, vnp))
                        return 0;
                    i += vspan - 1;
                    I += vspan - 1;
                    continue;
                }
            } else if (I->pre == 0 && I->op == 0xD3 && (I->nn & 0xC1) == 0x80 && i + 2 < n) {
                // OUT (BEh),A / [PUSH AF / POP AF] / LD A,(nn) or n / OUT (BEh),A:
                // a name table word in one go (Sonic 05D5, 0638, 0549; Micro
                // Machines 917B, D9AC)
                uint8_t ntk; uint16_t nta;
                int ntspan = ntpair_at(i, n, &ntk, &nta);
                if (ntspan) {
                    if (!emit_ntpair(i, ntspan, ntk, nta))
                        return 0;
                    i += ntspan - 1;
                    I += ntspan - 1;
                    continue;
                }
            } else if (I->pre == 0 && I->op == 0x7D && i + 16 <= n && I[1].pre == 0 && I[1].op == 0xD9) {
                int8_t giyd;
                if (gg_sat3_at(i, n, &giyd)) {
                    if (!emit_gg_sat3(i, giyd))
                        return 0;
                    i += 15;
                    I += 15;
                    continue;
                }
            } else if (I->pre == 0xED && I->op == 0x5B && i + 13 <= n && !I[1].pre && I[1].op == 0x7D) {
                uint16_t snn;
                if (sms_sat3_at(i, n, &snn)) {
                    if (!emit_sms_sat3(i, snn))
                        return 0;
                    i += 12;
                    I += 12;
                    continue;
                }
            }
#ifdef GGSWAN_SG1000
            // Unrolled TMS9918A bursts: k >= 3 consecutive OUT (data),A or
            // LD A,(HL) / OUT (data),A / INC HL (or INC HL before OUT)
            if (!FLAT && !env->no_fast && env->sg_fill_run_off && env->sg_out_run_off
                && !I->step && !I->dyn && !I->trace && !I->term) {
                if (is_sg_vdp_out_ins(I) && i + 3 <= n) {
                    int k = 1;
                    while (i + k < n && k < 64 && !I[k].step && !I[k].dyn && !I[k].trace
                           && !I[k].term && is_sg_vdp_out_ins(&I[k]))
                        k++;
                    if (k >= 3) {
                        if (o_limit - o < 48) return 0;
                        clobber(live_out[i + k - 1]);
                        B(0xBF); W((uint16_t) k);            // mov di, k
                        call_near(env->sg_fill_run_off);
                        uint8_t *ok = jcc8(0x73);            // jnc ok
                        B(0xC7); B(0x06); W(SA(arg)); W((uint16_t) k);
                        uint8_t *lp = o;
                        call_near(env->sg_out_off);
                        B(0xFF); B(0x0E); W(SA(arg));        // dec word [arg]
                        B(0x75); B((uint8_t) (lp - (o + 1))); // jnz lp
                        land8(ok);
                        hl_es = 0;
                        cyc += 11 * k;
                        i += k - 1;
                        I += k - 1;
                        continue;
                    }
                } else if (!I->pre && I->op == 0x7E && i + 9 <= n) {
                    int k = 0;
                    while (i + 3 * k + 3 <= n && k < 32) {
                        const ins_t *t = &I[3 * k];
                        if (t[0].pre || t[0].op != 0x7E || t[0].step || t[0].dyn || t[0].trace || t[0].term
                            || t[1].step || t[1].dyn || t[1].trace || t[1].term
                            || t[2].step || t[2].dyn || t[2].trace || t[2].term)
                            break;
                        if (!((is_sg_vdp_out_ins(&t[1]) && !t[2].pre && t[2].op == 0x23)
                              || (!t[1].pre && t[1].op == 0x23 && is_sg_vdp_out_ins(&t[2]))))
                            break;
                        k++;
                    }
                    if (k >= 3) {
                        if (o_limit - o < 64) return 0;
                        clobber(live_out[i + 3 * k - 1]);
                        B(0xBF); W((uint16_t) k);            // mov di, k
                        call_near(env->sg_out_run_off);
                        uint8_t *ok = jcc8(0x73);            // jnc ok
#ifdef GGSWAN_COLECO
                        if (c_cv_megacart) {
                            B(0xC7); B(0x06); W(SA(rec_pad)); W(cyc);
                            B(0xC6); B(0x06); W(SA(val)); B((uint8_t) (3 * k));
                            B(0xC7); B(0x06); W(SA(arg)); W(I->pc);
                            helper(DRC_H_STEP);
                            B(0x81); B(0x06); W(SA(cycles)); W((uint16_t) (24 * k));
                        } else
#endif
                        {
                            B(0xC7); B(0x06); W(SA(arg)); W((uint16_t) k);
                            uint8_t *lp = o;
                            B(0x89); B(0xDE);                // mov si, bx
                            emit_segtab_si();
                            B(0x26); B(0x8A); B(0x07);       // mov al, es:[bx]
                            call_near(env->sg_out_off);
                            B(0x43);                         // inc bx
                            B(0xFF); B(0x0E); W(SA(arg));    // dec word [arg]
                            B(0x75); B((uint8_t) (lp - (o + 1))); // jnz lp
                        }
                        land8(ok);
                        B(0xA0); W(VS(read_buffer));         // mov al, [read_buffer] (last A)
                        hl_es = 0;
                        cyc += 24 * k;
                        i += 3 * k - 1;
                        I += 3 * k - 1;
                        continue;
                    }
                }
            }
#endif
            // emit() can only refuse an instruction that decode() accepted by
            // mistake: the liveness analysis assumed it, so give up entirely
            if (!emit(i))
                return 0;
            if (I->term == T_END || I->term == T_END_AFTER) { i++; goto done; }
        }
    }
    if (i == 0) return 0;
    // fell off the end: continue at the next instruction (or the target
    // of a followed jump)
    {
        const ins_t *L = &ins[i - 1];
        uint16_t t = L->pc + L->len;
        if (L->trace == 1) t = L->op == 0xC3 ? L->nn : (uint16_t) (L->pc + 2 + (int8_t) L->nn);
        if (L->trace == 3) t = L->nn;   // (after an inline routine)
#ifdef GGSWAN_MSX
        // (patch 595, a block for SP anywhere that ends before an
        // instruction it may not hold: the runtime's, by where SP is -
        // the interpreter, or the ordinary blocks)
        if (ANY_SP && any_stop && t == any_stop_pc) {
            any_exit = 0;
            force_nolink = 1;
        }
#endif
        exit_const(t, 0);
    }
done:
    if (cold_n && !cold_fail)
        cold_emit_all();
    if (cold_fail) {
        // (the cold tail too far, or too many slow paths: again with
        // islands, then with the slow paths inline)
        if (!cold_off && !cold_isl) {
            cold_isl = 1;
            goto retry_gen;
        }
        if (!cold_off) {
            cold_off = 1;
            cold_isl = 0;
            goto retry_gen;
        }
        return 0;
    }
#ifdef GGSWAN_SF7000
    // (what the interpreter runs where it is, is not translated code)
    if (env->mark)
        for (int k = 0; k < i; k++)
            if (!ins[k].step || ins[k].tmpl == 2)
                env->mark(ins[k].pc, ins[k].tmpl ? 1 : ins[k].len);   // (not the e, nn or n that is read as it runs; nor an opcode that is, tmpl 3)
#endif
    res->length = (uint16_t) (o - o_start);
    res->z80_instr = i;
    res->z80_end = ins[i - 1].pc + ins[i - 1].len;
    return 1;
}

#ifndef __ia16__
// (the PC tests: flags_need by itself)
uint8_t drc_test_flags_need(const drc_env_t *e, uint16_t pc, uint16_t from) {
    env_cache(e);
    rd_len = 0;
    return flags_need(pc, from);
}
// (need_q's entry for the instruction at pc, and flags_need's lines for CB,
// against decode() and need_fread: 0 the same, else what differs)
int drc_test_quick(const drc_env_t *e, uint16_t pc) {
    ins_t S;
    env_cache(e);
    rd_len = 0;
    uint8_t b = rd(pc), q = need_q[b], kind = q >> 2, len = q & 3;
    if (b == 0xCB) {
        uint8_t c = rd((uint16_t) (pc + 1));
        len = 2;
        kind = c >= 0x80 ? NQ_NONE : c >= 0x40 ? NQ_NOC
             : (c & 0xF8) == 0x30 ? NQ_READ : (c & 0xF0) == 0x10 ? NQ_ALLC : NQ_ALL;
    } else if (!q) {
        return 0;   // (decode()'s own)
    }
    decode_look = 1;
    decode(pc, &S);
    decode_look = 0;
    uint8_t rdf = need_fread(&S), wrf = S.fwrite;
    static const uint8_t k_rd[] = { 0, 0, FC, 0, 0, 0, 0, 0, FC, FC | FN | FH, 0, 0 };
    static const uint8_t k_wr[] = { 0, FALL, FALL, FALL & ~FC, FH | FN | FC, 0, 0, FALL, FH | FN | FC, FALL, FH | FN, 0 };
    if (kind == NQ_READ)   // (all read, or the looking ended)
        return (rdf == FALL || S.step || S.term == T_STOP || S.term == T_END_AFTER
                || (S.term == T_END && (S.op == 0xE9 || (S.op & 0xC7) == 0xC7))) ? 0 : 1;
    if (S.step || S.len != len) return 2;
    if (kind >= NQ_JR) {
        static const uint8_t cf[4] = { FZ, FC, FP, FS };
        uint8_t f = kind == NQ_JRC ? (b == 0x10 ? 0 : cf[(b >> 4) & 1])
                  : (kind == NQ_JPC || kind == NQ_CALLC || kind == NQ_RETC) ? cf[(b >> 4) & 3] : 0;
        return (S.term == T_END && !S.pre && rdf == f && !wrf) ? 0 : 3;
    }
    if (S.term != T_NONE) return 4;
    return (rdf == k_rd[kind] && wrf == k_wr[kind]) ? 0 : 5;
}
#endif

uint16_t drc_sp_hint;

int drc_translate(const drc_env_t *e, uint16_t pc, uint8_t *out,
                  uint16_t out_off, uint16_t out_max, drc_result_t *res) {
    env_cache(e);
    nc_n = 0;
    // (one stack check a block: see sp_fast)
    uint16_t sp1 = (uint16_t) ((drc_sp_hint ? drc_sp_hint : z80.sp) - 1);
    if (!RAM_LINEAR && !FLAT && !e->no_fast
            && (uint16_t) (sp1 - ENV_RAM_BASE) < ENV_RAM_WIN) {
        drc_result_t r1, r2;
        sp_fast = 1;
        // (until sp_guard_emit: none for a block made by another way)
        sp_known = 0; sp_lo = 0x7FFF; sp_hi = -0x7FFF; sp_count = 0;
        sp_page = (uint16_t) (sp1 & ~ENV_RAM_MASK);
        int ok = translate_1(e, pc, out + 4, (uint16_t) (out_off + 4), (uint16_t) (out_max - 4), &r1);
        sp_fast = 0;
        uint16_t slow = (uint16_t) (4 + r1.length);
        if (ok && sp_count >= 2 && sp_lo <= sp_hi && slow + 64 < out_max
                && translate_1(e, pc, out + slow, (uint16_t) (out_off + slow),
                               (uint16_t) (out_max - slow), &r2)
                && r2.z80_instr == r1.z80_instr) {
            uint8_t *g = out + 4 + sp_guard;
            uint16_t d = (uint16_t) (sp_lo - sp_page);
            g[2] = (uint8_t) d; g[3] = (uint8_t) (d >> 8);
            uint16_t k = (uint16_t) (ENV_RAM_MASK - (uint16_t) (sp_hi - sp_lo));
            g[6] = (uint8_t) k; g[7] = (uint8_t) (k >> 8);
            g[9] = (uint8_t) (0 - (4 + sp_guard + 10));       // ja: back to out[0]
            out[0] = 0xE9;                                      // jmp slow
            out[1] = (uint8_t) (slow - 3); out[2] = (uint8_t) ((uint16_t) (slow - 3) >> 8);
            out[3] = 0x90;                                      // (entries stay even)
            *res = r1;
            res->entry = 4;
            res->length = (uint16_t) (slow + r2.length);
            return 1;
        }
    }
    sp_fast = 0;
    int ok = translate_1(e, pc, out, out_off, out_max, res);
#ifdef GGSWAN_MSX
    any_exit = 0;   // (nothing asked for outside a block's translation)
#endif
    res->entry = 0;
    return ok;
}
