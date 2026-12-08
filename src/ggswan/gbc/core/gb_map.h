/**
 * gbcswan - where the Game Boy's memory is in the console's internal RAM.
 * Only #defines: included by the C files (gb.h) and the assembly ones.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * gbswan has one rule (GB-MEMORY-MAP.md): every Game Boy address from
 * 8000h up but the cartridge's RAM is GB_OFS lower in the internal RAM -
 * the video memory, the work RAM and its echo, the OAM, the I/O registers,
 * the high RAM, IE, the stack wherever it is. The recompiled code leans
 * on it in one instruction ([bx - 6000h], [bp - 6002h], [9Fnnh]). Here
 * the rule has names, with gbswan's values (patch 397); the Color's map
 * (GBCSWAN-PLAN-REVIEW.md, 2.A) changes them: the video memory leaves the
 * rule, the rest becomes +1000h.
 */
#ifndef GB_MAP_H
#define GB_MAP_H

#define GB_OFS      0x6000                  // the rule: internal RAM = Game Boy address - GB_OFS
#define GB_DW       ((-GB_OFS) & 0xFFFF)    // the same as a displacement word in emitted code
#define GB_VOFS     0x6000                  // the video memory's own (8000h-9FFFh)
#define GB_VRAM     (0x8000 - GB_VOFS)      // the video memory
#define GB_WRAM     (0xC000 - GB_OFS)       // the work RAM
#define GB_OAM      (0xFE00 - GB_OFS)       // the OAM
#define GB_IO(n)    (0xFF00 - GB_OFS + (n)) // an I/O register
#define GB_IOPAGE   ((0xFF00 - GB_OFS) >> 8)    // their page's high byte
#define GB_HRAM     (0xFF80 - GB_OFS)       // the high RAM
#define GB_IE       (0xFFFF - GB_OFS)       // IE

// libnile's disk buffer (512 bytes: a card sector read by general DMA,
// storage/nile_disk_read_inner.s). libnile links its own, weak, at 4000h -
// gbswan's screen 1, and the Color's tiles 0-15 - so gbcswan gives it a
// place of its own (gb_asm.s): the top of DRC_EBUF (8000h-8FFFh,
// gb_drc.c), free whenever no block is being made, and no file is read or
// written while one is. Not ST_BUF's 9000h-97FFh: both are in use while a
// state's file is.
#define GB_DISKBUF  0x8E00

// Out of the internal RAM (GBCSWAN-PLAN-REVIEW.md, 1.4; patch 399):
// - the picture's two lists of changes by line (294 entries of 16 bytes,
//   gb_video.c), in the linear area's segment D000h (PSRAM bank 7Dh):
//   the line interrupt reads them through DS, make_list writes them
//   through the RAM window (gbd_lin_open);
// - the state kept (gb_main.c), in PSRAM banks of their own, outside the
//   linear area, reached through the RAM window only (gbd_ps_*): the
//   internal RAM in the first, the cartridge's RAM and the mark (8000h)
//   in the second.
#define GB_LIST_SEG 0xD000
#define GB_LIST_A   0x0000
#define GB_LIST_B   0x1400
#define GB_ST_BANK  0x40
#define GB_ST_BANK2 0x41

#endif
