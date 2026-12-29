/**
 * msxswan - MSX1 machine state (PPI 8255, primary slot mapper, AY-3-8910 PSG,
 * Konami SCC wavetable audio, MegaROM mappers, keyboard matrix).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef GGSWAN_MSX_H_
#define GGSWAN_MSX_H_

#include <stdint.h>
#include "gg.h"

/* Cartridge mapper types (also used as override values 1..5; 0 = AUTO) */
enum {
    MSX_MAP_NONE = 0,       // no cartridge (boots C-BIOS logo)
    MSX_MAP_PLAIN,          // plain 8/16/32/48/64 KiB ROM
    MSX_MAP_KONAMI,         // Konami 8K without SCC (6000/8000/A000)
    MSX_MAP_KONAMI_SCC,     // Konami 8K with SCC (5000/7000/9000/B000 + 9800h)
    MSX_MAP_ASCII8,         // ASCII 8K (6000/6800/7000/7800)
    MSX_MAP_ASCII16,        // ASCII 16K (6000/7000)
    MSX_MAP_RTYPE,          // IREM R-Type: 4000h-7FFFh the last 16 KiB bank, 8000h-BFFFh written at 7000h-7FFFh
};

#define MSX_KEY_ROWS 11

typedef struct {
    uint8_t ppi_a;          // port A8h: primary slot select (2 bits per 16 KiB page)
    uint8_t ppi_c;          // port AAh: keyboard row (0-3), cas/caps/click (4-7)
    uint8_t ppi_ctrl;       // port ABh: 8255 mode control
    uint8_t p3_ram;         // 1 when page 3 (C000h-FFFFh) is mapped to Slot 3 RAM
    uint8_t map_seq;        // incremented on every slot or MegaROM bank change

    uint8_t psg_idx;        // port A0h: latched AY-3-8910 register (0-15)
    uint8_t psg_reg[16];    // AY-3-8910 registers 0-15

    uint8_t key_row[MSX_KEY_ROWS];  // keyboard matrix (active low: FFh = released)

    uint8_t mapper;         // active MSX_MAP_*
    uint8_t mapper_override;// 0 = AUTO, 1..5 = force MSX_MAP_PLAIN..MSX_MAP_ASCII16
    uint8_t rom_banks8;     // cartridge size in 8 KiB banks (0..64)
    uint8_t plain_base;     // plain ROM starting 8 KiB page (0, 2, or 4)
    uint8_t bank[4];        // MegaROM active 8 KiB bank for 4000/6000/8000/A000h
    uint8_t cart_bank_id[8];// active 8 KiB bank id per Z80 8 KiB page (FFh = none)

    /* Konami SCC (K051649) state: mapped at 9800h-98FFh when bank[2] raw & 3Fh == 3Fh */
    uint8_t scc_enable;     // 1 when SCC registers are visible at 9800h-98FFh
    uint8_t scc_mask;       // 988Fh: channel enable bits 0..4
    uint8_t scc_wave_dirty; // bitmask of waveforms 0..3 modified since last WS upload
    uint8_t scc_vol[5];     // 988Ah-988Eh: 4-bit channel volumes (0..15)
    uint16_t scc_freq[5];   // 9880h-9889h: 12-bit period dividers (0..4095)
    uint8_t scc_wave[4][32];// 9800h-987Fh: 4 x 32-byte signed 8-bit waveforms (ch 4 shares wave 3)
} msx_t;

extern msx_t msx;
/// the 8 KiB pages whose cartridge bank cart_write changed (bits; a
/// slot change or a reset: all): drc_rt.c clears it before a helper
extern uint8_t msx_map_pages;
/// drc_dyn_pre (.dyn): page p8 shows bank8 of the cartridge for the time
/// (on = 1; 0 if it cannot: a cartridge of more than 128 KiB, whose
/// banks go through the cache), and as before again (on = 0)
uint8_t msx_dyn_map(uint8_t p8, uint8_t bank8, uint8_t on);
/// PSG R15 (the joystick port's select) written by the recompiled code
void msx_psg_r15_set(uint8_t v);
extern uint16_t msx_psg_revision; /* transient; not part of save state */

/*
 * Memory backing pointers set by the platform before gg_init():
 *   msx_bios_ptr : 48 KiB (0000h-7FFFh main BIOS, 8000h-BFFFh logo ROM or FFh)
 *   msx_ram_lo   : 56 KiB (0000h-DFFFh of Slot 3 RAM; E000h-FFFFh is gg_ram)
 */
extern const uint8_t GGFAR *msx_bios_ptr;
extern uint8_t GGFAR *msx_ram_lo;

/* Active cartridge pointers for each 8 KiB Z80 page (NULL = open bus FFh) */
extern const uint8_t GGFAR *msx_cart_page[8];

/* Platform callbacks */
const uint8_t GGFAR *gg_platform_msx_bank8(uint8_t page8, uint8_t bank8);
void gg_platform_msx_map(void);
void gg_platform_msx_map_changed(uint8_t changed);
void gg_platform_msx_map_page(uint8_t page8);
void gg_platform_msx_psg(uint8_t reg, uint8_t val);
void gg_platform_msx_psg_frame(void);
void gg_platform_msx_scc_sync(void);
void gg_platform_msx_scc_reg(void);      // (an SCC register changed: as gg_platform_msx_scc_sync, or nothing with the SCC not heard)

/* Core MSX1 functions */
void msx_init(uint8_t rom_banks8);
void msx_reset(void);
void msx_set_mapper_override(uint8_t mode);
void msx_remap_after_load(void);
uint8_t msx_in(uint8_t port);
void msx_out(uint8_t port, uint8_t v);

/* Keyboard helpers (active low matrix) */
static inline void msx_keys_clear(void) {
    for (uint8_t i = 0; i < MSX_KEY_ROWS; i++)
        msx.key_row[i] = 0xFF;
}
static inline void msx_key_down(uint8_t row, uint8_t bit) {
    if (row < MSX_KEY_ROWS)
        msx.key_row[row] &= (uint8_t) ~(1u << (bit & 7));
}

#endif
