/**
 * gbswan - assembly: the stack moved below the Game Boy's video memory,
 * and the WonderSwan's two interrupts (the vertical blank's, which calls
 * C; the line's, which changes the scroll in the middle of the picture).
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <wonderful.h>
#include <ws.h>
#include "gb_map.h"

    .arch   i186
    .code16
    .intel_syntax noprefix
// AT_EVEN, AT_ODD: what follows starts at an even or at an odd address, by
// a byte never run before it when one is needed - so only where nothing
// falls into what follows: after a jmp or a ret. A jump, a call or a
// return to an odd address takes the console a cycle more than one to an
// even address, and where a stretch of code starts decides which of the
// places jumped to in it are even. host/gbpar.py counts the landings of
// the simulator's runs in each stretch and says which start is the
// better one (patch 515); after a change that moves code inside a
// stretch, run it again.
// This file's code comes right after the start-up code (crt0's .start,
// 87h bytes from an even address) and nothing aligns it: an even offset
// here is an odd address, and the two are written for that - the other
// way round from gb_drc_asm.s's. Makefile.ggswan checks that
// gb_line_entry, AT_EVEN below, is at an even address.
.macro AT_EVEN
    .balign 2, 0x90
    nop
.endm
.macro AT_ODD
    .balign 2, 0x90
.endm
// (gb_drc.c: at fixed places of the internal RAM, patch 468)
    .set i_live, 0xFDB0
    .set i_fa, 0xFDD8

    .section .text, "ax"

// libnile's disk buffer, given its place (gb_map.h; the Makefile checks it)
    .global nilefs_gdma_scratch_buffer
    .set nilefs_gdma_scratch_buffer, GB_DISKBUF

/*
 * The Game Boy's video memory is put at 2000h-3FFFh of the internal RAM
 * (the WonderSwan Color's first bank of 2 bpp tiles), where the C library
 * has the stack (its top is 4000h). gb_run moves it to D000h-D7FFh, above
 * the Game Boy's memory and the picture's lists (GB-MEMORY-MAP.md), and
 * calls gb_emulate, which never comes back.
 */
    .global gb_run
gb_run:
    cli
    mov sp, GB_STACK_TOP
    IA16_CALL gb_emulate
1:
    hlt
    jmp 1b

    AT_ODD
    .global gb_vblank_entry
gb_vblank_entry:
    pusha
    push ds
    push es
    push ss
    pop ds
    cld
    // (patch 543, gb_drc.c's dynamic regions: the lists are in the
    // plugin's own region - in view for this routine's time)
    cmp byte ptr [drc_reg_multi], 0
    je 1f
    mov al, [drc_home_c0]
    out 0xC0, al
1:
    IA16_CALL gb_vblank_irq
    cmp byte ptr [drc_reg_multi], 0
    je 1f
    mov al, [drc_reg_c0]
    out 0xC0, al
1:
    pop es
    pop ds
    popa
    iret

/*
 * The line interrupt with more regions than the plugin's own (patch 543,
 * gb_drc.c's dynamic regions; gb_video.c, gbv_line_set): the lists are in
 * the plugin's own region, which is put in view for the routine's time,
 * and the one that was (drc_reg_c0, written before the port is) after.
 */
    AT_EVEN
    .global gb_line_entry_r
gb_line_entry_r:
    push ax
    mov al, ss:[drc_home_c0]
    out 0xC0, al
    pop ax
    pushf
    IA16_CALL gb_line_entry
    push ax
    mov al, ss:[drc_reg_c0]
    out 0xC0, al
    pop ax
    iret
    AT_EVEN
    .global gb_line_entry_ips_r
gb_line_entry_ips_r:
    push ax
    mov al, ss:[drc_home_c0]
    out 0xC0, al
    pop ax
    pushf
    IA16_CALL gb_line_entry_ips
    push ax
    mov al, ss:[drc_reg_c0]
    out 0xC0, al
    pop ax
    iret

/*
 * The line interrupt: the next entry of the list of changes (16 bytes:
 * the WonderSwan line to do it at or FFh for no more, screen 2's X and Y
 * scroll, the screens' maps, the display control, screen 1's X and Y
 * scroll, the right edge of what is seen of screen 2, then the
 * background's four colors: the backdrop and palette 4's 1-3), which
 * shows from the line after. Then the interrupt is set for the entry
 * after.
 */
    AT_EVEN
    .global gb_line_entry
gb_line_entry:
    push ax
    push bx
    push ds
    push GB_LIST_SEG            // (the lists: gb_map.h)
    pop ds
    mov bx, ss:[gbv_split_ptr]
.Lle_entry:
    // (patch 506: one of the Color's palettes changed at this line -
    // gb_video.c, cpe: where it is in the WS's, its color 0 for the
    // solid layer if the background's, its colors 1-3. First, and
    // nothing else: the WS reads the palettes as it draws the line)
    cmp byte ptr [bx + 9], 0xFE
    jne .Lle_regs
    push di
    mov di, [bx + 2]
    mov ax, [bx + 6]
    mov ss:[di + 2], ax
    mov ax, [bx + 10]
    mov ss:[di + 4], ax
    mov ax, [bx + 12]
    mov ss:[di + 6], ax
    test byte ptr [bx + 1], 1
    jz .Lle_pal_done
    mov ax, [bx + 4]
    mov ss:[di + 16], ax
.Lle_pal_done:
    pop di
    jmp 1f
    AT_EVEN
.Lle_regs:
    mov al, [bx + 1]
    out 0x12, al
    mov al, [bx + 2]
    out 0x13, al
    cmp byte ptr [bx + 9], 0xFF         // (a short entry: only the scroll. gb_video.c, make_list)
    je 1f
    mov al, [bx + 3]
    out 0x07, al
    mov al, [bx + 4]
    out 0x00, al
    mov al, [bx + 5]
    out 0x10, al
    mov al, [bx + 6]
    out 0x11, al
    mov al, [bx + 7]
    out 0x0A, al
    mov ax, [bx + 8]
    mov ss:[0xFE00], ax
    mov ax, [bx + 10]
    mov ss:[0xFE82], ax
    mov ax, [bx + 12]
    mov ss:[0xFE84], ax
    mov ax, [bx + 14]
    mov ss:[0xFE86], ax
1:
    // The interrupt for the entry after, this one acknowledged - and
    // then, if that entry's line is already here, it is done now: the
    // same line's next entry (a palette's), or an interrupt served late.
    // (Until patch 506 an entry whose line had begun before the port
    // was set waited for the next frame, and all those after it with
    // it: a frame of the old colors below a run of palettes set at
    // consecutive lines, whenever the interrupts had been off for a
    // line - as while the sprites' table is made.) In this order nothing
    // is lost and nothing done twice: an interrupt asked for after the
    // acknowledgement is either this entry's, done here and
    // acknowledged at the next turn, or served when this returns.
    add bx, 16
    mov al, [bx]
    out 0x03, al
    mov ah, al
    mov al, 0x10
    out 0xB6, al
    cmp ah, 0xFF                // (the list's end)
    je .Lle_out
    in al, 0x02
    cmp al, ah
    jae .Lle_entry
.Lle_out:
    mov ss:[gbv_split_ptr], bx
    pop ds
    pop bx
    pop ax
    iret

/*
 * The same with the frame in two runs (refresh.h, refresh_split;
 * gb_video.c, ips_list; as gbswan's, GB-IPS.md): two entries of the list
 * have bit 7 set in their line, and at them, in this order from the
 * vertical blank -
 * B's line 1: B ends at line refresh_split - 1 (port 16h);
 * B's last line: the sprite window is the Game Boy's picture, for A's
 * sprites, and, at the line 1 that follows, the run that has started
 * ends at line 158 - waited for here, not left to another interrupt.
 * The interrupt for the next entry is asked for first, and this one
 * acknowledged before that.
 */
    .global gb_line_entry_ips
gb_line_entry_ips:
    push ax
    push bx
    push ds
    push GB_LIST_SEG
    pop ds
    mov al, 0x10
    out 0xB6, al
    mov bx, ss:[gbv_split_ptr]
    mov al, [bx + 16]
    cmp al, 0xFF
    je 2f
    and al, 0x7F
2:
    out 0x03, al
    mov al, [bx + 1]
    out 0x12, al
    mov al, [bx + 2]
    out 0x13, al
    cmp byte ptr [bx + 9], 0xFF
    je 1f
    mov al, [bx + 3]
    out 0x07, al
    mov al, [bx + 4]
    out 0x00, al
    mov al, [bx + 5]
    out 0x10, al
    mov al, [bx + 6]
    out 0x11, al
    mov al, [bx + 7]
    out 0x0A, al
    mov ax, [bx + 8]
    mov ss:[0xFE00], ax
    mov ax, [bx + 10]
    mov ss:[0xFE82], ax
    mov ax, [bx + 12]
    mov ss:[0xFE84], ax
    mov ax, [bx + 14]
    mov ss:[0xFE86], ax
1:
    test byte ptr [bx], 0x80
    jz 3f
    mov ah, ss:[refresh_split]
    dec ah
    mov al, ss:[gbv_ips_step]
    inc byte ptr ss:[gbv_ips_step]
    test al, al
    jnz 4f
    // (B's line 1. Met late, past where the run should end: the port is
    // left alone - a long frame, once)
    in al, 0x02
    cmp al, ah
    jae 3f
    mov al, ah
    out 0x16, al
    jmp 3f
4:
    mov al, 32
    out 0x0C, al
    mov al, 32 + 159
    out 0x0E, al
5:
    in al, 0x02
    cmp al, ah
    je 5b
6:
    in al, 0x02
    test al, al
    jz 6b
    mov al, 158
    out 0x16, al
3:
    add bx, 16
    mov ss:[gbv_split_ptr], bx
    pop ds
    pop bx
    pop ax
    iret

/*
 * uint8_t gbv_sprites_asm(void): the WonderSwan's sprite table
 * (5800h) from the Game Boy's OAM (9E00h): the sprites on the screen,
 * leftmost first and, with the same X, first in the OAM first (who covers
 * whom on the DMG; the WS puts the first of its table on top). An 8 x 16
 * sprite is two: the size is LCDC bit 2 at the sprite's top line (the
 * table at CB80h, made by gb_video.c). Returns how many WS sprites.
 * A WS sprite: tile, attributes (palette 12 or 13, over screen 2 unless
 * the Game Boy has it behind the background, the flips), Y, X.
 */
#define SPR_ORDER GB_SPR_ORDER  /* 40 bytes: the sprites in last frame's order, as offsets into the OAM; the word below the keys after them (gb_map.h) */
#define SPR_TALL  GB_SPR_TALL   /* 176 bytes, by a sprite's Y: 8 x 16 where its top line is (LCDC bit 2 there) */
#define SPR_KEYS  GB_SPR_KEYS   /* 40 words being sorted: X (FFh: not on the screen), offset */
    AT_EVEN
    .global gbv_sprites_asm
gbv_sprites_asm:
    push si
    push di
    push bp
    push es
    push ss
    pop es
    // The sprites on the screen, each put in its place among those
    // before it: by X, then by its place in the OAM (the Game Boy's
    // order of drawing). They are taken in the order they had a frame
    // ago, so few change places. The ones not on the screen are not
    // sorted at all (patch 193): until then they were, last, and a
    // sprite that came onto the screen had to be moved past every one of
    // them - Castlevania II, which has four or five of its forty on the
    // screen and moves them round the OAM, made 165 moves a frame, half
    // this routine's time. SPR_ORDER for the next frame: the ones off the
    // screen first, as they come (written behind the place being read),
    // then the ones on it, sorted.
    mov word ptr [SPR_KEYS - 2], 0      // (a key below every other: the moves stop there)
    xor si, si
    xor bp, bp                  // twice the sprites on the screen so far
    xor cx, cx                  // the ones off it so far
1:
    mov bh, [gbv_oam_hi]        // (FFh: 9D00h, the OAM as it was before a copy made in the middle of the frame)
    mov bl, [SPR_ORDER + si]
    mov ax, [GB_OAM + bx]       // AL = Y, AH = X
    mov dl, bl
    test al, al
    jz 5f
    cmp al, 160
    jae 5f
    test ah, ah
    jz 5f
    cmp ah, 168
    jae 5f
    mov bl, al
    xor bh, bh
    cmp byte ptr [bx + SPR_TALL], 0
    jnz 6f
    cmp al, 8
    jbe 5f                      // (8 x 8, above the screen: not seen)
6:
    mov al, dl
    cmp byte ptr [gb_cgb], 0    // (the Color: by the OAM's order alone, the
    je .Lspr_key                // first on top - not by X: gbcswan)
    xor ah, ah
.Lspr_key:
    mov di, bp
    add bp, 2
    jmp 2f
    AT_ODD
4:
    mov [SPR_KEYS + di], dx
    sub di, 2
2:
    mov dx, [SPR_KEYS - 2 + di]
    cmp dx, ax
    ja 4b
    mov [SPR_KEYS + di], ax
3:
    inc si
    cmp si, 40
    jb 1b
    jmp 7f
    AT_EVEN
5:
    mov bx, cx
    mov [SPR_ORDER + bx], dl
    inc cx
    jmp 3b
7:
    // (the order kept: the ones on the screen after the others)
    xor si, si
    mov bx, cx
    jmp 9f
    AT_EVEN
8:
    mov al, [SPR_KEYS + si]
    mov [SPR_ORDER + bx], al
    inc bx
    add si, 2
9:
    cmp si, bp
    jb 8b

    mov di, [gbv_spr_back]      // (gb_video.c: the table being made)
    xor dx, dx                  // WS sprites written
    xor si, si
    test bp, bp
    jz 9f
6:
    mov bx, [SPR_KEYS + si]
    mov bh, [gbv_oam_hi]
    mov ax, [GB_OAM + 0x02 + bx]       // AL = tile, AH = flags
    cmp byte ptr [gb_cgb], 0
    jne .Lspr_cgb
    push si
    mov si, ax
    shr si, 12                  // the flags' high half
    mov ah, cs:[spr_attr + si]
    pop si
    jmp .Lspr_attr
    AT_EVEN
.Lspr_cgb:
    // the Color's flags: palette (0-2) as WS palette 8 + it, the flips
    // (5, 6) as the WS's (6, 7), behind the background (7) as not in
    // front of screen 2 (5); the bank (3) as tile bit 8, which a Color
    // sprite never has otherwise: gb_video.c, sprites, puts bank 1's
    // tile in a place of its own then
    mov cl, ah
    and ah, 0x67
    shl ah, 1
    test cl, 0x08
    jz .Lspr_b0
    or ah, 1
.Lspr_b0:
    test cl, 0x80
    jnz .Lspr_attr
    or ah, 0x20
.Lspr_attr:
    mov cx, [GB_OAM + bx]       // CL = Y, CH = X
    mov bl, cl
    xor bh, bh
    sub cl, 16
    add ch, 24
    cmp byte ptr [bx + SPR_TALL], 0
    jnz 7f
    stosw
    mov ax, cx
    stosw
    inc dx
    jmp 8f
    AT_EVEN
7:
    // 8 x 16: the even tile on top, the odd one below; the other way
    // round when flipped upside down
    and al, 0xFE
    test ah, 0x80
    jz 1f
    or al, 1
1:
    stosw
    xchg ax, cx
    stosw
    xchg ax, cx
    xor al, 1
    stosw
    mov ax, cx
    add al, 8
    stosw
    add dx, 2
8:
    add si, 2
    cmp si, bp
    jb 6b
9:
    mov ax, dx
    pop es
    pop bp
    pop di
    pop si
    IA16_RET
// the WS attribute byte for the Game Boy's flags' high half (bit 3
// behind the background, 2 upside down, 1 mirrored, 0 the second palette)
spr_attr:
    .byte 0x28, 0x2A, 0x68, 0x6A, 0xA8, 0xAA, 0xE8, 0xEA
    .byte 0x08, 0x0A, 0x48, 0x4A, 0x88, 0x8A, 0xC8, 0xCA

/*
 * uint8_t gbd_scan_fast(void): scan_block's loop (gb_drc.c) for the
 * instructions it has nothing of its own to do for - op_inf's second
 * byte without bit 5, and without bit 6 once something is known of BC,
 * DE, HL (scan_anyk; what i_dir and i_cls then are for each is in
 * scan_cdir and scan_ccls). From scan_pc, n_ins, scan_total; back with
 * them: 0, the next instruction is scan_block's (or the block is full, or
 * its bytes are not in tbuf); 1, the block ends with the last one; 2, a
 * block may already start at scan_pc (DRC_HAS: scan_block looks).
 */
    .global gbd_scan_fast
gbd_scan_fast:
    push si
    push di
    mov si, [scan_pc]
    xor ax, ax
    mov al, [n_ins]
    mov di, ax
    mov cl, [scan_total]
    mov ch, [scan_anyk]
scf_loop:
    cmp di, 40
    jae scf_slow
    cmp cl, [scan_lim]          // (90, or more in a run of copies: gb_drc.c, patch 579)
    jae scf_slow
    mov bx, si
    sub bx, [tbase]
    cmp bx, [scan_tl1]
    jae scf_slow
    mov bl, [tbuf + bx]
    xor bh, bh
    cmp bl, 0x18
    je scf_jr
scf_op:
    shl bx, 1
    mov ax, [op_inf + bx]       // AL: the flags (F_END, F_OUT), AH: length, cycles, bits 5-7
    test ah, 0x60
    jz scf_plain
    test ah, 0x20
    jnz scf_slow
    test ch, ch
    jnz scf_slow
scf_plain:
    mov bx, di
    shl bx, 1
    test ch, ch
    jz scf_put
    cmp byte ptr [scan_cok], 0
    je scf_want
    mov dx, [scan_cdir]
    mov [i_dir + bx], dx
    mov dx, [scan_cdir + 2]
    mov [i_dir + 80 + bx], dx
    mov dx, [scan_cdir + 4]
    mov [i_dir + 160 + bx], dx
    mov dl, [scan_ccls]
    mov [i_cls + di], dl
    mov dl, [scan_ccls + 1]
    mov [i_cls + 40 + di], dl
    mov dl, [scan_ccls + 2]
    mov [i_cls + 80 + di], dl
scf_put:
    mov dl, ah
    shr dl, 2
    and dl, 7
    add dl, 2
    add cl, dl
    mov [i_pc + bx], si
    mov [i_inf + di], ah
    mov [i_fa + di], al
    inc di
    mov bl, ah
    and bx, 3
    add si, bx
    test al, 0x40               // F_END
    jnz scf_end
    cmp byte ptr [in_ram], 0
    jne scf_ram
    cmp di, [scan_min]
    jb scf_loop
    cmp si, 0x8000
    jae scf_loop
    mov bx, si
    shr bx, 6
    xor bx, si
    cmp si, 0x4000
    jb scf_h0
    xor bx, [drc_hashx]
    jmp scf_hd
scf_h0:
    xor bx, [drc_hash0]
scf_hd:
    and bx, 4095                // (gb_drc.c, HAS_N: two of the table's places to a bit)
    mov dx, bx
    shr bx, 3
    mov al, [GB_DRC_HAS + bx]   // DRC_HAS
    mov dh, cl
    mov cl, dl
    and cl, 7
    shr al, cl
    mov cl, dh
    test al, 1
    jz scf_loop
    mov al, 2
    jmp scf_out
scf_ram:
    mov bx, si
    sub bx, [blk_pc]
    cmp bx, 48
    jbe scf_loop
scf_end:
    mov al, 1
    jmp scf_out
scf_want:
    mov al, 3
    jmp scf_out
scf_jr:
    // JR to the next instruction (18h 00h), a program's delay of 12
    // cycles: the block goes on through it (patch 539, as gbswan;
    // scan_block's own test is the same). Not in RAM: the operand may be
    // read as the code runs
    cmp byte ptr [in_ram], 0
    jne scf_op
    mov bx, si
    sub bx, [tbase]
    cmp byte ptr [tbuf + 1 + bx], 0
    mov bx, 0x18
    jne scf_op
    mov ax, 0x0E00              // (no flag; 2 bytes, 3 cycles)
    jmp scf_plain
scf_slow:
    xor al, al
scf_out:
    mov [scan_pc], si
    mov bx, di
    mov [n_ins], bl
    mov [scan_total], cl
    pop di
    pop si
    IA16_RET

/*
 * void gbd_scan_live(void): the flags needed before each instruction of
 * the block (i_live), from what each does with them (i_fa: bits 0-2 the
 * flags it sets, 3-5 those it reads, bit 7 it may leave the block), last
 * instruction first; after the block all three are needed.
 */
    .global gbd_scan_live
gbd_scan_live:
    xor bx, bx
    mov bl, [n_ins]
    mov al, 7
scl_loop:
    dec bx
    js scl_done
    mov ah, [i_fa + bx]
    test ah, 0x80
    jnz scl_all
    mov dl, ah
    and dl, 7
    not dl
    and al, dl
    shr ah, 3
    and ah, 7
    or al, ah
    mov [i_live + bx], al
    jmp scl_loop
scl_all:
    mov al, 7
    mov [i_live + bx], al
    jmp scl_loop
scl_done:
    IA16_RET

/*
 * uint8_t gbd_ram_cmp(void): a block of code in RAM against the copy of
 * its bytes kept before its translation (gb_drc.c, ram_same), leaving out
 * the bytes that are read as the code runs (a bit each, in the 16 bytes
 * that end 18 before the copy). 1: the same.
 */
    .global gbd_ram_cmp
gbd_ram_cmp:
    push si
    push di
    push es
    les di, ss:[drc_cmp_p]
    mov si, ss:[drc_cmp_ram]
    mov bx, di
    xor cx, cx
    mov cl, ss:[drc_cmp_len]
    cld
1:
    repe cmpsb
    je 8f
    mov ax, di
    dec ax
    sub ax, bx                  // which byte
    mov dx, ax
    shr ax, 3
    push bx
    add bx, ax
    mov al, es:[bx - 18]
    pop bx
    push cx
    mov cl, dl
    and cl, 7
    shr al, cl
    pop cx
    test al, 1
    jz 9f
    jcxz 8f
    jmp 1b
8:
    mov al, 1
    jmp 7f
9:
    xor al, al
7:
    pop es
    pop di
    pop si
    IA16_RET

/*
 * The patterns a frame late (gb_video.c).
 */
#define TQ_IDX  GB_TQ_IDX       /* (never used by gbcswan: gb_map.h) */
#define TQ_ADR  GB_TQ_ADR
#define TQ_PIDX GB_TQ_PIDX
#define TQ_DAT  GB_TQ_DAT
#define TQ_S    32
// void gbv_tq_new(uint16_t a): a copy for the tile at the Game Boy's
// address a in the set being made, with what the tile will be then
    .global gbv_tq_new
gbv_tq_new:
    push si
    push di
    push es
    mov si, ax
    and si, 0xFFF0
    cmp byte ptr ss:[gbv_tq_on], 0
    je 9f
    mov bl, ss:[gbv_tq_n]
    cmp bl, TQ_S
    jb 1f
    IA16_CALL gbv_tq_full
    jmp 9f
1:
    xor bh, bh
    mov di, bx
    shl di, 4
    add di, ss:[gbv_tq_base]
    add di, 16                  // the copy
    mov ss:[gbv_tq_lastp], di
    mov ss:[gbv_tq_last], si
    mov ss:[gbv_pw_last], si
    mov al, ss:[gbv_tq_cur]
    xor ah, ah
    shl ax, 5
    add ax, bx
    shl ax, 1
    xchg ax, bx                 // (AL: tiles so far)
    mov cx, si                  // the tile (never run by gbcswan: gb_map.h)
    mov ss:[bx + TQ_ADR], cx
    inc al
    mov ss:[gbv_tq_n], al
    mov bx, si
    shr bx, 4
    mov ss:[bx + TQ_IDX - 0x800], al
    mov bl, ss:[bx + TQ_PIDX - 0x800]
    mov si, cx
    test bl, bl
    jz 2f
    xor bh, bh
    dec bx
    shl bx, 4
    lea si, [bx + TQ_DAT]
2:
    push ss
    pop es
    cld
    mov cx, 8
    rep movsw
9:
    pop es
    pop di
    pop si
    IA16_RET

// void gbv_tq_copy_asm(const uint16_t *adr, const uint8_t *dat, uint16_t n):
// n copies at dat to the tiles whose addresses are at adr; a tile whose
// newest copy waiting this is has none waiting any more
    .global gbv_tq_copy_asm
gbv_tq_copy_asm:
    push si
    push di
    push es
    push ss
    pop es
    cld
    mov bx, ax
    mov si, dx
    jcxz 9f
1:
    mov di, ss:[bx]
    add bx, 2
    push bx
    mov ax, si
    sub ax, TQ_DAT
    shr ax, 4
    inc ax
    mov bx, di
    shr bx, 4
    cmp ss:[bx + TQ_PIDX - 0x200], al
    jne 2f
    mov byte ptr ss:[bx + TQ_PIDX - 0x200], 0
2:
    pop bx
    push cx
    mov cx, 8
    rep movsw
    pop cx
    loop 1b
9:
    pop es
    pop di
    pop si
    IA16_RET

/*
 * uint8_t gbf_sched_asm(void): gbf_hw.c's schedule(), the next event
 * after now, instruction for instruction (it was a tenth to a sixth of
 * the time of a program with an interrupt at every line); 0 and nothing
 * done while a serial transfer is on (C does that).
 * SI the frame's cycle now, DI the next event's, BX "from".
 * (DS is SS in all that calls this and gbf_event_asm - C, and the
 * recompiler's routines: no SS prefixes, a cycle each.)
 */
#define LINE_MC 114
#define FRAME_MC 17556
#define VBL_MC (144 * 114 + 1)
    AT_EVEN
    .global gbf_sched_asm
gbf_sched_asm:
    xor al, al
    cmp byte ptr [gbf_ser_on], 0
    je 1f
    IA16_RET
1:
    // (patch 582: STAT's request pending and not enabled - none of its
    // events, gbf_hw.c's STAT_MASKED; the general way leaves them out)
    test byte ptr [GB_IO(0x0F)], 2
    jz 3f
    test byte ptr [GB_IE], 2
    jz sched_any
3:
    // the commonest case by itself: the LCD on, LYC's interrupt the only
    // one of STAT's asked for, the timer off
    mov al, [GB_IO(0x41)]
    and al, 0x78
    cmp al, 0x40
    jne sched_any
    test byte ptr [GB_IO(0x07)], 4
    jnz sched_any
    cmp byte ptr [gb + 12], 0
    je sched_any
    push si
    mov si, [gbf_ev_pos]
    sub si, [gbf_cyc]
    mov dx, FRAME_MC
    cmp byte ptr [gbf_vbl_done], 0
    jne 1f
    mov dx, VBL_MC
1:
    mov bx, [gbf_stat_done]
    cmp bx, si
    jb 1f
    mov bx, si
1:
    mov al, [GB_IO(0x45)]
    cmp al, 154
    jae 2f
    mov cx, 153 * LINE_MC + 3
    test al, al
    jz 1f
    mov ah, LINE_MC
    mul ah
    inc ax
    mov cx, ax
1:
    cmp cx, bx
    jbe 2f
    cmp cx, dx
    jae 2f
    mov dx, cx
2:
    cmp dx, bx
    ja 1f
    mov dx, bx
    inc dx
1:
    mov [gbf_ev_pos], dx
    sub dx, si                          // (zero or less: the event is now)
    mov [gbf_cyc], dx
    pop si
    mov al, 1
    IA16_RET
    AT_ODD
sched_any:
    push si
    push di
    mov si, [gbf_ev_pos]
    sub si, [gbf_cyc]
    mov di, FRAME_MC
    cmp byte ptr [gb + 12], 0        // gb.lcd_on (gb_drc.h: GB_LCD_ON)
    jne 1f
    jmp sched_timer
1:
    cmp byte ptr [gbf_vbl_done], 0
    jne 1f
    mov di, VBL_MC
1:
    mov al, [GB_IO(0x41)]                 // STAT
    // (patch 582: as above - and no event is mode 0's for the
    // recompiler's routines)
    test byte ptr [GB_IO(0x0F)], 2
    jz 2f
    test byte ptr [GB_IE], 2
    jnz 2f
    test al, 0x78
    jz 2f
    mov byte ptr [gbf_m0_ev], 0
    mov byte ptr [gbf_stat_off], 1
    jmp sched_timer
2:
    test al, 0x78
    jnz 1f
    jmp sched_timer
1:
    mov bx, [gbf_stat_done]
    cmp bx, si
    jb 1f
    mov bx, si
1:
    test al, 0x28
    jz sched_m1
    // the line `from` is in (CL), its first cycle (DX), the cycle in it (CH)
    push ax
    mov ax, bx
    mov cl, LINE_MC
    div cl
    mov cx, ax
    mov ah, LINE_MC
    mul ah
    mov dx, ax
    pop ax
    test al, 0x08
    jz sched_m2
    push ax
    mov ax, FRAME_MC
    cmp cl, 144
    jae 2f
    cmp ch, 63
    jae 1f
    mov ax, dx
    add ax, 63
    jmp 2f
    AT_EVEN
1:
    cmp cl, 143
    jae 2f
    mov ax, dx
    add ax, LINE_MC + 63
2:
    mov [gbf_m0_pos], ax
    cmp ax, di
    jae 1f
    mov di, ax
1:
    pop ax
    // (gbf_m0_ev: should the event turn out to be the one at gbf_m0_pos,
    // it is mode 0's interrupt and nothing else, and the recompiler's
    // routines do it themselves - gb_drc_asm.s, s_exit_event. Only here
    // is it set; gbf_hw.c clears it where the way here is not taken
    // again: STAT written, the LCD off, a serial transfer.)
    mov byte ptr [gbf_m0_ev], 0
    test al, 0x60
    jnz sched_m2
    cmp byte ptr [gbf_vbl_done], 0
    jne sched_m2
    // gbf_m0_lim: the routine does the event only while the frame's
    // cycle is below it - the last line's 63rd (that line's event is
    // followed by the vertical blank's: C's), or, the timer on, 114
    // before the cycle TIMA overflows at (the event after would be the
    // timer's, or the timer's interrupt due at this one: C's then, with
    // timer_sync; the routine leaves TIMA and gbf_tim_last alone, which
    // changes nothing: they are brought up from gbf_tim_last whenever
    // they are read, written or due). That cycle from gbf_tim_last, not
    // from now: TIMA is as it was then. 8000h cycles or more away, or
    // behind: taken for due (the routine never does the event).
    mov word ptr [gbf_m0_lim], 143 * LINE_MC + 63
    test byte ptr [GB_IO(0x07)], 4
    jz 3f
    push ax
    push cx
    push dx
    mov cl, [GB_IO(0x07)]
    and cl, 3
    shl cl, 1
    jnz 1f
    mov cl, 8
1:
    // (patch 464: as gbf_hw.c's schedule() counts it - the steps since
    // gbf_tim_last, the steps left, the cycles to the overflow - and an
    // overflow 8000h cycles or more away is far, not due: with 256
    // cycles a step it is that far half the time, and Pokemon Crystal,
    // an interrupt at every line of its opening, had every one of them
    // done by the general way)
    push bx
    mov bx, si
    add bx, [gbf_div_off]               // now (DIV / 4)
    mov ax, bx
    shr ax, cl
    mov dx, [gbf_tim_last]
    shr dx, cl
    sub ax, dx
    mov dx, 0xFFFF
    shr dx, cl
    and ax, dx                          // the steps since gbf_tim_last
    mov dl, 0xFF
    sub dl, [GB_IO(0x05)]
    xor dh, dh                          // the steps after the first to the overflow, as at gbf_tim_last
    sub dx, ax
    jb 2f                               // (passed: due)
    mov ax, dx
    mov dx, 0x7FFF
    shr dx, cl
    cmp ax, dx
    ja 1f                               // (8000h cycles or more: far)
    shl ax, cl
    mov dx, 1
    shl dx, cl
    dec dx
    and bx, dx
    inc dx
    sub dx, bx                          // the cycles to the next step
    add ax, dx                          // ... to the overflow
    sub ax, LINE_MC
    jb 2f
    add ax, si
    jc 1f
    cmp ax, 143 * LINE_MC + 63
    jae 1f
    mov [gbf_m0_lim], ax
    jmp 1f
2:
    mov word ptr [gbf_m0_lim], 0
1:
    pop bx
    pop dx
    pop cx
    pop ax
3:
    inc byte ptr [gbf_m0_ev]
sched_m2:
    test al, 0x20
    jz sched_m1
    push ax
    cmp cl, 143
    jae 1f
    mov ax, dx
    add ax, LINE_MC
    jmp 2f
1:
    mov ax, VBL_MC
    cmp cl, 144
    jb 2f
    cmp bx, VBL_MC
    jb 2f
    mov ax, FRAME_MC
2:
    cmp ax, di
    jae 1f
    mov di, ax
1:
    pop ax
sched_m1:
    test al, 0x30
    jz 1f
    cmp bx, VBL_MC
    jae 1f
    cmp di, VBL_MC
    jbe 1f
    mov di, VBL_MC
1:
    test al, 0x40
    jz 2f
    mov al, [GB_IO(0x45)]                 // LYC
    cmp al, 154
    jae 2f
    mov dx, 153 * LINE_MC + 3
    test al, al
    jz 1f
    mov ah, LINE_MC
    mul ah
    inc ax
    mov dx, ax
1:
    cmp dx, bx
    jbe 2f
    cmp dx, di
    jae 2f
    mov di, dx
2:
    cmp di, bx
    ja sched_timer
    mov di, bx
    inc di
sched_timer:
    cmp di, si
    ja 1f
    // (already passed: now)
    mov [gbf_ev_pos], di
    sub di, si
    mov [gbf_cyc], di
    jmp 9f
1:
    sub di, si                          // the cycles left
    mov al, [GB_IO(0x07)]                 // TAC
    test al, 4
    jz 2f
    mov cl, al
    and cl, 3
    shl cl, 1                           // TAC's rates: 256, 4, 16, 64 cycles
    jnz 3f
    mov cl, 8
3:
    mov ax, 1
    shl ax, cl                          // the period
    mov dx, [gbf_div_off]
    add dx, si
    mov bx, dx                          // (DIV's cycle now)
    dec ax
    and dx, ax
    inc ax
    sub ax, dx                          // to the first edge
    // TIMA as it was at gbf_tim_last (brought up only when read, written
    // or due): the steps since then counted too - from TIMA as it is the
    // overflow came that many steps late after a write of STAT or LYC
    shr bx, cl
    mov dx, [gbf_tim_last]
    shr dx, cl
    sub bx, dx
    mov dx, 0xFFFF
    shr dx, cl
    and bx, dx                          // the steps since gbf_tim_last
    mov dl, [GB_IO(0x05)]                 // TIMA
    not dl
    xor dh, dh                          // the steps after the first to the overflow, then
    sub dx, bx
    jae 4f
    mov di, 1                           // (passed: now)
    jmp 2f
4:
    shl dx, cl                          // the edges after the first, to the overflow
    cmp dx, di
    jae 2f
    add ax, dx
    cmp ax, di
    jae 2f
    mov di, ax
2:
    test di, di
    jnz 1f
    inc di
1:
    mov ax, si
    add ax, di
    mov [gbf_ev_pos], ax
    mov [gbf_cyc], di
9:
    pop di
    pop si
    mov al, 1
    IA16_RET

/*
 * uint8_t gbf_event_asm(void): gbf_hw.c's event() when there is nothing
 * in it but the timer, LYC's interrupt and mode 0's (the STAT interrupt
 * at every line's end, with or without mode 1's), which is what an event
 * is in the middle of a frame for most programs; then schedule(), above.
 * 0 and nothing done otherwise.
 */
// timer_sync (DX: the frame's cycle now; left as DIV / 4 now)
.macro EV_TIMER
    add dx, [gbf_div_off]            // DIV / 4 now
    mov al, [GB_IO(0x07)]                 // TAC
    test al, 4
    jz .Levt4\@
    mov cl, al
    and cl, 3
    shl cl, 1
    jnz .Levt1\@
    mov cl, 8
.Levt1\@:
    mov ax, dx
    shr ax, cl
    mov bx, [gbf_tim_last]
    shr bx, cl
    sub ax, bx
    mov bx, 0xFFFF
    shr bx, cl
    and ax, bx                          // the timer's steps since
    jz .Levt4\@
    xor bh, bh
    mov bl, [GB_IO(0x05)]                 // TIMA
    add ax, bx
.Levt2\@:
    cmp ax, 0xFF
    jbe .Levt3\@
    sub ax, 0x100
    mov bl, [GB_IO(0x06)]                 // TMA
    add ax, bx
    or byte ptr [GB_IO(0x0F)], 4
    jmp .Levt2\@
.Levt3\@:
    mov [GB_IO(0x05)], al
.Levt4\@:
    mov [gbf_tim_last], dx
.endm
    AT_EVEN
    .global gbf_event_asm
gbf_event_asm:
    xor al, al
    cmp byte ptr [gbf_ser_on], 0
    jne 9f
    mov dx, [gbf_ev_pos]
    sub dx, [gbf_cyc]                // the frame's cycle now
    cmp dx, FRAME_MC
    jae 9f
    cmp byte ptr [gb + 12], 0        // gb.lcd_on
    je 1f
    test byte ptr [GB_IO(0x41)], 0x38
    jnz ev_m0
    cmp byte ptr [gbf_vbl_done], 0
    jne 1f
    cmp dx, VBL_MC
    jb 1f
9:
    IA16_RET
1:
    EV_TIMER
    // LYC's interrupt: at the one cycle its signal rises
    mov bx, [gbf_ev_pos]
    cmp byte ptr [gb + 12], 0
    je 5f
    test byte ptr [GB_IO(0x41)], 0x40
    jz 5f
    test bx, bx
    jz 5f
    cmp bx, FRAME_MC
    jae 5f
    mov al, [GB_IO(0x45)]
    cmp al, 154
    jae 5f
7:
    mov cx, 153 * LINE_MC + 3
    test al, al
    jz 2f
    mov ah, LINE_MC
    mul ah
    inc ax
    mov cx, ax
2:
    cmp bx, cx
    jne 5f
8:
    or byte ptr [GB_IO(0x0F)], 2
5:
    mov [gbf_stat_done], bx
    jmp gbf_sched_asm
    AT_EVEN
ev_m0:
    // Mode 0's interrupt asked for (a program that sets the scroll at
    // every line), with or without mode 1's and LYC's; mode 2's, or mode
    // 1's without mode 0's, is C's. The signal (gbf_hw.c, stat_sig) rises
    // at a line's 63rd cycle, unless LYC's holds it up through the line.
    // In the vertical blank LYC's alone can rise, a cycle into its line
    // (not line 144's: mode 0 has the signal up the cycle before), and
    // not at all with mode 1's asked for: the signal stays up from line
    // 143's end. (AL is 0 here.)
    mov ch, [GB_IO(0x41)]
    test ch, 0x20
    jnz 9b
    test ch, 0x08
    jz 9b
    cmp byte ptr [gbf_vbl_done], 0
    jne 1f
    cmp dx, VBL_MC
    jae 9b
1:
    push cx
    EV_TIMER
    pop cx
    mov bx, [gbf_ev_pos]
    test bx, bx
    jz 5b
    cmp bx, FRAME_MC
    jae 5b
    cmp bx, 144 * LINE_MC
    jae 6f
    mov ax, bx
    mov cl, LINE_MC
    div cl                              // AL the line, AH the cycle in it
    cmp ah, 63
    jne 5b
    test ch, 0x40
    jz 8b
    cmp al, [GB_IO(0x45)]
    jne 8b
    jmp 5b
6:
    test ch, 0x50
    jz 5b
    test ch, 0x10
    jnz 5b
    mov al, [GB_IO(0x45)]
    cmp al, 154
    jae 5b
    cmp al, 144
    jne 7b
    jmp 5b

/*
 * The Color's DMA (gbf_hw.c, gbc_dma), its loops: from a far source to the
 * internal RAM (ES = SS). DX:AX the source, CX the destination, the count
 * on the stack. gbc_dma_pat: words, the next 4 bytes on (a pattern's pair
 * of bytes into the WS tile's planes 0 and 1); gbc_dma_m0: bytes as the
 * tile numbers of map entries (bit 8 kept but set from the count's high
 * byte for a tile below 128: the 8800h numbering); gbc_dma_m1: bytes as
 * the attributes (the entry's high byte, its bit 0 kept)
 */
// (a row of a pattern: the pair of bytes, and the solid layer, gb_video.c:
// plane 3 = NOT (plane 0 OR plane 1))
.macro DMA_PAT_ROW
    movsw
    ss mov ax, [di - 2]
    or al, ah
    not al
    ss mov [di + 1], al
    add di, 2
.endm
// (an entry of gbc_dma_c0, of gbc_dma_c1: to \out when it would change)
.macro DMA_C0_ENT out
    lodsb
    mov ah, es:[di + 1]
    and ah, 0xFE
    cmp al, 0x80
    jae 0f
    or ah, bh
0:
    cmp ax, es:[di]
    jne \out
    add di, 2
.endm
.macro DMA_C1_ENT out
    lodsb
    or bl, al
    and bh, al
    mov ah, al
    and ax, 0x0867
    shl ax, 1                   // AL: palette, flips; AH: the bank, bit 4
    shl ah, 1
    or al, ah
    xor al, es:[di + 1]
    test al, 0xFE               // (the tile's bit 8 is not this bank's)
    jnz \out
    add di, 2
.endm
    AT_ODD
    .global gbc_dma_pat
gbc_dma_pat:
    mov byte ptr ss:[gbv_pat_dirty], 1  // (gb_video.c, sprites: patterns written)
    mov bx, sp
    push ds
    push si
    push es
    push di
    ss mov bx, [bx + IA16_CALL_STACK_OFFSET(0)]
    mov si, ax
    mov ds, dx
    mov di, cx
    mov cx, bx
    push ss
    pop es
    cld
    // (patch 580: four rows to a LOOP, the odd ones first - LOOP is 5 of
    // a row's 17 cycles, and Toki Tori sends 100 patterns a frame)
    mov dx, cx
    and cx, 3
    jz 2f
1:
    DMA_PAT_ROW
    loop 1b
2:
    mov cx, dx
    shr cx, 2
    jz 9f
3:
    DMA_PAT_ROW
    DMA_PAT_ROW
    DMA_PAT_ROW
    DMA_PAT_ROW
    loop 3b
9:
    pop di
    pop es
    pop si
    pop ds
    IA16_RET 0x2

    .global gbc_dma_m0
gbc_dma_m0:
    mov bx, sp
    push ds
    push si
    push es
    push di
    ss mov bx, [bx + IA16_CALL_STACK_OFFSET(0)]
    mov si, ax
    mov ds, dx
    mov di, cx
    xor cx, cx
    mov cl, bl                  // the count; BH the 8800h bit
    push ss
    pop es
    cld
1:
    lodsb
    mov ah, es:[di + 1]
    and ah, 0xFE
    cmp al, 0x80
    jae 2f
    or ah, bh
2:
    stosw
    loop 1b
    pop di
    pop es
    pop si
    pop ds
    IA16_RET 0x2

// gbc_dma_c0, gbc_dma_c1: as gbc_dma_m0, gbc_dma_m1, nothing written:
// AX 1 if an entry would change, else 0 (gb_video.c, gbv_mp_at)
    AT_ODD
    .global gbc_dma_c0
gbc_dma_c0:
    mov bx, sp
    push ds
    push si
    push es
    push di
    ss mov bx, [bx + IA16_CALL_STACK_OFFSET(0)]
    mov si, ax
    mov ds, dx
    mov di, cx
    xor cx, cx
    mov cl, bl
    push ss
    pop es
    cld
    // (patch 580: four entries to a LOOP, the odd ones first, in the
    // order they come - Toki Tori and Crystalis send their whole screen
    // every frame, and it is here that it is found unchanged)
    mov dx, cx
    and cx, 3
    jz 2f
1:
    DMA_C0_ENT 8f
    loop 1b
2:
    mov cx, dx
    shr cx, 2
    jz 7f
3:
    DMA_C0_ENT 8f
    DMA_C0_ENT 8f
    DMA_C0_ENT 8f
    DMA_C0_ENT 8f
    loop 3b
7:
    xor ax, ax
    jmp 9f
8:
    mov ax, 1
9:
    pop di
    pop es
    pop si
    pop ds
    IA16_RET 0x2

    AT_EVEN
    .global gbc_dma_c1
gbc_dma_c1:
    mov bx, sp
    push ds
    push si
    push es
    push di
    ss mov bx, [bx + IA16_CALL_STACK_OFFSET(0)]
    mov si, ax
    mov ds, dx
    mov di, cx
    mov cx, bx
    push ss
    pop es
    cld
    mov bx, 0xFF00              // (patch 499: the bytes gone through, or-ed in BL and and-ed in BH - their priority bit, gbv_pri_or)
    // (patch 580: four entries to a LOOP, as gbc_dma_c0)
    mov dx, cx
    and cx, 3
    jz 2f
1:
    DMA_C1_ENT 8f
    loop 1b
2:
    mov cx, dx
    shr cx, 2
    jz 7f
3:
    DMA_C1_ENT 8f
    DMA_C1_ENT 8f
    DMA_C1_ENT 8f
    DMA_C1_ENT 8f
    loop 3b
7:
    xor ax, ax
    jmp 9f
8:
    mov ax, 1
9:
    ss mov [gbv_pri_or], bx
    pop di
    pop es
    pop si
    pop ds
    IA16_RET 0x2

/*
 * (patch 601) uint16_t gbc_dma_same(const void __far *src, uint16_t sh,
 * uint16_t n): 1 if the n bytes at src (n even) are the ones at the
 * SRAM's offset sh, the copy gbc_dma_keep made of a DMA's bytes.
 * void gbc_dma_keep(const void __far *src, uint16_t sh, uint16_t n).
 * DX:AX the source, CX the offset, n on the stack. The RAM window is the
 * cartridge's SRAM while the game runs (gbf_plat_ram).
 */
    .global gbc_dma_same
gbc_dma_same:
    mov bx, sp
    push ds
    push si
    push es
    push di
    ss mov bx, [bx + IA16_CALL_STACK_OFFSET(0)]
    mov si, ax
    mov ds, dx
    mov di, cx
    mov cx, bx
    shr cx, 1
    mov ax, 0x1000
    mov es, ax
    cld
    xor ax, ax
    repe cmpsw
    jne .Ldsh_no
    inc ax
.Ldsh_no:
    pop di
    pop es
    pop si
    pop ds
    IA16_RET 0x2
    .global gbc_dma_keep
gbc_dma_keep:
    mov bx, sp
    push ds
    push si
    push es
    push di
    ss mov bx, [bx + IA16_CALL_STACK_OFFSET(0)]
    mov si, ax
    mov ds, dx
    mov di, cx
    mov cx, bx
    shr cx, 1
    mov ax, 0x1000
    mov es, ax
    cld
    rep movsw
    pop di
    pop es
    pop si
    pop ds
    IA16_RET 0x2

    .global gbc_dma_m1
gbc_dma_m1:
    mov bx, sp
    push ds
    push si
    push es
    push di
    ss mov bx, [bx + IA16_CALL_STACK_OFFSET(0)]
    mov si, ax
    mov ds, dx
    mov di, cx
    mov cx, bx                  // the count
    push ss
    pop es
    cld
1:
    lodsb
    mov ah, al
    and al, 0x67
    shl al, 1                   // palette, flips
    and ah, 0x08
    shl ah, 1
    shl ah, 1                   // the bank: bit 5
    or al, ah
    mov ah, es:[di + 1]
    and ah, 1                   // (the tile's bit 8 kept)
    or al, ah
    mov es:[di + 1], al
    add di, 2
    loop 1b
    pop di
    pop es
    pop si
    pop ds
    IA16_RET 0x2

/*
 * uint16_t gbc_dma_pri(const void __far *src, uint16_t dst, uint16_t n)
 * (patch 499): the priority bits of n times 16 attribute bytes - bit 7 of
 * each - as n words at dst in the internal RAM (GB_BGPRI: a bit an entry,
 * the first byte's the lowest). Returns the words or-ed.
 */
    .global gbc_dma_pri
gbc_dma_pri:
    mov bx, sp
    push ds
    push si
    push di
    push bp
    ss mov bp, [bx + IA16_CALL_STACK_OFFSET(0)]     // the count
    mov si, ax
    mov ds, dx
    mov di, cx
    xor dx, dx
    cld
1:
    mov cx, 8
2:
    lodsw
    shl al, 1                   // (bit 7: the carry)
    rcr bx, 1                   // (after 16, the first byte's is bit 0)
    shl ah, 1
    rcr bx, 1
    loop 2b
    ss mov [di], bx
    or dx, bx
    add di, 2
    dec bp
    jnz 1b
    mov ax, dx
    pop bp
    pop di
    pop si
    pop ds
    IA16_RET 0x2

/*
 * void gbv_copy32(uint16_t *dst, const uint16_t *src): a tile's planes 0
 * and 1 in the internal RAM, planes 2 and 3 cleared (gb_video.c, sprites:
 * the sprites' copies; the solid layer's plane 3 is the background's only)
 */
    .global gbv_same32
/*
 * uint8_t gbv_same32(const uint16_t *a, const uint16_t *b): 1 if two tiles'
 * planes 0 and 1 are the same (sprites(), patch 413: _fmemcmp took 4.8% of
 * Link's Awakening DX's time; planes 0 and 1 only since the solid layer)
 */
gbv_same32:
    push si
    push di
    push es
    push ds
    pop es
    mov di, ax
    mov si, dx
    mov cx, 8
    cld
2:
    cmpsw
    jne 3f
    inc si
    inc si
    inc di
    inc di
    loop 2b
    mov al, 1
    jmp 1f
3:
    mov al, 0
1:
    pop es
    pop di
    pop si
    IA16_RET

    .global gbv_copy32
gbv_copy32:
    push si
    push di
    push es
    push ds
    pop es
    mov di, ax
    mov si, dx
    mov cx, 8
    cld
    xor ax, ax
1:
    movsw
    stosw
    inc si
    inc si
    loop 1b
    pop es
    pop di
    pop si
    IA16_RET

/*
 * uint8_t gbv_spr_copies(uint16_t *s, uint16_t n, uint8_t *taken)
 * (patch 507 as gbv_spr_kept, for the sprites that keep their copy; patch
 * 511, the ones that get another too): the loop of gb_video.c's
 * sprites() for the WS sprites at s, n's low byte of them, as long as
 * each one's tile has or gets its copy here.
 * - The tile's place among the copies (SPR_SLOT) is that tile's
 *   (gbv_spr_owner) and is taken already this frame, or no pattern was
 *   written since the copy was last found the same (n's high byte 0), or
 *   the copy's planes 0 and 1 are the tile's now: the place is marked in
 *   taken (a bit each).
 * - The copy is no longer the tile's pattern and the WS is not showing
 *   its place (gbv_spr_shown, GB_SPR_FRONT): the copy is made again
 *   where it is.
 * - It is showing it, or the tile has no place: the first place free
 *   and not on the screen, from the tile's number modulo the places on
 *   (gbv_spr_free's), becomes the tile's and the copy is made there. The
 *   place left is no tile's.
 * The sprite's tile is then the copy's. Returns the sprites done: all,
 * or those before the first for which no such place is free
 * (gbv_spr_full bit 0, set here) - that one is sprites()'s: a place with
 * the same pattern, the other bank's, one on the screen.
 * In C a sprite with a new pattern took some 600 cycles, and Donkey Kong
 * Country has 28 of them in every frame of a level.
 */
    AT_EVEN
.Lsk_took_j:
    jmp .Lsk_took               // (patch 602: as the next two)
    AT_EVEN
.Lsk_hint_j:
    jmp .Lsk_hint               // (patch 599: as the next one)
    AT_EVEN
.Lsk_new_j:
    jmp .Lsk_new                // (too far for the loop's first two jumps: patch 515)
    .global gbv_spr_copies
gbv_spr_copies:
    push si
    push di
    push bp
    push es
    push ds
    pop es                      // (for the copies made)
    cld
    push dx                     // (the count: what is left of it comes off below)
    mov si, ax
    mov di, cx
    test dl, dl
    jz .Lsk_out
.Lsk_loop:
    mov bx, [si]
    and bx, 0x1FF
    mov bp, bx                  // the sprite's tile (bit 8: bank 1's)
    mov bl, [bx + GB_SPR_SLOT]
    xor bh, bh                  // its place among the copies, if it has one
    cmp bl, GB_SPR_COPIES
    jae .Lsk_new_j
    shl bx, 1
    cmp [bx + gbv_spr_owner], bp
    jne .Lsk_hint_j
    shr bx, 1
    mov cx, bx
    and cl, 7
    mov al, 1
    shl al, cl                  // AL = the place's bit in taken,
    mov cx, bx                  // CX = the place
    shr bx, 3
    test [bx + di], al
    jnz .Lsk_took_j             // (looked at already this frame)
    test dh, dh
    jz .Lsk_take                // (no pattern written since it was found the same)
    // the copy's planes 0 and 1 against the tile's
    push si
    push di
    mov di, cx
    shl di, 5
    mov si, bp
    shl si, 5
    test si, 0x2000
    jz .Lsk_b0
    add si, 0x2000              // (bank 1's: WS tiles 512 up)
.Lsk_b0:
    .irp k, 0, 4, 8, 12, 16, 20, 24, 28
    mov bp, [si + GB_TILES + \k]
    cmp bp, [di + GB_TILES + GB_SPR_COPY * 32 + \k]
    jne .Lsk_diff
    .endr
    pop di
    pop si
.Lsk_take:
    or [bx + di], al
.Lsk_use:
    add cx, GB_SPR_COPY
    mov ax, [si]
    and ax, 0xFE00
    or ax, cx
    mov [si], ax
    add si, 4
    dec dl
    jnz .Lsk_loop
.Lsk_out:
    pop ax                      // the sprites done: the count less the ones left
    sub al, dl
    pop es
    pop bp
    pop di
    pop si
    IA16_RET
// (patch 599) The tile's place is another tile's now, or no tile's - but
// the copy there may still be this tile's pattern: it is, whenever a
// search found the place for the tile (gb_video.c, gbv_spr_twin, which
// writes the place and no owner) and nothing was copied there since.
// Shantae draws the title's figure into bank 0 and bank 1 by turns, a
// frame each, the same pieces under other numbers: 29 tiles a frame came
// here, found no place free, and went through sprites() to the search -
// the pattern's hash and the places gone through, 1,300 cycles a tile, a
// sixth of the frame - to be given the place they had. The copy against
// the pattern first (60 cycles): the same, and not a place waiting for
// the vertical blank's copy (GB_SPR_LBITS: its copy is about to be
// another), the place is taken as it is. BX = the place * 2.
.Lsk_hnew:
    jmp .Lsk_new
.Lsk_hint:
    shr bx, 1
    mov cx, bx
    and cl, 7
    mov al, 1
    shl al, cl                  // AL = the place's bit,
    mov cx, bx                  // CX = the place
    shr bx, 3
    test [bx + GB_SPR_LBITS], al
    jnz .Lsk_hnew
    push si
    push di
    mov di, cx
    shl di, 5
    mov si, bp
    shl si, 5
    test si, 0x2000
    jz .Lsk_h0
    add si, 0x2000              // (bank 1's: WS tiles 512 up)
.Lsk_h0:
    .irp k, 0, 4, 8, 12, 16, 20, 24, 28
    mov bp, [si + GB_TILES + \k]
    cmp bp, [di + GB_TILES + GB_SPR_COPY * 32 + \k]
    jne .Lsk_hno
    .endr
    pop di
    pop si
    or [bx + di], al
    // (patch 602) The place stays its owner's. Patch 599 made it this
    // tile's, so that the owner - a sprite further on in this table -
    // would not find it taken and use it unlooked at; but sprites()
    // gives a tile with no place free the place of the other bank's
    // tile of the same number only while that tile owns it, and Shantae's
    // File Select, 76 pieces in 78 places, then had 20 to 26 of them
    // given any place not taken, for a frame, at every change of its
    // figure: other pieces' pictures all over her (Gio, on the console).
    // The place is marked instead (GB_SPR_HBITS: taken through a hint,
    // or by the search - gb_video.c), and its owner, finding it taken
    // and marked, has the copy compared: .Lsk_took.
    // A place that is no tile's (its owner forgotten: gbv_spr_forget,
    // .Lsk_move) does become this tile's - there is no owner to wrong,
    // and the tile is back on the short way at its next frame, not here
    // for a comparison at each (Wario Land 3, Mario Tennis: a third of a
    // percent of the frame).
    push bx
    mov bx, cx
    shl bx, 1
    cmp word ptr [bx + gbv_spr_owner], 0xFFFF
    jne .Lsk_hmark
    mov bp, [si]
    and bp, 0x1FF
    mov [bx + gbv_spr_owner], bp
    pop bx
    jmp .Lsk_use
.Lsk_hmark:
    pop bx
    or [bx + GB_SPR_HBITS], al
    jmp .Lsk_use
// (patch 602) The tile's own place, taken already this frame: by this
// tile, and there is nothing to look at; or by another tile whose hint or
// search found its pattern there (GB_SPR_HBITS) - then the copy is that
// tile's pattern for sure and this one's only if they are the same. The
// same: used. Another: the place is that tile's for this frame, no
// tile's from now on, and this one gets a place as one that has none.
// BX = the place >> 3, AL = its bit, CX = the place, BP = the tile.
.Lsk_took:
    test [bx + GB_SPR_HBITS], al
    jz .Lsk_took_use
    push si
    push di
    mov di, cx
    shl di, 5
    mov si, bp
    shl si, 5
    test si, 0x2000
    jz .Lsk_t0
    add si, 0x2000              // (bank 1's: WS tiles 512 up)
.Lsk_t0:
    .irp k, 0, 4, 8, 12, 16, 20, 24, 28
    mov bp, [si + GB_TILES + \k]
    cmp bp, [di + GB_TILES + GB_SPR_COPY * 32 + \k]
    jne .Lsk_tno
    .endr
    pop di
    pop si
.Lsk_took_use:
    jmp .Lsk_use
.Lsk_tno:
    pop di
    pop si
    mov bp, [si]
    and bp, 0x1FF               // (the tile again: BP was the compare's)
    jmp .Lsk_move
.Lsk_hno:
    pop di
    pop si
    mov bp, [si]
    and bp, 0x1FF               // (the tile again: BP was the compare's)
    jmp .Lsk_new
.Lsk_diff:
    pop di
    pop si
    mov bp, [si]
    and bp, 0x1FF               // (the tile again: BP was the compare's)
    // another pattern. In a place the WS is not showing: made again there
    test [bx + gbv_spr_shown], al
    jnz .Lsk_move
    test [bx + GB_SPR_FRONT], al
    jnz .Lsk_move
    or [bx + di], al
    mov bx, cx
    mov byte ptr [bx + GB_SPR_HASH], 0xFF
    call .Lsk_copy
    jmp .Lsk_use
    AT_EVEN
.Lsk_move:
    // ... in one it may be showing: that place is no tile's now
    mov bx, cx
    shl bx, 1
    mov word ptr [bx + gbv_spr_owner], 0xFFFF
.Lsk_new:
    // a place for the copy of the tile in BP
    test byte ptr [gbv_spr_full], 1
    jnz .Lsk_out                // (none was free before: none is now)
    mov ax, bp
    mov cl, GB_SPR_COPIES
    div cl
    mov al, ah                  // (looked for from the tile's number modulo the places)
    push dx
    mov dx, di
    mov cl, 1
    call .Lfr_near
    pop dx
    cmp al, GB_SPR_COPIES
    jae .Lsk_none
    xor ah, ah
    mov bx, ax
    mov cx, ax
    and cl, 7
    mov al, 1
    shl al, cl
    mov cx, bx                  // CX = the place, AL = its bit
    mov [bp + GB_SPR_SLOT], cl
    mov byte ptr [bx + GB_SPR_HASH], 0xFF   // (not worked out yet)
    shl bx, 1
    mov [bx + gbv_spr_owner], bp
    shr bx, 4
    or [bx + di], al
    call .Lsk_copy
    jmp .Lsk_use
.Lsk_none:
    or byte ptr [gbv_spr_full], 1
    jmp .Lsk_out
// the tile BP's planes 0 and 1 to the copies' place CX, planes 2 and 3
// clear (as gbv_copy32); AX lost
    AT_EVEN
.Lsk_copy:
    push si
    push di
    push cx
    mov di, cx
    shl di, 5
    add di, GB_TILES + GB_SPR_COPY * 32
    mov si, bp
    shl si, 5
    test si, 0x2000
    jz .Lsk_c0
    add si, 0x2000
.Lsk_c0:
    add si, GB_TILES
    xor ax, ax
    mov cx, 8
.Lsk_c1:
    movsw
    stosw
    add si, 2
    loop .Lsk_c1
    pop cx
    pop di
    pop si
    ret

/*
 * uint8_t gbv_spr_hash(const uint16_t *p) (patch 511; spr_hash in
 * gb_video.c until then): a pattern's hash, of its 8 rows' planes 0 and
 * 1; 0-FEh.
 * uint8_t gbv_spr_twin(const uint16_t *src, uint8_t h, const uint8_t
 * *late) (patch 511; a loop of sprites(), 60 cycles a place): the first
 * of the copies' places, not one in late (a bit each), whose copy is the
 * pattern at src, h its hash; GB_SPR_COPIES if none is. By the places'
 * hashes (GB_SPR_HASH; one not known, FFh, is worked out and kept), then
 * by the patterns.
 */
    .global gbv_spr_hash
gbv_spr_hash:
    push si
    mov si, ax
    call .Lsp_hash
    pop si
    IA16_RET
// AL = the hash of the pattern at SI; SI, CX, AH lost
.Lsp_hash:
    xor ax, ax
    mov cx, 8
.Lsp_h1:
    rol ax, 3
    xor ax, [si]
    add si, 4
    loop .Lsp_h1
    xor al, ah
    cmp al, 0xFF
    jne .Lsp_h2
    dec al
.Lsp_h2:
    ret

    .global gbv_spr_twin
gbv_spr_twin:
    push si
    push di
    push bp
    mov bp, ax                  // the pattern
    mov dh, dl                  // DH = its hash
    mov di, cx
    xor bx, bx                  // BX = the place
.Ltw_loop:
    mov al, [bx + GB_SPR_HASH]
    cmp al, dh
    je .Ltw_hit
    cmp al, 0xFF
    je .Ltw_new
.Ltw_next:
    inc bx
    cmp bl, GB_SPR_COPIES
    jb .Ltw_loop
.Ltw_out:
    mov ax, bx
    pop bp
    pop di
    pop si
    IA16_RET
.Ltw_new:
    // (its hash not known: worked out, unless the place is in late)
    call .Ltw_late
    jnz .Ltw_next
    mov si, bx
    shl si, 5
    add si, GB_TILES + GB_SPR_COPY * 32
    call .Lsp_hash
    mov [bx + GB_SPR_HASH], al
    cmp al, dh
    jne .Ltw_next
    jmp .Ltw_same
.Ltw_hit:
    call .Ltw_late
    jnz .Ltw_next
.Ltw_same:
    // the same hash: the same pattern?
    push di
    mov si, bx
    shl si, 5
    mov di, bp
    .irp k, 0, 4, 8, 12, 16, 20, 24, 28
    mov ax, [si + GB_TILES + GB_SPR_COPY * 32 + \k]
    cmp ax, [di + \k]
    jne .Ltw_diff
    .endr
    pop di
    jmp .Ltw_out
.Ltw_diff:
    pop di
    jmp .Ltw_next
// is the place BX in late? Not: the zero flag. AL, CX lost
.Ltw_late:
    push bx
    mov cx, bx
    and cl, 7
    mov al, 1
    shl al, cl
    shr bx, 3
    test [bx + di], al
    pop bx
    ret

/*
 * void gbv_spr_forget(const uint8_t *taken) (patch 507; 3,000 cycles in
 * C, in every frame a pattern is written in): the copies' places that are
 * not in taken (a bit each, GB_SPR_COPIES of them) have no owner and no
 * known hash from here - gb_video.c, sprites()
 */
    AT_ODD
    .global gbv_spr_forget
gbv_spr_forget:
    push si
    push di
    push es
    push ds
    pop es
    cld
    mov si, ax
    mov di, offset gbv_spr_owner
    mov bx, GB_SPR_HASH
    mov dx, GB_SPR_COPIES
.Lsf_byte:
    lodsb                       // eight places' bits
    mov cx, 8
    cmp dx, cx
    jae .Lsf_n
    mov cx, dx                  // (the last byte's: fewer)
.Lsf_n:
    sub dx, cx
    test al, al
    jnz .Lsf_bits
    // (none of them taken: all at once)
    push cx
    mov ax, 0xFFFF
    rep stosw
    pop cx
    xchg di, bx
    rep stosb
    xchg di, bx
    jmp .Lsf_next
.Lsf_bits:
    shr al, 1
    jc .Lsf_kept
    mov word ptr [di], 0xFFFF
    mov byte ptr [bx], 0xFF
.Lsf_kept:
    add di, 2
    inc bx
    loop .Lsf_bits
.Lsf_next:
    test dx, dx
    jnz .Lsf_byte
    pop es
    pop di
    pop si
    IA16_RET

/*
 * uint8_t gbv_spr_free(uint8_t j, const uint8_t *taken, uint8_t shown)
 * (patch 507): the first of the copies' places, from j on and round to
 * j again, that is not in taken (a bit a place) nor - shown not 0 - in
 * gbv_spr_shown or GB_SPR_FRONT, the places the WS may be showing;
 * GB_SPR_COPIES when there is none. gb_video.c's sprites() looked for it
 * a place at a time, 60 cycles each: Donkey Kong Country, whose every
 * sprite has another pattern at every frame of a level, went through 345
 * places a frame, a ninth of its time. Here by the byte: a byte's places
 * all in use are passed over at once. (sprites() also no longer looks
 * again in a frame once there was none.)
 */
    .global gbv_spr_free
gbv_spr_free:
    call .Lfr_near
    IA16_RET
// (the same from gbv_spr_copies: AL, DX and CL as the function's; AX, BX,
// CX, DX lost)
    AT_EVEN
.Lfr_near:
    push si
    push di
    mov si, dx
    mov dl, cl                  // DL: not 0, the places on the screen passed over too
    mov dh, GB_SPR_COPIES       // DH: the places still to look at
    xor ah, ah
    mov di, ax                  // DI: the place
.Lfr_piece:
    // the places from DI to the end of its byte, to the last place or as
    // many as are left to look at: AH of them, their bits AL's lowest
    mov bx, di
    shr bx, 3
    mov al, [bx + si]
    test dl, dl
    jz .Lfr_bits
    or al, [bx + gbv_spr_shown]
    or al, [bx + GB_SPR_FRONT]
.Lfr_bits:
    // (a whole byte, all its places in use: on to the next)
    cmp al, 0xFF
    jne .Lfr_part
    test di, 7
    jnz .Lfr_part
    cmp dh, 8
    jb .Lfr_part
    cmp di, GB_SPR_COPIES - 8
    ja .Lfr_part
    add di, 8
    sub dh, 8
    jnz .Lfr_piece
    jmp .Lfr_none
    AT_EVEN
.Lfr_part:
    mov cx, di
    and cl, 7
    shr al, cl
    mov ah, 8
    sub ah, cl
    mov bx, GB_SPR_COPIES
    sub bx, di
    cmp ah, bl
    jbe .Lfr_n1
    mov ah, bl
.Lfr_n1:
    cmp ah, dh
    jbe .Lfr_n2
    mov ah, dh
.Lfr_n2:
    mov cl, ah
    mov bl, 1
    shl bl, cl
    dec bl                      // (AH ones)
    mov bh, al
    and bh, bl
    cmp bh, bl
    jne .Lfr_in                 // (one of them is free)
    mov cl, ah
    xor ch, ch
    add di, cx
    cmp di, GB_SPR_COPIES
    jb .Lfr_on
    xor di, di                  // (round)
.Lfr_on:
    sub dh, ah
    jnz .Lfr_piece
.Lfr_none:
    mov di, GB_SPR_COPIES
    jmp .Lfr_out
    AT_EVEN
.Lfr_in:
    shr al, 1
    jnc .Lfr_out
    inc di
    jmp .Lfr_in
    AT_EVEN
.Lfr_out:
    mov ax, di
    pop di
    pop si
    ret

/*
 * void gbv_pri_spr(uint16_t *s, uint16_t n) (patch 507; 160 cycles a
 * sprite in C): the loop of gb_video.c's pri_sprites() - of the WS
 * sprites at s (n's low byte of them), the ones in front of screen 2
 * whose middle is over a tile of the background or the window that has
 * the priority bit (GB_BGPRI) are put behind it. The tile: by the scroll
 * and the window of the frame's list (GB_RAW, gbv_raw_n) at the sprite's
 * line. n's high byte: the first line with such tiles, the sprites above
 * it passed over (0: none are).
 */
    AT_EVEN
    .global gbv_pri_spr
gbv_pri_spr:
    push si
    push di
    push bp
    mov si, ax
    test dl, dl
    jz .Lps_done
    add dh, 56                  // (56 from here: no sprite passed over)
    mov di, GB_RAW              // DI: the list's entry the last sprite's line was in,
    mov ch, 255                 // CH: the line the next one starts at,
    mov al, [gbv_raw_n]         // BP: the last entry
    dec al
    xor ah, ah
    shl ax, 3
    add ax, GB_RAW
    mov bp, ax
    cmp bp, di
    je .Lps_loop
    mov ch, [di + 8]
.Lps_loop:
    test byte ptr [si + 1], 0x20
    jz .Lps_next_j              // (behind already)
    mov ax, [si + 2]            // AL = Y, AH = X
    add al, 4                   // the piece's middle line
    cmp dh, 56
    je .Lps_x
    // (above the first of those lines; a piece half out at the top is at
    // 200 and more here)
    mov bl, al
    add bl, 56
    cmp bl, dh
    jb .Lps_next
.Lps_x:
    sub ah, 28
    cmp ah, 160
    jb .Lps_y
    // (a piece half out of the picture: the cell of its part in view)
    cmp ah, 208
    mov ah, 0
    jae .Lps_y
    mov ah, 159
.Lps_y:
    cmp al, 144
    jb .Lps_line
    cmp al, 200
    mov al, 0
    jae .Lps_line
    mov al, 143
.Lps_line:
    cmp al, [di]
    jb .Lps_seek
    cmp al, ch
    jae .Lps_seek
.Lps_at:
    mov bx, [di + 1]            // BL = LCDC, BH = SCX
    test bl, 1
    jz .Lps_next
    test bl, 0x20
    jz .Lps_bg
    cmp al, [di + 4]            // (WY)
    jb .Lps_bg
    mov cl, ah
    add cl, 7
    cmp cl, [di + 5]            // (WX)
    jb .Lps_bg
    sub cl, [di + 5]
    mov ah, cl
    sub al, [di + 4]
    and bl, 0x40
    jmp .Lps_cell
.Lps_next_j:
    jmp .Lps_next               // (too far for the loop's first jump: patch 515)
    AT_EVEN
.Lps_bg:
    add ah, bh
    add al, [di + 3]            // (SCY)
    and bl, 0x08
.Lps_cell:
    // AL = the line in the map, AH = the column, in pixels; BL not 0: the
    // second map. The cell's bit: byte 4 x row + column / 8 (100h up for
    // the second map), bit column & 7
    mov cl, ah
    shr cl, 3
    and cl, 7
    inc cl                      // (the bit shifted out: the carry)
    shr ah, 6
    shr al, 1
    and al, 0x7C
    add al, ah
    cmp bl, 1
    sbb bh, bh
    inc bh                      // (1: the second map)
    mov bl, al
    mov al, [bx + GB_BGPRI]
    shr al, cl
    jnc .Lps_next
    and byte ptr [si + 1], 0xDF
.Lps_next:
    add si, 4
    dec dl
    jnz .Lps_loop
.Lps_done:
    pop bp
    pop di
    pop si
    IA16_RET
.Lps_seek:
    // (the sprites come by X or by the OAM's order, not by line: the
    // entry is sought when the line is another's - on from the last one
    // when it is further down, from the first when it is further up)
    cmp al, [di]
    jae .Lps_fw
    mov di, GB_RAW
.Lps_fw:
    cmp di, bp
    jae .Lps_last
    mov ch, [di + 8]
    cmp ch, al
    ja .Lps_at
    add di, 8
    jmp .Lps_fw
.Lps_last:
    mov ch, 255
    jmp .Lps_at
