// System "open file" dialog (nativefiledialog-extended; on Linux through the XDG desktop portal,
// which also works inside a Flatpak). The dialog runs on its own thread, so the emulator keeps
// running while it is open; poll() picks up the answer.
#pragma once

#include <future>
#include <string>
#include <utility>
#include <vector>

class FileDialog {
public:
    struct Filter {
        std::string name;  // e.g. "SD card images"
        std::string spec;  // comma-separated extensions without dots, e.g. "img,bin"
    };
    ~FileDialog();

    bool busy() const { return pending_.valid(); }
    // Opens the dialog for the request `id` (unless one is already open). default_path: a file or
    // folder to start in (may be empty).
    void open(int id, const std::string& title, std::vector<Filter> filters, const std::string& default_path);
    // When the dialog has closed: true, with its request id and the chosen file ("" = cancelled or
    // failed; then error() says why if it failed).
    bool poll(int* id, std::string* path);
    const std::string& error() const { return error_; }

private:
    struct Result {
        std::string path, error;
    };
    std::future<Result> pending_;
    int id_ = 0;
    std::string error_;
};
