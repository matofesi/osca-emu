; linecop.asm - colour bars behind the FLOS text, made by the LineCop changing palette
; entry 16 (FLOS's paper colour) on every line, and a raster interrupt counting frames, chained with FLOS's
; keyboard interrupt. Any key stops it and returns to FLOS normally.
;
; Shows: building a LineCop program, starting / stopping the LineCop, a custom interrupt
; handler that still lets the FLOS keyboard routines work, the raster (video) IRQ,
; kjt_flos_settings to hand the hardware back to FLOS.

        include "osca.inc"

        org $5000

lc_prog equ $6000                     ; LineCop program: system RAM $06000 (Z80 $6000 under FLOS)
first   equ $40                       ; first line of the bars (line counter value)

start:  call kjt_clear_screen
        ld hl,msg_start
        call kjt_print_string

        call kjt_get_colours          ; HL = FLOS colour list; +0 = paper (palette entry 16)
        ld e,(hl)
        inc hl
        ld d,(hl)
        ld (paper),de

;--- LineCop program: on each of 128 lines, set palette entry 16 (FLOS paper) -----------
; Instructions are 16-bit words, little endian:
;   %11xxxxxL LLLLLLLL  wait for line L
;   %10xxxRRR RRRRRRRR  select register R ($000-$7FF; palette entry 16 = $020 / $021)
;   %0abcxxxx DDDDDDDD  write D; a: then select R+1, b: then wait for the next line,
;                       c: then restart the program
        ld ix,lc_prog
        ld de,first                   ; line
        ld c,0                        ; bar line 0..127
bar:    ld (ix+0),e                   ; wait for line DE
        ld a,d
        or $c0
        ld (ix+1),a
        ld (ix+2),$20                 ; select register $020
        ld (ix+3),$80
        ld a,c                        ; red = i / 8, blue = 15 - red
        rrca
        rrca
        rrca
        and $0f
        ld b,a
        ld a,15
        sub b
        ld (ix+4),a                   ; write the low byte (green, blue), select $021
        ld (ix+5),$40
        ld (ix+6),b                   ; write the high byte (red)
        ld (ix+7),$00
        ld a,8
        add a,ixl
        ld ixl,a
        jr nc,bar_1
        inc ixh
bar_1:  inc de
        inc c
        bit 7,c
        jr z,bar
        ld (ix+0),e                   ; then the paper colour again
        ld a,d
        or $c0
        ld (ix+1),a
        ld (ix+2),$20
        ld (ix+3),$80
        ld a,(paper)
        ld (ix+4),a
        ld (ix+5),$40
        ld a,(paper+1)
        ld (ix+6),a
        ld (ix+7),$00
        ld (ix+8),$ff                 ; wait for line $1FF: never comes, end of program
        ld (ix+9),$c1

;--- start the LineCop: address bits 18:16 first, bits 7:0 (with bit 0 = run) last -----
        ld a,$80                      ; bit 7 = 1: this write is linecop_addr2, not palette ctrl
        ld (linecop_addr2),a
        ld hl,lc_prog+1               ; +1: the run bit (programs start at even addresses)
        ld a,h
        ld (linecop_addr1),a
        ld a,l
        ld (linecop_addr0),a

;--- our interrupt handler, raster IRQ on line $20 ----------------------------------
        di
        ld hl,(irq_vector)            ; $A01: target of the JP at $A00 (IM 1 -> $38 -> $A00)
        ld (old_irq),hl
        ld hl,my_irq
        ld (irq_vector),hl
        ld a,$20
        ld (vreg_rastlo),a            ; raster IRQ line, bits 7:0 (use 1..311, never 0)
        xor a
        ld (vreg_rasthi),a            ; bit 0: line bit 8
        ld a,$80
        ld (vreg_rasthi),a            ; bit 7: clear a pending video IRQ (rest unchanged)
        ld a,%00001001                ; IRQs: keyboard (bit 0) + video (bit 3)
        out (sys_irq_enable),a
        ei

;--- main loop: show the frame count until a key is pressed -----------------------------
main:   ld a,(frames)
        ld b,a
wait:   ld a,(frames)                 ; the interrupt changes it
        cp b
        jr z,wait
        ld b,0                        ; column 0, row 3
        ld c,3
        call kjt_set_cursor_position
        ld hl,text_count
        ld a,(frames+1)
        call kjt_hex_byte_to_ascii    ; two hex digits at HL, HL += 2
        ld a,(frames)
        call kjt_hex_byte_to_ascii
        ld hl,msg_count
        call kjt_print_string
        call kjt_get_key
        or a
        jr z,main

;--- give the hardware back to FLOS -------------------------------------------------
; Our IRQ sources off and their flags cleared BEFORE FLOS's handler is back: it only
; clears the keyboard / mouse flags, so a video IRQ would re-enter it forever.
        di
        ld a,%00000001                ; keyboard only (FLOS's setting without the mouse)
        out (sys_irq_enable),a
        ld a,$80
        ld (vreg_rasthi),a            ; video IRQ flag cleared
        xor a
        ld (linecop_addr0),a          ; bit 0 = 0: LineCop stopped
        ld hl,(old_irq)
        ld (irq_vector),hl
        ei
        call kjt_flos_settings        ; FLOS video registers, palette, IRQ enables, key buffer
        ld hl,msg_end
        call kjt_print_string
        xor a
        ret

;--- interrupt handler (IM 1) ------------------------------------------------------
my_irq: push af
        push bc
        push de
        push hl
        push ix
        push iy
        in a,(sys_irq_ps2_flags)
        bit 0,a
        call nz,kjt_keyboard_irq_code ; FLOS reads the key and clears its flag
        in a,(sys_irq_ps2_flags)
        bit 3,a
        jr z,irq_end
        ld hl,(frames)
        inc hl
        ld (frames),hl
        ld a,$80
        ld (vreg_rasthi),a            ; clear the video IRQ flag
irq_end:
        pop iy
        pop ix
        pop hl
        pop de
        pop bc
        pop af
        ei
        reti

paper   dw 0
old_irq dw 0
frames  dw 0
msg_start db "LineCop bars, raster IRQ. Any key quits.",11,0
msg_count db "Frames: $"
text_count db "0000",0
msg_end db 11,11,11,"Back in FLOS.",11,0
