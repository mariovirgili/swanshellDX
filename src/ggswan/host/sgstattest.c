/**
 * sgstattest.c - core/sg_stat.inc (sgswan, cvswan: "is the status' byte
 * looked at, but for bit 7?") on a PC.
 *
 *     make sgstatcheck, or
 *     cc -O2 -o sgstattest sgstattest.c ../core/z80.c && ./sgstattest [programs, 200000 if not given] [seed] [n]
 *     (n: one instruction in n is random bytes, 8 if not given)
 *
 * 1. Code written for the purpose, each piece with the answer it must get.
 * 2. Random programs, against the Z80 itself (core/z80.c): whenever the
 *    answer is "not looked at" for a program, the program is run twice
 *    from the same state but for bits 0-6 of A - two statuses with the
 *    same bit 7 - instruction by instruction (a later read of the status
 *    port gives both the same: an answer is for one read, and each is
 *    asked about on its own). The two must go the same way at every step
 *    and write the same bytes to the ports, and once back at the end be
 *    in the same state: every register, the flags, all of the memory. One
 *    difference is a status looked at that stw_dead did not see.
 *    The answer is made as gg.c makes it (dead_now below): stw_dead for
 *    the program, and when that says that the program hands the status on
 *    to its caller, stw_dead for the caller's code, found by the words on
 *    the stack - two callers here, of a few random instructions each, and
 *    sometimes a word that the program's caller pushed before them. The
 *    words the answer did not go through are then changed, one time in
 *    two, for the address of a jump to the end.
 *    (STW_REF is 1 here: a status stored is a status looked at. Bits 3
 *    and 5 of F, copies of bits of the last result that no instruction
 *    tests, are cleared after every step: stw_dead does not follow them. The
 *    programs jump forward only, so each ends; one whose random bytes
 *    take it elsewhere for 400 instructions is checked for the way and
 *    the ports alone.)
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../core/z80.h"

static uint8_t mem[65536];
static uint8_t status_now;                     // what the status port gives this run
static uint8_t ref_all = 1;                    // STW_REF's answer
static uint16_t ref_none;                      // ... but for this address, when ref_all is 0
static uint32_t out_log;                       // the bytes written to ports, hashed
static uint8_t ram_from = 0xC0;                // the high byte RAM starts at (code that can change)

static uint8_t *cur = mem;                     // the memory of the run being stepped
uint8_t z80_read(uint16_t a) { return cur[a]; }
void z80_write(uint16_t a, uint8_t v) { if ((a >> 8) >= ram_from) cur[a] = v; }   // (below it: ROM)
uint8_t z80_in(uint8_t p) { return (p & 0xC1) == 0x81 ? status_now : (uint8_t) (p * 7 + 3); }
void z80_out(uint8_t p, uint8_t v) { out_log = out_log * 31 + p * 256u + v + 1; }

#define STW_RD(a) mem[(uint16_t) (a)]
#define STW_FIXED(a) (((uint16_t) (a) >> 8) < ram_from)
#define STW_STATUS(n) (((n) & 0xC1) == 0x81)
#define STW_REF(nn) (ref_all || (uint16_t) (nn) != ref_none)
#include "../core/sg_stat.inc"

// As gg.c's sg_status_unused_now: the walk from pc, and when it says that
// the code hands the status on to its caller, the walk from where that is
// by the words on the stack; *used: a bit for each word gone through
#define LEVELS 4
static uint8_t dead_now(uint16_t pc, const uint16_t *ret, uint8_t n_ret, uint8_t *used) {
    uint8_t at = 0;
    *used = 0;
    for (uint8_t level = 0; level < LEVELS; level++) {
        uint8_t pass;
        if (!stw_dead(pc, &pass))
            return 0;
        if (pass == STW_NOPASS)
            return 1;
        at += pass;
        if (at >= n_ret)
            return 0;
        *used |= (uint8_t) (1 << at);
        pc = ret[at++];
    }
    return 0;
}

/* ---- 1: the cases ---- */
typedef struct {
    const char *name;
    uint8_t want;               // 1: never looked at
    uint16_t at;                // where the code goes, and where A has the status
    uint8_t n;
    uint8_t code[40];
    uint16_t at2;               // more code (a routine called), 0: none
    uint8_t n2;
    uint8_t code2[12];
    uint16_t noref;             // an address no instruction reads (0: none)
    uint8_t n_ret;              // the words on the Z80's stack (0: none: a return with the status to the caller is 0),
    uint16_t ret[4];            // and the bits of those the answer 1 must have gone through
    uint8_t used;
} case_t;

static const case_t cases[] = {
    { "LD A,(HL) after two loads", 1, 0x0100, 6, { 0x06, 0x0E, 0x21, 0x29, 0x00, 0x7E } },
    { "LD A,(nn)", 1, 0x0100, 3, { 0x3A, 0x7E, 0xC0 } },
    { "XOR A", 1, 0x0100, 1, { 0xAF } },
    { "POP AF", 1, 0x0100, 2, { 0xE1, 0xF1 } },
    { "AND 20h / JR Z", 0, 0x0100, 7, { 0xE6, 0x20, 0x28, 0x02, 0x00, 0x00, 0xC9 } },
    { "BIT 5,A / JR NZ", 0, 0x0100, 6, { 0xCB, 0x6F, 0x20, 0x01, 0x00, 0xAF } },
    { "BIT 6,A / RET Z", 0, 0x0100, 4, { 0xCB, 0x77, 0xC8, 0xAF } },
    { "AND 1Fh / LD B,A", 0, 0x0100, 3, { 0xE6, 0x1F, 0x47 } },
    // 0100: IN A,(BF) / BIT 7,A / JR Z,0100 / LD A,0
    { "the wait: BIT 7,A / JR Z back", 1, 0x0102, 6, { 0xCB, 0x7F, 0x28, 0xFA, 0x3E, 0x00 }, 0x0100, 2, { 0xDB, 0xBF } },
    { "the wait: RLCA / JR NC back / LD A,n", 1, 0x0102, 5, { 0x07, 0x30, 0xFB, 0x3E, 0x01 }, 0x0100, 2, { 0xDB, 0xBF } },
    { "RLCA / JR NC back / RET (A goes back)", 0, 0x0102, 4, { 0x07, 0x30, 0xFB, 0xC9 }, 0x0100, 2, { 0xDB, 0xBF } },
    { "RLA / JR C / XOR A", 1, 0x0100, 4, { 0x17, 0x38, 0x00, 0xAF } },
    { "RRCA / JR C", 0, 0x0100, 4, { 0x0F, 0x38, 0x00, 0xAF } },
    { "ADD A,A / JR C / XOR A", 1, 0x0100, 4, { 0x87, 0x38, 0x00, 0xAF } },
    { "ADD A,A / JP M", 0, 0x0100, 5, { 0x87, 0xFA, 0x05, 0x01, 0xAF } },
    { "AND 80h / RET", 1, 0x0100, 3, { 0xE6, 0x80, 0xC9 } },
    { "SBC A,B / AND 80h / JR Z (bit 7 is no longer the status' own)", 0, 0x0100, 6, { 0x98, 0xE6, 0x80, 0x28, 0x00, 0xAF } },
    { "RLCA / AND 80h / JR Z (bit 7 was bit 6)", 0, 0x0100, 6, { 0x07, 0xE6, 0x80, 0x28, 0x00, 0xAF } },
    { "RLCA / RLCA / JR C (the second carry was bit 6)", 0, 0x0100, 5, { 0x07, 0x07, 0x38, 0x00, 0xAF } },
    { "INC A / BIT 7,A / JR Z", 0, 0x0100, 6, { 0x3C, 0xCB, 0x7F, 0x28, 0x00, 0xAF } },
    { "CPL / BIT 7,A / JR Z / XOR A", 1, 0x0100, 6, { 0x2F, 0xCB, 0x7F, 0x28, 0x00, 0xAF } },
    { "AND 0C0h / CP 80h / JR C / XOR A", 1, 0x0100, 7, { 0xE6, 0xC0, 0xFE, 0x80, 0x38, 0x00, 0xAF } },
    { "AND 0C0h / CP 80h / JR Z", 0, 0x0100, 7, { 0xE6, 0xC0, 0xFE, 0x80, 0x28, 0x00, 0xAF } },
    { "CALL a routine that takes its return address off / XOR A", 0, 0x0100, 4, { 0xCD, 0x00, 0x02, 0xAF }, 0x0200, 2, { 0xC1, 0xC9 } },
    { "CALL a routine that returns to what it pushed / XOR A", 0, 0x0100, 4, { 0xCD, 0x00, 0x02, 0xAF }, 0x0200, 2, { 0xE5, 0xC9 } },
    { "CALL a routine that moves SP / XOR A", 0, 0x0100, 4, { 0xCD, 0x00, 0x02, 0xAF }, 0x0200, 2, { 0x33, 0xC9 } },
    { "POP AF, not in a routine called (the interrupt's end)", 1, 0x0100, 4, { 0xE1, 0xD1, 0xF1, 0xC9 } },
    { "CALL a routine that sets SP / XOR A", 0, 0x0100, 4, { 0xCD, 0x00, 0x02, 0xAF }, 0x0200, 4, { 0x31, 0x00, 0xDF, 0xC9 } },
    { "AND B / JR Z", 0, 0x0100, 4, { 0xA0, 0x28, 0x00, 0xAF } },
    { "OR B / JR NZ", 0, 0x0100, 4, { 0xB0, 0x20, 0x00, 0xAF } },
    { "XOR 80h / JP M / XOR A", 1, 0x0100, 6, { 0xEE, 0x80, 0xFA, 0x05, 0x01, 0xAF } },
    { "XOR 80h / JR Z", 0, 0x0100, 5, { 0xEE, 0x80, 0x28, 0x00, 0xAF } },
    { "CALL a routine with PUSH BC / POP BC / XOR A", 1, 0x0100, 4, { 0xCD, 0x00, 0x02, 0xAF }, 0x0200, 3, { 0xC5, 0xC1, 0xC9 } },
    { "CPIR", 0, 0x0100, 3, { 0xED, 0xB1, 0xAF } },
    { "CALL a routine with LD SP,HL / XOR A", 0, 0x0100, 4, { 0xCD, 0x00, 0x02, 0xAF }, 0x0200, 2, { 0xF9, 0xC9 } },
    { "CALL a routine with EX (SP),HL / XOR A", 0, 0x0100, 4, { 0xCD, 0x00, 0x02, 0xAF }, 0x0200, 2, { 0xE3, 0xC9 } },
    { "CALL a routine with PUSH BC / EX (SP),HL / POP BC / XOR A", 1, 0x0100, 4, { 0xCD, 0x00, 0x02, 0xAF }, 0x0200, 4, { 0xC5, 0xE3, 0xC1, 0xC9 } },
    { "CPI / XOR A", 1, 0x0100, 3, { 0xED, 0xA1, 0xAF } },
    { "ADD A,A / ADD A,A / JR C", 0, 0x0100, 5, { 0x87, 0x87, 0x38, 0x00, 0xAF } },
    { "AND 80h / JR Z / LD B,A", 1, 0x0100, 5, { 0xE6, 0x80, 0x28, 0x00, 0x47 } },
    { "OR A / JP P / XOR A both ways", 1, 0x0100, 6, { 0xB7, 0xF2, 0x05, 0x01, 0xAF, 0xAF } },
    { "OR A / JR Z", 0, 0x0100, 4, { 0xB7, 0x28, 0x00, 0xAF } },
    { "OR A / LD A,0 / JR Z (the flag is still of it)", 0, 0x0100, 6, { 0xB7, 0x3E, 0x00, 0x28, 0x00, 0xAF } },
    { "OR A / LD A,0 / OR A / JR Z", 1, 0x0100, 7, { 0xB7, 0x3E, 0x00, 0xB7, 0x28, 0x00, 0xAF } },
    { "CP 80h / JR C / XOR A both ways", 1, 0x0100, 5, { 0xFE, 0x80, 0x38, 0x00, 0xAF } },
    { "CP 80h / JR Z", 0, 0x0100, 5, { 0xFE, 0x80, 0x28, 0x00, 0xAF } },
    { "CP 40h / JR C", 0, 0x0100, 5, { 0xFE, 0x40, 0x38, 0x00, 0xAF } },
    { "LD A,0 / RET with CP's flags", 0, 0x0100, 5, { 0xFE, 0x80, 0x3E, 0x00, 0xC9 } },
    // Donkey Kong's: LD (73C5h),A / POP HL / POP DE / POP BC / POP AF / RET
    { "stored where nothing reads, then POP AF", 1, 0x0100, 8, { 0x32, 0xC5, 0x73, 0xE1, 0xD1, 0xC1, 0xF1, 0xC9 }, 0, 0, { 0 }, 0x73C5 },
    { "stored where something may read", 0, 0x0100, 8, { 0x32, 0xC5, 0x73, 0xE1, 0xD1, 0xC1, 0xF1, 0xC9 } },
    { "stored and returned", 0, 0x0100, 4, { 0x32, 0xC5, 0x73, 0xC9 }, 0, 0, { 0 }, 0x73C5 },
    { "LD B,A", 0, 0x0100, 2, { 0x47, 0xAF } },
    { "LD (HL),A", 0, 0x0100, 2, { 0x77, 0xAF } },
    { "LD (DE),A", 0, 0x0100, 2, { 0x12, 0xAF } },
    { "LD (IX+5),A", 0, 0x0100, 4, { 0xDD, 0x77, 0x05, 0xAF } },
    { "LD A,(IX+5)", 1, 0x0100, 3, { 0xDD, 0x7E, 0x05 } },
    { "BIT 0,(IX+5) / LD A,B", 1, 0x0100, 5, { 0xDD, 0xCB, 0x05, 0x46, 0x78 } },
    { "OUT (n),A", 0, 0x0100, 3, { 0xD3, 0x7F, 0xAF } },
    { "PUSH AF", 0, 0x0100, 2, { 0xF5, 0xAF } },
    { "EX AF,AF'", 0, 0x0100, 2, { 0x08, 0xAF } },
    { "JP (HL)", 0, 0x0100, 1, { 0xE9 } },
    { "DAA", 0, 0x0100, 2, { 0x27, 0xAF } },
    { "CPL / LD A,n", 1, 0x0100, 3, { 0x2F, 0x3E, 0x00 } },
    { "INC A / JR Z", 0, 0x0100, 4, { 0x3C, 0x28, 0x00, 0xAF } },
    { "INC B / JR Z / XOR A", 1, 0x0100, 4, { 0x04, 0x28, 0x00, 0xAF } },
    { "IN A,(C)", 1, 0x0100, 2, { 0xED, 0x78 } },
    { "NEG / RET", 0, 0x0100, 3, { 0xED, 0x44, 0xC9 } },
    { "RRCA / LD A,0 / ADC A,B (the carry brings it back)", 0, 0x0100, 5, { 0x0F, 0x3E, 0x00, 0x88, 0xC9 } },
    { "RRCA / SBC HL,DE", 0, 0x0100, 4, { 0x0F, 0xED, 0x52, 0xAF } },
    { "RRCA / RL B", 0, 0x0100, 4, { 0x0F, 0xCB, 0x10, 0xAF } },
    { "RRCA / SCF / RL B / XOR A", 1, 0x0100, 5, { 0x0F, 0x37, 0xCB, 0x10, 0xAF } },
    { "CALL a routine that loads A", 1, 0x0100, 4, { 0xCD, 0x00, 0x02, 0xC9 }, 0x0200, 3, { 0x3E, 0x05, 0xC9 } },
    { "CALL a routine that tests A", 0, 0x0100, 4, { 0xCD, 0x00, 0x02, 0xAF }, 0x0200, 3, { 0xB7, 0xC8, 0xC9 } },
    { "CALL a routine that leaves A / XOR A", 1, 0x0100, 4, { 0xCD, 0x00, 0x02, 0xAF }, 0x0200, 3, { 0xC5, 0xC1, 0xC9 } },
    { "CALL a routine that leaves A / RET", 0, 0x0100, 4, { 0xCD, 0x00, 0x02, 0xC9 }, 0x0200, 3, { 0xC5, 0xC1, 0xC9 } },
    { "RST 08h to LD A,n / RET", 1, 0x0100, 2, { 0xCF, 0xC9 }, 0x0008, 3, { 0x3E, 0x05, 0xC9 } },
    { "CALL NZ on a flag not of it", 1, 0x0100, 5, { 0xC4, 0x00, 0x02, 0xAF, 0xC9 }, 0x0200, 2, { 0xAF, 0xC9 } },
    { "the status read again, then tested", 0, 0x0100, 6, { 0xDB, 0xBF, 0xE6, 0x20, 0xC8, 0xAF } },
    { "A written over, the status read again (that read is asked about on its own)", 1, 0x0100, 7, { 0xAF, 0xDB, 0xBF, 0xE6, 0x20, 0xC8, 0xAF } },
    { "another port read", 1, 0x0100, 2, { 0xDB, 0xDC } },
    { "HALT / LD A,n", 1, 0x0100, 3, { 0x76, 0x3E, 0x00 } },
    { "code in RAM", 0, 0xC100, 1, { 0xAF } },
    { "a jump into RAM", 0, 0x0100, 3, { 0xC3, 0x00, 0xC1 } },
    { "201 instructions", 0, 0x0100, 0, { 0 } },        // (NOPs: the memory's zeros)
    // the caller's code, by the words on the stack
    { "RET to a caller that writes A over", 1, 0x0100, 1, { 0xC9 }, 0x0200, 2, { 0xAF, 0xC9 }, 0, 2, { 0x0200, 0x0300 }, 0x01 },
    { "RET to a caller that tests it", 0, 0x0100, 1, { 0xC9 }, 0x0200, 4, { 0xE6, 0x20, 0xC8, 0xAF }, 0, 2, { 0x0200, 0x0300 } },
    { "RET to a caller that returns with it, to one that writes it over", 1, 0x0100, 1, { 0xC9 }, 0x0200, 3, { 0xC9, 0xAF, 0xC9 }, 0, 3, { 0x0200, 0x0201, 0x0300 }, 0x03 },
    { "RET to a caller that returns with it, no word more", 0, 0x0100, 1, { 0xC9 }, 0x0200, 3, { 0xC9, 0xAF, 0xC9 }, 0, 1, { 0x0200 } },
    { "POP HL / POP DE / RET (what the caller pushed, then where it returns to)", 1, 0x0100, 3, { 0xE1, 0xD1, 0xC9 }, 0x0200, 2, { 0xAF, 0xC9 }, 0, 3, { 0x1234, 0x5678, 0x0200 }, 0x04 },
    { "RET Z / POP HL / RET (the ways return after 0 words and after 1)", 0, 0x0100, 3, { 0xC8, 0xE1, 0xC9 }, 0x0200, 2, { 0xAF, 0xC9 }, 0, 3, { 0x0200, 0x0200, 0x0300 } },
    { "OR A / RET to a caller that writes A over (a flag of it goes back too)", 0, 0x0100, 2, { 0xB7, 0xC9 }, 0x0200, 2, { 0xAF, 0xC9 }, 0, 2, { 0x0200, 0x0300 } },
    { "RLCA / RET to a caller that writes A over (A is not the status as read)", 0, 0x0100, 2, { 0x07, 0xC9 }, 0x0200, 2, { 0xAF, 0xC9 }, 0, 2, { 0x0200, 0x0300 } },
    { "LD (nn),A nobody reads / RET to a caller that writes A over", 1, 0x0100, 4, { 0x32, 0x00, 0xC8, 0xC9 }, 0x0200, 2, { 0xAF, 0xC9 }, 0xC800, 2, { 0x0200, 0x0300 }, 0x01 },
    { "five callers that each return with it", 0, 0x0100, 1, { 0xC9 }, 0x0200, 1, { 0xC9 }, 0, 4, { 0x0200, 0x0200, 0x0200, 0x0200 } },
    { "PUSH BC / RET (to what it pushed)", 0, 0x0100, 2, { 0xC5, 0xC9 }, 0x0200, 2, { 0xAF, 0xC9 }, 0, 2, { 0x0200, 0x0300 } },
    { "PUSH BC / POP BC / RET", 1, 0x0100, 3, { 0xC5, 0xC1, 0xC9 }, 0x0200, 2, { 0xAF, 0xC9 }, 0, 2, { 0x0200, 0x0300 }, 0x01 },
    { "INC SP / RET", 0, 0x0100, 2, { 0x33, 0xC9 }, 0x0200, 2, { 0xAF, 0xC9 }, 0, 2, { 0x0200, 0x0300 } },
    { "EX (SP),HL / RET", 0, 0x0100, 2, { 0xE3, 0xC9 }, 0x0200, 2, { 0xAF, 0xC9 }, 0, 2, { 0x0200, 0x0300 } },
    { "LD SP,nn / XOR A (no return: as before)", 1, 0x0100, 4, { 0x31, 0x00, 0xDF, 0xAF }, 0, 0, { 0 }, 0, 2, { 0x0200, 0x0300 }, 0x00 },
    { "RET Z on a flag not of it, both ways written over", 1, 0x0100, 2, { 0xC8, 0xAF }, 0x0200, 2, { 0xAF, 0xC9 }, 0, 2, { 0x0200, 0x0300 }, 0x01 },
    { "a routine called: its RET is not the stack's", 1, 0x0100, 5, { 0xCD, 0x10, 0x01, 0xAF, 0xC9 }, 0x0110, 1, { 0xC9 }, 0, 2, { 0x0200, 0x0300 }, 0x00 },
    { "RET to a caller in RAM", 0, 0x0100, 1, { 0xC9 }, 0, 0, { 0 }, 0, 2, { 0xC200, 0x0300 } },
    { "four calls deep, A written over at the bottom", 1, 0x0100, 4, { 0xCD, 0x00, 0x02, 0xC9 }, 0x0200, 11, { 0xCD, 0x03, 0x02, 0xCD, 0x06, 0x02, 0xCD, 0x09, 0x02, 0xAF, 0xC9 } },
    { "five calls deep", 0, 0x0100, 3, { 0xCD, 0x03, 0x01 }, 0x0103, 12, { 0xCD, 0x06, 0x01, 0xCD, 0x09, 0x01, 0xCD, 0x0C, 0x01, 0xCD, 0x0F, 0x01 } },
};

static int run_cases(void) {
    int bad = 0;
    for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        const case_t *c = &cases[i];
        memset(mem, 0, sizeof mem);
        memcpy(mem + c->at, c->code, c->n);
        // (after the code: RET, with nothing of the status left that is the caller's)
        if (c->n) mem[(uint16_t) (c->at + c->n)] = 0xC9;
        if (c->at2) memcpy(mem + c->at2, c->code2, c->n2);
        ref_all = c->noref == 0; ref_none = c->noref;
        uint8_t used = 0;
        uint8_t got = dead_now(c->at, c->ret, c->n_ret, &used);
        if (got != c->want) {
            printf("WRONG: %s: %d, must be %d\n", c->name, got, c->want);
            bad++;
        } else if (got && used != c->used) {
            printf("WRONG: %s: for the words %02X of the stack, must be %02X\n", c->name, used, c->used);
            bad++;
        }
    }
    ref_all = 1;
    printf("%u cases, %d wrong\n", (unsigned) (sizeof cases / sizeof cases[0]), bad);
    return bad;
}

/* ---- 2: random programs against the Z80 ---- */
static uint32_t rs = 518;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs; }

// instructions that come up in the code after a status read, more often than a random byte would
static const uint8_t common[][4] = {
    { 1, 0xAF }, { 2, 0x3E, 0 }, { 1, 0x78 }, { 1, 0x7E }, { 3, 0x3A, 0, 0xC8 }, { 1, 0xF1 }, { 1, 0xC1 }, { 1, 0xC5 },
    { 1, 0x07 }, { 1, 0x17 }, { 1, 0x0F }, { 1, 0x1F }, { 2, 0xCB, 0x7F }, { 2, 0xCB, 0x6F }, { 2, 0xE6, 0x80 }, { 2, 0xE6, 0x20 },
    { 1, 0xB7 }, { 1, 0xA7 }, { 2, 0xFE, 0x80 }, { 1, 0x87 }, { 1, 0x2F }, { 1, 0x37 }, { 1, 0x3F }, { 1, 0x04 }, { 1, 0x05 },
    { 2, 0x28, 1 }, { 2, 0x20, 1 }, { 2, 0x38, 1 }, { 2, 0x30, 2 }, { 3, 0xF2, 0, 0 }, { 3, 0xFA, 0, 0 }, { 3, 0xCA, 0, 0 },
    { 1, 0xC9 }, { 1, 0xC8 }, { 1, 0xD8 }, { 1, 0xF0 }, { 2, 0xDB, 0xBF }, { 2, 0xDB, 0xDC }, { 1, 0x47 }, { 1, 0x77 },
    { 3, 0xCD, 0, 0 }, { 1, 0x88 }, { 1, 0x98 }, { 2, 0xED, 0x44 }, { 2, 0xED, 0x52 }, { 2, 0xCB, 0x10 }, { 1, 0x09 }, { 1, 0x23 },
    { 1, 0x3C }, { 1, 0x9F }, { 1, 0x97 }, { 2, 0xED, 0x78 }, { 1, 0x00 }, { 1, 0xD9 }, { 1, 0xEB }, { 2, 0x10, 1 },
    { 1, 0xA0 }, { 1, 0xB0 }, { 1, 0xA8 }, { 1, 0xB8 }, { 2, 0xE6, 0x7F }, { 2, 0xE6, 0xC0 }, { 2, 0xF6, 0x01 }, { 2, 0xEE, 0x80 },
    { 2, 0xFE, 0x00 }, { 1, 0x33 }, { 1, 0x3B }, { 1, 0xE3 }, { 1, 0xE1 }, { 1, 0xE5 }, { 1, 0xAF }, { 1, 0xAF },
    { 1, 0xAF }, { 2, 0x28, 1 }, { 2, 0x20, 1 }, { 1, 0xC8 }, { 1, 0xC0 }, { 3, 0xC2, 0, 0 }, { 1, 0xB7 }, { 1, 0xA7 },
    { 1, 0xF9 }, { 2, 0xED, 0xB1 }, { 2, 0xED, 0xA1 },
};

static void state_set(uint8_t a, const uint8_t *regs) {
    memset(&z80, 0, sizeof z80);
    z80.a = a; z80.f = regs[0] & ~0x28;
    z80.b = regs[1]; z80.c = regs[2]; z80.d = 0xC8; z80.e = regs[3]; z80.h = 0xC9; z80.l = regs[4];
    z80.ixh = 0xCA; z80.ixl = regs[5]; z80.iyh = 0xCB; z80.iyl = regs[6];
    z80.a_ = regs[7]; z80.f_ = regs[8] & ~0x28; z80.b_ = 0xCC; z80.d_ = 0xCD; z80.h_ = 0xCE;
    z80.sp = 0xDF80;
    z80.pc = 0x0100;
}

int main(int argc, char **argv) {
    uint32_t programs = argc > 1 ? (uint32_t) strtoul(argv[1], 0, 0) : 200000;
    if (argc > 2) rs = (uint32_t) strtoul(argv[2], 0, 0) | 1;
    uint32_t one_in = argc > 3 ? (uint32_t) strtoul(argv[3], 0, 0) : 8;
    if (one_in < 2) one_in = 2;
    z80_init();     // (the tables of the flags)
    int bad = run_cases();
    static uint8_t ma[65536], mb[65536];
    uint32_t dead = 0, wrong = 0, ended = 0, chained = 0;
    for (uint32_t t = 0; t < programs && !wrong; t++) {
        // a program at 0100h of some 4 to 40 instructions, two routines at 0200h and 0208h, the restarts;
        // the caller at 0300h, where a run ends (JP (HL) there: code the walker does not follow, for a
        // program that jumps to it with something marked), the stack full of its address
        memset(mem, 0, sizeof mem);
        uint16_t p = 0x0100, end = (uint16_t) (0x0104 + rnd() % 60);
        while (p < end) {
            if (rnd() % one_in) {
                const uint8_t *c = common[rnd() % (sizeof common / sizeof common[0])];
                for (uint8_t k = 0; k < c[0]; k++) mem[p + k] = c[1 + k];
                if (c[0] == 3 && c[1] != 0x3A) {                 // (a jump or a call: where to - forward)
                    uint16_t to = c[1] == 0xCD ? ((rnd() & 1) ? 0x0200 : 0x0208) : (uint16_t) (p + 3 + rnd() % 24);
                    mem[p + 1] = (uint8_t) to; mem[p + 2] = (uint8_t) (to >> 8);
                } else if (c[0] == 2 && c[1] == 0x3E) mem[p + 1] = (uint8_t) rnd();
                p += c[0];
            } else {
                mem[p++] = (uint8_t) rnd();
            }
        }
        for (uint16_t q = p; q < 0x0180; q++) mem[q] = 0xC9;
        for (uint16_t q = 0x0200; q < 0x0210; q++) {
            const uint8_t *c = common[rnd() % (sizeof common / sizeof common[0])];
            mem[q] = c[0] == 1 && c[1] != 0xC9 && (c[1] & 0xC7) != 0xC0 ? c[1] : 0x00;
        }
        mem[0x0207] = 0xC9; mem[0x020F] = 0xC9;
        // the code that called the program's, at 0280h, and the one that called that, at 02A0h: a few
        // instructions and RET; on the stack a word the caller pushed (one time in two), then their addresses
        for (uint16_t q = 0x0280; q < 0x02C0; ) {
            uint16_t e = (uint16_t) ((q & 0xFFE0) + 2 + rnd() % 12);
            while (q < e) {
                const uint8_t *c = common[rnd() % (sizeof common / sizeof common[0])];
                if (c[0] <= 2 && c[1] != 0x28 && c[1] != 0x20 && c[1] != 0x38 && c[1] != 0x30 && c[1] != 0x10) {
                    for (uint8_t k = 0; k < c[0]; k++) mem[q + k] = c[1 + k];
                    if (c[0] == 2 && c[1] == 0x3E) mem[q + 1] = (uint8_t) rnd();
                    q += c[0];
                }
            }
            while (q & 0x1F) mem[q++] = 0xC9;
        }
        for (uint16_t q = 0; q < 0x40; q += 8) { mem[q] = 0xAF; mem[q + 1] = 0xC9; }
        mem[0x0300] = 0xE9;
        for (uint32_t q = 0xC000; q < 0xDF00; q++) mem[q] = (uint8_t) rnd();
        for (uint32_t q = 0xDF00; q < 0xE000; q += 2) { mem[q] = 0x00; mem[q + 1] = 0x03; }
        uint16_t ret[STW_UP];
        uint8_t n_ret = 0, used = 0;
        if (rnd() & 1) ret[n_ret++] = (uint16_t) rnd();
        ret[n_ret++] = 0x0280; ret[n_ret++] = 0x02A0;
        while (n_ret < STW_UP) ret[n_ret++] = 0x0300;
        if (!(rnd() & 3)) n_ret = (uint8_t) (rnd() % 3);        // (and with few of them, or none, given)
        for (uint8_t k = 0; k < STW_UP; k++) { mem[0xDF80 + 2 * k] = (uint8_t) ret[k]; mem[0xDF81 + 2 * k] = (uint8_t) (ret[k] >> 8); }
        if (!dead_now(0x0100, ret, n_ret, &used))
            continue;
        dead++;
        if (used) chained++;
        // (the words the answer is not for can be any: one time in two, each the address of a jump to
        // the end, where the registers are compared)
        mem[0x02C0] = 0xC3; mem[0x02C1] = 0x00; mem[0x02C2] = 0x03;
        if (rnd() & 1)
            for (uint8_t k = 0; k < STW_UP; k++)
                if (!(used & (1 << k))) { mem[0xDF80 + 2 * k] = 0xC0; mem[0xDF81 + 2 * k] = 0x02; }
        // the two runs, a step of each at a time
        uint8_t regs[9];
        for (uint8_t k = 0; k < 9; k++) regs[k] = (uint8_t) rnd();
        // (the two statuses: the same bit 7; of the other seven often none, all or one, for the tests of zero)
        static const uint8_t low7[8] = { 0x00, 0x00, 0x7F, 0x40, 0x20, 0x01, 0x60, 0x1F };
        uint8_t s1 = (uint8_t) rnd(), s2 = (uint8_t) ((s1 & 0x80) | (rnd() & 0x7F));
        if (rnd() & 1) s1 = (uint8_t) ((s1 & 0x80) | low7[rnd() & 7]);
        if (rnd() & 1) s2 = (uint8_t) ((s1 & 0x80) | low7[rnd() & 7]);
        z80_t za, zb;
        uint32_t oa = 0, ob = 0;
        state_set(s1, regs); za = z80;
        state_set(s2, regs); zb = z80;
        memcpy(ma, mem, sizeof ma); memcpy(mb, mem, sizeof mb);
        const char *why = 0;
        int steps = 0;
        for (; steps < 400 && !why; steps++) {
            if (za.pc != zb.pc) { why = "the two runs go different ways"; break; }
            if (za.pc == 0x0300 || za.halted) break;
            cur = ma; z80 = za; out_log = oa; status_now = (uint8_t) (s1 ^ 0x2A);
            z80.cycles = 0; z80_step(); z80.f &= ~0x28;
            za = z80; oa = out_log;
            cur = mb; z80 = zb; out_log = ob; status_now = (uint8_t) (s1 ^ 0x2A);
            z80.cycles = 0; z80_step(); z80.f &= ~0x28;
            zb = z80; ob = out_log;
            if (oa != ob) why = "the bytes written to the ports differ";
        }
        cur = mem;
        if (!why && za.pc == 0x0300 && zb.pc == 0x0300) {
            ended++;
            za.cycles = zb.cycles = 0;
            if (memcmp(&za, &zb, sizeof za)) why = "the registers differ at the end";
            else if (memcmp(ma, mb, sizeof ma)) why = "the memory differs at the end";
        }
        if (why) {
            wrong++;
            printf("WRONG (program %u, statuses %02X and %02X, after %d instructions): %s\n   0100:", t, s1, s2, steps, why);
            for (uint16_t q = 0x0100; q < 0x0148; q++) printf(" %02X", mem[q]);
            printf("\n   0200:");
            for (uint16_t q = 0x0200; q < 0x0210; q++) printf(" %02X", mem[q]);
            printf("\n   A: af %02X%02X bc %02X%02X de %02X%02X hl %02X%02X pc %04X sp %04X   B: af %02X%02X bc %02X%02X de %02X%02X hl %02X%02X pc %04X sp %04X\n",
                   za.a, za.f, za.b, za.c, za.d, za.e, za.h, za.l, za.pc, za.sp, zb.a, zb.f, zb.b, zb.c, zb.d, zb.e, zb.h, zb.l, zb.pc, zb.sp);
        }
    }
    printf("%u random programs: %u said never looked at (%u by their callers' code too), each run with two statuses (%u to their end): %u wrong\n",
           programs, dead, chained, ended, wrong);
    return bad || wrong;
}
