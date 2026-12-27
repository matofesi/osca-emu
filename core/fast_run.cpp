#include "core/fast_run.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <random>
#include <system_error>

#include "core/fat_image.h"
#include "core/ps2_text.h"

namespace fs = std::filesystem;

namespace osca {

namespace {

constexpr size_t kMaxCommand = 38;  // measured: FLOS 6.14 loses the 39th character

std::string upper(std::string s) {
    for (char& c : s) {
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 32);
    }
    return s;
}

std::string trim(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
}

bool is_space(char c) { return c == ' ' || c == '\t'; }

std::string extension(const std::string& path) {
    const size_t dot = path.rfind('.');
    return dot == std::string::npos || path.find('/', dot) != std::string::npos ? "" : upper(path.substr(dot));
}

bool is_program(const std::string& path) {
    const std::string e = extension(path);
    return e == ".FLX" || e == ".EXE";
}

bool name_8_3(const std::string& name) {
    const size_t dot = name.find('.');
    const std::string base = name.substr(0, dot), ext = dot == std::string::npos ? "" : name.substr(dot + 1);
    if (base.empty() || base.size() > 8 || ext.size() > 3 || (dot != std::string::npos && ext.empty())) return false;
    for (char c : base + ext) {
        const bool alnum = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
        if (!alnum && (c == 0 || !std::strchr("!#$%&'()-@^_`{}~", c))) return false;
    }
    return true;
}

// '*' and '?', any case.
bool matches(const char* pattern, const char* name) {
    for (; *pattern; ++pattern, ++name) {
        if (*pattern == '*') {
            for (const char* n = name;; ++n) {
                if (matches(pattern + 1, n)) return true;
                if (!*n) return false;
            }
        }
        if (!*name) return false;
        if (*pattern != '?' && upper(std::string(1, *pattern)) != upper(std::string(1, *name))) return false;
    }
    return !*name;
}

// "a/./b//c" -> {"a", "b", "c"}; ".." goes up. Returns false if it leaves the start.
bool split_card_path(const std::string& path, std::vector<std::string>* parts) {
    parts->clear();
    for (size_t i = 0; i <= path.size();) {
        const size_t e = std::min(path.find('/', i), path.size());
        const std::string p = path.substr(i, e - i);
        i = e + 1;
        if (p.empty() || p == ".") continue;
        if (p == "..") {
            if (parts->empty()) return false;
            parts->pop_back();
        } else {
            parts->push_back(p);
        }
    }
    return true;
}

bool is_absolute(const std::string& p) {
    return (!p.empty() && p[0] == '/') || (p.size() > 1 && p[1] == ':');
}

class Planner {
public:
    Planner(FastRunPlan* plan, std::string* error) : plan_(plan), error_(error) {}

    bool fail(const std::string& from, const std::string& what) {
        *error_ = from.empty() ? what : from + ": " + what;
        return false;
    }

    bool add(const fs::path& host, const std::vector<std::string>& card, const std::string& from) {
        std::string path;
        for (const auto& p : card) {
            if (!name_8_3(p)) {
                return fail(from, "\"" + p + "\" is not an 8.3 name, FLOS can't use it (rename it, or give the name "
                                  "on the card after '=')");
            }
            path += (path.empty() ? "" : "/") + upper(p);
        }
        std::error_code ec;
        const auto it = placed_.find(path);
        if (it != placed_.end()) {
            if (fs::equivalent(it->second, host, ec)) return true;  // listed twice
            return fail(from, "two files would be " + path + " on the card: " + it->second.u8string() + " and " +
                              host.u8string());
        }
        placed_[path] = host;
        plan_->items.push_back({host.u8string(), path, from});
        return true;
    }

    // A folder with everything in it, except hidden files.
    bool add_dir(const fs::path& dir, const std::vector<std::string>& card, const std::string& from) {
        if (card.size() > 16) return fail(from, "folders nested too deeply in " + dir.u8string());
        std::vector<fs::path> entries;
        if (!list(dir, &entries)) return fail(from, "can't read the folder " + dir.u8string());
        for (const auto& p : entries) {
            const std::string name = p.filename().u8string();
            if (name[0] == '.') continue;
            std::vector<std::string> to = card;
            to.push_back(name);
            std::error_code ec;
            if (fs::is_directory(p, ec) ? !add_dir(p, to, from) : !add(p, to, from)) return false;
        }
        return true;
    }

    bool program(const fs::path& host, const std::string& from) {
        std::error_code ec;
        if (!fs::is_regular_file(host, ec)) return fail(from, "program not found: " + host.u8string());
        const std::string name = host.filename().u8string();
        if (!add(host, {name}, from)) return false;
        plan_->program = upper(name);
        for (const char* e : {".sym", ".symbol", ".SYM", ".SYMBOL"}) {
            fs::path s = host;
            s.replace_extension(e);
            if (fs::is_regular_file(s, ec)) {
                plan_->symbols = s.u8string();
                break;
            }
        }
        return true;
    }

    // One line after the program's.
    bool entry(const fs::path& base, const std::string& line, const std::string& from) {
        const size_t eq = line.find('=');
        std::string src = trim(line.substr(0, eq));
        std::string dst = eq == std::string::npos ? "" : trim(line.substr(eq + 1));
        if (src.empty()) return fail(from, "no file name before '='");
        if (eq != std::string::npos && dst.empty()) return fail(from, "no name after '='");
        std::replace(src.begin(), src.end(), '\\', '/');
        std::replace(dst.begin(), dst.end(), '\\', '/');

        const size_t slash = src.rfind('/');
        const std::string last = slash == std::string::npos ? src : src.substr(slash + 1);
        const std::string folder = slash == std::string::npos ? "" : src.substr(0, slash + 1);
        const bool wild = last.find_first_of("*?") != std::string::npos;
        if (folder.find_first_of("*?") != std::string::npos) {
            return fail(from, "* and ? work only in the last part of a path: " + src);
        }
        const fs::path host = base / fs::u8path(src);
        std::error_code ec;
        const bool dir = !wild && fs::is_directory(host, ec);
        if (!wild && !dir && !fs::is_regular_file(host, ec)) return fail(from, "not found: " + host.u8string());

        // Where it goes: for a wildcard or a folder, `to` is the folder on the card.
        std::vector<std::string> to;
        if (dst.empty()) {
            if (is_absolute(src) || !split_card_path(wild ? folder : src, &to)) {
                return fail(from, "outside the list file's folder: give the name on the card, as in " + src + " = " +
                                  (wild || dir ? "data/" : "data/" + last));
            }
        } else {
            if (!split_card_path(dst, &to) || (!dst.empty() && dst.size() > 1 && dst[1] == ':')) {
                return fail(from, "not a path on the card: " + dst);
            }
            if (!wild && !dir && (to.empty() || dst.back() == '/')) to.push_back(last);
        }
        if (dir) return add_dir(host, to, from);
        if (!wild) return add(host, to, from);

        std::vector<fs::path> entries;
        const fs::path in = folder.empty() ? base : base / fs::u8path(folder);
        if (!list(in, &entries)) return fail(from, "can't read the folder " + in.u8string());
        bool any = false;
        for (const auto& p : entries) {
            const std::string name = p.filename().u8string();
            if ((name[0] == '.' && last[0] != '.') || fs::is_directory(p, ec) || !matches(last.c_str(), name.c_str())) {
                continue;
            }
            any = true;
            std::vector<std::string> file = to;
            file.push_back(name);
            if (!add(p, file, from)) return false;
        }
        return any || fail(from, "no file matches " + src);
    }

    // A name can't be both a file and a folder.
    bool check_folders() {
        for (const auto& it : plan_->items) {
            for (size_t s = it.card.find('/'); s != std::string::npos; s = it.card.find('/', s + 1)) {
                if (placed_.count(it.card.substr(0, s))) {
                    return fail(it.from, it.card.substr(0, s) + " would be both a file and a folder on the card");
                }
            }
        }
        return true;
    }

private:
    static bool list(const fs::path& dir, std::vector<fs::path>* out) {
        std::error_code ec;
        fs::directory_iterator it(dir, ec);
        if (ec) return false;
        for (; it != fs::directory_iterator(); it.increment(ec)) {
            if (ec) return false;
            out->push_back(it->path());
        }
        std::sort(out->begin(), out->end());
        return !ec;
    }

    FastRunPlan* plan_;
    std::string* error_;
    std::map<std::string, fs::path> placed_;  // card path -> host file
};

// "my demo/demo.flx 40" -> path and arguments. Returns false if no program is named.
bool split_program(const std::string& line, std::string* path, std::string* args) {
    for (size_t i = 0; i <= line.size(); ++i) {
        if ((i == line.size() || is_space(line[i])) && is_program(line.substr(0, i))) {
            *path = line.substr(0, i);
            *args = trim(line.substr(i));
            return true;
        }
    }
    return false;
}

bool check_command(const FastRunPlan& plan, std::string* error) {
    static const char* const kInternal[] = {"B", "C", "CD", "CLS", "COLOUR", "D", "DEL", "DIR", "EXEC", "F", "FORMAT",
                                            "G", "H", "LB", "M", "MD", "MOUNT", "R", "RD", "RN", "RX", "SB", "T", "TX"};
    const std::string name = plan.program.substr(0, plan.program.rfind('.'));
    for (const char* k : kInternal) {
        if (name == k) {
            *error = name + " is a command built into FLOS, which would run instead of " + plan.program +
                     ": rename the program";
            return false;
        }
    }
    const std::string cmd = plan.command();
    if (cmd.size() > kMaxCommand) {
        *error = "The command is longer than FLOS allows (" + std::to_string(kMaxCommand) + " characters): " + cmd;
        return false;
    }
    for (char c : cmd) {
        bool shift;
        if (c != ' ' && !ascii_to_ps2(c, &shift)) {
            *error = "Can't be typed in FLOS: " + cmd;
            return false;
        }
    }
    return true;
}

struct CardFile {
    fs::path host;
    std::string card;
    uint64_t size;
};

void fat_stamp(const fs::path& p, uint16_t* date, uint16_t* time) {
    // file_time_type's epoch isn't fixed in C++17: go through the difference to now.
    std::error_code ec;
    const auto written = fs::last_write_time(p, ec);
    std::time_t t = std::time(nullptr);
    if (!ec) {
        t -= std::chrono::duration_cast<std::chrono::seconds>(fs::file_time_type::clock::now() - written).count();
    }
    const std::tm* tm = std::localtime(&t);
    *date = tm ? FatImage::fat_date(tm->tm_year + 1900, tm->tm_mon + 1, tm->tm_mday) : FatImage::fat_date(1980, 1, 1);
    *time = tm ? FatImage::fat_time(tm->tm_hour, tm->tm_min, tm->tm_sec) : 0;
}

}  // namespace

std::string FastRunPlan::command() const {
    std::string c = program.substr(0, program.rfind('.'));
    for (char& ch : c) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch + 32);
    }
    return args.empty() ? c : c + " " + args;
}

bool fast_run_file(const std::string& path) { return is_program(path) || extension(path) == ".FLS"; }

bool plan_fast_run(const std::string& path_in, const std::string& args, FastRunPlan* plan, std::string* error) {
    *plan = FastRunPlan();
    std::string path = path_in;
#if defined(_WIN32)
    std::replace(path.begin(), path.end(), '\\', '/');
#endif
    std::error_code ec;
    Planner planner(plan, error);
    const fs::path file = fs::absolute(fs::u8path(path), ec);
    if (is_program(path)) {
        if (!planner.program(file, "")) return false;
        plan->args = trim(args);
        return check_command(*plan, error);
    }
    std::ifstream f(file, std::ios::binary);
    if (!f || fs::is_directory(file, ec)) {
        *error = "Can't read " + path;
        return false;
    }
    const std::string list_name = file.filename().u8string();
    const fs::path base = file.parent_path();
    std::string line;
    for (int n = 1; std::getline(f, line); ++n) {
        if (n == 1 && line.compare(0, 3, "\xEF\xBB\xBF") == 0) line.erase(0, 3);  // UTF-8 mark (Windows editors)
        for (size_t i = 0; i < line.size(); ++i) {
            if (line[i] == ';' && (i == 0 || is_space(line[i - 1]))) line.resize(i);
        }
        line = trim(line);
        if (line.empty()) continue;
        const std::string from = list_name + " line " + std::to_string(n);
        if (plan->program.empty()) {
            std::string prog;
            if (!split_program(line, &prog, &plan->args)) {
                return planner.fail(from, "the first entry must be the program (.flx or .exe), not \"" + line + "\"");
            }
            std::replace(prog.begin(), prog.end(), '\\', '/');
            if (!planner.program(base / fs::u8path(prog), from)) return false;
        } else if (!planner.entry(base, line, from)) {
            return false;
        }
    }
    if (plan->program.empty()) return planner.fail(list_name, "no program in the list");
    if (!trim(args).empty()) plan->args = trim(args);
    return planner.check_folders() && check_command(*plan, error);
}

bool write_card(const FastRunPlan& plan, const std::string& commands_dir, const std::string& image,
                std::string* error) {
    std::vector<CardFile> files;
    std::map<std::string, uint32_t> dirs;  // folder on the card -> its cluster
    uint64_t total = 0;
    auto want = [&](const fs::path& host, const std::string& card) {
        std::error_code ec;
        const uint64_t size = fs::file_size(host, ec);
        if (ec) {
            *error = "Can't read " + host.u8string();
            return false;
        }
        files.push_back({host, card, size});
        total += size + 32768;  // at most one partly used cluster (and a share of a folder's)
        return true;
    };
    for (const auto& it : plan.items) {
        if (!want(fs::u8path(it.host), it.card)) return false;
    }
    if (!commands_dir.empty()) {
        std::error_code ec;
        for (fs::directory_iterator it(fs::u8path(commands_dir), ec), end; !ec && it != end; it.increment(ec)) {
            const std::string name = upper(it->path().filename().u8string());
            const std::string card = "COMMANDS/" + name;
            // The list's own files win.
            const bool own = std::any_of(files.begin(), files.end(), [&](const CardFile& f) {
                return f.card == card || f.card == "COMMANDS";
            });
            if (is_program(name) && name_8_3(name) && !own && !want(it->path(), card)) return false;
        }
    }
    const uint64_t mb = std::max<uint64_t>(32, total / (1024 * 1024) + 16);
    if (mb > 2047) {
        *error = "The files don't fit on a FAT16 card (2 GB)";
        return false;
    }
    if (!FatImage::format(image, static_cast<uint32_t>(mb), "OSCA", error)) return false;
    FatImage fat;
    if (!fat.open(image, false, error)) return false;
    dirs[""] = 0;
    for (const auto& f : files) {
        uint16_t date, time;
        fat_stamp(f.host, &date, &time);
        std::string parent;
        for (size_t s = f.card.find('/'), from = 0; s != std::string::npos; from = s + 1, s = f.card.find('/', from)) {
            const std::string dir = f.card.substr(0, s), name = f.card.substr(from, s - from);
            if (!dirs.count(dir)) {
                std::vector<FatImage::Entry> list;
                if (!fat.make_dir(dirs[parent], name, date, time, error) || !fat.list(dirs[parent], &list, error)) {
                    *error = dir + ": " + *error;
                    return false;
                }
                for (const auto& e : list) {
                    if (e.short_name == name) dirs[dir] = e.cluster;
                }
            }
            parent = dir;
        }
        std::ifstream in(f.host, std::ios::binary);
        const std::vector<uint8_t> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (!in || data.size() != f.size) {
            *error = "Can't read " + f.host.u8string();
            return false;
        }
        if (!fat.add_file(dirs[parent], f.card.substr(f.card.rfind('/') + 1), data, date, time, error)) {
            *error = f.card + ": " + *error;
            return false;
        }
    }
    return true;
}

bool TempCard::create(const FastRunPlan& plan, const std::string& commands_dir, std::string* error) {
    static const char kPrefix[] = "osca-emu-card-";
    std::error_code ec;
    const fs::path dir = fs::temp_directory_path(ec);
    if (ec) {
        *error = "No folder for temporary files";
        return false;
    }
    // Left by a crash (Windows; a card in use can't be deleted there). A minute's grace for one
    // that another emulator is just making.
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (it->path().filename().u8string().compare(0, sizeof(kPrefix) - 1, kPrefix) != 0 ||
            it->path() == fs::u8path(path_)) {
            continue;
        }
        const auto written = fs::last_write_time(it->path(), e2);
        if (!e2 && fs::file_time_type::clock::now() - written > std::chrono::minutes(1)) fs::remove(it->path(), e2);
    }
    std::random_device rnd;
    char name[48];
    std::snprintf(name, sizeof(name), "%s%08x%08x.img", kPrefix, static_cast<unsigned>(rnd()),
                  static_cast<unsigned>(rnd()));
    const std::string fresh = (dir / name).u8string();
    if (!write_card(plan, commands_dir, fresh, error)) {
        fs::remove(fs::u8path(fresh), ec);
        return false;
    }
    remove_old();
    old_ = path_;
    path_ = fresh;
    return true;
}

void TempCard::remove_old() {
    std::error_code ec;
    if (!old_.empty()) fs::remove(fs::u8path(old_), ec);
    old_.clear();
}

void TempCard::opened() {
#if !defined(_WIN32)
    std::error_code ec;
    fs::remove(fs::u8path(path_), ec);
#endif
}

void TempCard::remove() {
    remove_old();
    std::error_code ec;
    if (!path_.empty()) fs::remove(fs::u8path(path_), ec);
    path_.clear();
}

}  // namespace osca
