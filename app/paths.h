// Where the emulator finds its files and keeps the user's (Linux / XDG conventions).
//
// Program data (boot ROM, FLOS, symbol files) is searched for in, in order:
//   $XDG_DATA_HOME/osca-emu   (~/.local/share/osca-emu: the user's own copies win)
//   <exe>/../share/osca-emu   (the install prefix: /usr/local, ~/.local, a flatpak's /app)
//   /usr/local/share/osca-emu, /usr/share/osca-emu
//   <exe>/../data             (running from a source build: build/../data)
// User files: settings and window layout in $XDG_CONFIG_HOME/osca-emu (~/.config/osca-emu), save
// states in $XDG_DATA_HOME/osca-emu, screenshots in ~/Pictures (or home), the serial-link
// pseudo-terminal in $XDG_RUNTIME_DIR.
// Windows (portable zip): data in <exe>/data (and <exe>/../data in a build tree), with the user's
// own copies, settings, layout and save states in %APPDATA%/osca-emu; screenshots in Pictures.
// Paths are UTF-8 with '/' separators.
#pragma once

#include <string>
#include <vector>

namespace paths {

std::vector<std::string> data_dirs();
// Full path of a program data file, or "" if it is in none of data_dirs().
std::string find_data(const std::string& name);

std::string config_dir();      // created when needed by ensure_dir()
std::string user_data_dir();   // $XDG_DATA_HOME/osca-emu
std::string pictures_dir();
std::string runtime_dir();     // $XDG_RUNTIME_DIR, else /tmp
bool ensure_dir(const std::string& dir);  // mkdir -p
std::string absolute(const std::string& path);  // relative to the current folder; "" stays ""

}  // namespace paths
