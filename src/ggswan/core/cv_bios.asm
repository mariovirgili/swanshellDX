; cvswan: the built-in ColecoVision BIOS, written from scratch.
;
; Written from the public documentation of the OS 7' functions (their
; names, addresses, registers and data formats) and from what the
; functions are seen to do when a program calls them; none of the
; original's code is here. The entry points, the fixed data that games
; read (0069h-006Dh, the font at 158Bh, the VDP port numbers at 1D43h
; and 1D47h) and the RAM the functions keep (7020h-702Ah, 73B9h-73FFh)
; are where the documentation puts them.
;
; The mobile objects follow the programmer's guide (the original's
; PUTOBJ for them has a known bug; no game seen uses them).
; In place of the logo screen: a title screen of its own, CUSTOM BIOS.
;
; host/mkcvbios.py assembles this (z80asm) into core/cv_bios.h.
; SPDX-License-Identifier: GPL-3.0-or-later

; ---- the OS 7' RAM ----
SND_LIST:        equ 7020h   ; PTR_TO_LST_OF_SND_ADDRS
SND_PTRS:        equ 7022h   ; the four channels' song data areas
SAVE_CTRL:       equ 702Ah
STACK:           equ 73B9h
PARAM_AREA:      equ 73BAh   ; the P entries' parameters (6 bytes)
VDP_MODE_WORD:   equ 73C3h   ; copies of VDP registers 0 and 1
DEFER_WRITES:    equ 73C6h
MUX_SPRITES:     equ 73C7h
RAND_NUM:        equ 73C8h
Q_SIZE:          equ 73CAh   ; the write queue (INIT_WRITER): its entries,
Q_IN:            equ 73CBh   ; the next to fill and the next to write
Q_OUT:           equ 73CCh   ; (0..), their addresses, its start
Q_IN_ADDR:       equ 73CDh
Q_OUT_ADDR:      equ 73CFh
Q_BASE:          equ 73D1h
TIMER_TABLE_BASE: equ 73D3h
NEXT_TIMER_DATA: equ 73D5h
DBNCE_BUFF:      equ 73D7h   ; 2 x 5 devices x (last sample, taken)
SPIN_SW0_CT:     equ 73EBh
SPIN_SW1_CT:     equ 73ECh
S0_C0:           equ 73EEh   ; segment 0 (joystick, left fire), controller 1
S0_C1:           equ 73EFh   ; segment 0, controller 2
S1_C0:           equ 73F0h   ; segment 1 (keypad, right fire), controller 1
S1_C1:           equ 73F1h
VRAM_ADDR_TABLE: equ 73F2h   ; sprite names, sprite patterns, names,
                            ; patterns, colors
SAVE_TEMP:       equ 73FCh
SAVED_COUNT:     equ 73FEh

; ---- the cartridge header ----
CARTRIDGE:       equ 8000h
LOCAL_SPR_TABLE: equ 8002h
SPRITE_ORDER:    equ 8004h
WORK_BUFFER:     equ 8006h
CONTROLLER_MAP:  equ 8008h
START_GAME:      equ 800Ah

VDP_DATA:        equ 0BEh
VDP_CTRL:        equ 0BFh
PSG:             equ 0FFh
STROBE_KEYPAD:   equ 080h
STROBE_JOY:      equ 0C0h
CTRL1:           equ 0FCh
CTRL2:           equ 0FFh

ASC_TABLE:       equ 158Bh   ; characters 1Dh-7Ch, 8 bytes each

; ======================================================================
 org 0
boot:
 ld sp,STACK
 jp power_up
 ds 08h-$,0FFh
 jp 800Ch            ; RST 08h-30h: the cartridge's vectors
 ds 10h-$,0FFh
 jp 800Fh
 ds 18h-$,0FFh
 jp 8012h
 ds 20h-$,0FFh
 jp 8015h
 ds 28h-$,0FFh
 jp 8018h
 ds 30h-$,0FFh
 jp 801Bh
 ds 38h-$,0FFh
 jp 801Eh            ; INT
; RAND_GEN (003Bh): the 16-bit shift register at RAND_NUM, bit 0 the
; exclusive or of bits 15 and 8; HL = the new value, A = L
rand_gen:
 ld hl,(RAND_NUM)
 ld a,h
 rlca
 xor h
 rra
 adc hl,hl
 ld (RAND_NUM),hl
 ld a,h
 or a
 ld a,l
 ret
 db "CVSWAN FREE BIOS 1",0
 ds 66h-$,0FFh
 jp 8021h            ; NMI
 db 3Ch              ; 0069h AMERICA: 60 Hz
 dw ASC_TABLE+(41h-1Dh)*8   ; 006Ah: the letters
 dw ASC_TABLE+(30h-1Dh)*8   ; 006Ch: the digits

; ---- the start ----
; 55 AA at 8000h: the cartridge at once. AA 55: what the logo screen
; leaves (the PSG silent, the controllers and the VDP set, the font in
; the patterns), a title screen of 3 seconds (title_screen), then the
; cartridge.
power_up:
 ld hl,(CARTRIDGE)
 ld a,h
 xor l
 inc a
 jp nz,no_cart
 ld a,l
 cp 55h
 jr z,go_cart
 cp 0AAh
 jp nz,no_cart
 call turn_off_sound
 ld hl,0033h
 ld (RAND_NUM),hl
 call controller_init
 xor a
 ld (DEFER_WRITES),a
 ld (MUX_SPRITES),a
 ld hl,0
 ld de,4000h
 call fill_vram
 call mode_1
 call load_ascii
 ld hl,logo_colors
 ld de,2000h+3
 ld bc,15
 call write_vram
 ld hl,4
 ld (SAVED_COUNT),hl
 call title_screen
go_cart:
 ld hl,(START_GAME)
 jp (hl)

; ---- utilities the sound code uses (fixed addresses) ----
 ds 0FCh-$,0FFh
 jp freq_sweep       ; 00FCh FREQ_SWEEP
 ds 12Fh-$,0FFh
 jp atn_sweep        ; 012Fh ATN_SWEEP
 ds 190h-$,0FFh
; DECLSN (0190h): the low 4 bits of (HL) minus 1, the high 4 kept.
; Z: they are 0 now; C: they were 0 (they are 15 now).
declsn:
 push bc
 ld a,(hl)
 ld b,a
 and 0Fh
 sub 1
 jr dn_store
 ds 19Bh-$,0FFh
; DECMSN (019Bh): the same with the high 4 bits
decmsn:
 push bc
 ld a,(hl)
 ld b,a
 and 0F0h
 sub 10h
 jr dm_store
 ds 1A6h-$,0FFh
; MSNTOLSN (01A6h): the high 4 bits of (HL) copied to the low 4
msntolsn:
 ld a,(hl)
 and 0F0h
 ld (hl),a
 rrca
 rrca
 rrca
 rrca
 or (hl)
 ld (hl),a
 ret
 ds 1B1h-$,0FFh
; ADD816 (01B1h): the signed byte A added to the word at (HL)
add816:
 push de
 ld e,a
 ld d,0
 bit 7,a
 jr z,a8_1
 dec d
a8_1:
 ld a,(hl)
 add a,e
 ld (hl),a
 inc hl
 ld a,(hl)
 adc a,d
 ld (hl),a
 dec hl
 pop de
 ret
ds 1D5h-$,0FFh
 jp leave_effect     ; 01D5h LEAVE_EFFECT
dn_store:            ; A = new low nibble (C: borrow), B = old byte
 push af
 and 0Fh
 ld c,a
 ld a,b
 and 0F0h
 or c
 ld (hl),a
 pop af
 pop bc
 ret                 ; (Z, C from the subtraction)
dm_store:
 push af
 and 0F0h
 ld c,a
 ld a,b
 and 0Fh
 or c
 ld (hl),a
 pop af
 pop bc
 ret
 
 ds 24Ch-$,0FFh
dummy_area:          ; 024Ch: where the channels point when no song plays
 db 0FFh
 ds 2D6h-$,0FFh
 jp next_note        ; 02D6h PROCESS_DATA_AREA
 ds 2EEh-$,0FFh
 ret                 ; 02EEh EFXOVER

; ---- the VDP ----
; WRITE_REGISTER: register B = C (0 and 1: VDP_MODE_WORD too)
write_register:
 ld a,c
 out (VDP_CTRL),a
 ld a,b
 add a,80h
 out (VDP_CTRL),a
 ld a,b
 or a
 jr z,wr_0
 cp 1                ; (A: the register for 2-7, as the original)
 ret nz
 ld a,c
 ld (VDP_MODE_WORD+1),a
 ret
wr_0:
 ld a,c
 ld (VDP_MODE_WORD),a
 ret
; READ_REGISTER: A = the VDP status
read_register:
 in a,(VDP_CTRL)
 ret
; WRITE_VRAM: BC bytes from HL to the VRAM at DE. A count of more than
; 256 that is not a multiple of 256 writes 256 less (as documented):
; the low byte first, then a page of 256 for each of the high byte but
; one.
write_vram:
 ld a,e
 out (VDP_CTRL),a
 ld a,d
 or 40h
 out (VDP_CTRL),a
 ld d,b
 ld e,c
 ld b,c
 ld c,VDP_DATA
wv_1:
 otir
 dec d
 ret z
 ret m
 jr wv_1
; READ_VRAM: BC bytes from the VRAM at DE to HL (the same count)
read_vram:
 ld a,e
 out (VDP_CTRL),a
 ld a,d
 and 3Fh
 out (VDP_CTRL),a
 ld d,b
 ld e,c
 ld b,c
 ld c,VDP_DATA
rv_1:
 inir
 dec d
 ret z
 ret m
 jr rv_1
; FILL_VRAM: DE bytes of A from the VRAM at HL
fill_vram:
 ld c,a
 ld a,l
 out (VDP_CTRL),a
 ld a,h
 or 40h
 out (VDP_CTRL),a
; (DE bytes, 0 counting 65536: E of them, then 256 at a time; B kept,
; DE 0 at the end, as a byte at a time left them)
 push bc
 ld b,e
 dec de
 inc d
 ld a,c
fv_1:
 out (VDP_DATA),a
 djnz fv_1
 dec d
 jr nz,fv_1
 ld e,d
 pop bc
 jr read_register
; set the VRAM address DE for writing
vram_write_at:
 ld a,e
 out (VDP_CTRL),a
 ld a,d
 or 40h
 out (VDP_CTRL),a
 ret
; INIT_TABLE: table A (0 sprite names, 1 sprite patterns, 2 names,
; 3 patterns, 4 colors) at the VRAM address HL: kept in VRAM_ADDR_TABLE
; and written to its VDP register (in Graphics II the patterns and the
; colors are 0000h or 2000h). DE is kept: Congo Bongo reads its table of
; addresses with DE across the calls
init_table:
 push de
 push hl
 ld c,a
 add a,a
 ld e,a
 ld d,0
 ld hl,VRAM_ADDR_TABLE
 add hl,de
 pop de
 ld (hl),e
 inc hl
 ld (hl),d
 ld hl,it_regs
 ld a,c
 add a,a
 add a,l
 ld l,a
 jr nc,it_1
 inc h
it_1:
 ld b,(hl)           ; the register
 inc hl
 ld a,(VDP_MODE_WORD)
 and 2
 jr z,it_shift
 ld a,c
 cp 3
 jr z,it_g2pat
 cp 4
 jr nz,it_shift
 ld a,d
 or e
 ld c,7Fh
 jr z,it_g2w
 ld c,0FFh
 jr it_g2w
it_g2pat:
 ld a,d
 or e
 ld c,3
 jr z,it_g2w
 ld c,7
it_g2w:
 ex de,hl            ; (HL: the address, as the original leaves it)
 jr it_w
it_shift:
 ld a,(hl)           ; the shift
 ex de,hl
it_2:
 srl h
 rr l
 dec a
 jr nz,it_2
 ld c,l
it_w:
 call write_register
 pop de              ; (DE kept, as the original)
 ret
it_regs:
 db 5,7, 6,11, 2,10, 4,11, 3,6
; MODE_1: Graphics I with the tables where the logo screen has them
mode_1:
 ld bc,0000h
 call write_register
 ld bc,0180h
 call write_register
 xor a
 ld hl,1B00h
 call init_table
 ld a,1
 ld hl,3800h
 call init_table
 ld a,2
 ld hl,1800h
 call init_table
 ld a,3
 ld hl,0000h
 call init_table
 ld a,4
 ld hl,2000h
 call init_table
 ld bc,0700h
 jp write_register
; LOAD_ASCII: the font to the patterns 1Dh-7Ch, a blank pattern 0
load_ascii:
 ld hl,ASC_TABLE
 ld de,1Dh
 ld iy,60h
 ld a,3
 call put_vram
 ld hl,ASC_TABLE+(20h-1Dh)*8
 ld de,0
 ld iy,1
 ld a,3
 jp put_vram
; PUT_VRAM / GET_VRAM: items DE.. (IY of them) of table A from / to HL.
; An item is 4 bytes of the sprite names, 8 of the patterns, 1 of the
; names, 1 color (8 in Graphics II). With MUX_SPRITES set, the sprite
; names go to the RAM at LOCAL_SPR_TABLE instead.
put_vram:
 ld b,a              ; (B, not AF: the stack the same on the recompiler)
 push bc
 call pv_setup
 ex (sp),hl
 ld a,h
 pop hl
 or a
 jr nz,pv_vram
 ld a,(MUX_SPRITES)
 or a
 jr z,pv_vram
 push hl              ; the data
 ld hl,(LOCAL_SPR_TABLE)
 push ix
 pop de
 add hl,de
 ex de,hl
 pop hl
 ld a,b
 or c
 ret z
 ldir
 ret
pv_vram:
 jp write_vram
get_vram:
 call pv_setup
 jp read_vram
; A = table, DE = first item, IY = items -> DE = the VRAM address,
; BC = the bytes (also in SAVED_COUNT), IX = the offset; HL kept
pv_setup:
 push hl
 ld c,a
 ld b,0
 ld hl,shift_ct
 add hl,bc
 ld b,(hl)
 cp 4
 jr nz,ps_1
 ld a,(VDP_MODE_WORD)
 and 2
 jr nz,ps_1
 ld b,a
ps_1:
 ex de,hl
 push bc
 call shl_hl
 push hl
 pop ix
 pop bc
 push hl
 push bc
 push iy
 pop hl
 call shl_hl
 ld (SAVED_COUNT),hl
 pop bc
 ld a,c
 add a,a
 ld c,a
 ld b,0
 push hl
 ld hl,VRAM_ADDR_TABLE
 add hl,bc
 ld e,(hl)
 inc hl
 ld d,(hl)
 pop bc              ; the bytes
 pop hl              ; the offset
 add hl,de
 ex de,hl
 pop hl
 ret
shift_ct:
 db 2,3,0,3,3
shl_hl:              ; HL <<= B
 inc b
 jr sh_2
sh_1:
 add hl,hl
sh_2:
 djnz sh_1
 ret
; ---- the P entries: the parameters after the CALL, as addresses ----
; BC = what they are: where they go (most to PARAM_AREA), how many, then
; for each 1 or 2 (bytes of the value at that address) or 0 (the
; address itself, 2 bytes). They go there one after the other; the
; return is after them. An address of 0000h: the next word says where
; the address is.
get_params:
 ld hl,2
 add hl,sp
 push hl
 ld e,(hl)
 inc hl
 ld d,(hl)
 ld a,(bc)
 ld l,a
 inc bc
 ld a,(bc)
 ld h,a
 inc bc
 ld a,(bc)
 inc bc
gp_1:
 push af
 push hl
 ex de,hl
 ld e,(hl)
 inc hl
 ld d,(hl)
 inc hl
 ld a,d
 or e
 jr nz,gp_4
 ld e,(hl)           ; 0000h: the next word is where the address is
 inc hl
 ld d,(hl)
 inc hl
 ex de,hl
 ld a,(hl)
 inc hl
 ld h,(hl)
 ld l,a
 ex de,hl
gp_4:
 ex (sp),hl
 ld a,(bc)
 inc bc
 or a
 jr nz,gp_2
 ld (hl),e
 inc hl
 ld (hl),d
 inc hl
 jr gp_3
gp_2:
 push af
 ld a,(de)
 ld (hl),a
 inc de
 inc hl
 pop af
 dec a
 jr nz,gp_2
gp_3:
 pop de
 pop af
 dec a
 jr nz,gp_1
 pop hl
 ld (hl),e
 inc hl
 ld (hl),d
 ret
init_tablep:
 ld bc,pd_init_table
 call get_params
 ld a,(PARAM_AREA)
 ld hl,(PARAM_AREA+1)
 jp init_table
get_vramp:
 ld bc,pd_vram
 call get_params
 call pv_params
 jp get_vram
put_vramp:
 ld bc,pd_vram
 call get_params
 call pv_params
 jp put_vram
pv_params:
 ld a,(PARAM_AREA)
 ld de,(PARAM_AREA+1)
 ld hl,(PARAM_AREA+3)
 ld iy,(PARAM_AREA+5)
 ret
init_spr_orderp:
 ld bc,pd_byte
 call get_params
 ld a,(PARAM_AREA)
 jp init_spr_order
wr_spr_nm_tblp:
 ld bc,pd_byte
 call get_params
 ld a,(PARAM_AREA)
 jp wr_spr_nm_tbl
init_timerp:
 ld bc,pd_two_words
 call get_params
 ld hl,(PARAM_AREA)
 ld de,(PARAM_AREA+2)
 jp init_timer
free_signalp:
 ld bc,pd_free
 call get_params
 ld a,(PARAM_AREA+4)
 jp free_signal
request_signalp:
 ld bc,pd_request
 call get_params
 ld hl,(PARAM_AREA+6)
 ld a,(PARAM_AREA+5)
 jp request_signal
test_signalp:
 ld bc,pd_test
 call get_params
 ld a,(PARAM_AREA+8)
 jp test_signal
write_registerp:
 ld bc,pd_two_bytes
 call get_params
 ld bc,(PARAM_AREA)
 ld a,b
 ld b,c
 ld c,a
 jp write_register
write_vramp:
 ld bc,pd_wvram
 call get_params
 call wv_params
 jp write_vram
read_vramp:
 ld bc,pd_wvram
 call get_params
 call wv_params
 jp read_vram
wv_params:
 ld hl,(PARAM_AREA)
 ld de,(PARAM_AREA+2)
 ld bc,(PARAM_AREA+4)
 ret
sound_initp:
 ld bc,pd_sound_init
 call get_params
 ld a,(PARAM_AREA)
 ld b,a
 ld hl,(PARAM_AREA+1)
 jp sound_init
play_itp:
 ld bc,pd_byte
 call get_params
 ld a,(PARAM_AREA)
 ld b,a
 jp play_it
activatep:
 ld bc,pd_activate
 call get_params
 ld hl,(PARAM_AREA)
 ld a,(PARAM_AREA+2)
 rra
 jp activate
putobjp:
 ld bc,pd_putobj
 call get_params
 ld ix,(PARAM_AREA)
 ld a,(PARAM_AREA+2)
 ld b,a
 jp putobj
init_writerp:
 ld bc,pd_init_writer
 call get_params
 ld a,(PARAM_AREA)
 ld hl,(PARAM_AREA+1)
 jp init_writer
pd_init_table:  dw PARAM_AREA
                db 2, 1,2
pd_vram:        dw PARAM_AREA       ; (the first item in two bytes)
                db 5, 1,1,1,0,2
pd_byte:        dw PARAM_AREA
                db 1, 1
pd_two_words:   dw PARAM_AREA
                db 2, 2,2
pd_request:     dw PARAM_AREA+5     ; (repeating, then the length)
                db 2, 1,2
pd_test:        dw PARAM_AREA+8
                db 1, 1
pd_free:        dw PARAM_AREA+4
                db 1, 1
pd_two_bytes:   dw PARAM_AREA
                db 2, 1,1
pd_wvram:       dw PARAM_AREA
                db 3, 0,2,2
pd_sound_init:  dw PARAM_AREA
                db 2, 1,2
pd_activate:    dw PARAM_AREA       ; (the object, then the carry)
                db 2, 0,1
pd_putobj:      dw PARAM_AREA
                db 2, 2,1
pd_init_writer: dw PARAM_AREA
                db 2, 1,0

; ---- sound: the PSG silent ----
; TURN_OFF_SOUND: the four channels at the lowest volume (A changed)
turn_off_sound:
 ld a,9Fh
 out (PSG),a
 ld a,0BFh
 out (PSG),a
 ld a,0DFh
 out (PSG),a
 ld a,0FFh
 out (PSG),a
 ret
; SOUND_INIT: HL = the list of the song data areas, B = how many areas
; (10 bytes each): all of them free, a 0 after the last, the PSG silent
sound_init:
 ld (SND_LIST),hl
 inc hl
 inc hl
 ld e,(hl)
 inc hl
 ld d,(hl)           ; the first area (entries: the song, its area)
 ex de,hl
 ld de,10
si_1:
 ld (hl),0FFh
 add hl,de
 djnz si_1
 ld (hl),0
 ld hl,dummy_area
 ld (SND_PTRS),hl
 ld (SND_PTRS+2),hl
 ld (SND_PTRS+4),hl
 ld (SND_PTRS+6),hl
 ld a,0FFh
 ld (SAVE_CTRL),a
 jr turn_off_sound


; INIT_SPR_ORDER: the list at SPRITE_ORDER = 0, 1, ... A-1
init_spr_order:
 ld b,a
 ld hl,(SPRITE_ORDER)
 xor a
iso_1:
 ld (hl),a
 inc hl
 inc a
 djnz iso_1
 ret
; WR_SPR_NM_TBL: A sprites to the VRAM's sprite names, from the RAM at
; LOCAL_SPR_TABLE in the order of the list at SPRITE_ORDER
wr_spr_nm_tbl:
 ld b,a
 ld de,(VRAM_ADDR_TABLE)
 call vram_write_at
 ld hl,(SPRITE_ORDER)
 ld de,(LOCAL_SPR_TABLE)
ws_1:
 push bc
 push hl
 ld l,(hl)
 ld h,0
 add hl,hl
 add hl,hl
 add hl,de
 ld bc,4*256+VDP_DATA
 otir
 pop hl
 inc hl
 pop bc
 djnz ws_1
 ret

; ACTIVATE, a mobile object (HL = the status, frame 0 done, IY = the
; graphics): NEW_GEN into the status, nothing kept yet; no generators
; are loaded
act_mob:
 ld de,5
 add hl,de
 ld a,(iy+2)
 ld (hl),a
 inc hl
 ld a,(iy+3)
 ld (hl),a
 ld l,(ix+4)
 ld h,(ix+5)
 bit 7,h
 ret nz
 ld a,h
 cp 40h
 jr nc,am_1
 ex de,hl
 call vram_write_at
 ld a,80h
 out (VDP_DATA),a
 ret
am_1:
 ld (hl),80h
 ret

pm_put3:             ; PUT_FRAME 3x3 (IX, IY kept)
 push ix
 push iy
 ld bc,0303h
 call put_frame
 pop iy
 pop ix
 ret
pm_cell:             ; cell A (0-8) -> A = its kept name, B = its row
 ld b,0
 cp 3
 jr c,pc_1
 inc b
 sub 3
 cp 3
 jr c,pc_1
 inc b
 sub 3
pc_1:
 add a,b
 add a,b
 add a,b
 add a,2
 ld l,(iy+PM_KEPT)
 ld h,(iy+PM_KEPT+1)
 add a,l
 ld l,a
 jr nc,pc_2
 inc h
pc_2:
 ld a,(hl)
 ret
pm_gaddr:            ; DE = generator A of table C (3 or 4), in Graphics
 push hl             ; II in the third of block row B
 ld l,a
 ld h,0
 add hl,hl
 add hl,hl
 add hl,hl
 ld a,(iy+PM_M2)
 or a
 jr z,pg_1
 ld a,(iy+PM_ROW)
 add a,b
 cp 24
 jr nc,pg_1
 rrca
 rrca
 rrca
 and 3
 add a,a
 add a,a
 add a,a
 add a,h
 ld h,a
pg_1:
 ld a,c
 add a,a
 add a,VRAM_ADDR_TABLE&0FFh
 push hl
 ld l,a
 ld h,VRAM_ADDR_TABLE/256
 ld e,(hl)
 inc hl
 ld d,(hl)
 pop hl
 add hl,de
 ex de,hl
 pop hl
 ret
pm_or:               ; the object's dots C into byte A of the cells
 inc c
 dec c
 ret z
 push hl
 push de
 ld e,a
 call wb_at
 bit 0,(iy+PM_MODE)
 jr z,pmo_1
 ld (hl),c
 jr pmo_2
pmo_1:
 ld a,(hl)
 or c
 ld (hl),a
pmo_2:
 ld a,(iy+PM_M2)
 or a
 jr z,pmo_4
 ld a,e
 add a,72
 call wb_at
 ld a,(iy+PM_COLOR)
 bit 1,(iy+PM_MODE)
 jr nz,pmo_3
 ld d,a
 ld a,(hl)
 and 0Fh
 or d
pmo_3:
 ld (hl),a
pmo_4:
 pop de
 pop hl
 ret
wb_at:               ; HL = WORK_BUFFER + A
 ld hl,(WORK_BUFFER)
 add a,l
 ld l,a
 ret nc
 inc h
 ret


; ---- the objects' name-table helpers (fixed addresses) ----
 ds 7E8h-$,0FFh
; PX_TO_PTRN_POS (07E8h): E = the signed pixels DE / 8, kept to -128..127
px_to_ptrn_pos:
 push bc
 ld b,a
 push hl
 ex de,hl
 ld c,3
pp_1:
 sra h
 rr l
 dec c
 jr nz,pp_1
 ld a,l
 rla
 ld a,h
 adc a,0
 jr z,pp_ok
 ld l,7Fh
 bit 7,h
 jr z,pp_ok
 ld l,80h
pp_ok:
 ex de,hl
 pop hl
 ld a,b
 pop bc
 ret
 ds 80Bh-$,0FFh
; PUT_FRAME (080Bh): the names at HL, C wide and B high, to the name
; table at column E, row D (signed), what is off the screen left out
put_frame:
 push bc
 push de
 push hl
 call frame_io
 pop hl
 pop de
 pop bc
 ld a,2
 ret
 ds 898h-$,0FFh
; GET_BKGRND (0898h): the same rectangle from the name table to HL
get_bkgrnd:
 jp get_rect
 ds 8C0h-$,0FFh
; CALC_OFFSET (08C0h): DE = 32 x row D + column E
calc_offset:
 push bc
 ld b,a
 push hl
 ld a,d
 ld l,a
 rla
 sbc a,a
 ld h,a
 add hl,hl
 add hl,hl
 add hl,hl
 add hl,hl
 add hl,hl
 ld a,e
 rla
 sbc a,a
 ld d,a
 add hl,de
 ex de,hl
 pop hl
 ld a,b
 pop bc
 ret

; the colors the logo screen leaves (characters 18h-8Fh)
logo_colors:
 db 0F0h,0F0h,0F0h,0F0h,0F0h,0F0h,0F0h,0F0h,0F0h,0D0h,80h,90h,0B0h,30h,40h
; no cartridge: a message, then nothing
no_cart:
 call turn_off_sound
 ld hl,0
 ld de,4000h
 xor a
 call fill_vram
 call mode_1
 call load_ascii
 ld hl,2000h
 ld de,32
 ld a,0F4h
 call fill_vram
 ld hl,nc_text
 call put_texts
 ld bc,0704h
 call write_register
 ld bc,01C0h
 call write_register
stop_here:
 jr stop_here
nc_text:
 dw 11*32+9
 db "NO CARTRIDGE",0
 dw 0

; ---- text: a list of (VRAM address, characters, 0), 0000h at the end
put_texts:            ; (dw: the place in the name table)
 ld e,(hl)
 inc hl
 ld d,(hl)
 inc hl
 ld a,d
 or e
 ret z
pt_1:
 ld a,(hl)
 or a
 inc hl
 jr z,put_texts
 dec hl
 push de
 push hl
 ld iy,1
 ld a,2
 call put_vram
 pop hl
 pop de
 inc hl
 inc de
 jr pt_1

; GAME_OPT: the screen of the eight game options
game_opt:
 ld hl,0
 ld de,4000h
 xor a
 call fill_vram
 call mode_1
 call load_ascii
 ld hl,go_text
 call put_texts
 ld hl,2000h
 ld de,32
 ld a,0F4h
 call fill_vram
 ld bc,0704h
 call write_register
 ld bc,01C0h
 jp write_register
go_text:
 dw 2*32+6
 db "CHOOSE A GAME OPTION",0
 dw 4*32+6
 db "ON THE KEYPAD:",0
 dw 7*32+6
 db "1  SKILL 1, ONE PLAYER",0
 dw 9*32+6
 db "2  SKILL 2, ONE PLAYER",0
 dw 11*32+6
 db "3  SKILL 3, ONE PLAYER",0
 dw 13*32+6
 db "4  SKILL 4, ONE PLAYER",0
 dw 16*32+6
 db "5  SKILL 1, TWO PLAYERS",0
 dw 18*32+6
 db "6  SKILL 2, TWO PLAYERS",0
 dw 20*32+6
 db "7  SKILL 3, TWO PLAYERS",0
 dw 22*32+6
 db "8  SKILL 4, TWO PLAYERS",0
 dw 0

; ---- the controllers ----
; the strobe to the joystick side, the controller memory (but the two
; bytes that say what to read), the debounce buffer, the spinner
; counts and the segments all 0
controller_init:
 out (STROBE_JOY),a
 ld hl,(CONTROLLER_MAP)
 inc hl
 inc hl
 ld b,10
ci_1:
 ld (hl),0
 inc hl
 djnz ci_1
 ld hl,DBNCE_BUFF
 ld b,S1_C1+1-DBNCE_BUFF
ci_2:
 ld (hl),0
 inc hl
 djnz ci_2
 ret
; CONTROLLER_SCAN: both segments of both controllers, 1 = pressed
controller_scan:
 in a,(CTRL1)
 cpl
 ld (S0_C0),a
 in a,(CTRL2)
 cpl
 ld (S0_C1),a
 out (STROBE_KEYPAD),a
 in a,(CTRL1)
 cpl
 ld (S1_C0),a
 in a,(CTRL2)
 cpl
 ld (S1_C1),a
 out (STROBE_JOY),a
 ret
; DECODER: controller H (0, 1), segment L. Segment 0: L = the joystick,
; H = the left fire (40h), E = the spinner count (then 0). Segment 1:
; L = the key (0-9, 10 *, 11 #, 15 none), H = the right fire (40h).
; (IN A,(n) for each controller, not IN A,(C): the recompiler does those
; in its own code, IN A,(C) by a step of the interpreter; IN A,(n) leaves
; the flags of OR A)
decoder:
 ld a,l
 or a
 jr nz,dc_seg1
 ld a,h
 or a
 in a,(CTRL1)
 jr z,dc_1
 in a,(CTRL2)
dc_1:
 cpl
 ld d,a
 and 0Fh
 ld l,a
 ld a,h
 ld bc,SPIN_SW0_CT
 or a
 jr z,dc_2
 inc bc
dc_2:
 ld a,(bc)
 ld e,a
 xor a
 ld (bc),a
 ld a,d
 and 40h
 ld h,a
 ret
dc_seg1:
 out (STROBE_KEYPAD),a
 ld a,h
 or a
 in a,(CTRL1)
 jr z,dc_3
 in a,(CTRL2)
dc_3:
 cpl
 ld d,a
 out (STROBE_JOY),a
 and 0Fh
 ld c,a
 ld b,0
 ld hl,key_tab
 add hl,bc
 ld l,(hl)
 ld a,d
 and 40h
 ld h,a
 ret
; the keypad's code (inverted) -> the key
key_tab:
 db 15,6,1,3,9,0,10,15,2,11,7,15,5,4,8,15
; UPDATE_SPINNER: bit 4 of segment 1, a step of the spinner; bit 5, its
; direction
update_spinner:
 ld a,(S1_C0)
 ld hl,SPIN_SW0_CT
 call us_1
 ld a,(S1_C1)
 inc hl
us_1:
 bit 4,a
 ret z
 bit 5,a
 jr z,us_2
 inc (hl)
 ret
us_2:
 dec (hl)
 ret
; POLLER: both controllers to the controller memory at CONTROLLER_MAP
; (byte 0 controller 1, byte 1 controller 2: bit 7 read it, bits 0-4
; its left fire, joystick, spinner, right fire, keypad; then 5 bytes
; each: those five). A change is taken when two reads in a row agree.
poller:
 call controller_scan
 ld hl,(CONTROLLER_MAP)
 ld b,(hl)
 inc hl
 inc hl
 push hl
 pop ix
 ld a,(S0_C0)
 ld d,a
 ld a,(S1_C0)
 ld e,a
 ld iy,DBNCE_BUFF
 ld hl,SPIN_SW0_CT
 call poll_one
 ld hl,(CONTROLLER_MAP)
 inc hl
 ld b,(hl)
 ld de,6
 add hl,de
 push hl
 pop ix
 ld a,(S0_C1)
 ld d,a
 ld a,(S1_C1)
 ld e,a
 ld iy,DBNCE_BUFF+10
 ld hl,SPIN_SW1_CT
poll_one:
 bit 7,b
 ret z
 bit 0,b
 jr z,po_2
 ld a,d
 and 40h
 call debounce
 jr nc,po_2
 ld (ix+0),a
po_2:
 inc iy
 inc iy
 bit 1,b
 jr z,po_3
 ld a,d
 and 0Fh
 call debounce
 jr nc,po_3
 ld (ix+1),a
po_3:
 inc iy
 inc iy
 bit 2,b
 jr z,po_4
 ld a,(hl)
 ld (ix+2),a
 ld (hl),0
po_4:
 inc iy
 inc iy
 bit 3,b
 jr z,po_5
 ld a,e
 and 40h
 call debounce
 jr nc,po_5
 ld (ix+3),a
po_5:
 inc iy
 inc iy
 bit 4,b
 ret z
 ld a,e
 and 0Fh
 call debounce
 ret nc
 ld hl,key_tab
 add a,l
 ld l,a
 jr nc,po_6
 inc h
po_6:
 ld a,(hl)
 ld (ix+4),a
 ret
; A = this read; (IY) the last one, (IY+1) 1 when it was taken.
; Carry: take A.
debounce:
 cp (iy+0)
 jr nz,db_new
 bit 0,(iy+1)
 ret nz
 ld (iy+1),1
 scf
 ret
db_new:
 ld (iy+0),a
 ld (iy+1),0
 or a
 ret

; ---- the timers ----
; A table of 3 bytes a timer: flags (80h done, 40h repeating, 20h free,
; 10h the last one, 08h long), then a count of 1-255 and the length; a
; long one-shot: its 16-bit count; a long repeating one: the address of
; 4 bytes (count, length) taken from the data area.
; INIT_TIMER: HL = the table, DE = the data area
init_timer:
 ld (TIMER_TABLE_BASE),hl
 ld (NEXT_TIMER_DATA),de
 ld (hl),30h
 ret
; REQUEST_SIGNAL: a timer of HL frames, repeating if A is not 0;
; A = its number
request_signal:
 ex de,hl
 ld c,a
 ld hl,(TIMER_TABLE_BASE)
 ld b,0
rs_1:
 bit 5,(hl)
 jr nz,rs_free
 bit 4,(hl)
 jr nz,rs_add
 inc hl
 inc hl
 inc hl
 inc b
 jr rs_1
rs_add:
 res 4,(hl)
 inc hl
 inc hl
 inc hl
 inc b
 ld (hl),10h
 jr rs_set
rs_free:
 ld a,(hl)
 and 10h
 ld (hl),a
rs_set:
 ld a,c
 or a
 jr z,rs_2
 set 6,(hl)
rs_2:
 push hl
 ld a,d
 or a
 jr nz,rs_long
 inc hl
 ld (hl),e
 inc hl
 ld (hl),e
 jr rs_end
rs_long:
 set 3,(hl)
 bit 6,(hl)
 inc hl
 jr z,rs_count
 push de
 ld de,(NEXT_TIMER_DATA)
 ld (hl),e
 inc hl
 ld (hl),d
 ex de,hl
 pop de
 ld (hl),e
 inc hl
 ld (hl),d
 inc hl
rs_count:
 ld (hl),e
 inc hl
 ld (hl),d
 inc hl
 ld a,(hl)           ; (a data area: the next free byte)
 pop hl
 push hl
 bit 6,(hl)
 jr z,rs_end
 inc hl
 ld a,(hl)
 inc hl
 ld h,(hl)
 ld l,a
 inc hl
 inc hl
 inc hl
 inc hl
 ld (NEXT_TIMER_DATA),hl
rs_end:
 pop hl
 xor a
 inc a
 ld a,b
 ret
; TIME_MGR: every timer one frame on; at 0 it is done, and a repeating
; one starts again
time_mgr:
 ld hl,(TIMER_TABLE_BASE)
tm_1:
 ld a,(hl)
 bit 5,a
 jr nz,tm_next
 bit 3,a
 jr nz,tm_long
 inc hl
 dec (hl)
 jr nz,tm_2
 dec hl
 set 7,(hl)
 bit 6,(hl)
 inc hl
 jr z,tm_2
 inc hl
 ld a,(hl)
 dec hl
 ld (hl),a
tm_2:
 dec hl
tm_next:
 bit 4,(hl)
 ret nz
 inc hl
 inc hl
 inc hl
 jr tm_1
tm_long:
 push hl
 inc hl
 bit 6,a
 jr z,tm_3
 ld a,(hl)
 inc hl
 ld h,(hl)
 ld l,a
tm_3:
 ld e,(hl)
 inc hl
 ld d,(hl)
 dec de
 ld (hl),d
 dec hl
 ld (hl),e
 ld a,d
 or e
 jr nz,tm_4
 ex (sp),hl
 set 7,(hl)
 bit 6,(hl)
 ex (sp),hl
 jr z,tm_4
 inc hl
 inc hl
 ld e,(hl)
 inc hl
 ld d,(hl)
 dec hl
 dec hl
 ld (hl),d
 dec hl
 ld (hl),e
tm_4:
 pop hl
 jr tm_next
; HL = timer A's entry; carry: there is no timer A
timer_entry:
 ld hl,(TIMER_TABLE_BASE)
 ld de,3
 ld c,a
 ld b,0
 or a
 ret z
te_1:
 bit 4,(hl)
 scf
 ret nz
 add hl,de
 dec c
 jr nz,te_1
 or a
 ret
; TEST_SIGNAL: A = 1 if timer A is done (then it is not; a one-shot one
; is free), else 0
test_signal:
 call timer_entry
 jr c,ts_no
 bit 5,(hl)
 jr nz,ts_no
 bit 7,(hl)
 jr z,ts_no
 res 7,(hl)
 bit 6,(hl)
 jr nz,ts_yes
 set 5,(hl)
ts_yes:
 xor a
 inc a
 ret
ts_no:
 xor a
 ret
; FREE_SIGNAL: timer A free; a long repeating one gives its 4 bytes back
; (the data after them moved down)
free_signal:
 call timer_entry
 ret c
 bit 5,(hl)          ; (free already: its bytes were given back then)
 ret nz
 set 5,(hl)
 ld a,(hl)
 and 48h
 cp 48h
 ret nz
 inc hl
 ld e,(hl)
 inc hl
 ld d,(hl)           ; DE = its bytes
 ld hl,(NEXT_TIMER_DATA)
 or a
 sbc hl,de
 ld bc,-4
 add hl,bc           ; (the bytes after its 4)
 ld b,h
 ld c,l
 ld h,d
 ld l,e
 inc hl
 inc hl
 inc hl
 inc hl
 push de
 ld a,b
 or c
 jr z,fs_1
 ldir
fs_1:
 ld hl,(NEXT_TIMER_DATA)
 ld bc,-4
 add hl,bc
 ld (NEXT_TIMER_DATA),hl
 pop de
 ld hl,(TIMER_TABLE_BASE)
fs_2:
 ld a,(hl)
 and 68h
 cp 48h
 jr nz,fs_3
 inc hl
 push hl
 ld a,(hl)
 inc hl
 ld h,(hl)
 ld l,a
 or a
 sbc hl,de
 jr z,fs_4
 jr c,fs_4
 add hl,de
 ld bc,-4
 add hl,bc
 ld b,h
 ld c,l
 pop hl
 ld (hl),c
 inc hl
 ld (hl),b
 dec hl
 push hl
fs_4:
 pop hl
 dec hl
fs_3:
 bit 4,(hl)
 ret nz
 inc hl
 inc hl
 inc hl
 jr fs_2

; ---- the objects ----
; An object (ROM or RAM): dw its graphics, dw its status, then by type:
;   semi-mobile (0): dw where its background is kept (RAM 4000h-7FFFh,
;     VRAM below 4000h, 8000h and up: not kept)
;   sprite (2: 8x8, 3: 16x16): db the sprite's number
;   complex (4): dw each of its parts (objects)
; The status (RAM): the frame, X and Y (16 bits, signed), then (set by
; ACTIVATE) the generator after the object's.
; The graphics: the type in bits 3-0 of the first byte, then
;   semi-mobile: db the first generator, how many; dw the patterns (their
;     colors after them: one a generator, in Graphics I one each group of
;     8 from the first's to the last's); dw each frame (width, height, the
;     names row by row)
;   sprite: db the first generator; dw the patterns; db how many (8 bytes
;     each); dw the frames (each: color, the generator after the first)
;   complex (bits 7-4: how many parts): for each frame dw the parts'
;     frames (a byte each), dw their offsets (X, Y: added, unsigned)
; A mobile object (type 1, from the programmer's guide): the object has
; a fourth field, db FIRST_GEN_NAME (18 generators from there: two sets
; of 9); the graphics: type, db how many generators, dw NEW_GEN (where
; more are made), dw the generators, dw each frame (the generators of
; the four quarters: top left, bottom left, top right, bottom right,
; then the color in bits 7-4); the status: frame (bit 7: the set in
; use), X, Y, dw the next free NEW_GEN; the kept background: column,
; row, the 9 names (RAM, VRAM, or none at 8000h and up).

; ACTIVATE: HL = the object: its frame 0 (and the frames of a complex
; one's parts), its background none yet; with carry its patterns (and
; colors) to the VRAM too
activate:
 push ix
 push iy
 push hl
 pop ix
 sbc a,a
 ld b,a
 call act_obj
 pop iy
 pop ix
 ret
act_obj:             ; IX = the object, B = 0 or FFh (the graphics too)
 ld l,(ix+0)
 ld h,(ix+1)
 push hl
 pop iy              ; IY = its graphics
 ld l,(ix+2)
 ld h,(ix+3)         ; HL = its status
 ld (hl),0
 ld a,(iy+0)
 and 0Fh
 cp 4
 jr z,act_cx
 cp 1
 jp z,act_mob
 jr c,act_semi
 ld a,(iy+4)         ; a sprite
 call act_next
 bit 7,b
 ret z
 ld e,(iy+1)
 ld d,0
 ld a,1
 call tbl_gen
 ld l,(iy+4)
 ld h,0
 add hl,hl
 add hl,hl
 add hl,hl
 ld b,h
 ld c,l
 ld l,(iy+2)
 ld h,(iy+3)
 jp write_vram
act_next:            ; status + 5 = the first generator + A (HL kept)
 add a,(iy+1)
 push hl
 ld de,5
 add hl,de
 ld (hl),a
 pop hl
 ret
act_cx:              ; a complex object: each part
 ld a,(iy+0)
 rrca
 rrca
 rrca
 rrca
 and 0Fh
 ret z
 ld c,a
acx_1:
 push bc
 push ix
 ld l,(ix+4)
 ld h,(ix+5)
 push hl
 pop ix
 call act_obj
 pop ix
 pop bc
 inc ix
 inc ix
 dec c
 jr nz,acx_1
 ret
act_semi:
 ld a,(iy+2)
 call act_next
 ld l,(ix+4)         ; nothing kept yet: 80h
 ld h,(ix+5)
 bit 7,h
 jr nz,asm_1
 ld a,h
 cp 40h
 jr nc,asm_ram
 ex de,hl
 call vram_write_at
 ld a,80h
 out (VDP_DATA),a
 jr asm_1
asm_ram:
 ld (hl),80h
asm_1:
 bit 7,b
 ret z
 ld l,(iy+2)
 ld h,0
 add hl,hl
 add hl,hl
 add hl,hl
 ld b,h
 ld c,l              ; BC = the patterns' bytes
 ld e,(iy+1)
 ld d,0
 ld a,3
 call tbl_gen        ; DE = the first's
 ld l,(iy+3)
 ld h,(iy+4)
 push hl
 add hl,bc
 ex (sp),hl          ; (the colors after the patterns)
 ld a,(VDP_MODE_WORD)
 and 2
 jr nz,asm_m2
 call write_vram
 ld a,(iy+1)         ; Graphics I: the color of each group of 8 from
 sra a               ; the first's (shifted with its sign, as seen) to
 sra a               ; the last's
 sra a
 ld e,a
 ld l,(iy+1)
 ld h,0
 ld c,(iy+2)
 ld b,h
 add hl,bc
 dec hl
 srl h
 rr l
 srl h
 rr l
 srl h
 rr l
 ld a,l
 sub e
 inc a
 ld c,a
 ld b,0
 ld d,b
 ld hl,(VRAM_ADDR_TABLE+8)
 add hl,de
 ex de,hl
 pop hl
 jp write_vram
asm_m2:              ; Graphics II: in all three thirds, a color a
 call wr3            ; generator (8 bytes of it)
 ld e,(iy+1)
 ld d,0
 ld a,4
 call tbl_gen
 pop hl
 ld b,(iy+2)
asm_2:
 push bc
 ld a,(hl)
 inc hl
 push hl
 ld hl,(WORK_BUFFER)
 ld b,8
asm_3:
 ld (hl),a
 inc hl
 djnz asm_3
 ld hl,(WORK_BUFFER)
 ld bc,8
 call wr3
 ld hl,8-1800h
 add hl,de
 ex de,hl
 pop hl
 pop bc
 djnz asm_2
 ret
wr3:                 ; BC bytes from HL to DE, DE+800h and DE+1000h
 call wr3_1          ; (DE + 1800h after; BC and HL kept)
 call wr3_1
wr3_1:
 push hl
 push de
 push bc
 call write_vram
 pop bc
 pop hl
 ld de,800h
 add hl,de
 ex de,hl
 pop hl
 ret
tbl_gen:             ; DE = where generator DE (8 bytes) of table A is
 push hl
 ex de,hl
 add hl,hl
 add hl,hl
 add hl,hl
 ex de,hl
 add a,a
 ld hl,VRAM_ADDR_TABLE
 add a,l
 ld l,a
 ld a,(hl)
 inc hl
 ld h,(hl)
 ld l,a
 add hl,de
 ex de,hl
 pop hl
 ret

; PUTOBJ: IX = the object, B = a parameter (passed to a complex object's
; parts): the object on the screen in its frame at X, Y. With
; DEFER_WRITES set it goes to the write queue instead (WRITER puts it).
putobj:
 ld a,(DEFER_WRITES)
 or a
 jr nz,po_defer
 push ix
 push iy
 call put_obj
 pop iy
 pop ix
 ret
po_defer:            ; (the object and B; a full queue: the oldest lost)
 ld hl,(Q_IN_ADDR)
 push ix
 pop de
 ld (hl),e
 inc hl
 ld (hl),d
 inc hl
 ld (hl),b
 inc hl
 ld a,(Q_IN)
 call q_next
 ld (Q_IN),a
 ld (Q_IN_ADDR),hl
 ret
q_next:              ; A = index + 1, or 0 and HL = the start after the last
 inc a
 ld c,a
 ld a,(Q_SIZE)
 cp c
 ld a,c
 ret nz
 xor a
 ld hl,(Q_BASE)
 ret
; INIT_WRITER: the write queue at HL, A entries (3 bytes each), empty
init_writer:
 ld (Q_SIZE),a
 xor a
 ld (Q_IN),a
 ld (Q_OUT),a
 ld (Q_IN_ADDR),hl
 ld (Q_OUT_ADDR),hl
 ld (Q_BASE),hl
 ret
; WRITER: the objects in the write queue on the screen, oldest first
writer:
 push ix
 push iy
wr_1:
 ld a,(Q_OUT)
 ld hl,Q_IN
 cp (hl)
 jr z,wr_2
 ld hl,(Q_OUT_ADDR)
 ld e,(hl)
 inc hl
 ld d,(hl)
 inc hl
 ld b,(hl)
 inc hl
 call q_next
 ld (Q_OUT),a
 ld (Q_OUT_ADDR),hl
 push de
 pop ix
 call put_obj
 jr wr_1
wr_2:
 pop iy
 pop ix
 ret

put_obj:             ; IX = the object, B = the parameter (IX, IY changed)
 ld l,(ix+0)
 ld h,(ix+1)
 push hl
 pop iy
 ld l,(ix+2)
 ld h,(ix+3)
 ld a,(iy+0)
 and 0Fh
 jp z,put_semi
 cp 4
 jp z,put_cx
 cp 2
 jp c,put_mob
; a sprite: its entry (Y, X, name, color) in WORK_BUFFER, then to the
; sprite names (to LOCAL_SPR_TABLE with MUX_SPRITES). Seen from 31 (8x8:
; 7) pixels off the top or the left to 255; further left the early clock
; (X + 32: the VDP's shift, whatever the size). Not seen: the entry from the VRAM with X 0, color 80h.
put_spr:
 ld b,8
 cp 3
 jr nz,psp_0
 ld b,32
psp_0:
 ld c,(hl)           ; the frame
 inc hl
 ld e,(hl)
 inc hl
 ld d,(hl)           ; DE = X
 inc hl
 ld a,(hl)
 inc hl
 ld h,(hl)
 ld l,a              ; HL = Y
 ld a,h
 or a
 jr z,psp_1
 inc a
 jr nz,psp_hide
 ld a,l
 add a,b
 jr nc,psp_hide
 jr z,psp_hide
psp_1:
 ld a,l
 ld hl,(WORK_BUFFER)
 ld (hl),a
 inc hl
 ld a,d
 or a
 jr z,psp_2
 inc a
 jr nz,psp_hide
 ld a,e
 add a,b
 jr nc,psp_hide
 jr z,psp_hide
 ld a,e
 add a,32            ; (the early clock: 32 pixels, 8x8 or not)
 ld (hl),a
 ld b,80h
 jr psp_3
psp_2:
 ld (hl),e
 ld b,0
psp_3:
 inc hl
 push hl
 ld l,c
 ld h,0
 add hl,hl
 ld e,(iy+5)
 ld d,(iy+6)
 add hl,de
 ld a,(hl)           ; the color
 or b
 ld c,a
 inc hl
 ld a,(hl)
 add a,(iy+1)        ; the name
 pop hl
 ld (hl),a
 inc hl
 ld (hl),c
 ld e,(ix+4)
 ld d,0
 ld a,(MUX_SPRITES)  ; (to LOCAL_SPR_TABLE: copied, SAVED_COUNT left)
 or a
 jr z,psp_w
 ld hl,(LOCAL_SPR_TABLE)
 add hl,de
 add hl,de
 add hl,de
 add hl,de
 ex de,hl
 ld hl,(WORK_BUFFER)
 ld bc,4
 ldir
 ret
psp_hide:
 ld e,(ix+4)
 ld d,0
 push de
 ld hl,(WORK_BUFFER)
 push hl
 ld iy,1
 xor a
 call get_vram
 pop hl
 inc hl
 ld (hl),0
 inc hl
 inc hl
 ld (hl),80h
 pop de
psp_w:
 ld hl,(WORK_BUFFER)
 ld iy,1
 xor a
 jp put_vram
; semi-mobile: the frame's names at X / 8, Y / 8 (PUT_FRAME). Where the
; background is kept: first what was kept goes back (if anything: 80h
; first is nothing), then the new rectangle is kept: column, row, width,
; height, the names. In the VRAM through WORK_BUFFER, and of that only
; the width doubled for each row after the first is written, as seen.
put_semi:
 ld a,(hl)           ; the frame
 inc hl
 ld e,(hl)
 inc hl
 ld d,(hl)
 inc hl
 call px_to_ptrn_pos
 ld c,e
 ld e,(hl)
 inc hl
 ld d,(hl)
 call px_to_ptrn_pos
 ld d,e
 ld e,c
 push de             ; row, column
 ld l,a
 ld h,0
 add hl,hl
 push iy
 pop de
 add hl,de
 ld de,5
 add hl,de
 ld a,(hl)
 inc hl
 ld h,(hl)
 ld l,a
 pop de
 ld c,(hl)
 inc hl
 ld b,(hl)
 inc hl              ; HL = the names, C wide, B high, at E, D
 push hl
 push de
 push bc
 ld l,(ix+4)
 ld h,(ix+5)
 bit 7,h
 jr nz,psm_2
 ld a,h
 cp 40h
 jr c,psm_vram
 ld a,(hl)
 cp 80h
 jr z,psm_1
 push hl
 ld e,(hl)
 inc hl
 ld d,(hl)
 inc hl
 ld c,(hl)
 inc hl
 ld b,(hl)
 inc hl
 call put_frame
 pop hl
psm_1:
 pop bc
 pop de
 push de
 push bc
 ld (hl),e
 inc hl
 ld (hl),d
 inc hl
 ld (hl),c
 inc hl
 ld (hl),b
 inc hl
 call get_bkgrnd
psm_2:
 pop bc
 pop de
 pop hl
 jp put_frame
psm_vram:
 push hl
 call sv_back
 pop hl
 pop bc
 pop de
 push de
 push bc
 push hl
 ld hl,(WORK_BUFFER)
 ld (hl),e
 inc hl
 ld (hl),d
 inc hl
 ld (hl),c
 inc hl
 ld (hl),b
 inc hl
 push bc
 call get_bkgrnd
 pop bc
 ld l,c
 ld h,0
 dec b
 jr z,psm_4
psm_3:
 add hl,hl
 djnz psm_3
psm_4:
 ld b,h
 ld c,l
 pop de
 ld hl,(WORK_BUFFER)
 call write_vram
 jr psm_2
sv_back:             ; what was kept in the VRAM at HL back on the screen
 push hl
 ex de,hl
 ld hl,(WORK_BUFFER)
 ld bc,4
 call read_vram
 pop de
 ld ix,(WORK_BUFFER)
 ld a,(ix+0)
 cp 80h
 ret z
 ld c,(ix+2)
 ld b,(ix+3)
 ld hl,0
 ld a,b
 or a
 jr z,svb_2
 push de
 ld e,c
 ld d,h
svb_1:
 add hl,de
 dec a
 jr nz,svb_1
 pop de
svb_2:
 push bc
 ld b,h
 ld c,l
 ld hl,4
 add hl,de
 ex de,hl
 ld hl,(WORK_BUFFER)
 inc hl
 inc hl
 inc hl
 inc hl
 push hl
 call read_vram
 pop hl
 pop bc
 ld e,(ix+0)
 ld d,(ix+1)
 jp put_frame
; complex: each part at its frame and at X, Y plus its offsets, then
; put with the same parameter
put_cx:              ; HL = the status, IY = the graphics, B = the parameter
 ld a,(iy+0)
 rrca
 rrca
 rrca
 rrca
 and 0Fh
 ret z
 ld c,a
 push hl             ; (the status, under the loop's)
 ld l,(hl)
 ld h,0
 add hl,hl
 add hl,hl
 push iy
 pop de
 inc de
 add hl,de
 ld e,(hl)
 inc hl
 ld d,(hl)           ; DE = the parts' frames
 inc hl
 ld a,(hl)
 inc hl
 ld h,(hl)
 ld l,a
 push hl
 pop iy              ; IY = their offsets
pcx_1:
 push bc
 push de
 push ix
 ld l,(ix+4)
 ld h,(ix+5)
 push hl
 pop ix              ; IX = the part
 ld l,(ix+2)
 ld h,(ix+3)
 ld a,(de)
 ld (hl),a           ; its frame
 inc hl
 ex de,hl
 ld hl,6
 add hl,sp
 ld a,(hl)
 inc hl
 ld h,(hl)
 ld l,a
 inc hl              ; HL = the complex object's X
 ld a,(hl)
 add a,(iy+0)
 ld (de),a
 inc hl
 inc de
 ld a,(hl)
 adc a,0
 ld (de),a
 inc hl
 inc de
 ld a,(hl)
 add a,(iy+1)
 ld (de),a
 inc hl
 inc de
 ld a,(hl)
 adc a,0
 ld (de),a
 ld hl,5
 add hl,sp
 ld b,(hl)
 push iy
 call put_obj
 pop iy
 pop ix
 pop de
 pop bc
 inc de
 inc iy
 inc iy
 inc ix
 inc ix
 dec c
 jr nz,pcx_1
 pop hl
 ret

; ---- the generator transforms ----
; A = the table (1 sprite patterns, 3 patterns), DE = the first source
; generator, HL = the first new one, BC = how many. Each: the source to
; WORK_BUFFER, the result after it (8 bytes; ENLARGE: 32, four new
; generators each, the 16x16 sprite order). In Graphics II the patterns'
; colors go along: REFLECT_VERTICAL and ROTATE_90 copy them,
; ENLARGE doubles their rows, REFLECT_HORIZONTAL turns them over in
; WORK_BUFFER but copies them as they were (as seen).
; REFLECT_VERTICAL: left and right swapped
reflect_vertical:
 push ix
 ld ix,tf_mirror
 jr transform
; REFLECT_HORIZONTAL: top and bottom swapped
reflect_horizontal:
 push ix
 ld ix,tf_flip
 jr transform
; ROTATE_90: a quarter turn clockwise
rotate_90:
 push ix
 ld ix,tf_rotate
 jr transform
; ENLARGE: twice as big
enlarge:
 push ix
 ld ix,tf_enlarge
transform:
 push iy
 push bc             ; IY+8: the step of the new ones (IY+9: the table now)
 push bc             ; IY+6: how many left
 push hl             ; IY+4: the new one
 push de             ; IY+2: the source
 ld c,a
 push bc             ; IY+0: the table
 ld iy,0
 add iy,sp
tf_1:
 ld a,(iy+6)
 or (iy+7)
 jr z,tf_end
 ld b,(iy+0)
 call tf_one
 srl b
 rr c
 srl b
 rr c
 srl b
 rr c
 ld (iy+8),c
 ld a,(iy+0)
 cp 3
 jr nz,tf_2
 ld a,(VDP_MODE_WORD)
 and 2
 jr z,tf_2
 ld b,4
 call tf_one
tf_2:
 ld l,(iy+2)
 ld h,(iy+3)
 inc hl
 ld (iy+2),l
 ld (iy+3),h
 ld l,(iy+4)
 ld h,(iy+5)
 ld e,(iy+8)
 ld d,0
 add hl,de
 ld (iy+4),l
 ld (iy+5),h
 ld l,(iy+6)
 ld h,(iy+7)
 dec hl
 ld (iy+6),l
 ld (iy+7),h
 jr tf_1
tf_end:
 ld hl,10
 add hl,sp
 ld sp,hl
 pop iy
 pop ix
 ret
tf_one:              ; table B (4: the colors) -> BC = the bytes
 ld (iy+9),b
 ld a,b
 ld e,(iy+2)
 ld d,(iy+3)
 ld hl,(WORK_BUFFER)
 push ix
 push iy
 ld iy,1
 call get_vram
 pop iy
 pop ix
 ld a,(iy+9)
 cp 4
 ld a,0
 jr nz,tf_o1
 inc a
tf_o1:
 ld hl,(WORK_BUFFER)
 call tf_call
 push bc
 push ix
 push iy
 ld a,(iy+9)
 ld e,(iy+4)
 ld d,(iy+5)
 srl b               ; (8 bytes an item)
 rr c
 srl b
 rr c
 srl b
 rr c
 push bc
 pop iy
 call put_vram
 pop iy
 pop ix
 pop bc
 ret
tf_call:
 jp (ix)
; the transforms: HL = WORK_BUFFER (the source), A = 0 patterns, 1
; colors -> HL = what to write, BC = its bytes
tf_mirror:
 or a
 jr nz,tf_same
 push hl
 ld de,8
 add hl,de
 ex de,hl
 pop hl
 push hl
 ld b,8
tfm_1:
 ld a,(hl)
 ld c,8
tfm_2:
 rra
 ex de,hl
 rl (hl)
 ex de,hl
 dec c
 jr nz,tfm_2
 inc hl
 inc de
 djnz tfm_1
 pop hl
tf_8:
 ld de,8
 add hl,de
tf_same:
 ld bc,8
 ret
tf_flip:
 ld c,a
 push hl
 ld de,15
 add hl,de
 ex de,hl
 pop hl
 push hl
 ld b,8
tff_1:
 ld a,(hl)
 ld (de),a
 inc hl
 dec de
 djnz tff_1
 pop hl
 ld a,c
 or a
 jr nz,tf_same
 jr tf_8
tf_rotate:
 or a
 jr nz,tf_same
 push hl
 ld de,8
 add hl,de
 ex de,hl            ; DE = the result
 pop hl
 push hl
 ld c,8
tfr_1:               ; a new row: the next column, bottom row first
 push hl
 push de
 ld de,7
 add hl,de
 pop de
 ld b,8
tfr_2:
 sla (hl)
 rla
 dec hl
 djnz tfr_2
 ld (de),a
 inc de
 pop hl
 dec c
 jr nz,tfr_1
 pop hl
 jr tf_8
tf_enlarge:
 ld c,a
 push hl
 ld de,8
 add hl,de
 ex de,hl
 pop hl
 push hl
 call tfe_half       ; the left half (top, then bottom)
 pop hl
 push hl
 set 1,c
 call tfe_half       ; the right half
 pop hl
 ld de,8
 add hl,de
 ld bc,32
 ret
tfe_half:            ; each of the 8 rows at HL twice to DE (patterns: a
 ld b,8              ; half of it, each dot twice)
tfe_1:
 ld a,(hl)
 inc hl
 bit 0,c
 jr nz,tfe_3
 bit 1,c
 jr nz,tfe_2
 rrca
 rrca
 rrca
 rrca
tfe_2:
 and 0Fh
 push hl
 ld hl,tfe_dots
 add a,l
 ld l,a
 jr nc,tfe_4
 inc h
tfe_4:
 ld a,(hl)
 pop hl
tfe_3:
 ld (de),a
 inc de
 ld (de),a
 inc de
 djnz tfe_1
 ret
tfe_dots:
 db 00h,03h,0Ch,0Fh,30h,33h,3Ch,3Fh,0C0h,0C3h,0CCh,0CFh,0F0h,0F3h,0FCh,0FFh

; the rectangle of PUT_FRAME (what is off the screen left out; a height
; of 0 is 256 rows)
frame_io:
fr_row:
 push bc
 push de
 push hl
 ld a,d
 cp 24
 jr nc,fr_skip       ; (rows 24-255: off the screen, and -128..-1)
 ld a,e
 ld b,c              ; B = the width left
fr_x:
 bit 7,a
 jr z,fr_x1
 inc a
 inc hl
 djnz fr_x
 jr fr_skip
fr_x1:
 ld e,a
 cp 32
 jr nc,fr_skip
 ld a,32
 sub e
 cp b
 jr nc,fr_x2
 ld b,a
fr_x2:
 call calc_offset
 ld c,b
 ld b,0
 push bc
 pop iy
 ld a,2
 call put_vram
fr_skip:
 pop hl
 pop de
 pop bc
 ld a,l
 add a,c
 ld l,a
 jr nc,fr_1
 inc h
fr_1:
 inc d
 djnz fr_row
fr_end:
 ld e,c
 ld d,0
 ret

; ---- the sound engine ----
; A song: notes for one channel (bits 7-6 of each first byte: 00 noise,
; 01-11 tone 1-3), each song with its 10-byte data area in RAM:
;   0  channel (7-6) and song number (5-0); FFh free, 3Eh an effect
;   1-2 the next note; 3-4 the frequency (10 bits) under the attenuation
;   (bits 7-4 of byte 4; the noise's control in bits 3-0); 5 the length
;   (a frequency sweep: its steps); 6 frequency sweep: reload (7-4) and
;   counter (3-0); 7 its step (signed); 8 attenuation sweep: step (7-4)
;   and steps left (3-0); 9 its reload and counter
; Notes: 1zzzzz rest (z frames); 0001r000 end (r: again from the start);
; type 0 (4 bytes: frequency, attenuation, length), 1 (6: frequency
; sweep: + steps, counters, step), 2 (6: attenuation sweep: + length,
; step and steps, counters; on the noise 5 bytes, no frequency), 3 (8:
; both), 4 (3: a routine of the game's).
; The counters and steps count down before use: 0 is 16 (the length:
; 256).

; IX = an area: its next note (and on)
next_note:
 ld l,(ix+1)
 ld h,(ix+2)
; IX = an area, HL = a note: the note into the area
load_note:
 ld a,(hl)
 ld b,a              ; B = the note's first byte
 and 30h
 cp 10h
 jp z,ln_end
 ld a,b              ; (the channel: the note's)
 and 0C0h
 ld c,a
 ld a,(ix+0)
 and 3Fh
 or c
 ld (ix+0),a
 ld a,b
 bit 5,a
 jp nz,ln_rest
 inc hl
 and 0Fh
 jr z,ln_t0
 dec a
 jr z,ln_t1
 dec a
 jr z,ln_t2
 dec a
 jr z,ln_t3
 dec a
 jp z,ln_fx
ln_t0:               ; (and 5-15)
 call ln_fal
 xor a
 ld (ix+7),a
 ld (ix+8),a
 jr ln_done
ln_t1:
 call ln_fal
 ld a,(hl)
 ld (ix+6),a
 inc hl
 ld a,(hl)
 ld (ix+7),a
 inc hl
 ld (ix+8),0
 jr ln_done
ln_t2:
 ld a,c
 or a
 jr nz,ln_t2t
 ld (ix+3),b         ; (the noise: no frequency; its first byte there)
 ld a,(hl)
 ld (ix+4),a
 inc hl
 ld a,(hl)
 ld (ix+5),a
 inc hl
 jr ln_t2a
ln_t2t:
 call ln_fal
ln_t2a:
 ld a,(hl)
 ld (ix+8),a
 inc hl
 ld a,(hl)
 ld (ix+9),a
 inc hl
 ld (ix+7),0
 jr ln_done
ln_t3:
 call ln_fal
 ld b,4
 push ix
 pop de
 inc de
 inc de
 inc de
 inc de
 inc de
 inc de
ln_t3a:
 ld a,(hl)
 ld (de),a
 inc hl
 inc de
 djnz ln_t3a
 jr ln_done
ln_rest:
 and 1Fh
 ld (ix+5),a
 ld (ix+4),0F0h
 xor a
 ld (ix+7),a
 ld (ix+8),a
 inc hl
ln_done:
 ld (ix+1),l
 ld (ix+2),h
 ret
ln_end:
 bit 3,b
 jr nz,ln_again
 ld (ix+0),0FFh
 ret
ln_again:            ; the song's first note again
 ld a,(ix+0)
 and 3Fh
 call song_entry
 jp load_note
; an effect: a routine of the game's. Its first 7 bytes are called once
; (A = the song's number, B = the note's first byte, C = 4, HL = the note
; after it, IX = the area: it keeps A and HL), then the routine + 7 at
; once and on each frame (IX = the area), the area playing what it puts
; there. It goes on until the area is given to another song (or the
; routine calls LEAVE_EFFECT).
ln_fx:
 ld e,(hl)
 inc hl
 ld d,(hl)
 inc hl
 ld (ix+1),e
 ld (ix+2),d
 ld a,(ix+0)
 ld (ix+0),0FFh      ; (while it starts)
 push af
 and 3Fh
 ld c,4
 push ix
 call call_de
 pop ix
 push ix
 call fx_frame
 pop ix
 pop af
 or 3Fh
 dec a               ; (the channel, 3Eh)
 ld (ix+0),a
 ret
; the effect's routine + 7, IX = the area
fx_frame:
 ld l,(ix+1)
 ld h,(ix+2)
 ld de,7
 add hl,de
 jp (hl)
call_de:
 push de
 ret
; frequency, attenuation, length: 3 bytes from HL to the area
ln_fal:
 ld a,(hl)
 ld (ix+3),a
 inc hl
 ld a,(hl)
 ld (ix+4),a
 inc hl
 ld a,(hl)
 ld (ix+5),a
 inc hl
 ret
; A = a song number: HL = its first note, IX = its area
song_entry:
 dec a
 add a,a
 add a,a
 ld e,a
 ld d,0
 ld hl,(SND_LIST)
 add hl,de
 ld e,(hl)
 inc hl
 ld d,(hl)
 inc hl
 ld a,(hl)
 inc hl
 ld h,(hl)
 ld l,a
 push hl
 pop ix
 ex de,hl
 ret

; FREQ_SWEEP: IX = an area: the length, or one turn of its frequency
; sweep. Z: the note is over.
freq_sweep:
 ld a,(ix+7)
 or a
 jr nz,fq_1
fq_len:              ; (the last frame: the length stays 1)
 ld a,(ix+5)
 dec a
 ret z
 ld (ix+5),a
 ret
fq_1:
 push ix
 pop hl
 ld de,6
 add hl,de
 call declsn
 ret nz
 call msntolsn
 call fq_len
 ret z
 ld a,(ix+4)
 and 0F0h
 push af             ; (the attenuation: a step below 0 borrowed from it)
 ld a,(ix+7)
 dec hl
 dec hl
 dec hl              ; (the frequency)
 call add816
 pop af
 xor (ix+4)
 and 0F0h
 xor (ix+4)          ; (its attenuation, the new frequency's bits)
 and 0F3h            ; (10 bits)
 ld (ix+4),a
 or 1                ; (NZ)
 ret
; ATN_SWEEP: IX = an area: one turn of its attenuation sweep
atn_sweep:
 ld a,(ix+8)
 or a
 ret z
 push ix
 pop hl
 ld de,9
 add hl,de
 call declsn
 ret nz
 call msntolsn
 dec hl
 call declsn
 jr nz,as_1
 ld (hl),0
 ret
as_1:
 ld a,(hl)
 and 0F0h
 add a,(ix+4)
 ld (ix+4),a
 ret
; LEAVE_EFFECT: IX = the area, B = the song number, HL = the next note:
; the song goes on from there (as documented; no game tried calls it)
leave_effect:
 ld a,(ix+0)
 and 0C0h
 or b
 ld (ix+0),a
 ld (ix+1),l
 ld (ix+2),h
 ret

; PLAY_IT: song B from its first note (nothing if it plays already)
play_it:
 ld a,b
 push bc
 call song_entry
 pop bc
 ld a,(ix+0)
 and 3Fh
 cp b
 ret z
 ld a,(hl)
 and 0C0h
 or b
 ld (ix+0),a
 call load_note
 jr sound_ptrs
; SOUND_MAN: each frame, after PLAY_SONGS: every song a frame on
sound_man:
 call first_area
sm_1:
 ld a,(ix+0)
 or a
 jr z,sound_ptrs
 cp 0FFh
 jr z,sm_next
 and 3Fh
 cp 3Eh
 jr nz,sm_2
 push ix
 call fx_frame
 pop ix
 jr sm_next
sm_2:
 call atn_sweep
 call freq_sweep
 jr nz,sm_next
 call next_note
sm_next:
 ld de,10
 add ix,de
 jr sm_1
; each channel to its playing area of the highest address, or to the
; area that says nothing plays
sound_ptrs:
 ld hl,dummy_area
 ld (SND_PTRS),hl
 ld (SND_PTRS+2),hl
 ld (SND_PTRS+4),hl
 ld (SND_PTRS+6),hl
 call first_area
sp_1:
 ld a,(ix+0)
 or a
 ret z
 cp 0FFh
 jr z,sp_2
 and 0C0h
 rlca
 rlca
 rlca
 ld e,a
 ld d,0
 ld hl,SND_PTRS
 add hl,de
 push ix
 pop de
 ld (hl),e
 inc hl
 ld (hl),d
sp_2:
 ld de,10
 add ix,de
 jr sp_1
; IX = the first area (the first song's)
first_area:
 ld hl,(SND_LIST)
 inc hl
 inc hl
 ld a,(hl)
 inc hl
 ld h,(hl)
 ld l,a
 push hl
 pop ix
 ret
; PLAY_SONGS: each frame, before SOUND_MAN: the four channels to the
; PSG (tone 1-3: attenuation, frequency; noise: attenuation, its
; control when it changed)
play_songs:
 ld ix,(SND_PTRS+2)
 ld c,90h
 call ps_tone
 ld ix,(SND_PTRS+4)
 ld c,0B0h
 call ps_tone
 ld ix,(SND_PTRS+6)
 ld c,0D0h
 call ps_tone
 ld ix,(SND_PTRS)
 ld c,0F0h
 ld a,(ix+0)
 cp 0FFh
 jr nz,ps_n1
 ld a,0FFh
 out (PSG),a
 ret
ps_n1:
 call ps_atn
 ld a,(ix+4)
 and 0Fh
 ld hl,SAVE_CTRL
 cp (hl)
 ret z
 ld (hl),a
 or 0E0h
 out (PSG),a
 ret
ps_tone:
 ld a,(ix+0)
 cp 0FFh
 jr nz,ps_t1
 ld a,c
 or 0Fh
 out (PSG),a
 ret
ps_t1:
 call ps_atn
 ld a,c
 sub 10h
 ld b,a
 ld a,(ix+3)
 and 0Fh
 or b
 out (PSG),a
 ld a,(ix+3)
 rrca
 rrca
 rrca
 rrca
 and 0Fh
 ld b,a
 ld a,(ix+4)
 rlca
 rlca
 rlca
 rlca
 and 30h             ; (the frequency's bits 8 and 9: bits 6 and 7 0, a data byte)
 or b
 out (PSG),a
 ret
ps_atn:
 ld a,(ix+4)
 rrca
 rrca
 rrca
 rrca
 and 0Fh
 or c
 out (PSG),a
 ret

; ---- the font: characters 1Dh-7Ch (mkcvbios.py fills them in) ----
 ds ASC_TABLE-$,0FFh
asc_table:
 ds 60h*8,0
; PUTOBJ, a mobile object (IX = the object, B = the mode): what was kept
; goes back, the 3x3 names under the object at X / 8, Y / 8 are kept,
; 9 new generators are made from their patterns with the object's
; frame put in at X mod 8, Y mod 8 (mode bit 0: 0 the object's dots
; added, 1 the bytes they touch cleared first; bit 1: 1 the background
; color of those bytes transparent), written to the set of 9 not in use
; (bit 7 of the frame turned over), and their names put on the screen.
; Graphics I: one color byte for each group of 8 of them. WORK_BUFFER:
; 173 bytes (patterns, colors, the kept names)
PM_MODE: equ 0       ; (the variables, from IY)
PM_XO:   equ 1
PM_YO:   equ 2
PM_COL:  equ 3
PM_ROW:  equ 4
PM_SET:  equ 5
PM_FR:   equ 6
PM_GFX:  equ 8
PM_COLOR: equ 10
PM_M2:   equ 11
PM_KEPT: equ 12
PM_BKC:  equ 14
PM_K:    equ 15
PM_Y:    equ 16
PM_N:    equ 17
PM_QX:   equ 18
put_mob:
 ld hl,-20
 add hl,sp
 ld sp,hl
 push hl
 pop iy
 ld (iy+PM_MODE),b
 ld l,(ix+0)
 ld h,(ix+1)
 ld (iy+PM_GFX),l
 ld (iy+PM_GFX+1),h
 ld e,(ix+2)
 ld d,(ix+3)         ; DE = the status
 ld a,(de)
 ld c,a
 xor 80h
 ld (de),a
 ld a,(ix+6)
 bit 7,c
 jr z,pm_1
 add a,9
pm_1:
 ld (iy+PM_SET),a
 ld a,c
 and 7Fh
 add a,a
 add a,6
 ld c,a
 ld b,0
 add hl,bc
 ld a,(hl)
 inc hl
 ld h,(hl)
 ld l,a
 ld (iy+PM_FR),l
 ld (iy+PM_FR+1),h
 inc hl
 inc hl
 inc hl
 inc hl
 ld a,(hl)
 and 0F0h
 ld (iy+PM_COLOR),a
 ex de,hl
 inc hl
 ld e,(hl)
 inc hl
 ld d,(hl)
 inc hl
 ld a,e
 and 7
 ld (iy+PM_XO),a
 call px_to_ptrn_pos
 ld (iy+PM_COL),e
 ld e,(hl)
 inc hl
 ld d,(hl)
 ld a,e
 and 7
 ld (iy+PM_YO),a
 call px_to_ptrn_pos
 ld (iy+PM_ROW),e
 ld a,(VDP_MODE_WORD)
 and 2
 ld (iy+PM_M2),a
 ld l,(ix+4)         ; what is kept: in RAM, in VRAM (a copy in
 ld h,(ix+5)         ; WORK_BUFFER), or nowhere (a scratch copy)
 ld a,h
 cp 40h
 jr c,pm_v
 cp 80h
 jr c,pm_p
 ld a,162
 call wb_at
 ld (hl),80h
 jr pm_p
pm_v:
 ex de,hl
 ld a,162
 call wb_at
 push hl
 ld bc,11
 call read_vram
 pop hl
pm_p:
 ld (iy+PM_KEPT),l
 ld (iy+PM_KEPT+1),h
 ld a,(hl)
 cp 80h
 jr z,pm_2
 ld e,a
 inc hl
 ld d,(hl)
 inc hl
 call pm_put3
pm_2:
 ld l,(iy+PM_KEPT)
 ld h,(iy+PM_KEPT+1)
 ld e,(iy+PM_COL)
 ld d,(iy+PM_ROW)
 ld (hl),e
 inc hl
 ld (hl),d
 inc hl
 push ix
 push iy
 ld bc,0303h
 call get_bkgrnd
 pop iy
 pop ix
 ld l,(ix+4)
 ld h,(ix+5)
 ld a,h
 cp 40h
 jr nc,pm_3
 ex de,hl
 ld l,(iy+PM_KEPT)
 ld h,(iy+PM_KEPT+1)
 ld bc,11
 call write_vram
pm_3:
 xor a               ; the 9 background patterns (and colors)
 ld (iy+PM_K),a
pm_4:
 ld a,(iy+PM_K)
 call pm_cell        ; A = the name, B = the row in the block
 ld (iy+PM_N),a
 ld c,3
 call pm_gaddr
 push bc
 ld a,(iy+PM_K)
 add a,a
 add a,a
 add a,a
 call wb_at
 ld bc,8
 call read_vram
 pop bc
 ld a,(iy+PM_M2)
 or a
 jr z,pm_5
 ld a,(iy+PM_N)
 ld c,4
 call pm_gaddr
 ld a,(iy+PM_K)
 add a,a
 add a,a
 add a,a
 add a,72
 call wb_at
 ld bc,8
 call read_vram
pm_5:
 inc (iy+PM_K)
 ld a,(iy+PM_K)
 cp 9
 jr nz,pm_4
 ld a,(iy+PM_M2)     ; Graphics I: the middle name's color
 or a
 jr nz,pm_6
 ld a,4
 call pm_cell
 rrca
 rrca
 rrca
 and 1Fh
 ld e,a
 ld d,0
 ld hl,(VRAM_ADDR_TABLE+8)
 add hl,de
 ex de,hl
 ld a,72
 call wb_at
 push hl
 ld bc,1
 call read_vram
 pop hl
 ld a,(hl)
 and 0Fh
 ld (iy+PM_BKC),a
pm_6:
 xor a               ; the object, a quarter at a time
 ld (iy+PM_K),a
pm_7:
 ld l,(iy+PM_FR)
 ld h,(iy+PM_FR+1)
 ld e,(iy+PM_K)
 ld d,0
 add hl,de
 ld a,(hl)           ; its generator
 ld l,(iy+PM_GFX)
 ld h,(iy+PM_GFX+1)
 inc hl
 cp (hl)
 jr c,pm_8
 sub (hl)
 inc hl              ; (made ones: from NEW_GEN)
 jr pm_9
pm_8:
 inc hl
 inc hl
 inc hl
pm_9:
 ld e,(hl)
 inc hl
 ld d,(hl)
 ld l,a
 ld h,0
 add hl,hl
 add hl,hl
 add hl,hl
 add hl,de           ; HL = its 8 bytes
 ld a,(iy+PM_K)
 ld c,a
 srl a
 ld (iy+PM_QX),a     ; (0, 0, 1, 1: the left column of cells)
 ld a,c
 and 1
 rrca
 rrca
 rrca
 rrca
 rrca                ; (0 or 8 lines down)
 add a,(iy+PM_YO)
 ld (iy+PM_Y),a
 ld (iy+PM_N),8
pm_10:
 ld d,(hl)
 push hl
 ld a,(iy+PM_Y)
 ld e,a
 srl a
 srl a
 srl a
 ld c,a
 add a,a
 add a,c
 add a,(iy+PM_QX)
 add a,a
 add a,a
 add a,a
 ld c,a
 ld a,e
 and 7
 add a,c
 ld e,a              ; E = the byte in the cells
 ld b,(iy+PM_XO)
 ld a,d
 inc b
 jr pm_12
pm_11:
 srl a
pm_12:
 djnz pm_11
 ld c,a
 ld a,e
 call pm_or
 ld a,(iy+PM_XO)
 or a
 jr z,pm_14
 ld b,a
 ld h,d
 ld l,0
pm_13:
 srl h
 rr l
 djnz pm_13
 ld c,l
 ld a,e
 add a,8
 call pm_or
pm_14:
 pop hl
 inc hl
 inc (iy+PM_Y)
 dec (iy+PM_N)
 jp nz,pm_10
 inc (iy+PM_K)
 ld a,(iy+PM_K)
 cp 4
 jp nz,pm_7
 ld a,(iy+PM_M2)     ; the new generators to the set not in use
 or a
 jr nz,pm_16
 ld a,(iy+PM_SET)
 ld b,0
 ld c,3
 call pm_gaddr
 ld a,0
 call wb_at
 ld bc,72
 call write_vram
 ld a,(iy+PM_MODE)   ; Graphics I: their groups' colors
 and 2
 ld a,(iy+PM_BKC)
 jr z,pm_15
 xor a
pm_15:
 or (iy+PM_COLOR)
 ld c,a
 ld a,(iy+PM_SET)
 rrca
 rrca
 rrca
 and 1Fh
 ld e,a
 ld a,(iy+PM_SET)
 add a,8
 rrca
 rrca
 rrca
 and 1Fh
 sub e
 inc a
 ld b,a
 ld d,0
 ld hl,(VRAM_ADDR_TABLE+8)
 add hl,de
 ex de,hl
 call vram_write_at
 ld a,c
pm_15a:
 out (VDP_DATA),a
 djnz pm_15a
 jr pm_18
pm_16:               ; Graphics II: each in the third of its row
 xor a
 ld (iy+PM_K),a
pm_17:
 ld a,(iy+PM_K)
 call pm_cell        ; (B: the row)
 ld a,(iy+PM_SET)
 add a,(iy+PM_K)
 ld (iy+PM_N),a
 ld c,3
 call pm_gaddr
 push bc
 ld a,(iy+PM_K)
 add a,a
 add a,a
 add a,a
 call wb_at
 ld bc,8
 call write_vram
 pop bc
 ld a,(iy+PM_N)
 ld c,4
 call pm_gaddr
 ld a,(iy+PM_K)
 add a,a
 add a,a
 add a,a
 add a,72
 call wb_at
 ld bc,8
 call write_vram
 inc (iy+PM_K)
 ld a,(iy+PM_K)
 cp 9
 jr nz,pm_17
pm_18:
 ld a,153            ; their names on the screen
 call wb_at
 ld a,(iy+PM_SET)
 ld b,9
pm_19:
 ld (hl),a
 inc hl
 inc a
 djnz pm_19
 ld a,153
 call wb_at
 ld e,(iy+PM_COL)
 ld d,(iy+PM_ROW)
 call pm_put3
 ld hl,20
 add hl,sp
 ld sp,hl
 ret
 ds 1D43h-$,0FFh
 db VDP_CTRL         ; 1D43h: the VDP's control port, for programs
 ds 1D47h-$,0FFh
 db VDP_DATA         ; 1D47h: its data port

; the title screen of a cartridge whose header starts AAh 55h, three
; seconds: "CUSTOM BIOS" where the original has its logo, then the
; cartridge's own two lines and year (at 8024h: "A/B/YEAR"), B above A
title_screen:
 ld hl,ts_name
 ld de,1800h+5*32+10
 ld bc,11
 call write_vram
 ld hl,8024h
 call ts_field
 push de             ; line A
 push bc
 call ts_field       ; line B
 push hl             ; (the year)
 ex de,hl
 ld de,1800h+10*32
 call ts_line
 pop hl
 pop bc
 pop de
 push hl
 ex de,hl
 ld de,1800h+13*32
 call ts_line
 ld hl,ts_copy
 ld de,1800h+16*32+13
 ld bc,2
 call write_vram
 pop hl
 ld de,1800h+16*32+15
 ld bc,4
 call write_vram
 ld bc,01C0h         ; the picture on (no interrupt)
 call write_register
 ld b,180
ts_1:
 in a,(VDP_CTRL)
ts_2:
 in a,(VDP_CTRL)
 rla
 jr nc,ts_2
 djnz ts_1
 ld hl,1800h
 ld de,300h
 xor a
 call fill_vram
 ld bc,0180h
 jp write_register
ts_field:            ; HL: the text up to '/' -> DE its start, C its
 ld d,h              ; length (32 at most), HL after the '/'
 ld e,l
 ld bc,0
ts_f1:
 ld a,(hl)
 inc hl
 cp '/'
 ret z
 ld a,c
 cp 32
 jr z,ts_f1
 inc c
 jr ts_f1
ts_line:             ; C characters from HL centred on the row at DE
 ld a,32
 sub c
 srl a
 add a,e
 ld e,a
 ld b,0
 ld a,c
 or a
 ret z
 jp write_vram
ts_name:
 db "CUSTOM BIOS"
ts_copy:
 db 1Dh," "


; GET_BKGRND's rectangle: each row read whole from 32 x row + column
; when that is in the name table (0-2FFh), left out when not, as seen
; (nothing cut at the sides); SAVED_COUNT: the width
get_rect:
 push bc
 push de
 push hl
 call calc_offset
 bit 7,d
 jr nz,gr_1
 ld a,d
 cp 3
 jr nc,gr_1
 ld b,0
 push bc
 pop iy
 ld a,2
 call get_vram
gr_1:
 pop hl
 pop de
 pop bc
 ld a,l
 add a,c
 ld l,a
 jr nc,gr_2
 inc h
gr_2:
 inc d
 djnz get_rect
 ld e,c
 ld d,0
 ld (SAVED_COUNT),de
 ret

; ---- the jump table ----
 ds 1F61h-$,0FFh
 jp play_songs           ; 1F61h
 jp activatep
 jp putobjp
 jp reflect_vertical
 jp reflect_horizontal   ; 1F6Dh
 jp rotate_90
 jp enlarge
 jp controller_scan
 jp decoder              ; 1F79h
 jp game_opt
 jp load_ascii
 jp fill_vram
 jp mode_1               ; 1F85h
 jp update_spinner
 jp init_tablep
 jp get_vramp
 jp put_vramp            ; 1F91h
 jp init_spr_orderp
 jp wr_spr_nm_tblp
 jp init_timerp
 jp free_signalp         ; 1F9Dh
 jp request_signalp
 jp test_signalp
 jp write_registerp
 jp write_vramp          ; 1FA9h
 jp read_vramp
 jp init_writerp
 jp sound_initp
 jp play_itp             ; 1FB5h
 jp init_table
 jp get_vram
 jp put_vram
 jp init_spr_order       ; 1FC1h
 jp wr_spr_nm_tbl
 jp init_timer
 jp free_signal
 jp request_signal       ; 1FCDh
 jp test_signal
 jp time_mgr
 jp turn_off_sound
 jp write_register       ; 1FD9h
 jp read_register
 jp write_vram
 jp read_vram
 jp init_writer          ; 1FE5h
 jp writer
 jp poller
 jp sound_init
 jp play_it              ; 1FF1h
 jp sound_man
 jp activate
 jp putobj
 jp rand_gen             ; 1FFDh
