/**
 * gbswan - the recompiler's assembly: how translated code is entered and
 * left, and the routines it calls (copied to the start of every bank of
 * translated code, so that the calls are near ones). GB-ABI.md.
 *
 * In translated code: AL = A, AH = the flags when they are not in the
 * V30MZ's own (ZF = Z, AF = H, CF = C at LAHF's bits; N is drc_n, 0 or
 * 40h), CX = BC, DX = DE, BX = HL, BP = SP; SI, DI, ES are free; DS = SS =
 * 0. A Game Boy address from 8000h up, but for the cartridge's RAM, is
 * the internal RAM 6000h lower.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <wonderful.h>
#include <ws.h>
#include "gb_map.h"

// The Color's work RAM banks mapped (gbf_hw.c, gbc_wmap; GBCSWAN-PLAN-
// REVIEW.md, G): D000h-DFFFh not at the rule's place but in the
// cartridge's SRAM, ES = gbc_wseg with the Game Boy's address as the
// offset. A jump to tgt when reg is such an address (after the echo's
// folding) and the banks are mapped
.macro WMAPPED reg, tgt
    cmp byte ptr [gbc_wmap], 0
    je .Lwm\@
    cmp \reg, 0xD000
    jb .Lwm\@
    cmp \reg, 0xE000
    jb \tgt
.Lwm\@:
.endm
// AT_EVEN, AT_ODD: what follows starts at an even or at an odd address, by
// a byte never run before it when one is needed - so only where nothing
// falls into what follows: after a jmp or a ret. A jump, a call or a
// return to an odd address takes the console a cycle more than one to an
// even address, and where a stretch of code starts decides which of the
// places jumped to in it are even. host/gbpar.py counts the landings of
// the simulator's runs in each stretch and says which start is the
// better one (patch 515); after a change that moves code inside a
// stretch, run it again. (The routines' addresses are counted from
// drc_stubs: they run at the start of each bank of translated code.)
.macro AT_EVEN
    .balign 2, 0x90
.endm
.macro AT_ODD
    .balign 2, 0x90
    nop
.endm
#include "gb_drc.h"

    .arch   i186
    .code16
    .intel_syntax noprefix

    .section .text, "ax"

// void gbd_enter(uint16_t off, uint16_t seg): AX, DX
    .global gbd_enter
gbd_enter:
    push bp
    push si
    push di
    push es
    push dx
    push ax
    mov al, ss:[gb + GB_A]
    mov ah, ss:[drc_ah]
    mov cx, ss:[gb + GB_BC]
    mov dx, ss:[gb + GB_DE]
    mov bx, ss:[gb + GB_HL]
    mov bp, ss:[gb + GB_SP]
    mov di, ss:[gbf_cyc]        // (the cycles left: in DI while translated code runs, gb_drc.c, cyc_store)
    retf
    .global gbd_leave
gbd_leave:
    pop es
    pop di
    pop si
    pop bp
    IA16_RET

/* ---- the routines: position independent, entered by the jumps at the
   start (gb_drc.h: ST_*) ---- */

    .section .fartext.gbdrc, "ax"
    AT_EVEN
    .global drc_stubs
drc_stubs:
    .byte 0xE9
    .word s_exit - . - 2
    .byte 0xE9
    .word s_exit_dyn - . - 2
    .byte 0xE9
    .word s_rd - . - 2
    .byte 0xE9
    .word s_rdt - . - 2
    .byte 0xE9
    .word s_wrt - . - 2
    .byte 0xE9
    .word s_push - . - 2
    .byte 0xE9
    .word s_pop - . - 2
    .byte 0xE9
    .word s_push_af - . - 2
    .byte 0xE9
    .word s_pop_af - . - 2
    .byte 0xE9
    .word s_inc_hl - . - 2
    .byte 0xE9
    .word s_dec_hl - . - 2
    .byte 0xE9
    .word s_skip_line - . - 2
    .byte 0xE9
    .word s_skip_mode - . - 2
    .byte 0xE9
    .word s_p1 - . - 2
    .byte 0xE9
    .word s_daa - . - 2
    .byte 0xE9
    .word s_stat_e - . - 2
    .byte 0xE9
    .word s_ly_e - . - 2
    .byte 0xE9
    .word s_wait_stat - . - 2
    .byte 0xE9
    .word s_delay_bc - . - 2
    .byte 0xE9
    .word s_exit_dyn_f - . - 2
    .byte 0xE9
    .word s_copy0 - . - 2
    .byte 0xE9
    .word s_copy1 - . - 2
    .byte 0xE9
    .word s_copy2 - . - 2
    .byte 0xE9
    .word s_copy3 - . - 2
    .byte 0xE9
    .word s_copy4 - . - 2
    .byte 0xE9
    .word s_fill0 - . - 2
    .byte 0xE9
    .word s_skip_hl - . - 2
    .byte 0xE9
    .word s_vreg - . - 2
    .byte 0xE9
    .word s_bankx - . - 2
    .byte 0xE9
    .word s_bank0 - . - 2
    .byte 0xE9
    .word s_wrv - . - 2
    .byte 0xE9
    .word s_far - . - 2
    .byte 0xE9
    .word s_fill1 - . - 2
    .byte 0xE9
    .word s_exit_time - . - 2
    .byte 0xE9
    .word s_lookup - . - 2
    .byte 0xE9
    .word s_dyn_first - . - 2
    .byte 0xE9
    .word s_dyn_first_l - . - 2
    .byte 0xE9
    .word s_dyn_first_c - . - 2
    .byte 0xE9
    .word s_wait_stat2 - . - 2
    .byte 0xE9
    .word s_fill2 - . - 2
    .byte 0xE9
    .word s_copy5 - . - 2
    .byte 0xE9
    .word s_cpd - . - 2
    .byte 0xE9
    .word s_unr_de - . - 2
    .byte 0xE9
    .word s_unr_bc - . - 2
    .byte 0xE9
    .word s_delay_bc8 - . - 2
    .byte 0xE9
    .word s_copy6 - . - 2
    .byte 0xE9
    .word s_copye - . - 2
    .byte 0xE9
    .word s_skip_ly - . - 2
    .byte 0xE9
    .word s_fill4 - . - 2
    .byte 0xE9
    .word s_fill4s - . - 2
    .byte 0xE9
    .word s_wait_lcg - . - 2
    .byte 0xE9
    .word s_fill4c - . - 2
    .byte 0xE9
    .word s_map_row - . - 2
    .byte 0xE9
    .word s_map_col - . - 2
    .byte 0xE9
    .word s_rect - . - 2

// An exit to an address found as the program runs (RET, JP (HL)), the
// first time it is taken (gb_drc.c, exit_dyn: "cmp si, where it went
// first / jne / jmp far to that block" - four exits in five go where they
// first went, and s_lookup is 42 cycles on the console). The call's
// return address says which exit: the dispatcher finds the block, writes
// the address and the jump into the exit and makes this call a jump to
// s_lookup (the code's room is written from C: gbd_run_frame).
s_dyn_first:
    pop word ptr [drc_dlink]
    mov byte ptr [drc_dlink_l], 0
    jmp 1f
s_dyn_first_l:
    pop word ptr [drc_dlink]
    mov byte ptr [drc_dlink_l], 1
    jmp 1f
s_dyn_first_c:
    pop word ptr [drc_dlink]
    mov byte ptr [drc_dlink_l], 2
1:
    mov [drc_dlink_seg], cs
    mov [gbf_cyc], di
    mov [gb + GB_PC], si
    jmp s_exit_slow

// leave for the address in SI. When there are cycles left and the
// address is in ROM, the block is looked for here: the table's first
// place for it (gb_drc.c: hash), and if it is there the jump is made
// through the table, without the dispatcher. (After EI the translator
// does not come here: gb_drc.c, after_ei)
// (The cycles left come in DI and stay there: translated code does not
// put them in gbf_cyc for this - gb_drc.c, cyc_store. ES holds them while
// DI is the index; only the ways that go further write gbf_cyc.)
.Ls_exit_time_j:
    jmp s_exit_time             // (too far for the jump below: patch 515)
    AT_EVEN
s_exit_dyn:
    test di, di
s_exit_dyn_f:
    jle .Ls_exit_time_j
s_lookup:
    // first the two small tables in the internal RAM (512 places each,
    // by the address' low bits; filled below): the first ROM area's has
    // no bank to compare (it is emptied if that bank ever changes)
    // (patch 543, dynamic regions - gb_drc.c: with more regions than
    // one each has its share of the two small tables, a half or a
    // quarter, and its copies of these routines have that share's mask
    // and place in the instructions marked here - the word that ends
    // each one, drc_rc_sites below; gb_drc.c, rc_patch. With one region
    // they are as written)
    mov es, di
    cmp si, 0x4000
    jae 4f
    mov di, si
    shl di, 3
    and di, GB_RC_MASK
.Lrc_m0:
    cmp [di + DRC_RC0], si
.Lrc_d0:
    jne 5f
    mov si, di
    mov di, es
    jmp far ptr [si + DRC_RC0 + 4]
.Lrc_d1:
    AT_EVEN
4:
    test si, si
    js 6f
    mov di, si
    shl di, 3
    and di, GB_RC_MASK
.Lrc_m1:
    cmp [di + DRC_RCX], si
.Lrc_d2:
    jne 5f
    mov si, [di + DRC_RCX + 2]
.Lrc_d3:
    cmp si, [drc_keyx]
    mov si, [di + DRC_RCX]
.Lrc_d4:
    jne 5f
    mov si, di
    mov di, es
    jmp far ptr [si + DRC_RCX + 4]
.Lrc_d5:
    AT_EVEN
6:
    mov [gbf_cyc], es
    jmp s_lookup_ram
    AT_EVEN
5:
    mov [gbf_cyc], es
    // the blocks' table: its first place for the address
    mov di, si
    shr di, 6
    xor di, si
    mov es, [drc_tseg]
    cmp si, 0x4000
    jb 1f
    xor di, [drc_hashx]
    and di, 8191
    shl di, 3
    cmp es:[di], si
    jne 9f
    push ax
    mov ax, [drc_keyx]
    cmp es:[di + 2], ax
    jne 8f
    push bx
    mov bx, si
    shl bx, 3
    and bx, GB_RC_MASK
.Lrc_m2:
    add bx, DRC_RCX
.Lrc_d6:
    jmp 2f
    AT_EVEN
1:
    xor di, [drc_hash0]
    and di, 8191
    shl di, 3
    cmp es:[di], si
    jne 9f
    push ax
    mov ax, [drc_key0]
    cmp es:[di + 2], ax
    jne 8f
    push bx
    mov bx, si
    shl bx, 3
    and bx, GB_RC_MASK
.Lrc_m3:
    add bx, DRC_RC0
.Lrc_d7:
2:
    // found: into the small table, and there
    mov [bx], si
    mov [bx + 2], ax
    mov ax, es:[di + 4]
    mov [bx + 4], ax
    mov ax, es:[di + 6]
    mov [bx + 6], ax
    pop bx
    pop ax
    mov si, di
    mov di, [gbf_cyc]
    jmp far ptr es:[si + 4]
8:
    pop ax
9:
    mov [gb + GB_PC], si
    jmp s_exit_slow
// Code in the work RAM or the high RAM: its first form, when that is at
// its first place in the table and the bytes there are still the ones
// translated (gb_drc.c, ram_same; gb_asm.s, gbd_ram_cmp: the bytes read
// as the code runs are left out). Anything else is the dispatcher's.
// (Donkey Kong Land, R-Type II and Race Drivin' go through code in RAM
// tens of times a frame; each was a round through C.)
    AT_EVEN
s_lookup_ram:
    // (at the speed the blocks are not for, the first form's key is
    // BFFFh, gb_drc.c: the dispatcher's)
    cmp byte ptr [drc_kodd + 1], 0
    jne 9b
    cmp si, 0xC000
    jb 9b
    mov di, si
    shr di, 6
    xor di, si
    xor di, 0xFFE0              // (the key FFFFh << 5)
    shl di, 3                   // (the place: bits 13-15 fall off the 16)
    mov es, [drc_tseg]
    cmp es:[di], si
    jne 10f
    cmp word ptr es:[di + 2], 0xFFFF
    je 11f
10:
    // (patch 491: its second and third places too - gb_drc.c, PLACE: the
    // place xor 0B6Dh, 16DAh, here times 8. An image's table has
    // thousands of blocks before the game runs, and code in RAM finds
    // its first place taken one time in three: Wario Land 3's far call
    // in the high RAM and its return into the work RAM went through the
    // dispatcher every frame, 1,500 cycles of the frame's 51,430)
    xor di, 0x5B68
    cmp es:[di], si
    jne 12f
    cmp word ptr es:[di + 2], 0xFFFF
    je 11f
12:
    xor di, 0xEDB8
    cmp es:[di], si
    jne 9b
    cmp word ptr es:[di + 2], 0xFFFF
    jne 9b
11:
    push ax
    push bx
    push cx
    push si
    les bx, es:[di + 4]         // the block
    mov [drc_ram_jmp], bx
    mov [drc_ram_jmp + 2], es
    xor cx, cx
    mov cl, es:[bx - 1]         // how many bytes
    mov ax, si
    add ax, cx
    jc 7f
    cmp si, 0xFF80
    jae 1f
    cmp ax, [gbc_wtop]          // (E000h, D000h with the banks mapped)
    ja .Llr_bank
1:
    mov di, bx
    dec di
    sub di, cx                  // the copy of the bytes translated
    mov bx, di
    sub si, GB_OFS
    cld
    // by words first: a turn of REPE CMPS is 9 cycles for a word as for a
    // byte, and most times the bytes are all the same (a demo's interrupt
    // handler in RAM, entered at every line; a copy unrolled in RAM). From
    // a word that differs on, by bytes as before.
    shr cx, 1
    jnc 4f
    cmpsb
    jne 5f
4:
    repe cmpsw
    je 3f
    sub si, 2
    sub di, 2
    inc cx
    shl cx, 1
    jmp 2f
    AT_EVEN
5:
    dec si
    dec di
    shl cx, 1
    inc cx
2:
    repe cmpsb
    je 3f
    mov ax, di
    dec ax
    sub ax, bx                  // which byte differs: one read as the code runs?
    push cx
    mov cl, al
    and cl, 7
    shr ax, 3
    push bx
    add bx, ax
    mov al, es:[bx - 18]
    pop bx
    shr al, cl
    pop cx
    test al, 1
    jz 7f
    jcxz 3f
    jmp 2b
3:
    pop si
    pop cx
    pop bx
    pop ax
    mov di, [gbf_cyc]
    .byte 0xFF, 0x2E            // jmp far [drc_ram_jmp]
    .word drc_ram_jmp
7:
    pop si
    pop cx
    pop bx
    pop ax
    jmp 9b
    AT_EVEN
.Llr_bank:
    // (patch 509) All of it in a mapped bank of the work RAM, D000h-
    // DFFFh: the bytes are in the bank's segment (gbc_wseg), at the
    // address itself - compared here with DS on that segment, the ones
    // read as the code runs left out as above. Until now every such
    // block was the dispatcher's: Shantae runs up to a dozen routines of
    // three bytes there every frame, each a round through C. (A block
    // that starts below D000h and ends above it stays the dispatcher's.)
    // (patch 577: by words first, as above - it was by bytes, for
    // Shantae's JPs. infinity.gb runs its whole frame from blocks of up
    // to 48 bytes there, 130 of these a frame.)
    cmp si, 0xD000
    jb 7b
    cmp ax, 0xE000
    ja 7b
    mov di, bx
    dec di
    sub di, cx
    mov bx, di
    mov ds, [gbc_wseg]
    cld
    shr cx, 1
    jnc .Llr_bw
    cmpsb
    jne .Llr_b1
.Llr_bw:
    repe cmpsw
    je .Llr_bsame
    sub si, 2
    sub di, 2
    inc cx
    shl cx, 1
    jmp .Llr_bcmp
.Llr_b1:
    dec si
    dec di
    shl cx, 1
    inc cx
.Llr_bcmp:
    repe cmpsb
    je .Llr_bsame
    mov ax, di
    dec ax
    sub ax, bx                  // which byte differs: one read as the code runs?
    push cx
    mov cl, al
    and cl, 7
    shr ax, 3
    push bx
    add bx, ax
    mov al, es:[bx - 18]
    pop bx
    shr al, cl
    pop cx
    test al, 1
    jz .Llr_bdiff
    jcxz .Llr_bsame
    jmp .Llr_bcmp
.Llr_bsame:
    push ss
    pop ds
    jmp 3b
.Llr_bdiff:
    push ss
    pop ds
    jmp 7b
// EI was the instruction before the last (drc_ei): the interrupts are
// on from here, and what s_exit does next is what the dispatcher did for
// it (gb_drc.c, gbd_run_frame: IME set, then the interrupt due, the
// block at gb.pc). With no time left the event comes first, as there:
// the dispatcher's. (A program that writes the video memory a byte at a
// time between DI and EI - Castlevania Legends, 24 times a frame - went
// round through C for each.)
.Ls_exit_ei:
    cmp word ptr [gbf_cyc], 0
    jle .Ls_exit_ei_slow
    mov byte ptr [drc_ei], 0
    mov byte ptr [gb + GB_IME], 1
    jmp .Ls_exit_ei_done
.Ls_exit_ei_slow:
    jmp s_exit_slow
    AT_EVEN
s_exit_time:
    mov [gbf_cyc], di
    mov [gb + GB_PC], si
// leave: gb.pc is set. What most leavings are for is done here, without
// the dispatcher (gb_drc.c, gbd_run_frame, whose order this follows): the
// event that is due, an interrupt to take (the address pushed where the
// stack is, in the work RAM or the high RAM), and on to the block at
// gb.pc by the tables above; HALT's wait too; EI's delay (patch 392). Anything else (an
// instruction for the interpreter, a jump to be joined, the frame's end,
// code in RAM, a block not found) is the dispatcher's.
s_exit:
    cmp byte ptr [drc_ei], 0
    jne .Ls_exit_ei
.Ls_exit_ei_done:
    cmp byte ptr [drc_interp], 0
    jne .Ls_exit_slow_j         // (by the jump below: s_exit_slow is too far for this one, patch 515)
s_exit_top:
    cmp word ptr [gbf_cyc], 0
    jle s_exit_event
    cmp word ptr [drc_link], 0
    je .Ls_exit_halt
.Ls_exit_slow_j:
    jmp s_exit_slow
// (patch 582: .Ls_exit_m0's look at IF, out of its way)
.Ls_exit_m0_chk:
    test byte ptr [GB_IO(0x0F)], 2
    jz .Ls_exit_m0_go
    jmp .Ls_exit_evc
// An event that is mode 0's interrupt at a line's end and nothing else
// (gbf_m0_ev, gbf_m0_pos and gbf_m0_lim: gb_asm.s, sched_any), not the
// picture's last line's: done here - the interrupt asked for, the next event a line
// later (what gbf_hw.c's event() and schedule() come to: nothing else is
// due before gbf_m0_lim; TIMA and gbf_tim_last are not brought up - they
// are whenever they are read, written or due, from gbf_tim_last). A
// program with an interrupt at every line (G-ZERO's road, Cave Noire's
// screen) spent half its time between here and C.
// (Here, for the jumps to and from it to be short ones.)
    AT_EVEN
.Ls_exit_m0:
    // (patch 582) not enabled in IE: if its request is still there from
    // a line before, the long way, which then leaves STAT's events out
    // (gb_asm.s, sched_any) - no line's event after this one
    test byte ptr [GB_IE], 2
    jz .Ls_exit_m0_chk
.Ls_exit_m0_go:
    mov si, [gbf_ev_pos]
    cmp si, [gbf_m0_pos]
    jne .Ls_exit_evc
    mov di, si
    sub di, [gbf_cyc]           // the frame's cycle now
    cmp di, [gbf_m0_lim]
    jae .Ls_exit_evc            // (the picture's last line, or the timer's overflow near)
    or byte ptr [GB_IO(0x0F)], 2
    mov [gbf_stat_done], si
    add si, 114
    mov [gbf_ev_pos], si
    mov [gbf_m0_pos], si
    sub si, di
    mov [gbf_cyc], si
    mov word ptr [drc_link], 0
    jle s_exit_top
.Ls_exit_halt:
    cmp byte ptr [gb + GB_HALTED], 0
    je s_exit_irq
    // halted: nothing until an interrupt is asked for (the time to the
    // next event passed over), then on, a cycle later
    mov di, ax
    mov al, [GB_IE]
    and al, [GB_IO(0x0F)]
    test al, 0x1F
    mov ax, di
    jnz 1f
    mov word ptr [gbf_cyc], 0
s_exit_event:
    cmp byte ptr [gbf_m0_ev], 0
    jne .Ls_exit_m0
.Ls_exit_evc:
    push ax
    push bx
    push cx
    push dx
    IA16_CALL gbf_event_asm     // (gb_asm.s: the timer's and LYC's)
    test al, al
    jnz s_exit_evdone
    IA16_CALL gbf_host_event    // (the rest: C)
s_exit_evdone:
    pop dx
    pop cx
    pop bx
    pop ax
    cmp byte ptr [gb + GB_FRAME_DONE], 0
    jne 2f
    // (a jump that would have been joined, had the time not run out: the
    // next time)
    mov word ptr [drc_link], 0
    // (and on as from s_exit_top, with that known)
    cmp word ptr [gbf_cyc], 0
    jg .Ls_exit_halt
    jmp s_exit_event
2:
    jmp s_exit_slow
    AT_EVEN
1:
    mov byte ptr [gb + GB_HALTED], 0
    dec word ptr [gbf_cyc]
s_exit_irq:
    cmp byte ptr [gb + GB_IME], 0
    je .Ls_exit_noirq
    mov di, ax
    mov al, [GB_IE]
    and al, [GB_IO(0x0F)]
    and al, 0x1F
    jz s_exit_none
    cmp bp, 0xC002
    jb s_exit_c
    cmp bp, [gbc_wtop]
    jbe 1f
    cmp bp, 0xFF82
    jb s_exit_c
1:
    mov si, [gb + GB_PC]
    mov [bp - GB_OFS - 2], si
    sub bp, 2
    mov byte ptr [gb + GB_IME], 0
    mov si, 0x40
    mov ah, 1
    test al, ah
    jnz 3f                      // (the vertical blank first)
2:
    shl ah, 1
    add si, 8
    test al, ah
    jz 2b                       // (STAT, the next, with no jump back)
3:
    not ah
    and [GB_IO(0x0F)], ah
    mov [gb + GB_PC], si
    mov ax, di
    sub word ptr [gbf_cyc], 5
    jle s_exit_slow
    mov di, [gbf_cyc]
    jmp s_lookup
    AT_EVEN
s_exit_none:
    mov ax, di
.Ls_exit_noirq:
    mov si, [gb + GB_PC]
    mov di, [gbf_cyc]
    jmp s_lookup
    AT_EVEN
s_exit_c:
    mov ax, di
s_exit_slow:
    mov [gb + GB_A], al
    mov [drc_ah], ah
    mov [gb + GB_BC], cx
    mov [gb + GB_DE], dx
    mov [gb + GB_HL], bx
    mov [gb + GB_SP], bp
    IA16_JMP gbd_leave

// The video memory (gb_map.h): AL = its byte at SI (8000h-9FFFh), in the
// bank VBK has in view; SI and AH kept
vram_rd:
    push si
    cmp si, 0x9800
    jae 0f
    shl si, 1                   // 2 N (the 8000h falls off)
    test si, 2
    jz 2f
    dec si                      // 2 N - 1: plane 1
2:
    cmp byte ptr [gbc_vbk], 0
    je 3f
    add si, 0x4000              // (bank 1: WS tiles 512 up)
3:
    mov al, [si + GB_TILES]
    pop si
    ret
0:
    cmp byte ptr [gbv_mp_n], 0
    je 1f
    call mp_flush               // (the entries a DMA wrote first: gb_video.c)
1:
    and si, 0x07FF
    shl si, 1
    cmp si, 0x0800
    jb 3f
    add si, 0x0800              // (9C00h's map: GB_MAP2B)
3:
    cmp byte ptr [gbc_vbk], 0
    jne 4f
    mov al, [si + GB_MAP2]      // (the entry's low byte)
    pop si
    ret
4:
    // (bank 1: the attributes, from the entry's high byte)
    mov al, [si + GB_MAP2 + 1]
    push cx
    mov cl, al
    shr cl, 1
    and cl, 0x67
    shr al, 1
    shr al, 1
    and al, 0x08
    or al, cl
    // (patch 499: bit 7 from GB_BGPRI - the entry's offset >> 4 the byte,
    // >> 1 & 7 the bit)
    mov cx, si
    shr cl, 1
    and cl, 7
    inc cl
    shr si, 1
    shr si, 1
    shr si, 1
    shr si, 1
    mov ch, [si + GB_BGPRI]
    shr ch, cl                  // (the bit: the carry)
    jnc 5f
    or al, 0x80
5:
    pop cx
    pop si
    ret
// ... a pattern's byte (SI 8000h-97FFh) = AL; SI kept
vram_pat_wr:
    push si
    shl si, 1
    test si, 2
    jz 1f
    dec si
1:
    cmp byte ptr [gbc_vbk], 0
    je 2f
    add si, 0x4000
2:
    mov [si + GB_TILES], al
    mov byte ptr [gbv_pat_dirty], 1     // (gb_video.c, sprites: a pattern written)
    // (the Color: the solid layer's plane 3, gb_video.c)
    cmp byte ptr [gb_cgb], 0
    je 3f
    push ax
    and si, -4
    mov ax, [si + GB_TILES]
    or al, ah
    not al
    mov [si + GB_TILES + 3], al
    pop ax
3:
    pop si
    ret
// (patch 600) an attribute byte (video bank 1), AL, for the entry whose
// offset is in SI already, as vram_map_wr makes it: s_map_row's and
// s_map_col's, which have seen to the entries a DMA wrote. All kept.
vram_map_att_off:
    push si
    push ax
    push cx
    jmp .Lvmw_att
// ... a map's byte (SI 9800h-9FFFh) = AL: its WS entry (bank 0: the tile
// number, the attributes kept; bank 1: the attributes); SI, AX kept
vram_map_wr:
    cmp byte ptr [gbv_mp_n], 0
    je 0f
    call mp_flush               // (the entries a DMA wrote first: gb_video.c)
0:
    push si
    push ax
    push cx
    sub si, 0x9800
    shl si, 1
    mov cx, si
    shr cx, 6                   // (patch 603: the row, of the two maps' 64 - gb_map.h, GB_ROW88)
    cmp si, 0x0800
    jb 1f
    add si, 0x0800              // (9C00h's map)
1:
    cmp byte ptr [gbc_vbk], 0
    jne 5f
    mov ah, [si + GB_MAP2 + 1]
    and ah, 0xFE
    cmp al, 0x80
    jae 4f
    xchg cx, si
    or ah, [si + GB_ROW88]      // (+1: tile 256 + n, the patterns from 8800h, as its row is numbered)
    xchg cx, si
4:
    mov [si + GB_MAP2], ax
    pop cx
    pop ax
    pop si
    ret
5:
.Lvmw_att:
    // (patch 499: bit 7, the background over the sprites, into GB_BGPRI -
    // gb_video.c - the entry's offset >> 4 the byte, >> 1 & 7 the bit)
    push bx
    mov bx, si
    shr bx, 1
    mov cl, bl
    and cl, 7
    shr bx, 1
    shr bx, 1
    shr bx, 1
    mov ch, 1
    shl ch, cl
    test al, 0x80
    jz 6f
    or [bx + GB_BGPRI], ch
    mov ch, bh
    inc ch                      // (the map: bit 0, 9800h's; bit 1, 9C00h's)
    or [gbv_pri_any], ch
    jmp 7f
6:
    not ch
    and [bx + GB_BGPRI], ch
7:
    pop bx
    mov cl, al
    and cl, 0x67
    shl cl, 1
    and al, 0x08
    shl al, 1
    shl al, 1
    or al, cl
    mov cl, [si + GB_MAP2 + 1]
    and cl, 1
    or al, cl
    mov [si + GB_MAP2 + 1], al
    pop cx
    pop ax
    pop si
    ret
// (patch 510) s_wrt's way for an attribute byte, video bank 1, with no
// entries of a DMA waiting: what vram_map_wr does above from its label 5,
// for the address in SI (9800h-9FFFh) and the byte in drc_tmp, and back
// to the block as s_wrt goes back
    AT_EVEN
wrt_map_att:
    push ax
    push bx
    push cx
    mov al, [drc_tmp]
    sub si, 0x9800
    shl si, 1
    cmp si, 0x0800
    jb .Lwma_map
    add si, 0x0800              // (9C00h's map)
.Lwma_map:
    mov bx, si
    shr bx, 1
    mov cl, bl
    and cl, 7
    shr bx, 3
    mov ch, 1
    shl ch, cl
    test al, 0x80
    jz .Lwma_clear
    or [bx + GB_BGPRI], ch
    mov ch, bh
    inc ch                      // (the map: bit 0, 9800h's; bit 1, 9C00h's)
    or [gbv_pri_any], ch
    jmp .Lwma_entry
    AT_EVEN
.Lwma_clear:
    not ch
    and [bx + GB_BGPRI], ch
.Lwma_entry:
    mov cl, al
    and cl, 0x67
    shl cl, 1
    and al, 0x08
    shl al, 2
    or al, cl
    mov cl, [si + GB_MAP2 + 1]
    and cl, 1
    or al, cl
    mov [si + GB_MAP2 + 1], al
    pop cx
    pop bx
    pop ax
    pop si
    add si, 2
    jmp si

// AL = the byte at SI (AH and the rest kept; the V30MZ's flags not)
    AT_EVEN
s_rd:
    cmp si, 0x8000
    jae 1f
    cmp si, 0x4000
    jae 0f
    mov es, [drc_segtab]
    mov al, es:[si]
    ret
    AT_EVEN
0:
    mov es, [drc_segtab + 2]
    mov al, es:[si]
    ret
.Lrd_vram_j:
    jmp vram_rd                 // the video memory
    AT_EVEN
1:
    cmp si, 0xFE00
    jae 3f
    cmp si, 0xC000
    jae 2f
    cmp si, 0xA000
    jb .Lrd_vram_j              // (the jump taken is the video memory's, not the cartridge RAM's: patch 515)
7:
    // the cartridge's RAM: behind the RAM window when it is plain RAM
    // and enabled (gb_main.c: gbf_plat_map), or C
    cmp byte ptr [drc_ram_ok], 1
    jb 8f
    mov al, 0xFF
    ja 6f                       // (none, or disabled)
    mov es, [drc_ram_seg]
    mov al, es:[si]
    // (counted: after enough of them the blocks do it themselves, gb_drc.c, cartp_open)
    dec word ptr [drc_cart_n]
    jnz 6f
    mov byte ptr [drc_cart_req], 1
6:
    ret
    AT_EVEN
2:
    cmp si, 0xE000
    jb 5f
    sub si, 0x2000              // (the work RAM's echo)
5:
    WMAPPED si, .Lrd_wm
    mov al, [si - GB_OFS]
    ret
    AT_EVEN
.Lrd_wm:
    push es
    mov es, [gbc_wseg]
    mov al, es:[si]
    pop es
    ret
    AT_EVEN
3:
    cmp si, 0xFF80
    jae 5b                      // the high RAM, IE
    cmp si, 0xFF00
    jb 5b                       // the OAM
8:
    cmp byte ptr [gb + GB_LCD_ON], 0
    je 4f
    cmp si, 0xFF44
    je s_ly
    cmp si, 0xFF41
    je s_stat
4:
    // an I/O register or the cartridge's RAM: C, which has the cycles
    // in gbf_cyc (all the rest of s_rd leaves them in DI, where
    // translated code has them: gb_drc.c, STUB_KEEP)
    mov [gbf_cyc], di
    mov [drc_ah], ah
    push bx
    push cx
    push dx
    mov ax, si
    IA16_CALL gbf_read
    pop dx
    pop cx
    pop bx
    mov ah, [drc_ah]
    mov di, [gbf_cyc]
    ret

// (LDH A, (41h) and LDH A, (44h) come straight here)
s_stat_e:
    mov si, 0xFF41
    cmp byte ptr [gb + GB_LCD_ON], 0
    jne s_stat
    jmp s_rd
    AT_ODD
s_ly_e:
    mov si, 0xFF44
    cmp byte ptr [gb + GB_LCD_ON], 0
    jne s_ly
    jmp s_rd
// LY and STAT from the time (gbf_hw.c: gbf_io_read), the LCD on: the
// frame's cycle now is gbf_ev_pos - gbf_cyc, 114 to a line
// (the cycles left are in DI, as translated code has them)
// Fast pos -> (AL = line, AH = cycle in line) using self-healing cache
// (gbf_lc_line, gbf_lc_pos); preserves DH, clobbers DL and SI.
.macro POS_TO_LINE lbl
    mov si, ax
    sub ax, [gbf_lc_pos]
    cmp ax, 114
    jb .L\lbl\()_same
    cmp ax, 228
    jb .L\lbl\()_next
    mov ax, si
    mov dl, 114
    div dl
    mov [gbf_lc_line], al
    push ax
    mov ah, 114
    mul ah
    mov [gbf_lc_pos], ax
    pop ax
    jmp .L\lbl\()_done
.L\lbl\()_next:
    sub al, 114
    inc byte ptr [gbf_lc_line]
    add word ptr [gbf_lc_pos], 114
.L\lbl\()_same:
    mov ah, al
    mov al, [gbf_lc_line]
.L\lbl\()_done:
.endm
s_ly:
    push dx
    mov dh, ah
    mov ax, [gbf_ev_pos]
    sub ax, di
    POS_TO_LINE ly
    cmp al, 153
    jb 1f
    ja 2f                       // (past the frame's end, the count gone over it: 0, as gbf_hw.c)
    test ah, ah
    jz 1f
2:
    xor al, al                  // (line 153 reads 0 after its first cycle)
1:
    mov ah, dh
    pop dx
    ret
s_stat:
    push dx
    push ax
    mov ax, [gbf_ev_pos]
    sub ax, di
    POS_TO_LINE st
    // the usual case: a line's cycle from 1 on, not line 153: the mode
    // from a table, LYC compared with the line
    test ah, ah
    jz 7f
    cmp al, 153
    je 7f
    mov dh, 1
    cmp al, 144
    jae 1f
    push bx
    mov bl, ah
    xor bh, bh
    mov dh, cs:[bx + stat_modes - drc_stubs]
    pop bx
1:
    mov dl, al
    jmp 5f
7:
    // DL = what LYC is compared with
    mov dl, al
    cmp al, 153
    jne 1f
    mov dl, 0xFF
    cmp ah, 1
    jb 3f
    mov dl, 153
    je 3f
    mov dl, 0xFF
    cmp ah, 2
    je 3f
    xor dl, dl
    jmp 3f
1:
    test ah, ah
    jnz 3f
    test al, al
    jz 3f
    mov dl, 0xFF
3:
    // DH = the mode
    mov dh, 1
    cmp al, 144
    ja 5f
    jne 4f
    test ah, ah
    jnz 5f
    xor dh, dh
    jmp 5f
4:
    xor dh, dh
    cmp ah, 1
    jb 5f
    mov dh, 2
    cmp ah, 21
    jb 5f
    mov dh, 3
    cmp ah, 64
    jb 5f
    xor dh, dh
5:
    mov al, [GB_IO(0x41)]
    and al, 0x78
    or al, 0x80
    or al, dh
    cmp dl, [GB_IO(0x45)]
    jne 6f
    or al, 4
6:
    pop dx
    mov ah, dh
    pop dx
    ret
// the mode at each cycle of a line of the picture
stat_modes:
    .byte 0
    .fill 20, 1, 2
    .fill 43, 1, 3
    .fill 50, 1, 0

// The time a waiting loop is passed over is taken off the count, but not
// past the next event (and none of it when an event is already due): the
// loop goes round again after the event. (Until patch 167 the whole wait
// was taken at once. R-Type II waits for the horizontal blank before
// every byte it writes to the video memory; in the vertical blank that
// wait lasts to the next frame's first line, the plugin went there in
// one step and only then took the vertical blank's interrupt, ten lines
// late, with the interrupt's routine still to run: every dozen frames
// the game had not set its line interrupt in time, and the status bar
// was drawn with the playfield's scroll.)
.macro SKIP_CYC r
    sub [gbf_cyc], \r
    jg 77f
    add \r, [gbf_cyc]           // (what it was)
    jle 76f
    xor \r, \r
76:
    mov [gbf_cyc], \r
77:
.endm

// s_wait_stat: by the modes the loop goes round in (the rows) and the part
// of the line (cycle 0, 1-20, 21-63, 64-113), the cycle the wait ends at,
// 114 and more in the next line; FEh here, FFh in no mode of a line
wait_ends:
    .byte 0xFE, 0xFE, 0xFE, 0xFE
    .byte 0x01, 0xFE, 0xFE, 0x73
    .byte 0xFE, 0xFE, 0xFE, 0xFE
    .byte 0x01, 0xFE, 0xFE, 0x73
    .byte 0xFE, 0x15, 0xFE, 0xFE
    .byte 0x15, 0x15, 0xFE, 0x87
    .byte 0xFE, 0x15, 0xFE, 0xFE
    .byte 0x15, 0x15, 0xFE, 0x87
    .byte 0xFE, 0xFE, 0x40, 0xFE
    .byte 0x01, 0xFE, 0x73, 0x73
    .byte 0xFE, 0xFE, 0x40, 0xFE
    .byte 0x01, 0xFE, 0x73, 0x73
    .byte 0xFE, 0x40, 0x40, 0xFE
    .byte 0xFF, 0xFF, 0xFF, 0xFF
    .byte 0xFE, 0x40, 0x40, 0xFE
    .byte 0xFF, 0xFF, 0xFF, 0xFF

// AL = STAT, read by a loop that only tests the mode and goes round while
// it is one of those in the byte after the call (bit n: mode n): the
// time to the first cycle of another mode is taken off the count first,
// so the loop goes round once. The modes of a line: 0 at its first
// cycle, 2 from 1, 3 from 21, 0 from 64; the vertical blank is mode 1.
// Called in STUB_KEEP (cycles left in DI on entry and exit).
    AT_EVEN
s_wait_stat:
    pop si
    inc si
    push si
    cmp byte ptr [gb + GB_LCD_ON], 0
    jne 1f
    mov si, 0xFF41
    jmp s_rd
    AT_EVEN
1:
    // (patch 466) The commonest wait, for the horizontal blank (round in
    // modes 2 and 3, and 1), in the line the counter is at, one of the
    // picture's but the last: in mode 0 already (cycle 64 on) nothing to
    // wait for, in modes 2-3 (cycles 1-63) to cycle 64, when there is
    // that much time before the next event. STAT then: mode 0, the line
    // compared with LYC. ZAS waits so twice for every byte it writes to
    // the video memory, 88 times a frame, each through the table below.
    // Anything else: the general way, as it was.
    push bx
    mov bl, cs:[si - 1]
    and bl, 0xFD
    cmp bl, 0x0C
    jne .Lwst_gen
    test di, di
    jle .Lwst_gen
    mov si, [gbf_ev_pos]
    sub si, di
    sub si, [gbf_lc_pos]
    cmp si, 114
    jb 2f
    cmp si, 228
    jae .Lwst_gen
    sub si, 114                 // (the next line: the counter on to it, as POS_TO_LINE)
    inc byte ptr [gbf_lc_line]
    add word ptr [gbf_lc_pos], 114
2:
    cmp byte ptr [gbf_lc_line], 143
    jae .Lwst_gen
    cmp si, 64
    jae .Lwst_now
    test si, si
    jz .Lwst_gen
    neg si
    add si, 64
    cmp si, di
    jge .Lwst_gen
    sub di, si
.Lwst_now:
    mov bl, ah
    mov al, [GB_IO(0x41)]
    and al, 0x78
    or al, 0x80
    mov ah, [gbf_lc_line]
    cmp ah, [GB_IO(0x45)]
    jne 2f
    or al, 4
2:
    mov ah, bl
    pop bx
    ret
.Lwst_gen:
    pop bx
    mov si, sp
    mov si, ss:[si]             // (the address after the call's byte again)
    push bx
    push cx
    push dx
    mov bl, cs:[si - 1]         // the modes it goes round in
    push ax                     // save A and flags on stack (DI stays cycles)
    mov ax, [gbf_ev_pos]
    sub ax, di
    POS_TO_LINE wst             // AL = line, AH = cycle in line, SI = frame's cycle
    // In a line of the picture but the last: where the wait ends is in
    // a table, by the modes and the part of the line this is
    cmp al, 143
    jae .Lwst_vbl
    mov cl, bl
    xor bh, bh
    shl bx, 2
    cmp ah, 1
    jb 1f
    inc bx
    cmp ah, 21
    jb 1f
    inc bx
    cmp ah, 64
    jb 1f
    inc bx
1:
    mov dh, cs:[bx + wait_ends - drc_stubs]
    cmp dh, 0xFE
    jb 1f
    mov bl, cl
    jne .Lwst_slow              // (FFh: no mode of a line ends it)
    mov dh, ah                  // (FEh: it ends here)
1:
    mov bl, dh
    sub bl, ah
    xor bh, bh
    test di, di
    jle .Lwst_plain_di
    cmp bx, di
    jl 1f
    xor di, di
    jmp .Lwst_plain_di
    AT_EVEN
1:
    sub di, bx
    cmp dh, 114
    jb 1f
    sub dh, 114
    inc al
    mov [gbf_lc_line], al
    add word ptr [gbf_lc_pos], 114
1:
    mov dl, al
    mov bl, dh
    test dh, dh
    jnz 1f
    test al, al
    jz 1f
    mov dl, 0xFF
1:
    mov dh, cs:[bx + stat_modes - drc_stubs]
    mov al, [GB_IO(0x41)]
    and al, 0x78
    or al, 0x80
    or al, dh
    cmp dl, [GB_IO(0x45)]
    jne 1f
    or al, 4
1:
    pop dx                      // DH = old AH
    mov ah, dh
    pop dx
    pop cx
    pop bx
    ret
.Lwst_plain_di:
    pop ax
    pop dx
    pop cx
    pop bx
    jmp s_stat
// In the vertical blank (lines 144-152, not line 144's first cycle,
// which is mode 0) a loop that does not go round in mode 1 has nothing
// to wait for: STAT as it is, here, not through the slow way's steps
// (Castlevania II writes to the video memory there through a wait for
// modes 2 and 3: 150 times a frame where the picture moves line by line)
.Lwst_vbl:
    cmp al, 144
    jb .Lwst_slow
    cmp al, 153
    jae .Lwst_slow
    test bl, 2
    jnz .Lwst_slow
    test di, di
    jle .Lwst_slow
    mov dl, al                  // what LYC is compared with
    test ah, ah
    jnz 1f
    cmp al, 144
    je .Lwst_slow
    mov dl, 0xFF
1:
    mov al, [GB_IO(0x41)]
    and al, 0x78
    or al, 0x81
    cmp dl, [GB_IO(0x45)]
    jne 2f
    or al, 4
2:
    pop dx                      // DH = old AH
    mov ah, dh
    pop dx
    pop cx
    pop bx
    ret
.Lwst_slow:
    mov [gbf_cyc], di
    pop di                      // DI = old AX (rest of slow path uses gbf_cyc)
0:
    xor cx, cx                  // cycles passed over
    cmp al, 144
    jae 4f
2:
    // the mode here; if the loop goes on in it, on to where it changes
    push bx
    mov bl, ah
    xor bh, bh
    mov dh, cs:[bx + stat_modes - drc_stubs]
    pop bx
    push cx
    mov cl, dh
    mov ch, 1
    shl ch, cl
    test bl, ch
    pop cx
    jz 5f
    mov dl, 1
    cmp ah, 1
    jb 3f
    mov dl, 21
    cmp ah, 21
    jb 3f
    mov dl, 64
    cmp ah, 64
    jb 3f
    // the next line's second cycle (or the vertical blank)
    mov dl, 115
    sub dl, ah
    xor dh, dh
    add cx, dx
    inc al
    mov ah, 1
    cmp al, 144
    jb 2b
    mov dh, 1                   // (line 144, cycle 1: the vertical blank)
    test bl, 2
    jz 5f
    mov si, 144 * 114 + 1
    jmp 6f
3:
    sub dl, ah
    add ah, dl
    xor dh, dh
    add cx, dx
    jmp 2b
4:
    // the vertical blank: mode 1 (line 144's first cycle: 0)
    mov dh, 1
    cmp al, 144
    jne 7f
    test ah, ah
    jnz 7f
    xor dh, dh
    jmp 5f
7:
    test bl, 2
    jz 5f
6:
    // (the loop goes on through the vertical blank: to the next frame's
    // first cycle, mode 0, and on from there)
    mov ax, 17556
    sub ax, si
    add cx, ax
    xor ax, ax
    jmp 2b
5:
    // (not past the next event: see SKIP_CYC. The loop then reads STAT
    // as it is and goes round, to the dispatcher)
    cmp word ptr [gbf_cyc], 0
    jle wst_plain
    cmp cx, [gbf_cyc]
    jl wst_skip
    mov word ptr [gbf_cyc], 0
wst_plain:
    mov ax, di
    pop dx
    pop cx
    pop bx
    mov di, [gbf_cyc]           // (s_stat has them in DI)
    jmp s_stat
wst_skip:
    sub [gbf_cyc], cx
    // DL = what LYC is compared with there
    mov dl, al
    cmp al, 153
    jne 7f
    mov dl, 0xFF
    cmp ah, 1
    jb 8f
    mov dl, 153
    je 8f
    mov dl, 0xFF
    cmp ah, 2
    je 8f
    xor dl, dl
    jmp 8f
7:
    test ah, ah
    jnz 8f
    test al, al
    jz 8f
    mov dl, 0xFF
8:
    mov al, [GB_IO(0x41)]
    and al, 0x78
    or al, 0x80
    or al, dh
    cmp dl, [GB_IO(0x45)]
    jne 9f
    or al, 4
9:
    and di, 0xFF00
    xor ah, ah
    or ax, di
    mov di, [gbf_cyc]
    pop dx
    pop cx
    pop bx
    ret

// Two loops that wait on STAT, the second straight after the first
// (Castlevania II's wait for the start of a horizontal blank: round while
// the mode is 0 or 1, then while it is 2 or 3, before every byte it writes
// to the video memory - 200 times a frame where the picture moves line by
// line, and s_wait_stat was a quarter of the time there). After the call:
// the first loop's modes, the second's, the cycles from the first read to
// the second (the block's count between them: gb_drc.c, io_read). Both
// waits at once when both ends are in the picture's lines and before the
// next event: CF clear, AL = STAT as the second read finds it, the time
// taken off DI. Otherwise CF set and nothing done: the block then does the
// two loops as it would (s_wait_stat each). Called in STUB_KEEP.
// (s_wait_stat2) AH = the cycle in the line (a line of the picture but
// the last), BL = the modes waited in: BL = the cycle the wait ends at
// (114 up: in the next line); to \fail when no mode of a line ends it
.macro WS2_END fail
    xor bh, bh
    shl bx, 2
    cmp ah, 1
    jb 71f
    inc bx
    cmp ah, 21
    jb 71f
    inc bx
    cmp ah, 64
    jb 71f
    inc bx
71:
    mov bl, cs:[bx + wait_ends - drc_stubs]
    cmp bl, 0xFE
    jb 72f
    jne \fail
    mov bl, ah
72:
.endm
s_wait_stat2:
    pop si
    add si, 3
    push si
    cmp byte ptr [gb + GB_LCD_ON], 0
    je 9f
    test di, di
    jle 9f
    // (patch 394) The usual pair, a horizontal blank's start waited for:
    // the first loop in mode 0 (and 1), the second in modes 2-3 (and 1),
    // fewer than 50 cycles between the reads, in a line of the picture up
    // to 141. Both waits end at mode 0, cycle 64 or later, in this line or
    // the next: worked out with no table, no loop and no stack, AH kept in
    // ES. Any other case: the general way below.
    mov es, ax
    mov al, cs:[si - 1]         // the cycles between the reads
    mov si, cs:[si - 3]         // the two loops' modes
    and si, 0xFDFD              // (mode 1 dropped: not in a picture's line)
    cmp si, 0x0C01
    jne 17f
    cmp al, 50
    jae 17f
    xor ah, ah
    mov si, [gbf_ev_pos]
    sub si, di
    sub si, [gbf_lc_pos]
    cmp si, 114
    jb 11f
    cmp si, 228
    jae 17f                     // (more than a line on from the line counted: the general way)
    sub si, 114                 // (the next line: the counter on to it, as POS_TO_LINE)
    inc byte ptr [gbf_lc_line]
    add word ptr [gbf_lc_pos], 114
11:
    cmp byte ptr [gbf_lc_line], 141
    jae 17f
    cmp si, 64
    jb 12f
    // in mode 0: to the next line's mode 2, then to its mode 0 (cycle 64)
    neg si
    add si, 178
    cmp si, di
    jge 17f
    sub di, si
    inc byte ptr [gbf_lc_line]
    add word ptr [gbf_lc_pos], 114
    jmp 14f
12:
    // in modes 2-3 (or cycle 0): to cycle 64, or the second read already
    // in mode 0 (cycle 64 or later: only the cycles between the reads)
    test si, si
    jnz 16f
    mov si, 64
    jmp 13f
16:
    neg si
    add si, 64
    cmp si, ax
    ja 13f
    mov si, ax
13:
    cmp si, di
    jge 17f
    sub di, si
14:
    mov al, [gbf_lc_line]
    mov ah, [GB_IO(0x41)]
    and ah, 0x78
    or ah, 0x80                 // (mode 0)
    cmp al, [GB_IO(0x45)]
    jne 15f
    or ah, 4
15:
    mov al, ah
    mov si, es
    and si, 0xFF00
    xor ah, ah
    or ax, si                   // (AH as it was; CF clear)
    ret
17:
    mov ax, es
    pop si                      // (the address after the call's data again)
    push si
    cmp byte ptr cs:[si - 1], 114
    jae 9f
    push bx
    push cx
    push dx
    push ax
    mov cx, cs:[si - 3]         // CL = the first loop's modes, CH = the second's
    mov dh, cs:[si - 1]         // the cycles between the reads
    mov ax, [gbf_ev_pos]
    sub ax, di
    POS_TO_LINE ws2             // AL = line, AH = cycle in line
    cmp al, 141                 // (both ends in lines 0-142: the table's)
    jae 8f
    // the first wait: to BL
    mov bl, cl
    WS2_END 8f
    mov cl, al                  // (the line it started in)
    xor bh, bh
    mov si, bx
    mov bl, ah
    sub si, bx                  // SI = the first wait
    mov bl, dh
    add si, bx                  // + the cycles to the second read
    mov bl, ah
    add bx, si                  // BX = the second read's cycle from this line's start
1:
    cmp bx, 114
    jb 2f
    sub bx, 114
    inc al
    jmp 1b
2:
    mov ah, bl
    // the second wait
    mov bl, ch
    WS2_END 8f
    mov dl, bl                  // DL = the cycle it ends at (114 up: the next line)
    xor bh, bh
    mov bl, dl
    sub bl, ah
    add si, bx                  // SI = all the time passed over
    cmp si, di
    jge 8f                      // (not before the next event: the loops as they are)
    sub di, si
    cmp dl, 114
    jb 3f
    sub dl, 114
    inc al
3:
    // the line counter (POS_TO_LINE's) on to this line
    mov [gbf_lc_line], al
4:
    cmp cl, al
    jae 5f
    add word ptr [gbf_lc_pos], 114
    inc cl
    jmp 4b
5:
    // STAT there (as s_wait_stat)
    mov cl, al
    test dl, dl
    jnz 6f
    test al, al
    jz 6f
    mov cl, 0xFF
6:
    mov bl, dl
    xor bh, bh
    mov dh, cs:[bx + stat_modes - drc_stubs]
    mov al, [GB_IO(0x41)]
    and al, 0x78
    or al, 0x80
    or al, dh
    cmp cl, [GB_IO(0x45)]
    jne 7f
    or al, 4
7:
    pop dx                      // DH = old AH
    mov ah, dh
    pop dx
    pop cx
    pop bx
    clc
    ret
8:
    pop ax
    pop dx
    pop cx
    pop bx
9:
    stc
    ret

// A loop that reads STAT and goes round while the mode is one of those in
// the byte after the call (bit n: mode n), about to go round: the time
// to the first cycle of another mode is taken off the count. In the
// picture's lines only (in the vertical blank the loop just goes round)
s_wait_mode:
    pop di
    inc di
    push di
    cmp byte ptr [gb + GB_LCD_ON], 0
    je 9f
    push ax
    push bx
    push dx
    mov bl, cs:[di - 1]         // the modes that keep it going round
    mov ax, [gbf_ev_pos]
    sub ax, [gbf_cyc]
    mov dl, 114
    div dl                      // AL = the line, AH = the cycle in it
    cmp al, 143
    jae 8f
    // the changes of mode from here on: cycle 1 (mode 2), 21 (3), 64
    // (0), and the next line's 1, 21, 64
    cmp ah, 64
    jae 5f
    cmp ah, 21
    jae 4f
    mov dx, 0x0201
    call 1f
    mov dx, 0x0315
    call 1f
4:
    mov dx, 0x0040
    call 1f
5:
    mov dx, 0x0273
    call 1f
    mov dx, 0x0387
    call 1f
    mov dx, 0x00B2
    call 1f
8:
    pop dx
    pop bx
    pop ax
9:
    ret
1:
    // (DL = a cycle, DH = the mode from it: the one, if it is ahead and
    // the loop does not go on in that mode)
    cmp dl, ah
    jbe 2f
    push cx
    mov cl, dh
    mov ch, 1
    shl ch, cl
    test bl, ch
    pop cx
    jnz 2f
    sub dl, ah
    xor dh, dh
    SKIP_CYC dx
    pop dx                      // (out of the list: not back to it)
    jmp 8b
2:
    ret

// AL to SCY, SCX, BGP, WY or WX (the register's low byte and its place in
// an entry of the frame's list of changes after the call): what
// gbf_io_write and gbv_reg (gb_video.c) do, without the way through C. A
// program that changes the scroll at every line (ZAS's logo, its
// playfield) spent a quarter of that screen's time there.
    AT_EVEN
s_vreg:
    pop di
    add di, 2
    push di
    push bx
    mov bl, cs:[di - 2]
    mov bh, GB_IOPAGE
    cmp al, [bx]
    je 9f
    mov [bx], al
    push ax
    push dx
    // the line it shows from (gbf_draw_line): the one being drawn until
    // its 21st cycle, then the next; the first with the LCD off or in
    // the vertical blank; nothing after the last
    xor dl, dl
    cmp byte ptr [gb + GB_LCD_ON], 0
    je 1f
    mov ax, [gbf_ev_pos]
    sub ax, [gbf_cyc]
    POS_TO_LINE vr
    mov dl, 0
    cmp al, 144
    jae 1f
    mov dl, al
    cmp ah, 21
    jb 1f
    inc dl
    cmp dl, 144
    jae 8f
1:
    mov bl, [gbv_raw_n]
    xor bh, bh
    shl bx, 3
    add bx, GB_RAW - 8          // the list's last entry
    cmp [bx], dl
    je 2f
    cmp byte ptr [gbv_raw_n], 146
    jae 2f
    mov ax, [bx]
    mov [bx + 8], ax
    mov ax, [bx + 2]
    mov [bx + 10], ax
    mov ax, [bx + 4]
    mov [bx + 12], ax
    mov ax, [bx + 6]
    mov [bx + 14], ax
    add bx, 8
    mov [bx], dl
    inc byte ptr [gbv_raw_n]
2:
    mov al, cs:[di - 1]
    xor ah, ah
    add bx, ax
    pop dx
    pop ax
    mov [bx], al
    pop bx
    ret
    AT_EVEN
8:
    pop dx
    pop ax
9:
    pop bx
    ret

// A loop that only reads LY and tests it: nothing changes before the next
// line, so the time to it is taken off the count at once (to the line's
// second cycle, where LY has changed in every line)
// a loop that only compares A with the byte at HL, about to go round: HL
// at LY, as s_skip_line; in the work RAM or the high RAM (only an
// interrupt writes it), to the next event; anything else, nothing
s_skip_hl:
    cmp bx, 0xFF44
    je 3f
    cmp bx, 0xC000
    jb 2f
    cmp bx, 0xFE00
    jb 1f
    cmp bx, 0xFF80
    jb 2f
1:
    mov word ptr [gbf_cyc], 0
2:
    ret
3:
    // LY: A is the line waited for. More than a line away: to the second
    // cycle of the line before it (or as far as the time to the next
    // event goes) at once; the last line and a bit by s_skip_line, a line
    // a turn, so that what LY reads around the line's start is its own
    cmp byte ptr [gb + GB_LCD_ON], 0
    je 2b
    cmp al, 154
    jae s_skip_line
    push ax
    push cx
    push dx
    mov cl, al
    mov ax, [gbf_ev_pos]
    sub ax, [gbf_cyc]
    mov dl, 114
    div dl                      // AL = the line, AH = the cycle in it
    mov ch, ah
    dec cl
    sub cl, al                  // lines to the one before the line wanted
    jns 4f
    add cl, 154
4:
    cmp cl, 2
    jb 6f
    mov al, cl
    mul dl                      // AX = those lines' cycles
    mov dl, ch
    xor dh, dh
    sub ax, dx
    inc ax
    mov dx, [gbf_cyc]
    dec dx
    jle 6f
    cmp ax, dx
    jbe 5f
    mov ax, dx
5:
    sub [gbf_cyc], ax
    pop dx
    pop cx
    pop ax
    ret
6:
    pop dx
    pop cx
    pop ax
s_skip_line:
    cmp byte ptr [gb + GB_LCD_ON], 0
    je 1f
    push ax
    push dx
    mov ax, [gbf_ev_pos]
    sub ax, [gbf_cyc]
    mov dl, 114
    div dl
    mov al, 115
    sub al, ah                  // 115 - the cycle in the line
    xor ah, ah
    SKIP_CYC ax
    pop dx
    pop ax
1:
    ret
// AL = the line a loop of LDH A, (44h) / CP n / JR C or NZ waits for, AH 1
// for JR C
// (patch 465: Wario Land 3 waits so for five lines of its picture a frame,
// a line a turn until then - a quarter of its time). As s_skip_hl's for
// LY, but the time taken as s_skip_line takes it (to the next event and
// no further, that event then on time): the loop is where a line a turn
// would have left it, at the second cycle of the line before
s_skip_ly:
    cmp byte ptr [gb + GB_LCD_ON], 0
    je 7f
    cmp al, 154
    jae s_skip_line
    push ax
    push cx
    push dx
    mov cl, al
    mov dh, ah                  // (JR C's wait: not round the frame)
    mov ax, [gbf_ev_pos]
    sub ax, [gbf_cyc]
    mov dl, 114
    div dl                      // AL = the line, AH = the cycle in it
    mov ch, ah
    dec cl
    sub cl, al                  // lines to the one before the line wanted
    jns 4f
    // (the line wanted here already, or past: the read before this was
    // in the line before. JR NZ's wait goes on to that line of the next
    // frame; JR C's ends at the next read - a line, as s_skip_line)
    test dh, dh
    jnz 6f
    add cl, 154
4:
    cmp cl, 2
    jb 6f
    mov al, cl
    mul dl                      // AX = those lines' cycles
    mov dl, ch
    xor dh, dh
    sub ax, dx
    inc ax
    SKIP_CYC ax
    pop dx
    pop cx
    pop ax
7:
    ret
6:
    pop dx
    pop cx
    pop ax
    jmp s_skip_line
// ... that only reads STAT (and LY): to the next cycle its modes change
// at (1, 21, 64 of the line; the next line's 1)
s_skip_mode:
    cmp byte ptr [gb + GB_LCD_ON], 0
    je 1f
    push ax
    push dx
    mov ax, [gbf_ev_pos]
    sub ax, [gbf_cyc]
    mov dl, 114
    div dl
    mov al, 1
    cmp ah, 1
    jb 2f
    mov al, 21
    cmp ah, 21
    jb 2f
    mov al, 64
    cmp ah, 64
    jb 2f
    mov al, 115
2:
    sub al, ah
    xor ah, ah
    SKIP_CYC ax
    pop dx
    pop ax
1:
    ret

/*
 * The loops that copy bytes (LD A, (HL+) / LD (DE), A / INC DE / DEC B /
 * JR NZ and its like: gb_drc.c, copy_loops). At the loop's start: when
 * all of what is still to copy but the last byte, or as much as there is
 * time for before the next event, comes from the ROM, the video memory,
 * the work RAM or the high RAM and goes to the patterns (8000h-97FFh),
 * the work RAM or the high RAM, those bytes are
 * moved at once, and the pointers, the count and the time are as after
 * those turns. The block's own code then does a turn as ever (A, the
 * flags and the way out are its). Anything else (the video memory, the
 * registers, the cartridge's RAM): nothing here, the loop as before.
 */
// AX = the turns to do here: the most (SI: the count less one) or what the
// time allows at DI cycles a turn; ZF if none
copy_k:
    mov ax, [gbf_cyc]
    dec ax
    jle 1f
    cmp byte ptr [gb_dbl], 0
    je 3f
    shl ax, 1
3:
    push dx
    xor dx, dx
    div di
    pop dx
    cmp ax, si
    jbe 2f
    mov ax, si
2:
    test ax, ax
    ret
1:
    xor ax, ax
    ret
// AX cycles (at the normal speed) off the time: half of them, rounded up,
// at double speed (gb_dbl); AX lost
cyc_off:
    cmp byte ptr [gb_dbl], 0
    je 1f
    inc ax
    shr ax, 1
1:
    sub [gbf_cyc], ax
    ret
// CX bytes from DS:SI to ES:DI: as they are, or (copy_pat) into the WS
// tiles' planes 0 and 1, a pair of bytes then 2 bytes skipped
    AT_EVEN
copy_movs:
    ss cmp byte ptr [copy_pat], 0
    jne 1f
    // (words, then the odd byte: half the time. Not with the destination
    // one byte after the source: byte by byte then, each byte read is the
    // one just written, as in the Game Boy's loop - a fill)
    mov ax, di
    sub ax, si
    dec ax
    jz 7f
    shr cx, 1
    rep movsw
    adc cx, cx
7:
    rep movsb
    jmp 3f
1:
    ss cmp byte ptr [gb_cgb], 0
    jne 5f
4:
    movsb
    test di, 1
    jnz 2f
    add di, 2
2:
    loop 4b
    jmp 3f
    // (the Color: each row's planes 0 and 1 done, its plane 3 = NOT
    // (plane 0 OR plane 1), the solid layer, gb_video.c)
    AT_EVEN
5:
    movsb
    test di, 1
    jnz 6f
    es mov ax, [di - 2]
    or al, ah
    not al
    es mov [di + 1], al
    add di, 2
6:
    loop 5b
    // (... and a last row with plane 0 only)
    test di, 1
    jz 3f
    es mov ax, [di - 1]
    or al, ah
    not al
    es mov [di + 2], al
3:
    mov al, [si - 1]            // (the last byte: s_unr_*'s A)
    ss mov [copy_last], al
    ret
// AX bytes from SI to DI (the Game Boy's addresses); CF if they are not
// all where this can be done (nothing copied then). BX, CX, DX, AX kept
    AT_EVEN
copy_do:
    push cx
    push ax
    mov cx, ax
    mov ax, di
    add ax, cx                  // (the end)
    jc .Lcopy_no
    mov byte ptr [copy_pat], 0
    mov [copy_dseg], ss
    // (patch 583) To the work RAM - the part in the internal RAM, or the
    // bank mapped at D000h - from the ROM or the work RAM: what nearly
    // every copy is, found first and its bytes moved here. It came last
    // of four places looked at for the destination and of five for the
    // source, each a jump taken, and the bytes were moved by a call:
    // 128 cycles and 35 around a dozen bytes (Toki Tori 150 times a
    // frame, Crystalis 53). Anything else, and any source not one of
    // these four, goes the way it went (.Lcopy_gen, .Lcopy_src_checked),
    // with AX, DI and copy_dseg as that way has them there.
    cmp di, 0xC000
    jb .Lcopy_gen
    cmp ax, [gbc_wtop]
    jbe .Lcopy_fdir
    // (past the part in the internal RAM: the bank mapped at D000h?)
    cmp byte ptr [gbc_wmap], 0
    je .Lcopy_gen
    cmp di, 0xD000
    jb .Lcopy_gen
    cmp ax, 0xE000
    ja .Lcopy_gen
    mov ax, [gbc_wseg]
    mov [copy_dseg], ax
    jmp .Lcopy_fs
    AT_EVEN
.Lcopy_fdir:
    sub di, GB_OFS
.Lcopy_fs:
    mov ax, si
    add ax, cx
    jc .Lcopy_no
    test si, si
    js .Lcopy_fs8
    cmp si, 0x4000
    jb .Lcopy_fs0
    cmp ax, 0x8000
    ja .Lcopy_src_checked
    mov ax, [drc_segtab + 2]
.Lcopy_fmov:
    // AX the source's segment, SI its offset; DI and copy_dseg the
    // destination's. As copy_movs' plain way, and what follows its call
    mov es, [copy_dseg]
    mov ds, ax
    cld
    mov ax, di
    sub ax, si
    dec ax
    jz .Lcopy_fbytes            // (the destination one byte after the source: byte by byte, a fill)
    shr cx, 1
    rep movsw
    adc cx, cx
    jz .Lcopy_flast
.Lcopy_fbytes:
    rep movsb
.Lcopy_flast:
    mov al, [si - 1]            // (the last byte: s_unr_*'s A)
    push ss
    pop ds
    mov [copy_last], al
    push ss
    pop es
    pop ax
    pop cx
    clc
    ret
    AT_EVEN
.Lcopy_fs0:
    cmp ax, 0x4000
    ja .Lcopy_src_checked
    mov ax, [drc_segtab]
    jmp .Lcopy_fmov
    AT_EVEN
.Lcopy_fs8:
    cmp si, 0xC000
    jb .Lcopy_src_checked       // (the video memory, the cartridge's RAM)
    cmp ax, [gbc_wtop]
    ja .Lcopy_fsm
    sub si, GB_OFS
    mov ax, ss
    jmp .Lcopy_fmov
    AT_EVEN
.Lcopy_fsm:
    cmp byte ptr [gbc_wmap], 0
    je .Lcopy_src_checked
    cmp si, 0xD000
    jb .Lcopy_src_checked
    cmp ax, 0xE000
    ja .Lcopy_src_checked
    mov ax, [gbc_wseg]
    jmp .Lcopy_fmov
    AT_EVEN
.Lcopy_gen:
    // (to the patterns, 8000h-97FFh: GB byte N at GB_TILES + 2N - (N & 1)
    // and the VRAM's bank, gb_map.h - copy_movs; not to the maps)
    cmp di, 0x8000
    jb 6f
    cmp ax, 0x9800
    ja 6f
    mov ax, di
    sub ax, 0x8000
    mov di, ax
    shl di, 1
    test al, 1
    jz 0f
    dec di
0:
    add di, GB_TILES
    add di, [gbc_vofs]
    mov byte ptr [copy_pat], 1
    mov byte ptr [gbv_pat_dirty], 1     // (gb_video.c, sprites: patterns written)
    jmp 9f
.Lcopy_no:
    // (8 below, here too: that one is too far for the jumps of this half,
    // each of which was a jump taken on the way that goes on - patch 515)
    pop ax
    pop cx
    stc
    ret
    AT_EVEN
6:
    // (to D000h-DFFFh with the work RAM's banks mapped: gbc_wseg, the
    // address as the offset)
    cmp byte ptr [gbc_wmap], 0
    je 6f
    cmp di, 0xD000
    jb 6f
    cmp ax, 0xE000
    ja 6f
    mov ax, [gbc_wseg]
    mov [copy_dseg], ax
    jmp 9f
    AT_EVEN
6:
    // (patch 463: the cartridge's RAM when it is plain RAM, as s_fill0)
    cmp di, 0xA000
    jb .Lcopy_no
    cmp di, 0xC000
    jae 6f
    cmp ax, 0xC000
    ja .Lcopy_no
    cmp byte ptr [drc_ram_ok], 1
    jne .Lcopy_no
    mov ax, [drc_ram_seg]
    mov [copy_dseg], ax
    jmp 9f
    AT_EVEN
6:
    cmp ax, [gbc_wtop]
    jbe 1f
    cmp di, 0xFF80
    jb .Lcopy_no
    cmp ax, 0xFFFF
    ja .Lcopy_no
1:
    sub di, GB_OFS
9:
    mov ax, si
    add ax, cx
    jc .Lcopy_no
.Lcopy_src_checked:
    // (from D000h-DFFFh with the work RAM's banks mapped: gbc_wseg, the
    // address as the offset - Crystalis copies its rows from there)
    cmp byte ptr [gbc_wmap], 0
    je 10f
    cmp si, 0xD000
    jb 10f
    cmp ax, 0xE000
    ja 10f
    mov ax, [gbc_wseg]
    jmp 5f
    AT_EVEN
10:
    cmp si, 0x8000
    jb 3f
    cmp si, 0xA000              // (not from the video memory: gb_map.h)
    jb 8f
    cmp si, 0xC000
    jae 11f
    cmp ax, 0xC000
    ja 8f
    cmp byte ptr [drc_ram_ok], 1
    jne 8f
    mov ax, [drc_ram_seg]
    jmp 5f
    AT_EVEN
11:
    cmp ax, [gbc_wtop]
    jbe 2f
    cmp si, 0xFF80
    jb 8f
    cmp ax, 0xFFFF
    ja 8f
2:
    sub si, GB_OFS
    mov es, [copy_dseg]
    cld
    call copy_movs
    jmp 7f
    AT_EVEN
3:
    // from the ROM: one of its two areas, through its segment
    cmp si, 0x4000
    jae 4f
    cmp ax, 0x4000
    ja 8f
    mov ax, [drc_segtab]
    jmp 5f
    AT_EVEN
4:
    cmp ax, 0x8000
    ja 8f
    mov ax, [drc_segtab + 2]
5:
    mov es, [copy_dseg]
    push ds
    mov ds, ax
    cld
    call copy_movs
    pop ds
7:
    // (ES = SS again, as before patch 411: a copy to the mapped banks left
    // gbc_wseg in it, and the blocks around the copy stubs count on SS -
    // Tetris DX stopped at its copyright screen from patch 409)
    push ss
    pop es
    pop ax
    pop cx
    clc
    ret
8:
    pop ax
    pop cx
    stc
    ret
// src, dst: the pointers' registers; cnt: the count's (8 bits: 0 is 256;
// 16 bits: 0 is 65536); cyc: the Game Boy's cycles a turn
.macro COPY_LOOP src, dst, cnt, wide, cyc
    push ax
.if \wide
    mov si, \cnt
    dec si
.else
    mov al, \cnt
    xor ah, ah
    dec al
    mov si, ax
.endif
    mov di, \cyc
    call copy_k
    jz 9f
    mov si, \src
    mov di, \dst
    call copy_do
    jc 9f
    add \src, ax
    add \dst, ax
.if \wide
    sub \cnt, ax
.else
    sub \cnt, al
.endif
    push dx
    mov di, \cyc
    mul di
    pop dx
    call cyc_off
9:
    pop ax
    ret
.endm
s_copy0:    // LD A, (HL+) / LD (DE), A / INC DE / DEC B / JR NZ
    COPY_LOOP bx, dx, ch, 0, 10
s_copy1:    // LD A, (DE) / LD (HL+), A / INC DE / DEC B / JR NZ
    COPY_LOOP dx, bx, ch, 0, 10
s_copy2:    // LD A, (HL+) / LD (DE), A / INC DE / DEC BC / LD A, B / OR C / JR NZ
    COPY_LOOP bx, dx, cx, 1, 13
s_copy3:    // LD A, (DE) / LD (HL+), A / INC DE / DEC BC / LD A, B / OR C / JR NZ
    COPY_LOOP dx, bx, cx, 1, 13
s_copy4:    // LD A, (BC) / INC BC / LD (HL+), A / DEC D / JR NZ
    COPY_LOOP cx, bx, dh, 0, 10

// LD (HL+), A / DEC B (or DEC D) / JR NZ: into the patterns, the work RAM,
// the high RAM or the cartridge's RAM when that is plain RAM (Super Mario
// Land 2 clears a row of its level there with D for the count, a general
// write a byte)
.macro FILL_LOOP cnt
    push ax
    mov al, \cnt
    xor ah, ah
    dec al
    mov si, ax
    mov di, 6
    call copy_k
    jz 9f
    mov si, bx
    add si, ax
    jc 9f
    // (not the video memory: gb_map.h)
6:
    cmp bx, 0xA000
    jb 9f
    cmp bx, 0xC000
    jae 5f
    cmp si, 0xC000
    ja 9f
    cmp byte ptr [drc_ram_ok], 1
    jne 9f
    mov di, bx
    mov es, [drc_ram_seg]
    jmp 2f
5:
    cmp si, [gbc_wtop]
    jbe 1f
    cmp bx, 0xFF80
    jb 9f
    cmp si, 0xFFFF
    ja 9f
1:
    mov di, bx
    sub di, GB_OFS
    push ss
    pop es
2:
    push cx
    push ax
    mov cx, ax
    mov si, sp
    mov al, ss:[si + 4]         // (A, as it was pushed)
    cld
    mov ah, al
    shr cx, 1                   // (words, then the odd byte)
    rep stosw
    adc cx, cx
    rep stosb
    pop ax
    pop cx
    add bx, ax
    sub \cnt, al
    mov si, ax
    shl ax, 1
    add ax, si
    shl ax, 1                   // 6 cycles a turn
    call cyc_off
9:
    pop ax
    ret
.endm
s_fill0:
    FILL_LOOP ch
s_fill1:
    FILL_LOOP dh

// A loop that only counts BC down (DEC BC / LD A, B / OR C / JR NZ, 7
// cycles a turn: a program's way of waiting). At its start: as many turns
// as BC and the time to the next event allow, less the last one, are taken
// off BC and off the time at once; the block's own code then does a turn
// as ever (so the flags, A and the leaving are its).
s_delay_bc:
    push ax
    push dx
    mov ax, [gbf_cyc]
    dec ax
    jle 9f
    cmp byte ptr [gb_dbl], 0
    je 2f
    shl ax, 1
2:
    xor dx, dx
    mov si, 7
    div si                      // AX = the turns there is time for
    mov si, cx
    dec si                      // BC - 1 (BC = 0 counts 65536)
    cmp ax, si
    jbe 1f
    mov ax, si
1:
    sub cx, ax
    mov si, ax
    shl ax, 3
    sub ax, si
    call cyc_off
9:
    pop dx
    pop ax
    ret
// the same with a NOP first (NOP / DEC BC / LD A, B / OR C / JR NZ, 8
// cycles a turn: R-Type DX's wait, block 1272h, 27% of its time)
s_delay_bc8:
    push ax
    mov ax, [gbf_cyc]
    dec ax
    jle 9f
    cmp byte ptr [gb_dbl], 0
    je 2f
    shl ax, 1
2:
    shr ax, 3                   // AX = the turns there is time for
    mov si, cx
    dec si                      // BC - 1 (BC = 0 counts 65536)
    cmp ax, si
    jbe 1f
    mov ax, si
1:
    sub cx, ax
    shl ax, 3
    call cyc_off
9:
    pop ax
    ret

// DAA. AL = A, AH = the flags (Z 40h, H 10h, C 01h), N in drc_n. After an
// addition: 60h more if C or A over 99h (C set), 6 more if H or the low
// digit over 9. After a subtraction: 60h less if C, 6 less if H. H
// cleared, C set or kept, Z from the result.
s_daa:
    push bx
    mov bl, ah
    and bl, 1                   // BL = C after
    test byte ptr [drc_n], 0x40
    jnz 5f
    test ah, 1
    jnz 1f
    cmp al, 0x99
    jbe 2f
1:
    add al, 0x60
    mov bl, 1
2:
    test ah, 0x10
    jnz 3f
    mov bh, al
    and bh, 0x0F
    cmp bh, 9
    jbe 8f
3:
    add al, 6
    jmp 8f
5:
    test ah, 1
    jz 6f
    sub al, 0x60
6:
    test ah, 0x10
    jz 8f
    sub al, 6
8:
    mov ah, bl
    test al, al
    jnz 9f
    or ah, 0x40
9:
    pop bx
    ret

// P1 = AL: the rows selected (bits 4 and 5, 0 selects); what it then
// reads is in a table made when the keys change (gb_drc.c: gbd_keys)
s_p1:
    push bx
    mov bl, al
    shr bl, 4
    and bx, 3
    mov bl, [drc_p1_tab + bx]
    mov [GB_IO(0x00)], bl
    pop bx
    ret

    AT_EVEN
s_rdt:
    push ax
    call s_rd
    mov [drc_tmp], al
    pop ax
    ret

// the byte at SI = drc_tmp, SI in the video memory (the translator knows:
// gb_drc.c, write_from). Nothing after the call. A pattern with nothing
// kept late is written here; the rest is s_wrt's, made to come back to
// the same place
s_wrv:
    cmp si, 0x9800
    jae wrv_other
    cmp byte ptr [gbv_tq_on], 0
    jne wrv_other
    mov [gbv_pw_last], si
    push ax
    mov al, [drc_tmp]
    call vram_pat_wr
    pop ax
    ret
    AT_EVEN
wrv_other:
    push bp
    mov bp, sp
    sub word ptr [bp + 2], 2    // (s_wrt returns two bytes on)
    pop bp
    // (falls into s_wrt)

// the byte at SI = drc_tmp. After the call: the Game Boy address of the
// next instruction (a word), where the run goes on through the dispatcher
// when the write was to the cartridge's registers or to an I/O register
s_wrt:
    // (the patterns first: what comes here most, from a program that
    // draws - the work RAM is written by the block itself)
    cmp si, 0x9800
    jae wrt_rest
    cmp si, 0x8000
    jb wrt_rest
    cmp byte ptr [gbv_tq_on], 0
    jne 0f
    mov [gbv_pw_last], si
    push ax
    mov al, [drc_tmp]
    call vram_pat_wr
    pop ax
.Lwrt_ret_di:
    pop si
    add si, 2
    jmp si
0:
    // the patterns kept for the next frame (wrt_tq), and the tile the one
    // written last, as it is fifteen times in sixteen: here, not through
    // wrt_pat_late and wrt_tq and back (three jumps and a push and pop of
    // the seventy cycles a byte, 125 bytes a frame in Donkey Kong Land)
    push ax
    mov ax, si
    and al, 0xF0
    cmp ax, [gbv_tq_last]
    jne wrt_pat_late
    and si, 15
    add si, [gbv_tq_lastp]
    mov al, [drc_tmp]
    mov [si], al
    pop ax
    pop si
    add si, 2
    jmp si
wrt_pat_late:
    pop ax
    mov [gbf_cyc], di
    mov di, ax
    mov al, [drc_tmp]
    jmp wrt_tq
// (The ways above and the work RAM's and high RAM's below leave DI alone:
// translated code calls s_wrt with the cycles only in DI, gb_drc.c,
// STUB_KEEP. Every other way puts them in gbf_cyc first - it uses DI, and
// what it calls reads gbf_cyc - and comes back through 9, which takes
// them from there.)
    AT_EVEN
wrt_rest:
    cmp si, 0xC000
    jae wrt_high
    cmp si, 0xA000
    jae .Lwrt_cart_j            // (a program with its variables in the cartridge's RAM)
    cmp si, 0x8000
    jb .Lwrt_low_j
    // (9800h-9FFFh: the maps, kept as screen 2's entries only;
    // DI preserved without touching gbf_cyc)
    // (patch 510) With no entries of a DMA waiting, a tile's number -
    // video bank 0 - here and an attribute byte - bank 1 - at
    // wrt_map_att: as vram_map_wr does them, but with neither its call
    // nor what it keeps for its other callers. A byte took 114 cycles
    // through it, and Donkey Kong Country writes 128 bytes of its maps
    // in every frame of a level
    mov word ptr [GB_DSH_OK], 0     // (patch 601: no DMA's copy is the map's now, gb_map.h)
    cmp byte ptr [gbv_mp_n], 0
    jne .Lwrt_map_far
    cmp byte ptr [gbc_vbk], 0
    jne .Lwrt_map_att_j
    push ax
    sub si, 0x9800
    shl si, 1
    mov al, [drc_tmp]
    cmp si, 0x0800
    jae .Lwrt_map_b
    mov ah, [si + GB_MAP2 + 1]
    and ah, 0xFE
    test al, al
    js .Lwrt_map_a8
    push si
    shr si, 6
    or ah, [si + GB_ROW88]      // (+1: tile 256 + n, the patterns from 8800h, as its row is numbered: patch 603)
    pop si
.Lwrt_map_a8:
    mov [si + GB_MAP2], ax
    pop ax
    pop si
    add si, 2
    jmp si
.Lwrt_low_j:
    jmp .Lwrt_low               // (too far now for the jump above)
    AT_EVEN
.Lwrt_map_att_j:
    jmp wrt_map_att
.Lwrt_cart_j:
    jmp wrt_cart                // (too far for the jump above: patch 515)
.Lwrt_map_b:
    // (9C00h's map)
    mov ah, [si + GB_MAP2 + 0x0800 + 1]
    and ah, 0xFE
    test al, al
    js .Lwrt_map_b8
    push si
    shr si, 6                   // (rows 32-63: 9C00h's)
    or ah, [si + GB_ROW88]
    pop si
.Lwrt_map_b8:
    mov [si + GB_MAP2 + 0x0800], ax
    pop ax
    pop si
    add si, 2
    jmp si
.Lwrt_map_far:
    push ax
    mov al, [drc_tmp]
    call vram_map_wr
    pop ax
    pop si
    add si, 2
    jmp si
    AT_EVEN
wrt_high:
    cmp si, 0xFE00
    jae 3f
    cmp si, 0xE000
    jb 2f
    sub si, 0x2000
2:
.Lwrt_ram:
    push ax
    mov al, [drc_tmp]
    WMAPPED si, .Lwrt_wm
    mov [si - GB_OFS], al
.Lwrt_wm_done:
    pop ax
    pop si
    add si, 2
    jmp si
    AT_EVEN
.Lwrt_wm:
    push es
    mov es, [gbc_wseg]
    mov es:[si], al
    pop es
    jmp .Lwrt_wm_done
    AT_EVEN
9:
    pop si
    add si, 2
    mov di, [gbf_cyc]
    jmp si
.Lwrt_low:
    // (0000h-1FFFh RAM enable no-op handled with DI still in register: Race Drivin')
    cmp si, 0x2000
    jae .Lwrt_mbc_save
    cmp byte ptr [drc_ramg], 0
    je .Lwrt_mbc_save
    push ax
    mov al, [drc_tmp]
    and al, 15
    cmp al, 10
    mov al, 1
    jne .Lwrt_rg0
    inc al
.Lwrt_rg0:
    cmp al, [drc_ramg]
    pop ax
    je .Lwrt_ret_di
.Lwrt_mbc_save:
    mov [gbf_cyc], di
    jmp 6f
    AT_EVEN
3:
    cmp si, 0xFF80
    jb 8f
    cmp si, 0xFFFF
    jne 2b                      // the high RAM
    mov [gbf_cyc], di
    // IE. Through C and the dispatcher only when it matters (gb_drc.c,
    // gbd_write: an event is due, or an interrupt is now enabled, asked
    // for and IME is set); else the register is written here. Pokemon
    // Pinball writes it 25 times a frame, around what it does with the
    // interrupts off: a twentieth of its time went through C for them
    // (patch 461)
    test di, di
    jle 6f
    push ax
    mov al, [drc_tmp]
    cmp byte ptr [gb + GB_IME], 0
    je .Lwrt_ie
    and al, [GB_IO(0x0F)]
    test al, 0x1F
    jz .Lwrt_ie
    pop ax
    jmp 6f
.Lwrt_ie:
    // (patch 582: STAT's events left out - by C, which sees whether this
    // write brings them back: gbf_hw.c, stat_wake)
    cmp byte ptr [gbf_stat_off], 0
    jne .Lwrt_ie_c
    mov al, [drc_tmp]
    mov [GB_IE], al
    pop ax
    jmp .Lwrt_ret_di
.Lwrt_ie_c:
    pop ax
    jmp 6f
.Lwrt_oam_j:
    jmp .Lwrt_ram               // (too far for the jump below: patch 515)
    AT_EVEN
8:
    cmp si, 0xFF00
    jb .Lwrt_oam_j              // the OAM
    // an I/O register written through a pointer: the sound's (FF10h-
    // FF3Fh) are kept as written, with a channel's start remembered
    // (gbf_hw.c: gbf_trig), and SCY, SCX, BGP, OBP0, OBP1, WY, WX
    // written with what they have are nothing: none of it for C.
    // (Batman's sound routine writes nine registers a frame this way,
    // some 200 cycles each through gbd_write.)
    cmp si, 0xFF10
    jb .Lwrt_io_save
    cmp si, 0xFF40
    jae wrt_vsame
    push ax
    mov al, [drc_tmp]
    mov [si - GB_OFS], al
    test al, 0x80
    jz wrt_snd_done
    mov al, 1
    cmp si, 0xFF14
    je wrt_trig
    mov al, 2
    cmp si, 0xFF19
    je wrt_trig
    mov al, 4
    cmp si, 0xFF1E
    je wrt_trig
    mov al, 8
    cmp si, 0xFF23
    jne wrt_snd_done
wrt_trig:
    or [gbf_trig], al
wrt_snd_done:
    pop ax
    jmp .Lwrt_ret_di
    AT_EVEN
.Lwrt_io_save:
    mov [gbf_cyc], di
    jmp 6f
// a pattern's byte (8000h-97FFh). gb_video.c is told where (gbv_pw_last:
// is the program rewriting the patterns of sprites on the screen?), and
// when it has found so the byte goes to the tile's copy that is shown a
// frame later (gb_video.c, "the patterns a frame late"), not to the tile
wrt_pat:
    cmp byte ptr [gbv_tq_on], 0
    jne wrt_tq
    mov [gbv_pw_last], si
    call vram_pat_wr
    mov ax, di
    jmp 9b
wrt_tq:
    push si
    and si, 0xFFF0
    cmp si, [gbv_tq_last]       // (the tile written last: its copy is known)
    pop si
    jne wrt_tq_look
    and si, 15
    add si, [gbv_tq_lastp]
    mov [si], al
    mov ax, di
    jmp 9b
wrt_tq_look:
    push bx
    mov bx, si
    shr bx, 4
    mov bl, [bx + 0xCC30 - 0x800]   // (TQ_IDX: the tile's copy in this frame's set, + 1)
    xor bh, bh
    test bl, bl
    jz wrt_tq_new
    shl bx, 4
    add bx, [gbv_tq_base]
    mov [gbv_tq_lastp], bx
    mov bx, si
    and bx, 0xFFF0
    mov [gbv_tq_last], bx
    mov bx, [gbv_tq_lastp]
    and si, 15
    mov [bx + si], al
    pop bx
    mov ax, di
    jmp 9b
wrt_tq_new:
    pop bx
    mov ax, di
    push ax
    push bx
    push cx
    push dx
    mov ax, si
    IA16_CALL gbv_tq_new        // (a copy for the tile; or, none left, no more copies)
    pop dx
    pop cx
    pop bx
    pop ax
    mov di, ax
    mov al, [drc_tmp]
    jmp wrt_pat
.Lwrt_lyc_no:
    jmp .Lwrt_mbc               // (C's: too far for wrt_lyc's four jumps, patch 515)
// LYC with the LCD on and no interrupt asked for at a mode (its own
// only, or none), no event due and no serial transfer: gbf_hw.c's
// gbf_io_write, GB_LYC, here. (A program with an interrupt at every
// line - X's title and its fades - writes the next line here 144 times
// a frame.)
wrt_lyc:
    cmp byte ptr [gb + GB_LCD_ON], 0
    je .Lwrt_lyc_no
    test byte ptr [GB_IO(0x41)], 0x38
    jnz .Lwrt_lyc_no
    cmp byte ptr [gbf_ser_on], 0
    jne .Lwrt_lyc_no
    cmp word ptr [gbf_cyc], 0
    jle .Lwrt_lyc_no
    push ax
    push bx
    push cx
    push dx
    mov ax, [gbf_ev_pos]
    sub ax, [gbf_cyc]           // the frame's cycle now
    mov [gbf_stat_done], ax
    mov cl, 114
    div cl                      // AL the line, AH the cycle in it
    // what LY is compared as, now (lyc_match)
    mov bl, al
    cmp al, 153
    jne 1f
    mov bl, 0xFF
    test ah, ah
    jz 3f
    cmp ah, 2
    je 3f
    mov bl, 153
    cmp ah, 1
    je 3f
    mov bl, 0
    jmp 3f
    AT_EVEN
1:
    test ah, ah
    jnz 3f
    test al, al
    jz 3f
    mov bl, 0xFF
3:
    mov al, [drc_tmp]
    mov ah, [GB_IO(0x45)]
    mov [GB_IO(0x45)], al
    test byte ptr [GB_IO(0x41)], 0x40
    jz 4f
    cmp ah, bl
    je 4f
    cmp al, bl
    jne 4f
    or byte ptr [GB_IO(0x0F)], 2     // (the signal rose)
4:
    IA16_CALL gbf_sched_asm
    pop dx
    pop cx
    pop bx
    pop ax
    cmp word ptr [gbf_cyc], 0
    jle 2f
    cmp byte ptr [gb + GB_IME], 0
    je 9b
    mov di, ax
    mov al, [GB_IE]
    and al, [GB_IO(0x0F)]
    test al, 0x1F
    mov ax, di
    jz 9b
2:
    // (an interrupt to take, or the next event is now)
    mov di, sp
    mov di, [di]
    mov di, cs:[di]
    add sp, 2
    mov [gb + GB_PC], di
    jmp s_exit
// A run of n (the word after the call) LD A, (HL+) / LD (DE), A / INC E
// (s_unr_de) or LD A, (HL+) / LD (BC), A / INC C (s_unr_bc) at once, by
// copy_do: Toki Tori's VRAM copies are written out so. CF: not done (the
// page would wrap, or copy_do cannot) - the block runs them one by one.
// Done: HL and E (C) on by n, A the last byte, the flags the last INC's
// (C kept); N is the block's to store
.macro UNR_RUN reg, lo
    push ax
    push si
    push di
    mov si, sp
    mov si, ss:[si + 6]         // the three words after the call
    // (patch 584) How many: the block's share (the first word), or, when
    // the run goes on past the block (the second word, the triplets from
    // here on in the ROM), as many of it as there is time for before the
    // next event - 5 cycles a triplet, DI the cycles left, twice as many
    // at double speed - and never fewer than the block's.
    mov ax, cs:[si + 2]
    cmp ax, cs:[si]
    je .Lunr_n_\@
    mov ax, di
    dec ax
    jle .Lunr_r_\@
    cmp byte ptr [gb_dbl], 0
    je 0f
    shl ax, 1
0:
    cmp ax, 5 * 255
    jb 0f
    mov ax, 5 * 255
0:
    div byte ptr cs:[unr_five - drc_stubs]
    xor ah, ah
    cmp ax, cs:[si + 2]
    jb 0f
    mov ax, cs:[si + 2]
0:
    cmp ax, cs:[si]
    jae .Lunr_n_\@
.Lunr_r_\@:
    mov ax, cs:[si]
.Lunr_n_\@:
    // AX the count wanted. E (or C) stays in its page: lo + count is 100h
    // at most - with more than the block's share, what fits; with the
    // block's share itself too many, one by one as before
    mov di, ax
    mov al, \lo
    xor ah, ah
    add ax, di
    cmp ax, 0x100
    jbe .Lunr_go_\@
    mov ax, 0x100
    sub al, \lo
    sbb ah, 0
    mov di, ax
    cmp di, cs:[si]
    jb .Lunr9_\@
.Lunr_go_\@:
    mov ax, di
    push si
    mov di, \reg
    mov si, bx
    call copy_do
    pop si
    jc .Lunr9_\@
    add bx, ax
    add \lo, al
    cmp ax, cs:[si]
    jne .Lunr_far_\@
    pop di
    pop si
    pop ax
    mov al, [copy_last]
    and ah, 0x01
    // (patch 583: the low nibble first - not zero 15 times in 16, and
    // then neither Z nor H is set)
    test \lo, 0x0F
    jz .Lunr1_\@
.Lunr2_\@:
    push si
    mov si, sp
    add word ptr ss:[si + 2], 6
    pop si
    clc
    ret
.Lunr1_\@:
    or ah, 0x10
    test \lo, \lo
    jnz .Lunr2_\@
    or ah, 0x40
    jmp .Lunr2_\@
.Lunr9_\@:
    pop di
    pop si
    pop ax
    push si
    mov si, sp
    add word ptr ss:[si + 2], 6
    pop si
    stc
    ret
    // More than the block's share done (AX of them): A, the flags, N and
    // the time as after them all, and on at the instruction after the
    // last - the run's first address is the third word - by s_exit_dyn:
    // its block if there is time left (there is: the count was by the
    // time), else the event. The block's own code after the call is not
    // come back to.
.Lunr_far_\@:
    mov di, ax
    shl ax, 1
    add ax, di
    add ax, cs:[si + 4]
    mov si, ax                  // the address to go on at
    mov ax, di
    shl ax, 1
    shl ax, 1
    add ax, di                  // 5 cycles a triplet
    cmp byte ptr [gb_dbl], 0
    je 0f
    inc ax
    shr ax, 1
0:
    pop di
    sub di, ax
    add sp, 2                   // (SI as it came)
    pop ax
    add sp, 2                   // (the call's return)
    mov al, [copy_last]
    and ah, 0x01
    test \lo, 0x0F
    jnz 0f
    or ah, 0x10
    test \lo, \lo
    jnz 0f
    or ah, 0x40
0:
    mov byte ptr [drc_n], 0
    jmp s_exit_dyn
.endm
unr_five:
    .byte 5
    AT_EVEN
s_unr_de:
    UNR_RUN dx, dl
s_unr_bc:
    UNR_RUN cx, cl

// A byte of the Color's palettes about to change (BX its index, 0-63; DI
// the cycles left, as a block has them): the line it shows from, as
// s_vreg's (0: the next frame's first), and when its palette has no
// change open at that line the picture's side is told (gb_video.c,
// gbv_cpal_touch; gbf_hw.c's cpal_touch is the same through C). Patch
// 506. All kept but the V30MZ's flags
cpd_touch_ob:
    cmp byte ptr [gbv_cpe_n], GB_CPE_N
    ja .Lcpt_ret                // (too many this frame)
    push dx
    mov dh, 8
    jmp .Lcpt_go
.Lcpt_ret:
    ret
cpd_touch_bg:
    cmp byte ptr [gbv_cpe_n], GB_CPE_N
    ja .Lcpt_ret
    push dx
    xor dh, dh
.Lcpt_go:
    push ax
    push si
    cmp byte ptr [gb + GB_LCD_ON], 0
    je .Lcpt_none
    mov ax, [gbf_ev_pos]
    sub ax, di
    // (the vertical blank, where most programs set them: from line 143's
    // 21st cycle on - 114 cycles a line)
    cmp ax, 143 * 114 + 21
    jae .Lcpt_none
    POS_TO_LINE cpt
    cmp al, 144
    jae .Lcpt_none
    mov dl, al
    cmp ah, 21
    jb .Lcpt_line
    inc dl
    cmp dl, 144
    jb .Lcpt_line
.Lcpt_none:
    xor dl, dl
.Lcpt_line:
    mov si, bx
    shr si, 3
    mov al, dh
    xor ah, ah
    add si, ax                  // the palette: 0-7 the background's, 8-15 the sprites'
    cmp [si + GB_CPE_PEND], dl
    je .Lcpt_out
    push bx
    push cx
    mov ax, si
    xor dh, dh
    IA16_CALL gbv_cpal_touch
    pop cx
    pop bx
.Lcpt_out:
    pop si
    pop ax
    pop dx
    ret

// The Color's palette data (BCPD at FF69h, OCPD at FF6Bh: SI) = AL, from
// the block (gb_drc.c: LDH (69h), A and LD (C), A when C was 69h or 6Bh as
// it was translated): the color's byte, and the index's increment. All
// kept but the V30MZ's flags
    AT_EVEN
s_cpd:
    push ax
    push bx
    mov bl, [si - GB_OFS - 1]   // (the index: BCPS, OCPS)
    mov ah, bl
    and bx, 63
    cmp si, 0xFF69
    jne 1f
    cmp [gbc_bcp + bx], al
    je 2f
    call cpd_touch_bg
    mov [gbc_bcp + bx], al
    or byte ptr [gbc_pal_dirty], 1
    jmp 2f
    AT_EVEN
1:
    cmp [gbc_ocp + bx], al
    je 2f
    call cpd_touch_ob
    mov [gbc_ocp + bx], al
    or byte ptr [gbc_pal_dirty], 2
2:
    test ah, 0x80
    jz 3f
    inc bl
    and bl, 63
    or bl, 0x80
    mov [si - GB_OFS - 1], bl
3:
    pop bx
    pop ax
    ret

.Lwrt_vs00_j:
    jmp .Lwrt_vs00              // (too far for the jump below: patch 515)
    AT_EVEN
wrt_vsame:
    // (the Color's registers written most, here and not through C:
    // the palettes' data with the index's increment, their indexes, the
    // video memory's bank, the work RAM's bank when mapped. Link's
    // Awakening DX: some 130 a frame, 200 cycles each through gbd_write)
    cmp byte ptr [gb_cgb], 0
    je .Lwrt_vs00_j
    cmp si, 0xFF68
    jb .Lwrt_cgb_vbk
    cmp si, 0xFF6C
    jae .Lwrt_cgb_svbk_j
    push ax
    push bx
    mov al, [drc_tmp]
    test si, 1
    jz .Lwrt_cgb_ps             // (BCPS, OCPS: as written)
    mov bl, [si - GB_OFS - 1]   // (the index)
    mov ah, bl
    and bx, 63
    cmp si, 0xFF69
    jne 1f
    cmp [gbc_bcp + bx], al
    je 2f
    call cpd_touch_bg
    mov [gbc_bcp + bx], al
    or byte ptr [gbc_pal_dirty], 1
    jmp 2f
    AT_EVEN
1:
    cmp [gbc_ocp + bx], al
    je 2f
    call cpd_touch_ob
    mov [gbc_ocp + bx], al
    or byte ptr [gbc_pal_dirty], 2
2:
    test ah, 0x80
    jz 3f
    inc bl
    and bl, 63
    or bl, 0x80
    mov [si - GB_OFS - 1], bl
3:
    pop bx
    pop ax
    jmp .Lwrt_ret_di
.Lwrt_cgb_ps:
    mov [si - GB_OFS], al
    pop bx
    pop ax
    jmp .Lwrt_ret_di
.Lwrt_cgb_svbk_j:
    // (patch 512: SVBK from here. With the DMA's registers before it
    // (patch 508) .Lwrt_cgb_svbk was no longer within a short jump of
    // the comparison above, and the assembler makes of that a jump over
    // a long one without a word: every byte of a palette, which goes on
    // from that comparison, paid a taken jump - 4 cycles, and its
    // routine at the other parity. Link's Awakening DX writes 65 a
    // frame. host/gbrelax.py lists the jumps made long: to run after a
    // change here)
    jmp .Lwrt_cgb_svbk
    AT_EVEN
.Lwrt_cgb_vbk:
    cmp si, 0xFF4F
    jne .Lwrt_cgb_dma
    push ax
    mov al, [drc_tmp]
    mov [si - GB_OFS], al
    and al, 1
    mov [gbc_vbk], al
    neg al
    and al, 0x40
    mov byte ptr [gbc_vofs + 1], al     // (0 or 4000h)
    pop ax
    jmp .Lwrt_ret_di
    AT_EVEN
.Lwrt_cgb_dma:
    // (patch 508) HDMA1-HDMA4, the DMA's source and destination: kept as
    // written and no more (gbf_hw.c, gbc_io_write) - here. A DMA is five
    // registers written and only the fifth, HDMA5, does anything; each of
    // the four went through gbd_write, some 270 cycles: Donkey Kong
    // Country starts three DMAs a frame, Shantae six
    cmp si, 0xFF51
    jb .Lwrt_vs00
    cmp si, 0xFF54
    ja .Lwrt_vs00
    push ax
    mov al, [drc_tmp]
    mov [si - GB_OFS], al
    pop ax
    jmp .Lwrt_ret_di
.Lwrt_cgb_svbk:
    cmp si, 0xFF70
    jne .Lwrt_vs00
    cmp byte ptr [gbc_wmap], 0
    je .Lwrt_vs00
    push ax
    mov al, [drc_tmp]
    mov [si - GB_OFS], al
    and al, 7
    jnz 1f
    inc al
1:
    mov [gbc_svbk], al
    add al, 0x0A                // (the segment: gbf_hw.c, WMAP_SEG)
    mov byte ptr [gbc_wseg + 1], al
    pop ax
    jmp .Lwrt_ret_di
    AT_EVEN
.Lwrt_vs00:
    cmp si, 0xFF45
    jne .Lwrt_vs0
    mov [gbf_cyc], di
    jmp wrt_lyc
.Lwrt_vs0:
    cmp si, 0xFF42
    jb .Lwrt_io_save
    cmp si, 0xFF4C
    jae .Lwrt_io_save
    cmp si, 0xFF44
    jb 1f
    cmp si, 0xFF47
    jb .Lwrt_io_save
1:
    push ax
    mov al, [drc_tmp]
    cmp al, [si - GB_OFS]
    pop ax
    je .Lwrt_ret_di
    mov [gbf_cyc], di
6:
.Lwrt_mbc:
    // the write that changes the second ROM area's bank, here (2000h up
    // to MBC1's and MBC3's 3FFFh or MBC5's 2FFFh; gb_main.c: gbf_plat_map)
    mov di, si
    shr di, 8
    // (0000h-1FFFh of an MBC1, 3 or 5, "the RAM on or off", with what it
    // already is: nothing to do. Race Drivin' writes there 68 times a
    // frame, zeros mostly; a tenth of its time went through C for them)
    cmp di, 0x20
    jae wrt_bank
    cmp byte ptr [drc_ramg], 0
    je wrt_bank
    push ax
    mov al, [drc_tmp]
    and al, 15
    cmp al, 10
    mov al, 1
    jne 1f
    inc al
1:
    cmp al, [drc_ramg]
    pop ax
    je 9b
.Lwrt_c_j:
    jmp 6f
    AT_EVEN
wrt_bank:
    // (C's by the jump above: 6 is too far for these three - patch 515)
    cmp di, [drc_mbc_lo]
    jb .Lwrt_c_j
    cmp di, [drc_mbc_top]
    jae .Lwrt_c_j
    or di, [drc_mbc_or]         // (MBC2: only with the address' bit 8 set)
    test di, 1
    jz .Lwrt_c_j
    push ax
    push dx
    mov al, [drc_tmp]
wrt_bank_al:
    and al, [drc_mbc_and]
    mov [gb + GB_BANK_LO], al
    jnz 1f
    cmp byte ptr [drc_mbc_z1], 0
    je 1f
    mov al, 1
1:
    xor ah, ah
    or ax, [drc_mbc_hi]
    and ax, [drc_bank_mask]
    cmp ax, [gb + GB_ROMX]
    je 2f
    mov [gb + GB_ROMX], ax
    mov dx, ax
    inc dx
    or dx, [drc_kodd]           // (the other speed's keys: gb_drc.c, kodd_set; the hash drops the bit)
    mov [drc_keyx], dx
    shl dx, 5
    mov [drc_hashx], dx
    mov dx, ax
    and dx, 3
    shl dx, 14
    mov [gbf_romx_off], dx
    shr dx, 4
    add dx, 0x2C00
    mov [drc_segtab + 2], dx
    shr ax, 2
    add ax, [0xFDAC]            // (drc_rom_base, gb_drc.h: the ROM's first bank in the PSRAM)
    out 0xD4, ax                // the ROM1 window's bank
    pop dx
    pop ax
    // (code in the second area itself: through the dispatcher)
    mov di, sp
    mov di, [di]
    mov di, cs:[di]
    call reg_switch             // (the block's own bytes read: now the region may move)
    cmp di, 0x4000
    jb 9b
    // (code in the Game Boy's RAM is not the bank's either: on. Wario
    // Land 3's far call in the high RAM - bank, CALL, bank back, RET - was
    // four blocks looked up and compared 13 times a frame; two now)
    cmp di, 0x8000
    jae 9b
    add sp, 2
    mov [gb + GB_PC], di
    jmp s_exit
2:
    pop dx
    pop ax
    jmp 9b
    AT_ODD
6:
    // the cartridge's registers or an I/O register: C (gb_drc.c:
    // gbd_write), which says whether the dispatcher is needed: 1 yes (an
    // interrupt may be due, the time's events have changed, the first ROM
    // area has another bank), 2 if the code is in the second ROM area
    // (it has another bank), 0 no
    call s_cwrite
    cmp byte ptr [drc_must], 0
    jne 1f
    call reg_switch             // (gbf_plat_map leaves the region to the block's way out)
    jmp 9b
1:
    mov di, sp
    mov di, [di]                // (where the call returns to: the word)
    mov di, cs:[di]             // the next instruction's address
    call reg_switch
    cmp byte ptr [drc_must], 2
    jne 7f
    cmp di, 0x4000
    jb 9b                       // (code in the first ROM area: on)
    cmp di, 0x8000
    jae 9b                      // (and code in the RAM)
7:
    add sp, 2
    mov [gb + GB_PC], di
    jmp s_exit
5:
wrt_cart:
    // the cartridge's RAM
    cmp byte ptr [drc_ram_ok], 1
    jb 8f
    ja .Lwrt_ret_di             // (none, or disabled: lost)
    mov es, [drc_ram_seg]
    push ax
    mov al, [drc_tmp]
    mov es:[si], al
    pop ax
    dec word ptr [drc_cart_n]
    jnz .Lwrt_ret_di
    mov byte ptr [drc_cart_req], 1
    jmp .Lwrt_ret_di
8:
    mov [gbf_cyc], di
    call s_cwrite
    jmp 9b

// LD (nn), A where nn is the register of the second ROM area's bank
// (the translator knows: gb_drc.c), A in AL: wrt_bank without the looking
// at the address. After the call the next instruction's address, as for
// s_wrt. (Super Mario Land 2's map reads its data through a routine that
// sets the bank and sets it back: 160 times a frame, a fifth of the
// frame's time in s_wrt.)
s_bankx:
    push ax
    push dx
    jmp wrt_bank_al

// the same from a block in the first ROM area, which goes on whatever the
// second holds: no address after the call, back at once
    AT_EVEN
s_bank0:
    push ax
    and al, [drc_mbc_and]
    mov [gb + GB_BANK_LO], al
    jnz bank0_set
    cmp byte ptr [drc_mbc_z1], 0
    je bank0_set
    mov al, 1
bank0_set:
    xor ah, ah
    or ax, [drc_mbc_hi]
    and ax, [drc_bank_mask]
    cmp ax, [gb + GB_ROMX]
    je bank0_done               // (the same bank: DX not even saved)
    push dx
    mov [gb + GB_ROMX], ax
    mov dx, ax
    inc dx
    or dx, [drc_kodd]           // (the other speed's keys: gb_drc.c, kodd_set; the hash drops the bit)
    mov [drc_keyx], dx
    shl dx, 5
    mov [drc_hashx], dx
    mov dx, ax
    and dx, 3
    shl dx, 14
    mov [gbf_romx_off], dx
    shr dx, 4
    add dx, 0x2C00
    mov [drc_segtab + 2], dx
    shr ax, 2
    add ax, [0xFDAC]            // (drc_rom_base)
    out 0xD4, ax                // the ROM1 window's bank
    call reg_switch             // (s_bank0: from a block of the first area, in every region)
    pop dx
bank0_done:
    pop ax
    ret

// A byte fetched from another ROM bank: LD (nn), A / LD (bank), A / LD A,
// (HL) or LD A, (HL+) / LD (DE), A or LD (BC), A / LD A, n / LD (nn), A /
// LD (bank), A - nn in the cartridge's RAM, where the program keeps the
// bank's number - in a block of the first ROM area (Super Mario Land 2
// reads its levels and its map a byte at a time through three routines
// that are this and a RET: 190 times a frame where a level scrolls, each
// the general write twice, the bank's change twice, a read and a write
// through pointers). After the call: which of the three (0: (HL) to (DE),
// 1: (HL+) to (BC), 2: (HL) to (BC)), nn, n, the seven instructions'
// cycles. Back after those with the carry clear when it was done; set,
// and nothing done, when it is not the plain case (the cartridge's RAM
// not plain RAM switched on, HL in the echo, the OAM or the I/O
// registers, the place written not in the cartridge's RAM, the work RAM
// or the high RAM): the block then does the seven instructions.
s_far:
    pop si
    cmp byte ptr [drc_ram_ok], 1
    jne far_no
    cmp bh, 0xE0                // (read: anything below the echo, and the high RAM)
    jb far_src
    cmp bx, 0xFF80
    jb far_no
far_src:
    mov di, dx
    cmp byte ptr cs:[si], 0
    je far_dest
    mov di, cx
far_dest:
    cmp di, 0xA000
    jb far_no
    cmp di, 0xE000
    jb far_go
    cmp di, 0xFF80              // (written: the cartridge's RAM, the work RAM, the high RAM)
    jb far_no
    cmp di, 0xFFFF
    je far_no
far_go:
    push di
    mov es, [drc_ram_seg]
    mov di, cs:[si + 1]
    mov es:[di], al             // (the bank's number, where the program keeps it)
    // the byte. Only a read from the second ROM area sees the bank the
    // program asks for, and nothing else can see it before it is set
    // back (this is one piece: no interrupt between): the ROM1 window
    // alone is moved for the read, not the machine's bank
    cmp bh, 0x80
    jae far_mem
    cmp bh, 0x40
    jae far_romx
    mov es, [drc_segtab]
    mov al, es:[bx]
    jmp far_got
far_romx:
    push dx
    push ax
    and al, [drc_mbc_and]       // (the bank, as s_bank0 makes it)
    jnz far_bank
    cmp byte ptr [drc_mbc_z1], 0
    je far_bank
    mov al, 1
far_bank:
    xor ah, ah
    or ax, [drc_mbc_hi]
    and ax, [drc_bank_mask]
    mov dx, ax
    shr ax, 2
    add ax, [0xFDAC]            // (drc_rom_base: both, as the port wants them)
    // (the ROM1 window holds four banks: when the one asked for is in the
    // window already there, neither move of it is needed)
    mov di, [gb + GB_ROMX]
    shr di, 2
    add di, [0xFDAC]
    cmp ax, di
    je 81f
    out 0xD4, ax                // the ROM1 window's bank
81:
    and dx, 3
    shl dx, 10
    add dx, 0x2C00
    mov es, dx
    mov dl, es:[bx]
    cmp ax, di
    je 82f
    mov ax, di
    out 0xD4, ax
82:
    pop ax                      // (AH: the flags)
    mov al, dl
    pop dx
    jmp far_got
far_mem:
    cmp bh, 0xA0
    jb far_vram
    cmp bh, 0xC0
    jae far_plain
    mov al, es:[bx]             // (the cartridge's RAM)
    jmp far_got
far_vram:
    push si
    mov si, bx
    call vram_rd                // (the video memory: gb_map.h)
    pop si
    jmp far_got
far_plain:
    WMAPPED bx, .Lfar_wm
    mov al, [bx - GB_OFS]       // (the work RAM)
    jmp far_got
.Lfar_wm:
    push es
    mov es, [gbc_wseg]
    mov al, es:[bx]
    pop es
far_got:
    cmp byte ptr cs:[si], 1
    jne far_put
    inc bx
far_put:
    pop di
    cmp di, 0xC000
    jae far_work
    mov es, [drc_ram_seg]
    mov es:[di], al
    jmp far_back
far_work:
    WMAPPED di, .Lfarw_wm
    mov [di - GB_OFS], al
    jmp far_back
.Lfarw_wm:
    push es
    mov es, [gbc_wseg]
    mov es:[di], al
    pop es
far_back:
    // A, the bank's number kept, the bank: n (the machine's bank moves
    // only if n is not what it was last set to)
    mov al, cs:[si + 3]
    mov es, [drc_ram_seg]
    mov di, cs:[si + 1]
    mov es:[di], al
    cmp al, [gb + GB_BANK_LO]
    je far_same
    call s_bank0
far_same:
    mov di, ax
    xor ax, ax
    mov al, cs:[si + 4]
    sub [gbf_cyc], ax
    mov ax, di
    add si, 5
    clc
    jmp si
far_no:
    add si, 5
    stc
    jmp si

// gbf_write(SI, drc_tmp), the registers kept
// GB-AOT.md, regions: the region of the second ROM area's bank in view,
// put in view (port C0h) - from a block of the first area (the same in
// every region) or after the block's own bytes are read. Every register
// and the flags kept
    AT_EVEN
reg_switch:
    pushf
    cmp byte ptr [drc_rx_seg], 0
    jne 1f
    popf
    ret
1:
    push ax
    push bx
    mov bx, [gb + GB_ROMX]
    xor bh, bh
    mov al, [bx + 0xB700]       // AOT_REG
    test al, al
    jz 2f
    cmp al, [drc_reg_c0]
    je 2f
    mov bl, al
    and bl, 7                           // (LZ_OK, gb_drc.h)
    cmp byte ptr [bx + 0xFC90], 2       // (drc_lz.ok: the region has its copy, and the frame's lists)
    je 3f
    // (not yet: made now - gb_drc.c, gbd_aot_need)
    push cx
    push dx
    push si
    push di
    push es
    IA16_CALL gbd_aot_need
    pop es
    pop di
    pop si
    pop dx
    pop cx
    mov bx, [gb + GB_ROMX]
    xor bh, bh
    mov al, [bx + 0xB700]
3:
    mov [drc_reg_c0], al
    out 0xC0, al
2:
    pop bx
    pop ax
    popf
    ret

s_cwrite:
    push ax
    push bx
    push cx
    push dx
    mov ax, si
    mov dl, [drc_tmp]
    IA16_CALL gbd_write
    pop dx
    pop cx
    pop bx
    pop ax
    ret

// push SI on the Game Boy's stack (anywhere: the fast case is inline)
    AT_EVEN
s_push:
    lea di, [bp - 2]
    // (a stack in the work RAM or the high RAM: PUSH AF comes here
    // whatever the stack)
    cmp di, 0xFF80
    jae 2f
    cmp di, 0xC000
    jb 0f
    cmp bp, [gbc_wtop]
    ja 0f
3:
    mov [di - GB_OFS], si
    mov bp, di
    ret
    AT_EVEN
2:
    cmp bp, di
    jae 3b
0:
    // (a stack in the cartridge's RAM, when that is plain RAM)
    cmp di, 0xA000
    jb 1f
    cmp bp, 0xC000
    ja 1f
    cmp byte ptr [drc_ram_ok], 1
    jne 1f
    mov es, [drc_ram_seg]
    mov es:[di], si
    mov bp, di
    ret
1:
    push ax
    mov ax, si
    mov [drc_tmp], ah
    lea si, [bp - 1]
    call s_wr_noexit
    mov [drc_tmp], al
    lea si, [bp - 2]
    call s_wr_noexit
    lea bp, [bp - 2]
    pop ax
    ret
// (a write that goes on in any case: gbf_write does it all)
s_wr_noexit:
    cmp si, 0xC000
    jb s_cwrite
    cmp si, 0xFE00
    jae s_cwrite
    cmp si, 0xE000
    jb 1f
    sub si, 0x2000
1:
    push ax
    mov al, [drc_tmp]
    WMAPPED si, .Lwrn_wm
    mov [si - GB_OFS], al
    pop ax
    ret
.Lwrn_wm:
    push es
    mov es, [gbc_wseg]
    mov es:[si], al
    pop es
    pop ax
    ret

// SI = the word popped
s_pop:
    cmp bp, 0xFF80
    jae 2f
    cmp bp, 0xC000
    jb 0f
    cmp bp, [gbc_wtop2]         // (DFFEh, CFFEh with the banks mapped)
    ja 0f
3:
    mov si, [bp - GB_OFS]
    lea bp, [bp + 2]
    ret
    AT_EVEN
2:
    cmp bp, 0xFFFD
    jbe 3b
0:
    cmp bp, 0xA000
    jb 1f
    cmp bp, 0xBFFE
    ja 1f
    cmp byte ptr [drc_ram_ok], 1
    jne 1f
    mov es, [drc_ram_seg]
    mov si, es:[bp]
    lea bp, [bp + 2]
    ret
1:
    // the stack pointer in the ROM (Donkey Kong Land draws with POPs from
    // tables there, 64 a frame; each was two calls of s_rd): the word
    // from its area's segment, if it does not cross to the other area
    cmp bp, 0x7FFE
    ja 4f
    mov es, [drc_segtab + 2]
    cmp bp, 0x4000
    jae 5f
    cmp bp, 0x3FFE
    ja 4f
    mov es, [drc_segtab]
5:
    mov si, es:[bp]
    lea bp, [bp + 2]
    ret
4:
    push ax
    mov si, bp
    call s_rd
    mov [drc_tmp], al
    lea si, [bp + 1]
    call s_rd
    mov ah, al
    mov al, [drc_tmp]
    mov si, ax
    lea bp, [bp + 2]
    pop ax
    ret

// PUSH AF: F from AH and drc_n as the Game Boy has it
s_push_af:
    mov di, ax
    mov al, ah
    shl al, 1
    and al, 0xA0                // Z (40h -> 80h), H (10h -> 20h)
    test ah, 1
    jz 1f
    or al, 0x10                 // C
1:
    or al, [drc_n]
    xor ah, ah                  // AX = F
    mov si, di
    xchg ax, si                 // AX = flags:A, SI = 00:F
    mov ah, al
    xor al, al                  // AX = A:00
    or si, ax                   // SI = A:F
    mov ax, di
    jmp s_push

// POP AF
s_pop_af:
    // (the stack in the work RAM, as it nearly always is: the word here,
    // not through s_pop - its call and return are 15 cycles on the console)
    cmp bp, 0xC000
    jb 2f
    cmp bp, [gbc_wtop2]
    ja 2f
    mov si, [bp - GB_OFS]
    lea bp, [bp + 2]
    jmp 3f
2:
    call s_pop                  // SI = A:F
3:
    mov ax, si
    xchg al, ah                 // AL = A, AH = F
    mov di, ax
    and ah, 0x40
    mov [drc_n], ah
    mov ax, di
    shr ah, 1
    and ah, 0x50                // Z (80h -> 40h), H (20h -> 10h)
    test di, 0x1000
    jz 1f
    or ah, 1
1:
    ret

// INC (HL), DEC (HL): the flags in AH before and after (C kept). After the
// call: the next instruction's address, as s_wrt
s_inc_hl:
    push ax                     // (A and the flags from before)
    mov si, bx
    call s_rd
    shr ah, 1                   // CF = C
    inc al
    jmp 1f
    AT_EVEN
s_dec_hl:
    push ax
    mov si, bx
    call s_rd
    shr ah, 1
    dec al
1:
    lahf                        // the new Z and H, the old C
    mov [drc_tmp], al
    pop si
    and si, 0x00FF
    and ax, 0xFF00
    or ax, si
    mov si, bx
    jmp s_wrt

// (patch 392: the loops Castlevania Legends keeps in RAM, with C for the count)
s_fill2:
    FILL_LOOP cl
// (patch 481) Four bytes a turn, B for the count, 12 cycles a turn, into
// the work RAM or the high RAM: LD (HL+), A four times / DEC B / JR NZ
// (Wario Land 3 clears its list of sprites with it every frame), or
// (\skip) LD (HL+), A / INC HL three times / DEC B / JR NZ, one byte in
// four written (Super Mario Bros. Deluxe puts its sprites away with it).
// As the other loops: the turns B and the time allow, less the last one.
.macro FILL4_LOOP skip, cnt=ch
    push ax
    mov al, \cnt
    xor ah, ah
    dec al
    mov si, ax
    mov di, 12
    call copy_k
    jz 9f
    mov si, ax
    shl si, 2
    add si, bx
    jc 9f
    cmp bx, 0xC000
    jb 9f
    cmp si, [gbc_wtop]
    jbe 1f
    cmp bx, 0xFF80
    jb 9f
    cmp si, 0xFFFF
    ja 9f
1:
    mov di, bx
    sub di, GB_OFS
    push ss
    pop es
    push cx
    mov cx, ax                  // the turns
    mov si, sp
    mov si, ss:[si + 2]         // (A, as it was pushed)
    xchg ax, si                 // AL = A, SI = the turns
    cld
.if \skip
3:
    stosb
    add di, 3
    loop 3b
.else
    mov ah, al
    shl cx, 1
    rep stosw
.endif
    pop cx
    mov ax, si
    sub \cnt, al
    shl ax, 2
    add bx, ax
    mov si, ax
    shl ax, 1
    add ax, si                  // 12 cycles a turn
    call cyc_off
9:
    pop ax
    ret
.endm
s_fill4:
    FILL4_LOOP 0
    AT_ODD
s_fill4s:
    FILL4_LOOP 1
s_copy5:    // LD A, (HL+) / LD (DE), A / INC DE / DEC C / JR NZ
    COPY_LOOP bx, dx, cl, 0, 10
// (Crystalis's rows of its maps: 12 cycles a turn)
s_copy6:    // LD A, (HL+) / LD (DE), A / INC DE / DEC B / LD A, B / OR A / JR NZ
    COPY_LOOP bx, dx, ch, 0, 12
// ... with INC E for INC DE (Super Mario Land 2's copies into its work
// RAM): only when the turns done here leave E in its page (00h at most,
// as the INC E after the last of them would)
s_copye:    // LD A, (HL+) / LD (DE), A / INC E / DEC B / JR NZ
    push ax
    mov al, ch
    xor ah, ah
    dec al
    mov si, ax
    call copye_cyc
    call copy_k
    jz 9f
    mov si, dx
    and si, 0x00FF
    add si, ax
    cmp si, 0x100
    ja 9f
    mov si, bx
    mov di, dx
    call copy_do
    jc 9f
    add bx, ax
    add dl, al
    sub ch, al
    push dx
    call copye_cyc
    mul di
    pop dx
    call cyc_off
9:
    pop ax
    ret
// DI = a turn's cycles: 9, or at double speed 10 - the block's own turn is
// counted as 5 there, not 4 and a half (gb_drc.c, ds_cyc: the odd half is
// not carried round the loop), and the time is to be what the block's
// turns would make it
copye_cyc:
    mov di, 9
    cmp byte ptr [gb_dbl], 0
    je 1f
    inc di
1:
    ret
// the maps' entries a DMA wrote (gb_video.c, gbv_mp_flush) put in place,
// block by block; everything kept but the flags
mp_flush:
    mov word ptr [GB_DSH_OK], 0     // (patch 601: gb_map.h)
    push si
    push di
    push cx
    push bx
    push ax
    push es
    push ss
    pop es
    cld
    push dx
    mov si, GB_MPEND
    mov bx, GB_MP_BLK
    xor dx, dx
    mov dl, [gbv_mp_n]
    add dx, bx                  // (the last block's end)
1:
    cmp bx, dx
    jae 9f
    mov al, [bx]
    xor ah, ah
    mov di, ax
    and di, 0x7F
    shl di, 4
    add di, GB_MAP2
    test al, 0x80
    jz 2f
    add di, 0x1000              // (9C00h's: GB_MAP2B)
2:
    mov cx, 8
    rep movsw
    inc bx
    jmp 1b
9:
    mov byte ptr [gbv_mp_n], 0
    mov di, GB_MP_BITS
    xor ax, ax
    mov cx, 16
    rep stosw
    pop dx
    pop es
    pop ax
    pop bx
    pop cx
    pop di
    pop si
    ret

// (patch 600) LD (HL+), A x 4 / DEC C / JR NZ: s_fill4 with C for the
// count. Mario Tennis clears with it, 3% of its frame in a match.
s_fill4c:
    FILL4_LOOP 0, cl

// (patch 600) A row or a column of a map written from a table that has
// two bytes an entry, one of them read:
//     LD A, (HL+) / INC L / LD (DE), A / INC E / DEC B / JR NZ
//     LD A, (HL+) / INC L / LD (DE), A / LD A, E / ADD A, 20h / LD E, A /
//         LD A, D / ADC A, 0 / LD D, A / DEC B / JR NZ
// Donkey Kong Country sends the new column and the new row of its level
// so, the tiles' numbers and then their attributes, 128 bytes in every
// frame: each byte a turn of translated code and a call of s_wrt, 160
// cycles of the console's, a sixth of the frame. At the block's start:
// the turns but the last - which is the block's own, so A and the flags
// are its - done here, each byte put where s_wrt would put it
// (vram_map_wr). As many as there is time for before the next event, at
// what the translated turn takes: 10 cycles and 17, or 5 and 9 of the
// count's units at double speed. Only with DE in a map and staying in it
// (a row: E not past FFh; a column: not its map's last entry), and HL in
// the work RAM below its banks' end, L not past FEh: a turn that wraps E
// or L is the block's.
// BX = HL, DX = DE, CH = B.
.macro MAP_LOOP col
    push ax
    xor ax, ax
    mov al, ch
    dec al                      // (B = 0 counts 256)
    jz 9f
    cmp dx, 0x9800
    jb 9f
    cmp dx, 0xA000
    jae 9f
.if \col
    mov si, dx
    or si, 0x03FF               // (the entries before its map's last one)
    sub si, dx
    shr si, 5
.else
    mov si, dx
    not si
    and si, 0x00FF
.endif
    cmp ax, si
    jbe 1f
    mov ax, si
1:
    cmp bh, 0xC0
    jb 9f
    cmp bh, [gbc_wtop + 1]
    jae 9f
    mov si, bx
    and si, 0x00FF
    neg si
    add si, 0x00FE
    js 9f
    shr si, 1
    cmp ax, si
    jbe 2f
    mov ax, si
2:
    mov si, [gbf_cyc]
    dec si                      // (never as far as the event itself)
    jle 9f
    push dx
    push ax
    mov ax, si
    xor dx, dx
.if \col
    mov si, 17
    cmp byte ptr [gb_dbl], 0
    je 3f
    mov si, 9
.else
    mov si, 10
    cmp byte ptr [gb_dbl], 0
    je 3f
    mov si, 5
.endif
3:
    div si                      // AX = the turns there is time for
    pop dx
    cmp ax, dx
    jbe 4f
    mov ax, dx
4:
    pop dx
    test ax, ax
    jz 9f
    push si                     // (the units a turn)
    push cx
    push ax
    mov cx, ax
    mov word ptr [GB_DSH_OK], 0     // (patch 601: gb_map.h)
    cmp byte ptr [gbv_mp_n], 0
    je 5f
    call mp_flush               // (the entries a DMA wrote first, as vram_map_wr)
5:
    // the entries' place, as vram_map_wr has it; DI at the numbering of
    // the entry's row (patch 603: gb_map.h, GB_ROW88)
    mov si, dx
    sub si, 0x9800
    shl si, 1
    mov di, si
    shr di, 6
    add di, GB_ROW88
    cmp si, 0x0800
    jb 6f
    add si, 0x0800              // (9C00h's map)
6:
    cmp byte ptr [gbc_vbk], 0
    jne 8f
7:
    // (video bank 0: the tile's number, the entry's other bits kept)
    mov al, [bx - GB_OFS]
    add bx, 2
    mov ah, [si + GB_MAP2 + 1]
    and ah, 0xFE
    test al, al
    js 70f
    or ah, [di]                 // (+1: tile 256 + n, the patterns from 8800h)
70:
    mov [si + GB_MAP2], ax
.if \col
    add si, 0x40
    inc di                      // (the next row's numbering)
.else
    add si, 2
    test si, 0x3E
    jnz 71f
    inc di                      // (into the next row)
71:
.endif
    loop 7b
    jmp 80f
8:
    // (video bank 1: the attributes)
    mov al, [bx - GB_OFS]
    add bx, 2
    call vram_map_att_off
.if \col
    add si, 0x40
.else
    add si, 2
.endif
    loop 8b
80:
    pop ax
    pop cx
    sub ch, al
.if \col
    mov si, ax
    shl si, 5
    add dx, si
.else
    add dl, al
.endif
    pop si
    push dx
    mul si                      // (under 65,536: the turns fit the time)
    pop dx
    sub [gbf_cyc], ax
9:
    pop ax
    ret
.endm
s_map_row:
    MAP_LOOP 0
s_map_col:
    MAP_LOOP 1

// (patch 604) Crystalis's rectangles. Its routine at 1768h copies C rows
// of B bytes from HL to DE, both pointers 20h on after each row -
//   LD A, C / CP 0 / JR Z, end / LD A, B / CP 0 / JR Z, end
//   PUSH BC / PUSH HL / PUSH DE
//   row: LD A, (HL+) / LD (DE), A / INC DE / DEC B / LD A, B / OR A /
//        JR NZ, row
//   POP DE / POP HL / LD BC, 20h / ADD HL, BC / PUSH HL / PUSH DE /
//   POP HL / LD BC, 20h / ADD HL, BC / PUSH HL / POP DE / POP HL /
//   POP BC / DEC C / PUSH BC / PUSH HL / PUSH DE / LD A, C / OR A /
//   JR NZ, row / POP DE / POP HL / POP BC
//   end: RET
// (gb_drc.c has the 50 bytes) - and the game makes its screen with it:
// each row was s_copy6 for all its bytes but one and the block's own turn
// for that one, then twenty instructions of pushes and pops, some 500
// cycles a row, and a fifth of the frame went there while it walks.
// Called at the routine's first instruction, the word after the call the
// address of "row". The rows there is time for before the next event,
// after the routine's start, are copied here - a row a call of copy_do;
// a row that does not copy stops them - and the machine is left as the
// routine has it then: BC, HL and DE pushed as they are after those rows
// and, at "row" for the next one, A = C and the flags of OR A; or, with
// all the rows done and time for the end too, the three words under the
// stack as the last PUSHes left them, A = 0, the flags of the last OR A,
// and the routine returned. Either way on by the tables (s_exit_dyn),
// not back into the block; no row done, back into it and nothing changed.
// The time: 22 cycles for the start, 12 a byte and 57 more a row, 12 for
// the end. At double speed, as the blocks count it (gb_drc.c, ds_cyc: an
// odd half dropped at a block's end): 11, 6 a byte and 28 a row, 6.
    AT_EVEN
s_rect:
    pop si
    add si, 2
    push si
    push ax
    test cl, cl
    jz .Lrect_no
    test ch, ch
    jz .Lrect_no
    // (the stack, and six bytes under it, where they are read and
    // written here: the work RAM's part in the internal RAM, the high RAM)
    cmp bp, 0xC006
    jb .Lrect_no
    mov ax, [gbc_wtop]
    sub ax, 2
    cmp bp, ax
    jbe 1f
    cmp bp, 0xFF86
    jb .Lrect_no
    cmp bp, 0xFFFD
    ja .Lrect_no
1:
    mov al, ch
    xor ah, ah
    mov di, ax
    shl ax, 1
    add ax, di
    shl ax, 2
    add ax, 57
    cmp byte ptr [gb_dbl], 0
    je 2f
    dec ax
2:
    mov di, ax                  // DI = a row's cycles
    mov ax, [gbf_cyc]
    dec ax                      // (never as far as the event itself)
    jle .Lrect_no
    cmp byte ptr [gb_dbl], 0
    je 3f
    shl ax, 1
3:
    sub ax, 22                  // (the start)
    jbe .Lrect_no
    mov si, ax                  // SI = the time left after it
    push dx
    xor dx, dx
    div di                      // AX = the rows it is for
    pop dx
    test ax, ax
    jz .Lrect_no
    test ah, ah
    jnz 4f
    cmp al, cl
    jb 5f
4:
    // all the rows: and the end, 12 cycles?
    mov al, cl
    xor ah, ah
    push dx
    push ax
    mul di
    sub si, ax
    pop ax
    pop dx
    cmp si, 12
    mov si, 1                   // SI = 1: the whole routine
    jae 6f
    dec ax                      // (not its end: all the rows but the last)
    jz .Lrect_no
5:
    xor si, si
6:
    push di
    push ax                     // (the rows asked)
    push si
    mov ah, al                  // AH = the rows still to do
7:
    mov si, bx
    mov di, dx
    push ax
    mov al, ch
    xor ah, ah
    call copy_do                // (AX bytes from SI to DI; CF: not here, nothing copied)
    pop ax
    jc 8f
    add bx, 0x20
    add dx, 0x20
    dec cl
    dec ah
    jnz 7b
8:
    mov al, ah
    xor ah, ah                  // AX = the rows not done
    pop si
    pop di
    sub di, ax                  // DI = the rows done
    pop ax                      // (a row's cycles)
    jz .Lrect_no                // (none: the first row is not copy_do's)
    push dx
    mul di
    pop dx
    add ax, 22
    sub bp, 6                   // PUSH BC, PUSH HL, PUSH DE: as they are after these rows
    mov [bp - GB_OFS], dx
    mov [bp - GB_OFS + 2], bx
    mov [bp - GB_OFS + 4], cx
    test si, si
    jz 9f
    test cl, cl
    jnz 9f                      // (a row stopped them)
    // the whole routine: POP DE, POP HL, POP BC, RET
    add ax, 12
    call cyc_off
    add bp, 6
    mov si, [bp - GB_OFS]
    add bp, 2
    pop ax
    mov ax, 0x4000              // (A = C, 0; OR A: Z)
    add sp, 2
    jmp 10f
9:
    call cyc_off
    pop ax
    mov al, cl                  // (LD A, C / OR A: not zero)
    xor ah, ah
    pop si
    mov si, cs:[si - 2]         // on at "row"
10:
    mov byte ptr [drc_n], 0
    mov di, [gbf_cyc]
    jmp s_exit_dyn
.Lrect_no:
    pop ax
    ret

// (patch 598) A wait that steps a seed while it goes round - Shantae's
// for the vertical blank, at 0855h: CALL rnd / LDH A, (n) / OR A / JR NZ
// back to the CALL, where rnd is "seed = 17 * seed + c" on 16 bits of the
// work RAM with HL and DE pushed and popped around it, 75 cycles a turn in
// all (gb_drc.c, lcg_wait, has the bytes). Half of every frame of the game
// went round there: 240 turns, 233 of the console's cycles each.
// At the block's start, as s_delay_bc: the whole turns there is time for
// before the next event are done at once - the seed stepped that many
// times, their time taken off, and what a turn leaves behind: A the byte
// waited on (not 0, or the loop would have ended), Z, N, H and C clear
// (OR A), and under the stack the CALL's return address, HL and DE. The
// turn the event falls in is the block's own code's, so an interrupt is
// taken where it was before. Nothing is done when the byte is 0 already
// (the loop is ending) or the stack is not in the work RAM or the high RAM.
// After the call, a word each: the seed's place in the internal RAM, the
// byte's, c, the CALL's return address.
s_wait_lcg:
    pop si
    add si, 8
    push si
    mov di, cs:[si - 6]
    cmp byte ptr [di], 0
    je 9f
    cmp bp, 0xC006
    jb 9f
    cmp bp, [gbc_wtop]
    jbe 1f
    cmp bp, 0xFF86
    jb 9f
1:
    mov di, [gbf_cyc]
    dec di                      // (never as far as the event itself)
    jle 9f
    cmp byte ptr [gb_dbl], 0
    je 2f
#ifdef WAIT_LCG_AS_BLOCKS
    // (a test: at double speed a turn's four blocks take 39 of the
    // count's units as they are translated - 3, 24, 8 and 4: a block
    // drops its odd half, and the second cycle of a CB instruction and
    // of a taken JR are whole units there - where 75 cycles are 37 and
    // a half. Built so, a run is the build before's to the byte in
    // every frame: gbrun.py, GBRUN_FHASH)
    cmp di, 39
    jb 9f
    push dx
    push ax
    mov ax, di
    xor dx, dx
    mov di, 39
    div di
    push cx
    push bx
    mov cx, ax
    mov bx, ax
    shl ax, 2
    add ax, bx
    shl ax, 3
    sub ax, bx                  // 39 a turn
    sub [gbf_cyc], ax
    mov ax, bx
    xor bx, bx                  // (no more to take off below)
    push bx
    jmp 4f
#else
    shl di, 1
#endif
2:
    cmp di, 75
    jb 9f
    push dx
    push ax
    mov ax, di
    xor dx, dx
    mov di, 75
    div di                      // AX = the turns there is time for
    push cx
    push bx
    mov cx, ax
    push ax
4:
    // (patch 600) seed = 17 * seed + c, CX times: not a turn at a time
    // (11 cycles each, up to 436 of them) but by the turns' bits - the
    // step x -> M x + B done when the bit is set, then made its own
    // double, M M x + (M B + B): some 30 cycles a bit, nine bits at most
    mov di, cs:[si - 8]
    push si
    push bp
    mov bp, cs:[si - 4]         // B = c
    mov si, 17                  // M
    mov bx, [di]                // x
3:
    shr cx, 1
    jnc 5f
    mov ax, bx
    mul si
    add ax, bp
    mov bx, ax
5:
    jcxz 6f
    mov ax, si
    mul bp
    add ax, bp
    mov bp, ax
    mov ax, si
    mul si
    mov si, ax
    jmp 3b
6:
    mov [di], bx
    pop bp
    pop si
    pop ax
    mov bx, ax
    shl ax, 2
    add ax, bx
    mov bx, ax
    shl ax, 4
    sub ax, bx                  // 75 cycles a turn
    call cyc_off
    pop bx
    pop cx
    pop ax
    pop dx
    mov ax, cs:[si - 2]
    mov [bp - GB_OFS - 2], ax
    mov [bp - GB_OFS - 4], bx
    mov [bp - GB_OFS - 6], dx
    mov di, cs:[si - 6]
    mov al, [di]
    xor ah, ah
    mov byte ptr [drc_n], 0
9:
    ret

    AT_EVEN                     // (the routines' bytes are an even number: the blocks start after them, at even addresses - Makefile.ggswan checks it)
    .global drc_stubs_end
drc_stubs_end:

    .section .farrodata.gbdrc, "a"
    .global drc_stubs_size
drc_stubs_size:
    .word drc_stubs_end - drc_stubs
// where each routine is in the copy, in the table's order: the translator
// calls them there (through the table's jump each call was 4 cycles more)
// (patch 543: where, in the copy, the words are that say which part of
// the two small tables s_lookup uses - the last word of the instruction
// before each mark; bit 15: the mask, else a table's address)
    .global drc_rc_sites
drc_rc_sites:
    .word .Lrc_m0 - drc_stubs - 2 + 0x8000
    .word .Lrc_m1 - drc_stubs - 2 + 0x8000
    .word .Lrc_m2 - drc_stubs - 2 + 0x8000
    .word .Lrc_m3 - drc_stubs - 2 + 0x8000
    .word .Lrc_d0 - drc_stubs - 2
    .word .Lrc_d1 - drc_stubs - 2
    .word .Lrc_d2 - drc_stubs - 2
    .word .Lrc_d3 - drc_stubs - 2
    .word .Lrc_d4 - drc_stubs - 2
    .word .Lrc_d5 - drc_stubs - 2
    .word .Lrc_d6 - drc_stubs - 2
    .word .Lrc_d7 - drc_stubs - 2
    .global drc_stub_offs
drc_stub_offs:
    .word s_exit - drc_stubs
    .word s_exit_dyn - drc_stubs
    .word s_rd - drc_stubs
    .word s_rdt - drc_stubs
    .word s_wrt - drc_stubs
    .word s_push - drc_stubs
    .word s_pop - drc_stubs
    .word s_push_af - drc_stubs
    .word s_pop_af - drc_stubs
    .word s_inc_hl - drc_stubs
    .word s_dec_hl - drc_stubs
    .word s_skip_line - drc_stubs
    .word s_skip_mode - drc_stubs
    .word s_p1 - drc_stubs
    .word s_daa - drc_stubs
    .word s_stat_e - drc_stubs
    .word s_ly_e - drc_stubs
    .word s_wait_stat - drc_stubs
    .word s_delay_bc - drc_stubs
    .word s_exit_dyn_f - drc_stubs
    .word s_copy0 - drc_stubs
    .word s_copy1 - drc_stubs
    .word s_copy2 - drc_stubs
    .word s_copy3 - drc_stubs
    .word s_copy4 - drc_stubs
    .word s_fill0 - drc_stubs
    .word s_skip_hl - drc_stubs
    .word s_vreg - drc_stubs
    .word s_bankx - drc_stubs
    .word s_bank0 - drc_stubs
    .word s_wrv - drc_stubs
    .word s_far - drc_stubs
    .word s_fill1 - drc_stubs
    .word s_exit_time - drc_stubs
    .word s_lookup - drc_stubs
    .word s_dyn_first - drc_stubs
    .word s_dyn_first_l - drc_stubs
    .word s_dyn_first_c - drc_stubs
    .word s_wait_stat2 - drc_stubs
    .word s_fill2 - drc_stubs
    .word s_copy5 - drc_stubs
    .word s_cpd - drc_stubs
    .word s_unr_de - drc_stubs
    .word s_unr_bc - drc_stubs
    .word s_delay_bc8 - drc_stubs
    .word s_copy6 - drc_stubs
    .word s_copye - drc_stubs
    .word s_skip_ly - drc_stubs
    .word s_fill4 - drc_stubs
    .word s_fill4s - drc_stubs
    .word s_wait_lcg - drc_stubs
    .word s_fill4c - drc_stubs
    .word s_map_row - drc_stubs
    .word s_map_col - drc_stubs
    .word s_rect - drc_stubs
