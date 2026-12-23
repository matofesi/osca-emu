# OSCA Emulator — Implementation Plan

Target: OSCA v676 (V6Z80P+), FLOS 6.14.

(Working notes. `research/` - the V6Z80P documentation, sources, software and recordings used as
reference - is not part of this repository; the originals are at https://v6z80p.darkbyte.sk.)

## Progress

- **P0 done** (2026-12-02): CMake/SDL2/ImGui skeleton, chips Z80 core; ZEXDOC + ZEXALL pass.
- **P1 done** (2026-12-02): FLOS 6.14 fast-boots to its banner, prompt and flashing cursor.
  - Done: full bus decoder (paging, overlays, VRAM/sprite windows, DVW), system ports, timer, IRQs, maths unit,
    hardware version word, video timing/status/raster IRQ, palettes, planar + chunky bitmap modes.
  - Pulled forward from P3/P4: planar bitmap and the blitter (FLOS draws its text with them).
  - Debugger: CPU (registers, disassembly, PC breakpoints, step / step over), memory viewer (Z80 view, system
    RAM, VRAM, sprite RAM, ROM), OSCA panel (paging, IRQs, video, palettes, blitter).
  - Tools: `osca_headless` (boot, run N frames, dump the screen); `osca --screenshot`.
  - Speed: ~4x real time on one core (headless).
- **P2 done** (2026-12-02): keyboard, SD card; FLOS mounts an image, `DIR`, `CD`, runs `.FLX` programs, writes files.
  - PS/2 keyboard and mouse modelled at line level (11-bit frames, host inhibit, request-to-send, ack); the
    "byte received" flag holds the clock low. Keyboard: reset/LEDs/typematic/ID commands, typematic repeat.
    Mouse: reset/enable/sample rate/status; packets (wired to the app now; the FLOS mouse driver is P6).
    `MOUSE.FLX` (bit-banged host->device commands) detects and enables it.
  - App: keys go to the OSCA while the Screen window has focus (set-2, positional); Ctrl+F12 / click
    captures the mouse; "Type clipboard text"; `--type`.
  - SD card: SPI SD/SDHC model over a raw image file (CMD0/1/8/9/10/12/13/16/17/18/24/25/55/58/59, ACMD41),
    one $FF before each response (the driver skips it), writes flushed at once, read-only option, power
    cycle resets the card. Image refresh: eject (F10 / menu), edit on the host, re-insert automatically
    once the file has changed, settled and is no longer attached to a loop device; read/write insertion is
    refused while a loop device uses the image, and an inserted card is ejected if one appears.
  - `tools/mksdimg.sh` builds MBR or superfloppy FAT16 images from a directory (no root).
  - `osca_headless --sd IMAGE --type TEXT` for automated checks. PS/2 devices run at 1 MHz (speed ~3.6x).
  - Known gaps: PIC comms not emulated (`VERS` shows a garbage PIC version) - P8.
- **P3 done** (2026-12-02): tilemaps, sprites, priorities, LineCop (pulled forward from P4).
  - Tilemaps: legacy (16x16, two tile sets) and extended (16x16 / 8x8, 11/13-bit indices, x mirror, y flip,
    definition swap), single and dual playfield with priority flip, per-playfield X/Y scroll and map buffers.
  - Sprites: 127 registers or 2x63 double-buffered banks, 9-bit coordinates, heights incl. the matte /
    modify-colour-MSB layouts, mirror, 55-per-line limit, interleave priority masks, fix-colours-low.
  - Line pipeline as in the hardware: the line built at counter N is shown on N+1, the LineCop runs between
    output and build (palette changes show on the same line, pointer changes on the next).
  - LineCop: wait / select / write (+reg, +wait, restart), restarts each frame (DMA cost not charged yet).
  - Fixed: `vreg_sprctrl` writes never reached the video. Interlace (312/313 lines, field bit).
  - Debugger: tile/sprite/LineCop views; `osca_headless --dump-video`.
  - Checked: plasma matches the user's real-board recording (`research/my_demos/plasma/video.mkv`); boing,
    vballs2, pipes, parity, picshow, selectro, tl31 look right. spira / 3dwire need the line draw (P4).
  - Unverified guesses (no example code): tile Y scroll direction, extended 16x16 map layout (manual table is
    garbled; used LSB $70000 + pf*$400 + buf*$200, MSB +$800), which sprite wins on overlap (higher number).
- **P4 done** (2026-12-02): line draw, DMA timing.
  - Line draw (`core/linedraw.*`): two register sets (the second queues while the first runs), octant LUT,
    Bresenham accumulator starting at reg0, 2 clocks per pixel, parameters latched 4 clocks after the LSB
    write of reg3/reg7 (so `ld (nn),de` works). Found from the demos: **length+1 pixels** are plotted,
    and octant bit 13 (manual: "dy negative") steps **down** the screen.
  - Blitter and line draw share video memory first-come-first-served (3dwire starts text blits while its
    erase lines still run); both pause during the display fetch.
  - Timing approximations: display fetch = 1 clock per byte at the start of each line; CPU VRAM / sprite RAM
    access during it waits for the rest of the fetch, +1 clock while blitter / line draw run; LineCop
    select/wait 2 clocks, write 3. Status bit 4 = blitter or line draw busy.
  - Debugger: line draw state and CPU stall count in the Blitter tab.
  - Checked: 3dwire (wireframes + scroller), spira (ribbons), and the P3 demos still look right.
- **Fixes after P4** (2026-12-02, from the user's The Lyra 3.1 sources and real-board video `research/tl31.mp4`):
  - Line draw: from the schematic, the line starts on the reg3/reg7 **MSB** write and plots exactly `length`
    pixels (end point not drawn; 0 = nothing). The earlier length+1 rule was a wrong fix for spira, whose
    segments looked dashed only because the start fired on the LSB. Fixes the Lyra ball's leftover dots.
  - LineCop timing, measured on the user's Tang Nano OSCA (2026-12-03, `tests/hw/lctiming.asm`, reader
    `tests/hw/lctiming_read.py`): "wait L" changes the palette from line L-1 and vreg_vidctrl (location set
    A/B) from L+1, but a bitplane location register write from line L, one line earlier. The LineCop now runs
    before the line build; location registers ($240-$27F) and its own address ($20D-$20F) are written at
    once, other writes after the build. Only picshow and selectro (pointer changes) render differently, by one
    line at their joins.
  - More LineCop timing, measured on the Tang with the user's test programs (2026-12-23): a line has time for
    1024 - 20 clocks of LineCop work, then it stops until the next frame; a wait for the current line
    lasts until the next frame; a palette swap shows one line after a colour write; vreg_vidctrl bit 1
    acts when a line is output, bits 3 / 4 / 6 like the location registers, the rest as before; the
    offset reset ($243) also restarts the tilemap. The demos and games on the SD card look the same as before.
  - Raster: framebuffer rows are hardware lines; the counter software sees starts at hardware line 21
    (video_sync_gen7 adjusted_linecount), vertical sync is hardware lines 0-7, VRT (status bit 0) is
    hardware line 311 = counter 290 (was 311: 21 lines less vertical blank than the real board).
  - Screen areas (GUI View menu / `--view`): tv (default; measured on the capture: low-res x 105-485,
    hardware lines 28-299), display (all RGB-enabled output: x 96-503, lines 16-311), raw (whole raster).
  - `osca_headless`: `--shots`, repeatable `--type`/`--type-after`, `--view`.
- **P5 done** (2026-12-02): audio.
  - `core/audio.*`: 4 channels (18-bit word location, word length, period in 16 MHz clocks, volume), start
    latches loc/len, reload at the end with loop flag (port $08 bits 7:4, cleared via $02 bits 7:4, audio IRQ),
    panning $22. Mix box-filtered to 48 kHz stereo. Simplified: samples read when stepped to (no 2-per-line
    prefetch), no minimum period. Audio DMA takes 20 CPU clocks at the start of every line.
  - GUI: SDL queued output (<= 150 ms latency), Machine menu Sound / Volume, `--no-sound`; debugger Audio tab.
    `osca_headless --wav FILE`.
  - Interrupts: legacy video IRQ (sys_irq_enable bit 7 + vreg_rasthi bit 1, from osca_pal / video_registers_659)
    - loopback needs it and now runs to the end with music. Raster line 0 now matches on every line the hardware
    holds its counter at 0 (end of frame through vertical sync), as the manual warns.
  - Checked: playwav (output matches the source WAV), modplay (4 channels), loopback (scene order matches the
    Tang Nano capture).
  - pt3play (2026-12-03): written for OSCA before v675, so it fails on v675+ hardware too (user's Tang Nano
    port, OSCA v676: some sound, then hangs) and in the emulator, which follows v676. It writes $88 to
    sys_irq_enable: before v675 bit 3 was the audio IRQ and bit 7 the master enable; v675 moved audio to
    bit 4 and put the video IRQ on bit 3 (osca_version_info: "Audio interrupt moved to bit 4 of IRQ
    enable"). So it now enables the video IRQ, which its audio-only handler never clears (the flag is
    latched every frame, video_registers_659, cleared only by vreg_rasthi bit 7): the handler re-enters
    forever and the player never runs. The Tang's "some sound" is old RAM content looping (the emulator's
    RAM starts zeroed). Patching the byte at file offset $186 from $88 to $90 (audio IRQ, bit 4) makes it
    play in the emulator.
- **P6 done** (2026-12-02): mouse and joysticks.
  - Mouse (PS/2 model from P2): FLOS `MOUSE` detects and enables it; the kernal's position follows the
    packets (checked in memory). No program on the card draws a pointer, so not checked visually.
  - Joysticks: port $05 bits 0-5 (1 = pressed) of the port picked by $03 bit 0. GUI: SDL game controllers
    (1st = A, 2nd = B; d-pad / left stick, A/X fire 1, B/Y fire 2) and an optional keyboard joystick on
    port A (cursor keys, R-Ctrl, R-Alt; Machine menu). Pong: fire starts a game, up/down move the bat.
  - Headless: `--mouse DX,DY,BUTTONS@FRAME`, `--joy PORT,BITS@FRAME`.
  - Also: CPU panel / Machine menu: Reset removed, Boot FLOS -> Restart (F9), new NMI button (F11,
    honours the port $09 bit 0 inhibit).
- **P7 done** (2026-12-02): debugger.
  - Core: watchpoints (memory read / write on Z80 addresses, opcode fetches excluded; port IN / OUT on
    the low byte), stop on IRQ / NMI taken, on a raster line, run to an address, step out (SP above),
    end of frame; `stop_reason()`; per-instruction hook for tracing. Nothing is checked unless enabled.
  - CPU panel: Step / Over / Out / Frame (F7 / F8 / Shift+F8 / F6); step over now runs at full speed to
    the next instruction. Tabs: Disassembly (labels, symbol operands, go to address or label, mouse
    wheel, right-click run to here), Breakpoints (PC, data, events), Trace (instruction log to a file
    with registers and raster line, capped), Symbols (load, filter, jump). Stack words that are return
    addresses are highlighted.
  - Symbols: pasmo `--equ` style files (`name EQU 01234H`, also `$`, `0x`, `=`); re-read when the file
    changes. FLOS_variables.symbol and OSCA_hardware_equates.asm load automatically; `--symbols`,
    `--break` on the command line. Values below $100 are names only, not labels.
  - Memory panel: edit (double-click), find bytes or "text", save / load a range to a file.
  - Video memory window (View menu): VRAM or sprite RAM as 8bpp bitmap, 1bpp bitplane, or 8x8 / 16x16
    blocks, through palette A / B / live; hover shows address and value.
  - Audio tab: mute channels (output only).
  - Not done: breakpoints on physical addresses (logical only), a real call stack.
  - Fixes after review: disassembly scrolls freely (wheel, PgUp/PgDn, arrows, 64KB scrollbar; Follow PC
    is only changed by the user or by scrolling; Go to PC button); IN/OUT ports named by direction;
    memory edit field sized to the value, focused and selected on double-click, closed by a click
    elsewhere; Z80-view edits change the byte shown (`Machine::poke`), not the palette / registers
    behind it; video memory viewer pages by screen, by 8KB video page, or by rows (wheel).
- **P8 in progress** (2026-12-02): polish.
  - Done: speed 25-400% / unlimited (F4; sound muted when not 100%), measured speed in the status bar;
    PNG screenshots of the emulated screen (F12; current screen area, lines doubled), headless `--out x.png`;
    save states (F2 / F3 quick slot, named files; `core/state.h`, every device lists its members once;
    the SD image is not part of a state; a damaged file is refused and leaves the machine untouched;
    checked: tl31 continues pixel-identical after save / load mid-demo; `tools/check_state.py` lists
    members missing from the state); `osca.ini` settings (SD image, view, sound, volume, keyboard
    joystick, state file, symbol files; command line overrides).
  - Serial port (`core/serial.*`): ports $04 / $05 bits 6-7 / $0C, timed at the selected baud rate, one-byte
    receive buffer (overrun as on the hardware), serial IRQ. Host side: a pseudo-terminal linked at
    `./osca-serial` (GUI, on by default; headless `--serial-pty PATH`) for PC tools, and a built-in sender
    of the FLOS serial link (Serial menu: send / send and run / restart, send and run = Shift+F9;
    `--send-run FILE`; headless `--serial-send FILE@FRAME`). The sender waits until the OSCA polls the
    serial status port (RX listening) before sending. `tools/v6-send`: Python 3 port of the user's
    research/v6-send (no pyserial needed). Checked: hello world via RX !, 20000 random bytes via RX to
    memory (exact), through the pty with v6-send and with the built-in sender, GUI and headless.
  - Installable: `cmake --install`; program data in `data/` -> `<prefix>/share/osca-emu`, searched in
    ~/.local/share/osca-emu, <prefix>/share, /usr/local/share, /usr/share, source-tree data/; error and
    exit if missing. User files in XDG folders (`app/paths.*`). Desktop entry, icon, metainfo, Flatpak
    manifest in `packaging/`.
  - `--no-debugger`: only the Screen (frameless, fills the window under the menu bar), window sized to the
    screen area at the largest integer scale that fits the display (re-sized when the area changes), no
    Debug menu / debugger keys, window layout not saved. ImGui demo removed (not used; MIT needs only the
    licence notice). CPU panel: NMI / Restart right-aligned, apart from the debugging buttons.
  - File dialogs (`app/file_dialog.*`, nativefiledialog-extended with the XDG desktop portal backend, on a
    worker thread): SD card > Choose / Change image..., Serial "..." for the file to send.
  - Left: Windows / macOS build (pseudo-terminal is Unix only). Dropped: PIC communication (VERS).
  - Skipped: keymap option (keys map by position, so FLOS's own keymap decides the layout).

## 1. Goals and non-goals

**Goals**
- A functional emulator of the OSCA FPGA core, built from the documented behaviour (not gate level).
- Hardware covered: video, audio, PS/2 keyboard, PS/2 mouse, joysticks, SD card, timer and interrupts,
  blitter, line draw, LineCop, maths unit. Serial port is optional.
- Boots FLOS directly ("fast boot").
- A debugger: CPU, memory viewers, OSCA register views, video and audio inspectors.
- Linux first. C++17, CMake, SDL2, Dear ImGui. Avoid platform-specific code outside one small layer.

**Non-goals (for now)**
- Gate-level or cycle-exact bus timing. Timing is "close enough" and refined only where software needs it.
- Authentic boot (FPGA ROM → config PIC → bootcode). Possible later; see §9.
- The other FPGA configurations (Spectrum etc.), and EEPROM programming.

**Validation:** the user's real V6Z80P is the reference, plus `research/V6_SD_card` software.

## 2. Reference material (in `research/`)

| Topic | Source |
|---|---|
| Ports, registers, behaviour | `v6_docs/OSCA_Hardware_Manual.html` |
| Edge cases / details | `v6z80p_plus_v1.1/Xilinx Project/osca676p/*.sch` (Xilinx schematic text, NETLIST sections) + `*.v` |
| Key sheets | `z80_video_interface`, `video_sync_gen7`, `video_registers_659`, `bitmapcore_603`, `v6tile_08`, `sprite_system513`, `pixel_priority503`, `blitter_601`, `line_draw_600`, `line_cop_04`, `sound_system_3_07`, `ps2interface506`, `spi_sch5`, `serial_508`, `serjoy2`, `maths_assist_102`, `bank_select_02` |
| OS | `FLOS/FLOSv614.ASM` + `inc/`, `FLOS/FLOSv614.OSF`, `inc/FLOS_variables.symbol` |
| Boot path (later) | `ROM/rom_617.*`, `Bootcode/bootcode_618.asm`, `Bootcode/bootcode.epr`, `PIC/config/*.asm` |
| Joystick bit order | `PIC/joystick/joy_v104_627a.asm` |

## 3. Architecture

```
app/        main, SDL window/audio/input, ImGui shell, config, CLI args
core/
  machine     owns everything; run_frame(), run_cycles(n), reset
  z80         wrapper around floooh chips/z80.h (zlib); T-state stepping, INT/NMI, wait insertion
  bus         Z80 memory/IO decode: paging, ROM/palette/vregs overlay, VRAM/sprite windows, DVW mode
  memory      sysram[512K], vram[512K], sprram[128K], rom[512]
  ports       system ports $00-$2A
  video       timing (line/frame counters, PAL/NTSC/VGA), line builder, compositor, palettes
  sprites     sprite line builder + priority
  blitter, linedraw, linecop, maths, timer, irq
  audio       4 DMA channels, mixer, panning → sample stream
  ps2         keyboard + mouse device models (line-level host→device, byte-level device→host)
  joystick    port $05 bits from host input
  sdcard      SPI SD/SDHC command model over an image file (see §6)
  serial      optional: pty / TCP backend
debug/      disassembler, breakpoints/watchpoints, symbol loader, ImGui panels
tests/      unit tests per device + boot smoke test
```

The core has no SDL or ImGui dependency: it is a library driven by the app and by the tests.

## 4. Timing model ("good enough" level)

- Master clock: 16 MHz. The Z80 runs at 16 MHz; time is counted in master clocks.
- Line: 1024 clocks (PAL) / 1016 (NTSC/VGA). Frame: 312 / 262 lines. Interlace alternates 312/313.
- Each line:
  1. Audio DMA steals ~20 clocks at the start of the line.
  2. LineCop runs; its instructions cost 2–3 clocks each, taken from the CPU.
  3. The CPU runs for the rest of the line.
- The blitter (2 clocks/byte) and line draw (2 clocks/pixel) advance in step with the CPU and pause during the display
  fetch. For a first version, assume a fixed fetch window per mode.
- CPU waits on VRAM and sprite RAM access during active fetch are simplified to a flat penalty at first; refine later
  if needed.
- Video: each line is built into a line buffer at the start of the line and shown on the next line, as the hardware
  does. Palette writes and live-palette changes apply when the line is output. Version 1 renders per line; mid-line
  "catch-up" rendering is a later refinement.
- Raster IRQ, the VRT/last-line flag, and the X/Y-window flags in the status register come from the line counter and
  the cycle position within the line.

## 5. Implementation phases (each ends with something runnable and checkable)

**P0 — Skeleton**
CMake project, SDL2 window, ImGui shell, a core library with an empty machine, and a test harness.
Add the Z80 core and check it with ZEXDOC/ZEXALL in a CP/M-style test harness.

**P1 — CPU, memory, FLOS fast boot (text output)**
- Bus decode with full paging (ports `$00`, `$0B`, `$20`, `$21`), ROM/palette/vreg overlay, VRAM/sprite windows,
  direct video write (DVW) mode.
- Fast boot: put the ports in the post-ROM state, load the `.OSF` body (after its 16-byte header) at `$1000`, jump to
  `$1010` with A=0.
- Basic video: tile mode, enough for the FLOS text screen (FLOS draws text on a tilemap/bitmap set up by
  `initialize_os`), plus palette and display window.
- Timer, raster IRQ, IRQ controller.
- **Milestone:** the FLOS banner appears.

**P2 — Keyboard and SD card**
- PS/2 keyboard: host key → set-2 scancodes, including make/break and `E0` prefixes. Host→device commands
  (`$FF` reset, `$ED` LEDs, ...) are decoded from the clock/data lines FLOS drives through port `$03`.
- SD card over SPI (§6).
- **Milestone:** type `DIR`, `CD`, run `.FLX` programs from the card image.

**P3 — Full video**
- Bitmap chunky (flood mode, horizontal expand) and planar (1–8 planes, modulo, both location register sets, horizontal
  hardware scroll).
- Tilemap: legacy and extended, 8×8 and 16×16 tiles, dual playfield, priority flip, X/Y scroll, mirror/flip bits.
- Hi-res 16-colour mode, video inhibit, wide left border.
- Sprites: 127 registers, 55-per-line limit, double-buffered register banks, priority masks, modify-colour-MSBs,
  matte and fix-colours-low modes.
- VGA line doubling vs TV; PAL/NTSC switch; jumper settings in the config.
- **Milestone:** `showbmp`, `picshow`, `showspr`, tile demos look like the real board.

**P4 — Coprocessors**
- Blitter: ascending/descending, signed modulo, transparency, 19-bit addresses.
- Line draw: double-buffered register sets, octants.
- LineCop: done in P3; DMA cycles charged in P4.
- Maths unit.
- Busy flag in `sys_vreg_read`.
- **Milestone:** `3dwire`, `boing`, `vballs2`, `plasma`, `spira`, `selectro`.

**P5 — Audio**
- 4 channels: 19-bit word address, length, period in 16 MHz ticks, volume `$00`–`$40`, signed 8-bit samples.
  Reload on loop, loop flags and IRQ, panning register `$22`.
- Resample to the host rate. Simple low-pass filter, optional.
- **Milestone:** `modplay`, `playwav`, `pt3play`.

**P6 — Mouse and joysticks**
- PS/2 mouse: stream mode, `$F4` enable, 3-byte packets; the host mouse is captured in the window.
- Joysticks: port `$05` bits 0–5 (U, D, L, R, F1, F2); port `$03` bit 0 selects A or B. Driven by keyboard mappings and
  SDL game controllers.
- **Milestone:** `filemgr` with the mouse, games playable.

**P7 — Debugger (built up gradually from P1, finished here)**
- CPU: registers, disassembly around PC, step / step-over / run-to, breakpoints (PC, logical or physical address,
  memory read/write, I/O port in/out, IRQ taken, raster line), call-stack hint, symbols (`FLOS_variables.symbol`,
  pasmo `.sym` files).
- Memory: hex views for system RAM (physical, or as the Z80 sees it), VRAM, sprite RAM, palettes A/B, maths table,
  ROM. Edit, search, save/load a range to a file.
- OSCA: decoded ports and video registers (shadow copies of the write-only registers), paging map, IRQ
  enables/flags, timer.
- Video: beam position, frame stepping, bitmap/tile/sprite viewers, palette view, LineCop program listing.
- Audio: per-channel state and mute; blitter/line-draw state.
- Trace log (instruction / I/O / IRQ) to a file.

**P8 — Polish**
- Save states, screenshot, configurable keymap (UK/US to match the FLOS keymaps), speed control / turbo.
- Optional serial port over pty or TCP, for the PC serial-link tools (`FRX`/`FTX`).
- Windows/macOS build check.

## 6. SD card image design

Requirements: image file only; must be mountable from outside the emulator; must be refreshable without restarting.

- **Format:** raw image, MBR + one FAT16 partition, matching a real card.
  - FLOS also accepts an unpartitioned FAT16 image ("superfloppy").
  - Constraint from the FLOS FAT16 driver: the partition must start within the first 65,536 sectors; FAT16 means at
    most 2 GB.
  - `tools/mksdimg.sh` will create an image with `truncate` + `sfdisk` + `mkfs.fat -F 16`, and can copy a folder in
    (e.g. `research/V6_SD_card`) using mtools, so no root is needed.
- **No in-memory copy.** The emulator reads and writes sectors directly in the file (`pread`/`pwrite`; a few-sector
  cache at most). It flushes after each write command finishes. On-disk data is therefore always current when the
  card is "ejected".
- **Card states:** Inserted / Ejected, from the debugger menu, a hotkey, and the command line (`--sd card.img`, `--sd-ro`).
  - Eject: the file is closed and the SPI model answers as if no card is present (reads `$FF`, no command responses).
  - Insert: the file is reopened and the card goes back to idle, so the FLOS driver must re-initialise it.
- **Refresh workflow:**
  1. Eject in the emulator.
  2. Mount on the host (`udisksctl loop-setup -f card.img`, which mounts the partition without root; or
     `sudo mount -o loop,offset=$((start*512))`).
  3. Change files.
  4. Unmount.
  5. Insert in the emulator.
  6. Type `MOUNT` in FLOS, which rescans volumes.
- **Safety and convenience:**
  - File watching (inotify on Linux, mtime polling elsewhere). If the image changes while inserted, the emulator
    warns; an option auto-ejects and re-inserts once the file has been quiet for ~1 s.
  - Before inserting, on Linux, check `/sys/block/loop*/loop/backing_file`. If the image is still attached to a loop
    device, warn and refuse a read-write insert, because two writers would corrupt the image.
  - Read-only insert mode for safe browsing while the image is mounted on the host.
- **SPI model:** CMD0, 8, 9, 10, 12, 16, 17, 18, 24, 25, 55, ACMD41, 58; SDHC block addressing above a size threshold
  (or by config). Byte transfer timing follows the port `$05` bit 7 speed setting (250 kHz / 8 MHz), and the busy flag
  is port `$09` bit 6. (Bootcode 6.16 notes that an earlier OSCA emulator needed an SD driver tweak, so keep the busy
  timing realistic.)

## 7. Fast boot details

- Register state after the ROM:
  - `sys_alt_write_page = 0`, `sys_low_page = 0`, `sys_mem_select = 0`, VRAM window at `$2000`, video registers
    cleared, panning `$22 = %01011010` (0/2 left, 1/3 right).
  - Confirm against `rom_617.asm` and `bootcode_618.asm` before implementing.
- Load `FLOSv614.OSF`: check the `"Z80P*OS*"` header, the length and the CRC (same CRC-CCITT as the bootcode).
- Enter at `$1010` with A=0 (FLOS then skips the bootcode info). Optionally pass A=1, HL=`$0618`,
  BC=(1=SD, bit0=card present), as bootcode 6.17+ does.
- The emulated keyboard comes up ready; FLOS's own init handles the rest.
- `set_irq_vectors` writes `JP` instructions at `$0A00`/`$0A03`. The ROM normally provides `JP $0A00` at `$0038` and
  `JP $0A03` at `$0066`; with the ROM still mapped at `$0000`, keep `rom_617.bin` loaded so those vectors exist.

## 8. Testing

- Z80: ZEXDOC/ZEXALL.
- Unit tests per device: paging table, blitter cases (modulo sign, descending, transparency), line-draw octants,
  LineCop scripts, maths unit (bits 29:14 of a signed product), audio loop/IRQ, SPI command sequences, PS/2 frames.
- Boot test, run without a window: boot FLOS, run a script, compare a hash of the screen against a reference.
- Manual comparison with the real board: a checklist of demos, games and utilities from `V6_SD_card`, with screenshots
  and notes.

## 9. Later / optional

- Authentic boot: run `rom_617.bin` + `bootcode.epr` with a small config-PIC model. The protocol is: `$88` +
  command (`$D4` address, `$E2` length, `$C9` start databurst); after that, a byte arrives on each rise of the clock
  line (port `$0D`), with port `$09` bit 4 meaning "byte ready". Also an EEPROM image file.
- Version/slot query stubs so `VERS`/`EEPROM.FLX` don't hang.
- Mid-line catch-up rendering; exact DMA and wait-state lengths, taken from the schematics.

## 10. Open items to check while implementing

- Exact port values after the ROM (§7).
- The exact keyboard command exchange in FLOS (`FLOS_keyboard_routines.asm`).
- Exact sprite x/y origin and the line-buffer delay (manual: x = Window_X_START×16−1, y = Window_Y_START×8+1).
- Audio DMA: two samples prefetched per line per channel, and how a channel starts and loops (`sound_system_3_07`).
- The hardware version word bits returned on port `$09` bit 7 (indexed by B).
