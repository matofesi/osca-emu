; chunky.asm - a 320x200 256-colour chunky bitmap, a sprite bouncing across it in step
; with the frame, any key quits and restarts FLOS (the program replaced FLOS's display).
;
; Shows: display window, chunky bitmap mode, palette, writing video RAM through the 8KB
; window at $2000, sprite definitions through the 4KB window at $1000, sprite registers,
; waiting for the last line of the frame.

        include "osca.inc"

        org $5000

start:
;--- display window: 320 x 200, centred ----------------------------------------------
        xor a
        ld (vreg_rasthi),a            ; bit 2 = 0: vreg_window_size sets Y start / stop
        ld a,$5a
        ld (vreg_window_size),a       ; 200 lines
        ld a,$04
        ld (vreg_rasthi),a            ; bit 2 = 1: vreg_window_size sets X start / stop
        ld a,$8c
        ld (vreg_window_size),a       ; 320 pixels

;--- chunky bitmap at VRAM $00000 ---------------------------------------------------
        ld a,%10000000                ; bitmap mode, chunky (1 byte = 1 pixel), location set A
        ld (vreg_vidctrl),a
        xor a
        ld (vreg_ext_vidctrl),a       ; no hi-res / interlace / extended tiles
        ld (vreg_yhws_bplcount),a     ; chunky: pixels 1 wide
        ld (vreg_xhws),a
        ld (bitplane0a_loc),a         ; display data starts at VRAM $00000
        ld (bitplane0a_loc+1),a
        ld (bitplane0a_loc+2),a
        ld (bitplane_modulo),a        ; nothing skipped at the end of a line
        ld (linecop_addr0),a          ; LineCop off

;--- palette A: shown and written by the CPU ------------------------------------------
        ld a,0
        ld (vreg_palette_ctrl),a      ; display palette A
        ld a,2
        ld (vreg_palette_ctrl),a      ; CPU writes go to palette A
        ld hl,palette                 ; $0000: write-only colour registers, 2 bytes each
        ld c,0
pal:    ld a,c                        ; colour i: red = i / 16, green = i & 15, blue = 8
        and $0f
        rlca
        rlca
        rlca
        rlca
        or $08
        ld (hl),a                     ; low byte: green (7:4), blue (3:0)
        inc hl
        ld a,c
        rrca
        rrca
        rrca
        rrca
        and $0f
        ld (hl),a                     ; high byte: red (3:0)
        inc hl
        inc c
        jr nz,pal
        ld hl,$0fff
        ld (palette+255*2),hl         ; colour 255: white, for the sprite

;--- fill the bitmap: pixel (x, y) = (x + y) & 255 ------------------------------------
; Video RAM appears at $2000-$3FFF in 8KB pages (vreg_vidpage). FLOS's interrupt code is
; below $2000, so its keyboard interrupt keeps working, but no kernal calls meanwhile.
        in a,(sys_mem_select)
        or %01000000                  ; bit 6: video RAM window on
        out (sys_mem_select),a
        xor a
        ld (vpage),a
        ld (vreg_vidpage),a           ; VRAM $00000-$01FFF at $2000
        ld hl,video_base              ; $2000
        ld c,0                        ; y
fill_y: ld de,0                       ; x
fill_x: ld a,e
        add a,c
        ld (hl),a
        inc hl
        ld a,h
        cp $40                        ; past the window: next 8KB page
        call z,next_page
        inc de
        ld a,d                        ; until x = 320 ($140)
        cp $01
        jr nz,fill_x
        ld a,e
        cp $40
        jr nz,fill_x
        inc c
        ld a,c
        cp 200
        jr nz,fill_y
        in a,(sys_mem_select)
        and %10111111                 ; video RAM window off
        out (sys_mem_select),a

;--- sprite definition 0: a 16x16 diamond in colour 255 --------------------------------
; Sprite RAM is write-only, at $1000-$1FFF in 4KB pages: while the window is open every
; write there goes to sprite RAM (reads and code still come from system RAM, i.e. FLOS).
; Interrupts off as a precaution.
        di
        in a,(sys_mem_select)
        or %10000000                  ; bit 7: sprite RAM window on
        out (sys_mem_select),a
        ld a,$80                      ; bit 7 set: sprite page 0 (sprite RAM $00000)
        ld (vreg_vidpage),a
        ld hl,sprite_base             ; $1000
        ld c,0                        ; y
spr_y:  ld b,0                        ; x
spr_x:  ld a,b                        ; |2x - 15| + |2y - 15| < 16: inside
        add a,a
        sub 15
        jp p,spr_1
        neg
spr_1:  ld d,a
        ld a,c
        add a,a
        sub 15
        jp p,spr_2
        neg
spr_2:  add a,d
        cp 16
        ld a,0                        ; colour 0 = transparent
        jr nc,spr_put
        ld a,255
spr_put:
        ld (hl),a
        inc hl
        inc b
        ld a,b
        cp 16
        jr nz,spr_x
        inc c
        ld a,c
        cp 16
        jr nz,spr_y
        in a,(sys_mem_select)
        and %01111111                 ; sprite RAM window off
        out (sys_mem_select),a
        ei

;--- sprite registers: all 127 cleared, sprites on ----------------------------------------
        ld hl,sprite_registers        ; $400: 4 bytes per sprite (write-only)
        ld bc,512
clr:    ld (hl),0
        inc hl
        dec bc
        ld a,b
        or c
        jr nz,clr
        ld a,%00000001                ; sprites on, all in front of the bitmap
        ld (vreg_sprctrl),a

;--- main loop: move sprite 0 once per frame ------------------------------------------
; Window X start 8 -> the window's left pixel is sprite x 8*16-1 = 127; Y start 5 ->
; the top line is sprite y 5*8+1 = 41.
main:   call wait_vrt
        ld hl,(xpos)
        ld a,l
        ld (sprite_registers+0),a     ; x, bits 7:0
        ld a,h
        and 1                         ; x bit 8 -> bit 0
        or $10                        ; bits 7:4: height in 16-line blocks
        ld (sprite_registers+1),a
        ld a,41+92
        ld (sprite_registers+2),a     ; y, bits 7:0 (middle of the window)
        xor a
        ld (sprite_registers+3),a     ; definition 0
        ld de,(xdir)
        add hl,de
        ld (xpos),hl
        ld de,127+320-16              ; right edge?
        or a
        sbc hl,de
        jr z,flip
        ld hl,(xpos)
        ld de,127                     ; left edge?
        or a
        sbc hl,de
        jr nz,keys
flip:   ld hl,0
        ld de,(xdir)
        or a
        sbc hl,de
        ld (xdir),hl
keys:   call kjt_get_key              ; A = scancode, 0 = no key
        or a
        jr z,main

        xor a
        ld (vreg_sprctrl),a           ; sprites off
        ld a,$ff                      ; $FF: restart FLOS (its display was replaced)
        or a
        ret

next_page:
        ld hl,video_base
        ld a,(vpage)
        inc a
        ld (vpage),a
        ld (vreg_vidpage),a
        ret

; Waits for the start of the last line of the frame (status bit 0, "VRT").
wait_vrt:
        in a,(sys_vreg_read)
        rrca
        jr c,wait_vrt                 ; still in the last line from the previous call
vrt_2:  in a,(sys_vreg_read)
        rrca
        jr nc,vrt_2
        ret

vpage   db 0
xpos    dw 127
xdir    dw 1
