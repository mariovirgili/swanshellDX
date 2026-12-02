/* SPDX-License-Identifier: GPL-3.0-or-later */
/* R8: only known, non-mapping OUT (C),r ports. No VDP, SCC or other I/O.
 * r=6 (undocumented OUT (C),0) is intentionally excluded. */
#ifndef MSX_IO_FAST_H
#define MSX_IO_FAST_H
static inline int msx_known_out(int c, unsigned pre, unsigned op) {
    return pre == 0xED && (op & 0xC7u) == 0x41u && op != 0x71u &&
           (c == 0xA0 || c == 0xA1 || c == 0xAA);
}
/* LD r,n (except C and (HL)) leaves the constant C proof valid. */
static inline int msx_preserves_c_imm(unsigned pre, unsigned op) {
    return !pre && (op == 0x06 || op == 0x16 || op == 0x1E ||
                    op == 0x26 || op == 0x2E || op == 0x3E);
}
/* R10: unprefixed register-only instructions which cannot change C.
 * Exclude memory operands, HALT, stack and control-flow operations.
 * Caller also checks step/dyn/trace and instruction termination. */
static inline int msx_preserves_c_reg(unsigned pre, unsigned op) {
    if (pre) return 0;
    if (op >= 0x40 && op <= 0x7F) {
        unsigned dst = (op >> 3) & 7, src = op & 7;
        return dst != 1 && dst != 6 && src != 6;
    }
    if (op >= 0x80 && op <= 0xBF) return (op & 7) != 6;
    if (op < 0x40 && ((op & 7) == 4 || (op & 7) == 5)) {
        unsigned reg = (op >> 3) & 7;
        return reg != 1 && reg != 6;
    }
    return op == 0x11 || op == 0x21 || op == 0x13 || op == 0x1B ||
           op == 0x23 || op == 0x2B || op == 0xEB;
}
#endif
