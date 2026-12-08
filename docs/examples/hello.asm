; hello.asm - the smallest useful FLOS program: text output, command-line arguments,
; line input, return to FLOS.
;
; Build: pasmo hello.asm hello.flx
; Run:   copy HELLO.FLX to the SD card and type HELLO WORLD, or type RX ! WORLD in FLOS
;        and send hello.flx over the serial link (emulator: Shift+F9)

        include "osca.inc"

        org $5000                     ; FLOS loads and runs programs at $5000

start:  push hl                       ; HL = arguments after the command name (0-terminated)
        ld hl,msg_hello
        call kjt_print_string
        pop hl
        ld a,(hl)
        or a
        jr z,ask                      ; no arguments
        push hl
        ld hl,msg_args
        call kjt_print_string
        pop hl
        call kjt_print_string
        ld hl,crlf
        call kjt_print_string

ask:    ld hl,msg_name
        call kjt_print_string
        ld a,16                       ; at most 16 characters
        call kjt_get_input_string     ; HL = text, A = length (0: Esc pressed)
        or a
        jr z,done
        push hl
        ld hl,msg_hi
        call kjt_print_string
        pop hl
        call kjt_print_string
        ld hl,msg_end
        call kjt_print_string

done:   xor a                         ; A = 0 and Z set: no error message
        ret                           ; back to FLOS

msg_hello db "Hello from a FLOS program!",11,0     ; 11 = CR + LF
msg_args  db "Arguments: ",0
msg_name  db "Your name? ",0
msg_hi    db 11,"Hi, ",0
msg_end   db "!",11,0
crlf      db 11,0
