/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Host-only MSX snapshot ABI v1. Include in drcsys.c, after machine headers.
 * Compare logical state, never pointers or native struct padding. This is
 * a diagnostic interface, not a savestate. No hardware/plugin footprint. */
#ifdef GGSWAN_MSX
#include <string.h>
extern void msx_host_ay_snapshot(uint8_t *out);
uint32_t sys_msx_snapshot(unsigned section, uint8_t *out, uint32_t capacity) {
    uint8_t b[128], *p = b;
#define U8(v) (*p++ = (uint8_t)(v))
#define U16(v) do { uint16_t x_ = (uint16_t)(v); U8(x_); U8(x_ >> 8); } while (0)
#define U32(v) do { uint32_t y_ = (uint32_t)(v); U16(y_); U16(y_ >> 16); } while (0)
#define BYTES(v) do { memcpy(p, (v), sizeof(v)); p += sizeof(v); } while (0)
    switch (section) {
    case 0: /* CPU (including all alternate registers and interrupt state) */
        U8(z80.a); U8(z80.f); U8(z80.b); U8(z80.c); U8(z80.d); U8(z80.e); U8(z80.h); U8(z80.l);
        U8(z80.a_); U8(z80.f_); U8(z80.b_); U8(z80.c_); U8(z80.d_); U8(z80.e_); U8(z80.h_); U8(z80.l_);
        U8(z80.ixl); U8(z80.ixh); U8(z80.iyl); U8(z80.iyh); U16(z80.sp); U16(z80.pc);
        U8(z80.i); U8(z80.r); U8(z80.iff1); U8(z80.iff2); U8(z80.im); U8(z80.halted); U8(z80.ei_pending); U8(z80.irq);
        break;
    case 1: /* physical RAM, irrespective of current primary slots */
        if (out && capacity >= 0x10000u) {
            memcpy(out, psram + (uint32_t)MSX_RAM_BANK * 65536u, 0xE000u);
            memcpy(out + 0xE000u, gg_ram, 0x2000u);
        }
        return 0x10000u;
    case 2: /* physical VRAM */
        if (out && capacity >= 0x4000u) memcpy(out, gg_vram, 0x4000u);
        return 0x4000u;
    case 3: /* VDP logical state */
        BYTES(gg.vdp.reg); U16(gg.vdp.addr); U8(gg.vdp.code); U8(gg.vdp.latch);
        U8(gg.vdp.latch_full); U8(gg.vdp.read_buffer); U8(gg.vdp.status);
        U8(gg.vdp.line_pending); U8(gg.vdp.line_counter); U8(gg.vdp.cram_latch);
        U16(gg.vdp.vcounter); U8(gg.vdp.vscroll_frame); U8(gg.vdp.reg1_frame);
        BYTES(gg.vdp.cram); break;
    case 4: /* PPI, AY registers, keyboard, logical mapper; no SCC */
        U8(msx.ppi_a); U8(msx.ppi_c); U8(msx.ppi_ctrl); U8(msx.p3_ram);
        U8(msx.psg_idx); BYTES(msx.psg_reg); BYTES(msx.key_row);
        U8(msx.mapper); U8(msx.mapper_override); U8(msx.rom_banks8); U8(msx.plain_base);
        BYTES(msx.bank); BYTES(msx.cart_bank_id); break;
    case 5: /* scheduling, kept separate for diagnosing timing divergences */
        U32(z80.cycles); U8(z80_break); U16(gg.vdp.started); U16(gg.vdp.line_pos);
        U32(gg.vdp.frame_given); U16(gg.vdp.irq_debt); U32(gg.frame); break;
    case 6: /* AY envelope phase (not raw WS sound ports) */
        msx_host_ay_snapshot(p); p += 5; break;
    default: return 0;
    }
    uint32_t n = (uint32_t)(p - b);
    if (out && capacity >= n) memcpy(out, b, n);
    return n;
#undef BYTES
#undef U32
#undef U16
#undef U8
}
unsigned sys_msx_mapper(void) { return msx.mapper; }
unsigned sys_msx_snapshot_version(void) { return 1; }
uint32_t sys_msx_cache_stat(unsigned i) {
#ifdef MSX_CACHE_PROFILE
    extern uint32_t msx_cache_hits, msx_cache_misses, msx_cache_evictions;
    switch (i) { case 0: return msx_cache_hits; case 1: return msx_cache_misses;
                 case 2: return msx_cache_evictions; default: break; }
#else
    (void)i;
#endif
    return UINT32_MAX;
}
#endif
