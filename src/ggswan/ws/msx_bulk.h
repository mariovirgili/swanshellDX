/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef MSX_BULK_H
#define MSX_BULK_H
#include <stdint.h>
#include <string.h>
/* Nonzero n; caller splits at the 16 KiB VRAM wrap and maps VRAM bank.
 * src is a near buffer, never aliases VRAM. Return 1 if a byte changed.
 * No Z80 timing claims: this only accelerates the experimental HLE data path. */
#ifdef GGSWAN_HOST
static inline uint8_t msx_bulk_copy(uint8_t *dst, const uint8_t *src, uint16_t n) {
    if (!n || !memcmp(dst, src, n)) return 0;
    memcpy(dst, src, n); return 1;
}
static inline uint8_t msx_bulk_fill(uint8_t *dst, uint8_t val, uint16_t n) {
    uint16_t i = 0;
    while (i < n && dst[i] == val) ++i;
    if (i == n) return 0;
    memset(dst + i, val, n - i); return 1;
}
#elif defined(MSX_HLE_BULK_NATIVE) || defined(MSX_BIOS_FILL_SLICE) || defined(MSX_BIOS_COPY_SLICE)
static inline uint8_t msx_bulk_copy(uint16_t dst, const uint8_t *src, uint16_t n) {
    uint16_t changed, si = (uint16_t)src;
    if (!n) return 0;
    __asm__ volatile (
        "pushw %%es\n\t"
        "movw $0x1000, %%ax\n\t"
        "movw %%ax, %%es\n\t"
        "xorw %%ax, %%ax\n\t"
        "cld\n\t"
        "repe cmpsb\n\t"
        "je 1f\n\t"
        "incw %%ax\n\t"
        "decw %%si\n\t"
        "decw %%di\n\t"
        "incw %%cx\n\t"
        "shrw $1, %%cx\n\t"
        "rep movsw\n\t"
        "jnc 1f\n\t"
        "movsb\n"
        "1: popw %%es"
        : "=&a" (changed), "+S" (si), "+D" (dst), "+c" (n)
        : : "cc", "memory"
    );
    return (uint8_t)changed;
}
static inline uint8_t msx_bulk_fill(uint16_t dst, uint8_t val, uint16_t n) {
    uint16_t changed, word = (uint16_t)(val | ((uint16_t)val << 8));
    if (!n) return 0;
    __asm__ volatile (
        "pushw %%es\n\t"
        "movw $0x1000, %%dx\n\t"
        "movw %%dx, %%es\n\t"
        "xorw %%dx, %%dx\n\t"
        "cld\n\t"
        "repe scasb\n\t"
        "je 1f\n\t"
        "incw %%dx\n\t"
        "decw %%di\n\t"
        "incw %%cx\n\t"
        "shrw $1, %%cx\n\t"
        "rep stosw\n\t"
        "jnc 1f\n\t"
        "stosb\n"
        "1: popw %%es"
        : "=&d" (changed), "+D" (dst), "+c" (n)
        : "a" (word) : "cc", "memory"
    );
    return (uint8_t)changed;
}
#endif
#endif
