/**
 * msxswan - MSX1 machine implementation (PPI 8255, primary slots, MegaROM
 * mappers, Konami SCC wavetable sound chip, AY-3-8910 PSG + joystick 1).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifdef GGSWAN_MSX

#include <string.h>
#include "msx.h"
#include "z80.h"

msx_t msx;
uint16_t msx_psg_revision;
const uint8_t GGFAR *msx_bios_ptr;
uint8_t GGFAR *msx_ram_lo;
const uint8_t GGFAR *msx_cart_page[8];
static const uint8_t GGFAR *msx_rd_page[8];

static const uint8_t ay_mask[16] = {
    0xFF, 0x0F, 0xFF, 0x0F, 0xFF, 0x0F, 0x1F, 0xFF,
    0x1F, 0x1F, 0x1F, 0xFF, 0xFF, 0x0F, 0xFF, 0xFF
};

static inline uint8_t page_slot(uint16_t a) {
    return (msx.ppi_a >> ((a >> 13) & 6)) & 3;
}

static inline uint8_t scc_visible(uint16_t a) {
    return msx.scc_enable && (a & 0xF800u) == 0x9800u && page_slot(a) == 1;
}

/* Same modulo semantics for non-power-of-two images; no division on common ROM sizes. */
static inline uint8_t wrap_bank(uint16_t bank) {
    uint8_t n = msx.rom_banks8;
    if (!n) return 0;
    if (!(n & (n - 1u))) return (uint8_t) (bank & (n - 1u));
    return (uint8_t) (bank % n);
}

static void msx_rd_update_page(uint8_t p8) {
    uint8_t slot = (msx.ppi_a >> (p8 & 6)) & 3;
    switch (slot) {
    case 0:
        msx_rd_page[p8] = p8 < 6 ? msx_bios_ptr + ((uint16_t) p8 << 13) : 0;
        break;
    case 1:
        msx_rd_page[p8] = msx_cart_page[p8];
        break;
    case 3:
        msx_rd_page[p8] = (p8 == 7) ? (const uint8_t GGFAR *) gg_ram
                                    : msx_ram_lo + ((uint16_t) p8 << 13);
        break;
    default:
        msx_rd_page[p8] = 0;
        break;
    }
}

static void msx_rd_update_all(void) {
    for (uint8_t p = 0; p < 8; p++)
        msx_rd_update_page(p);
}

static void cart_map_page(uint8_t p8, uint8_t bank8) {
    if (!msx.rom_banks8 || bank8 == 0xFF) {
        msx.cart_bank_id[p8] = 0xFF;
        msx_cart_page[p8] = 0;
        msx_rd_update_page(p8);
        return;
    }
    if (bank8 >= msx.rom_banks8) bank8 = wrap_bank(bank8);
    msx.cart_bank_id[p8] = bank8;
    msx_cart_page[p8] = gg_platform_msx_bank8(p8, bank8);
    msx_rd_update_page(p8);
}

static void cart_remap_all(void) {
    for (uint8_t p = 0; p < 8; p++) {
        msx.cart_bank_id[p] = 0xFF;
        msx_cart_page[p] = 0;
    }
    if (msx.mapper == MSX_MAP_NONE || !msx.rom_banks8)
        return;

    if (msx.mapper == MSX_MAP_PLAIN) {
        uint8_t base = msx.plain_base;
        if (msx.rom_banks8 == 1) {
            /* 8 KiB ROM: place at base (e.g. 4000h) and mirror in the second 8 KiB of the same 16 KiB page */
            cart_map_page(base, 0);
            if ((base + 1) < 8)
                cart_map_page(base + 1, 0);
        } else {
            for (uint8_t i = 0; i < msx.rom_banks8 && (base + i) < 8; i++)
                cart_map_page(base + i, i);
        }
        return;
    }

    /* MegaROMs map 4000h-BFFFh (pages 2..5) */
    for (uint8_t s = 0; s < 4; s++)
        cart_map_page(2 + s, msx.bank[s]);
}

/*
 * Auto-detect cartridge layout & MegaROM mapper.
 * Uses the standard MSX "AB" header check for <= 48 KiB ROMs, and opcode
 * scanning of LD (nn), A (0x32) in the first 16 KiB for MegaROMs (> 48 KiB).
 */
static void detect_mapper(void) {
    uint8_t nb = msx.rom_banks8;
    msx.plain_base = 2;
    if (nb == 0) {
        msx.mapper = MSX_MAP_NONE;
        return;
    }

    const uint8_t GGFAR *b0 = gg_platform_msx_bank8(2, 0);
    uint8_t ab0 = (b0[0] == 'A' && b0[1] == 'B');
    uint8_t ab4 = 0;
    if (nb >= 3) {
        const uint8_t GGFAR *b2 = gg_platform_msx_bank8(4, 2);
        ab4 = (b2[0] == 'A' && b2[1] == 'B');
    }

    if (nb <= 6) {
        msx.mapper = MSX_MAP_PLAIN;
        if (nb >= 5) {
            /* 40-48 KiB ROM: normally starts at 0000h if "AB" is at 4000h */
            msx.plain_base = ab4 ? 0 : (ab0 ? 2 : 0);
        } else if (nb >= 3) {
            /* 24-32 KiB ROM: normally 4000h-BFFFh; 0000h-7FFFh if header is at 4000h */
            msx.plain_base = (!ab0 && ab4) ? 0 : 2;
        } else {
            /* 8-16 KiB ROM: check init pointer to distinguish 4000h vs 8000h */
            uint16_t init = ab0 ? (uint16_t) (b0[2] | ((uint16_t) b0[3] << 8)) : 0x4000;
            msx.plain_base = (init >= 0x8000 && init < 0xC000) ? 4 : 2;
        }
        return;
    }

    /* > 48 KiB: check if plain 64 KiB (0000h-FFFFh) with "AB" at 4000h and not at 0000h */
    if (nb == 8 && !ab0 && ab4) {
        msx.mapper = MSX_MAP_PLAIN;
        msx.plain_base = 0;
        return;
    }

    /* IREM R-Type (384 KiB): its "AB" header in the last 16 KiB bank, the
     * one 4000h-7FFFh always shows (8 KiB banks 2Eh-2Fh), not in the first */
    if (nb == 48 && !ab0) {
        const uint8_t GGFAR *h = gg_platform_msx_bank8(2, 0x2E);
        if (h[0] == 'A' && h[1] == 'B') {
            msx.mapper = MSX_MAP_RTYPE;
            return;
        }
    }

    /* MegaROM heuristic: scan first 16 KiB for LD (nn), A (0x32 lo hi) */
    uint16_t sc_konami = 0, sc_scc = 0, sc_ascii8 = 0, sc_ascii16 = 0;
    uint8_t tail0 = 0, tail1 = 0;
    for (uint8_t blk = 0; blk < 2; blk++) {
        const uint8_t GGFAR *p = gg_platform_msx_bank8(2 + blk, blk);
        // Score the two spanning triples after the ordinary ones in bank 1.
        uint16_t limit = blk ? 0x2000u : 0x1FFEu;
        if (!blk) {
            tail0 = p[0x1FFE];
            tail1 = p[0x1FFF];
        }
        for (uint16_t i = 0; i < limit; i++) {
            uint16_t nn;
            if (i < 0x1FFEu) {
                if (p[i] != 0x32)
                    continue;
                nn = (uint16_t) p[i + 1] | ((uint16_t) p[i + 2] << 8);
            } else if (i == 0x1FFEu) {
                if (tail0 != 0x32) continue;
                nn = (uint16_t) tail1 | ((uint16_t) p[0] << 8);
            } else {
                if (tail1 != 0x32) continue;
                nn = (uint16_t) p[0] | ((uint16_t) p[1] << 8);
            }
            switch (nn) {
            case 0x5000: case 0x9000: case 0xB000:
                sc_scc++;
                break;
            case 0x4000: case 0x8000: case 0xA000:
                sc_konami++;
                break;
            case 0x6800: case 0x7800:
                sc_ascii8++;
                break;
            case 0x6000:
                sc_konami++; sc_ascii8++; sc_ascii16++;
                break;
            case 0x7000:
                sc_scc++; sc_ascii8++; sc_ascii16++;
                break;
            case 0x77FF:
                sc_ascii16++;
                break;
            default:
                // (any address of the register's range: Penguin Adventure
                // writes 68FFh, 70FFh and 78FFh - ASCII8's; the exact ones
                // above only had it Konami's, its blue screen)
                if ((nn >= 0x6800 && nn < 0x7000) || (nn >= 0x7800 && nn < 0x8000))
                    sc_ascii8++;
                else if (nn > 0x7000 && nn < 0x7800 && nn != 0x77FF) {
                    sc_scc++; sc_ascii8++; sc_ascii16++;
                }
                break;
            }
        }
    }

    if (sc_scc && sc_scc >= sc_konami && sc_scc >= sc_ascii8 && sc_scc >= sc_ascii16) {
        msx.mapper = MSX_MAP_KONAMI_SCC;
    } else if (sc_ascii8 > sc_ascii16 && sc_ascii8 >= sc_konami) {
        msx.mapper = MSX_MAP_ASCII8;
    } else if (sc_ascii16 > sc_konami && sc_ascii16 >= sc_ascii8) {
        msx.mapper = MSX_MAP_ASCII16;
    } else {
        msx.mapper = MSX_MAP_KONAMI;
    }
}

static void apply_mapper(void) {
    if (msx.rom_banks8 > 8 &&
        (msx.mapper_override == MSX_MAP_KONAMI ||
         msx.mapper_override == MSX_MAP_KONAMI_SCC ||
         msx.mapper_override == MSX_MAP_ASCII8 ||
         msx.mapper_override == MSX_MAP_ASCII16)) {
        msx.plain_base = 2;
        msx.mapper = msx.mapper_override;
        return;
    }
    detect_mapper();
    if (msx.rom_banks8 && msx.mapper_override >= MSX_MAP_PLAIN && msx.mapper_override <= MSX_MAP_ASCII16) {
        msx.mapper = msx.mapper_override;
        if (msx.mapper == MSX_MAP_PLAIN && msx.rom_banks8 >= 8)
            msx.plain_base = 0;
    }
}

void msx_init(uint8_t rom_banks8) {
    msx.rom_banks8 = rom_banks8;
    apply_mapper();
}

void msx_set_mapper_override(uint8_t mode) {
    if (mode > MSX_MAP_ASCII16)
        mode = 0;
    msx.mapper_override = mode;
    apply_mapper();
    gg_reset();
}

void msx_remap_after_load(void) {
    /* Re-populate MegaROM cache pages from saved cart_bank_id[] (critical after reboot) */
    for (uint8_t p = 0; p < 8; p++) {
        uint8_t b = msx.cart_bank_id[p];
        if (b != 0xFF && msx.rom_banks8) {
            b = wrap_bank(b);
            msx.cart_bank_id[p] = b;
            msx_cart_page[p] = gg_platform_msx_bank8(p, b);
        } else {
            msx_cart_page[p] = 0;
        }
    }
    msx.p3_ram = ((msx.ppi_a >> 6) == 3);
    msx.scc_wave_dirty = 0x0F;
    msx_rd_update_all();
    gg_platform_msx_map();
    gg_platform_msx_scc_sync();
}

uint8_t msx_map_pages;

void msx_reset(void) {
    msx.ppi_a = 0x00;       /* all 4 pages -> Slot 0 (C-BIOS) */
    msx.ppi_c = 0x00;
    msx.ppi_ctrl = 0x82;
    msx.p3_ram = 0;
    msx.map_seq++;
    msx_map_pages = 0xFF;
    msx.psg_idx = 0;
    memset(msx.psg_reg, 0, sizeof(msx.psg_reg));
    ++msx_psg_revision;
    msx.psg_reg[7] = 0xB8;  /* tones & noise muted, port A in, port B out */
    msx.psg_reg[15] = 0x8F;
    msx_keys_clear();

    /* Reset Konami SCC state */
    msx.scc_enable = 0;
    msx.scc_mask = 0;
    msx.scc_wave_dirty = 0x0F;
    memset(msx.scc_vol, 0, sizeof(msx.scc_vol));
    memset(msx.scc_freq, 0, sizeof(msx.scc_freq));
    memset(msx.scc_wave, 0, sizeof(msx.scc_wave));

    if (msx.mapper == MSX_MAP_RTYPE) {
        /* 4000h-7FFFh: 16 KiB bank 17h (8 KiB 2Eh-2Fh) for ever; 8000h-BFFFh: bank 0 */
        msx.bank[0] = 0x2E;
        msx.bank[1] = 0x2F;
        msx.bank[2] = 0;
        msx.bank[3] = 1;
    } else if (msx.mapper == MSX_MAP_ASCII8 || msx.mapper == MSX_MAP_ASCII16) {
        msx.bank[0] = 0;
        msx.bank[1] = (msx.mapper == MSX_MAP_ASCII16) ? 1 : 0;
        msx.bank[2] = 0;
        msx.bank[3] = (msx.mapper == MSX_MAP_ASCII16) ? 1 : 0;
    } else {
        msx.bank[0] = 0;
        msx.bank[1] = 1;
        msx.bank[2] = 2;
        msx.bank[3] = 3;
    }

    /* Clear 64 KiB RAM (low 56 KiB in msx_ram_lo, top 8 KiB in gg_ram) */
    if (msx_ram_lo) {
        for (uint16_t i = 0; i < 0xE000; i++)
            msx_ram_lo[i] = 0;
    }
    memset(gg_ram, 0, 0x2000);

    cart_remap_all();
    msx_rd_update_all();
    gg_platform_msx_map();
    gg_platform_msx_scc_sync();
}

/* === Z80 Memory Bus === */

uint8_t z80_read(uint16_t a) {
    if (scc_visible(a)) {
        uint8_t r = (uint8_t) a;
        if (r < 0x80u)
            return msx.scc_wave[r >> 5][r & 0x1Fu];
        return 0xFF;
    }
    const uint8_t GGFAR *p = msx_rd_page[a >> 13];
    return p ? p[a & 0x1FFF] : 0xFF;
}

const uint8_t GGFAR *z80_read_span(uint16_t a, uint16_t *len) {
    static const uint8_t ff = 0xFF;
    if (scc_visible(a)) {
        uint8_t r = (uint8_t) a;
        if (r < 0x80u) {
            *len = (uint16_t) (0x20u - (r & 0x1Fu));
            return &msx.scc_wave[r >> 5][r & 0x1Fu];
        }
        *len = 1;
        return &ff;
    }
    const uint8_t GGFAR *p = msx_rd_page[a >> 13];
    if (p) {
        *len = (uint16_t) (0x2000u - (a & 0x1FFFu));
        /* A span must not cross into the SCC overlay, even within one 8K page. */
        if (a >= 0x8000u && a < 0x9800u && scc_visible(0x9800u))
            *len = (uint16_t) (0x9800u - a);
        return p + (a & 0x1FFF);
    }
    *len = 1;
    return &ff;
}

static inline uint8_t scc_channel_audible(uint8_t ch) {
    return (msx.scc_mask & (1u << ch)) && msx.scc_vol[ch] && msx.scc_freq[ch] > 8u;
}

static void scc_write(uint16_t a, uint8_t v) {
    uint8_t r = (uint8_t) a;
    if (r < 0x80u) {
        uint8_t w = r >> 5;
        uint8_t idx = r & 0x1Fu;
        if (msx.scc_wave[w][idx] != v) {
            msx.scc_wave[w][idx] = v;
            msx.scc_wave_dirty |= (uint8_t) (1u << w);
            /* SCC channels 3 and 4 share waveform 3. Keep active writes immediate. */
            if (scc_channel_audible(w) || (w == 3 && scc_channel_audible(4)))
                gg_platform_msx_scc_sync();
        }
    } else if (r < 0x8Au) {
        uint8_t ch = (uint8_t) ((r - 0x80u) >> 1);
        uint16_t f = msx.scc_freq[ch];
        if (r & 1)
            f = (uint16_t) ((f & 0x00FFu) | (((uint16_t) (v & 0x0Fu)) << 8));
        else
            f = (uint16_t) ((f & 0x0F00u) | v);
        if (msx.scc_freq[ch] != f) {
            msx.scc_freq[ch] = f;
            gg_platform_msx_scc_sync();
        }
    } else if (r < 0x8Fu) {
        uint8_t ch = (uint8_t) (r - 0x8Au);
        uint8_t vol = v & 0x0Fu;
        if (msx.scc_vol[ch] != vol) {
            msx.scc_vol[ch] = vol;
            gg_platform_msx_scc_sync();
        }
    } else if (r == 0x8Fu) {
        uint8_t m = v & 0x1Fu;
        if (msx.scc_mask != m) {
            msx.scc_mask = m;
            gg_platform_msx_scc_sync();
        }
    }
}

static uint8_t dyn_ppi_a, dyn_bank_id;
void msx_psg_r15_set(uint8_t v) {
    if (msx.psg_reg[15] != v) {
        msx.psg_reg[15] = v;   /* (ay_mask[15]: FFh; no sound in it) */
        ++msx_psg_revision;
    }
}

uint8_t msx_dyn_map(uint8_t p8, uint8_t bank8, uint8_t on) {
    uint8_t sh = (uint8_t) (p8 & 6u);
    if (on) {
        if (!msx.rom_banks8 || msx.rom_banks8 > 16 || bank8 >= msx.rom_banks8 || p8 > 5)
            return 0;
        dyn_ppi_a = msx.ppi_a;
        dyn_bank_id = msx.cart_bank_id[p8];
        msx.ppi_a = (uint8_t) ((msx.ppi_a & ~(3u << sh)) | (1u << sh));   /* slot 1 */
        cart_map_page(p8, bank8);
    } else {
        msx.ppi_a = dyn_ppi_a;
        cart_map_page(p8, dyn_bank_id);
    }
    msx_rd_update_page(p8 ^ 1u);
    gg_platform_msx_map_page(p8);
    gg_platform_msx_map_page(p8 ^ 1u);
    return 1;
}

static void cart_write(uint16_t a, uint8_t v) {
    uint8_t p0 = 0xFF, p1 = 0xFF;
    if (!msx.rom_banks8) return;
    switch (msx.mapper) {
    case MSX_MAP_KONAMI:
        if (a >= 0x6000 && a < 0xC000) {
            uint8_t s = (uint8_t) ((a - 0x4000) >> 13); /* 1, 2, or 3 */
            uint8_t b = wrap_bank(v);
            if (msx.bank[s] != b) {
                msx.bank[s] = b;
                p0 = (uint8_t) (2u + s);
                cart_map_page(p0, b);
            }
        }
        break;
    case MSX_MAP_KONAMI_SCC:
        if (msx.scc_enable && a >= 0x9800 && a < 0xA000) {
            scc_write(a, v);
            return;
        }
        if ((a & 0x1800) == 0x1000 && a >= 0x5000 && a < 0xB800) {
            uint8_t s = (uint8_t) ((a - 0x5000) >> 13); /* 0..3 */
            if (s == 2) {
                /* Raw bank value bit-check BEFORE modulo: 0x3F enables SCC even on <= 256 KiB ROMs */
                uint8_t en = ((v & 0x3Fu) == 0x3Fu) ? 1 : 0;
                if (msx.scc_enable != en) {
                    msx.scc_enable = en;
                    msx.map_seq++;
                    msx_map_pages |= 1u << 4;   /* (9800h-9FFFh) */
                }
            }
            uint8_t b = wrap_bank(v);
            if (msx.bank[s] != b) {
                msx.bank[s] = b;
                p0 = (uint8_t) (2u + s);
                cart_map_page(p0, b);
            }
        }
        break;
    case MSX_MAP_ASCII8:
        if (a >= 0x6000 && a < 0x8000) {
            uint8_t s = (uint8_t) ((a >> 11) & 3); /* 6000/6800/7000/7800 */
            uint8_t b = wrap_bank(v);
            if (msx.bank[s] != b) {
                msx.bank[s] = b;
                p0 = (uint8_t) (2u + s);
                cart_map_page(p0, b);
            }
        }
        break;
    case MSX_MAP_ASCII16:
        if (a >= 0x6000 && a < 0x7800) {
            uint8_t pair = (a >= 0x7000) ? 2 : 0; /* 6000->4000h, 7000->8000h */
            uint8_t b0 = (uint8_t) (wrap_bank((uint16_t) v * 2u));
            uint8_t b1 = (uint8_t) (wrap_bank((uint16_t) b0 + 1u));
            if (msx.bank[pair] != b0 || msx.bank[pair + 1] != b1) {
                msx.bank[pair] = b0;
                msx.bank[pair + 1] = b1;
                p0 = (uint8_t) (2u + pair);
                p1 = (uint8_t) (3u + pair);
                cart_map_page(p0, b0);
                cart_map_page(p1, b1);
            }
        }
        break;
    case MSX_MAP_RTYPE:
        if (a >= 0x7000 && a < 0x8000) {
            /* 16 KiB bank: 5 bits, or 4 with bit 4 (0-0Fh, 10h-17h) */
            uint8_t k = (uint8_t) (v & ((v & 0x10u) ? 0x17u : 0x1Fu));
            uint8_t b0 = wrap_bank((uint16_t) k * 2u);
            uint8_t b1 = wrap_bank((uint16_t) k * 2u + 1u);
            if (msx.bank[2] != b0 || msx.bank[3] != b1) {
                msx.bank[2] = b0;
                msx.bank[3] = b1;
                p0 = 4;
                p1 = 5;
                cart_map_page(p0, b0);
                cart_map_page(p1, b1);
            }
        }
        break;
    default:
        break;
    }
    if (p0 != 0xFF) {
        msx.map_seq++;
        msx_map_pages |= (uint8_t) (1u << p0);
        if (p1 != 0xFF)
            msx_map_pages |= (uint8_t) (1u << p1);
        gg_platform_msx_map_page(p0);
        if (p1 != 0xFF)
            gg_platform_msx_map_page(p1);
    }
}

void z80_write(uint16_t a, uint8_t v) {
    uint8_t slot = page_slot(a);
    if (slot == 3) {
        if (a >= 0xE000)
            gg_ram[a & 0x1FFF] = v;
        else
            msx_ram_lo[a] = v;
    } else if (slot == 1 && msx.mapper >= MSX_MAP_KONAMI) {
        cart_write(a, v);
    }
}

/* === I/O Ports (PSG A0-A2h, PPI A8-ABh; VDP 98-99h is handled in gg.c) === */

uint8_t msx_in(uint8_t port) {
    switch (port) {
    case 0xA2: {
        uint8_t r = msx.psg_idx & 0x0F;
        if (r == 14) {
            /* Port A: Joystick 1 when R15 bit 6 == 0, else Joystick 2 (idle FFh) */
            if (msx.psg_reg[15] & 0x40)
                return 0xFF;
            uint8_t v = 0xFF;
            if (gg.keys & GG_KEY_UP)    v &= ~0x01;
            if (gg.keys & GG_KEY_DOWN)  v &= ~0x02;
            if (gg.keys & GG_KEY_LEFT)  v &= ~0x04;
            if (gg.keys & GG_KEY_RIGHT) v &= ~0x08;
            if (gg.keys & GG_KEY_1)     v &= ~0x10;
            if (gg.keys & GG_KEY_2)     v &= ~0x20;
            return v;
        }
        return msx.psg_reg[r];
    }
    case 0xA8:
        return msx.ppi_a;
    case 0xA9: {
        uint8_t row = msx.ppi_c & 0x0F;
        return row < MSX_KEY_ROWS ? msx.key_row[row] : 0xFF;
    }
    case 0xAA:
        return msx.ppi_c;
    default:
        return 0xFF;
    }
}

void msx_out(uint8_t port, uint8_t v) {
    switch (port) {
    case 0xA0:
        msx.psg_idx = v & 0x0F;
        break;
    case 0xA1: {
        uint8_t r = msx.psg_idx & 0x0F;
        if (r != 14) {
            uint8_t val = v & ay_mask[r];
            if (r == 13 || msx.psg_reg[r] != val) {
                msx.psg_reg[r] = val;
                ++msx_psg_revision;
                gg_platform_msx_psg(r, val);
            }
        }
        break;
    }
    case 0xA8:
        if (msx.ppi_a != v) {
            uint8_t changed = msx.ppi_a ^ v;
            msx.ppi_a = v;
            msx.p3_ram = ((v >> 6) == 3);
            msx.map_seq++;
            msx_map_pages = 0xFF;
            uint8_t slots = changed;
            for (uint8_t p = 0; p < 8 && slots; p += 2, slots >>= 2) {
                if (slots & 3u) {
                    msx_rd_update_page(p);
                    msx_rd_update_page(p + 1u);
                }
            }
            gg_platform_msx_map_changed(changed);
        }
        break;
    case 0xAA:
        msx.ppi_c = v;
        break;
    case 0xAB:
        if (!(v & 0x80)) {
            /* 8255 Port C bit set/reset */
            uint8_t bit = (uint8_t) (1u << ((v >> 1) & 7));
            if (v & 1)
                msx.ppi_c |= bit;
            else
                msx.ppi_c &= (uint8_t) ~bit;
        } else {
            msx.ppi_ctrl = v;
        }
        break;
    default:
        break;
    }
}

#endif
