#include "core/sd_host.h"

#include <sys/stat.h>

#include <climits>
#include <cstdlib>
#include <fstream>

#if defined(__linux__)
#include <dirent.h>
#endif

namespace osca {

namespace {
[[maybe_unused]] std::string real_path(const std::string& p) {
#if defined(__linux__) || defined(__APPLE__)
    char buf[PATH_MAX];
    if (realpath(p.c_str(), buf)) {
        return buf;
    }
#endif
    return p;
}
}  // namespace

std::vector<std::string> loop_devices_for(const std::string& path) {
    std::vector<std::string> out;
#if defined(__linux__)
    const std::string target = real_path(path);
    DIR* d = opendir("/sys/block");
    if (!d) {
        return out;
    }
    while (dirent* e = readdir(d)) {
        const std::string name = e->d_name;
        if (name.rfind("loop", 0) != 0) {
            continue;
        }
        std::ifstream f("/sys/block/" + name + "/loop/backing_file");
        std::string backing;
        if (f && std::getline(f, backing)) {
            // The kernel appends " (deleted)" if the file was removed.
            if (backing == target) {
                out.push_back("/dev/" + name);
            }
        }
    }
    closedir(d);
#else
    (void)path;
#endif
    return out;
}

bool SdHost::stat_file(int64_t* mtime, int64_t* size) const {
    struct stat st {};
    if (path.empty() || ::stat(path.c_str(), &st) != 0) {
        return false;
    }
#if defined(__APPLE__)
    *mtime = static_cast<int64_t>(st.st_mtimespec.tv_sec) * 1000000000 + st.st_mtimespec.tv_nsec;
#elif defined(_WIN32)
    *mtime = static_cast<int64_t>(st.st_mtime) * 1000000000;
#else
    *mtime = static_cast<int64_t>(st.st_mtim.tv_sec) * 1000000000 + st.st_mtim.tv_nsec;
#endif
    *size = static_cast<int64_t>(st.st_size);
    return true;
}

bool SdHost::insert(SdCard& card, std::string* msg) {
    if (path.empty()) {
        *msg = "no SD card image selected";
        return false;
    }
    bool ro = read_only;
    const auto loops = loop_devices_for(path);
    if (!loops.empty() && !ro) {
        *msg = "SD image is attached to " + loops.front() +
               " (mounted on the host?) - unmount and detach it first (udisksctl unmount / loop-delete)";
        return false;
    }
    std::string err;
    if (!card.insert(path, ro, sdhc, &err)) {
        *msg = err;
        return false;
    }
    stat_file(&mtime_ns_, &size_);
    changed_since_eject_ = false;
    was_attached_ = !loops.empty();
    *msg = "SD card inserted: " + path + (ro ? " (read-only)" : "") + " - use MOUNT in FLOS";
    return true;
}

void SdHost::eject(SdCard& card) {
    card.eject();
    changed_since_eject_ = false;
    stat_file(&mtime_ns_, &size_);
}

bool SdHost::poll(SdCard& card, std::string* msg) {
    if (path.empty()) {
        return false;
    }
    const bool attached = !loop_devices_for(path).empty();
    const bool newly_attached = attached && !was_attached_;
    was_attached_ = attached;

    if (card.inserted()) {
        if (newly_attached && !card.read_only()) {
            // Both the host kernel and the emulated OS writing the same FAT would corrupt it.
            card.eject();
            stat_file(&mtime_ns_, &size_);
            *msg = "SD image was attached to a loop device on the host - card ejected to protect it";
            return true;
        }
        return false;
    }

    int64_t mt = 0, sz = 0;
    if (!stat_file(&mt, &sz)) {
        return false;
    }
    if (mt != mtime_ns_ || sz != size_) {
        mtime_ns_ = mt;
        size_ = sz;
        changed_since_eject_ = true;
        stable_polls_ = 0;
    } else {
        ++stable_polls_;
    }
    // Re-insert once the image has changed, has stopped changing (two quiet polls) and is
    // no longer attached on the host.
    if (auto_reinsert && changed_since_eject_ && stable_polls_ >= 2 && !attached) {
        return insert(card, msg);
    }
    return false;
}

}  // namespace osca
