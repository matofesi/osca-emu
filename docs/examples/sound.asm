; sound.asm - plays a 440 Hz square wave on audio channels 0 (left) and 1 (right) for
; two seconds.
;
; Shows: sample data in system RAM, the 16-bit audio registers (OUT (C),r with the high
; byte in B), the recommended start-up order, period = 16,000,000 / sample rate.

        include "osca.inc"

        org $5000

sample  equ $6000                     ; signed 8-bit samples, word aligned, in system RAM
cycle   equ 32                        ; bytes in one cycle of the wave
period  equ 1136                      ; 16,000,000 / (32 * 440 Hz)

start:  ld hl,sample                  ; one cycle: 16 bytes +$50, 16 bytes -$50
        ld b,cycle/2
s_hi:   ld (hl),$50
        inc hl
        djnz s_hi
        ld b,cycle/2
s_lo:   ld (hl),$b0
        inc hl
        djnz s_lo

        call wait_line                ; 1. right after the audio DMA of a line
        xor a
        out (sys_audio_enable),a      ; 2. channels stopped, then their registers
        ld hl,sample/2                ;    location: a WORD address, bits 16:1
        ld b,h
        ld a,l
        ld c,audchan0_loc
        out (c),a
        ld c,audchan1_loc
        out (c),a
        xor a                         ;    location bits 18:17
        out (audchan0_loc_hi),a
        out (audchan1_loc_hi),a
        ld hl,cycle/2                 ;    length in words
        ld b,h
        ld a,l
        ld c,audchan0_len
        out (c),a
        ld c,audchan1_len
        out (c),a
        ld hl,period                  ;    16 MHz clocks per sample
        ld b,h
        ld a,l
        ld c,audchan0_per
        out (c),a
        ld c,audchan1_per
        out (c),a
        ld a,$40                      ;    volume $00-$40
        out (audchan0_vol),a
        out (audchan1_vol),a
        call wait_line                ; 3. at least one line later
        ld a,%00000011
        out (sys_audio_enable),a      ; 4. channels 0 and 1 play (and loop)

        ld b,100                      ; 100 frames = 2 s at 50 Hz
play:   call kjt_wait_vrt             ; trashes A only
        djnz play

        xor a
        out (sys_audio_enable),a      ; stop
        ld hl,msg_done
        call kjt_print_string
        xor a
        ret

; Waits until the line counter's bit 0 (status bit 6) changes: a new line has started.
wait_line:
        in a,(sys_vreg_read)
        and $40
        ld e,a
wl_1:   in a,(sys_vreg_read)
        and $40
        cp e
        jr z,wl_1
        ret

msg_done db "Beep done.",11,0
