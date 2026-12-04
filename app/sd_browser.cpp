#include "app/sd_browser.h"

#include <sys/stat.h>

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <iterator>

#include "imgui.h"

using osca::FatImage;

namespace {

std::string lower_ascii(const std::string& s) {
    std::string r = s;
    for (char& c : r) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
    }
    return r;
}

std::string size_text(uint64_t n) {
    char buf[32];
    if (n < 10000) std::snprintf(buf, sizeof(buf), "%llu", static_cast<unsigned long long>(n));
    else if (n < 10000ull * 1024) std::snprintf(buf, sizeof(buf), "%llu KB", static_cast<unsigned long long>((n + 1023) / 1024));
    else std::snprintf(buf, sizeof(buf), "%.1f MB", n / (1024.0 * 1024.0));
    return buf;
}

std::string date_text(uint16_t date, uint16_t time) {
    if (!date) return "";
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d", 1980 + (date >> 9), (date >> 5) & 15, date & 31,
                  time >> 11, (time >> 5) & 63);
    return buf;
}

}  // namespace

void SdBrowser::open(const std::string& image, bool read_only, const std::string& why) {
    image_ = image;
    read_only_why_ = read_only ? why : "";
    path_.clear();
    entries_.clear();
    selected_ = -1;
    changed_ = false;
    add_requested_ = false;
    pending_data_.clear();
    message_.clear();
    open_ = true;
    appearing_ = true;
    std::string err;
    if (!fat_.open(image, read_only, &err)) {
        error(err);
        return;
    }
    refresh();
}

bool SdBrowser::take_add_request() {
    const bool r = add_requested_;
    add_requested_ = false;
    return r;
}

void SdBrowser::error(const std::string& msg) {
    message_ = msg;
    message_is_error_ = true;
}

void SdBrowser::info(const std::string& msg) {
    message_ = msg;
    message_is_error_ = false;
}

void SdBrowser::refresh() {
    std::string err;
    if (!fat_.list(dir(), &entries_, &err)) {
        error(err);
        entries_.clear();
    }
    std::sort(entries_.begin(), entries_.end(), [](const FatImage::Entry& a, const FatImage::Entry& b) {
        if (a.dir != b.dir) return a.dir;
        const std::string la = lower_ascii(a.name), lb = lower_ascii(b.name);
        return la != lb ? la < lb : a.name < b.name;
    });
    selected_ = std::min(selected_, static_cast<int>(entries_.size()) - 1);
}

void SdBrowser::enter(const FatImage::Entry& e) {
    path_.push_back({e.cluster, e.name});
    selected_ = -1;
    refresh();
}

void SdBrowser::up() {
    if (path_.empty()) return;
    const std::string from = path_.back().name;
    path_.pop_back();
    refresh();
    selected_ = -1;
    for (size_t i = 0; i < entries_.size(); ++i) {  // keep the folder we came from selected
        if (entries_[i].name == from) selected_ = static_cast<int>(i);
    }
}

std::string SdBrowser::dir_text() const {
    std::string t = "/";
    for (const auto& l : path_) t += l.name + "/";
    return t;
}

void SdBrowser::add_host_file(const std::string& path) {
    if (!fat_.is_open() || fat_.read_only()) return;
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        error("Can't read " + path);
        return;
    }
    std::vector<uint8_t> data((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    const size_t slash = path.find_last_of("/\\");
    const std::string name = path.substr(slash == std::string::npos ? 0 : slash + 1);
    // The host file's modification time.
    uint16_t date = FatImage::fat_date(1980, 1, 1), time = 0;
    struct stat st{};
    if (stat(path.c_str(), &st) == 0) {
        const std::time_t t = st.st_mtime;
        if (const std::tm* lt = std::localtime(&t)) {
            date = FatImage::fat_date(lt->tm_year + 1900, lt->tm_mon + 1, lt->tm_mday);
            time = FatImage::fat_time(lt->tm_hour, lt->tm_min, lt->tm_sec);
        }
    }
    for (const auto& e : entries_) {
        if (lower_ascii(e.name) == lower_ascii(name) || lower_ascii(e.short_name) == lower_ascii(name)) {
            if (e.dir) {
                error("A folder called \"" + e.name + "\" is already here");
                return;
            }
            pending_name_ = name;
            pending_data_ = std::move(data);
            pending_date_ = date;
            pending_time_ = time;
            open_popup_ = "Replace file?";
            return;
        }
    }
    add_data(name, data, date, time, false);
}

void SdBrowser::add_data(const std::string& name, const std::vector<uint8_t>& data, uint16_t date, uint16_t time,
                         bool replace) {
    std::string err;
    if (replace) {
        for (const auto& e : entries_) {
            if (!e.dir && (lower_ascii(e.name) == lower_ascii(name) || lower_ascii(e.short_name) == lower_ascii(name))) {
                if (!fat_.remove(dir(), e, &err)) {
                    error(err);
                    return;
                }
                changed_ = true;
                break;
            }
        }
    }
    const bool ok = fat_.add_file(dir(), name, data, date, time, &err);
    refresh();
    if (!ok) {
        error(err);
        return;
    }
    changed_ = true;
    info("Added " + name + " (" + size_text(data.size()) + ")");
    for (size_t i = 0; i < entries_.size(); ++i) {
        if (entries_[i].name == name) selected_ = static_cast<int>(i);
    }
}

void SdBrowser::draw_popups() {
    if (open_popup_) {
        ImGui::OpenPopup(open_popup_);
        open_popup_ = nullptr;
    }
    const ImVec2 centre = ImGui::GetMainViewport()->GetCenter();
    const bool sel = selected_ >= 0 && selected_ < static_cast<int>(entries_.size());
    const float field = ImGui::GetFontSize() * 30;
    std::string err;

    ImGui::SetNextWindowPos(centre, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Rename", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        if (sel) ImGui::Text("Rename \"%s\" to:", entries_[selected_].name.c_str());
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(field);
        const bool enter = ImGui::InputText("##name", edit_, sizeof(edit_), ImGuiInputTextFlags_EnterReturnsTrue);
        if ((ImGui::Button("Rename") || enter) && sel) {
            const FatImage::Entry e = entries_[selected_];
            const std::string to = edit_;
            if (fat_.rename(dir(), e, to, &err)) {
                changed_ = true;
                refresh();
                for (size_t i = 0; i < entries_.size(); ++i) {
                    if (entries_[i].name == to) selected_ = static_cast<int>(i);
                }
                info("Renamed " + e.name + " to " + to);
            } else {
                error(err);
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    ImGui::SetNextWindowPos(centre, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("New folder", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted("Name of the new folder:");
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(field);
        const bool enter = ImGui::InputText("##name", edit_, sizeof(edit_), ImGuiInputTextFlags_EnterReturnsTrue);
        if (ImGui::Button("Create") || enter) {
            const std::time_t t = std::time(nullptr);
            const std::tm* lt = std::localtime(&t);
            const std::string name = edit_;
            if (fat_.make_dir(dir(), name, FatImage::fat_date(lt->tm_year + 1900, lt->tm_mon + 1, lt->tm_mday),
                              FatImage::fat_time(lt->tm_hour, lt->tm_min, lt->tm_sec), &err)) {
                changed_ = true;
                refresh();
                for (size_t i = 0; i < entries_.size(); ++i) {
                    if (entries_[i].name == name) selected_ = static_cast<int>(i);
                }
                info("Created folder " + name);
            } else {
                error(err);
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    ImGui::SetNextWindowPos(centre, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Delete?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        if (sel) {
            const auto& e = entries_[selected_];
            if (e.dir) {
                ImGui::Text("Delete the folder \"%s\" and everything in it?", e.name.c_str());
            } else {
                ImGui::Text("Delete \"%s\"?", e.name.c_str());
            }
        }
        if (ImGui::Button("Delete") && sel) {
            const FatImage::Entry e = entries_[selected_];
            if (fat_.remove(dir(), e, &err)) {
                changed_ = true;
                info("Deleted " + e.name);
            } else {
                error(err);
            }
            refresh();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    ImGui::SetNextWindowPos(centre, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Replace file?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("\"%s\" is already here. Replace it?", pending_name_.c_str());
        if (ImGui::Button("Replace")) {
            add_data(pending_name_, pending_data_, pending_date_, pending_time_, true);
            pending_data_.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            pending_data_.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

bool SdBrowser::draw() {
    if (!open_) return false;
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float fs = ImGui::GetFontSize();
    if (appearing_) {
        ImGui::SetNextWindowSize(ImVec2(std::min(fs * 62, vp->WorkSize.x * 0.95f), std::min(fs * 32, vp->WorkSize.y * 0.95f)));
        ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowFocus();
        appearing_ = false;
    }
    bool keep = true;
    if (!ImGui::Begin("SD card files (emulation paused)", &keep, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoCollapse)) {
        ImGui::End();
        if (!keep) {
            fat_.close();
            open_ = false;
            return true;
        }
        return false;
    }
    const bool can_write = fat_.is_open() && !fat_.read_only();
    const bool sel = selected_ >= 0 && selected_ < static_cast<int>(entries_.size());

    // Toolbar.
    ImGui::BeginDisabled(path_.empty());
    if (ImGui::Button("Top")) {
        path_.clear();
        selected_ = -1;
        refresh();
    }
    ImGui::SameLine();
    if (ImGui::Button("Up")) up();
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!can_write);
    if (ImGui::Button("Add file...")) add_requested_ = true;
    ImGui::SameLine();
    if (ImGui::Button("New folder...")) {
        edit_[0] = 0;
        open_popup_ = "New folder";
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!can_write || !sel);
    if (ImGui::Button("Rename...") && sel) {
        std::snprintf(edit_, sizeof(edit_), "%s", entries_[selected_].name.c_str());
        open_popup_ = "Rename";
    }
    ImGui::SameLine();
    if (ImGui::Button("Delete...")) open_popup_ = "Delete?";
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Close")) keep = false;

    if (fat_.is_open()) {
        ImGui::TextDisabled("%s  FAT%d%s%s  %s free", fat_.label().empty() ? "VOL0:" : (fat_.label() + ":").c_str(),
                            fat_.fat_bits(), fat_.read_only() ? "  read-only" : "",
                            read_only_why_.empty() ? "" : (" (" + read_only_why_ + ")").c_str(),
                            size_text(fat_.free_bytes()).c_str());
    }
    ImGui::Text("%s", dir_text().c_str());

    // Listing.
    const float footer = ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y;
    const ImGuiTableFlags tf = ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter |
                               ImGuiTableFlags_BordersV | ImGuiTableFlags_Resizable;
    if (ImGui::BeginTable("files", 3, tf, ImVec2(0, -footer))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Size", ImGuiTableColumnFlags_WidthFixed, fs * 6);
        ImGui::TableSetupColumn("Modified", ImGuiTableColumnFlags_WidthFixed, fs * 9);
        ImGui::TableHeadersRow();
        const ImGuiSelectableFlags sf = ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick;
        if (!path_.empty()) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (ImGui::Selectable("[..]", false, sf) && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                up();
            }
        }
        int open_index = -1;
        for (int i = 0; i < static_cast<int>(entries_.size()); ++i) {
            const auto& e = entries_[i];
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::PushID(i);
            const std::string label = e.dir ? "[" + e.name + "]" : e.name;
            if (ImGui::Selectable(label.c_str(), selected_ == i, sf)) {
                selected_ = i;
                if (e.dir && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) open_index = i;
            }
            if (ImGui::IsItemHovered() && (e.name != e.short_name || ImGui::CalcTextSize(label.c_str()).x >
                                                                        ImGui::GetColumnWidth())) {
                ImGui::SetTooltip("%s\nShort (8.3) name: %s", e.name.c_str(), e.short_name.c_str());
            }
            ImGui::PopID();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(e.dir ? "<DIR>" : size_text(e.size).c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(date_text(e.date, e.time).c_str());
        }
        ImGui::EndTable();
        // Keys while the window has focus (and no popup is open).
        if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::IsAnyItemActive() &&
            !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId)) {
            const int n = static_cast<int>(entries_.size());
            if (ImGui::IsKeyPressed(ImGuiKey_DownArrow) && n) selected_ = std::min(selected_ + 1, n - 1);
            if (ImGui::IsKeyPressed(ImGuiKey_UpArrow) && n) selected_ = std::max(selected_ - 1, 0);
            if ((ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter)) && sel &&
                entries_[selected_].dir) {
                open_index = selected_;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_Backspace)) up();
            if (ImGui::IsKeyPressed(ImGuiKey_Delete) && sel && can_write) open_popup_ = "Delete?";
        }
        if (open_index >= 0) {
            const FatImage::Entry e = entries_[open_index];
            enter(e);
        }
    }
    if (!message_.empty()) {
        ImGui::TextColored(message_is_error_ ? ImVec4(1, 0.45f, 0.45f, 1) : ImVec4(0.6f, 0.9f, 0.6f, 1), "%s",
                           message_.c_str());
    } else {
        ImGui::TextDisabled("Double-click or Enter opens a folder, Backspace goes up. Changes are written at once.");
    }
    draw_popups();
    ImGui::End();
    if (!keep) {
        fat_.close();
        open_ = false;
        return true;
    }
    return false;
}
