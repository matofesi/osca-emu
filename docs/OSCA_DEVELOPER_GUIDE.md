# OSCA / FLOS developer guide

Everything needed to write, build, run and debug software for **OSCA**, the FPGA computer of the
**V6Z80P**, under its operating system **FLOS**, on the real machine or in this emulator. It is
written so that a person or an AI model can work from this one file without other references.

- Hardware version: **OSCA v676** (the last). OS: **FLOS 6.14** (the last; boots from the SD card).
- Emulator: this repository (`osca`, `osca_headless`), version 0.3.x.
- Numbers: `$` = hex, `%` = binary, as in Z80 assembler. Bits are numbered from 0 (least significant).
- Sources: Phil Ruston's *OSCA Hardware Manual* (v676), *FLOS Manual* (6.13), *FLOS Kernal Calls*
  (6.12), the FLOS 6.14 sources and equate files (https://v6z80p.darkbyte.sk), plus behaviour
  measured on real hardware while building this emulator (marked **[measured]**).
- Working example programs: [`docs/examples/`](examples/) (each one checked in the emulator).

Contents

1. [The machine at a glance](#1-the-machine-at-a-glance)
2. [Workflow: build, run, debug](#2-workflow-build-run-debug)
3. [Memory map and paging](#3-memory-map-and-paging)
4. [I/O port reference](#4-io-port-reference)
5. [Video](#5-video)
6. [Sprites](#6-sprites)
7. [LineCop (raster co-processor)](#7-linecop-raster-co-processor)
8. [Blitter](#8-blitter)
9. [Line draw](#9-line-draw)
10. [Audio](#10-audio)
11. [Interrupts, timer, maths unit](#11-interrupts-timer-maths-unit)
12. [Keyboard, mouse, joysticks, serial, SD card, misc](#12-keyboard-mouse-joysticks-serial-sd-card-misc)
13. [FLOS: the operating system](#13-flos-the-operating-system)
14. [FLOS kernal calls (KJT) reference](#14-flos-kernal-calls-kjt-reference)
15. [Pitfalls and checklists](#15-pitfalls-and-checklists)
16. [The emulator](#16-the-emulator)
17. [Video register address list](#17-video-register-address-list)

---

## 1. The machine at a glance

| Part | OSCA v676 |
|---|---|
| CPU | Z80 at 16 MHz (master clock 16 MHz), interrupt mode 1 |
| System RAM | 512 KB, seen by the Z80 as two 32 KB halves, each selectable (§3) |
| Video RAM | 512 KB, separate chip; CPU access through an 8 KB window (or write-only 64 KB "direct video write" mode) |
| Sprite RAM | 128 KB, write-only, CPU access through a 4 KB window at `$1000` |
| ROM | 512-byte boot ROM inside the FPGA at `$0000-$01FF` (read), palette at the same addresses (write) |
| Colours | 12-bit RGB (4096 colours); two palettes of 256 entries ("live" and "write" selectable) |
| Display | PAL 50 Hz (312 lines, 15.625 kHz) or VGA 60 Hz (262 line-doubled lines, 31.5 kHz) by jumper; 8 MHz pixels (~368 visible), "hi-res" 16 MHz / 16 colours in TV mode; interlace option |
| Display window | programmable, in 16-pixel / 8-line steps; typical 320x200 or 368x256 |
| Video modes | chunky bitmap (1 byte = 1 pixel, 256 colours), planar bitmap (1-8 bitplanes), tilemaps (8x8 or 16x16 tiles, 1 or 2 playfields), horizontal pixel expand, flood fill mode |
| Sprites | 127 (or 2 x 63 double-buffered), 16 pixels wide, 16-240 tall, 256 colours, x-mirror, 55 per scanline, priority masks against background colours |
| LineCop | raster-synchronised co-processor writing any video register / palette entry on chosen lines |
| Blitter | rectangular VRAM-to-VRAM copy, 1 byte per 2 clocks, modulos, ascending / descending, zero-skip transparency |
| Line draw | hardware Bresenham lines in chunky mode, 1 pixel per 2 clocks, double-buffered registers |
| Audio | 4 channels of signed 8-bit samples read by DMA from system RAM, period in 16 MHz clocks, volume 0-64, per-channel left/right/both panning, loop interrupt |
| Maths unit | 16x16 signed multiply by a 256-entry table, result bits 29:14 |
| Timer | 8-bit, counts at 62.5 kHz, interrupt on overflow |
| Interrupts | keyboard, mouse, timer, video (raster line), audio (loop), serial; NMI from a button |
| Peripherals | PS/2 keyboard, PS/2 mouse, 2 joystick ports (2 fire buttons, one port read at a time), RS-232 serial (14400-115200 baud, 115200 default), SD / SDHC card (SPI), 3 general I/O pins |
| Storage / boot | FPGA config EEPROM (configs, bootcode, optionally FLOS) via a PIC; the bootcode loads FLOS from the SD card |

Boards: the original V6Z80P, V6Z80P+ and V6Z80P+ v1.1 (the PCB version is reported by
`kjt_get_version`). OSCA also runs on newer FPGA boards (ports).

**Boot sequence** (real machine): the FPGA's ROM loads the bootcode from the EEPROM (via the
configuration PIC; magenta flash = CRC error, grey screen = waiting for bootcode over serial at
115200, yellow flash = EEPROM timeout). The bootcode loads the first `*.OSF` file from the root of
the SD card's FAT16 volume to `$1000` and runs it at `$1010`; if there is none it tries the OS in
the EEPROM, then asks for one over the serial link. The emulator skips all that and starts FLOS
directly ("fast boot").

---

## 2. Workflow: build, run, debug

### 2.1 Assembler

The V6Z80P software is written for **pasmo** (http://pasmo.speccy.org/, version 0.5.x). Any Z80
assembler that writes a plain binary works.

```sh
pasmo prog.asm prog.flx             # plain binary, ready to run
pasmo prog.asm prog.flx prog.sym    # + symbol file (name EQU 05000H) for the emulator's debugger
pasmo -I include_dir prog.asm prog.flx
```

pasmo notes:
- Labels are case sensitive (keep everything lower case if in doubt).
- Hex `$1234` or `1234h`, binary `%0101`, characters `"A"`.
- Operators include `+ - * / MOD AND OR XOR SHL SHR`, `HIGH x`, `LOW x`.
- `ld a,(expr)` is always a **memory load**: `ld a,(foo/256)` reads memory. Write `ld a,foo/256` for a constant.
- `include "file"`, `db`, `dw`, `ds`, `equ`, `org`, `if`/`endif`, `macro`/`endm`.

Equates: programs include the hardware, kernal and system equates. The V6Z80P project ships them
as `OSCA_hardware_equates.asm`, `kernal_jump_table.asm` and `system_equates.asm`. This repository
has all three in one file, [`docs/examples/osca.inc`](examples/osca.inc); `data/` also has
`OSCA_hardware_equates.asm`. All values are listed in this guide too.

### 2.2 Program files

- `.FLX` (preferred) or `.EXE`: a FLOS program, a raw binary that loads at `$5000` and is entered at
  its first byte. Typing its name (without extension) at the FLOS prompt runs it. A header can make
  it load elsewhere (§13.5).
- `.OSF`: an operating system image (FLOS itself), 16-byte header (§13.10).
- File names on the card: 8.3, case-insensitive (FLOS 6.14 shows short names only).

### 2.3 Getting a program onto the machine

1. **SD card**: copy the file to a FAT16 card (or card image), insert it, type `MOUNT` if the card
   was swapped while FLOS ran, then type the program name.
2. **Serial link**: type `RX !` in FLOS (receive, load and run; arguments after `!` are passed to
   the program), then send the file from the PC (§12.4 protocol, `tools/v6-send`). `RX name addr`
   only loads.

In the emulator:
- **`osca prog.flx [arguments]`** boots FLOS and runs the program from a temporary SD card (with
  FLOS's `/COMMANDS`). **`osca prog.fls`** also puts the files listed in the text file `prog.fls`
  on the card, for programs that load separate files (§16.2). F9 makes the card again and restarts the
  program: the fastest edit-assemble-run loop. Ctrl+Q quits.
- **Shift+F9** (or Serial menu > Send and run, or `osca --send-run prog.flx`): restarts FLOS, types
  `RX !` and sends the file.
- `tools/v6-send prog.flx` sends through the emulator's pseudo-terminal (Linux) when FLOS waits in `RX !`.
- Debug > SD card files... adds files to the inserted card image (then type `MOUNT` in FLOS).
- `tools/mksdimg.sh -s 128 sd.img some_folder` makes a FAT16 card image from a folder.

### 2.4 Automated runs (useful for AI agents)

`osca_headless` runs without a window and writes screenshots, sound and memory dumps:

```sh
# boot FLOS, type "RX !" (default: ~3 s after boot), send the program at frame 200,
# run 600 frames (50 per second), save screenshots at frames 400 and 600
osca_headless --type 'rx !\n' --serial-send prog.flx@200 --frames 600 \
    --shots 400,600 --shot-prefix out_ --view tv
# type more text later: --type 'TEXT' --type-after FRAME (repeatable, \n = Enter)
# sound: --wav out.wav   final screen: --out shot.png   memory: --dump-z80 z80.bin
# disassemble: --disasm 5000,20   video registers / sprites / LineCop: --dump-video
# joystick / mouse: --joy 0,0x10@700   --mouse 10,-3,1@500   SD card: --sd sd.img
```

It prints the CPU registers at the end, so a hang shows as a PC stuck somewhere.

### 2.5 Debugging

In the emulator, Debug > Debugger (or `osca --debug`) shows the debugger: CPU (disassembly,
breakpoints on PC / memory read / write / port IN / OUT / interrupt / raster line, trace to a file,
symbols), memory (edit, find, save / load ranges), OSCA registers (paging, interrupts, video,
sprites, LineCop, palette, blitter, audio), video memory as pictures. Load the pasmo symbol file
with `--symbols prog.sym` (re-read when it changes) and break with `--break label`. Keys: F5
run / pause, F7 step, F8 step over, Shift+F8 step out, F6 run to end of frame, F11 NMI.

On the real machine: FLOS's `R` shows the registers a program returned with; an NMI button on the
expansion header freezes a running program and returns to FLOS (the program can't be resumed).

### 2.6 Minimal program

```asm
        include "osca.inc"          ; equates (§2.1)
        org $5000                   ; FLOS programs load and run at $5000
        ld hl,text
        call kjt_print_string       ; FLOS kernal call
        xor a                       ; A = 0, Z set: no error
        ret                         ; back to FLOS
text    db "Hello World!",11,0      ; 11 = CR + LF, 0 = end
```

Examples in [`docs/examples/`](examples/): `hello.asm` (text, arguments, input), `chunky.asm`
(chunky bitmap + moving sprite), `linecop.asm` (LineCop colour bars + raster interrupt chained with
the FLOS keyboard handler), `sound.asm` (440 Hz tone). Build with `pasmo -I docs/examples x.asm x.flx`.

---

## 3. Memory map and paging

### 3.1 Z80 address space

| Z80 address | Normal contents | Alternatives |
|---|---|---|
| `$0000-$01FF` | **read**: boot ROM; **write**: palette (256 x 16-bit) | system RAM (port `$0B` bits 4 / 6) |
| `$0200-$07FF` | **read**: system RAM (`$200-$6FF`), video status + maths result (`$700-$7FF`); **write**: video registers `$200-$3FF`, sprite registers `$400-$5FF`, maths table `$600-$7FF` | system RAM read and write (port `$0B` bit 7) |
| `$0800-$0FFF` | system RAM (lower page) | |
| `$1000-$1FFF` | system RAM | **writes** to a 4 KB sprite RAM page (port `$00` bit 7); reads always from system RAM |
| `$2000-$3FFF` | system RAM | 8 KB video RAM window (port `$00` bit 6; window position port `$21`) |
| `$4000-$7FFF` | system RAM (lower page) | video window may be placed here too |
| `$8000-$FFFF` | system RAM (upper page, port `$00` bits 3:0) | writes to another page (port `$00` bit 4 + port `$0B`); video window may be placed here |

The **lower page** (`$0000-$7FFF`) is 32 KB of system RAM chosen by port `$20` (`sys_low_page`,
page 0-15 = `$00000` + page x `$8000`). The overlays above sit on top of it regardless of the page.

The **upper page** (`$8000-$FFFF`) is chosen by port `$00` bits 3:0: value n = system RAM
`n x $8000`, except that **0 and 1 both select `$08000`** (page 0 can't appear twice) unless
"any page mode" (port `$0B` bit 5) is set.

**Direct Video Write (DVW)** mode (port `$00` bit 5): every CPU **write** anywhere in `$0000-$FFFF`
goes to a 64 KB page of video RAM (`vreg_vidpage` bits 5:3); reads still come from system RAM, so
code keeps running. With bit 6 also set, `$0000-$0FFF` is excluded (video registers and low RAM
stay usable). Stack, calls and interrupts can't work while DVW covers everything: disable interrupts.

### 3.2 Physical memory and page numbers

System RAM pages (32 KB): page n = system RAM `n x $8000`, n = 0-15.

| System RAM | Page (port `$20` / `$00` value) | FLOS bank |
|---|---|---|
| `$00000-$07FFF` | 0 | - (always at Z80 `$0000` under FLOS) |
| `$08000-$0FFFF` | 1 (port `$00`: 0 or 1) | 0 |
| `$10000-$17FFF` | 2 | 1 |
| ... | n | n - 1 |
| `$78000-$7FFFF` | 15 | 14 (`$0E`) |

**FLOS bank = hardware page - 1.** FLOS calls (`kjt_set_bank`, `B` command, load / save banks)
use bank numbers; the port uses page numbers.

Video RAM: 64 pages of 8 KB (`vreg_vidpage` = 0-63, VRAM `page x $2000`). Sprite RAM: 32 pages of
4 KB (`vreg_vidpage` = `$80` + page, sprite RAM `page x $1000`).

### 3.3 Accessing video RAM from the CPU

```asm
        ld a,page                   ; 0-63: VRAM page x $2000 appears in the window
        ld (vreg_vidpage),a         ; bit 7 clear = video page
        in a,(sys_mem_select)
        or %01000000                ; bit 6: window on (at $2000 unless port $21 says otherwise)
        out (sys_mem_select),a
        ; ... read / write $2000-$3FFF ...
        in a,(sys_mem_select)
        and %10111111               ; window off
        out (sys_mem_select),a
```

Window position (port `$21`, `sys_vram_location`, bits 2:0): 0 or 1 = `$2000`, 2 = `$4000`,
3 = `$6000`, 4 = `$8000`, 5 = `$A000`, 6 = `$C000`, 7 = `$E000`. While the display is being fetched
the CPU waits for access (shortest in the border).

Under FLOS: `$2000-$3FFF` is FLOS code, so **no kernal calls while the window is open** at
`$2000` (`kjt_page_out_video` is the one exception). FLOS's interrupt handler is below `$2000`
(FLOS 6.14: `$1890`), so FLOS keyboard interrupts keep working with the window open.

### 3.4 Accessing sprite RAM

```asm
        ld a,$80+page               ; bit 7 set = sprite page (0-31, 4 KB each)
        ld (vreg_vidpage),a
        di                          ; (caution: any write to $1000-$1FFF now goes to sprite RAM)
        in a,(sys_mem_select)
        or %10000000                ; bit 7: sprite window on (write-only)
        out (sys_mem_select),a
        ; ... write $1000-$1FFF ...
        in a,(sys_mem_select)
        and %01111111
        out (sys_mem_select),a
        ei
```

While the window is open every write to `$1000-$1FFF` goes to sprite RAM, while reads and code
fetches there still come from system RAM (FLOS code keeps running). FLOS's interrupt code doesn't
write there; `di` protects against your own handlers. Writes are full speed while sprites are off,
otherwise they wait for the sprite hardware.

### 3.5 How FLOS uses memory

| Area | Use |
|---|---|
| `$0000-$01FF` | boot ROM (reads), palette (writes); JP `$0A00` at `$0038` (IRQ), JP `$0A03` at `$0066` (NMI) |
| `$0200-$037F` | keymaps (system RAM under the video registers) |
| `$0380-$03FF` | storage device info |
| `$0400-$047F` | volume mount list |
| `$0480-$04FF` | environment variables (16 x 8 bytes) |
| `$0500-$0523` | colour list mirror |
| `$0800-$09FF` | sector buffer |
| `$0A00-$0A05` | `JP irq_handler`, `JP nmi_handler` (`irq_vector` = `$0A01`, `nmi_vector` = `$0A04`) |
| `$0A06-$0AFF` | variables, scratch pad (`$0A08`), stack (top `$0AFF`, ~250 bytes) |
| `$0B00-$0BFF` | OS variables |
| `$0C00-$0FE7` | character map (40 x 25) |
| `$1000-$4FFF` | FLOS code and data (kernal jump table at `$1013`) |
| `$5000-$7FFF` | **free: user programs load here** (12 KB, then bank 0 at `$8000`) |
| `$8000-$FFFF` | banks 0-14; external FLOS commands load high (bank `$0E`, e.g. `$F000` / `$B000`) |
| VRAM `$10000-$1FFFF` | FLOS display: bitplanes `$10000`-`$1A000`, char colours `$1C000`, font `$1E000` |

Hardware FLOS uses: the planar display registers, the blitter (it sets its registers on every
kernal call that draws), the timer (`kjt_timer_wait`), IM 1 with the keyboard (and mouse) interrupt.

---

## 4. I/O port reference

All ports are 8-bit. Use `OUT (n),A` / `IN A,(n)`; 16-bit audio registers use `OUT (C),r` with the
high byte in B. Read and write functions of the same port can differ.

| Port | Read | Write |
|---|---|---|
| `$00` | `sys_mem_select` (same as written) | `sys_mem_select` |
| `$01` | `sys_irq_ps2_flags` | `sys_irq_enable` |
| `$02` | `sys_keyboard_data` | `sys_clear_irq_flags` |
| `$03` | `sys_mouse_data` | `sys_ps2_joy_control` |
| `$04` | `sys_serial_port` (received byte) | `sys_serial_port` (send byte) |
| `$05` | `sys_joy_com_flags` | `sys_sdcard_ctrl1` |
| `$06` | `sys_sdcard_ctrl2` | `sys_sdcard_ctrl2` |
| `$07` | `sys_vreg_read` (video status) | `sys_timer` |
| `$08` | `sys_audio_flags` | `sys_audio_enable` |
| `$09` | `sys_hw_flags` | `sys_hw_settings` |
| `$0A` | `sys_spi_port` (SD data in) | `sys_spi_port` (SD data out) |
| `$0B` | `sys_alt_write_page` | `sys_alt_write_page` |
| `$0C` | - | `sys_baud_rate` |
| `$0D` | `sys_eeprom_byte` | `sys_pic_comms` |
| `$0E` | `sys_io_pins` | `sys_io_pins` |
| `$0F` | - | `sys_io_dir` |
| `$10-$1F` | - | audio channels 0-3: `audchanN_loc` (16), `_len` (16), `_per` (16), `_vol` (8); N = (port-$10)/4 |
| `$20` | `sys_low_page` | `sys_low_page` |
| `$21` | - | `sys_vram_location` |
| `$22` | - | `sys_audio_panning` (`aud_panning`) |
| `$24-$27` | - | `audchan0_loc_hi` ... `audchan3_loc_hi` |
| `$28` | `sys_mult_read_lo` | `sys_mult_write_lo` |
| `$29` | `sys_mult_read_hi` | `sys_mult_write_hi` |
| `$2A` | - | `sys_mult_index` |

### Bit details

**`$00` sys_mem_select** (R/W)
- 3:0 upper 32 KB page (§3.1; 0 and 1 = `$08000`)
- 4: writes to `$8000-$FFFF` go to the page in port `$0B` bits 3:0 (alternate write page)
- 5: Direct Video Write mode (all writes to VRAM)
- 6: video RAM window on (in DVW mode: 1 = exclude `$0000-$0FFF`)
- 7: sprite RAM window on at `$1000-$1FFF` (writes; ignored in DVW mode)

**`$01` read sys_irq_ps2_flags**: 0 keyboard IRQ flag, 1 mouse IRQ flag, 2 timer IRQ flag, 3 video
IRQ flag, 4 keyboard clock line, 5 keyboard data line, 6 mouse clock line, 7 mouse data line.

**`$01` write sys_irq_enable**: 0 keyboard, 1 mouse, 2 timer, 3 video (raster), 4 audio (since
OSCA v675; before: bit 3), 5 unused, 6 serial, 7 legacy master enable (not needed; see §11).

**`$02` write sys_clear_irq_flags** (1 = clear): 0 keyboard, 1 mouse, 2 timer, 3 unused, 4-7 audio
loop flags of channels 0-3. The video IRQ flag is cleared by writing `$80` to `vreg_rasthi`; the
serial flag by reading port `$04`.

**`$03` write sys_ps2_joy_control**: 0 joystick port select (0 = port A, 1 = port B), 4-7 pull the
keyboard clock / keyboard data / mouse clock / mouse data line low (1 = pull down). Holding the
clock low blocks the device; used to send commands to the keyboard / mouse.

**`$05` read sys_joy_com_flags**: 0 up, 1 down, 2 left, 3 right, 4 fire 1, 5 fire 2 (1 = pressed,
of the port selected in `$03` bit 0), 6 serial byte received, 7 serial transmitter busy.

**`$05` write sys_sdcard_ctrl1**: 6 enable FPGA -> SD data output, 7 SPI speed (0 = 250 kHz,
1 = 8 MHz). **`$06` sys_sdcard_ctrl2**: 2 SD /CS (active low), 3 SD /power (active low).

**`$07` read sys_vreg_read** (same as memory `$700`):
- 0: last line of the frame (VRT)
- 1: X inside the display window (1 = display, 0 = border)
- 2: Y inside the display window
- 3: raster IRQ status (set when the line counter matches `vreg_rastlo/hi`)
- 4: blitter or line draw busy
- 5: 60 Hz mode (VGA jumper and 50 Hz not forced, or NTSC)
- 6: bit 0 of the scanline counter (changes at every line)
- 7: interlace field (1 = long field)

**`$07` write sys_timer**: reload value; the timer counts up at 62.5 kHz and interrupts on
overflow, then reloads (period = 256 - value ticks of 16 us). Writing sets the count at once.

**`$08` read sys_audio_flags**: 0-3 channel 0-3 playing, 4-7 channel 0-3 looped (clear with
`$02` bits 4-7). **`$08` write sys_audio_enable**: 0-3 play channel 0-3 (1 = play, 0 = stop).

**`$09` read sys_hw_flags**: 7 hardware version word bit (select the bit 0-15 with B, using
`IN A,(C)` with C = `$09`), 6 SD serializer busy, 5 video jumper (0 = TV, 1 = VGA), 4 EEPROM byte
ready, 3 PIC RB7. **`$09` write sys_hw_settings**: 0 NMI button off, 1 reset button off, 3 force
VGA to 50 Hz.

**`$0A` sys_spi_port**: write a byte to send it to the SD card (MSB first, SPI mode 0); read the
byte received. Wait while `$09` bit 6 = 1.

**`$0B` sys_alt_write_page** (reset to 0 by the reset button):
- 3:0 page for upper writes when `$00` bit 4 is set
- 4: `$0000-$01FF`: writes to the palette, **reads from system RAM** (instead of the ROM)
- 5: "any page mode": upper page selection 0 = system RAM `$00000`
- 6: `$0000-$01FF` is plain system RAM (read and write); ignored if bit 4 is set
- 7: `$0200-$07FF` is plain system RAM (video registers, maths table, sprite registers hidden; the
  status register is still readable at port `$07`)

**`$0C` write sys_baud_rate**: bits 1:0 = 0: 57600, 1: 115200 (power-up and FLOS default),
2: 14400, 3: 28800.

**`$0D`**: PIC communication (EEPROM access, FPGA reconfiguration); used by FLOS utilities only.

**`$0E` sys_io_pins**: 0-2 I/O pins A-C (direction in `$0F`: 0 = output, 1 = input), 6 reset
button, 7 NMI button (readable when disabled in `$09`).

**`$20` sys_low_page**: bits 3:0 page at `$0000-$7FFF` (FLOS keeps 0).

**`$21` sys_vram_location**: bits 2:0 video window position (§3.3).

**`$22` sys_audio_panning**: bits 3:0 channels to the right, bits 7:4 channels to the left (bit n /
n+4 = channel n; both set = both sides). Default `%01011010`: channels 0, 2 left; 1, 3 right.

---

## 5. Video

All video registers live in Z80 memory at `$0200-$07FF` and are **write-only** (except the status
register at `$700` and the maths result at `$704`). Keep copies in RAM if you need their values.
Full list: §17.

### 5.1 Raster, timing and the line counter

- PAL: 312 lines per frame, 1024 clocks (16 MHz) per line, 50.08 Hz. VGA (jumper) / NTSC:
  262 lines, 1016 clocks, 60.1 Hz; VGA shows each line twice (31.5 kHz). Interlace: 312 / 313.
- The **line counter** used by the raster IRQ, sprite Y, the LineCop and the display window starts
  about 16 lines above the first visible line. **[measured]** On a PAL TV the visible part is
  roughly counter 7-278 (hardware lines 28-299; the counter is 21 less than the hardware line); the
  last line of the frame (VRT, status bit 0) is counter 290. Plan for 50 Hz and 60 Hz if both
  matter: test status bit 5 and adjust windows, sprite and LineCop lines.
- Pixels: 8 MHz in TV mode (about 368 visible per line); the horizontal counter runs 0-511 and the
  TV shows roughly 96-496.
- Each line is built into a buffer during one line and shown during the next. Palette writes show
  at once (on the line being output), and so does the wide left border (`$201` bit 1); changes to
  `vreg_vidctrl` bits 0 / 5 / 7, the live palette selection and the window's right edge take effect from the next line.
- Each line starts with the audio DMA (~20 clocks, CPU stopped), then the LineCop (CPU stopped while
  it runs), then the CPU. The display fetch has its own bus: the CPU only waits if it touches video
  or sprite RAM while the hardware reads it. Dual-playfield tilemaps are the most demanding.

### 5.2 Display window

`vreg_window_size` (`$202`) sets the window edges in steps; which pair depends on bit 2 of
`vreg_rasthi` (`$204`) written just before:

```asm
        xor a
        ld (vreg_rasthi),a          ; bit 2 = 0: next write = Y start (7:4) / Y stop (3:0)
        ld a,$5a
        ld (vreg_window_size),a     ; 200 lines
        ld a,%00000100
        ld (vreg_rasthi),a          ; bit 2 = 1: next write = X start (7:4) / X stop (3:0)
        ld a,$8c
        ld (vreg_window_size),a     ; 320 pixels
```

- X: left edge = X_START x 16, right edge = 256 + X_STOP x 16 (horizontal counter);
  **width = 256 + 16 x (X_STOP - X_START)**. X_START below 5 is off the visible screen.
  `$8C` = 320 pixels centred; `$7E` = 368. (The manual's table jumps from 432 to 464 at X_STOP = C;
  the emulator uses the formula.)
- Y: top = Y_START x 8, bottom = 160 + Y_STOP x 8 (line counter);
  **height = 160 + 8 x (Y_STOP - Y_START)**. Y_START below 2 is above the screen.
  `$5A` = 200 lines centred (PAL); `$2E` = 256 lines (top 16, bottom 272).
- Outside the window the border shows palette entry 0. Sprites are hidden in the border.
- `vreg_rasthi` is also the raster IRQ register: write `vreg_rastlo` / `vreg_rasthi` for the IRQ
  line afterwards (bit 0 = line bit 8, bit 2 = window select, bit 7 = clear the video IRQ).

### 5.3 Palette

- 256 entries x 16 bits at `$0000-$01FF` (write-only; reads there return the ROM): entry n at
  `$0000 + 2n`, little endian, `%0000RRRRGGGGBBBB`. Example: `ld hl,$0F0F` / `ld ($0000),hl` =
  entry 0 magenta.
- Two palettes, A and B. `vreg_palette_ctrl` (`$20F`, **bit 7 must be 0**, else it is
  `linecop_addr2`): write `0` = show A, `1` = show B, `2` = CPU / LineCop writes go to A, `3` =
  writes go to B. Set both with two writes. The shown palette changes at the next line, the write
  target at once. Use B to prepare colours while A is shown (or for LineCop effects).
- Entry 0 = border colour (and the background where pixels are 0).
- In hi-res mode only 16 colours: each byte gives two pixels (bits 7:4 left, 3:0 right).

### 5.4 Video control registers

**`$200` vreg_xhws**: bits 3:0 = playfield A / bitmap fine X scroll (0-15 pixels to the right);
bits 7:4 = playfield B (tile mode). No effect in chunky mode.

**`$201` vreg_vidctrl**, bitmap mode (bit 0 = 0):
- 7: chunky (1 byte = 1 pixel) instead of planar
- 6: flood mode (chunky): each pixel is XORed with the previous; the value resets to 0 each line
- 5: use bitplane location set B (0 = A)
- 3: horizontal pixel expand (chunky; width in `$203`)
- 2: video off (colour 0 everywhere except sprites)
- 1: wide left border (hide the first 16 pixels, for X scrolling)
- 0: 0 = bitmap, 1 = tilemap

Tilemap mode (bit 0 = 1): 7 dual playfield, 6 playfield B map buffer, 5 playfield A map buffer,
4 legacy: playfield B tile set / extended: definition swap (`$00000-$3FFFF` <-> `$40000-$7FFFF`),
3 legacy: playfield A tile set / extended: tile size (0 = 16x16, 1 = 8x8), 2 video off, 1 wide left
border.

**`$203` vreg_yhws_bplcount**: planar: bits 2:0 = number of bitplanes - 1 (bit 7 = 0); chunky:
bits 2:0 = pixel width - 1 (1-8, with `$201` bit 3); tilemap: bits 3:0 = Y scroll 0-15 of playfield
A (bit 7 = 0) or B (bit 7 = 1).

**`$20C` vreg_ext_vidctrl**: 3 hi-res 16-colour mode (TV only), 2 interlace (TV only), 1 swap
playfield priority (1 = B behind A), 0 extended tile indexes.

**`$206` vreg_vidpage**: bit 7 = 0: bits 5:0 = video page in the CPU window (DVW: bits 5:3 =
64 KB page); bit 7 = 1: bits 4:0 = sprite RAM page.

### 5.5 Bitmap modes and bitplane location registers

Display data addresses: 16 location registers of 4 bytes at `$240-$27F`, set A (`bitplane0a_loc` =
`$240` ... `bitplane7a_loc` = `$25C`) and set B (`bitplane0b_loc` = `$260` ... `$27C`); `$201`
bit 5 chooses the set.

| Byte | Meaning |
|---|---|
| +0, +1, +2 | VRAM address bits 7:0, 15:8, 18:16 |
| +3 of an even plane (`$243` = `bitplane_reset`) | write: reset the internal offset counter (from the next line); **[measured]** a tilemap also starts again with its first line (plus Y scroll) |
| +3 of an odd plane (`$247` = `bitplane_modulo`) | modulo: **words** to skip at the end of each line (0-192); `$FF` = reset the offset every line (repeat one line) |

There is one offset counter shared by all planes; it starts at 0 each frame and advances each line
by the bytes fetched per plane (plus the modulo), so the location registers are set once per frame.

- **Chunky**: only `bitplane0a_loc` / `bitplane0b_loc` is used. A 320-pixel window reads 320 bytes
  per line; with modulo 0 a 320x200 screen is 64000 bytes from the start address. Pixel (x, y) =
  start + y x 320 + x.
- **Planar**: up to 8 planes, each at its own location; pixel colour bit n comes from plane n, 1 bit
  per pixel, MSB = leftmost. A 320-pixel line is 40 bytes per plane. Fine X scroll with `$200`.
- **[measured]** A LineCop write to a location register takes effect from the line it is written
  on; pixels fetched before it (start of the line) come from the old address. Switching sets
  (`$201` bit 5) is clean (next line).

### 5.6 Tilemap modes

Legacy tile mode (`$20C` bit 0 = 0): 16x16 tiles, 1-byte indexes, 32-byte map lines, maps of 16
rows (256 lines; with Y scroll keep the window at most 240 lines).

| VRAM | Legacy use |
|---|---|
| `$00000-$001FF` | playfield A map buffer 0 |
| `$00200-$003FF` | playfield A map buffer 1 |
| `$00400-$005FF` | playfield B map buffer 0 |
| `$00600-$007FF` | playfield B map buffer 1 |
| `$00800-$0FFFF` | tile set A (tiles 8-255; 0-7 overlap the maps) |
| `$10000-$1FFFF` | tile set B (tiles 0-255) |

Tile definitions: 256 bytes for 16x16 (64 for 8x8), 1 byte per pixel, left to right, top to bottom.
Pixel 0 of playfield A shows playfield B (or the background) when dual playfield is on.

Extended tile mode (`$20C` bit 0 = 1): 2-byte indexes, bit 6 of the high byte = X mirror, bit 7 = Y
flip; 2048 16x16 or 8192 8x8 tiles from VRAM `$00000`; maps at `$70000-$73FFF`, low bytes and high
bytes in separate tables:

- 16x16 tiles (32-byte map lines, 16 rows): low bytes of playfield A buffer 0/1 at `$70000` /
  `$70200`, playfield B buffer 0/1 at `$70400` / `$70600`; high bytes at the same offsets + `$800`.
  (The manual's table here is garbled; this is the emulator's reading. Unverified on hardware.)
- 8x8 tiles (64-byte map lines, 32 rows; with Y scroll keep the window at most 248 lines):
  A buf 0 low `$70000`, high `$70800`; A buf 1 low `$71000`, high `$71800`; B buf 0 low `$72000`,
  high `$72800`; B buf 1 low `$73000`, high `$73800`.

Scrolling: 0-15 pixel offsets per playfield (`$200`, `$203`), then move the map by whole tiles.

---

## 6. Sprites

- Definitions: sprite RAM (128 KB = 512 blocks of 256 bytes), 16 pixels wide, 1 byte per pixel,
  left to right, top to bottom; colour 0 = transparent. Taller sprites continue into the following
  blocks.
- Registers: `$400-$5FB`, 4 bytes per sprite, 127 sprites (write-only):

| Offset | Meaning |
|---|---|
| +0 | X bits 7:0 |
| +1 | bits 7:4 height in 16-line blocks (0 = 240 lines); 3 X mirror; 2 definition bit 8; 1 Y bit 8; 0 X bit 8 |
| +2 | Y bits 7:0 |
| +3 | definition block bits 7:0 |

- **Coordinates**: the window's left pixel is X = X_START x 16 - 1, its top line is
  Y = Y_START x 8 + 1. Example: window `$8C` / `$5A` (X_START 8, Y_START 5): top-left corner at
  X = 127, Y = 41. Parts in the border are hidden.
- **`$207` vreg_sprctrl**: 0 sprites on; 1 priority interleave (masks below); 2 register bank for
  double-buffering (0 = `$400-$4FB`, 1 = `$500-$5FB`); 3 double-buffer mode (2 x 63 sprites);
  4 "modify colour MSBs"; 5 "matte mode"; 6 "fix colours low" (show only colours 0-127); 7 = 0.
- Up to 55 sprites on one line. Unused registers: zeroed registers are 240 lines tall at X 0, which is
  hidden in the border, but set them deliberately.
- Priority (`$207` bit 1 = 1): background colours are in 16 groups of 16; mask registers at
  `$280-$28F` (one per group, `$280` = colours 0-15 ... `$28F` = 240-255): bit 0 = mask for sprite
  pixels with colour bit 7 = 0, bit 1 = for bit 7 = 1; 1 = that background group is in front of the
  sprite. Default: groups `$80-$FF` cover sprite colours `$00-$7F`.
- Modify colour MSBs (`$207` bit 4): register +1 bit 7 becomes the sprite's colour bit 7 (priority
  level); height uses bits 6:4 (16-112 or 240). Fix colours low then shows colours 1-127.
- Matte mode (`$207` bit 5): register +1 bit 6 forces all non-zero pixels to colour 127 or 255
  (hit flash); height bits change (see the manual's combinations: 16/32/48/64 and 128-176).
- Sprites are built one line ahead like the bitmap: a LineCop colour change for a sprite's top row
  at Y = N waits for line N + 1.
- Overlap between sprites: the higher-numbered sprite is drawn on top in the emulator (unverified).

---

## 7. LineCop (raster co-processor)

A program of 16-bit instructions (little endian) in **system RAM**, run on chosen lines by DMA
(the CPU is stopped while it runs).

| Bits 15-12 | Instruction |
|---|---|
| `11xx` | **wait** for line L (bits 8:0); 2 clocks |
| `10xx` | **select** register R (bits 10:0, `$000-$7FF`: palette, video registers, sprite registers...); 2 clocks |
| `0abc` | **write** data D (bits 7:0) to the selected register; 3 clocks. a (bit 14): then select R + 1; b (bit 13): then wait for the next line; c (bit 12): then restart the program |

Example: background colour white on line `$50` only (entry 0 = `$000` / `$001`):

```
$C050  wait line $50
$8000  select $000
$40FF  write $FF (low byte), select $001
$20FF  write $FF (high byte), wait for the next line
$8000  select $000
$4000  write $00, select $001
$0000  write $00
$C1FF  wait for line $1FF: never comes = end
```

Start / stop:

```asm
        ld a,%10000000 + addr_bits_18_16   ; bit 7 = 1: linecop_addr2 (else it's palette ctrl)
        ld (linecop_addr2),a               ; $20F
        ld a,addr_bits_15_8
        ld (linecop_addr1),a               ; $20E
        ld a,addr_bits_7_0 + 1             ; even address; bit 0 = 1 = run. Write this LAST.
        ld (linecop_addr0),a               ; $20D
        ...
        xor a
        ld (linecop_addr0),a               ; stop
```

- The program restarts from the address registers at the end of every frame and on a write with
  bit 12. It can rewrite its own address registers (page flipping, list cycling).
- End every program with `$C1FF`. Never wait for line 0 (the counter stays at 0 for several lines:
  multiple false matches).
- If a line's LineCop work doesn't finish within the line, it stops until the next frame.
  **[measured]** 320 writes on one line fit, 340 don't (1024 clocks less the audio DMA).
- **[measured]** Never wait for the line the LineCop is already on: that wait has missed its line and
  lasts until the next frame. After a write with bit 13 the next line is the current one, too.
- It writes hardware registers only, never system RAM (port `$0B` bit 7 doesn't matter to it).
- **[measured]** With the same "wait L": a palette write shows on screen from one line earlier than
  a bitplane location write, which shows one line earlier than a video mode change. In full, in
  picture lines (a window that starts at line 40 has its first picture line at 40):

  | Written after "wait L" | shows from line |
  |---|---|
  | palette entries, hi-res (`$20C` bit 3), wide left border (`$201` bit 1) | L - 2 |
  | bitplane locations, `$201` bits 3 (pixel expand), 4 (definition swap), 6 (playfield B buffer), palette selection (`$20F`) | L - 1 |
  | `$201` bits 0, 5, 7 (mode, set / buffer, chunky / dual) and 2 (video off), offset reset (`$243`), fine scroll (`$200`) | L |

  So a clean change of mode in the middle of the picture needs a few lines with video off.
- **[measured]** Change the wide left border at least one line before the first line that has to be
  right: on the hardware (not in the emulator), a change while that line is being fetched shifted
  a chunky picture by 16 pixels.
- Under FLOS, the program can sit in `$5000-$7FFF` (system RAM = Z80 address, low page 0).
- The emulator warns about LineCop lists that go wrong on real hardware: too much work on a line, a wait
  for the line it is already on, a wait for line 0. The menu bar shows a new warning, the debugger's
  LineCop tab lists them all, and `osca_headless` prints them at the end (`warning: LineCop $...`).

Example: [`docs/examples/linecop.asm`](examples/linecop.asm).

---

## 8. Blitter

Copies a rectangle within video RAM (any address `$00000-$7FFFF`), 1 byte per 2 clocks (LDIR: 21
clocks per byte). It pauses during the display fetch; the CPU keeps running unless it touches video
RAM.

| Address | Register |
|---|---|
| `$210-$211` | `blit_src_loc` source address bits 15:0 |
| `$212-$213` | `blit_dst_loc` destination address bits 15:0 |
| `$214` | `blit_src_mod` source modulo bits 7:0 (added at the end of each line) |
| `$215` | `blit_dst_mod` destination modulo bits 7:0 |
| `$216` | `blit_height` lines - 1 |
| `$217` | `blit_width` bytes per line - 1; **writing it starts the blit** |
| `$218` | `blit_misc`: 7 skip zero source bytes (transparency); 6 direction (1 = ascending, 0 = descending); 5 / 4 legacy destination / source address bit 16 (OR'd; write 0 when using `$219`/`$21A`); 3 / 2 destination modulo bits 9 (sign) / 8; 1 / 0 source modulo bits 9 (sign) / 8 |
| `$219` | `blit_src_msb` source address bits 18:16 |
| `$21A` | `blit_dst_msb` destination address bits 18:16 |

- Wait for status bit 4 (port `$07`) = 0 before changing modulos, width, misc or starting a blit
  (it is also the line draw's busy flag).
- Registers keep their values after a blit (only the width has to be rewritten to start again).
- Modulos are 10-bit signed; in descending mode their effect is reversed.

```asm
wait:   in a,(sys_vreg_read)
        bit 4,a
        jr nz,wait
        ld hl,$0000
        ld (blit_src_loc),hl        ; from VRAM $00000
        xor a
        ld (blit_src_msb),a
        ld (blit_src_mod),a
        ld hl,$8000
        ld (blit_dst_loc),hl        ; to VRAM $08000
        xor a
        ld (blit_dst_msb),a
        ld (blit_dst_mod),a
        ld a,%01000000              ; ascending, no transparency
        ld (blit_misc),a
        ld a,64-1
        ld (blit_height),a
        ld a,256-1
        ld (blit_width),a           ; go: 64 lines x 256 bytes
```

---

## 9. Line draw

Hardware Bresenham lines into a chunky bitmap, 1 pixel per 2 clocks, sharing video RAM with the
blitter (not both at once).

**Once per window size**, the offset table (`linedraw_lut0-7`, words at `$230-$23E`), W = bytes per
bitmap line:

| Register | Value |
|---|---|
| `$230` lut0 | `-W + 1` (65536 - W + 1) |
| `$232` lut1 | `-W - 1` |
| `$234` lut2 | `W + 1` |
| `$236` lut3 | `W - 1` |
| `$238` lut4 | `1` |
| `$23A` lut5 | `-1` (65535) |
| `$23C` lut6 | `-W` |
| `$23E` lut7 | `W` |

**Per line** (words; set 1 at `$220-$227`, set 2 at `$228-$22F`):

| Register | Value |
|---|---|
| `$220` reg0 | 2 x (\|dy\| - \|dx\|), or 2 x (\|dx\| - \|dy\|) when \|dy\| >= \|dx\| |
| `$222` reg1 | 2 x \|dy\|, or 2 x \|dx\| when \|dy\| >= \|dx\| |
| `$224` reg2 | start address in VRAM, bits 15:0 (start = y x W + x + bitmap address) |
| `$226` reg3 | 15: address bit 16 (legacy, OR'd with bit 9); 14: \|dy\| >= \|dx\|; 13: line goes **down** the screen; 12: line goes **left**; 11:9: address bits 18:16; 8:0: length |

- Colour: `$20B` `linedraw_colour` (one register for both sets; don't change it during a line).
- Write reg3 **last, as a word** (`ld ($226),hl`): **[measured]** the line starts on the write of
  its high byte (the manual says the low byte; a 16-bit write covers both).
- **[measured]** Length = number of pixels plotted, from the start point; the end point is not
  drawn. Use max(\|dx\|, \|dy\|) (+1 to include the end point). 0 = nothing.
- **[measured]** Bit 13 set = the line moves towards higher addresses (down); the manual calls it
  "dy negative" (y axis pointing up).
- Two register sets: load set 2 while set 1 draws (start it by writing reg7 at `$22E`). Check status
  bit 4 only before writing reg3 / reg7 or the colour.

---

## 10. Audio

Four channels play signed 8-bit samples from **system RAM** by DMA (ignoring all paging), like the
Amiga.

| Port | Register |
|---|---|
| `$10 + 4n` | `audchanN_loc`: sample address / 2, bits 16:1 (16-bit: `OUT (C),A` with B = high byte) |
| `$11 + 4n` | `audchanN_len`: length in words (bytes / 2; max 64 K words = 128 KB) |
| `$12 + 4n` | `audchanN_per`: period = 16,000,000 / sample rate (16-bit) |
| `$13 + 4n` | `audchanN_vol`: volume `$00-$40` (linear) |
| `$24 + n` | `audchanN_loc_hi`: sample address bits 18:17 (bits 1:0) |
| `$08` | write: bit n = play channel n; read: bits 0-3 playing, 4-7 looped |
| `$22` | panning (§4) |

- Samples must start on an even address and have an even length.
- Period: 22050 Hz -> 725; minimum about 512 (~31 kHz). A tone: period = 16,000,000 / (samples per
  cycle x frequency).
- A playing channel loops: when the length runs out it reloads location and length (the values
  written last) and sets its loop flag. Volume and period can change at any time; new location /
  length take effect at the next loop.
- Start-up order (the hardware prefetches samples once per line):
  1. wait for a new line (status bit 6 changes);
  2. stop the channel, write location, length, period, volume;
  3. wait at least one more line;
  4. start the channel.
- Long sounds: start buffer 1, write buffer 2's location / length at once (taken at the first
  loop), enable the audio IRQ (`$01` bit 4); in the handler check `$08` bits 4-7, write the next
  buffer, clear the flags (`$02` bits 4-7).

```asm
        ld hl,sample/2
        ld b,h
        ld a,l
        ld c,audchan0_loc
        out (c),a                   ; 16-bit write: B = high byte, A = low byte
```

Example: [`docs/examples/sound.asm`](examples/sound.asm).

---

## 11. Interrupts, timer, maths unit

### 11.1 Interrupts

- IM 1: every interrupt jumps to `$0038`, where the ROM has `JP $0A00`; NMI: `$0066` -> `JP $0A03`.
  FLOS puts `JP handler` at `$0A00` / `$0A03`; programs change the target at `irq_vector` (`$0A01`) /
  `nmi_vector` (`$0A04`), or page the ROM out (port `$0B`) and own `$0038` / `$0066` directly.
- Sources (port `$01` write, 1 = enabled): 0 keyboard byte, 1 mouse byte, 2 timer overflow, 3 video
  (raster line match), 4 audio loop, 6 serial byte received.
- Flags (port `$01` read bits 0-3; audio = `$08` bits 4-7; serial = `$05` bit 6). Clear: keyboard /
  mouse / timer / audio with port `$02`; video by writing `$80` to `vreg_rasthi`; serial by reading
  port `$04`. **A handler must clear every flag it enabled, or it is re-entered forever.**
- Raster IRQ: line in `vreg_rastlo` (`$205`, bits 7:0) and `vreg_rasthi` (`$204`, bit 0 = bit 8);
  use 1-311 (PAL) / 1-261 (60 Hz), never 0.
- Legacy: before OSCA v675 the audio IRQ was enable bit 3 and bit 7 was a master enable; old
  programs (e.g. `PT3PLAY.EXE`, which writes `$88`) misbehave on v675+. Old code may also enable the
  video IRQ with `sys_irq_enable` bit 7 + `vreg_rasthi` bit 1; v676 still honours that, new code
  uses bit 3.

Custom handler that keeps FLOS's keyboard (and mouse) handling:

```asm
        di
        ld hl,(irq_vector)
        ld (old_irq),hl
        ld hl,my_irq
        ld (irq_vector),hl
        ld a,%00000101              ; keyboard + timer (add bit 1 if the mouse driver is on)
        out (sys_irq_enable),a
        ei
        ...
my_irq: push af                     ; save every register you (or the calls) touch
        push bc
        push hl
        in a,(sys_irq_ps2_flags)
        bit 0,a
        call nz,kjt_keyboard_irq_code   ; reads the key, clears its flag (saves its registers)
        in a,(sys_irq_ps2_flags)
        bit 1,a
        call nz,kjt_mouse_irq_code      ; same for the mouse
        in a,(sys_irq_ps2_flags)
        bit 2,a
        jr z,no_timer
        ; ... timer work ...
        ld a,%00000100
        out (sys_clear_irq_flags),a
no_timer:
        pop hl
        pop bc
        pop af
        ei
        reti
```

Restoring: `di`, switch your sources off (`out (sys_irq_enable),%00000001`, plus bit 1 if the mouse
was on), clear their flags, put the old vector back, `ei` (or call `kjt_flos_settings`, which also
restores FLOS's IRQ enables). FLOS's handler only clears keyboard / mouse flags.

### 11.2 Timer

Port `$07` write: reload value. Ticks every 16 us (62.5 kHz); on overflow it sets flag 2 and
reloads: period = (256 - value) x 16 us (value 0 = 4.096 ms). Clear the flag with
`out (sys_clear_irq_flags),%00000100`. FLOS's `kjt_timer_wait` (A = n x 16 us) uses it.

### 11.3 Maths unit

- 256 signed 16-bit table entries `mult_table` (`$600-$7FF`, write-only), multiplier `mult_write`
  (`$208`, signed word), index `mult_index` (`$20A`); result `mult_read` (`$704`, read) =
  bits 29:14 of table[index] x multiplier, i.e. (table x mult) / 16384. Also on ports `$28/$29`
  (read result / write multiplier) and `$2A` (index).
- Scaling: table[0] = value, multiplier = factor 0-16384 -> value x factor / 16384.
- Sine: table = 256 sine values x 16384; multiplier = r, index = angle -> r x sin(angle).
- Lookup: multiplier = 16384 -> result = table[index].

---

## 12. Keyboard, mouse, joysticks, serial, SD card, misc

### 12.1 Keyboard

PS/2, scancode set 2. Each received byte sets flag `$01` bit 0 (and holds the keyboard clock low
until the flag is cleared); read port `$02`, then clear with `$02` bit 0.

Under FLOS use the kernal: `kjt_get_key` (A = scancode or 0, B = ASCII or 0; no waiting),
`kjt_wait_key_press`, `kjt_get_key_mod_flags`. FLOS buffers 16 **key presses** only (no releases,
except that it tracks shift / ctrl / alt / GUI), and drops the `$E0` prefix, so cursor keys arrive
as up `$75`, down `$72`, left `$6B`, right `$74` (same as keypad 8/2/4/6).

For games that need held keys, handle the keyboard interrupt yourself: read `$02`; `$F0` means the
next code is a release; `$E0` / `$E1` prefix extended keys.

Common scancodes: Esc `$76`, Enter `$5A`, Space `$29`, Backspace `$66`, Tab `$0D`, L-Shift `$12`,
R-Shift `$59`, Ctrl `$14`, Alt `$11`, F1 `$05`, F2 `$06`, F3 `$04`, F4 `$0C`, F5 `$03`, F6 `$0B`,
F7 `$83`, F8 `$0A`, F9 `$01`, F10 `$09`, F11 `$78`, F12 `$07`; A `$1C`, B `$32`, C `$21`, D `$23`,
E `$24`, F `$2B`, G `$34`, H `$33`, I `$43`, J `$3B`, K `$42`, L `$4B`, M `$3A`, N `$31`, O `$44`,
P `$4D`, Q `$15`, R `$2D`, S `$1B`, T `$2C`, U `$3C`, V `$2A`, W `$1D`, X `$22`, Y `$35`, Z `$1A`;
1 `$16`, 2 `$1E`, 3 `$26`, 4 `$25`, 5 `$2E`, 6 `$36`, 7 `$3D`, 8 `$3E`, 9 `$46`, 0 `$45`.

`kjt_get_key_mod_flags` bits: 0 left shift, 1 ctrl, 2 left GUI, 3 alt, 4 right shift, 5 right GUI,
6 apps.

### 12.2 Mouse

PS/2 mouse, 3-byte packets, flag `$01` bit 1, data port `$03`. Under FLOS: run `MOUSE` (or call
`kjt_enable_mouse` with HL = X range, DE = Y range after detecting it), then `kjt_get_mouse_position`
(HL = x, DE = y, A = buttons) or `kjt_get_mouse_motion` (relative). FLOS doesn't draw a pointer:
use a sprite.

### 12.3 Joysticks

Two ports, read one at a time: `out (sys_ps2_joy_control),0` (port A) or `1` (port B), then
`in a,(sys_joy_com_flags)`: bit 0 up, 1 down, 2 left, 3 right, 4 fire 1, 5 fire 2; 1 = pressed.
(Keep bits 4-7 of port `$03` at 0 when you write it.)

### 12.4 Serial port

- Port `$04`: write to send (wait while `$05` bit 7 = 1); read the received byte when `$05` bit 6 =
  1 (reading clears it). One byte of buffering, no flow control: a byte that isn't read before the
  next arrives is lost.
- Speed: port `$0C` (115200 default; FLOS `BAUD` command). 8N1.
- Kernal: `kjt_serial_tx_byte`, `kjt_serial_rx_byte`, and the file transfer calls.
- **FLOS serial link protocol** (`RX`, `FRX`, `kjt_serial_receive_header/file`, PC tools such as
  `v6-send` / SerialTX): the sender sends a 256-byte header block: file name (16 bytes, space
  padded), 32-bit length (little endian), the text `Z80P.FHEADER`, zeros; then the file in 256-byte
  blocks, the last one padded with zeros. Every block is followed by its CRC-16 (CCITT, polynomial
  `$1021`, start `$FFFF`, low byte first). The receiver answers each block with `OK`; `WW` means
  wait; anything else is an error.

### 12.5 SD card

SPI on ports `$05`, `$06`, `$0A`, `$09` bit 6. Use FLOS's file system calls (§14.1) or
`kjt_read_sector` / `kjt_write_sector` (512-byte sectors, BC:DE = LBA). FLOS 6.14 understands FAT16
only (MBR partitions or a whole-card FAT16), 8.3 names, and doesn't notice card swaps (`MOUNT`).

### 12.6 Misc

- Hardware version: `kjt_get_version` (DE = OSCA version word, e.g. `$0676`; HL = FLOS version;
  B = PCB: 1 V6Z80P, 2 V6Z80P+, 3 V6Z80P+ v1.1).
- NMI: button on the expansion header (pin pulled low), disabled with `$09` bit 0. FLOS uses it to
  freeze a program and return to the prompt.

---

## 13. FLOS: the operating system

### 13.1 Overview

FLOS ("Freezer-Like OS") is a command line OS / machine-code monitor: a full-screen 40 x 25 text
editor where any line can be edited and re-entered. Numbers are hex without prefix. File names are
case-insensitive 8.3. Volumes `VOL0:`, `VOL1:` ... are FAT16 partitions of the SD card; each keeps
its own current directory.

Paths: `/` or `\` separator (leading = root), `..` parent, `VOLx:` volume, `%ABC` assigned path.
Max 38 characters per command line (FLOS 6.14 loses the rest); no spaces in names.

At start FLOS runs `BOOT_RUN.SCR` from the card's root if present. External commands are searched
for in the current directory and the paths in envars `%EX0`-`%EX9` (`%EX0` = `VOL0:/COMMANDS`).
Typing `NAME` runs `NAME.FLX` or `NAME.EXE`.

### 13.2 Internal commands

| Command | Use |
|---|---|
| `B [n]` | show / set the bank at `$8000-$FFFF` (0-`E`) |
| `C start end dest [bank]` | copy memory |
| `CD path` / `CD ..` / `CD /` / `CD` | change / show directory (doesn't switch volume) |
| `CLS` | clear screen |
| `COLOUR pen [paper border cursor]` | colours (pen `$nm`: n = background, m = foreground; others 12-bit RGB) |
| `D start end` | disassemble |
| `DEL file` | delete a file |
| `DIR [path]` | directory listing |
| `EXEC script` | run a script |
| `F start end byte` | fill memory |
| `FORMAT SD_CARD [label]` | format the whole card FAT16, no MBR |
| `G addr` | call address (`G 0` = reset) |
| `H start end bytes` / `H start end "text"` | search memory |
| `LB file [addr [bank]]` | load a file to memory (default `$5000`) |
| `M addr` | hex dump (editable) |
| `MD dir` / `RD dir` | make / remove directory |
| `MOUNT` | rescan drives (after a card change) |
| `R` | registers stored when the last program returned |
| `RN old new` | rename |
| `RX name addr [bank]` / `RX * addr` / `RX ! [args]` | receive by serial (to memory / and run) |
| `SB file addr len [bank]` | save memory to a file |
| `T addr` | text dump (editable) |
| `TX name addr len [bank]` | send memory by serial |
| `VOLx:` | switch volume |
| `: addr bytes`, `> addr "text"`, `< addr bytes` | poke bytes / text / bytes + disassemble |
| `?` | list commands |

External commands (`COMMANDS` folder): `ASSIGN`, `BAUD`, `BOOT`, `CALC`, `CHFNT`, `CMP`, `ECHO`,
`FINFO`, `FCOPY`, `FCMP`, `FMOVE`, `FRX`, `FTX`, `GOTO`, `HELP`, `IF`, `INPUTSTR`, `INPUTNUM`,
`KEYMAP`, `LCD` (LineCop disassembler), `LOADSPR`, `LOADVRAM`, `MONO`, `MOUSE`, `SAVEVRAM`, `SET`,
`STEREO`, `TYPE`, `VERS`, `VGA`. `HELP name` shows their documentation.

### 13.3 Environment variables and scripts

Up to 16 envars: name 1-4 characters, value 4 bytes (`SET NAME = 1234`, `SET NAME = "TEXT"`,
`SET NAME +`, `SET NAME #` deletes). FLOS sets `ERR` to a program's return code. `ASSIGN` stores
paths (`%XYZ`). Scripts (`EXEC`): one command per line, `;` comment, `[LABL]` labels, `GOTO`,
`IF ENV = value GOTO LABL`, `INPUTNUM`, `INPUTSTR`, `FINFO` (sets `FSIZ`); scripts can't run scripts;
Ctrl+C aborts.

### 13.4 Program conventions

**Load and entry**: a program loads at `$5000` (or where its header says) and is entered at its
first byte (or after the header) with:
- HL = command-line arguments (first non-space character after the name; points to 0 if none);
- A = volume and DE = directory cluster it was loaded from;
- IY = address of its 32-bit file length (IY+8 = its first cluster);
- upper bank 0 selected (or the header's bank); FLOS's stack (~250 bytes at `$0AFF` downwards; set
  your own if you need more).

Files longer than `$8000 - $5000` continue into bank 0 at `$8000`, then the next banks (wrapping to
`$8000`).

**Exit** (`RET` to FLOS):
- Z set: no message (`xor a` / `ret`).
- Z clear, A = error code: FLOS prints the message (§13.8); A = 0 with Z clear: driver error in B.
- A = `$FF`: restart FLOS (after a program that changed the display or VRAM `$10000-$1FFFF`).
- A = `$FE`: run the command string at HL.
- A is stored in envar `ERR`; FLOS restores the bank it had before.

To return without a restart after changing video registers, call `kjt_flos_settings` first (it
restores FLOS's video mode, palette, IRQ vectors / enables, clears the key buffer) - only valid if
VRAM `$10000-$1FFFF` is intact.

### 13.5 Location header (load elsewhere, truncate)

```asm
my_location equ $8000
my_bank     equ $01                 ; bank if the address is $8000-$FFFF
            org my_location
load_loc    db $ed,$00              ; header ID (a harmless Z80 instruction)
            jr exec_addr            ; skip the rest of the header
            dw load_loc             ; load address
            db my_bank              ; bank
            db 0                    ; 1 = truncate the load to the next 3 bytes
            dw 0                    ; load length bits 15:0
            db 0                    ; load length bits 23:16
exec_addr   ; program starts here
```

The program must be at or above `$5000`. `kjt_get_flos_bank` tells which bank FLOS had selected.

### 13.6 FLOS display (when you draw over it or want to restore it)

- 320 x 200 planar display at VRAM `$10000-$1FFFF`, 40 x 25 characters of 8 x 8.
- Palette A: entry 0 = border, 16 = paper, 17-31 = pens 1-15, 48 = cursor. `kjt_get_colours`
  returns the list paper, border, cursor, pens 1-15 (18 words). Pens: 0 transparent, 1 black,
  2 blue, 3 red, 4 magenta, 5 green, 6 cyan, 7 yellow, 8 white, 9 dark grey, A mid grey, B light
  grey, C orange, D light blue, E light green, F brown.
- A program that only prints text can leave the display alone. A program that uses its own video
  mode should restore with `kjt_flos_settings` (VRAM `$10000-$1FFFF` untouched) or exit with
  A = `$FF`.

### 13.7 File system errors

Kernal file calls return Z set on success, else A = code:

| Code | Meaning | Code | Meaning |
|---|---|---|---|
| `$01` | disk full | `$0E` | invalid volume |
| `$02` | file not found | `$13` | unknown / incorrect disk format |
| `$03` | (root) directory full | `$1B` | read beyond end of file |
| `$04` | not a directory (is a file) | `$22` | device not present |
| `$05` | directory not empty | `$23` | directory not found |
| `$06` | not a file | `$24` | end of directory |
| `$07` | file length is zero | `$2E` | device doesn't use an MBR |
| `$08` | address error (too big for memory) | | |
| `$09` | file name already exists | | |
| `$0A` | already at root | | |

### 13.8 Return codes shown by FLOS

`$01` Volume full, `$02` File not found, `$03` Dir full, `$04` Not a dir, `$05` Dir is not empty,
`$06` Not a file, `$07` File length is zero, `$08` Address out of range, `$09` Filename already
exists, `$0A` Already at root, `$0B` Unknown command, `$0C` Invalid hex, `$0D` No filename, `$0E`
Invalid volume, `$0F` Checksum bad, `$10` Bytes loaded, `$11` Comms error, `$12` Bad arguments,
`$13` Not FAT16, `$14` Serial time out, `$15` Filename too long, `$16` No start address, `$17` No
file length, `$18` Save aborted, `$19` Save error at destination, `$1A` Value out of range, `$1B`
Data after EOF request, `$1C` No end address, `$1D` No destination address, `$1E` Bad range, `$1F`
Missing arguments, `$20` OK, `$21` Invalid bank, `$22` Device not present, `$23` Dir not found,
`$24` End of dir, `$25` Filename mismatch, `$26` OS RAM protected, `$27` "?", `$28` No volumes,
`$29` None found, `$2A` Receive aborted, `$2B` Envar not found, `$2C` Envar file full, `$2D`
Aborted, `$2E` No MBR. `$80-$F0`: silent (only `ERR` is set).

### 13.9 FLOS internals (tables)

- Volume mount list (`kjt_get_volume_info`: HL = list, B = volumes, A = current): 16 bytes per
  volume: +0 present, +1 driver number, +4 capacity in sectors (3 bytes), +7 partition number, +8
  sector offset of the partition (32-bit).
- Device info (`kjt_get_device_info`: HL = table, DE = driver table, B = devices, A = driver): 32
  bytes per device: +0 driver number, +1 total sectors (32-bit), +5 hardware name (0-terminated).
- Driver table: 4 words (driver addresses; 0 = free slot for a user driver, then `MOUNT`). A driver:
  7-byte name + 0, `JP read_sector` (+8), `JP write_sector` (+11), get_id code (+14; returns BC:DE =
  sectors, HL = ID string). Labels `sector_buffer`, `sector_lba0`-`3`.

### 13.10 OS file (.OSF) header

`$00` "Z80P*OS*", `$08` 32-bit length (without the header), `$0C` CRC (CRC-16 CCITT as the serial
link), `$0E` offset from `$1000` to an ID string or 0. FLOS loads at `$1000`, entry `$1010`.

---

## 14. FLOS kernal calls (KJT) reference

Call by address: `call kjt_name`. The table is at `$1000 + offset` and never moves. Assume every
call changes all registers unless noted. **Never call the kernal with video RAM paged in at
`$2000` or the sprite window open** (except `kjt_page_out_video`). Banks are FLOS bank numbers
(§3.2). Transfers that pass `$FFFF` continue at `$8000` in the next bank.

### 14.1 File system

| Name | Addr | In | Out / notes |
|---|---|---|---|
| `kjt_check_volume_format` | `$1031` | - | error if the current volume isn't FAT16 |
| `kjt_change_volume` | `$1034` | A = volume | |
| `kjt_get_volume_info` | `$103A` | - | HL = mount list, B = count, A = current volume |
| `kjt_format_device` | `$103D` | A = device, HL = label | whole device, no MBR; then `kjt_mount_volumes` |
| `kjt_make_dir` | `$1040` | HL = name | in the current dir |
| `kjt_change_dir` | `$1043` | HL = name | into a subdirectory |
| `kjt_parent_dir` | `$1046` | - | |
| `kjt_root_dir` | `$1049` | - | |
| `kjt_delete_dir` | `$104C` | HL = name | must be empty |
| `kjt_open_file` (`kjt_find_file`) | `$104F` | HL = name | IX:IY = length, DE = first cluster; pointer = 0, read length = whole file |
| `kjt_load_file` | `$1052` | HL = name, IX = address, B = bank | whole file |
| `kjt_save_file` | `$1055` | HL = name, IX = address, B = bank, C:DE = length | new file only (`$09` if it exists) |
| `kjt_erase_file` | `$1058` | HL = name | |
| `kjt_get_total_sectors` | `$105B` | - | C:DE = sectors of the volume |
| `kjt_create_file` | `$106A` | HL = name | empty file |
| `kjt_write_to_file` | `$1073` | HL = name, IX = address, B = bank, C:DE = length | appends to an existing file |
| `kjt_read_from_file` | `$1079` | HL = address, B = bank | after `kjt_open_file`; reads the set length (default: all) from the pointer; pointer advances |
| `kjt_set_file_pointer` | `$107C` | IX:IY = offset | |
| `kjt_set_read_length` | `$107F` | IX:IY = bytes | set before every read |
| `kjt_dir_list_first_entry` | `$109D` | - | HL = name, IX:IY = size, B = 1 dir / 0 file; `$24` at the end |
| `kjt_dir_list_get_entry` | `$10A0` | - | same, current entry |
| `kjt_dir_list_next_entry` | `$10A3` | - | same, next entry |
| `kjt_get_dir_name` | `$10C7` | - | HL = name of the current dir |
| `kjt_store_dir_position` / `kjt_restore_dir_position` | `$10D6` / `$10D9` | - | legacy: use get / set dir cluster |
| `kjt_mount_volumes` | `$10DC` | A = 1: quiet | rescan devices |
| `kjt_get_device_info` | `$10DF` | - | HL = device table, DE = driver table, B = count, A = driver |
| `kjt_get_dir_cluster` | `$10EB` | - | DE = current dir cluster |
| `kjt_set_dir_cluster` | `$10EE` | DE = cluster | `$23` (and root) if invalid |
| `kjt_rename_file` | `$10F1` | HL = old, DE = new | files and dirs |
| `kjt_get_fs_vars_location` | `$1112` | - | HL = file system variables (pointer valid flag, pointer, length, bytes to go, clusters, address, bank) |
| `kjt_continue_file_read` | `$1115` | - | read on from where the last read ended |
| `kjt_set_load_address` | `$1118` | HL = address, B = bank | for `kjt_continue_file_read` |
| `kjt_parse_path` | `$111E` | HL = path | like `CD` (volume and dir) |

Typical load in parts:

```asm
        ld hl,name
        call kjt_open_file          ; Z: found, IX:IY = length
        jr nz,error
        ld ix,0
        ld iy,1024
        call kjt_set_read_length
        ld hl,buffer
        ld b,0                      ; bank (used above $8000)
        call kjt_read_from_file     ; reads 1024 bytes, pointer += 1024
```

### 14.2 Sectors

| Name | Addr | In | Out / notes |
|---|---|---|---|
| `kjt_read_sector` | `$10A9` | A = device, BC:DE = LBA | to the sector buffer (`$0800`) |
| `kjt_write_sector` | `$10AC` | A = device, BC:DE = LBA | from the sector buffer |
| `kjt_file_sector_list` | `$10FD` | A = sector in cluster (0 at start), DE = cluster | HL -> 4-byte LBA; A, DE updated for the next call |
| `kjt_get_sector_read_addr` | `$1103` | A = device | HL = read routine, DE = LBA variable, BC = buffer address variable |

### 14.3 Serial

| Name | Addr | In | Out / notes |
|---|---|---|---|
| `kjt_serial_receive_header` | `$1082` | HL = name (`*` = any), A = timeout s (bits 5:0), bit 6 Enter aborts, bit 7 Esc aborts | IX = header; errors `$07 $08 $0F $11 $14 $25 $2A` |
| `kjt_serial_receive_file` | `$1085` | HL = address, B = bank | after the header |
| `kjt_serial_send_file` | `$1088` | HL = name, IX = address, B = bank, C:DE = length | |
| `kjt_serial_tx_byte` | `$1097` | A = byte | keeps other registers |
| `kjt_serial_rx_byte` | `$109A` | A = timeout s + abort bits as above | carry clear: A = byte; set: A = `$14` timeout / `$2A` aborted |

### 14.4 Keyboard and mouse

| Name | Addr | In | Out / notes |
|---|---|---|---|
| `kjt_wait_key_press` | `$105E` | - | A = scancode, B = ASCII (0 if none) |
| `kjt_get_key` | `$1061` | - | A = scancode (0 = none), B = ASCII |
| `kjt_get_key_mod_flags` | `$10CA` | - | A = modifier bits (§12.1) |
| `kjt_get_key_buffer` | `$1106` | - | HL = write index variable (buffer is 32 bytes below), A = read index; equal = empty |
| `kjt_keyboard_irq_code` | `$1022` | - | FLOS keyboard IRQ code for custom handlers |
| `kjt_mouse_irq_code` | `$1100` | - | FLOS mouse IRQ code for custom handlers |
| `kjt_enable_mouse` | `$108B` | HL = X range, DE = Y range | |
| `kjt_get_mouse_position` | `$108E` | - | Z clear: no driver; HL = x, DE = y, A = buttons |
| `kjt_get_mouse_motion` | `$10E8` | - | HL = dx, DE = dy, A = buttons |

### 14.5 Text and display

| Name | Addr | In | Out / notes |
|---|---|---|---|
| `kjt_print_string` | `$1013` | HL = text, 0-terminated | `$0D` CR, `$0A` LF, `$0B` CR+LF; HL -> the 0; other registers kept |
| `kjt_clear_screen` | `$1016` | - | cursor to 0,0 |
| `kjt_wait_vrt` | `$101F` | - | waits for the last line of the frame; changes A only |
| `kjt_get_input_string` | `$102E` | A = max characters | HL = text, A = length (0 = Esc) |
| `kjt_set_cursor_position` | `$1094` | B = x, C = y | Z clear: out of range |
| `kjt_get_cursor_position` | `$10A6` | - | B = x, C = y |
| `kjt_plot_char` | `$10B2` | A = character, B = x, C = y | cursor doesn't move |
| `kjt_set_pen` | `$10B5` | A = `$nm` (n background, m foreground) | |
| `kjt_get_pen` | `$10BE` | - | A = pen |
| `kjt_draw_cursor` | `$10BB` | HL = cursor image offset (`$0000` none, `$085F` underscore, `$1800` block) | erase before printing |
| `kjt_scroll_up` | `$10C1` | - | |
| `kjt_flos_settings` (`kjt_flos_display`) | `$10C4` | - | restore FLOS video, palette, IRQs, key buffer |
| `kjt_get_display_size` | `$10CD` | - | B = 40, C = 25; keeps other registers |
| `kjt_get_charmap_addr_xy` | `$10D3` | B = x, C = y | HL = char map address |
| `kjt_get_colours` | `$1109` | - | HL = colour list (paper, border, cursor, 15 pens) |
| `kjt_set_colours` | `$110C` | HL = list of 18 words | until FLOS restarts |
| `kjt_patch_font` | `$110F` | A = character, HL = 8 bytes | |
| `kjt_hex_byte_to_ascii` | `$1025` | A = byte, HL = buffer | 2 characters at HL, HL += 2 |

### 14.6 Memory and banks

| Name | Addr | In | Out / notes |
|---|---|---|---|
| `kjt_page_in_video` | `$1019` | - | VRAM page (`vreg_vidpage`) at `$2000`; changes A |
| `kjt_page_out_video` | `$101C` | - | system RAM back at `$2000`; changes A |
| `kjt_set_bank` | `$1064` | A = bank 0-`$0E` | changes A |
| `kjt_get_bank` | `$1067` | - | A = bank |
| `kjt_inc_bank` | `$106D` | - | Z clear (A = `$08`) if past the last bank |
| `kjt_get_flos_bank` | `$10B8` | - | A = bank FLOS had before the program ran |
| `kjt_read_baddr` | `$1037` | B = bank, HL = address | A = byte (slow) |
| `kjt_write_baddr` | `$111B` | B = bank, HL = address, A = byte | (slow) |
| `kjt_read_sysram_flat` | `$10E2` | E:HL = `$00000-$7FFFF` | A = byte (slow) |
| `kjt_write_sysram_flat` | `$10E5` | E:HL = address, A = byte | (slow) |
| `kjt_bchl_memfill` | `$1076` | HL = address, BC = count, A = byte | doesn't cross into the next bank |

### 14.7 Misc and environment

| Name | Addr | In | Out / notes |
|---|---|---|---|
| `kjt_ascii_to_hex_word` | `$1028` | HL = text | DE = value, HL after it; Z: OK; A = `$0C` bad, `$1A` too big, `$1F` none |
| `kjt_ascii_to_hex32` | `$1121` | HL = text | BC:DE = value; as above |
| `kjt_dont_store_registers` | `$102B` | - | FLOS won't record the exit registers |
| `kjt_compare_strings` | `$1070` | DE, HL = strings, B = max length | carry set = equal (case-insensitive) |
| `kjt_get_version` | `$1091` | - | HL = FLOS version, DE = OSCA version, B = PCB; if C = 0, IX = bootcode info |
| `kjt_set_commander` | `$10AF` | HL = command (40 chars; "" = off) | run whenever a program exits |
| `kjt_timer_wait` | `$10D0` | A = n | waits n x 16 us; changes A only |
| `kjt_set_envar` | `$10F4` | HL = name (<= 4 chars), DE = 4 value bytes | Z clear: full (`$2C`) |
| `kjt_get_envar` | `$10F7` | HL = name | Z: HL = value address; else `$2B` |
| `kjt_delete_envar` | `$10FA` | HL = name | |

---

## 15. Pitfalls and checklists

- **Video registers, palette, sprite registers and the maths table are write-only.** Reading
  `$0000-$01FF` returns the ROM, `$0200-$06FF` returns plain RAM. Keep shadow copies.
- **`$20F` is two registers**: bit 7 = 1 writes the LineCop address, bit 7 = 0 the palette control.
- **Window register shares `vreg_rasthi` bit 2**; writing `vreg_rasthi` for the raster IRQ also
  sets the window select (harmless, but write the window first).
- **FLOS bank numbers are page numbers - 1** (§3.2).
- **Kernal calls only with the video / sprite windows closed** (`$2000-$3FFF`, `$1000-$1FFF` hold
  FLOS). FLOS interrupts may stay on with the video window at `$2000` (its handler is below it).
- **Interrupt handlers must clear every flag they enable**; switch your sources off before giving
  the vector back to FLOS (its handler only clears keyboard / mouse) - otherwise a hang in FLOS's
  handler.
- **Raster IRQ and LineCop wait: never line 0.** And no LineCop wait for the line it is already on.
- **Audio addresses are word addresses** (address / 2), lengths in words, samples signed.
- **Blitter / line draw busy** (status bit 4) before reprogramming.
- **Line draw**: write reg3 / reg7 last as a word; length excludes the end point; bit 13 = down.
- **Bitplane location changes from the LineCop** show stale pixels at the start of that line; use
  the second location set and switch sets, or hide the start in the border.
- **Initialise everything**: the real machine's RAM (system, video, sprite, registers) powers up
  with random contents and keeps leftovers from earlier programs; the emulator starts with zeros. A
  program that relies on a register it never wrote can work in the emulator and show garbage on the
  hardware (e.g. a line draw started by a stray write with leftover length / colour).
- **Old programs (before OSCA v675)** used IRQ enable bit 3 for audio.
- **Exit with A = `$FF`** if you changed the display or VRAM `$10000-$1FFFF`; otherwise
  `kjt_flos_settings` + `xor a`.
- **Program size**: `$5000-$7FFF` is 12 KB; larger programs continue in bank 0 at `$8000` (keep
  code that switches banks below `$8000`).
- **PAL vs VGA (60 Hz)**: fewer lines (262), different vertical centring; check status bit 5.

Checklist for a full-screen program: set the window (§5.2), the mode (`$201`, `$203`, `$20C`),
bitmap location(s) and modulo, the palette (control `$20F` then colours), sprites off or set up
(`$207`), LineCop off or started, then draw (VRAM window or blitter), wait for VRT (status bit 0)
between frames, and exit with A = `$FF`.

---

## 16. The emulator

### 16.1 What it is

`osca` emulates OSCA v676 with FLOS 6.14 fast-booted (no ROM / PIC / bootcode path): Z80 (passes
ZEXDOC / ZEXALL), memory and paging, all ports, video (bitmap, planar, chunky, tilemaps, sprites,
priorities, LineCop, blitter, line draw, hi-res, interlace, PAL / VGA), audio, PS/2 keyboard and
mouse, joysticks, timer, interrupts, maths unit, serial port, SD / SDHC card on an image file.

Accuracy is "functional": timing is close but not cycle-exact; DMA / wait states are approximate;
video is rendered per line (mid-line register changes appear at line granularity); audio reads
samples when needed (no 2-per-line prefetch, no minimum period). Not emulated: the PIC (EEPROM, FPGA
reconfiguration: `VERS` can't show the PIC version, `BOOT` / `EEPROM` don't work), the authentic
boot path. RAM starts zeroed. Unverified on hardware: tile Y scroll direction, the extended 16x16
map layout, which sprite wins when sprites overlap.

### 16.2 Running

```sh
osca                               # screen only; Debug > Debugger for the debugger
osca --sd sd.img                   # insert an SD card image (FAT16; --sd-ro, --sdhc)
osca --debug --symbols prog.sym --break main
osca prog.flx 40                   # run a program (temporary card) with arguments
osca prog.fls                      # ... with the files listed in prog.fls
osca --send-run prog.flx           # boot, RX !, send and run
osca --vga                         # VGA jumper (60 Hz)
osca --view tv|display|raw         # screen area shown
osca --os FILE.OSF --rom FILE.bin --paused --no-sound --pcb 1..3
osca --screenshot shot.ppm --after 3
```

List file (`.fls`): one entry per line, paths relative to the list file, `;` starts a comment.

```
build/prog.flx 40                      ; first the program (goes to the card's root), with arguments
font.bin                               ; a file: keeps its folder on the card
gfx/*.bin                              ; wildcards in the last part of a path
music/                                 ; a folder with everything in it
../shared/sine.bin = data/sine.bin     ; another name or folder on the card
```

Names on the card must be 8.3; the typed command (name and arguments) has at most 38 characters.
`prog.sym` / `prog.symbol` next to the program is loaded by itself. F9 makes the card again and restarts the
program (then also from the Screen panel). The card is deleted at the end with everything
written to it.

Ctrl+Q quits from anywhere. Keys (debugger mode, focus outside the Screen panel; click the Screen panel to type into the OSCA):
F5 run / pause, F7 step, F8 step over, Shift+F8 step out, F6 run to the end of the frame, F9 restart
FLOS, Shift+F9 send and run a program, F10 insert / eject the SD card, F11 NMI, F2 / F3 quick save /
load state, F4 unlimited speed, F12 screenshot (PNG), Ctrl+F12 capture / release the mouse.

Menus: Machine (restart, speed, sound, keyboard joystick, states), SD card (choose / change image,
eject), Serial (send, send and run), View (screen area, scale, video memory viewer), Debug
(debugger, SD card files, ...).

Settings are kept in `~/.config/osca-emu/osca.ini` (Windows: `%APPDATA%\osca-emu`); the command line
overrides them.

### 16.3 SD card images

- `tools/mksdimg.sh -s 128 sd.img folder` builds a FAT16 image (MBR) from a folder; `misc/osca_sd_img.zip`
  holds a ready-made image with the V6Z80P software.
- Debug > SD card files...: browse the card, add files from the host, rename, delete, new folder;
  the emulation pauses and the card is re-inserted afterwards (type `MOUNT`).
- From outside: eject (F10), change the image (mtools `mcopy -i sd.img@@1M file ::/`, or mount it
  with `udisksctl loop-setup`), and the emulator re-inserts it when the file changes and is not
  attached to a loop device; type `MOUNT`.

### 16.4 Serial link

The serial port is a pseudo-terminal at `$XDG_RUNTIME_DIR/osca-serial` (Linux; not on Windows or
from host tools in the Flatpak), so PC tools work as with a USB adapter (`tools/v6-send prog.flx`). The
built-in sender (Serial menu, Shift+F9) works everywhere.

### 16.5 Headless runs

`osca_headless` options (all frame numbers count from boot, 50 frames = 1 s):

| Option | Meaning |
|---|---|
| `PROG.flx` / `LIST.fls` `[ARGS]` | run a program from a temporary SD card, as in `osca` (§16.2); typed at frame 25 |
| `--frames N` | run N frames, then print the registers and write the screen |
| `--out FILE` | final screenshot (`.ppm` or `.png`) |
| `--shots N,N,... --shot-prefix P` | screenshots at those frames (`P<N>.ppm`) |
| `--view tv\|display\|raw` | screen area of screenshots (default raw) |
| `--type TEXT [--type-after F]` | type text (`\n` = Enter) at frame F (default ~150); repeatable |
| `--serial-send FILE@F` | send a file with the FLOS serial link at frame F (FLOS must be in `RX`) |
| `--serial-pty PATH` | serial port on a pseudo-terminal |
| `--sd IMAGE`, `--sd-ro`, `--sdhc` | SD card |
| `--joy PORT,BITS@F` | joystick state from frame F (port 0 / 1, bits as port `$05`) |
| `--mouse DX,DY,BUTTONS@F` | mouse movement at frame F |
| `--wav FILE` | record the sound (48 kHz stereo) |
| `--dump-video` | print video registers, sprites, LineCop address at the end |
| `--dump-z80 FILE` | save the 64 KB Z80 view at the end |
| `--disasm ADDR,N` | disassemble N instructions at hex ADDR at the end |
| `--save-state FILE` / `--load-state FILE` | machine state |
| `--rom`, `--os`, `--vga` | as `osca` |

---

## 17. Video register address list

| Address | Name | Size | Notes |
|---|---|---|---|
| `$000-$1FF` | `palette` | 256 x 16 | `%0000RRRRGGGGBBBB` |
| `$200` | `vreg_xhws` | 8 | fine X scroll |
| `$201` | `vreg_vidctrl` | 8 | mode |
| `$202` | `vreg_window_size` (`vreg_window`) | 8 | window edges |
| `$203` | `vreg_yhws_bplcount` | 8 | bitplanes / pixel width / tile Y scroll |
| `$204` | `vreg_rasthi` | 8 | raster IRQ line bit 8, window select, IRQ clear |
| `$205` | `vreg_rastlo` | 8 | raster IRQ line bits 7:0 |
| `$206` | `vreg_vidpage` | 8 | CPU window video / sprite page |
| `$207` | `vreg_sprctrl` | 8 | sprites |
| `$208` | `mult_write` | 16 | maths multiplier |
| `$20A` | `mult_index` | 8 | maths table index |
| `$20B` | `linedraw_colour` | 8 | |
| `$20C` | `vreg_ext_vidctrl` | 8 | hi-res, interlace, playfield priority, extended tiles |
| `$20D` | `linecop_addr0` (`vreg_linecop_lo`) | 8 | address bits 7:1, bit 0 = run |
| `$20E` | `linecop_addr1` (`vreg_linecop_hi`) | 8 | address bits 15:8 |
| `$20F` | `linecop_addr2` / `vreg_palette_ctrl` | 8 | bit 7 = 1: address bits 18:16; bit 7 = 0: palette control |
| `$210` | `blit_src_loc` | 16 | |
| `$212` | `blit_dst_loc` | 16 | |
| `$214` | `blit_src_mod` | 8 | |
| `$215` | `blit_dst_mod` | 8 | |
| `$216` | `blit_height` | 8 | |
| `$217` | `blit_width` | 8 | starts the blit |
| `$218` | `blit_misc` | 8 | |
| `$219` | `blit_src_msb` | 8 | |
| `$21A` | `blit_dst_msb` | 8 | |
| `$220-$22E` | `linedraw_reg0-7` | 8 x 16 | two sets of 4 |
| `$230-$23E` | `linedraw_lut0-7` | 8 x 16 | offset table |
| `$240-$25F` | `bitplane0a_loc-bitplane7a_loc` | 8 x 32 | set A; `$243` reset, `$247` modulo |
| `$260-$27F` | `bitplane0b_loc-bitplane7b_loc` | 8 x 32 | set B |
| `$280-$28F` | `priority_registers` | 16 x 8 | sprite priority masks |
| `$400-$5FF` | `sprite_registers` (`spr_registers`) | 127 x 32 | |
| `$600-$7FF` | `mult_table` | 256 x 16 | maths table (write) |
| `$700` | `vreg_read` | 8 | status (read; = port `$07`) |
| `$704` | `mult_read` | 16 | maths result (read) |

CPU windows: `sprite_base` = `$1000` (4 KB), `video_base` = `$2000` (8 KB, default position).
