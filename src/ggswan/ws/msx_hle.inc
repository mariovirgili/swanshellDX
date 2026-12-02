/**
 * msxswan: native C HLE for high-impact C-BIOS v0.32 routines (DRC_H_MSX_HLE).
 *
 * Hooked entries (msx_hle_entry in drc.h, active only when Page 0 = Slot 0
 * C-BIOS and drc_msx_hle != 0 && !drc_msx_bios_own):
 *   004Ah RDVRM   - read single VRAM byte at HL into A
 *   004Dh WRTVRM  - write A to VRAM at HL
 *   0056h FILVRM  - fill BC bytes of VRAM at HL with A
 *   0059h LDIRMV  - copy BC bytes from VRAM HL to Z80 RAM DE
 *   005Ch LDIRVM  - copy BC bytes from Z80 HL to VRAM DE
 *   00D5h GTSTCK  - read joystick/cursor direction (0..8) into A
 *   00D8h GTTRIG  - read trigger button (00h/FFh) into A
 *   0141h SNSMAT  - read keyboard matrix row A into A
 *
 * EXPERIMENTAL: atomic execution, R/stack/IRQ timing and some exit states are
 * not equivalent to C-BIOS v0.32. Production builds do not enable these hooks.
 * Included by ws/drc_rt.c.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "msx_bulk.h"

#define MSX_BC()  ((uint16_t) (((uint16_t) z80.b << 8) | z80.c))
#define MSX_DE()  ((uint16_t) (((uint16_t) z80.d << 8) | z80.e))
#define MSX_HL()  ((uint16_t) (((uint16_t) z80.h << 8) | z80.l))
#define MSX_SET_BC(v) do { uint16_t _v = (v); z80.b = (uint8_t) (_v >> 8); z80.c = (uint8_t) _v; } while (0)
#define MSX_SET_DE(v) do { uint16_t _v = (v); z80.d = (uint8_t) (_v >> 8); z80.e = (uint8_t) _v; } while (0)
#define MSX_SET_HL(v) do { uint16_t _v = (v); z80.h = (uint8_t) (_v >> 8); z80.l = (uint8_t) _v; } while (0)

static inline uint8_t msx_hle_parity(uint8_t v) {
    v ^= v >> 4;
    v ^= v >> 2;
    v ^= v >> 1;
    return (v & 1) ? 0x00 : 0x04;
}

static inline uint8_t msx_hle_szp(uint8_t v) {
    return (uint8_t) ((v & 0xA8u) | (v ? 0u : 0x40u) | msx_hle_parity(v));
}

static inline void msx_hle_pop_ret(void) {
    uint16_t sp = z80.sp;
    uint16_t ret;
    if (msx.p3_ram && sp >= 0xE000u && sp < 0xFFFFu) {
        ret = (uint16_t) gg_ram[sp & 0x1FFFu] | ((uint16_t) gg_ram[(sp + 1u) & 0x1FFFu] << 8);
    } else {
        ret = (uint16_t) z80_read(sp) | ((uint16_t) z80_read((uint16_t) (sp + 1u)) << 8);
    }
    z80.sp = (uint16_t) (sp + 2u);
    z80.pc = ret;
}

static inline void msx_hle_mark_dirty_range(uint16_t va0, uint16_t va1) {
    uint16_t d0 = va0 >> 4;
    uint16_t d1 = va1 >> 4;
    uint8_t *dirty = (uint8_t *) IRAM(SG_DIRTY_ADDR);
    uint8_t *page = (uint8_t *) IRAM(SG_PAGE_ADDR);
    for (uint16_t d = d0; d <= d1; d++)
        dirty[d] = 1;
    uint8_t p0 = (uint8_t) (d0 >> 5);
    uint8_t p1 = (uint8_t) (d1 >> 5);
    for (uint8_t p = p0; p <= p1; p++)
        page[p] = 1;
    *(uint8_t *) IRAM(SG_ANY_ADDR) = 1;
}

static void msx_hle_vram_write_span(uint16_t va, const uint8_t *src, uint16_t len) {
    va &= 0x3FFFu;
    while (len) {
        uint16_t n = (uint16_t) (0x4000u - va);
        if (n > len) n = len;
#if defined(MSX_HLE_BULK_NATIVE) && defined(GGSWAN_HOST)
        if (msx_bulk_copy(gg_vram + va, src, n))
            msx_hle_mark_dirty_range(va, (uint16_t)(va + n - 1u));
#elif defined(MSX_HLE_BULK_NATIVE)
        outportw(WS_CART_EXTBANK_RAM_PORT, MSX_BIOS_BANK);
        uint8_t changed = msx_bulk_copy((uint16_t)(0xC000u + va), src, n);
        ws_ram_window_restore();
        if (changed) msx_hle_mark_dirty_range(va, (uint16_t)(va + n - 1u));
#elif defined(GGSWAN_HOST)
        uint16_t first = 0xFFFFu, last = 0;
        for (uint16_t i = 0; i < n; i++) {
            uint8_t b = src[i];
            if (gg_vram[va + i] != b) {
                gg_vram[va + i] = b;
                if (first == 0xFFFFu) first = (uint16_t) (va + i);
                last = (uint16_t) (va + i);
            }
        }
        if (first != 0xFFFFu)
            msx_hle_mark_dirty_range(first, last);
#else
        outportw(WS_CART_EXTBANK_RAM_PORT, MSX_BIOS_BANK);
        uint8_t __far *dst = MK_FP(0x1000, (uint16_t) (0xC000u + va));
        uint16_t first = 0xFFFFu, last = 0;
        for (uint16_t i = 0; i < n; i++) {
            uint8_t b = src[i];
            if (dst[i] != b) {
                dst[i] = b;
                if (first == 0xFFFFu) first = (uint16_t) (va + i);
                last = (uint16_t) (va + i);
            }
        }
        ws_ram_window_restore();
        if (first != 0xFFFFu)
            msx_hle_mark_dirty_range(first, last);
#endif
        src += n;
        va = (uint16_t) ((va + n) & 0x3FFFu);
        len -= n;
    }
}

static void msx_hle_vram_fill(uint16_t va, uint8_t val, uint32_t count) {
    va &= 0x3FFFu;
    uint16_t eff = (count >= 0x4000u) ? 0x4000u : (uint16_t) count;
    while (eff) {
        uint16_t n = (uint16_t) (0x4000u - va);
        if (n > eff) n = eff;
#if defined(MSX_HLE_BULK_NATIVE) && defined(GGSWAN_HOST)
        if (msx_bulk_fill(gg_vram + va, val, n))
            msx_hle_mark_dirty_range(va, (uint16_t)(va + n - 1u));
#elif defined(MSX_HLE_BULK_NATIVE)
        outportw(WS_CART_EXTBANK_RAM_PORT, MSX_BIOS_BANK);
        uint8_t changed = msx_bulk_fill((uint16_t)(0xC000u + va), val, n);
        ws_ram_window_restore();
        if (changed) msx_hle_mark_dirty_range(va, (uint16_t)(va + n - 1u));
#elif defined(GGSWAN_HOST)
        uint16_t first = 0xFFFFu, last = 0;
        for (uint16_t i = 0; i < n; i++) {
            if (gg_vram[va + i] != val) {
                gg_vram[va + i] = val;
                if (first == 0xFFFFu) first = (uint16_t) (va + i);
                last = (uint16_t) (va + i);
            }
        }
        if (first != 0xFFFFu)
            msx_hle_mark_dirty_range(first, last);
#else
        outportw(WS_CART_EXTBANK_RAM_PORT, MSX_BIOS_BANK);
        uint8_t __far *dst = MK_FP(0x1000, (uint16_t) (0xC000u + va));
        uint16_t first = 0xFFFFu, last = 0;
        for (uint16_t i = 0; i < n; i++) {
            if (dst[i] != val) {
                dst[i] = val;
                if (first == 0xFFFFu) first = (uint16_t) (va + i);
                last = (uint16_t) (va + i);
            }
        }
        ws_ram_window_restore();
        if (first != 0xFFFFu)
            msx_hle_mark_dirty_range(first, last);
#endif
        va = (uint16_t) ((va + n) & 0x3FFFu);
        eff -= n;
    }
}

static inline uint8_t msx_hle_vram_rd(uint16_t va) {
    return gg_vram[va & 0x3FFFu];
}

static inline void msx_hle_charge(uint32_t tstates) {
    if (tstates > 16384u)
        tstates = 16384u;
    drc_st.cycles -= (int16_t) tstates;
}

static void msx_hle(uint16_t entry) {
    static const uint8_t stck_kbd[16] = {
        0, 7, 1, 8, 5, 6, 0, 7, 3, 0, 2, 1, 4, 5, 3, 0
    };
    static const uint8_t stck_joy[16] = {
        0, 1, 5, 0, 7, 8, 6, 7, 3, 2, 4, 3, 0, 1, 5, 0
    };

    switch (entry) {
    case 0x004A: { /* RDVRM: A = VRAM[HL] */
        uint16_t va = MSX_HL() & 0x3FFFu;
        uint8_t b = msx_hle_vram_rd(va);
        z80.a = b;
        z80.f = (uint8_t) (msx_hle_szp((uint8_t) (va >> 8)) | 0x10u); /* AND FFh sets H */
        gg.vdp.read_buffer = msx_hle_vram_rd((uint16_t) (va + 1u));
        gg.vdp.addr = (uint16_t) ((va + 2u) & 0x3FFFu);
        gg.vdp.latch_full = 0;
        z80.iff1 = z80.iff2 = 1;
        msx_hle_pop_ret();
        msx_hle_charge(72u);
        return;
    }
    case 0x004D: { /* WRTVRM: VRAM[HL] = A */
        uint16_t va = MSX_HL() & 0x3FFFu;
        uint8_t b = z80.a;
        msx_hle_vram_write_span(va, &b, 1u);
        gg.vdp.addr = (uint16_t) ((va + 1u) & 0x3FFFu);
        gg.vdp.read_buffer = b;
        gg.vdp.latch_full = 0;
        z80.iff1 = z80.iff2 = 1;
        msx_hle_pop_ret();
        msx_hle_charge(93u);
        return;
    }
    case 0x0056: { /* FILVRM: fill BC bytes of VRAM[HL..] with A */
        uint32_t n = MSX_BC() ? (uint32_t) MSX_BC() : 65536ul;
        uint16_t va = MSX_HL() & 0x3FFFu;
        uint8_t val = z80.a;
        msx_hle_vram_fill(va, val, n);
        MSX_SET_BC(0);
        gg.vdp.addr = (uint16_t) ((va + n) & 0x3FFFu);
        gg.vdp.read_buffer = val;
        gg.vdp.latch_full = 0;
        z80.iff1 = z80.iff2 = 1;
        msx_hle_pop_ret();
        msx_hle_charge(100ul + n * 24ul);
        return;
    }
    case 0x0059: { /* LDIRMV: copy BC bytes from VRAM[HL..] to Z80[DE..] */
        uint32_t n = MSX_BC() ? (uint32_t) MSX_BC() : 65536ul;
        uint16_t va = MSX_HL() & 0x3FFFu;
        uint16_t dst = MSX_DE();
        uint8_t last = gg.vdp.read_buffer;
        for (uint32_t rem = n; rem; rem--) {
            last = msx_hle_vram_rd(va);
            z80_write(dst, last);
            va = (uint16_t) ((va + 1u) & 0x3FFFu);
            dst++;
        }
        MSX_SET_DE(dst);
        MSX_SET_BC(0);
        z80.a = 0;
        z80.f = 0x44u; /* OR A with A=0 -> Z|P */
        gg.vdp.read_buffer = msx_hle_vram_rd(va);
        gg.vdp.addr = (uint16_t) ((va + 1u) & 0x3FFFu);
        gg.vdp.latch_full = 0;
        z80.iff1 = z80.iff2 = 1;
        msx_hle_pop_ret();
        msx_hle_charge(115ul + n * 26ul);
        return;
    }
    case 0x005C: { /* LDIRVM: copy BC bytes from Z80[HL..] to VRAM[DE..] */
        uint32_t n = MSX_BC() ? (uint32_t) MSX_BC() : 65536ul;
        uint16_t src = MSX_HL();
        uint16_t va = MSX_DE() & 0x3FFFu;
        uint16_t orig_de = MSX_DE();
        uint8_t last = gg.vdp.read_buffer;
        uint8_t chunk[128];
        uint32_t rem = n;
        while (rem) {
            uint16_t slen = 0;
            const uint8_t GGFAR *sp = z80_read_span(src, &slen);
            uint16_t k = (rem < (uint32_t) sizeof(chunk)) ? (uint16_t) rem : (uint16_t) sizeof(chunk);
            if (k > slen) k = slen;
            for (uint16_t i = 0; i < k; i++)
                chunk[i] = sp[i];
            last = chunk[k - 1u];
            msx_hle_vram_write_span(va, chunk, k);
            src = (uint16_t) (src + k);
            va = (uint16_t) ((va + k) & 0x3FFFu);
            rem -= k;
        }
        /* Match C-BIOS v0.32 tail (02A4h: LD C,B; OR A; EX DE,HL; RET) */
        MSX_SET_HL(orig_de);
        MSX_SET_DE(src);
        MSX_SET_BC(0);
        z80.a = 0;
        z80.f = 0x44u;
        gg.vdp.addr = va;
        gg.vdp.read_buffer = last;
        gg.vdp.latch_full = 0;
        z80.iff1 = z80.iff2 = 1;
        msx_hle_pop_ret();
        msx_hle_charge(115ul + n * 26ul);
        return;
    }
    case 0x00D5: { /* GTSTCK: A=0 cursor, 1=joy1, 2=joy2 -> direction 0..8 */
        uint8_t id = z80.a;
        uint8_t dir = 0;
        if (id == 0) {
            msx.ppi_c = (uint8_t) ((msx.ppi_c & 0xF0u) | 8u);
            uint8_t bits = (uint8_t) ((~msx.key_row[8] >> 4) & 0x0Fu);
            MSX_SET_DE(bits); /* C-BIOS 16ECh uses DE as index without saving DE */
            dir = stck_kbd[bits];
        } else if (id == 1 || id == 2) {
            uint8_t r15 = (uint8_t) ((msx.psg_reg[15] & 0xBFu) | (id == 2 ? 0x40u : 0x00u));
            msx.psg_reg[15] = r15;
            msx.psg_idx = 14;
            uint8_t r14 = msx_in(0xA2);
            dir = stck_joy[(uint8_t) (~r14) & 0x0Fu];
        }
        z80.a = dir;
        z80.f = (uint8_t) (msx_hle_szp(dir) | 0x10u); /* AND A sets H */
        z80.iff1 = z80.iff2 = 1;
        msx_hle_pop_ret();
        msx_hle_charge(140u);
        return;
    }
    case 0x00D8: { /* GTTRIG: A=0 space, 1/3=joy1 A/B, 2/4=joy2 A/B -> 00h/FFh */
        uint8_t id = z80.a;
        uint8_t pressed = 0;
        if (id == 0) {
            msx.ppi_c = (uint8_t) ((msx.ppi_c & 0xF0u) | 8u);
            pressed = (msx.key_row[8] & 0x01u) == 0;
        } else if (id <= 4) {
            uint8_t r15 = (uint8_t) ((msx.psg_reg[15] & 0xBFu) | ((id & 1u) ? 0x00u : 0x40u));
            msx.psg_reg[15] = r15;
            msx.psg_idx = 14;
            uint8_t mask = (id <= 2) ? 0x10u : 0x20u;
            pressed = (msx_in(0xA2) & mask) == 0;
        }
        z80.a = pressed ? 0xFFu : 0x00u;
        z80.f = pressed ? 0x93u : 0x44u;
        z80.iff1 = z80.iff2 = 1;
        msx_hle_pop_ret();
        msx_hle_charge(140u);
        return;
    }
    case 0x0141: { /* SNSMAT: keyboard matrix row A -> A */
        uint8_t row = z80.a;
        z80.c = row;
        msx.ppi_c = (uint8_t) ((msx.ppi_c & 0xF0u) | row);
        z80.f = msx_hle_szp(msx.ppi_c);
        uint8_t r = msx.ppi_c & 0x0Fu;
        z80.a = (r < MSX_KEY_ROWS) ? msx.key_row[r] : 0xFFu;
        z80.iff1 = z80.iff2 = 1;
        msx_hle_pop_ret();
        msx_hle_charge(62u);
        return;
    }
    default:
        /* Fallback: jump to real C-BIOS body */
        z80.pc = (uint16_t) z80_read((uint16_t) (entry + 1u))
                 | ((uint16_t) z80_read((uint16_t) (entry + 2u)) << 8);
        drc_st.cycles -= 10;
        return;
    }
}
