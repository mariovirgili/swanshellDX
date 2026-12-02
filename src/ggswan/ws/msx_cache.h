/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef MSX_CACHE_H
#define MSX_CACHE_H
#include <stdint.h>
#include <string.h>
/* MegaROM cache: preserve Release 4 round-robin and pinning policy. */
typedef struct {
    uint8_t tag[8];
    uint8_t location[64]; /* 0 absent, 1..8 slot+1 */
    uint8_t next;
#ifdef MSX_CACHE_CLOCK
    uint8_t recent;
#endif
} msx_cache_t;
static inline void msx_cache_reset(msx_cache_t *c) {
    memset(c->tag, 0xFF, sizeof c->tag);
    memset(c->location, 0, sizeof c->location);
    c->next = 0;
#ifdef MSX_CACHE_CLOCK
    c->recent = 0;
#endif
}
static inline void msx_cache_note_hit(msx_cache_t *c, uint8_t slot) {
#ifdef MSX_CACHE_CLOCK
    c->recent |= (uint8_t)(1u << slot);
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
    uint8_t pinned = 0;
    for (uint8_t p = 0; p < 8; ++p) {
        uint8_t b = ids[p];
        if (p != page && b < 64) {
            uint8_t loc = c->location[b];
            if (loc) pinned |= (uint8_t)(1u << (loc - 1u));
        }
    }
    /* At most seven other pages can pin slots. Same victim as old RR. */
#ifdef MSX_CACHE_CLOCK
    /* Two passes suffice: clear second chances only on eligible slots. */
    for (uint8_t i = 0; i < 16; ++i) {
#else
    for (uint8_t i = 0; i < 8; ++i) {
#endif
        uint8_t s = c->next++ & 7u;
        if (pinned & (1u << s)) continue;
#ifdef MSX_CACHE_CLOCK
        if (c->recent & (1u << s)) {
            c->recent &= (uint8_t)~(1u << s);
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
