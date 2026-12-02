// Host-side management of the SD card image: insert/eject, loop-device safety check,
// and watching the image file for changes made outside the emulator.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "core/sd_card.h"

namespace osca {

// Loop devices (e.g. "/dev/loop3") whose backing file is the given path (Linux; empty elsewhere).
std::vector<std::string> loop_devices_for(const std::string& path);

class SdHost {
public:
    std::string path;
    bool read_only = false;
    bool sdhc = false;
    bool auto_reinsert = true;  // re-insert automatically when the image changes while ejected

    // Insert the image at `path`. Refuses read/write access while the image is attached
    // to a loop device (it is probably mounted on the host).
    bool insert(SdCard& card, std::string* msg);
    void eject(SdCard& card);

    // True if the image changed on disk since it was ejected (and has not been re-inserted).
    bool changed_since_eject() const { return changed_since_eject_; }

    // Call about once a second. Returns true with a message if something happened.
    bool poll(SdCard& card, std::string* msg);

private:
    int64_t mtime_ns_ = 0;
    int64_t size_ = 0;
    bool changed_since_eject_ = false;
    int stable_polls_ = 0;
    bool was_attached_ = false;  // image was attached to a loop device at the last poll
    bool stat_file(int64_t* mtime, int64_t* size) const;
};

}  // namespace osca
