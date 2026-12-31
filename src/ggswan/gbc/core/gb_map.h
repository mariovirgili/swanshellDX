/**
 * gbcswan - where everything is in the console's internal RAM.
 * Only #defines: included by the C files (gb.h) and the assembly ones.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The Color's map (GBCSWAN-PLAN-REVIEW.md, 2.A; patch 400). The WS in its
 * 4 bits a pixel mode: tiles 0-511 at 4000h-7FFFh, 512-1023 at
 * 8000h-BFFFh, 32 bytes a tile, a row [P0 P1 P2 P3]; color 0 clear in
 * every palette.
 *
 * gbswan's one rule stays for all of the Game Boy's memory from C000h
 * up (the work RAM and its echo, the OAM, the I/O registers, the high
 * RAM, IE, the stack wherever it is): the internal RAM is the Game Boy's
 * address - GB_OFS, now + 1000h (wrapping at 64 KiB): C000h-DFFFh at
 * D000h-EFFFh, FE00h-FFFFh at 0E00h-0FFFh. The recompiled code leans on
 * it in one instruction ([bx + 1000h], [bp + 0FFEh], [0Fnnh]).
 *
 * The video memory (8000h-9FFFh) has left the rule:
 * - a pattern's byte N (8000h + N, N < 1800h) is plane N & 1 of the 4 bpp
 *   tile N >> 4, row (N >> 1) & 7: GB_TILES + 2 N - (N & 1). Plane 2
 *   is 0; plane 3 is 0 for a DMG game and NOT (plane 0 OR plane 1) for a
 *   Color game, the solid layer (gb_video.c, gbv_solid_all; patch 423);
 * - the two maps (9800h, 9C00h) are kept only as WS map entries, screen
 *   2's (GB_MAP2, GB_MAP2B): the tile number's low byte is the Game Boy's
 *   byte, bit 8 is set for 0-127 when that map is shown with the patterns
 *   from 8800h (LCDC bit 4 clear: gbv_map88, by map), palette 4.
 */
#ifndef GB_MAP_H
#define GB_MAP_H

#define GB_OFS      (-0x1000)               // the rule: internal RAM = Game Boy address - GB_OFS (C000h up)
#define GB_DW       ((-GB_OFS) & 0xFFFF)    // the same as a displacement word in emitted code
#define GB_WRAM     ((0xC000 - GB_OFS) & 0xFFFF)    // the work RAM (8 KiB)
#define GB_OAM      ((0xFE00 - GB_OFS) & 0xFFFF)    // the OAM
#define GB_IO(n)    (((0xFF00 - GB_OFS) & 0xFFFF) + (n))    // an I/O register
#define GB_IOPAGE   (((0xFF00 - GB_OFS) >> 8) & 0xFF)       // their page's high byte
#define GB_HRAM     ((0xFF80 - GB_OFS) & 0xFFFF)    // the high RAM
#define GB_IE       ((0xFFFF - GB_OFS) & 0xFFFF)    // IE

// the picture
#define GB_SCR1     0x1000      // screen 1's map: the sides, the figures, the menu
#define GB_TEXTMAP  0x2000      // the text before the game (screen 2)
#define GB_SPR_SLOT GB_TEXTMAP  // 2000h-21FFh after the startup screen, from gbv_reset
#define GB_MAP2     0x1800      // screen 2's map for 9800h
#define GB_MAP2B    0x2800      // ... for 9C00h (GB_MAP2 + 1000h)
#define GB_SPR_TABLE 0x3800     // the WS sprite table (128 sprites)
// the maps' entries a DMA wrote, shown together (gb_video.c, gbv_mp_at):
// 56 blocks of 8 entries in 2400h-277Fh, by place the block (map * 128
// + entry / 8) and the banks that wrote it (bits 0, 1) in 2780h-27EFh
// (all free after the startup screen), and by block a bit, set while it
// waits, in 3F30h-3F4Fh
#define GB_MPEND    0x2400
#define GB_MPEND_N  56
#define GB_MP_BLK   0x2780
#define GB_MP_MASK  0x27B8
#define GB_MP_BITS  0x3F30
#define GB_SPR_FRONT 0x27F0     // 10 bytes: the copies' places the table the WS shows uses (gb_video.c sprites)
#define GB_SPR_HASH 0x3F50      // 78 bytes: by copy's place its pattern's hash, FFh not known (gb_video.c sprites)
#define GB_SPR_LATE 0x3FA0      // 32 bytes: the copies' places to write at the WS's vertical blank (gb_video.c sprites)
#define GB_SPR_LATE_N 32
#define GB_SPR_TABLE2 0x2200    // the second one (gb_video.c: one shown, one made; 2200h-23FFh after GB_SPR_SLOT, the startup text's place)
#define GB_TILES    0x4000      // WS tile 0 (4 bpp)
#define GB_TILE(n)  (GB_TILES + (n) * 32u)
#define GB_SOLID_TILE 384       // every pixel color 4 (the black sides: palette 1)
#define GB_CLEAR_TILE 385       // every pixel color 0
#define GB_FONT_TILE 386        // the font, 48 tiles (386-433): its color 0 made 4
#define GB_SPR_COPY 434         // the Color's sprites from video bank 1, copied (434-511)
#define GB_SPR_COPIES 78
#define GB_BASE_SCR1 0x02       // port 07h's nibbles: screen 1 at 1000h
#define GB_BASE_9800 0x30       // screen 2 at 1800h
#define GB_BASE_9C00 0x50       // screen 2 at 2800h

// the recompiler's tables (gb_drc.h, gb_drc.c)
#define GB_DRC_RC0  0x3000      // 256 places of 8 (the first ROM area's small table)
#define GB_DRC_HAS  0x3A00      // 512 bytes (1 KiB until patch 499: gb_drc.c, HAS_N)
// (patch 499) The Color's background-over-sprites bit (a map's attribute
// bit 7), which a WS map entry has no bit for: a bit an entry, 128 bytes a
// map - 9800h's at 3C00h, 9C00h's at 3D00h (an entry's offset >> 4 from
// GB_MAP2, as gb_drc_asm.s has it). gb_video.c, pri_sprites.
#define GB_BGPRI    0x3C00
// (patch 599) The sprites' copies whose place waits for the vertical
// blank's copy, a bit a place (gb_video.c, sprites: late), where
// gb_asm.s's gbv_spr_copies sees them: 10 bytes, in the half of
// GB_BGPRI's first 256 that the bits above do not use (they are at
// 3C00h-3C7Fh and 3D00h-3D7Fh).
#define GB_SPR_LBITS 0x3C80
// (patch 601) A DMA to the maps that was found to change nothing leaves a
// copy of the bytes it sent, by video bank: gbf_hw.c, gbc_dma. The copies
// are in the cartridge's SRAM, bank 0, its last 4 KiB (the cartridge's own
// RAM is 32 KiB at most, the work RAM's banks end at EFFFh): 2 KiB a
// video bank, the longest DMA there is. GB_DSH_OK, a byte a video bank
// after GB_SPR_LBITS: 1 while the maps still have what that copy says -
// for bank 1 the priority bits too (GB_BGPRI). Whatever writes a map's
// entry clears both (a word): gb_drc_asm.s (s_wrt's maps, mp_flush,
// s_map_row and s_map_col), gb_video.c (gbv_vram_put, the entries a DMA
// made wait, gbv_vram_clear), a state brought back. GB_DSH_HDR, after
// them: the copy's DMA - source, destination, length, a word each - by
// video bank.
#define GB_DSH_OK   0x3C8A
#define GB_DSH_HDR  0x3C8C
#define GB_DSH_OFF  0xF000
// (patch 602) ... and after them, as GB_SPR_LBITS, a bit a place of the
// sprites' copies: taken this frame by a tile that does not own it,
// which found its pattern there (gb_asm.s, gbv_spr_copies; gb_video.c,
// sprites) - the owner looks at the copy before it uses it.
#define GB_SPR_HBITS 0x3C98
// (patch 603) The numbering of the maps' entries (LCDC bit 4: which
// patterns the tiles 0-127 are; an entry's bit 8) by map row: 64 bytes,
// 9800h's 32 rows and then 9C00h's, 1 for the patterns from 8800h. Every
// row of a map the same (gb_video.c, gbv_map88: 0 or 1) unless a frame
// showed the map both ways (2) - then each row as the band of lines that
// shows it asks. Whatever writes a tile's number into a map takes its
// row's: gb_video.c (gbv_vram_put), gb_drc_asm.s (vram_map_wr, s_wrt's
// maps, s_map_row and s_map_col), gbf_hw.c (gbc_dma).
#define GB_ROW88    0x3CC0
#define GB_COLD_SCR 0xB000      // 2 KiB: the slow pieces while translating
#define GB_DRC_RCX  0xB800      // 256 places of 8 (the second ROM area's)
#define GB_RC_MASK  0x07F8      // (256 places)
#define GB_DRC_EBUF 0xC000      // 4 KiB: the block being made

// the sprites (gb_asm.s, gb_video.c)
#define GB_SPR_ORDER 0x3E00     // 40 bytes; 3E2Eh: the word below the keys
#define GB_SPR_KEYS 0x3E30      // 40 words
#define GB_SPR_TALL 0x3E80      // 176 bytes
#define GB_OAM_KEPT 0xFD00      // 160 bytes: GB_OAM + (gbv_oam_hi << 8), wrapping
#define GB_OAM_KEPT_HI (((GB_OAM_KEPT - GB_OAM) >> 8) & 0xFF)
#define GB_WAVES    0x3FC0      // the WS's four sound waves (below 4000h, 64 aligned)

// the frame's changes (gb_video.c raw, gb_drc_asm.s s_vreg): 146 of 8 bytes
#define GB_RAW      0xF800
// The Color's palettes changed in the middle of the picture (gb_video.c,
// cpe; patch 506), in the rows of screen 1's map below the screen (the WS
// shows that map's rows 0-17 and never scrolls it): the frame's changes,
// 56 of 10 bytes; each palette's colors at the frame's first line, 16 of
// 4 words; by palette the line of its change still open; and 32 of the
// Color's colors with the WS's they were made into (cgb_col)
#define GB_CPE      0x1480
#define GB_CPE_N    56
#define GB_CPE_BASE 0x16B0
#define GB_CPE_PEND 0x1730
#define GB_CPE_CC   0x1740
#define GB_CPE_CC_N 32
#define GB_STACK_TOP 0xF800     // the stack: F000h-F7FFh (gb_asm.s, gb_run)

// over DRC_EBUF when nothing is being translated
#define GB_ST_BUF   0xC000      // 2 KiB: a state's file (gb_main.c)
#define GB_MENU_KEEP 0xC800     // screen 1's map while the menu is open

// libnile's disk buffer (512 bytes: a card sector read by general DMA,
// storage/nile_disk_read_inner.s). libnile links its own, weak, at 4000h -
// the Color's tiles 0-15 - so gbcswan gives it a place of its own
// (gb_asm.s): the top of DRC_EBUF, free whenever no block is being made,
// and no file is read or written while one is. Not ST_BUF's: both are in
// use while a state's file is.
#define GB_DISKBUF  0xCE00

// The patterns kept a frame late (gbswan's TQ) are not used by gbcswan
// (GBCSWAN-PLAN-REVIEW.md, 1.3): gbv_tq_on stays 0. Their tables are put
// where nothing else is (video bank 1's tiles, unused by a Game Boy
// program until the Color's VBK) so that code never run points somewhere
// harmless.
#define GB_TQ_IDX   0x8000
#define GB_TQ_ADR   0x8180
#define GB_TQ_PIDX  0x8240
#define GB_TQ_DAT   0x8400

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
// (patch 500) The plugin's own code ends the linear area and may start in
// that segment's upper half, from this offset (Makefile.ggswan: 163,824
// bytes at most; 131,056 until then, segments E000h and F000h alone). The
// lists and an image's description are below 2800h. Whoever copies the
// plugin's code copies that half too: gb_main.c lin_move, gb_drc.c lz_seg
// and aot_region; aot_copy leaves it alone.
#define GB_CODE_LOW 0x8000
#define GB_ST_BANK  0x40
#define GB_ST_BANK2 0x41
#define GB_WRAMX_BANK 0x42      // the Color's work RAM banks 1-7 not in view (gbf_hw.c, svbk_set)
#define GB_ST_BANK3 0x43        // ... as kept with a state (gb_main.c)

// The Color's video memory bank 1 (VBK = 1): its patterns are WS tiles
// 512-895 (8000h-AFFFh, the same interleave 4000h on); its attributes are
// in the same WS map entries as the tile numbers: palette (bits 9-11), the
// bank (13), the flips (14, 15): the entry's high byte is (attr & 67h) << 1
// | (attr & 08h) << 2 | bit 8 (the tile number's). The priority bit (7) is
// in GB_BGPRI (patch 499).

#endif
