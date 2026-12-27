OSCA emulator @VERSION@ for Windows 10 / 11 (64-bit)
==================================================

An emulator and debugger for OSCA, the FPGA architecture of the V6Z80P.
https://github.com/matofesi/osca-emu

Running
-------
Unzip anywhere and start osca.exe. It shows the OSCA's screen and fast-boots FLOS (the boot ROM and FLOS are in the
data folder next to it). Nothing is installed; settings, the window layout and save states
are kept in %APPDATA%\osca-emu.

SD card: SD card > Choose image... and pick an SD card image file (FAT16). A ready-made one
with the V6Z80P software is misc/osca_sd_img.zip in the GitHub repository. Type MOUNT in FLOS
after changing the card.

Debug > SD card files... shows the files on the card and lets you add files from your PC
(Add file...), rename, delete and make folders. The emulation pauses while it is open; when
you close it after changes, the card is re-inserted: type MOUNT in FLOS.

Debugger: Debug > Debugger switches to the debugger (CPU, memory, OSCA hardware panels) and
back. The next start uses the mode of the last run.

Running your own program:
  osca.exe demo.flx 40            boots FLOS and runs the program, here with the argument 40
  osca.exe demo.fls               ... with the data files listed in the text file demo.fls:
                                  the program first, then one file, gfx\*.bin or folder\ per line,
                                  or FILE = NAME ON THE CARD; ; starts a comment
It runs from a temporary SD card with FLOS's commands; symbols (demo.sym) next to it are loaded.
F9 makes the card again and restarts the program. Ctrl+Q quits the emulator.

Command line (from a Command Prompt in this folder), for example:
  osca.exe --sd C:\path\to\sd.img
  osca.exe --debug                start in debugger mode
  osca.exe --help                 all options

Keys
----
Keys go to the OSCA. In debugger mode click the Screen window first; with the focus
elsewhere: F5 run / pause, F7 step, F8 step over, Shift+F8 step out, F6 run to the end of
the frame, F9 restart FLOS, Shift+F9 restart and run the serial file, F10 insert / eject the
SD card, F11 NMI, F2 / F3 quick save / load state, F4 unlimited speed, F12 screenshot (to
Pictures). Ctrl+F12 captures / releases the mouse.

Serial link
-----------
Serial > "..." picks a program; Serial > Restart, send and run (Shift+F9) restarts FLOS,
types RX ! and sends it, for a quick edit-assemble-run loop.

osca_headless.exe runs the emulator without a window (scripted tests, screenshots);
see osca_headless.exe --help.

Licences
--------
LICENSE.txt: the emulator (MIT). data\README.md: the boot ROM and FLOS (Phil Ruston; free for
non-profit, non-commercial use). licenses\: Dear ImGui (MIT), nativefiledialog-extended (zlib),
chips Z80 (zlib), SDL2 / SDL3 (zlib).
