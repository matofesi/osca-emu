# Third-party code (vendored, git metadata removed)

| Directory | Project | Version | Licence |
|---|---|---|---|
| `chips/` | https://github.com/floooh/chips (only `chips/z80.h` is used) | commit `7ef8776f637a6424ac615da64de6b968b06de791` (2026-11-08) | zlib |
| `imgui/` | https://github.com/ocornut/imgui | `v1.92.5` (`6d910d5487d11ca567b61c7824b0c78c569d62f0`) | MIT |
| `nfd/` | https://github.com/btzy/nativefiledialog-extended (system file dialog, built with the XDG desktop portal backend; `src/`, `CMakeLists.txt`, `LICENSE`, `README.md` only) | `v1.4.1` (`65b2f070a0fcfee0d453a64e770a217ab0b6ff4f`) | zlib |

`imgui/imgui_demo.cpp` (the demo window) is left out: the emulator does not use it.

Test data in `tests/data/`:

| File | Origin | Licence |
|---|---|---|
| `zexdoc.com`, `zexall.com` | Frank Cringle's Z80 instruction exerciser, from https://github.com/floooh/chips-test (`tests/roms`) | GPL v2 (test data only, not linked into the emulator) |
