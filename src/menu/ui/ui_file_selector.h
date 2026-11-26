/**
 * Copyright (c) 2024 Adrian Siekierka
 *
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

#ifndef __UI_FILE_SELECTOR_H__
#define __UI_FILE_SELECTOR_H__

#include <ws.h>
#include <nilefs.h>
#include "ui.h"
#include "ui_selector.h"
#include "../util/file.h"

#define FILE_SELECTOR_ENTRY_SHIFT 8
// The last 256-byte slot before the indexes (bank 6, 0xF300) is not used for
// entries: it keeps the folder to return to from Favorites/Recent, outside
// of the (nearly full) internal RAM.
#define FILE_SELECTOR_MAX_FILES 1523
#define FILE_SELECTOR_SCRATCH_SLOT 1523
#define FILE_SELECTOR_RAM_BANK_OFFSET 1
#define FILE_SELECTOR_INDEX_BANK 6
// volatile: these reads must stay after the bank switch that maps them
#define FILE_SELECTOR_INDEXES ((volatile uint16_t __far*) MK_FP(0x1000, 0xF410))

// The bank port writes are asm statements the compiler may move memory
// accesses across: without this barrier an entry could be read from the
// previously mapped bank (wrong file opened).
#define FILE_SELECTOR_MEMORY_BARRIER() __asm__ volatile ("" ::: "memory")

typedef struct {
    FILINFO fno;
    uint8_t extension_loc;
} file_selector_entry_t;

// (SwanShellDX: a pinned file, listed first; a bit of fattrib FatFs never sets)
#define FILE_SELECTOR_PINNED 0x80

#define FILE_SELECTOR_ENTRY_HAS_EXTENSION(entry) ((entry)->extension_loc != 255)
#define FILE_SELECTOR_ENTRY_GET_EXTENSION(entry) ((entry)->fno.fname + (entry)->extension_loc)

__attribute__((always_inline))
static inline bool ui_file_selector_fno_direct_same_bank(uint16_t a, uint16_t b) {
    return (a >> FILE_SELECTOR_ENTRY_SHIFT) == (b >> FILE_SELECTOR_ENTRY_SHIFT);
}

__attribute__((always_inline))
static inline file_selector_entry_t __far *ui_file_selector_open_fno_direct(uint16_t offset) {
    FILE_SELECTOR_MEMORY_BARRIER();
    // the listing lives in SRAM: make sure the RAM window is not mapped to PSRAM
    outportb(WS_CART_BANK_FLASH_PORT, WS_CART_BANK_FLASH_DISABLE);
    outportw(WS_CART_EXTBANK_RAM_PORT, FILE_SELECTOR_RAM_BANK_OFFSET + (offset >> FILE_SELECTOR_ENTRY_SHIFT));
    FILE_SELECTOR_MEMORY_BARRIER();
    return MK_FP(0x1000, offset << FILE_SELECTOR_ENTRY_SHIFT);
}

__attribute__((always_inline))
static inline file_selector_entry_t __far *ui_file_selector_open_fno_direct_nobank(uint16_t offset) {
    return MK_FP(0x1000, offset << FILE_SELECTOR_ENTRY_SHIFT);
}

__attribute__((always_inline))
static inline file_selector_entry_t __far *ui_file_selector_open_fno(uint16_t offset) {
    FILE_SELECTOR_MEMORY_BARRIER();
    outportb(WS_CART_BANK_FLASH_PORT, WS_CART_BANK_FLASH_DISABLE);
    outportw(WS_CART_EXTBANK_RAM_PORT, FILE_SELECTOR_INDEX_BANK);
    FILE_SELECTOR_MEMORY_BARRIER();
    uint16_t slot = FILE_SELECTOR_INDEXES[offset];
    return ui_file_selector_open_fno_direct(slot);
}

int ui_file_selector_get_file_icon_idx(const char __far *ext);
void ui_file_selector_draw_icon(uint16_t x, uint16_t y, uint16_t icon_idx, uint16_t style);

void ui_file_selector(void);
bool ui_file_selector_default_predicate(const FILINFO __far *fno, const char __far *ext);
int16_t ui_file_selector_scan_directory(const char *path, filinfo_predicate_t predicate, uint16_t *count);

/**
 * Tools > Scrape ROMs: scan the current directory and save the listing to
 * SWANSHELL.IDX, which the file selector then loads instead of scanning.
 */
int16_t ui_file_selector_scrape_directory(void);

/**
 * Remove SWANSHELL.IDX from the current directory (if present).
 */
int16_t ui_file_selector_remove_index(void);

// ui_file_selector_options.c
int ui_file_selector_actions_bfb(void);
// open_list: set to FAVORITES_LIST_* if the user chose to open a list, or
// to FILE_SELECTOR_OPTIONS_IMAGES for Images
#define FILE_SELECTOR_OPTIONS_IMAGES 0x80
bool ui_file_selector_options(const char __far *filename, uint8_t attrib, uint8_t *open_list);

// ui_file_selector_qsort.c
void ui_file_selector_qsort(size_t nmemb, int (*compar)(const file_selector_entry_t __far*, const file_selector_entry_t __far*, void*), void *userdata);

#endif /* __UI_FILE_SELECTOR_H__ */
