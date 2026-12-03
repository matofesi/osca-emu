#include "app/file_dialog.h"

#include <chrono>

#include "nfd.h"

FileDialog::~FileDialog() {
    if (pending_.valid()) {
        // The portal dialog cannot be closed from here; wait for the user (only at exit, with
        // the dialog still open).
        pending_.wait();
    }
}

void FileDialog::open(int id, const std::string& title, std::vector<Filter> filters, const std::string& default_path) {
    if (busy()) {
        return;
    }
    id_ = id;
    error_.clear();
    pending_ = std::async(std::launch::async, [title, filters = std::move(filters), default_path]() {
        Result r;
        if (NFD_Init() != NFD_OKAY) {
            r.error = NFD_GetError() ? NFD_GetError() : "file dialog unavailable";
            return r;
        }
        std::vector<nfdu8filteritem_t> items;
        for (const auto& f : filters) items.push_back({f.name.c_str(), f.spec.c_str()});
        nfdopendialogu8args_t args{};
        args.filterList = items.empty() ? nullptr : items.data();
        args.filterCount = static_cast<nfdfiltersize_t>(items.size());
        args.defaultPath = default_path.empty() ? nullptr : default_path.c_str();
        args.title = title.c_str();
        nfdu8char_t* out = nullptr;
        const nfdresult_t res = NFD_OpenDialogU8_With(&out, &args);
        if (res == NFD_OKAY) {
            r.path = out;
            NFD_FreePathU8(out);
        } else if (res == NFD_ERROR) {
            r.error = NFD_GetError() ? NFD_GetError() : "file dialog failed";
        }
        NFD_Quit();
        return r;
    });
}

bool FileDialog::poll(int* id, std::string* path) {
    if (!pending_.valid() || pending_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        return false;
    }
    Result r = pending_.get();
    error_ = r.error;
    *id = id_;
    *path = r.path;
    return true;
}
