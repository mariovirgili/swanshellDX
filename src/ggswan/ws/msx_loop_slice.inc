/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Optional bounded CPU-only loops. No I/O, memory writes, slot changes,
 * SCC access or atomic BIOS HLE. The final iteration is left to Z80.
 * Exact flags relative to core/z80.c at the base commit. */
#ifndef MSX_LOOP_MIN
#define MSX_LOOP_MIN 4u
#endif
#ifndef MSX_SCAN_MIN
#define MSX_SCAN_MIN 4u
#endif
static inline uint8_t msx_loop_slot(uint16_t a) {
    return (msx.ppi_a >> ((a >> 13) & 6u)) & 3u;
}
static inline uint8_t msx_loop_ready(void) {
    return z80.cycles > 0 && !z80.halted && !z80.ei_pending &&
        !(z80.irq && z80.iff1) && !z80_break &&
        msx.mapper != MSX_MAP_KONAMI_SCC && z80.pc < 0xC000u &&
        msx_loop_slot(z80.pc) < 2u;
}
/* Leave at least one positive T-state: no crossing the next event. */
static inline uint16_t msx_loop_budget(uint16_t k, uint8_t step) {
    if (z80.cycles <= (int32_t)step * k) {
        if (z80.cycles <= 1) return 0;
        k = (uint16_t)(z80.cycles - 1) / step;
    }
    return k;
}
static inline void msx_loop_commit(uint16_t k, uint8_t step, uint8_t m1) {
    z80.r = (uint8_t)((z80.r & 0x80u) | ((z80.r + k * m1) & 0x7Fu));
    z80.cycles -= (int32_t)k * step;
}
#ifdef MSX_COUNT_LOOP_SLICE
/* Register-only loop patterns at the current PC. No speculative tracing.
 * DJNZ $; NOP/INC rr/DEC rr; DJNZ back (DE/HL only); INC/DEC r;
 * JR NZ or JP NZ back. No prefixed instructions or memory operands. */
static uint8_t msx_count_loop_slice(void) {
    if (z80.cycles <= 13 * (int32_t)MSX_LOOP_MIN || !msx_loop_ready()) return 0;
    uint16_t n;
    const uint8_t GGFAR *p = z80_read_span(z80.pc, &n);
    if (n < 2u) return 0;
    uint8_t op = p[0], step, m1, inc = 0, kind = 0;
    uint8_t *reg = &z80.b;
    if (op == 0x10u && p[1] == 0xFEu) { step = 13; m1 = 1; }
    else if (n >= 3u && p[1] == 0x10u && p[2] == 0xFDu &&
             (op == 0 || op == 0x13u || op == 0x1Bu || op == 0x23u || op == 0x2Bu)) {
        step = op ? 19 : 17; m1 = 2; kind = 1;
    } else {
        if ((op & 0xC6u) != 0x04u || ((op >> 3) & 7u) == 6u) return 0;
        if (n >= 3u && p[1] == 0x20u && p[2] == 0xFDu) step = 16;
        else if (n >= 4u && p[1] == 0xC2u &&
                 p[2] == (uint8_t)z80.pc && p[3] == (uint8_t)(z80.pc >> 8)) step = 14;
        else return 0;
        switch ((op >> 3) & 7u) {
            case 0: reg = &z80.b; break; case 1: reg = &z80.c; break;
            case 2: reg = &z80.d; break; case 3: reg = &z80.e; break;
            case 4: reg = &z80.h; break; case 5: reg = &z80.l; break;
            default: reg = &z80.a; break;
        }
        inc = !(op & 1u); kind = 2; m1 = 2;
    }
    uint8_t v = *reg;
    /* Zero means 256 turns. Leave the zero-producing turn to the core. */
    uint16_t k = inc ? (uint8_t)(0u - v - 1u) : (uint8_t)(v - 1u);
    k = msx_loop_budget(k, step);
    if (!k || k < MSX_LOOP_MIN) return 0;
    v = inc ? (uint8_t)(v + k) : (uint8_t)(v - k);
    *reg = v;
    if (kind == 2) {
        z80.f = (uint8_t)((z80.f & 1u) | (v & 0xA8u) | (v ? 0 : 0x40u) |
            (inc ? ((v & 15u) ? 0 : 0x10u) | (v == 0x80u ? 4u : 0) :
                   2u | ((v & 15u) == 15u ? 0x10u : 0) | (v == 0x7Fu ? 4u : 0)));
    } else if (kind == 1 && op) {
        uint8_t *hi = (op & 0x20u) ? &z80.h : &z80.d;
        uint8_t *lo = (op & 0x20u) ? &z80.l : &z80.e;
        uint16_t w = ((uint16_t)*hi << 8) | *lo;
        w = (op & 8u) ? (uint16_t)(w - k) : (uint16_t)(w + k);
        *hi = w >> 8; *lo = (uint8_t)w;
    }
    msx_loop_commit(k, step, m1);
    return 1;
}
#endif
#ifdef MSX_RAM_SCAN_SLICE
/* CPIR/CPDR: only nonmatching, nonfinal iterations. One 8K page,
 * no open-bus span, no write or mapping. Match/final turn stays Z80. */
static uint8_t msx_ram_scan_slice(void) {
    if (z80.cycles <= 21 * (int32_t)MSX_SCAN_MIN || !msx_loop_ready() ||
        (z80.pc & 0x1FFFu) == 0x1FFFu) return 0;
    if (z80_read(z80.pc) != 0xEDu) return 0;
    uint8_t op = z80_read(z80.pc + 1u);
    if (op != 0xB1u && op != 0xB9u) return 0;
    uint8_t dec = op == 0xB9u;
    uint16_t hl = ((uint16_t)z80.h << 8) | z80.l;
    uint16_t bc = ((uint16_t)z80.b << 8) | z80.c;
    uint16_t k = (uint16_t)(bc - 1u);
    if (k > 256u) k = 256u;
    uint16_t rem = dec ? (hl & 0x1FFFu) + 1u : 0x2000u - (hl & 0x1FFFu);
    if (k > rem) k = rem;
    k = msx_loop_budget(k, 21);
    if (!k || k < MSX_SCAN_MIN) return 0;
    uint16_t span, start = dec ? (uint16_t)(hl - k + 1u) : hl;
    const uint8_t GGFAR *p = z80_read_span(start, &span);
    if (span < k) return 0;
    uint16_t j = 0;
    uint8_t last = 0;
    while (j < k) {
        uint8_t v = p[dec ? k - j - 1u : j];
        if (v == z80.a) break;
        last = v; ++j;
    }
    if (!j || j < MSX_SCAN_MIN) return 0;
    hl = dec ? (uint16_t)(hl - j) : (uint16_t)(hl + j);
    bc = (uint16_t)(bc - j);
    z80.h = hl >> 8; z80.l = (uint8_t)hl;
    z80.b = bc >> 8; z80.c = (uint8_t)bc;
    uint8_t r = (uint8_t)(z80.a - last);
    uint8_t h = (z80.a ^ last ^ r) & 0x10u;
    uint8_t adjusted = (uint8_t)(r - (h ? 1u : 0u));
    z80.f = (uint8_t)((z80.f & 1u) | 2u | (r & 0x80u) | h | 4u |
                      (adjusted & 8u) | ((adjusted & 2u) << 4));
    msx_loop_commit(j, 21, 2);
    return 1;
}
#endif
