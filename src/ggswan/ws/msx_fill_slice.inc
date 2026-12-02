/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Optional bounded acceleration of C-BIOS v0.32 FILVRM inner loop:
 * 0271 D3 98   OUT (98h),A  11T
 * 0273 05      DEC B         4T
 * 0274 20 FB   JR NZ,0271   12T taken, 7T not taken.
 * No BIOS entry is replaced, no stack/return address is synthesized.
 * Only complete taken iterations, strictly before the next timing event.
 * The final iteration and its not-taken branch remain ordinary Z80 code.
 * Dirty flags are exact at 16-byte tile granularity (not a broad span).
 * Called outside a native block, using z80.cycles rather than drc_st.cycles.
 */
static uint8_t msx_fill_slice(void) {
    if (drc_msx_bios_own || (msx.ppi_a & 3u) != 0 ||
        msx.mapper == MSX_MAP_KONAMI_SCC || z80.pc != 0x0271u ||
        z80.halted || z80.ei_pending || (z80.irq && z80.iff1) ||
        z80_break || z80.cycles <= 54)
        return 0;
    if (z80_read(0x0271u) != 0xD3 || z80_read(0x0272u) != 0x98 ||
        z80_read(0x0273u) != 0x05 || z80_read(0x0274u) != 0x20 ||
        z80_read(0x0275u) != 0xFB)
        return 0;
    uint16_t k = (uint8_t)(z80.b - 1u); /* B=0 means 256 total */
    if (z80.cycles <= 6885) {
        uint16_t budget = (uint16_t)(z80.cycles - 1) / 27u;
        if (k > budget) k = budget;
    }
    if (k < 2) return 0;
    uint16_t va = gg.vdp.addr & 0x3FFFu;
    uint16_t rem = k;
#ifndef GGSWAN_HOST
    outportw(WS_CART_EXTBANK_RAM_PORT, MSX_BIOS_BANK);
#endif
    while (rem) {
        uint16_t n = 16u - (va & 15u); /* also splits at 3FFFh */
        if (n > rem) n = rem;
#ifdef GGSWAN_HOST
        uint8_t changed = msx_bulk_fill(gg_vram + va, z80.a, n);
#else
        uint8_t changed = msx_bulk_fill((uint16_t)(0xC000u + va), z80.a, n);
#endif
        if (changed) msx_hle_mark_dirty_range(va, (uint16_t)(va + n - 1u));
        va = (uint16_t)((va + n) & 0x3FFFu);
        rem -= n;
    }
#ifndef GGSWAN_HOST
    ws_ram_window_restore();
#endif
    gg.vdp.addr = va;
    gg.vdp.read_buffer = z80.a;
    gg.vdp.latch_full = 0;
    z80.b = (uint8_t)(z80.b - k);
    /* Flags of the final DEC B: preserve C; set S, X/Y, H, P/V, N, Z. */
    uint8_t b = z80.b;
    z80.f = (uint8_t)((z80.f & 1u) | (b & 0xA8u) | 2u |
        (b == 0 ? 0x40u : 0u) | ((b & 15u) == 15u ? 0x10u : 0u) |
        (b == 0x7Fu ? 4u : 0u));
    z80.r = (uint8_t)((z80.r & 0x80u) | ((z80.r + 3u * k) & 0x7Fu));
    z80.cycles -= (int32_t)(27u * k);
    return 1;
}
