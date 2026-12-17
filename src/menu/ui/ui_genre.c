/**
 * swanshell is free software: you can redistribute it and/or modify it under
 * the terms of the GNU General Public License as published by the Free
 * Software Foundation, either version 3 of the License, or (at your option)
 * any later version.
 *
 * swanshell is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 * FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License for
 * more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with swanshell. If not, see <https://www.gnu.org/licenses/>.
 */

/* === The file browser's category filter (SwanShellDX: START + Y1) ===
 * Each game's category from /NILESWAN/GENRES.DB, found by its title
 * (tools/genre_db.py says how the file is made and laid out): the file
 * name without its extension and a leading number ("02. "), cut at the
 * first " (" or " [", its letters and digits in lower case, hashed with
 * FNV-1a; the hash's low 4 bits are the category's. */

#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <wonderful.h>
#include <ws.h>
#include <nilefs.h>
#include "lang.h"
#include "lang_gen.h"
#include "strings.h"
#include "ui/ui_file_selector.h"
#include "ui_genre.h"
#include "ui_popup_list.h"
#include "util/file.h"

DEFINE_STRING_LOCAL(s_genre_db, "/NILESWAN/GENRES.DB");

#define GENRE_SECTORS_MAX 76
static uint8_t genre_n;                     // the categories' count (0: no file)
static uint16_t genre_sectors;
static uint32_t genre_first[GENRE_SECTORS_MAX];
static char genre_names[GENRE_MAX][16];

uint8_t ui_genre_filter;                    // the category shown, 0 for all
uint8_t ui_genre_prev;                      // (the one before the choice: marked, kept if left with B)

static uint32_t genre_key(const char __far *name, uint8_t len) {
    uint8_t i = 0;
    // a leading number ("02. ")
    while (i < len && name[i] >= '0' && name[i] <= '9') i++;
    if (i && i < len && name[i] == '.') {
        i++;
        while (i < len && name[i] == ' ') i++;
    } else {
        i = 0;
    }
    uint32_t h = 0x811C9DC5UL;
    for (; i < len; i++) {
        char c = name[i];
        if (c == ' ' && i + 1 < len && (name[i + 1] == '(' || name[i + 1] == '[')) break;
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
            h ^= (uint8_t) c;
            h *= 0x01000193UL;
        }
    }
    return h & ~15UL;
}

// the category of the title with that key, 0 if none
static uint8_t genre_find(FIL *fp, uint32_t key) {
    // the sector: the last whose first key is not above it
    uint16_t lo = 0, hi = genre_sectors;
    while (hi - lo > 1) {
        uint16_t mid = (lo + hi) >> 1;
        if ((genre_first[mid] & ~15UL) <= key) lo = mid;
        else hi = mid;
    }
    // ... and in it (FatFs keeps the sector: the reads after the first are
    // from memory)
    uint32_t base = 512UL * (1 + lo);
    uint16_t a = 0, b = 128;
    while (a < b) {
        uint16_t mid = (a + b) >> 1;
        uint32_t v;
        unsigned int br;
        if (f_lseek(fp, base + mid * 4) != FR_OK || f_read(fp, &v, 4, &br) != FR_OK || br != 4)
            return 0;
        if ((v & ~15UL) == key) return (uint8_t) (v & 15);
        if ((v & ~15UL) < key) a = mid + 1;
        else b = mid;
    }
    return 0;
}

static bool genre_open(FIL *fp) {
    unsigned int br;
    uint8_t h[8];
    genre_n = 0;
    if (f_open_far(fp, s_genre_db, FA_READ | FA_OPEN_EXISTING) != FR_OK)
        return false;
    if (f_read(fp, h, 8, &br) != FR_OK || br != 8 || memcmp(h, "SGEN", 4) || h[4] != 1
            || !h[5] || h[5] > GENRE_MAX || !(h[6] | h[7]) || (h[6] | (h[7] << 8)) > GENRE_SECTORS_MAX) {
        f_close(fp);
        return false;
    }
    genre_sectors = h[6] | (h[7] << 8);
    if (f_read(fp, genre_names, h[5] * 16, &br) != FR_OK || br != h[5] * 16u
            || f_read(fp, genre_first, genre_sectors * 4, &br) != FR_OK || br != genre_sectors * 4u) {
        f_close(fp);
        return false;
    }
    for (uint8_t i = 0; i < h[5]; i++) genre_names[i][15] = 0;
    genre_n = h[5];
    return true;
}

bool genre_db_seen(void) {
    return genre_n != 0;
}

const char *ui_genre_name(uint8_t genre) {
    return genre && genre <= genre_n ? genre_names[genre - 1] : "";
}

// The listing's games by category: counts[c] for each (when counts is not
// NULL); with want, only that category's games kept in the listing, and
// the folders (the filter goes on inside them). Returns the listing's new count, or 0xFFFF without the
// file.
uint16_t ui_genre_scan(uint16_t count, uint8_t want, uint16_t *counts) {
    FIL fp;
    if (!genre_open(&fp))
        return 0xFFFF;
    if (counts) memset(counts, 0, (GENRE_MAX + 1) * sizeof(uint16_t));
    uint16_t kept = 0;
    for (uint16_t i = 0; i < count; i++) {
        FILE_SELECTOR_MEMORY_BARRIER();
        outportb(WS_CART_BANK_FLASH_PORT, WS_CART_BANK_FLASH_DISABLE);
        outportw(WS_CART_EXTBANK_RAM_PORT, FILE_SELECTOR_INDEX_BANK);
        FILE_SELECTOR_MEMORY_BARRIER();
        uint16_t slot = FILE_SELECTOR_INDEXES[i];
        file_selector_entry_t __far *fno = ui_file_selector_open_fno_direct(slot);
        uint8_t genre = 0;
        if (!(fno->fno.fattrib & AM_DIR)) {
            uint8_t len = FILE_SELECTOR_ENTRY_HAS_EXTENSION(fno) ? fno->extension_loc : strlen(fno->fno.fname);
            uint32_t key = genre_key(fno->fno.fname, len);
            genre = genre_find(&fp, key);
            if (counts) counts[genre]++;
        }
        if (want && (genre == want || (fno->fno.fattrib & AM_DIR))) {
            FILE_SELECTOR_MEMORY_BARRIER();
            outportw(WS_CART_EXTBANK_RAM_PORT, FILE_SELECTOR_INDEX_BANK);
            FILE_SELECTOR_MEMORY_BARRIER();
            FILE_SELECTOR_INDEXES[kept++] = slot;
        }
    }
    f_close(&fp);
    return want ? kept : count;
}

// The choice of a category, from those of the listing's games: the first
// option all of them, seven at a time with "More" for the rest. Returns
// the category, 0 for all, or 0xFF if left with B (or without the file).
uint8_t ui_genre_choose(uint16_t count) {
    uint16_t counts[GENRE_MAX + 1];
    if (ui_genre_scan(count, 0, counts) == 0xFFFF)
        return 0xFF;
    // the categories there are, the most games first
    uint8_t order[GENRE_MAX];
    uint8_t n = 0;
    for (uint8_t g = 1; g <= genre_n; g++)
        if (counts[g]) order[n++] = g;
    for (uint8_t i = 1; i < n; i++)
        for (uint8_t j = i; j > 0 && counts[order[j]] > counts[order[j - 1]]; j--) {
            uint8_t t = order[j]; order[j] = order[j - 1]; order[j - 1] = t;
        }
    char labels[UI_POPUP_LIST_MAX_OPTION_COUNT][24];
    uint8_t page = 0;
    while (true) {
        ui_popup_list_config_t lst = {0};
        uint8_t map[UI_POPUP_LIST_MAX_OPTION_COUNT];
        uint8_t k = 0;
        if (!page) {
            map[k] = 0;
            lst.option[k++] = lang_keys[LK_UI_GENRE_ALL];
        }
        uint8_t first = page ? (UI_POPUP_LIST_MAX_OPTION_COUNT - 2) + (page - 1) * (UI_POPUP_LIST_MAX_OPTION_COUNT - 1) : 0;
        uint8_t i = first;
        for (; i < n && k < UI_POPUP_LIST_MAX_OPTION_COUNT - 1; i++) {
            const char *name = ui_genre_name(order[i]);
            uint8_t l = 0;
            while (name[l] && l < 15) { labels[k][l] = name[l]; l++; }
            labels[k][l++] = ' ';
            labels[k][l++] = '(';
            uint16_t c = counts[order[i]];
            char digits[6];
            uint8_t d = 0;
            do { digits[d++] = '0' + c % 10; c /= 10; } while (c);
            while (d) labels[k][l++] = digits[--d];
            labels[k][l++] = ')';
            labels[k][l] = 0;
            map[k] = order[i];
            lst.option[k] = labels[k];
            k++;
        }
        if (i < n) {
            map[k] = 0xFE;
            lst.option[k++] = lang_keys[LK_UI_GENRE_MORE];
        }
        // (the ">": the category shown now, or all)
        for (uint8_t m = 0; m < k; m++)
            if (map[m] == ui_genre_prev) lst.marked = m + 1;
        int16_t r = ui_popup_list(&lst);
        ui_popup_list_clear(&lst);
        if (r < 0 || r >= k) {
            if (page) { page--; continue; }
            return 0xFF;
        }
        if (map[r] == 0xFE) { page++; continue; }
        return map[r];
    }
}
