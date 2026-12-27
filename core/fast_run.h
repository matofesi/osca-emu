// Fast run: a program from the host (osca demo.flx / osca demo.fls) on a temporary SD card.
//
// - A plan says which host files go where on the card. For a program file (.FLX / .EXE) that is
//   only the program; a list file (.FLS) names the program and the files it needs.
// - write_card() makes a FAT16 image with those files and FLOS's external commands (/COMMANDS).
// - FLOS then boots with that card and the program is started by typing its name, so it runs
//   exactly as on the real machine.
//
// List file: one entry per line, paths relative to the list file; ';' at the start of a line or
// after a space begins a comment.
//   build/demo.flx 40              the first entry: the program, with its arguments if any
//   font.bin                       a file; keeps its folder on the card
//   gfx/*.bin                      wildcards (* and ?) in the last part of a path
//   music/                         a folder with everything in it (not hidden files)
//   ../shared/sine.bin = data/sine.bin    another name or folder on the card
//   ../fonts/*.fnt = fonts/               ... a folder ends with '/'
// The program goes to the card's root. Names on the card must fit 8.3 (FLOS has no long names).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace osca {

struct FastRunPlan {
    struct Item {
        std::string host;  // host path (UTF-8)
        std::string card;  // path on the card: "DATA/SINE.BIN" (upper case, no leading '/')
        std::string from;  // where it was asked for ("demo.fls line 3"), for messages
    };
    std::vector<Item> items;  // items[0] is the program
    std::string program;      // file name on the card: "DEMO.FLX"
    std::string args;
    std::string symbols;      // the program's symbol file (.sym / .symbol next to it), or ""

    // What to type in FLOS (without Enter).
    std::string command() const;
};

// True for names fast run accepts: *.flx, *.exe, *.fls (any case).
bool fast_run_file(const std::string& path);

// Reads the program / list file and finds the files. args, if not empty, replace those in the list.
bool plan_fast_run(const std::string& path, const std::string& args, FastRunPlan* plan, std::string* error);

// Creates the card image (overwriting `image`). commands_dir: FLOS's external commands ("" = none).
bool write_card(const FastRunPlan& plan, const std::string& commands_dir, const std::string& image,
                std::string* error);

// The temporary card image: made in the system's temporary folder and deleted with this object.
class TempCard {
public:
    TempCard() = default;
    ~TempCard() { remove(); }
    TempCard(const TempCard&) = delete;
    TempCard& operator=(const TempCard&) = delete;

    // Makes a new image; the previous one stays until remove_old(), so that a failure (a missing
    // file) leaves the running program its card. Images left by a crash are deleted.
    bool create(const FastRunPlan& plan, const std::string& commands_dir, std::string* error);
    void remove_old();  // once the previous image isn't open any more
    // Call when the image has been opened: where the system allows it, its name is removed at
    // once, so nothing can be left behind.
    void opened();
    void remove();
    const std::string& path() const { return path_; }

private:
    std::string path_, old_;
};

}  // namespace osca
