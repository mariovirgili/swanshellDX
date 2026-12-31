/**
 * gbswan - the recompiler (SM83 -> V30MZ): what its parts share. GB-ABI.md
 * says how the translated code keeps the Game Boy's registers and flags.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef GB_DRC_H
#define GB_DRC_H

#define DRC_TABLE_SEG 0x4000u   /* the blocks' table (a PSRAM bank through the linear area) */
#define DRC_CODE_SEG  0x5000u   /* the first bank of translated code */
#define DRC_CODE_SEGS 8         /* 5000h-C000h */

/* gb_t's first fields (gb.h; checked in gb_drc.c) */
#define GB_A  0
#define GB_BC 2
#define GB_DE 4
#define GB_HL 6
#define GB_SP 8
#define GB_PC 10
#define GB_LCD_ON 12
#define GB_KEYS 13
#define GB_BANK_LO 14
#define GB_ROMX 16
#define GB_IME 18
#define GB_HALTED 20
#define GB_FRAME_DONE 51

#ifndef __ASSEMBLER__
#include <stdint.h>
void gbd_init(void);
void gbd_lin_open(uint16_t seg);    // writes to a segment of the linear area: through the RAM window
void gbd_lin_close(void);
void gbd_lin_put(uint16_t seg, uint16_t off, const void __far *src, uint16_t n);
void gbd_ps_open(uint8_t bank);     // a PSRAM bank at 1000h (the RAM window), any bank; gbd_lin_close after
void gbd_ps_put(uint8_t bank, uint16_t off, const void __far *src, uint16_t n);     // (src, dst: not in the window)
void gbd_ps_get(uint8_t bank, uint16_t off, void __far *dst, uint16_t n);
extern uint16_t drc_lin_hi, drc_lin_mask;
void gbd_flush(void);           // everything translated forgotten
// .dyn (patch 382, gb_drc.c / gb_main.c): the blocks translated, kept
// in a file next to the ROM and translated again at the start
#define DYN_LSEG 0x3000u                /* PSRAM bank 73h (gbd_lin_open; not in the linear area): the blocks seen, two maps of a bit a block (0000h, A000h: patch 433), the new ones' list (2000h) */
#define DYN_LOG_OFF 0x2000u
#define DYN_LOG_MAX 8192
#define DYN_SEEN2_OFF 0xA000u
#define DYN_CNT_OFF 0xC000u             /* (patch 543) there too: the .dyn's blocks counted by bank of the second ROM area, a word each - what a bank will want of its region (gb_drc.c, dreg_bank) */
extern uint16_t gbd_dyn_n;
void gbd_dyn_clear(void);
void gbd_dyn_seed(uint16_t pc, uint16_t key);
// (patch 457: the .dyn's blocks wait in a list and are translated a few
// at the start, the rest while the frames wait for their time - gb_drc.c)
#define DYN_QSEG 0x1000u                /* PSRAM bank 71h (gbd_lin_open; not in the linear area): the .dyn's blocks waiting, 4 bytes each */
#define DYN_Q_MAX 16384u
extern uint16_t gbd_dynq_n, gbd_dynq_i;
void gbd_dynq_add(const uint8_t *b, uint8_t k);
uint8_t gbd_dynq_step(void);
void gbd_dynq_start(uint8_t all);
uint8_t gbd_dyn_pre(uint16_t pc, uint16_t key);
void gbd_run_frame(void);
void gbd_enter(uint16_t off, uint16_t seg);     // gb_drc_asm.s: runs translated code until it leaves
extern uint8_t drc_ah, drc_n, drc_tmp, drc_ei, drc_interp;
extern uint16_t drc_link, drc_link_seg, drc_segtab[4];
extern uint16_t drc_dlink, drc_dlink_seg;
extern uint8_t drc_dlink_l, drc_key0_break;
extern uint16_t drc_key0, drc_keyx;     // the table's key of the ROM bank at 0000h and at 4000h
extern uint16_t drc_hash0, drc_hashx, drc_tseg;     // the keys' part of the table's hash; the table's segment
extern uint8_t drc_must, drc_ram_ok;
extern uint8_t drc_cart_assumed, drc_cart_break, drc_cart_unsure;
#define AOT_REG ((uint8_t*) 0xB700)  // GB-AOT.md: by ROM bank, the port C0h value of the region with its blocks (0: none)
extern uint8_t drc_rx_seg, drc_reg_c0, drc_reg_n;
extern uint16_t drc_aot_drop, drc_aot_added, drc_aot_moved;
void gbd_reg_sync(void);
void gbd_bank_open(uint16_t bank);  // the RAM window on a PSRAM bank (gbd_lin_close after)
void gbd_aot_replicate(const uint8_t (*late)[2], uint8_t n);
// (patch 455: a region's copy of what every region has, made when it is
// first wanted or a piece at a time before - gb_drc.c, gbd_aot_replicate.
// Kept through a state's load: gb_main.c)
#define AOT_LATE 24         // (three regions above the image, seven banks of their own code each at most)
struct drc_lz_t {
    uint8_t ok[8];      // by port C0h's value: the region has its copy
    uint8_t left;       // regions without one yet (0: nothing to do)
    uint8_t c0, i;      // the pieces' region, its segment (lz_seg)
    uint16_t off;       // and how far in it
    // (patch 459) the image's banks not copied at the start: the code of
    // the regions above the image - the file's bank, the PSRAM bank it
    // goes to (0: done)
    uint8_t late_n, late[AOT_LATE][2];
};
// (patch 468, gbcswan) At fixed places of the internal RAM, not in the C
// data, which ends at 0E00h (the Game Boy's OAM) and had 9 bytes left:
// FC90h-FCFFh, between the frame's changes (GB_RAW, to FC8Fh) and the OAM
// kept (FD00h), and FDA0h on after it. Cleared by gb_main.c, aot_find.
// gb_drc_asm.s has drc_lz's address as a number (reg_switch).
#define drc_lz (*(struct drc_lz_t*) 0xFC90)
#define drc_reg_list ((uint8_t*) 0xFDA0)    // 8
// (a region's place in ok: port C0h's value is 1 to 6 for the regions made
// and 3Fh for the plugin's own, the linear area as the menu leaves it -
// its low three bits, 7. Patch 455 used the value itself: a byte 63 past
// drc_lz was written for the plugin's own region)
#define LZ_OK(c0) drc_lz.ok[(c0) & 7]
// (patch 494) An image for a game of 4 MiB: the ROM banks' mask FFh, the
// plugin's own region F0h-FFh, the game from PSRAM bank 20h (the file is
// loaded at the end of the PSRAM's first 8 MiB: a file of 6 MiB begins
// there), the state's banks 80h-83h, where the game is not. The builder
// runs so too (gb_main.c, lin_move), and its state has these as the image
// wants them. Fixed places after aot_size, cleared with it; 0 otherwise.
// gb_drc_asm.s has drc_rom_base's address as a number.
// (patch 497) By region (port C0h's value & 7, as drc_lz.ok): where its
// own blocks end - the offset, then the segment >> 12 (0: none). The
// builder leaves them (aot_region, gbd_aot_built) and the image's first
// state brings them; the image goes on from there (gb_drc.c, translate)
// and keeps them over a state brought back later (gb_main.c). In the
// place of gb_main.c's aot_sec, which is done with by then.
#define AOT_RPOS ((uint8_t (*)[3]) 0xFCD0)
#define drc_rom_base (*(uint16_t*) 0xFDAC)  // the ROM's first PSRAM bank: added to what the ROM windows' ports get
#define drc_ps_x (*(uint8_t*) 0xFDAE)       // gbd_ps_open: the state's banks, 40h-43h, are those xor this (C0h: 80h-83h)
void gbd_aot_need(void);
void gbd_keep(uint16_t *v, uint8_t set);
// (patch 543, dynamic regions: gb_drc.c)
#define GBD_DREG_KEEP 0x130
void gbd_dreg_keep(uint8_t *v, uint8_t set);    // a state's load: the regions stay the console's
extern uint8_t drc_reg_multi, drc_home_c0;
uint8_t gbd_dreg_n(void);           // how many regions have blocks (1: the plugin's own only)
extern uint16_t drc_reg_moves, drc_reg_flushes;
extern uint8_t drc_spd_fixed, drc_cartp;
extern uint16_t drc_kodd;            // 4000h while the Color runs at the speed the blocks are not for: in every key
void gbd_speed_fix(void);            // the blocks counted for the double speed from now on (a list says so)
void gbd_lists_made(uint16_t off, uint16_t n);   // gbcswan: a list of the frame made, n bytes with its end (gb_video.c): the regions' copies
void gbd_aot_idle(void);
void gbd_aot_built(void);
void gbd_reg_home(void);            // the plugin's own region in view (the state's segment D000h)           // the builder's end: the RAM's code into the last segment       // an image's start: what all regions have the same, into each            // the region of the bank in view, in view
extern uint8_t drc_aot;            // GB-AOT.md: 2 building an image, 1 running one
extern uint32_t drc_aot_miss;
void gbd_code_pos(uint16_t *seg, uint16_t *top, uint8_t set);    // (the code's next place: read, or set)      // (the image's instructions run by the interpreter)
extern uint16_t drc_cart_breaks;
extern uint8_t drc_mbc_and, drc_mbc_z1, drc_p1_tab[4];
extern uint16_t drc_mbc_top, drc_mbc_lo, drc_mbc_or, drc_mbc_hi, drc_bank_mask;
extern uint8_t drc_ramg;
void gbd_keys(void);            // the keys changed
extern uint16_t drc_ram_seg;
void gbd_write(uint16_t a, uint8_t v);
// the routines copied to the start of every bank of code (gb_drc_asm.s)
extern const uint8_t __far drc_stubs[];
extern const uint16_t __far drc_stubs_size;
extern const uint16_t __far drc_stub_offs[];
extern const uint16_t __far drc_rc_sites[];     // (patch 543: gb_drc.c, rc_patch)
#define DRC_RC_SITES 12
#endif

/* where the routines are in a bank of code: a jump each, 3 bytes apart */
/* The small tables s_exit_dyn looks in first (gb_drc_asm.s): 256 places
   of 8 bytes as the blocks' table's, in the internal RAM (gb_map.h) */
#include "gb_map.h"
#define DRC_RC0 GB_DRC_RC0
#define DRC_RCX GB_DRC_RCX

#define ST_EXIT      0      /* leave: gb.pc is set */
#define ST_EXIT_DYN  3      /* leave to the address in SI */
#define ST_RD        6      /* AL = the byte at SI */
#define ST_RDT       9      /* drc_tmp = the byte at SI */
#define ST_WRT       12     /* the byte at SI = drc_tmp; the next instruction's address follows the call */
#define ST_PUSH      15     /* push SI */
#define ST_POP       18     /* SI = pop */
#define ST_PUSH_AF   21
#define ST_POP_AF    24
#define ST_INC_HL    27     /* INC (HL): flags in AH on entry and exit; the next address follows */
#define ST_DEC_HL    30
#define ST_SKIP_LINE 33     /* a loop that waits on LY: the time to the next line passed */
#define ST_SKIP_MODE 36     /* ... on STAT: to the next change of mode */
#define ST_P1        39     /* P1 = AL (the keys' rows selected) */
#define ST_DAA       42     /* DAA: A in AL, the flags in AH (N from drc_n) */
#define ST_STAT      45     /* AL = STAT */
#define ST_LY        48     /* AL = LY */
#define ST_WAIT_STAT 51     /* AL = STAT, in a loop that goes round while the mode is in the byte after the call: at the first cycle it is not */
#define ST_DELAY_BC  54     /* DEC BC / LD A, B / OR C / JR NZ: all the turns there is time for but the last */
#define ST_EXIT_DYN_F 57    /* ST_EXIT_DYN straight after the cycles were taken off gbf_cyc: the flags are that subtraction's */
#define ST_COPY0     60     /* the copying loops (gb_drc_asm.s: s_copy0-4): all the turns but the last at once */
#define ST_COPY1     63
#define ST_COPY2     66
#define ST_COPY3     69
#define ST_COPY4     72
#define ST_FILL0     75     /* LD (HL+), A / DEC B / JR NZ, as the copying loops */
#define ST_SKIP_HL   78     /* a loop on the byte at HL: LY, to the next line; RAM, to the next event */
#define ST_VREG      81     /* LDH (n), A to SCY, SCX, BGP, WY or WX: the register and the frame's list of changes */
#define ST_BANKX     84     /* LD (nn), A to the second ROM area's bank register */
#define ST_BANK0     87     /* the same, from a block in the first ROM area */
#define ST_WRV       90     /* a write the block knows is to the video memory */
#define ST_FAR       93     /* a byte copied from another ROM bank and the bank set back (gb_drc_asm.s, s_far) */
#define ST_FILL1     96     /* s_fill0 with D for the count */
#define ST_EXIT_TIME 99     /* leave to the address in SI, the time run out (DI the cycles) */
#define ST_LOOKUP    102    /* on to the block at SI by the tables (DI the cycles) */
#define ST_DYN_FIRST 105    /* an exit to an address found as the program runs, the first time: the dispatcher writes where it went into the exit */
#define ST_DYN_FIRST_L 108  /* ... from a block in the first ROM area (the exit has the bank's test too) */
#define ST_DYN_FIRST_C 111  /* ... constant ROM0 -> ROMX target (bank check only, no cmp si) */
#define ST_WAIT_STAT2 114  /* two STAT waits one after the other, at once: CF clear and AL = the second's STAT, or CF set and nothing done */
#define ST_FILL2     117    /* s_fill0 with C for the count */
#define ST_COPY5     120    /* LD A, (HL+) / LD (DE), A / INC DE / DEC C / JR NZ */
#define ST_CPD       123    /* the Color's palette data (SI FF69h or FF6Bh) = AL */
#define ST_UNR_DE    126    /* n x (LD A, (HL+) / LD (DE), A / INC E), n the word after; CF not done */
#define ST_UNR_BC    129    /* the same with LD (BC), A / INC C */
#define ST_DELAY_BC8 132    /* NOP / DEC BC / LD A, B / OR C / JR NZ: as ST_DELAY_BC, 8 cycles a turn */
#define ST_COPY6     135    /* LD A, (HL+) / LD (DE), A / INC DE / DEC B / LD A, B / OR A / JR NZ */
#define ST_COPYE     138    /* LD A, (HL+) / LD (DE), A / INC E / DEC B / JR NZ */
#define ST_SKIP_LY   141    /* a loop that waits for a line (AL): to the line before it at once */
#define ST_FILL4     144    /* LD (HL+), A x 4 / DEC B / JR NZ */
#define ST_FILL4S    147    /* LD (HL+), A / INC HL x 3 / DEC B / JR NZ */
#define ST_WAIT_LCG  150    /* a wait that steps a seed as it goes round (four words after): its whole turns at once */
#define ST_FILL4C    153    /* LD (HL+), A x 4 / DEC C / JR NZ */
#define ST_MAP_ROW   156    /* LD A, (HL+) / INC L / LD (DE), A / INC E / DEC B / JR NZ, DE in a map */
#define ST_MAP_COL   159    /* ... with DE 32 on in place of INC E: a column */
#define ST_RECT      162    /* Crystalis's routine that copies C rows of B bytes, HL to DE, 20h on a row: its rows, or all of it */
#define ST_COUNT     55

#endif
