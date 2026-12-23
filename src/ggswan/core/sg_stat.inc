/**
 * sg_stat.inc - sgswan, cvswan: is the byte that a read of the TMS9918A's
 * status gives looked at, but for its bit 7?
 *
 * Bit 7 is the frame's flag, which every program reads to know that a
 * frame is over. Bits 0-6 say what the frame's sprites did - two of them
 * over each other, a fifth one on a line and which - and working that out
 * was a tenth of a frame of Donkey Kong, a game that stores the byte and
 * never reads it back, and a third of one of Star Force, which throws it
 * away (patch 518). stw_dead(pc) follows the code from pc,
 * where A holds the status, and says 1 when on every way from there
 * nothing can come to depend on bits 0-6: A is written over, and the flags
 * made from it, before anything is done with them. It says 0 whenever it
 * cannot tell, and the status is then worked out at every frame, as it
 * was before this file (gg.c, sg_status_wanted).
 *
 * What it keeps, a bit each: bits 0-6 of A, bit 7 of A, and the flags C,
 * Z, S, P/V, when what they hold comes from bits 0-6 of the status. At pc
 * that is bits 0-6 of A alone, and a test of bit 7 leaves nothing: BIT
 * 7,A; RLCA or RLA for the carry; AND 80h; OR A or AND A for the sign
 * (their Z is of all eight bits: marked). Once A has been added to,
 * subtracted from or rotated, its bit 7 is marked too and those tests are
 * tests of it. Then, with anything marked:
 *   - a conditional jump, call or return on a marked flag: 0;
 *   - A copied - to a register, to memory, to a port, PUSH AF, EX AF,AF':
 *     0. But LD (nn),A where STW_REF(nn) says that nothing reads the byte
 *     (gg.c: the ColecoVision BIOS's copy of the status, which the
 *     programs fill and do not read);
 *   - a jump through a register, code that can change (RAM), an
 *     instruction not known here, more instructions than STW_MAX: 0;
 *   - a call is followed, STW_CALLS deep, and its return is the place
 *     after it only while the routine takes from the stack what it put
 *     there: a POP of the return address, a RET with something pushed, SP
 *     written: 0. Both ways of a conditional jump are gone through,
 *     STW_WAYS waiting at most;
 *   - a return from the code pc is in goes to its caller, which the code
 *     does not say. When what is left is the status in A as it was read
 *     and nothing else, the caller's code is in the place this code was:
 *     the answer is 1 with *pass the number of words the code takes off
 *     the stack before it returns (what its caller pushed), and whoever
 *     asks goes on asking at the address that comes next on the Z80's
 *     stack - as the Z80 will, if nothing but calls, returns, PUSH and
 *     POP has touched the stack, which is kept track of (a program that
 *     writes over a return address through a pointer is not thought of,
 *     here or in the calls followed). Every way that returns must do so
 *     after the same number of words; with a flag marked, or A no longer
 *     the status as read: 0.
 * An interrupt between two instructions is not looked at: its routine
 * gives the registers back as they were, or A is no longer the status.
 *
 * The file that includes this one gives:
 *   STW_RD(a)       the byte of the program at a
 *   STW_FIXED(a)    1 when the code at a never changes (ROM)
 *   STW_STATUS(n)   1 when port n read is the status
 *   STW_REF(nn)     1 when the program may read the byte at nn
 * host/sgstattest.c runs it on code written for the purpose and on random
 * programs, whose answer the Z80 itself then checks.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#define STW_A  0x01
#define STW_C  0x02
#define STW_Z  0x04
#define STW_S  0x08
#define STW_P  0x10
#define STW_A7 0x20     // bit 7 of A (at the start it is the status' own, the frame's flag)
#define STW_AA (STW_A | STW_A7)
#define STW_F  (STW_C | STW_Z | STW_S | STW_P)
#define STW_MAX   200   // instructions looked at, all the ways together
#define STW_CALLS 4     // calls inside one another
#define STW_WAYS  8     // the other ways of conditional jumps, waiting
#define STW_SEEN  16    // places a way came to by a jump (a loop comes back to one)
#define STW_UP    6     // words taken off the stack before a return to the caller, at most
#define STW_NOPASS 0xFF // *pass: no way returns to the caller with the status
// the answer 0, at an instruction and for a reason (a test tool may give its own, to say them)
#ifndef STW_NO
#define STW_NO(at, why) return 0
#endif

typedef struct {
    uint16_t pc;
    uint16_t r[STW_CALLS];      // where the calls gone into return to (0 in those not in use)
    uint8_t b[STW_CALLS + 1];   // words pushed and not yet taken back: [rsp] by this routine, before it by its callers
    uint8_t t;                  // STW_*: what holds something of bits 0-6
    uint8_t rsp;                // how many calls
    uint8_t up;                 // words of the stack as it was at the start taken (returns, POPs), FFh: no longer known
} stw_way_t;
_Static_assert(sizeof(stw_way_t) == 2 + 3 * STW_CALLS + 1 + 3, "stw_way_t: no bytes between (two are compared whole)");

// an operation of the eight on A (y: ADD ADC SUB SBC AND XOR OR CP): with
// A itself, with a number n (imm), or with something not marked
static uint8_t stw_alu(uint8_t t, uint8_t y, uint8_t self, uint8_t imm, uint8_t n) {
    uint8_t a = t & STW_A, a7 = t & STW_A7, aa = t & STW_AA, c = t & STW_C;
    if (self) {
        switch (y) {
        case 2: case 5: return 0;                               // SUB A, XOR A: 0 and its flags
        case 7: return aa;                                      // CP A: the flags of "equal"
        case 4: case 6:                                         // AND A, OR A: S is bit 7, C is 0
            return aa ? aa | STW_Z | STW_P | (a7 ? STW_S : 0) : 0;
        case 0:                                                 // ADD A,A: C is bit 7; bit 7 goes out
            if (!aa) return 0;
            return (a ? STW_AA | STW_Z | STW_S : 0) | STW_P | (a7 ? STW_C : 0);
        case 1:                                                 // ADC A,A
            if (!aa && !c) return 0;
            return ((a || c) ? STW_AA | STW_Z | STW_S : 0) | STW_P | (a7 ? STW_C : 0);
        default: return c ? STW_AA | STW_F : 0;                 // SBC A,A: all of it from C
        }
    }
    if (y == 1 || y == 3)                                       // ADC, SBC: C goes in
        return (aa || c) ? STW_AA | STW_F : 0;
    if (!aa)
        return 0;                                               // (every flag is written)
    switch (y) {
    case 4:                                                     // AND: each bit with the other's; C is 0
        if (imm) {
            if (!(n & 0x7F)) a = 0;                             // (AND 80h: bit 7 alone is left)
            if (!(n & 0x80)) a7 = 0;
            aa = a | a7;
            if (!aa) return 0;
        }
        return aa | STW_Z | STW_P | (a7 ? STW_S : 0);
    case 5: case 6:                                             // XOR, OR: the same
        return aa | STW_Z | STW_P | (a7 ? STW_S : 0);
    case 7:
        if (imm && n == 0x80)                                   // CP 80h: C and S are bit 7's
            return aa | STW_Z | STW_P | (a7 ? STW_C | STW_S : 0);
        return aa | STW_F;
    default:
        return STW_AA | STW_F;                                  // ADD, SUB: every bit of the sum
    }
}

// 1: with the status in A at pc, nothing depends on its bits 0-6 - ever
// (*pass STW_NOPASS), or as far as the code's return to its caller, which
// has the status in A still, after *pass words taken off the stack
static uint8_t stw_dead(uint16_t pc0, uint8_t *pass) {
    stw_way_t todo[STW_WAYS], seen[STW_SEEN];
    uint8_t n_todo = 0, n_seen = 0, left = STW_MAX;
    uint8_t jumped = 0;         // the way came here by a jump, a call, a return, or is one that waited
    stw_way_t w;
    memset(&w, 0, sizeof w);
    w.pc = pc0; w.t = STW_A;
    *pass = STW_NOPASS;
    for (;;) {
        uint8_t fork = 0;       // 1: a conditional jump, 2: a call, 3: a return - both ways
        uint8_t go = 0;         // 1: jump to nn, 2: call nn, 3: return
        uint16_t nn = 0;
        if (!w.t)
            goto next_way;      // (nothing of it is left on this way)
        if (!left)
            STW_NO(w.pc, "too long to follow");
        if (!STW_FIXED(w.pc))
            STW_NO(w.pc, "code that can change");
        left--;
        if (jumped) {
            // (a loop has a jump in it: these are the places to know again)
            uint8_t k;
            jumped = 0;
            for (k = 0; k < n_seen; k++)
                if (seen[k].pc == w.pc && !memcmp(&seen[k], &w, sizeof w))
                    break;
            if (k < n_seen)
                goto next_way;  // (a way was here like this: what it finds, this one would)
            if (n_seen < STW_SEEN)
                seen[n_seen++] = w;
        }
        {
            uint16_t pc = w.pc, p = pc;
            uint8_t op = STW_RD(p), t = w.t, len = 1, ixy = 0, flag = 0;
            if (op == 0xDD || op == 0xFD) {
                uint8_t o2 = STW_RD((uint16_t) (p + 1));
                if (o2 == 0xCB) {
                    // (IX+d) rotated, shifted or a bit of it: the forms that also copy to a register are not known here
                    uint8_t o3 = STW_RD((uint16_t) (p + 3)), x3 = o3 >> 6, y3 = (o3 >> 3) & 7;
                    if ((o3 & 7) != 6)
                        STW_NO(pc, "an instruction not known here");
                    if (x3 == 1)
                        t &= ~(STW_Z | STW_S | STW_P);
                    else if (x3 == 0) {
                        if ((t & STW_C) && (y3 == 2 || y3 == 3))
                            STW_NO(pc, "the carry rotated into memory");
                        t &= ~STW_F;
                    }
                    w.pc = (uint16_t) (pc + 4); w.t = t;
                    continue;
                }
                if (o2 == 0xDD || o2 == 0xFD || o2 == 0xED || o2 == 0xE9)
                    STW_NO(pc, "JP (IX), or a prefix after a prefix");
                ixy = 1; p++; op = o2; len = 2;
            }
            if (op == 0xCB) {
                uint8_t o2 = STW_RD((uint16_t) (p + 1)), x2 = o2 >> 6, y2 = (o2 >> 3) & 7;
                if ((o2 & 7) == 7) {
                    if (x2 == 1) {                              // BIT b,A
                        uint8_t d = t & (y2 == 7 ? STW_A7 : STW_A);
                        t &= ~(STW_Z | STW_S | STW_P);
                        if (d)
                            t |= STW_Z | STW_S | STW_P;
                    } else if (x2 == 0) {                       // A rotated or shifted
                        uint8_t a = t & STW_A, a7 = t & STW_A7, c = t & STW_C;
                        if (a || a7 || (c && (y2 == 2 || y2 == 3)))
                            // (what goes out: bit 7 to the left, bit 0 to the right)
                            t = STW_AA | STW_Z | STW_S | STW_P | (((y2 & 1) ? a : a7) ? STW_C : 0);
                        else
                            t = 0;
                    }
                } else if (x2 == 1) {
                    t &= ~(STW_Z | STW_S | STW_P);
                } else if (x2 == 0) {
                    if ((t & STW_C) && (y2 == 2 || y2 == 3))
                        STW_NO(pc, "the carry rotated into a register");
                    t &= ~STW_F;
                }
                w.pc = (uint16_t) (pc + 2); w.t = t;
                continue;
            }
            if (op == 0xED) {
                uint8_t o2 = STW_RD((uint16_t) (p + 1)), x2 = o2 >> 6, y2 = (o2 >> 3) & 7, z2 = o2 & 7;
                len = 2;
                if (x2 == 1) {
                    switch (z2) {
                    case 0:                                     // IN r,(C)
                        t &= ~(STW_Z | STW_S | STW_P);
                        if (y2 == 7) t &= ~STW_AA;
                        break;
                    case 1:                                     // OUT (C),r
                        if (y2 == 7 && (t & STW_AA)) STW_NO(pc, "A written to a port");
                        break;
                    case 2:                                     // SBC HL,rr, ADC HL,rr
                        if (t & STW_C) STW_NO(pc, "the carry added to HL");
                        t &= ~STW_F;
                        break;
                    case 3:                                     // LD (nn),rr, LD rr,(nn)
                        len = 4;
                        if (o2 == 0x7B) {                       // LD SP,(nn)
                            if (w.rsp) STW_NO(pc, "SP written in a routine called");
                            w.up = 0xFF;
                        }
                        break;
                    case 4: t = (t & STW_AA) ? STW_AA | STW_F : 0; break;   // NEG
                    case 5: go = 3; break;                      // RETN, RETI
                    case 6: break;                              // IM n
                    default:
                        if (y2 < 2) {                           // LD I,A, LD R,A
                            if (t & STW_AA) STW_NO(pc, "A copied");
                        } else if (y2 < 4) {                    // LD A,I, LD A,R
                            t &= ~(STW_AA | STW_Z | STW_S | STW_P);
                        } else if (y2 < 6) {                    // RRD, RLD
                            if (t & STW_AA) STW_NO(pc, "A copied");
                            t &= ~(STW_Z | STW_S | STW_P);
                        }
                        break;
                    }
                } else if (x2 == 2 && z2 <= 3 && y2 >= 4) {
                    if (z2 == 0) {                              // LDI, LDD, LDIR, LDDR
                        t &= ~STW_P;
                    } else if (z2 == 1) {                       // CPI, CPD, CPIR, CPDR
                        if ((t & STW_AA) && y2 >= 6) STW_NO(pc, "A searched for");   // (how far the two that repeat go is A's)
                        if (t & STW_AA) t |= STW_Z | STW_S;
                        else t &= ~(STW_Z | STW_S);
                        t &= ~STW_P;
                    } else {                                    // INI ... OTDR
                        t &= ~(STW_Z | STW_S | STW_P);
                    }
                } else {
                    STW_NO(pc, "an instruction not known here");
                }
                goto done;
            }
            {
                uint8_t x = op >> 6, y = (op >> 3) & 7, z = op & 7;
                if (x == 0) {
                    switch (z) {
                    case 0:
                        if (y == 1) STW_NO(pc, "A copied");       // EX AF,AF'
                        if (y >= 2) {
                            len++;
                            nn = (uint16_t) (p + 2 + (int8_t) STW_RD((uint16_t) (p + 1)));
                            if (y == 3) go = 1;                 // JR e
                            else {
                                fork = 1;                       // DJNZ e, JR cc,e
                                if (y >= 4) flag = (y & 2) ? STW_C : STW_Z;
                            }
                        }
                        break;
                    case 1:
                        if (y & 1) t &= ~STW_C;                 // ADD HL,rr
                        else {                                  // LD rr,nn
                            len += 2;
                            if (y == 6) {                       // (LD SP,nn)
                                if (w.rsp) STW_NO(pc, "SP written in a routine called");
                                w.up = 0xFF;
                            }
                        }
                        break;
                    case 2:
                        if (y >= 4) {
                            len += 2;
                            nn = (uint16_t) (STW_RD((uint16_t) (p + 1)) | ((uint16_t) STW_RD((uint16_t) (p + 2)) << 8));
                        }
                        if (y == 0 || y == 2) {                 // LD (BC),A, LD (DE),A
                            if (t & STW_AA) STW_NO(pc, "A copied");
                        } else if (y == 1 || y == 3 || y == 7) {   // LD A,(BC), LD A,(DE), LD A,(nn)
                            t &= ~STW_AA;
                        } else if (y == 6) {                    // LD (nn),A
                            if ((t & STW_AA) && STW_REF(nn)) STW_NO(pc, "A stored where the program reads");
                        }
                        nn = 0;
                        break;
                    case 3:                                     // INC rr, DEC rr
                        if (y >= 6) {                           // (of SP)
                            if (w.rsp) STW_NO(pc, "SP written in a routine called");
                            w.up = 0xFF;
                        }
                        break;
                    case 4: case 5:                             // INC r, DEC r
                        if (y == 6 && ixy) len++;
                        if (y == 7 && (t & STW_AA)) t |= STW_AA | STW_Z | STW_S | STW_P;   // (the carry runs up to bit 7)
                        else t &= ~(STW_Z | STW_S | STW_P);
                        break;
                    case 6:                                     // LD r,n
                        len++;
                        if (y == 6 && ixy) len++;
                        if (y == 7) t &= ~STW_AA;
                        break;
                    default:
                        switch (y) {
                        case 0: case 1: case 2: case 3: {
                            // RLCA, RRCA, RLA, RRA: bit 7 (left) or bit 0 (right) to C and round, or the old
                            // C in; the others move one place - bit 6 into bit 7, bit 7 into bit 6
                            uint8_t a = t & STW_A, a7 = t & STW_A7, c = t & STW_C;
                            uint8_t in = (y & 2) ? c : ((y & 1) ? a : a7);      // what comes in at the end
                            uint8_t na, na7;
                            if (y & 1) { na = a || a7; na7 = in; }              // right: bit 7 gets it
                            else { na = a || in; na7 = a; }                     // left: bit 0 gets it
                            t &= ~(STW_AA | STW_C);
                            if (na) t |= STW_A;
                            if (na7) t |= STW_A7;
                            if ((y & 1) ? a : a7) t |= STW_C;
                            break;
                        }
                        case 4: STW_NO(pc, "DAA");
                        case 6: t &= ~STW_C; break;             // SCF
                        default: break;                         // CPL, CCF
                        }
                        break;
                    }
                } else if (x == 1) {
                    if (op != 0x76) {                           // (HALT: on, after the interrupt)
                        if (ixy && (y == 6 || z == 6)) len++;
                        if (z == 7 && y != 7) {                 // LD r,A, LD (HL),A
                            if (t & STW_AA) STW_NO(pc, "A copied");
                        } else if (y == 7 && z != 7) {          // LD A,r, LD A,(HL)
                            t &= ~STW_AA;
                        }
                    }
                } else if (x == 2) {
                    if (ixy && z == 6) len++;
                    t = stw_alu(t, y, z == 7, 0, 0);
                } else {
                    switch (z) {
                    case 0: fork = 3; flag = y >> 1; break;     // RET cc
                    case 1:
                        if (!(y & 1)) {                         // POP rr
                            if (w.b[w.rsp]) w.b[w.rsp]--;
                            else if (w.rsp) STW_NO(pc, "a routine called takes its return address");
                            else if (w.up != 0xFF) w.up++;      // (a word of the caller's)
                            if (y == 6) t = 0;                  // POP AF
                        } else if (y == 1) go = 3;              // RET
                        else if (y == 5) STW_NO(pc, "JP (HL)");
                        else if (y == 7) {                      // LD SP,HL
                            if (w.rsp) STW_NO(pc, "SP written in a routine called");
                            w.up = 0xFF;
                        }
                        break;                                  // (EXX)
                    case 2: fork = 1; flag = y >> 1; len += 2; break;   // JP cc,nn
                    case 3:
                        if (y == 0) { go = 1; len += 2; }       // JP nn
                        else if (y == 2) {                      // OUT (n),A
                            len++;
                            if (t & STW_AA) STW_NO(pc, "A written to a port");
                        } else if (y == 3) {                    // IN A,(n): another port, or the status again
                            len++;
                            t &= ~STW_AA;
                            if (STW_STATUS(STW_RD((uint16_t) (p + 1)))) t |= STW_A;
                        }
                        else if (y == 4 && !w.b[w.rsp]) {       // EX (SP),HL: the return address, or a word of the caller's
                            if (w.rsp) STW_NO(pc, "a routine called takes its return address");
                            w.up = 0xFF;
                        }
                        break;                                  // (EX DE,HL, DI, EI)
                    case 4: fork = 2; flag = y >> 1; len += 2; break;   // CALL cc,nn
                    case 5:
                        if (!(y & 1)) {
                            if (y == 6) STW_NO(pc, "A copied");       // PUSH AF
                            if (++w.b[w.rsp] == 16) STW_NO(pc, "too long to follow");
                        } else {
                            go = 2; len += 2;                   // CALL nn
                        }
                        break;
                    case 6:                                     // an operation with n
                        len++;
                        t = stw_alu(t, y, 0, 1, STW_RD((uint16_t) (p + 1)));
                        break;
                    default: go = 2; nn = (uint16_t) (y << 3); break;   // RST
                    }
                    if (z == 0 || z == 2 || z == 4) {
                        // (the conditions: NZ Z, NC C, PO PE, P M)
                        static const uint8_t cf[4] = { STW_Z, STW_C, STW_P, STW_S };
                        flag = cf[flag];
                    }
                    if ((z == 2 || z == 3 || z == 4 || z == 5) && len == 3 + ixy && !nn)
                        nn = (uint16_t) (STW_RD((uint16_t) (p + 1)) | ((uint16_t) STW_RD((uint16_t) (p + 2)) << 8));
                }
            }
done:
            if (fork) {
                // both ways: the one that goes on waits, this one jumps
                if (t & flag)
                    STW_NO(pc, "a jump on a flag made from it");
                if (n_todo == STW_WAYS)
                    STW_NO(pc, "too long to follow");
                todo[n_todo] = w;
                todo[n_todo].pc = (uint16_t) (pc + len);
                todo[n_todo].t = t;
                n_todo++;
                go = fork;
            }
            w.t = t;
            jumped = go;
            if (go == 1) {
                w.pc = nn;
            } else if (go == 2) {
                if (w.rsp == STW_CALLS)
                    STW_NO(pc, "too long to follow");
                w.r[w.rsp++] = (uint16_t) (pc + len);
                w.pc = nn;
            } else if (go == 3) {
                if (w.b[w.rsp])
                    STW_NO(pc, "a return to something pushed");
                if (w.rsp) {
                    w.pc = w.r[--w.rsp];
                    w.r[w.rsp] = 0;
                } else {
                    // (to the caller: t is not 0 here)
                    if (t != STW_A)
                        STW_NO(pc, "a return to the caller with a flag made from it");
                    if (w.up >= STW_UP || (*pass != STW_NOPASS && *pass != w.up))
                        STW_NO(pc, "a return to the caller that is not followed");
                    *pass = w.up;
                    goto next_way;
                }
            } else {
                w.pc = (uint16_t) (pc + len);
            }
            continue;
        }
next_way:
        if (!n_todo)
            return 1;
        w = todo[--n_todo];
        jumped = 1;
    }
}
