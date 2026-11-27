/**
 * cvswan: C helpers for long ColecoVision BIOS entries (DRC_H_CV_HLE).
 * Short/high-frequency entries (TEST_SIGNAL, TIME_MGR, READ_REGISTER,
 * RAND_GEN) are emitted inline as V30MZ x86 in drc.c to avoid the ~280-cycle
 * drc_helper round-trip. Included by drc_rt.c.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

static inline uint8_t cv_rd(uint16_t a) {
    return (a & 0xE000u) == 0x6000u ? gg_ram[a & 0x03FFu] : z80_read(a);
}

// Fallback for entries delegated to C (future CV11b/c/d long routines).
static void cv_hle(uint16_t entry) {
    z80.pc = (uint16_t) (cv_rd((uint16_t) (entry + 1))
                         | (cv_rd((uint16_t) (entry + 2)) << 8));
    drc_st.cycles -= 10;
}
