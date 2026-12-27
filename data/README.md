# Program data

Installed to `<prefix>/share/osca-emu`; the emulator fast-boots FLOS from these files.

| File | What | Origin |
|---|---|---|
| `rom_617.bin` | OSCA FPGA boot ROM v6.17 (512 bytes at $0000) | V6Z80P software package, `ROM/` |
| `FLOSv614.OSF` | FLOS v6.14 operating system | V6Z80P software package, `FLOS/` |
| `FLOS_variables.symbol` | FLOS variable addresses (debugger symbols) | `FLOS/inc/` |
| `OSCA_hardware_equates.asm` | OSCA register names (debugger symbols) | `include/` |
| `commands/` | FLOS's external commands, put on the temporary card of `osca program.flx` | V6Z80P SD card files, `COMMANDS/` |

The V6Z80P PCB design, OSCA FPGA architecture, FLOS operating system, software and schematics
are copyright Phil Ruston 2008-2012 and "can be freely used (and modified as desired) for
non-profit, non-commercial applications"
(https://v6z80p.darkbyte.sk/doku.php?id=disclaimers). They are not covered by this
repository's MIT licence.
