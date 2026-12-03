/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef MSX_CACHE_H
#define MSX_CACHE_H
#include <stdint.h>
#include <string.h>
/* MegaROM cache: preserve Release 4 round-robin and pinning policy.
 * MSX_CACHE_SLOTS 8 KiB slots: 0-7 in MSX_CART_BANK (ROM1), and for a
 * MegaROM of over 128 KiB (which leaves the linear area 4000h-5FFFh
 * unused), 8-23 in the linear area's two banks (main.c
 * gg_platform_msx_bank8; R-Type's play copied a bank about every frame
 * with 8). */
#define MSX_CACHE_SLOTS 24
typedef struct {
    uint8_t tag[MSX_CACHE_SLOTS];
    uint8_t location[64]; /* 0 absent, 1..MSX_CACHE_SLOTS slot+1 */
    uint8_t next;
    uint8_t slots;        /* the slots in use: 8, or MSX_CACHE_SLOTS */
#ifdef MSX_CACHE_CLOCK
    uint32_t recent;
#endif
} msx_cache_t;
static inline void msx_cache_reset(msx_cache_t *c) {
    memset(c->tag, 0xFF, sizeof c->tag);
    memset(c->location, 0, sizeof c->location);
    c->next = 0;
    c->slots = 8;   /* (main.c msx_win_reset: more for a big MegaROM) */
#ifdef MSX_CACHE_CLOCK
    c->recent = 0;
#endif
}
static inline void msx_cache_note_hit(msx_cache_t *c, uint8_t slot) {
#ifdef MSX_CACHE_CLOCK
    c->recent |= (uint32_t)1u << slot;
#else
    (void)c; (void)slot;
#endif
}
static inline uint8_t msx_cache_lookup(const msx_cache_t *c, uint8_t bank) {
    return (uint8_t)(c->location[bank] - 1u);
}
/* The caller already replaced ids[page] with the requested bank. Protect
 * every other page, even when its cartridge slot is currently invisible. */
static inline uint8_t msx_cache_victim(msx_cache_t *c, const uint8_t ids[8], uint8_t page) {
    uint32_t pinned = 0;
    for (uint8_t p = 0; p < 8; ++p) {
        uint8_t b = ids[p];
        if (p != page && b < 64) {
            uint8_t loc = c->location[b];
            if (loc) pinned |= (uint32_t)1u << (loc - 1u);
        }
    }
    /* At most seven other pages can pin slots. Same victim as old RR. */
    uint8_t n = c->slots;
#ifdef MSX_CACHE_CLOCK
    /* Two passes suffice: clear second chances only on eligible slots. */
    for (uint8_t i = 0; i < 2 * n; ++i) {
#else
    for (uint8_t i = 0; i < n; ++i) {
#endif
        uint8_t s = c->next++;
        if (c->next >= n) c->next = 0;
        if (pinned & ((uint32_t)1u << s)) continue;
#ifdef MSX_CACHE_CLOCK
        if (c->recent & ((uint32_t)1u << s)) {
            c->recent &= ~((uint32_t)1u << s);
            continue;
        }
#endif
        return s;
    }
    return 0xFF; /* impossible for a valid page index and cache directory */
}
static inline void msx_cache_install(msx_cache_t *c, uint8_t slot, uint8_t bank) {
    uint8_t old = c->tag[slot];
    if (old < 64) c->location[old] = 0;
    c->tag[slot] = bank;
    c->location[bank] = (uint8_t)(slot + 1u);
    msx_cache_note_hit(c, slot);
}
#endif
