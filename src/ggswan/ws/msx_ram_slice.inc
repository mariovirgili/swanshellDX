/* SPDX-License-Identifier: GPL-3.0-or-later */
/* MSX1 optional bounded LDIR/LDDR fast path. Only immutable code, true
 * RAM destination, one 8K page per operand, non-overlapping (or identical)
 * physical RAM ranges, or one-byte propagation fill. No mapper, I/O, SCC or VDP operations. The final
 * iteration remains the interpreter's. All state is committed outside DRC. */
#ifndef MSX_RAM_COPY_MIN
#define MSX_RAM_COPY_MIN 4u
#endif
#ifndef GGSWAN_HOST
static inline void msx_ram_copy_words(uint16_t src, uint16_t ss,
                                       uint16_t dst, uint16_t ds, uint16_t n) {
    __asm__ volatile (
        "pushw %%ds\n\t"
        "pushw %%es\n\t"
        "movw %%ax, %%ds\n\t"
        "movw %%dx, %%es\n\t"
        "cld\n\t"
        "shrw $1, %%cx\n\t"
        "rep movsw\n\t"
        "jnc 1f\n\t"
        "movsb\n"
        "1: popw %%es\n\t"
        "popw %%ds"
        : "+S" (src), "+D" (dst), "+c" (n)
        : "a" (ss), "d" (ds) : "cc", "memory"
    );
}
static inline void msx_ram_fill_words(uint16_t dst, uint16_t ds,
                                       uint8_t value, uint16_t n) {
    uint16_t word = (uint16_t)value | ((uint16_t)value << 8);
    __asm__ volatile (
        "pushw %%es\n\t"
        "movw %%dx, %%es\n\t"
        "cld\n\t"
        "shrw $1, %%cx\n\t"
        "rep stosw\n\t"
        "jnc 1f\n\t"
        "stosb\n"
        "1: popw %%es"
        : "+D" (dst), "+c" (n)
        : "a" (word), "d" (ds) : "cc", "memory"
    );
}
#endif
static inline uint8_t msx_ram_slice_slot(uint16_t a) {
    return (msx.ppi_a >> ((a >> 13) & 6u)) & 3u;
}
static uint8_t msx_ram_slice(void) {
    uint16_t pc = z80.pc;
    if (z80.cycles <= 21 || z80.halted || z80.ei_pending ||
        (z80.irq && z80.iff1) || z80_break ||
        msx.mapper == MSX_MAP_KONAMI_SCC || pc >= 0xC000u ||
        (pc & 0x1FFFu) == 0x1FFFu || msx_ram_slice_slot(pc) >= 2u)
        return 0;
    if (z80_read(pc) != 0xEDu) return 0;
    uint8_t op = z80_read(pc + 1u);
    if (op != 0xB0u && op != 0xB8u) return 0;
    uint8_t dec = op == 0xB8u;
    uint16_t hl = ((uint16_t)z80.h << 8) | z80.l;
    uint16_t de = ((uint16_t)z80.d << 8) | z80.e;
    uint16_t bc = ((uint16_t)z80.b << 8) | z80.c;
    if (msx_ram_slice_slot(de) != 3u) return 0;
    /* BC=0 represents 65536 iterations; do not accelerate the last one.
     * Bound arithmetic before converting the signed 32-bit budget to u16. */
    uint16_t k = (uint16_t)(bc - 1u);
    if (k > 256u) k = 256u;
    if (z80.cycles <= 5376) {
        uint16_t budget = (uint16_t)(z80.cycles - 1) / 21u;
        if (k > budget) k = budget;
    }
    uint16_t sh = dec ? (hl & 0x1FFFu) + 1u : 0x2000u - (hl & 0x1FFFu);
    uint16_t dh = dec ? (de & 0x1FFFu) + 1u : 0x2000u - (de & 0x1FFFu);
    if (k > sh) k = sh;
    if (k > dh) k = dh;
    if (!k || k < MSX_RAM_COPY_MIN) return 0;
    uint16_t src = dec ? (uint16_t)(hl - k + 1u) : hl;
    uint16_t dst = dec ? (uint16_t)(de - k + 1u) : de;
    uint16_t span;
    const uint8_t GGFAR *p = z80_read_span(src, &span);
    /* A single-byte open-bus span is not a contiguous buffer. */
    if (span < k) return 0;
    uint8_t src_ram = msx_ram_slice_slot(src) == 3u;
    uint8_t fill = 0;
    if (src_ram && src != dst) {
        uint16_t distance = src > dst ? src - dst : dst - src;
        if (distance < k) {
            /* Classic Z80 memset: each write becomes the next source byte.
             * With distance 1 in the propagation direction, all copied
             * bytes (including the last) equal the first byte read. */
            if (distance == 1u && ((!dec && dst > src) || (dec && dst < src)))
                fill = 1;
            else return 0;
        }
    }
    uint8_t last = p[fill ? (dec ? k - 1u : 0u) : (dec ? 0u : k - 1u)];
    if (!src_ram || src != dst) {
#ifdef GGSWAN_HOST
        uint8_t *d = dst >= 0xE000u ? gg_ram + (dst & 0x1FFFu) : msx_ram_lo + dst;
        if (fill) memset(d, last, k); else memcpy(d, p, k);
#else
        /* Segment table points into stable ROM0/ROM1 or the RAM window.
         * Use an explicit IRAM offset rather than the wrapped far segment
         * for the last Z80 page. Neither copy changes a hardware bank. */
        uint16_t ss = drc_st.segtab[src >> 13];
        uint16_t ds = dst >= 0xE000u ? 0u : 0x1000u;
        uint16_t so = src, doff = dst;
        if (src_ram && src >= 0xE000u) {
            ss = 0; so = (uint16_t)gg_ram + (src & 0x1FFFu);
        }
        if (!ds) doff = (uint16_t)gg_ram + (dst & 0x1FFFu);
        if (fill) msx_ram_fill_words(doff, ds, last, k);
        else msx_ram_copy_words(so, ss, doff, ds, k);
#endif
    }
    hl = dec ? (uint16_t)(hl - k) : (uint16_t)(hl + k);
    de = dec ? (uint16_t)(de - k) : (uint16_t)(de + k);
    bc = (uint16_t)(bc - k);
    z80.h = hl >> 8; z80.l = (uint8_t)hl;
    z80.d = de >> 8; z80.e = (uint8_t)de;
    z80.b = bc >> 8; z80.c = (uint8_t)bc;
    uint8_t sum = (uint8_t)(last + z80.a);
    /* Match upstream exec_ed LDI/LDD: S,Z,C preserved; H,N cleared;
     * PV=BC!=0 and undocumented X/Y from A+last. */
    z80.f = (uint8_t)((z80.f & 0xC1u) | (bc ? 4u : 0u) |
                      (sum & 8u) | ((sum & 2u) << 4));
    z80.r = (uint8_t)((z80.r & 0x80u) | ((z80.r + 2u * k) & 0x7Fu));
    z80.cycles -= (int32_t)(21u * k);
    return 1;
}
