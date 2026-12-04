// Debug > SD card files: browse the inserted card's FAT file system and change it (add files
// from the host, rename, delete, new folder). The caller pauses the emulation while it is
// open and re-inserts the card afterwards if something changed (FLOS then needs MOUNT).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "core/fat_image.h"

class SdBrowser {
public:
    // Opens the window on an image. read_only: browse only (why says so in the window).
    void open(const std::string& image, bool read_only, const std::string& why);
    bool is_open() const { return open_; }
    void close() {
        fat_.close();
        open_ = false;
    }
    // Draws the window; returns true on the frame it was closed.
    bool draw();
    bool changed() const { return changed_; }
    // The user asked to add a file: true once; the caller shows a file dialog and passes the
    // chosen file to add_host_file().
    bool take_add_request();
    void add_host_file(const std::string& path);

private:
    struct Level {
        uint32_t cluster;
        std::string name;
    };
    void refresh();
    void enter(const osca::FatImage::Entry& e);
    void up();
    void error(const std::string& msg);
    void info(const std::string& msg);
    uint32_t dir() const { return path_.empty() ? 0 : path_.back().cluster; }
    std::string dir_text() const;
    void add_data(const std::string& name, const std::vector<uint8_t>& data, uint16_t date, uint16_t time,
                  bool replace);
    void draw_popups();

    osca::FatImage fat_;
    bool open_ = false;
    bool changed_ = false;
    bool add_requested_ = false;
    bool appearing_ = false;
    std::string image_;
    std::string read_only_why_;
    std::vector<Level> path_;  // empty = root
    std::vector<osca::FatImage::Entry> entries_;  // directories first, by name
    int selected_ = -1;
    std::string message_;
    bool message_is_error_ = false;
    char edit_[1024] = {};
    // A file to add whose name is taken: waits for "Replace?".
    std::string pending_name_;
    std::vector<uint8_t> pending_data_;
    uint16_t pending_date_ = 0, pending_time_ = 0;
    const char* open_popup_ = nullptr;  // popup to open on the next draw
};
