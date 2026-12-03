; LineCop timing test (run under FLOS: "LCTIMING", any key returns to FLOS).
;
; One bitplane, 320x200, FLOS's window (rows 0-199). Two 8000-byte buffers:
;   A = VRAM $20000, B = VRAM $22000. Both have the same ruler on the left:
;     x   0- 63: row number in binary, bit 7 at the left, one 8-pixel block per bit
;                (6 pixels lit = 1, nothing = 0)
;     x  72-111: solid line on every row that is a multiple of 8
;   and differ on the right half (x 160-319): A empty, B filled.
;
; Three LineCop bands, each 8 lines from "wait L" to "wait L+8":
;   1. wait $58: colour 0 -> red         (palette, "live")
;   2. wait $88: vreg_vidctrl bit 5 = 1  (use bitplane location set B -> right half lit)
;   3. wait $B8: bitplane0a_loc+1 = $20  (set A points at buffer B -> right half lit)
; Compare where each band starts and ends against the ruler's row numbers.

        include "OSCA_hardware_equates.asm"

kjt_page_in_video   equ $1019
kjt_page_out_video  equ $101c
kjt_wait_vrt        equ $101f
kjt_wait_key_press  equ $105e
kjt_flos_display    equ $10c4

L1      equ $58
L2      equ $88
L3      equ $b8

        org $5000

        call kjt_wait_vrt
        xor a
        ld (linecop_addr0),a        ; LineCop off while setting up

        call kjt_page_in_video
        ld a,$10                    ; VRAM $20000
        ld (vreg_vidpage),a
        ld c,0                      ; right half empty
        call draw_buffer
        ld a,$11                    ; VRAM $22000
        ld (vreg_vidpage),a
        ld c,$ff                    ; right half filled
        call draw_buffer
        call kjt_page_out_video

        call kjt_wait_vrt
        ld a,0
        ld (vreg_yhws_bplcount),a   ; 1 bitplane
        ld ix,bitplane0a_loc        ; set A: $20000, modulo 0
        ld (ix+0),$00
        ld (ix+1),$00
        ld (ix+2),$02
        ld (ix+3),$00
        ld ix,bitplane0b_loc        ; set B: $22000, modulo 0
        ld (ix+0),$00
        ld (ix+1),$20
        ld (ix+2),$02
        ld (ix+3),$00
        ld hl,$0000                 ; colour 0 black
        ld (palette),hl
        ld hl,$0fff                 ; colour 1 white
        ld (palette+2),hl
        xor a
        ld (vreg_vidctrl),a         ; bitplane mode, location set A

        ld a,$80                    ; LineCop list address = Z80 address (FLOS low page 0)
        ld (linecop_addr2),a        ; bit 7: write the LineCop address, not the palette ctrl
        ld hl,lc_list
        ld a,h
        ld (linecop_addr1),a
        ld a,l
        or 1                        ; bit 0: LineCop on
        ld (linecop_addr0),a

        call kjt_wait_key_press

        call kjt_wait_vrt
        xor a
        ld (linecop_addr0),a        ; LineCop off
        call kjt_flos_display       ; FLOS's display, palette and registers back
        xor a
        ret

; Draws the ruler into the 8KB VRAM window at $2000; C = byte for the right half.
draw_buffer
        ld hl,video_base
        ld b,0                      ; row number
row_loop
        push bc
        ld e,b                      ; 8 blocks: row number bits 7..0
        ld d,8
bits    rl e
        ld a,0
        jr nc,bit0
        ld a,$7e
bit0    ld (hl),a
        inc hl
        dec d
        jr nz,bits
        ld (hl),0                   ; byte 8: gap
        inc hl
        ld a,b                      ; bytes 9-13: marker every 8 rows
        and 7
        ld a,0
        jr nz,nomark
        ld a,$ff
nomark  ld d,5
mark    ld (hl),a
        inc hl
        dec d
        jr nz,mark
        ld d,6                      ; bytes 14-19: empty
gap     ld (hl),0
        inc hl
        dec d
        jr nz,gap
        ld d,20                     ; bytes 20-39: right half
right   ld (hl),c
        inc hl
        dec d
        jr nz,right
        pop bc
        inc b
        ld a,b
        cp 200
        jr nz,row_loop
        ret

        if $ and 1                  ; LineCop lists must start at an even address
        db 0
        endif
lc_list
        dw $c000+L1                 ; band 1: palette
        dw $8000+$000               ; select colour 0
        dw $4000+$00                ; LSB (green/blue) = $00, next register
        dw $0000+$0f                ; MSB (red) = $f
        dw $c000+L1+8
        dw $8000+$000
        dw $4000+$00
        dw $0000+$00

        dw $c000+L2                 ; band 2: vreg_vidctrl bit 5 (location set B)
        dw $8000+vreg_vidctrl
        dw $0000+$20
        dw $c000+L2+8
        dw $8000+vreg_vidctrl
        dw $0000+$00

        dw $c000+L3                 ; band 3: set A location -> buffer B
        dw $8000+bitplane0a_loc+1
        dw $0000+$20
        dw $c000+L3+8
        dw $8000+bitplane0a_loc+1
        dw $0000+$00

        dw $c1ff                    ; end: wait for a line never reached
