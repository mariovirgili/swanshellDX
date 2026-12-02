/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef MSX_LINK_FAST_H
#define MSX_LINK_FAST_H
/* The caller has mapped the source code bank in the RAM window. Exactly
 * the unguarded link_patch byte sequence, including its short-JG form.
 * p points at L (five reserved bytes), p[-2..-1] is the cycle JLE.
 * The previous inline-cache bank guard remains untouched. */
static inline void msx_ic_patch_mapped(uint8_t GGFAR *p, uint16_t seg,
                                      uint16_t link, uint16_t target_seg,
                                      uint16_t target) {
    if (target_seg == seg) {
        int16_t rel8 = (int16_t)(uint16_t)(target - link);
        if (p[-2] == 0x7E && rel8 >= -128 && rel8 <= 127) {
            p[-2] = 0x7F; p[-1] = (uint8_t)rel8;
            p[0] = 0xEB; p[1] = 3;
            return;
        }
        uint16_t rel = (uint16_t)(target - (uint16_t)(link + 3));
        p[0] = 0xE9; p[1] = (uint8_t)rel; p[2] = (uint8_t)(rel >> 8);
        p[3] = 0x90; p[4] = 0x90;
    } else {
        p[0] = 0xEA; p[1] = (uint8_t)target; p[2] = (uint8_t)(target >> 8);
        p[3] = (uint8_t)target_seg; p[4] = (uint8_t)(target_seg >> 8);
    }
}
/* L0 contains executable code until flush clears it. An L0-only hit can
 * shorten a translated block even if the hash-table entry was evicted. */
static inline uint8_t msx_known_l0(const uint16_t *e, uint16_t pc, uint8_t bank) {
    return e[0] == pc && (uint8_t)e[1] == bank && e[2] > 1 && !(e[2] & 1) && e[3] != 0;
}
/* Limit only ED run coalescing, never truncate an individual opcode. */
static inline uint8_t msx_clip_ed_run(uint16_t pc, uint8_t pre, uint8_t op,
                                      uint8_t len, uint8_t count) {
    if ((uint16_t)((pc & 0x1FFFu) + len) <= 0x2000u) return count;
    if (pre != 0xED || count < 2 || len != 2u * count) return 0;
    switch (op) {
        case 0xA0: case 0xA8: case 0xA2: case 0xAA: case 0xA3: case 0xAB:
            return (uint8_t)((0x2000u - (pc & 0x1FFFu)) >> 1);
        default: return 0;
    }
}
#endif
