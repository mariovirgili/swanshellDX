/* SPDX-License-Identifier: GPL-3.0-or-later */
/* C-BIOS v0.32 LDIRMV: 0286 ED A2 C2 86 02 (INI; JP NZ,0286).
 * LDIRVM: 029C ED A3 C2 9C 02 (OUTI; JP NZ,029C).
 * 26 T per taken iteration, 3 M1 fetches. Leave final iteration to Z80.
 * Match the upstream interpreter's intentionally simplified block I/O flags,
 * not a claim of silicon-accurate undocumented Z80 flags.
 * Only built-in BIOS; no SCC; no event crossed; no mapper writes.
 * Call outside generated code. OUTI stages before selecting the VRAM bank.
 */
#ifndef MSX_COPY_MIN
#define MSX_COPY_MIN 4u
#endif
#ifndef GGSWAN_HOST
/* VRAM reads use the fixed ROM0 window (2000h:C000h), RAM writes use
 * RAM bank 2 or IRAM. Both segments are restored before returning to C. */
static inline void msx_copy_vram_to_ram(uint16_t dst, uint16_t dst_seg,
                                        uint16_t src, uint16_t n) {
    if (!n) return;
    __asm__ volatile (
        "pushw %%ds\n\t"
        "pushw %%es\n\t"
        "movw %%ax, %%es\n\t"
        "movw $0x2000, %%ax\n\t"
        "movw %%ax, %%ds\n\t"
        "cld\n\t"
        "shrw $1, %%cx\n\t"
        "rep movsw\n\t"
        "jnc 1f\n\t"
        "movsb\n"
        "1: popw %%es\n\t"
        "popw %%ds"
        : "+a" (dst_seg), "+S" (src), "+D" (dst), "+c" (n)
        : : "cc", "memory"
    );
}
#endif
static uint8_t msx_copy_slice(void) {
    uint16_t pc = z80.pc;
    uint8_t input = pc == 0x0286u;
    if ((!input && pc != 0x029Cu) || drc_msx_bios_own ||
        (msx.ppi_a & 3u) || msx.mapper == MSX_MAP_KONAMI_SCC ||
        z80.c != 0x98u || z80.halted || z80.ei_pending ||
        (z80.irq && z80.iff1) || z80_break || z80.cycles <= 26)
        return 0;
    if (z80_read(pc) != 0xED || z80_read(pc+1u) != (input ? 0xA2 : 0xA3) ||
        z80_read(pc+2u) != 0xC2 || z80_read(pc+3u) != (uint8_t)pc ||
        z80_read(pc+4u) != (uint8_t)(pc >> 8)) return 0;
    uint16_t k = (uint8_t)(z80.b - 1u);
    if (z80.cycles <= 6630) {
        uint16_t budget = (uint16_t)(z80.cycles - 1) / 26u;
        if (k > budget) k = budget;
    }
    uint16_t hl = ((uint16_t)z80.h << 8) | z80.l;
    uint16_t span = 0x2000u - (hl & 0x1FFFu);
    if (k > span) k = span;
    if (!k || k < MSX_COPY_MIN) return 0;
    uint16_t va = gg.vdp.addr & 0x3FFFu;
    uint8_t last = 0;
    if (input) {
        /* Only genuine RAM: never bypass cart mapper writes. Cap at 8K
         * boundary to keep one destination pointer valid, incl. E000h. */
        if (((msx.ppi_a >> ((hl >> 13) & 6u)) & 3u) != 3u) return 0;
        uint8_t GGFAR *dst = hl >= 0xE000u ? (uint8_t GGFAR *)gg_ram + (hl & 0x1FFFu)
                                             : msx_ram_lo + hl;
        /* TMS9918A VRAM has no deferred writes; ROM0 is the stable read
         * window on WS while the RAM window remains MSX_RAM_BANK. */
        dst[0] = gg.vdp.read_buffer;
        last = k == 1u ? gg.vdp.read_buffer : gg_vram[(va + k - 2u) & 0x3FFFu];
        gg.vdp.read_buffer = gg_vram[(va + k - 1u) & 0x3FFFu];
        /* The first byte comes from the old prefetch buffer; the rest
         * are contiguous VRAM, in at most two spans across 3FFFh. */
        for (uint16_t i = 1; i < k;) {
            uint16_t n = 0x4000u - va;
            if (n > k - i) n = k - i;
#ifdef GGSWAN_HOST
            memcpy(dst + i, gg_vram + va, n);
#else
            uint16_t off = hl >= 0xE000u ? (uint16_t)gg_ram + (hl & 0x1FFFu) : hl;
            msx_copy_vram_to_ram((uint16_t)(off + i), hl >= 0xE000u ? 0 : 0x1000u,
                                 (uint16_t)(0xC000u + va), n);
#endif
            va = (uint16_t)((va + n) & 0x3FFFu);
            i += n;
        }
        va = (uint16_t)((va + 1u) & 0x3FFFu);
    } else {
        const uint8_t GGFAR *src = z80_read_span(hl, &span);
        if (k > span) k = span;
        if (!k || k < MSX_COPY_MIN) return 0;
#ifdef GGSWAN_HOST
        uint8_t tmp[256];
#else
        uint8_t *tmp = (uint8_t *)IRAM(MSX_TMP_ADDR);
#endif
        /* The source may be low RAM in the same PSRAM window. Read all
         * source bytes before remapping; do not retain a far alias. */
        for (uint16_t i = 0; i < k; ++i) tmp[i] = src[i];
        last = tmp[k - 1u];
#ifndef GGSWAN_HOST
        outportw(WS_CART_EXTBANK_RAM_PORT, MSX_BIOS_BANK);
#endif
        for (uint16_t i = 0; i < k;) {
            uint16_t n = 16u - (va & 15u);
            if (n > k - i) n = k - i;
#ifdef GGSWAN_HOST
            uint8_t changed = msx_bulk_copy(gg_vram + va, tmp + i, n);
#else
            uint8_t changed = msx_bulk_copy((uint16_t)(0xC000u + va), tmp + i, n);
#endif
            if (changed) msx_hle_mark_dirty_range(va, (uint16_t)(va + n - 1u));
            va = (uint16_t)((va + n) & 0x3FFFu);
            i += n;
        }
#ifndef GGSWAN_HOST
        ws_ram_window_restore();
#endif
        gg.vdp.read_buffer = last;
    }
    hl += k;
    z80.h = (uint8_t)(hl >> 8); z80.l = (uint8_t)hl;
    z80.b = (uint8_t)(z80.b - k);
    gg.vdp.addr = va;
    gg.vdp.latch_full = 0;
    z80.f = (uint8_t)((z80.b & 0xA8u) | (z80.b ? 0u : 0x40u) | ((last & 0x80u) ? 2u : 0u));
    z80.r = (uint8_t)((z80.r & 0x80u) | ((z80.r + 3u * k) & 0x7Fu));
    z80.cycles -= (int32_t)(26u * k);
    return 1;
}
