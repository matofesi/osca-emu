# OSCA Emulator

An emulator for OSCA, the FPGA architecture of the V6Z80P, with a built-in debugger.
See `PLAN.md` for the design and the phased plan.

## Licence

The emulator's code is MIT (`LICENSE`). The boot ROM and FLOS in `data/` are Phil Ruston's,
free for non-profit, non-commercial use (`data/README.md`). Third-party code: `third_party/README.md`.

V6Z80P documentation, FLOS sources and software: https://v6z80p.darkbyte.sk

## Writing software for OSCA

[`docs/OSCA_DEVELOPER_GUIDE.md`](docs/OSCA_DEVELOPER_GUIDE.md) is a self-contained reference for
writing programs for OSCA and FLOS: hardware (memory, ports, video, sprites, LineCop, blitter, line
draw, audio, interrupts, peripherals), FLOS (commands, program conventions, every kernal call),
pitfalls, and how to build, run and test programs in this emulator. Working examples with an
include file of all equates are in [`docs/examples/`](docs/examples/).

More programs to learn from: [osca_tests](https://github.com/matofesi/osca_tests), 27 small graphics
tutorials and tests for OSCA + FLOS (bitmaps, tiles, sprites, LineCop, blitter, 3D), with sources and
ready-to-run FLX files. They were checked on real hardware (OSCA on Tang) and in this emulator.

## Building (Linux)

Requirements: a C++17 compiler, CMake ≥ 3.20, Ninja (optional), SDL2 and D-Bus (libdbus-1) development files.

On Bazzite / Fedora Atomic the build runs inside the `osca-dev` distrobox:

```sh
distrobox create -n osca-dev -i registry.fedoraproject.org/fedora-toolbox:45 -Y
distrobox enter osca-dev -- sudo dnf install -y gcc-c++ cmake ninja-build gdb 'pkgconfig(sdl2)' dbus-devel dosfstools mtools

distrobox enter osca-dev -- cmake -S . -B build -G Ninja
distrobox enter osca-dev -- cmake --build build
distrobox enter osca-dev -- ./build/osca
```

## Installing

```sh
cmake --install build                    # /usr/local (sudo), or:
cmake --install build --prefix ~/.local  # just for you
```

This installs `osca`, `osca_headless`, `v6-send`, `mksdimg.sh`, a desktop entry, and the
program data (boot ROM, FLOS, symbol files from `data/`) in `<prefix>/share/osca-emu`.

The emulator looks for the boot ROM and FLOS in, in order: `~/.local/share/osca-emu` (your
own copies win), `<prefix>/share/osca-emu` next to the program, `/usr/local/share/osca-emu`,
`/usr/share/osca-emu`, and `data/` when run from the source tree. If they are in none of them
it says where it looked and quits. `--rom` / `--os` (or `rom =` / `os =` in the settings) use
other files.

Your files: settings and window layout in `~/.config/osca-emu/`, the quick save state in
`~/.local/share/osca-emu/osca.state`, screenshots in `~/Pictures`. Nothing is written to the
current folder. (An `osca.ini` / `imgui.ini` in the current folder from earlier versions is
taken over on the first run.)

Flatpak (needs `flatpak install --user flathub org.flatpak.Builder org.freedesktop.Sdk//26.08`):

```sh
tools/make-flatpak.sh                        # build, install, write osca_emu-<version>_amd64.flatpak
flatpak install --user osca_emu-<version>_amd64.flatpak # on the other machine (runtime comes from Flathub)
flatpak run io.github.osca_emu --sd ~/sd.img
```

In the Flatpak the settings live in `~/.var/app/io.github.osca_emu/`, files must be under your
home folder, and host tools can't reach the serial link (the built-in sender, Shift+F9, works).

## Windows

A portable zip for Windows 10 / 11 (64-bit) is cross-compiled on Linux with MinGW-w64
(Fedora: `mingw64-gcc-c++ mingw64-SDL2 mingw64-winpthreads-static`):

```sh
distrobox enter osca-dev -- tools/make-windows-zip.sh   # -> osca_emu-<version>_win64.zip
```

Unzip anywhere and run `osca.exe`; the boot ROM and FLOS are in `data\` next to it. Settings,
window layout and save states are kept in `%APPDATA%\osca-emu`, screenshots go to Pictures.
On Windows the serial link has only the built-in sender (Serial menu, Shift+F9); there is no
pseudo-terminal for PC tools.

## Running

```sh
./build/osca                     # fast-boots FLOS (data/FLOSv614.OSF from a source build)
./build/osca --vga               # VGA jumper fitted (60 Hz)
./build/osca --debug             # start in debugger mode (--no-debug: just the screen)
./build/osca demo.flx            # run a program (see "Running your own program")
./build/osca --os FILE.OSF --rom FILE.bin --paused
./build/osca_headless --frames 150 --out screen.ppm   # no window: boot, run, dump screen
./build/osca_headless --sd sd.img --type 'dir\n' --frames 600 --out dir.ppm
./build/osca_headless ... --dump-video   # also print video registers, sprites, LineCop address
./build/osca_headless ... --view tv      # screen area: tv / display / raw (default raw)
./build/osca_headless ... --wav out.wav  # sound output of the run (48 kHz stereo)
./build/osca_headless ... --joy 0,0x10@700 --mouse 10,-3,1@500   # joystick / mouse input at a frame
./build/osca_headless ... --save-state s.state / --load-state s.state   # --out shot.png writes PNG
./build/osca_headless ... --disasm 5000,20 --dump-z80 mem.bin   # debugging aids
./build/osca_headless --sd sd.img --type 'cd demos\ntl31\n' --type-after 400 --type ' ' --type-after 1000 \
    --frames 3000 --shots 1000,2000,3000 --shot-prefix shot_   # several key presses, several screenshots
```

The emulator starts with just the screen: the window is the picture at an integer scale
(View > Scale: x1, x2, ... as far as the display allows; the first start picks the largest)
and can't be resized. View > Colours makes the colours stronger on the display, as many TVs do
(not in screenshots). In debugger mode the Screen panel has room for the whole raster at its own scale (x1 at first). Debug > Debugger switches
to the debugger (panels, window layout kept in `imgui.ini`) and back; the next start uses the
mode of the last run, unless `--debug` / `--no-debug` say otherwise.

In debugger mode, click the Screen window to give it focus: keys then go to the OSCA's PS/2 keyboard (by
position, US layout). With the focus elsewhere: F5 run/pause, F7 step, F8 step over,
Shift+F8 step out, F6 run to the end of the frame, F9 restart FLOS, F10 insert/eject the SD
card, F11 NMI, F2 / F3 quick save / load state (`osca.state`; the SD image is not part of it),
F4 unlimited speed, F12 PNG screenshot of the emulated screen.

Serial link (FLOS `RX` / `FTX`): the serial port is on a pseudo-terminal linked at
`$XDG_RUNTIME_DIR/osca-serial`, so PC tools use it like a USB adapter, e.g. `v6-send prog.bin`
with FLOS waiting in `RX !` (v6-send uses that link when the emulator runs, else `/dev/ttyUSB0`). The Serial menu also sends a file itself; Shift+F9 restarts FLOS,
types `RX !` and sends the file (fast edit-assemble-run loop), as does `./build/osca --send-run prog.bin`.

Settings (SD image, screen area, sound, volume, keyboard joystick, state file, symbol files,
serial) are kept in `~/.config/osca-emu/osca.ini`; command-line options override them. Ctrl+F12 captures / releases the mouse (clicking the screen also captures it
once a program has enabled the mouse, e.g. `MOUSE`).

Joysticks: game controllers (first = port A, second = port B), or the keyboard joystick on
port A (Machine menu; cursor keys, Right Ctrl / Right Alt fire).

Debugger: the CPU panel has disassembly, breakpoints (PC, memory read/write, port IN/OUT,
interrupt, raster line), an instruction trace and symbols; View > Video memory shows VRAM or
sprite RAM as pictures. Symbol files are pasmo `--equ` style and are re-read when they change.

## Running your own program

```sh
osca demo.flx            # boots FLOS and runs the program
osca demo.flx 40         # ... with arguments
osca demo.fls            # ... with the data files listed in demo.fls
```

The program runs from a temporary SD card that holds only it and FLOS's commands (`/COMMANDS`), so
it loads its files with the normal FLOS calls, exactly as on the real machine. A program with its
data appended to it needs nothing else; one that loads separate files gets them from a list file:

```
; the first entry is the program, with its arguments if it needs any
build/demo.flx 40

font.bin
gfx/*.bin                              ; * and ? in the last part of a path
music/                                 ; a folder with everything in it
../shared/sine.bin = data/sine.bin     ; another name or folder on the card
```

- Paths are relative to the list file. The program goes to the card's root, the other files keep
  their folder. Files from outside the list's folder need a name after `=`.
- Names on the card must fit 8.3. If a file is missing or its name doesn't fit, the emulator says
  which line it is and doesn't start.
- Symbols next to the program (`demo.sym` or `demo.symbol`) are loaded, e.g. for `--break main_loop`.
- **F9** makes the card again from the current files and restarts the program (from any panel; the
  program itself never sees F9). Breakpoints stay, and those on the program's labels move with them.
  If a file is missing, for example because the assembler failed, the running program goes on.
- **Ctrl+Q** quits, from any panel (also without a program file).
- What the program writes to the card is lost: the card is deleted at the end. The SD card menu is
  off meanwhile, and your own SD card image and symbol file settings stay as they were.
- Emulator options can stand before or after the file name (`osca --debug demo.flx 40 --break main`);
  put `--` before arguments that begin with `--` themselves. `osca_headless` takes the same files.

The Flatpak only sees your home folder. For projects elsewhere, once:
`flatpak override --user --filesystem=/path/to/projects io.github.osca_emu`

## SD card

The SD card is a raw disk image file (FAT16, MBR or "superfloppy"). Make one from a
directory (needs `util-linux`, `dosfstools`, `mtools`; no root):

```sh
tools/mksdimg.sh -s 128 sd.img V6_SD_card   # the V6Z80P SD card files
./build/osca --sd sd.img            # also --sd-ro, --sdhc, --no-sd-auto, --no-sound
./build/osca --sd sd.img --symbols myprog.sym --break main   # debugger symbols / breakpoints
./build/osca --sd sd.img --view display   # screen area: tv (default), display, raw; also View menu
```

FLOS sees it as `VOL0:` at boot. Writes go straight to the file. SD card > Choose image... (or
Change image...) picks an image with the system file dialog and inserts it; the Serial menu's
"..." button picks the file to send the same way.

Debug > SD card files... browses the inserted card (FAT16 or FAT32, long file names) and
changes it: Add file... copies a file from the host into the current folder, plus Rename,
Delete (folders with everything in them) and New folder. The emulation is paused while the
window is open; if anything changed, the card is re-inserted when it closes (type `MOUNT` in
FLOS). Names that don't fit 8.3 get a long name and a `NAME~1.EXT` short name, which is what
FLOS 6.x shows.

To change the image from outside the emulator while it runs:

1. Eject the card (F10 or SD card menu).
2. Change the image, e.g. with mtools (`mcopy -i sd.img@@1M file.flx ::/`) or by mounting it:
   ```sh
   udisksctl loop-setup -f sd.img          # -> /dev/loopN
   udisksctl mount -b /dev/loopNp1         # edit files under the printed mount point
   udisksctl unmount -b /dev/loopNp1
   udisksctl loop-delete -b /dev/loopN
   ```
3. The emulator re-inserts the card by itself once the file has changed and is no longer
   attached to a loop device (or insert it from the menu). Type `MOUNT` in FLOS.

The emulator refuses to insert a card read/write while its image is attached to a loop
device, and ejects it if the image gets attached while inserted, so the host and FLOS never
write to the same FAT at once.

## Tests

```sh
./build/osca_tests                 # unit tests (fast)
ctest --test-dir build -LE slow    # everything except the Z80 exercisers
ctest --test-dir build -L slow     # ZEXDOC + ZEXALL (~3-4 minutes each)
```

## Layout

```
core/        emulator core (no SDL/ImGui dependency)
app/         SDL2 + Dear ImGui front end
debug/       debugger components
tests/       unit tests, Z80 exerciser runner, test data
tools/       helper scripts (mksdimg.sh: SD card images, v6-send: serial file transfer)
data/        program data installed with the emulator (boot ROM, FLOS, symbol files)
packaging/   desktop entry, icon, AppStream metadata, Flatpak manifest
third_party/ vendored libraries (see third_party/README.md)
```
