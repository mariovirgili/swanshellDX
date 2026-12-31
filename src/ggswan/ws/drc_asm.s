/**
 * ggswan - recompiler runtime: entering translated code.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <wonderful.h>
#include <ws.h>

    .arch   i186
    .code16
    .intel_syntax noprefix
// AT_EVEN: what follows starts at an even address, by a byte before it when
// one is needed - a jump, a call or a return to an odd address takes the
// console a cycle more. Where nothing falls into what follows (after a
// jmp, a ret) the byte is never run; before a loop it runs once and each
// turn of the loop lands on an even address. host/gbpar.py says, from the
// landings of the simulator's runs (wsrun.py, WSRUN_LAND), which places
// are landed on at odd addresses (patch 519).
// This file's code comes right after the start-up code (crt0's .start, 87h
// bytes from an even address) and nothing aligns it: an even offset here
// is an odd address, and the macro is written for that. Makefile.ggswan
// checks that psg_run, AT_EVEN below, is at an even address.
.macro AT_EVEN
    .balign 2, 0x90
    nop
.endm

    .section .text, "ax"

    // void drc_enter(uint16_t offset);
    //
    // Loads the Z80 registers from z80 (AL = A, AH = F, CX = BC, DX = DE,
    // BX = HL, BP = SP) and far-calls DRC_CODE_SEG:offset. The block ends
    // in the EXIT or HELPER stub, which store the registers back and RETF.
    // z80_t: a f c b e d l h (0-7) ... sp at offset 20.
    .global drc_enter
drc_enter:
    push si
    push di
    push bp
    push es
    push bx
    push cx
    push dx

    mov [drc_entry], ax
    // far address of drc_helper_tramp, for the helper stub
    mov word ptr [drc_tramp], offset drc_helper_tramp
    mov word ptr [drc_tramp + 2], cs
.Ldrc_again:
    mov ax, [z80]
    mov cx, [z80 + 2]
    mov dx, [z80 + 4]
    mov bx, [z80 + 6]
    mov bp, [z80 + 20]
#ifdef GGSWAN_SF7000
    // sfswan: ES is the Z80's memory in translated code (drc.c: FLAT);
    // drc_st starts with the segment table, all of it that segment
    mov es, [drc_st]
#endif
    .byte 0xFF, 0x1E        // call far [drc_entry]
    .word drc_entry

    // a line event with an interrupt taken at once: on with the block at
    // 0038h (drc_fast_reentry sets drc_entry), else back to the dispatcher
    push ds
    pop es
    IA16_CALL drc_fast_reentry
    test al, al
    jnz .Ldrc_again

    pop dx
    pop cx
    pop bx
    pop es
    pop bp
    pop di
    pop si
    IA16_RET

    // Far-called by the helper stub of a code bank (registers already
    // stored in z80): runs the helper in C and returns to the stub.
    // ES is whatever the translated code had: C may expect it equal to DS.
drc_helper_tramp:
    push es
    push ds
    pop es
    IA16_CALL drc_helper_direct
    pop es
    retf

    // Interrupt entries (main.c's handlers are ordinary C functions).
    //
    // A WS interrupt can come while translated code runs with DS (and ES)
    // elsewhere: the OUTI and LDI routines copy with DS = the Z80 source
    // (a ROM bank, the work RAM). gcc-ia16's interrupt attribute saves the
    // registers but does not load DS, so the handlers' variables (act_i,
    // the scroll values, the frame counters) were read from and written to
    // that segment: wrong scroll values now and then (Super Monaco GP's
    // status bar), bytes of the ROM copy overwritten (Aladdin's sprites).
    // Here: every register saved, DS = ES = SS (the data segment), DF
    // clear, then the C handler, then IRET.
    .macro IRQ_ENTRY name, handler
    .global \name
\name:
    push ax
    push bx
    push cx
    push dx
    push si
    push di
    push bp
    push ds
    push es
    push ss
    pop ds
    push ss
    pop es
    cld
    IA16_CALL \handler
    pop es
    pop ds
    pop bp
    pop di
    pop si
    pop dx
    pop cx
    pop bx
    pop ax
    iret
    .endm

    IRQ_ENTRY line_irq_slow, line_irq

#ifdef GGSWAN_SG1000
    // sgswan, sfswan: the line interrupt. With the whole picture on the
    // screen (sg_sq_act, sg_video.inc) a step of the Y scroll inside the
    // picture is served here. A row of characters is 6 lines of the WS
    // screen, its tiles made with the six lines shown as their first rows
    // (patch 513): at line l (the match was set on it), r = (l + 1) / 6
    // is the row from line l + 1 on and 2 r its scroll, and the next
    // match is line 6 r + 5, or the end of the screen (144) from line
    // 143. That line there already (this was served late): again.
    // Anything else (no whole picture, the end of the screen): C,
    // line_irq. zxswan's too, since patch 514.
    .global sg_line_entry
sg_line_entry:
    cmp byte ptr ss:[sg_sq_act], 0
    je line_irq_slow
    push ax
    push cx
1:
    in al, 0x02                         // (the line being drawn)
    cmp al, 143
    jae 9f
    // r = (l + 1) / 6 == ((l + 1) * 171) >> 10, exact for l in 0..142
    inc al
    mov cl, 171
    mul cl
    mov al, ah
    shr al, 2                           // al = r
    add al, al
    out 0x11, al                        // 2 r
    mov ah, al
    add al, al
    add al, ah
    add al, 5                           // 6 r + 5
    cmp al, 143
    jb 2f
    mov al, 144
2:
    out 0x03, al
    mov ah, al
    mov al, 0x10                        // WS_INT_ACK_LINE_MATCH
    out 0xB6, al
    cmp ah, 144
    je 3f
    in al, 0x02
    cmp al, ah
    jae 1b
3:
    pop cx
    pop ax
    iret
9:
    pop cx
    pop ax
    jmp line_irq_slow

#ifndef GGSWAN_ZX   // (zxswan: zx_video.inc, no tables to convert)
// (sg_video.inc: SG_BG_HIGH and SG_BG_END, the background's second run of
// tiles, and SG_NSLOT, its slots in all - 352 in the first run)
#ifdef GGSWAN_COLECO
#define SG_A_BG_HIGH 580
#define SG_A_BG_END 974
#else
#define SG_A_BG_HIGH 816
#define SG_A_BG_END 1022
#endif
#define SG_A_NSLOT (352 + SG_A_BG_END - SG_A_BG_HIGH)
#define SG_A_HIGH_ENTRY (0x2000 + SG_A_BG_HIGH - 352 - 512)
    // uint8_t sg_nt_span_asm(uint16_t *map_ptr, const uint8_t *names)
    // Fast path for sg_cell() over a horizontal span while SG_TABLE_BANK is
    // mapped at 0x1000. sg_nt_par[0] = (row_or_hi << 8) | len, [1] = mask.
    // Returns 0 when all cells hit in sg_slot_of, else the remaining count
    // starting at the first unallocated key (handled by C sg_cell).
    .global sg_nt_span_asm
sg_nt_span_asm:
    push bx
    push cx
    push si
    push di
    push bp
    push es
    mov di, ax
    mov si, dx
    mov ax, 0x1000
    mov es, ax
    mov dx, word ptr [sg_nt_par]            // DL = len, DH = row_or_hi
    mov cx, word ptr [sg_nt_par + 2]        // CX = row_mask
    test dl, dl
    jnz .Lsnt_loop
    // (patch 519) .Lsnt_done and the end of a cell that needs nothing are
    // too far below for a short jump, and the assembler makes of a
    // conditional jump that does not reach a jump over a long one - taken,
    // 4 cycles, by every cell that goes on. So the cell's end is here,
    // above the loop, and runs into it; and the way out is a jump nearby.
.Lsnt_done_j:
    jmp .Lsnt_done
.Lsnt_next:
    add di, 2
    inc si
    dec dl
    jz .Lsnt_done_j
.Lsnt_loop:
    mov al, byte ptr [si]
    mov ah, dh
    and ax, cx                              // AX = key (0..1023)
    mov bx, ax
    shl bx, 1
    mov bx, word ptr es:[bx]                // BX = s = sg_slot_of[key]
    cmp bx, 0xFFFF                          // SG_NONE?
    je .Lsnt_done_j
    mov ax, bx
    cmp ax, 352                             // SG_NSLOT_LO
    jb 1f
    add ax, SG_A_HIGH_ENTRY                 // 0x2000 + SG_BG_HIGH - SG_NSLOT_LO - 512
    jmp 2f
1:
    add ax, 160                             // SG_BG_FIRST
2:
    mov bp, word ptr [di]                   // BP = old map1 entry
    cmp ax, bp
    je .Lsnt_next
    // (patch 504) a run: the cells after this one with the same name that
    // showed the same entry get the new one as well, and the two slots'
    // counts are changed once for all of them. A picture has rows of the
    // same character - a sky, a ground - and when every cell changes (a
    // table moved, the view moved) each paid the two counts and the ring.
    push cx
    push dx
    mov cl, byte ptr [si]                   // CL = the name
    mov ch, 1                               // CH = the run's cells
    mov word ptr [di], ax
.Lsnt_run:
    dec dl
    jz .Lsnt_run_end
    inc si
    add di, 2
    cmp byte ptr [si], cl
    jne .Lsnt_run_end
    cmp word ptr [di], bp
    jne .Lsnt_run_end
    mov word ptr [di], ax
    inc ch
    jmp .Lsnt_run
.Lsnt_run_end:
    // (DL: the cells left, SI and DI at the first of them; 0: none left)
    mov al, ch
    xor ah, ah                              // AX = the run's cells
    shl bx, 1
    add word ptr es:[bx + 0x1000], ax       // sg_slot_ref[s] += n
    cmp bp, 0x21FF                          // SG_BLANK?
    je 6f
    test bp, 0x2000
    jz 3f
    sub bp, SG_A_HIGH_ENTRY
    jmp 4f
3:
    sub bp, 160
4:
    mov bx, bp                              // BX = old_s
    shl bx, 1
    sub word ptr es:[bx + 0x1000], ax       // sg_slot_ref[old_s] -= n
    jnz 6f
    test byte ptr es:[bp + 0x2000], 1       // sg_slot_fl[old_s] & 1
    jnz 6f
    or byte ptr es:[bp + 0x2000], 1
    mov ax, word ptr [sg_ring_head]
    add ax, word ptr [sg_ring_n]
    cmp ax, SG_A_NSLOT                      // SG_NSLOT
    jb 5f
    sub ax, SG_A_NSLOT
5:
    mov bx, ax
    shl bx, 1
    mov word ptr es:[bx + 0x1800], bp       // sg_ring[at] = old_s
    inc word ptr [sg_ring_n]
6:
    mov al, dl
    pop dx
    mov dl, al
    pop cx
    test dl, dl
    jz .Lsnt_done
    jmp .Lsnt_loop
.Lsnt_done:
    xor ah, ah
    mov al, dl
    pop es
    pop bp
    pop di
    pop si
    pop cx
    pop bx
    IA16_RET

    // void sg_conv_g2_asm(uint16_t dst, uint16_t pg_off)
    // Converts an 8x8 Graphics II tile directly from sg_vr (0x2000:pg_off
    // and 0x2000:[sg_conv_ct]) into WS 4bpp tile IRAM at DS:dst. Caches the
    // last color byte across consecutive rows.
    .global sg_conv_g2_asm
sg_conv_g2_asm:
    push bx
    push cx
    push si
    push di
    push bp
    push es
    mov di, ax
    mov si, dx
    mov bx, word ptr [sg_conv_ct]
    mov ax, 0x2000
    mov es, ax
    mov byte ptr [sg_conv_cnt], 8
    mov al, byte ptr es:[bx]
    jmp .Lg2_newcol
.Lg2_loop:
    mov al, byte ptr es:[bx]
    cmp al, byte ptr [sg_conv_lk]
    je .Lg2_samecol
.Lg2_newcol:
    mov byte ptr [sg_conv_lk], al
    push bx
    xor ah, ah
    mov bx, ax
    and bx, 0x000F
    shl bx, 2
    mov dx, word ptr [sg_plane4 + bx]       // DX = bl
    mov bp, word ptr [sg_plane4 + bx + 2]   // BP = bh
    mov bx, ax
    and bx, 0x00F0
    shr bx, 2
    mov cx, word ptr [sg_plane4 + bx]       // CX = fl
    xor cx, dx                              // CX = fl ^ bl
    mov ax, word ptr [sg_plane4 + bx + 2]   // AX = fh
    xor ax, bp                              // AX = fh ^ bh
    mov word ptr [sg_conv_xhi], ax
    pop bx
.Lg2_samecol:
    inc bx
    mov al, byte ptr es:[si]
    inc si
    mov ah, al
    push ax
    and ax, cx
    xor ax, dx
    mov word ptr [di], ax
    pop ax
    and ax, word ptr [sg_conv_xhi]
    xor ax, bp
    mov word ptr [di + 2], ax
    add di, 4
    dec byte ptr [sg_conv_cnt]
    jnz .Lg2_loop
    pop es
    pop bp
    pop di
    pop si
    pop cx
    pop bx
    IA16_RET

    // void sg_conv_g1_asm(uint16_t dst, uint16_t pg_off)
    // Graphics I tile: single color byte in [sg_conv_lk] for all 8 rows.
    .global sg_conv_g1_asm
sg_conv_g1_asm:
    push bx
    push cx
    push si
    push di
    push bp
    push es
    mov di, ax
    mov si, dx
    xor ax, ax
    mov al, byte ptr [sg_conv_lk]
    mov bx, ax
    and bx, 0x000F
    shl bx, 2
    mov dx, word ptr [sg_plane4 + bx]       // DX = bl
    mov bp, word ptr [sg_plane4 + bx + 2]   // BP = bh
    mov bx, ax
    and bx, 0x00F0
    shr bx, 2
    mov cx, word ptr [sg_plane4 + bx]       // CX = fl
    xor cx, dx                              // CX = fl ^ bl
    mov ax, word ptr [sg_plane4 + bx + 2]   // AX = fh
    xor ax, bp                              // AX = fh ^ bh
    mov word ptr [sg_conv_xhi], ax
    mov ax, 0x2000
    mov es, ax
    mov bl, 8
.Lg1_loop:
    mov al, byte ptr es:[si]
    inc si
    mov ah, al
    push ax
    and ax, cx
    xor ax, dx
    mov word ptr [di], ax
    pop ax
    and ax, word ptr [sg_conv_xhi]
    xor ax, bp
    mov word ptr [di + 2], ax
    add di, 4
    dec bl
    jnz .Lg1_loop
    pop es
    pop bp
    pop di
    pop si
    pop cx
    pop bx
    IA16_RET

    // uint16_t sg_kind_conv_asm(uint16_t dst, uint16_t src_off)
    // Converts 1 (8x8) or 4 (16x16) unmagnified sprite pieces directly from
    // 0x2000:src_off into WS tile IRAM, returning the empty-tile bitmask.
    .global sg_kind_conv_asm
sg_kind_conv_asm:
    push bx
    push cx
    push si
    push di
    push bp
    push es
    mov di, ax
    mov si, dx
    xor bx, bx
    mov bl, byte ptr [sg_conv_lk]
    shl bx, 2
    mov cx, word ptr [sg_plane4 + bx]       // CX = lo
    mov dx, word ptr [sg_plane4 + bx + 2]   // DX = hi
    mov ax, 0x2000
    mov es, ax
    xor bx, bx                              // BL = empty mask, BH = piece bit
    mov bh, 1
.Lsk_piece:
    push bx
    xor bl, bl                              // BL = OR of the 8 pattern bytes
    mov bh, 8
.Lsk_row:
    mov al, byte ptr es:[si]
    inc si
    or bl, al
    mov ah, al
    mov bp, ax
    and ax, cx
    mov word ptr [di], ax
    and bp, dx
    mov word ptr [di + 2], bp
    add di, 4
    dec bh
    jnz .Lsk_row
    test bl, bl
    pop bx
    jnz .Lsk_notempty
    or bl, bh
.Lsk_notempty:
    shl bh, 1
    dec byte ptr [sg_conv_cnt]
    jnz .Lsk_piece
    xor ah, ah
    mov al, bl
    pop es
    pop bp
    pop di
    pop si
    pop cx
    pop bx
    IA16_RET

    // void sg_spr_pass1_asm(sg_spr_ctx_t *ctx)
    // Clears sg_kind_live[], scans up to 32 SAT entries, clips and stores
    // (x, y) into vis_xy[], looks up each key in sg_kind_key[] via
    // REPNE SCASW (checking sg_kind_mask[] if lim != 0), marks sg_kind_live[],
    // and fills vis_k[] and ctx->n_sat.
    // (patch 519: the loop's way out, for the short jump of every sprite that
    // goes on - .Lp1_done is too far below for one. As sg_nt_span_asm's)
.Lp1_done_j:
    jmp .Lp1_done
    .global sg_spr_pass1_asm
sg_spr_pass1_asm:
    push bx
    push cx
    push si
    push di
    push bp
    push es
    cld
    mov bp, ax                              // BP = ctx (SS = DS = 0)
    xor ax, ax
    mov es, ax                              // ES = 0 (IRAM)
    // memset(sg_kind_live, 0, ctx->kind_max)
    mov di, offset sg_kind_live
    mov cl, byte ptr [bp + 25]              // kind_max
    xor ch, ch
    shr cx, 1
    rep stosw
    jnc .Lp1_live_even
    stosb
.Lp1_live_even:
    mov byte ptr [bp + 23], 0               // n_sat = 0
    mov word ptr [bp + 26], 0xFFFF          // last_key = impossible sentinel
    mov si, word ptr [bp + 0]               // SI = sat
    mov bx, word ptr [bp + 4]               // BX = vis_xy
    AT_EVEN
.Lp1_loop:
    mov al, byte ptr [si]                   // e[0] (Y)
    cmp al, 0xD0
    je .Lp1_done_j
    test byte ptr [si + 3], 0x0F            // color == 0?
    jz .Lp1_skip
    cmp al, 0xE0
    jbe .Lp1_ypos
    cbw                                     // 0xE1..0xFF -> -31..-1
    jmp .Lp1_ygot
.Lp1_ypos:
    xor ah, ah                              // 0x00..0xE0 -> 0..224
.Lp1_ygot:
    xor dx, dx
    mov dl, byte ptr [bp + 19]              // sg_vy
    inc ax
    sub ax, dx                              // AX = y = py + 1 - sg_vy
    // Clip y: skip if y <= -side || y >= max_y
    mov dx, word ptr [bp + 14]              // side
    dec dx                                  // side - 1
    mov cx, ax
    add cx, dx                              // y + side - 1
    add dx, word ptr [bp + 16]              // max_y + side - 1
    cmp cx, dx
    jae .Lp1_skip
    mov word ptr [bx + 2], ax               // vis_xy[n_sat].y
    mov al, byte ptr [si + 1]               // e[1] (X)
    xor ah, ah
    test byte ptr [si + 3], 0x80            // early clock (-32)?
    jz .Lp1_noec
    sub ax, 32
.Lp1_noec:
    xor dx, dx
    mov dl, byte ptr [bp + 18]              // sg_vx
    sub ax, dx                              // AX = x
    // Clip x: skip if x <= -side || x >= GG_VIEW_W (224)
    mov dx, word ptr [bp + 14]              // side
    dec dx                                  // side - 1
    mov cx, ax
    add cx, dx                              // x + side - 1
    add dx, 224                             // GG_VIEW_W + side - 1
    cmp cx, dx
    jae .Lp1_skip
    mov word ptr [bx], ax                   // vis_xy[n_sat].x
    // key = ((sg_spg >> 3) + (e[2] & pat_mask)) | ((uint16_t) color << 12)
    mov al, byte ptr [si + 2]
    and al, byte ptr [bp + 20]              // pat_mask (0xFC or 0xFF)
    xor ah, ah
    add ax, word ptr [bp + 12]              // spg_base
    mov dl, byte ptr [si + 3]
    shl dl, 4                               // color << 4 into high nibble of AH
    or ah, dl                               // AX = key
    cmp byte ptr [bp + 21], 0               // lim?
    jnz .Lp1_scan_lim
    cmp ax, word ptr [bp + 26]              // same key as previous sprite?
    je .Lp1_cached
    mov word ptr [bp + 26], ax
    // (patch 592) where this key's kind was the last time it was looked
    // for: sg_kind_hint[h], h six bits of the key - the pattern's number
    // with itself two bits down (the 16x16 ones go by fours) and the
    // color two bits up. It is only asked: a kind under kind_max whose
    // key is this one is the kind, whatever put the number there (the
    // keys are all different without the limit). A sprite whose kind is
    // there, most of them from a frame to the next, no longer looks
    // through the forty keys
    mov dl, al
    shr dl, 2
    xor dl, al
    mov dh, ah
    shr dh, 2
    xor dl, dh
    and dx, 0x003F
    mov di, dx                              // DI = the key's place in the table
    mov dl, byte ptr [sg_kind_hint + di]
    cmp dl, byte ptr [bp + 25]              // kind_max
    jae .Lp1_look
    push di
    mov di, dx
    shl di, 1
    cmp word ptr [sg_kind_key + di], ax
    pop di
    je .Lp1_hit                             // (DX = the kind)
.Lp1_look:
    push di
    mov di, offset sg_kind_key
    mov cl, byte ptr [bp + 25]              // kind_max
    xor ch, ch
    repne scasw
    pop dx                                  // (the key's place; the flags are SCASW's)
    jne .Lp1_miss_cache
    sub di, offset sg_kind_key
    shr di, 1
    dec di                                  // DI = hit index
    xchg di, dx
    mov byte ptr [sg_kind_hint + di], dl    // for the next time
.Lp1_hit:
    mov di, dx
    mov byte ptr [sg_kind_live + di], 1
    mov ax, di
    mov byte ptr [bp + 28], al              // last_k = hit
    jmp .Lp1_store_k
.Lp1_cached:
    mov al, byte ptr [bp + 28]
    jmp .Lp1_store_k
.Lp1_miss_cache:
    mov al, 0xFF
    mov byte ptr [bp + 28], al
    jmp .Lp1_store_k
.Lp1_scan_lim:
    mov di, offset sg_kind_key
    mov cl, byte ptr [bp + 25]              // kind_max
    xor ch, ch
    push si
    sub si, word ptr [bp + 0]               // n_sat * 4
    add si, word ptr [bp + 6]               // &hid[n_sat]
    mov dx, word ptr [si]                   // mask low word
    mov si, word ptr [si + 2]               // mask high word
.Lp1_lim_loop:
    repne scasw
    jne .Lp1_lim_miss
    push bx
    mov bx, di
    sub bx, offset sg_kind_key
    sub bx, 2                               // BX = 2 * k
    shl bx, 1                               // BX = 4 * k
    cmp word ptr [sg_kind_mask + bx], dx
    jne .Lp1_lim_next
    cmp word ptr [sg_kind_mask + bx + 2], si
    je .Lp1_lim_hit
.Lp1_lim_next:
    pop bx
    jcxz .Lp1_lim_miss
    jmp .Lp1_lim_loop
.Lp1_lim_hit:
    shr bx, 2                               // BX = k
    mov byte ptr [sg_kind_live + bx], 1
    mov al, bl
    pop bx
    pop si
    jmp .Lp1_store_k
.Lp1_lim_miss:
    pop si
    mov al, 0xFF
    jmp .Lp1_store_k
    AT_EVEN                                 // (the sprites that are not shown jump here)
.Lp1_skip:
    mov al, 0xFE
.Lp1_store_k:
    mov dl, byte ptr [bp + 23]              // n_sat
    xor dh, dh
    mov di, word ptr [bp + 2]               // vis_k
    add di, dx
    mov byte ptr [di], al
    add si, 4
    add bx, 4
    inc dl
    mov byte ptr [bp + 23], dl
    cmp dl, 32
    jb .Lp1_loop
.Lp1_done:
    pop es
    pop bp
    pop di
    pop si
    pop cx
    pop bx
    IA16_RET

    // Tile (dx, dy) offsets in CS for general pass 2 emission
.Lspr_off_16:
    .byte  0,  0,   0,  8,   8,  0,   8,  8
.Lspr_off_mag:
    .byte  0,  0,   8,  0,   0,  8,   8,  8
    .byte  0, 16,   8, 16,   0, 24,   8, 24
    .byte 16,  0,  24,  0,  16,  8,  24,  8
    .byte 16, 16,  24, 16,  16, 24,  24, 24

    // void sg_spr_pass2_asm(sg_spr_ctx_t *ctx)
    // Emits WS sprite table entries from ctx->idx while cache-hit sprites
    // continue; stops and writes back ctx->idx and ctx->s at n_sat, end,
    // a cache miss (0xFF), or a nonzero hidden-line mask (lim && hid[i]).
    // (patch 519: the loop's way out, and the next sprite above the loop,
    // which it runs into - a sprite that is not on the picture, most of
    // them, took a jump over a long jump and then the jump back up. As
    // sg_nt_span_asm's)
.Lp2_done_j:
    jmp .Lp2_done
    .global sg_spr_pass2_asm
sg_spr_pass2_asm:
    push bx
    push cx
    push si
    push di
    push bp
    push es
    cld
    mov bp, ax                              // BP = ctx
    xor ax, ax
    mov es, ax                              // ES = 0 (IRAM)
    mov di, word ptr [bp + 8]               // DI = s
    mov bl, byte ptr [bp + 24]              // BL = idx
    jmp .Lp2_loop
    AT_EVEN
.Lp2_next:
    inc bl
.Lp2_loop:
    cmp bl, byte ptr [bp + 23]              // idx >= n_sat?
    jae .Lp2_done_j
    cmp di, word ptr [bp + 10]              // s >= end?
    jae .Lp2_done_j
    xor bh, bh
    mov si, word ptr [bp + 2]               // vis_k
    mov al, byte ptr [si + bx]              // AL = vis_k[idx]
    cmp al, 0xFE
    je .Lp2_next
    cmp byte ptr [bp + 21], 0               // lim?
    jz .Lp2_no_lim
    mov si, bx
    shl si, 2
    add si, word ptr [bp + 6]               // &hid[idx]
    mov cx, word ptr [si]
    or cx, word ptr [si + 2]
    jnz .Lp2_done_j                         // let C handle hidden mask
.Lp2_no_lim:
    cmp al, 0xFF
    je .Lp2_done_j                          // let C handle cache miss
    push bx                                 // save idx
    mov si, bx
    shl si, 2
    add si, word ptr [bp + 4]               // &vis_xy[idx]
    mov bx, word ptr [si]                   // BX = x
    mov dx, word ptr [si + 2]               // DX = y
    xor ah, ah                              // AX = k
    mov si, ax
    shl si, 1
    mov cx, word ptr [sg_kind_empty + si]   // CX = empty bitmask
    // (the jumps of a sprite that goes the short way are short ones not
    // taken: .Lp2_general is too far for one, and the assembler makes of
    // a conditional jump that does not reach a jump over a long one -
    // taken, 4 cycles, by every sprite that goes on. .Lp2_general_j)
    test byte ptr [bp + 22], 2              // mag?
    jnz .Lp2_general_j
    test byte ptr [bp + 22], 1              // big?
    jz .Lp2_not_fast16
    cmp bx, 215                             // (uint16_t)x <= 215?
    ja .Lp2_general_j
    mov si, word ptr [bp + 10]              // end
    sub si, 16
    cmp di, si                              // di <= end - 16?
    ja .Lp2_general_j
    mov si, 8                               // SI = the lower tiles: lines down
    test byte ptr [bp + 22], 4              // sq?
    jnz .Lp2_fast16_sq
    cmp dx, 135                             // (uint16_t)y <= 135?
    ja .Lp2_general_j
.Lp2_fast16:
    // Interior 16x16 fast path: all 4 tiles inside screen and table
    shl ax, 2                               // AX = tile = k * 4
    mov dh, bl                              // DL = y, DH = x
    mov bx, si                              // BL = the lower tiles: lines down
    shr cx, 1
    jc .Lp2_f0
    stosw
    xchg ax, dx
    stosw
    xchg ax, dx
.Lp2_f0:
    inc ax
    add dl, bl
    shr cx, 1
    jc .Lp2_f1
    stosw
    xchg ax, dx
    stosw
    xchg ax, dx
.Lp2_f1:
    inc ax
    sub dl, bl
    add dh, 8
    shr cx, 1
    jc .Lp2_f2
    stosw
    xchg ax, dx
    stosw
    xchg ax, dx
.Lp2_f2:
    inc ax
    add dl, bl
    shr cx, 1
    jc .Lp2_f3
    stosw
    xchg ax, dx
    stosw
.Lp2_f3:
    pop bx
    jmp .Lp2_next
.Lp2_general_j:
    jmp .Lp2_general
.Lp2_fast16_sq:
    // (patch 513) the whole picture: the sprite at the WS line of its
    // line y, y - ((y + 1) >> 2) (sg_sq_line), and its lower tiles 6
    // lines down - that of y + 8 is always 6 more. All four tiles on the
    // screen: 0 <= y, and y + 8 at line 137 or above (y <= 183). These
    // went through .Lp2_general, tile by tile (Donkey Kong: 1,500 cycles
    // a frame of the 9,000 the whole picture cost)
    cmp dx, 183
    ja .Lp2_general_j
    mov si, dx
    inc si
    shr si, 2
    sub dx, si
    mov si, 6
    jmp .Lp2_fast16
.Lp2_not_fast16:
    test cl, 1
    jnz .Lp2_f3
    test byte ptr [bp + 22], 4              // sq?
    jz .Lp2_fast8
    // (the whole picture: at the WS line of its line)
    mov si, dx
    inc si
    sar si, 2
    sub dx, si
.Lp2_fast8:
    mov si, dx
    add si, 7
    cmp si, 151                             // wy <= -8 || wy >= 144?
    jae .Lp2_f3
    mov si, bx
    add si, 7
    cmp si, 231                             // wx <= -8 || wx >= 224?
    jae .Lp2_f3
    stosw                                   // tile = k
    mov al, dl                              // (uint8_t)wy
    mov ah, bl                              // (uint8_t)wx
    stosw
    jmp .Lp2_f3
.Lp2_general:
    push bp                                 // [bp+12] = ctx
    push word ptr [bp + 10]                 // [bp+10] = end
    mov si, word ptr [bp + 22]              // low byte = flags
    push si                                 // [bp+8]  = flags
    push bx                                 // [bp+6]  = base_x
    push dx                                 // [bp+4]  = base_y
    mov bx, si                              // BL = flags
    mov si, offset .Lspr_off_16
    mov dx, 1                               // count = 1
    test bl, 2                              // sg_mag?
    jz .Lp2_gen_nomag
    mov si, offset .Lspr_off_mag
    test bl, 1                              // sg_big?
    jz .Lp2_gen_4
    shl ax, 4                               // big=1, mag=1: tile = k * 16
    mov dl, 16                              // count = 16
    jmp .Lp2_gen_push
.Lp2_gen_nomag:
    test bl, 1                              // sg_big?
    jz .Lp2_gen_push                        // big=0, mag=0: tile = k, count = 1
.Lp2_gen_4:
    shl ax, 2                               // tile = k * 4
    mov dl, 4                               // count = 4
.Lp2_gen_push:
    push ax                                 // [bp+2]  = tile
    push dx                                 // [bp+0]  = count
    mov bp, sp
.Lp2_gen_loop:
    shr cx, 1
    jc .Lp2_gen_skip
    cmp di, word ptr [bp + 10]              // s >= end?
    jae .Lp2_gen_skip
    mov al, byte ptr cs:[si]                // dx_off
    xor ah, ah
    add ax, word ptr [bp + 6]               // wx
    mov bx, ax
    add bx, 7
    cmp bx, 231                             // wx <= -8 || wx >= 224?
    jae .Lp2_gen_skip
    mov dl, byte ptr cs:[si + 1]            // dy_off
    xor dh, dh
    add dx, word ptr [bp + 4]               // wy
    test byte ptr [bp + 8], 4               // sg_sq?
    jz .Lp2_gen_nosq
    mov bx, dx
    inc bx
    sar bx, 2
    sub dx, bx                              // wy = wy - ((wy + 1) >> 2)
.Lp2_gen_nosq:
    mov bx, dx
    add bx, 7
    cmp bx, 151                             // wy <= -8 || wy >= 144?
    jae .Lp2_gen_skip
    mov bl, al                              // (uint8_t)wx
    mov ax, word ptr [bp + 2]               // tile
    stosw
    mov al, dl                              // (uint8_t)wy
    mov ah, bl                              // (uint8_t)wx
    stosw
.Lp2_gen_skip:
    add si, 2
    inc word ptr [bp + 2]                   // tile++
    dec word ptr [bp + 0]                   // count--
    jnz .Lp2_gen_loop
    add sp, 12
    pop bp                                  // restore ctx
    pop bx                                  // restore idx
    inc bl
    jmp .Lp2_loop
.Lp2_done:
    mov byte ptr [bp + 24], bl              // ctx->idx = idx
    mov word ptr [bp + 8], di               // ctx->s = s
    pop es
    pop bp
    pop di
    pop si
    pop cx
    pop bx
    IA16_RET
#endif   // (not GGSWAN_ZX)
#endif

#ifndef GGSWAN_SG1000   // (sgswan: sg_line_entry and line_irq_slow, sg_video.inc)
    // The line interrupt. A scroll split inside the picture is served here
    // (main.c line_irq does the same, and everything else: this is its
    // loop for i > 0, with the same order of port writes):
    //   the value of split act_i to the scroll register(s), act_i + 1;
    //   next = the line before the next split, or the end of the screen;
    //   below the picture already: the end of the screen now (C, told
    //   by act_i = 0);
    //   that line being drawn already: its value now, again;
    //   else the match on that line, the acknowledge, and the line read
    //   once more: there already (the match was missed): C serves it.
    // Variables through SS (the data segment): DS is whatever the
    // interrupted code had, a ROM bank in the OUTI and LDI routines.
    // (Patch 71 had a short path too, taken out because Super Monaco GP II
    // flickered with it: it came before the interrupts loaded DS at all,
    // and before the lost matches were found, patches 121-123.)
#define DRC_ST_PRIO_ON 506
#define LI_VIEW_H 144   // (GG_VIEW_H)
    .global line_irq_entry
line_irq_entry:
    push ax
    push bx
    in al, 0x03                         // (the line it was set for)
    cmp al, LI_VIEW_H
    jae .Lli_slow                       // the end of the screen
    xor bx, bx
    mov bl, ss:[act_i]
    test bl, bl
    jz .Lli_slow
    inc word ptr ss:[diag_calls]
.Lli_again:
    mov al, ss:[act_val + bx]
#ifdef GGSWAN_SMS
    cmp byte ptr ss:[act_sq], 0
    jz .Lli_x                           // not squeezed: X only
    // the picture squeezed: Y too (one test of the priority screen for
    // the two, patch 551; the port writes in the order they had)
    mov ah, ss:[act_y + bx]
    out 0x10, al                        // screen 1 X scroll
    cmp byte ptr ss:[drc_st + DRC_ST_PRIO_ON], 0
    jz .Lli_one
    out 0x12, al                        // screen 2 with it
    mov al, ah
    out 0x11, al
    out 0x13, al
.Lli_y:
#else
    out 0x10, al                        // screen 1 X scroll
    cmp byte ptr ss:[drc_st + DRC_ST_PRIO_ON], 0
    jz 1f
    out 0x12, al                        // screen 2 with it
1:
#endif
    inc bx
    // (the line before the next entry's, or the end of the screen: made
    // with the list, main.c act_next - eight instructions here before)
    mov ah, ss:[act_next + bx]
    in al, 0x02                         // the line being drawn
    cmp al, LI_VIEW_H
    jae .Lli_end
    cmp ah, al
    jbe .Lli_again                      // late: its value now
    mov ss:[act_i], bl
    mov al, ah
    out 0x03, al
    mov al, 0x10                        // WS_INT_ACK_LINE_MATCH
    out 0xB6, al
    in al, 0x02
    cmp al, ah
    jae .Lli_slow                       // there already
    pop bx
    pop ax
    iret
.Lli_end:
    mov byte ptr ss:[act_i], 0          // (C: the end of the screen)
.Lli_slow:
    pop bx
    pop ax
    jmp line_irq_slow
#ifdef GGSWAN_SMS
.Lli_x:
    out 0x10, al                        // screen 1 X scroll
    cmp byte ptr ss:[drc_st + DRC_ST_PRIO_ON], 0
    jz .Lli_y
    out 0x12, al                        // screen 2 with it
    jmp .Lli_y
.Lli_one:                               // (no priority screen: screen 1 only)
    mov al, ah
    out 0x11, al
    jmp .Lli_y
#endif
#endif
#ifdef GGSWAN_SMS
    // smsswan, the squeezed picture's Y steps by the HBlank timer (patch
    // 552; main.c sq_timer_frame sets it to every third line, the one
    // before each step's): the Y scroll of the line this is served on,
    // act_vy + (line + 1) / 3, to the scroll register(s). Nothing to set
    // for the next one and no match to lose: 5 port reads and writes,
    // where the line interrupt has 9. The line is read, not counted, so a
    // step served late (the end of the screen's VRAM writes with the
    // interrupts off) writes the value of where the screen is by then;
    // from line 142 on (the one of line 143, the vertical blank's)
    // nothing. The Y is written as far from the line's start as the line
    // interrupt writes the X (the acknowledge and the count first): not
    // in the screen's fetch of the next line's cells.
    .global hbl_irq_entry
hbl_irq_entry:
    push ax
    push bx
    mov al, 0x80                        // WS_INT_ACK_HBL_TIMER
    out 0xB6, al
    inc word ptr ss:[diag_calls]
    in al, 0x02                         // the line being drawn
    cmp al, 142
    jae 9f
    mov bl, al
    xor bh, bh
    mov al, cs:[.Lsq_step + bx]         // (line + 1) / 3: the steps so far
    add al, ss:[act_vy]
    out 0x11, al                        // screen 1 Y scroll
    cmp byte ptr ss:[drc_st + DRC_ST_PRIO_ON], 0
    jz 9f
    out 0x13, al                        // screen 2 with it
9:
    pop bx
    pop ax
    iret
.Lsq_step:                              // lines 0 to 141 ("/" starts a comment here: by threes)
    .byte 0, 0
    .set .Lsq_k, 1
    .rept 46
    .byte .Lsq_k, .Lsq_k, .Lsq_k
    .set .Lsq_k, .Lsq_k + 1
    .endr
    .byte 47, 47
#endif
    IRQ_ENTRY vblank_irq_entry, vblank_irq

#ifndef GGSWAN_SG1000   // (the Game Gear's video: main.c)

    // void log_copy(void);
    //
    // Writes the deferred VRAM writes from log_copy_start to log_copy_end
    // (main.c: entries of GG VRAM address, length, bytes; tile data only)
    // to the Game Gear VRAM (IRAM 4000h), with REP MOVSW. DS = the data
    // segment (IRAM).
    .global log_copy
log_copy:
    push si
    push di
    push es
    push bx
    push cx
    push dx
    push ds
    pop es
    cld
    mov si, [log_copy_start]
    mov dx, [log_copy_end]
    xor cx, cx
.Llog_next:
    cmp si, dx
    jae .Llog_done
    lodsw
    mov di, ax
    add di, 0x4000
    lodsb
    mov cl, al
    shr cx, 1
    rep movsw
    jnc .Llog_next
    movsb
    jmp .Llog_next
.Llog_done:
    pop dx
    pop cx
    pop bx
    pop es
    pop di
    pop si
    IA16_RET

    // uint8_t *spr_build(const uint8_t *sat, uint8_t *table): the WS
    // sprite table from the Game Gear's (main.c build_sprites, which
    // computes spr_par: the tile bank byte, 8x16 or not, the X offset, the
    // hidden rows). The same as the C loop it replaces, there ~35 cycles a
    // sprite (Sailor Moon S: 9 lines a frame). Returns the end of the
    // table. GG_VIEW_X/Y/W/H: 48, 24, 160, 144, at WS column 32 (smsswan:
    // 16, 24, 224, 144 at column 0).
    //   spr_par: +0 tile bank byte, +1 8x16, +2 X offset + 16 (GG_VIEW_X -
    //            the WS column), +3 hidden rows (113 - sprite height)
    .global spr_build
spr_build:
    push bx
    push cx
    push si
    push di
    push bp
    mov si, ax                  // Y bytes
    mov di, dx                  // the table
    lea bp, [si + 0x80]         // X, tile pairs (SS = DS)
    lea bx, [di + 127 * 4]      // (room for 127 WS sprites)
    mov cx, word ptr [spr_par]  // CL tile bank, CH 8x16
    mov dx, word ptr [spr_par + 2]  // DL X offset, DH hidden rows
    mov byte ptr [spr_cnt], 64
.Lspr_loop:
    cmp di, bx
    jae .Lspr_done
    lodsb                       // y
    cmp al, 0xD0
#ifdef GGSWAN_SMS
    jne .Lspr_go
    cmp byte ptr [spr_224], 0   // (224 lines: D0h does not end the list)
    je .Lspr_done
.Lspr_go:
#else
    je .Lspr_done
#endif
#ifdef GGSWAN_SMS
    inc al
    cmp byte ptr [spr_sq], 0
    je .Lspr_view
    cmp al, 192                 // the whole picture squeezed: the row
    jae .Lspr_skip              // scaled by 3/4 (none above line 0)
    mov ah, al
    shr ah, 2
    sub al, ah
    jmp .Lspr_row
.Lspr_view:
    sub al, byte ptr [gg_view_y]   // the WS row (the view moves)
.Lspr_row:
#else
    add al, 1 - 24              // the WS row
#endif
    mov ah, al
    sub ah, 144
    cmp ah, dh
    jb .Lspr_skip               // outside the 144 rows
    mov ah, byte ptr [bp]
    sub ah, dl                  // the WS column
    push ax
#ifdef GGSWAN_SMS
    sub ah, 0 + 224             // (main.c: WS_VIEW_ORIGIN_X + GG_VIEW_W,
    cmp ah, 256 - 224 - 7       // 256 - GG_VIEW_W - 7)
    pop ax
    jb .Lspr_skip               // outside the 224 columns
#else
    sub ah, 32 + 160
    cmp ah, 89
    pop ax
    jb .Lspr_skip               // outside the 160 columns
#endif
    test ch, ch
    jnz .Lspr_tall
    mov ch, byte ptr [bp + 1]   // tile
    mov byte ptr [di], ch
    xor ch, ch
    mov byte ptr [di + 1], cl
    mov word ptr [di + 2], ax   // row, column
    add di, 4
    jmp .Lspr_skip
.Lspr_tall:
    mov ch, byte ptr [bp + 1]
    and ch, 0xFE
    mov byte ptr [di], ch
    or ch, 1
    mov byte ptr [di + 4], ch
    mov ch, 1
    mov byte ptr [di + 1], cl
    mov byte ptr [di + 5], cl
    mov word ptr [di + 2], ax
#ifdef GGSWAN_SMS
    add al, byte ptr [spr_dy]   // (6 when squeezed)
#else
    add al, 8
#endif
    mov word ptr [di + 6], ax
    add di, 8
.Lspr_skip:
    add bp, 2
    dec byte ptr [spr_cnt]
    jnz .Lspr_loop
.Lspr_done:
    mov ax, di
    pop bp
    pop di
    pop si
    pop cx
    pop bx
    IA16_RET

#endif

    // void psg_run(const uint8_t *q, uint8_t n): n (1-255) writes to the
    // SN76489, into psg_st (main.c: latch, noise, dirty, -, vol[4],
    // tone[3]); the same as main.c's psg_apply on each, there ~45 cycles a
    // write (Sailor Moon S: a sample through the volume, hundreds a frame).
#ifndef GGSWAN_SG1000
    // uint8_t coll_scan(const uint8_t *sat): the sprite collision flag's
    // walk of the sprite table (main.c, gg_platform_sprite_status, which
    // has it in C for the PC tests: the same, step by step). For each
    // sprite on the lines shown, the earlier ones in its band of 16
    // lines and the two beside it (coll_head, coll_nxt) are looked at:
    // overlapping sideways (coll_sx), then in height (coll_sy), then
    // coll_pair(i, j) in C for their rows. 20h: two pixels overlap.
    // CL the sprite, DL its X, DH its Y + 1, BX the band, AH bands left,
    // DI the other sprite, SI the table.
    .global coll_scan
coll_scan:
    push bx
    push cx
    push si
    push di
    mov si, ax
    xor cx, cx
.Lco_loop:
    mov bx, cx
    mov al, byte ptr [si + bx]
    cmp al, 0xD0
    jne 1f
    cmp byte ptr [coll_noend], 0
    je .Lco_none
1:
    inc al
    cmp al, byte ptr [coll_lines]
    jae .Lco_next
    mov dh, al
    shl bx, 1
    cmp byte ptr [coll_emp_has], 0      // (a tile known to have no pixel)
    je 1f
    mov dl, byte ptr [si + bx + 0x81]
    cmp dl, byte ptr [coll_emp_raw]
    je .Lco_next
1:
    mov dl, byte ptr [si + bx + 0x80]
    xor bx, bx
    mov bl, al
    shr bl, 4
    push bx                             // (its band, for the lists)
    mov ah, 3
    test bl, bl
    jz 1f
    dec bx
    jmp .Lco_band
1:
    dec ah
.Lco_band:
    mov al, byte ptr [coll_head + bx]
.Lco_walk:
    cmp al, 0xFF
    je .Lco_band_end
    mov di, ax
    and di, 0x00FF                      // DI = j (AH: the bands left)
    mov al, dl
    sub al, byte ptr [coll_sx + di]
    add al, 7
    cmp al, 14
    ja .Lco_other
    mov al, dh
    sub al, byte ptr [coll_sy + di]
    add al, byte ptr [coll_h1]
    cmp al, byte ptr [coll_hh]
    ja .Lco_other
    push ax
    push bx
    push cx
    push dx
    push di
    mov ax, cx
    mov dx, di
    IA16_CALL coll_pair
    pop di
    pop dx
    pop cx
    pop bx
    cmp al, 1
    je .Lco_hit
    cmp al, 2
    pop ax
    je .Lco_listed
.Lco_other:
    mov al, byte ptr [coll_nxt + di]
    jmp .Lco_walk
.Lco_band_end:
    inc bx
    dec ah
    jnz .Lco_band
.Lco_listed:
    pop bx
    mov di, cx
    mov byte ptr [coll_sx + di], dl
    mov byte ptr [coll_sy + di], dh
    mov al, byte ptr [coll_head + bx]
    mov byte ptr [coll_nxt + di], al
    mov byte ptr [coll_head + bx], cl
.Lco_next:
    inc cx
    cmp cl, 64
    jb .Lco_loop
.Lco_none:
    xor ax, ax
    jmp .Lco_ret
.Lco_hit:
    pop ax
    pop bx
    mov ax, 0x20
.Lco_ret:
    pop di
    pop si
    pop cx
    pop bx
    IA16_RET
#endif

    AT_EVEN
    .global psg_run
psg_run:
    push bx
    push cx
    push si
    push di
    mov si, ax
    mov di, dx
    and di, 0xFF
    mov ah, byte ptr [psg_st]       // the latched register
    mov ch, byte ptr [psg_st + 2]   // dirty
    cmp byte ptr [pcm_on], 0
    jne .Lpcm_loop
.Lpsg_loop:
    lodsb
.Lpsg_byte:
    test al, al
    jns .Lpsg_data
    mov ah, al                  // a latch byte
.Lpsg_data:
    mov bl, ah
    shr bl, 5
    and bx, 3                   // the channel
    test ah, 0x10
    jz .Lpsg_tone
    and al, 0x0F                // volume
    mov byte ptr [psg_st + 4 + bx], al
    mov cl, bl
    mov al, 1
    shl al, cl
    or ch, al
    // a sample (main.c, pcm_buf): channel 2's volume, the three without tone
    cmp bl, 2
    jne .Lpsg_next
    cmp byte ptr [pcm_on], 0
    je .Lpsg_next
    mov bx, word ptr [pcm_n]
    cmp bx, 640                 // (PCM_MAX)
    jae .Lpsg_next
    push bx
    xor bx, bx
    mov bl, byte ptr [psg_st + 4]
    mov dl, byte ptr [pcm_level + bx]
    mov bl, byte ptr [psg_st + 5]
    add dl, byte ptr [pcm_level + bx]
    mov bl, byte ptr [psg_st + 6]
    add dl, byte ptr [pcm_level + bx]
    pop bx
    mov byte ptr [pcm_buf + bx], dl
    inc bx
    mov word ptr [pcm_n], bx
    jmp .Lpsg_next
    // samples (pcm_on: the three tones 0-1): nearly all the bytes are
    // volume latches, taken here in fewer steps; anything else goes to
    // the loop above (for the rest of the queue)
.Lpcm_loop:
    lodsb
    mov bl, al
    and bl, 0x90
    cmp bl, 0x90
    jne .Lpsg_byte
    mov ah, al                  // (the latch)
    mov bl, al
    shr bl, 5
    and bx, 3
    and al, 0x0F
    mov byte ptr [psg_st + 4 + bx], al
    cmp bl, 2
    jne .Lpcm_next
    mov bx, word ptr [pcm_n]
    cmp bx, 640                 // (PCM_MAX)
    jae .Lpcm_next
    push bx
    xor bx, bx
    mov bl, byte ptr [psg_st + 4]
    mov dl, byte ptr [pcm_level + bx]
    mov bl, byte ptr [psg_st + 5]
    add dl, byte ptr [pcm_level + bx]
    mov bl, al
    add dl, byte ptr [pcm_level + bx]
    pop bx
    mov byte ptr [pcm_buf + bx], dl
    inc bx
    mov word ptr [pcm_n], bx
.Lpcm_next:
    // (the noise's too, bit 3: a latch for its volume is taken by this
    // loop as the tones' are, and with 07h it stayed unwritten until
    // something else marked it - patch 560)
    or ch, 0x0F                 // (volumes to write when the samples end)
    dec di
    jnz .Lpcm_loop
    jmp .Lpsg_end
.Lpsg_tone:
    cmp bl, 3
    je .Lpsg_noise
    shl bx, 1
    test al, al
    js .Lpsg_low
    and ax, 0xFF3F              // (AH, the latch, kept)
    push ax
    xor ah, ah
    shl ax, 4                   // bits 4-9
    and word ptr [psg_st + 8 + bx], 0x000F
    or word ptr [psg_st + 8 + bx], ax
    pop ax
    jmp .Lpsg_tone_dirty
.Lpsg_low:
    and al, 0x0F                // bits 0-3
    and word ptr [psg_st + 8 + bx], 0x03F0
    or byte ptr [psg_st + 8 + bx], al
.Lpsg_tone_dirty:
    shr bx, 1
    mov cl, bl
    mov al, 0x10
    shl al, cl
    or ch, al
    cmp bl, 2
    jne .Lpsg_next
    mov al, byte ptr [psg_st + 1]
    and al, 3
    cmp al, 3
    jne .Lpsg_next
    or ch, 0x80                 // the noise follows tone 2
    jmp .Lpsg_next
.Lpsg_noise:
    and al, 7
    mov byte ptr [psg_st + 1], al
    or ch, 0x80
.Lpsg_next:
    dec di
    jnz .Lpsg_loop
.Lpsg_end:
    mov byte ptr [psg_st], ah
    mov byte ptr [psg_st + 2], ch
    pop di
    pop si
    pop cx
    pop bx
    IA16_RET

#ifdef GGSWAN_COLECO
    // uint8_t cvw_plan_asm(uint16_t o): cv_hle.inc's cvw_plan for the
    // console (patch 597) - the object at o of WRITER's queue, what it
    // will write: into cvw_obj and cvw_part, its T-states added to cvw_t;
    // 1, or 0 when the BIOS's code must do it (cvw_t as it was). The same
    // tests and the same results as the C one, which the PC library runs
    // and checks against the interpreter; a console build with -DCVW_IN_C
    // has the C one, to compare (not a MegaCart's objects, cv_writer).
    // Everything the object is made of must be in the cartridge and inside
    // one of its two 16 KiB slots, and is read through ES. The body is
    // there twice (CVW_PLAN): first with all of it in the slot at 8000h -
    // one test for each piece, ES loaded once (a cartridge of 16 KiB has
    // nothing else); and when a piece is not there, from the start again
    // with the segment looked up for each piece in the table at 8800h
    // (drc_rt.c: a word for each KiB of the Z80's memory).
    // cvw_part_t: pst 0, x 2, y 4, dst 6, fr 8, b 9 (14 bytes);
    // cvw_obj: kind 0, n 1, o 4, gfx 6, st 8, frames 10, offs 12;
    // cvw_tmp: x0 0, y0 2, frames 4, offsets 6, parts 8, left 10, t 12.
    // BP: the part's place in cvw_part. DI: the macros' own.
    // (\reg: BX or SI. \fast: the slot at 8000h only)
.macro CVW_ES fast, reg
    .if !\fast
    mov di, \reg
    shr di, 9
    and di, 0x7E
    mov es, [di + 0x8800]
    .endif
.endm
.macro CVW_ROM fast, reg, len, no
    .if \fast
    lea di, [\reg - 0x8000]
    cmp di, 0x4000 - \len
    ja .Lcvp_all
    .else
    lea di, [\reg + \len - 1]
    xor di, \reg
    test di, 0xC000
    jnz \no
    cmp \reg, 0x8000
    jb \no
    .endif
.endm
    // (BX, CX bytes from it: CX 1 or more)
.macro CVW_ROMV fast, no
    .if \fast
    lea di, [bx - 0x8000]
    cmp di, 0x3FFF
    ja .Lcvp_all
    add di, cx
    cmp di, 0x4000
    ja .Lcvp_all
    .else
    mov di, bx
    add di, cx
    dec di
    xor di, bx
    test di, 0xC000
    jnz \no
    cmp bx, 0x8000
    jb \no
    .endif
.endm
.macro CVW_PLAN fast, x
    CVW_ROM \fast, si, 6, .Lcvp_no
    CVW_ES \fast, si
    mov bx, es:[si]                 // its graphics
    mov dx, es:[si + 2]             // its status
    mov [cvw_obj + 6], bx
    mov [cvw_obj + 8], dx
    CVW_ROM \fast, bx, 7, .Lcvp_no
    CVW_ES \fast, bx
    mov al, es:[bx]
    mov ah, al
    and al, 15
    cmp al, 2
    jb .Lcvp_no                     // (semi-mobile, mobile)
    cmp al, 4
    je .Lcvp_cx\x
    // a sprite: its frame and place from its status, five bytes of the RAM
    mov cx, dx
    and cx, 0xE000
    cmp cx, 0x6000
    jne .Lcvp_no
    and dx, 0x03FF
    cmp dx, 0x03FB
    ja .Lcvp_no
    mov bp, offset cvw_part
    mov di, dx
    mov al, [di + 0x8000]
    mov [bp + 8], al
    mov ax, [di + 0x8001]
    mov [bp + 2], ax
    mov ax, [di + 0x8003]
    mov [bp + 4], ax
    call .Lcvw_spr\x
    jc .Lcvp_no
    mov byte ptr [cvw_obj], 1
    jmp .Lcvp_yes
.Lcvp_cx\x:
    shr ah, 4
    mov [cvw_obj + 1], ah
    jnz .Lcvp_parts\x
    add word ptr [cvw_t], 207       // (put_obj to put_cx, and its "ret z")
    mov byte ptr [cvw_obj], 3
    jmp .Lcvp_yes
.Lcvp_parts\x:
    mov cx, dx
    and cx, 0xE000
    cmp cx, 0x6000
    jne .Lcvp_no
    mov si, dx
    and si, 0x03FF
    cmp si, 0x03FB
    ja .Lcvp_no
    mov ax, [cvw_wb]                // (WORK_BUFFER clear of the status)
    sub ax, dx
    add ax, 3
    and ax, 0x03FF
    cmp ax, 7
    jbe .Lcvp_no
    mov ax, [si + 0x8001]
    mov [cvw_tmp], ax
    mov ax, [si + 0x8003]
    mov [cvw_tmp + 2], ax
    mov al, [si + 0x8000]           // the frame: its lists at gfx + 1 + 4 * frame
    xor ah, ah
    shl ax, 2
    inc ax
    add bx, ax
    CVW_ROM \fast, bx, 4, .Lcvp_no
    CVW_ES \fast, bx
    mov ax, es:[bx]
    mov dx, es:[bx + 2]
    mov [cvw_obj + 10], ax
    mov [cvw_tmp + 4], ax
    mov [cvw_obj + 12], dx
    mov [cvw_tmp + 6], dx
    mov cl, [cvw_obj + 1]
    xor ch, ch
    mov [cvw_tmp + 10], cl
    mov bx, ax                      // n frames
    CVW_ROMV \fast, .Lcvp_no
    shl cx, 1
    mov bx, dx                      // 2n offsets
    CVW_ROMV \fast, .Lcvp_no
    mov bx, [cvw_obj + 4]           // 2n bytes: the parts
    add bx, 4
    mov [cvw_tmp + 8], bx
    CVW_ROMV \fast, .Lcvp_no
    mov bp, offset cvw_part
.Lcvp_part\x:
    mov bx, [cvw_tmp + 8]
    CVW_ES \fast, bx
    mov si, es:[bx]                 // the part
    add word ptr [cvw_tmp + 8], 2
    CVW_ROM \fast, si, 6, .Lcvp_no
    CVW_ES \fast, si
    mov bx, es:[si]                 // its graphics
    mov dx, es:[si + 2]             // its status: five bytes of the RAM,
    mov ax, dx                      // in one KiB of it, clear of the object's
    sub ax, 0x6000
    cmp ax, 0x1FFB
    ja .Lcvp_no
    and ax, 0x03FF
    cmp ax, 0x03FB
    ja .Lcvp_no
    mov ax, dx
    sub ax, [cvw_obj + 8]
    add ax, 4
    and ax, 0x03FF
    cmp ax, 8
    jbe .Lcvp_no
    mov [bp], dx
    CVW_ROM \fast, bx, 7, .Lcvp_no
    CVW_ES \fast, bx
    mov al, es:[bx]
    and al, 15
    cmp al, 2
    jb .Lcvp_no
    cmp al, 4
    je .Lcvp_no
    mov dx, bx
    mov bx, [cvw_tmp + 4]           // its frame
    CVW_ES \fast, bx
    mov al, es:[bx]
    inc word ptr [cvw_tmp + 4]
    mov [bp + 8], al
    mov bx, [cvw_tmp + 6]           // its place: the object's and two bytes
    CVW_ES \fast, bx
    mov ax, es:[bx]
    add word ptr [cvw_tmp + 6], 2
    mov cl, ah
    xor ah, ah
    add ax, [cvw_tmp]
    mov [bp + 2], ax
    mov al, cl
    xor ah, ah
    add ax, [cvw_tmp + 2]
    mov [bp + 4], ax
    mov bx, dx
    call .Lcvw_spr\x
    jc .Lcvp_no
    mov ax, [bp + 6]                // (its entry clear of the object's status)
    sub ax, [cvw_obj + 8]
    add ax, 3
    and ax, 0x03FF
    cmp ax, 7
    jbe .Lcvp_no
    add bp, 14
    dec byte ptr [cvw_tmp + 10]
    jnz .Lcvp_part\x
    jmp .Lcvp_parts_done
.endm
    // A sprite object (SI, six bytes in the ROM; BX its graphics, seven)
    // with its frame and place in the part at BP: its four bytes and its
    // entry in the sprites' table into the part, its T-states to cvw_t.
    // Carry: the BIOS's code does it (not seen, its entry not in the RAM).
.macro CVW_SPR fast, x
.Lcvw_spr\x:
    CVW_ES \fast, bx
    mov al, es:[bx]
    and al, 15
    mov dx, 691 + 26                // (put_obj's start, psp_0, psp_1, psp_3, the copy)
    mov ah, 8
    cmp al, 3
    jne 1f
    mov ah, 32
    add dx, 2
1:
    mov cx, [bp + 4]                // Y: above the top, seen while its last lines are
    test ch, ch
    jz 2f
    cmp ch, 0xFF
    jne .Lcvs_no
    mov al, cl
    add al, ah
    jnc .Lcvs_no
    jz .Lcvs_no
    add dx, 33 - 5
2:
    add dx, 5
    mov [bp + 9], cl
    mov cx, [bp + 2]                // X: left of the screen, the early clock
    xor al, al
    test ch, ch
    jz 3f
    cmp ch, 0xFF
    jne .Lcvs_no
    mov al, cl
    add al, ah
    jnc .Lcvs_no
    jz .Lcvs_no
    add cl, 32
    mov al, 0x80
    add dx, 70 - 19
3:
    add dx, 19
    mov [bp + 10], cl
    mov ch, al
    mov cl, es:[bx + 1]             // the first name
    mov bx, es:[bx + 5]             // the frames: color, name
    mov al, [bp + 8]
    xor ah, ah
    shl ax, 1
    add bx, ax
    .if \fast
    lea di, [bx - 0x8000]
    cmp di, 0x4000 - 2
    ja .Lcvs_all
    .else
    CVW_ROM 0, bx, 2, .Lcvs_no
    CVW_ES 0, bx
    .endif
    mov ax, es:[bx]
    or al, ch
    mov [bp + 12], al
    add ah, cl
    mov [bp + 11], ah
    CVW_ES \fast, si
    mov al, es:[si + 4]             // its entry: four bytes of the RAM in one
    xor ah, ah                      // KiB, not over WORK_BUFFER (the copy reads it)
    shl ax, 2
    add ax, [cvw_local]
    mov [bp + 6], ax
    mov cx, ax
    sub cx, 0x6000
    cmp cx, 0x1FFC
    ja .Lcvs_no
    and cx, 0x03FF
    cmp cx, 0x03FC
    ja .Lcvs_no
    sub ax, [cvw_wb]
    add ax, 3
    and ax, 0x03FF
    cmp ax, 6
    jbe .Lcvs_no
    add [cvw_t], dx
    clc
    ret
.endm
    .global cvw_plan_asm
    .type cvw_plan_asm, @function
cvw_plan_asm:
    push bx
    push cx
    push si
    push di
    push bp
    push es
    mov si, ax
    mov [cvw_obj + 4], si
    mov ax, [cvw_t]
    mov [cvw_tmp + 12], ax
    mov es, [0x8800 + 2 * 32]       // (the slot at 8000h)
    CVW_PLAN 1, _f
    // (a piece outside the slot at 8000h: all of it again, the other way)
.Lcvs_all:
    pop ax                          // (from the sprite's part: its return)
.Lcvp_all:
    mov ax, [cvw_tmp + 12]
    mov [cvw_t], ax
    mov si, [cvw_obj + 4]
    CVW_PLAN 0, _g
.Lcvp_parts_done:
    // (put_obj to put_cx, its start, a turn of pcx_1 for each part with
    // its jump back, its end: 384 + 527 n)
    mov al, [cvw_obj + 1]
    xor ah, ah
    mov cx, 527
    mul cx
    add ax, 384
    add [cvw_t], ax
    mov byte ptr [cvw_obj], 2
.Lcvp_yes:
    mov ax, 1
    jmp .Lcvp_out
.Lcvp_no:
    mov ax, [cvw_tmp + 12]
    mov [cvw_t], ax
    xor ax, ax
.Lcvp_out:
    pop es
    pop bp
    pop di
    pop si
    pop cx
    pop bx
    IA16_RET
    CVW_SPR 1, _f
    CVW_SPR 0, _g
.Lcvs_no:
    stc
    ret
    .size cvw_plan_asm, . - cvw_plan_asm

    // void cvw_commit_asm(uint16_t sp): cv_hle.inc's cvw_commit for the
    // console - the object cvw_plan_asm planned, written: the RAM, the
    // words the BIOS's code leaves under sp (SP in WRITER's loop) and the
    // Z80's registers as put_obj's RET leaves them (z80: AF 0, BC 2, DE 4,
    // HL 6, IX 16, IY 18). The same as the C one.
    // BP: sp. SI: the part. DH: MUX_SPRITES. CL: parts left.
    .global cvw_commit_asm
    .type cvw_commit_asm, @function
cvw_commit_asm:
    push bx
    push cx
    push si
    push di
    push bp
    mov bp, ax
    mov si, offset cvw_part
    mov dh, [0x8000 + 0x03C7]
    mov al, [cvw_obj]
    cmp al, 2
    je .Lcvc_cx
    ja .Lcvc_cx0
    // a sprite: its four bytes in WORK_BUFFER and in its entry
    add si, 9
    mov bx, [cvw_wb]
    call .Lcvc_put4
    mov bx, [cvw_part + 6]
    call .Lcvc_put4
    lea bx, [bp - 4]
    mov ax, [cvw_wb]
    add ax, 2
    call .Lcvc_sw
    mov word ptr [z80 + 2], 0
    mov ax, [cvw_part + 6]
    add ax, 4
    mov [z80 + 4], ax
    mov ax, [cvw_wb]
    add ax, 4
    mov [z80 + 6], ax
    mov ax, [cvw_obj + 6]
    mov [z80 + 18], ax
    mov ax, [cvw_obj + 4]
    mov [z80 + 16], ax
    // (LDIR's last turn: S of MUX_SPRITES, bits 3 and 5 of A + the byte)
    mov al, [cvw_part + 12]
    add al, dh
    mov ah, al
    and ah, 0x08
    and al, 0x02
    shl al, 4
    or ah, al
    mov al, dh
    and al, 0x80
    or ah, al
    mov al, dh
    mov [z80], ax
    jmp .Lcvc_out
.Lcvc_cx0:
    lea bx, [bp - 4]
    mov ax, [cvw_obj + 6]
    call .Lcvc_sw
    mov word ptr [z80], 0x5400      // (AND 0Fh gave 0)
    mov ax, [cvw_obj + 4]
    mov [z80 + 4], ax
    mov [z80 + 16], ax
    mov ax, [cvw_obj + 8]
    mov [z80 + 6], ax
    mov ax, [cvw_obj + 6]
    mov [z80 + 18], ax
    jmp .Lcvc_out
.Lcvc_cx:
    mov cl, [cvw_obj + 1]
.Lcvc_part:
    mov bx, [si]                    // the part's status: frame, X, Y
    and bx, 0x03FF
    mov al, [si + 8]
    mov [bx + 0x8000], al
    mov ax, [si + 2]
    mov [bx + 0x8001], ax
    mov ax, [si + 4]
    mov [bx + 0x8003], ax
    mov bx, [si + 6]
    add si, 9
    call .Lcvc_put4
    add si, 5
    dec cl
    jnz .Lcvc_part
    sub si, 5                       // WORK_BUFFER: the last part's
    mov bx, [cvw_wb]
    call .Lcvc_put4
    lea bx, [bp - 4]
    mov ax, [cvw_obj + 8]
    call .Lcvc_sw
    lea bx, [bp - 6]
    mov ah, [cvw_obj + 2]
    mov al, 1
    call .Lcvc_sw
    mov cl, [cvw_obj + 1]
    xor ch, ch
    dec cx                          // n - 1
    lea bx, [bp - 8]
    mov ax, [cvw_obj + 10]
    add ax, cx
    call .Lcvc_sw
    shl cx, 1
    lea bx, [bp - 10]
    mov ax, [cvw_obj + 4]
    add ax, cx
    call .Lcvc_sw
    lea bx, [bp - 12]
    mov ax, [cvw_obj + 12]
    add ax, cx
    call .Lcvc_sw
    lea bx, [bp - 14]
    mov ax, [cvw_put_cx]
    add ax, 0x63
    call .Lcvc_sw
    lea bx, [bp - 16]
    mov ax, [cvw_wb]
    add ax, 2
    call .Lcvc_sw
    mov ah, 0x42                    // (DEC C to 0)
    mov al, dh
    mov [z80], ax
    mov ah, [cvw_obj + 2]
    xor al, al
    mov [z80 + 2], ax
    mov cl, [cvw_obj + 1]
    xor ch, ch
    mov ax, [cvw_obj + 10]
    add ax, cx
    mov [z80 + 4], ax
    mov ax, [cvw_obj + 8]
    mov [z80 + 6], ax
    shl cx, 1
    mov ax, [cvw_obj + 12]
    add ax, cx
    mov [z80 + 18], ax
    mov ax, [cvw_obj + 4]
    add ax, cx
    mov [z80 + 16], ax
.Lcvc_out:
    pop bp
    pop di
    pop si
    pop cx
    pop bx
    IA16_RET
    // (nothing here lies across the end of the RAM's KiB: cv_writer,
    // cvw_plan_asm)
    // the four bytes at SI to the RAM at the Z80's address BX
.Lcvc_put4:
    and bx, 0x03FF
    mov ax, [si]
    mov [bx + 0x8000], ax
    mov ax, [si + 2]
    mov [bx + 0x8002], ax
    ret
    // AX to the RAM at the Z80's address BX, a word under SP
.Lcvc_sw:
    and bx, 0x03FF
    mov [bx + 0x8000], ax
    ret
    .size cvw_commit_asm, . - cvw_commit_asm
#endif
