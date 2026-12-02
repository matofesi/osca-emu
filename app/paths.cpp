#include "app/paths.h"

#include <sys/stat.h>
#include <unistd.h>

#include <climits>
#include <cstdlib>

namespace paths {

namespace {
const char* kApp = "osca-emu";

std::string env(const char* name) {
    const char* v = std::getenv(name);
    return v && *v ? v : "";
}

std::string home() {
    const std::string h = env("HOME");
    return h.empty() ? "." : h;
}

bool exists(const std::string& p) {
    struct stat st{};
    return stat(p.c_str(), &st) == 0;
}

bool is_dir(const std::string& p) {
    struct stat st{};
    return stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

std::string exe_dir() {
    char buf[PATH_MAX];
    const ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n <= 0) return "";
    std::string p(buf, static_cast<size_t>(n));
    return p.substr(0, p.find_last_of('/'));
}

std::string xdg(const char* var, const char* fallback_under_home) {
    const std::string v = env(var);
    return v.empty() ? home() + "/" + fallback_under_home : v;
}
}  // namespace

std::vector<std::string> data_dirs() {
    std::vector<std::string> dirs;
    auto add = [&](const std::string& d) {
        for (const auto& e : dirs) {
            if (e == d) return;
        }
        dirs.push_back(d);
    };
    add(user_data_dir());
    const std::string exe = exe_dir();
    const std::string prefix = exe.substr(0, exe.find_last_of('/'));  // <prefix>/bin -> <prefix>
    if (!exe.empty()) add(prefix + "/share/" + kApp);
    add(std::string("/usr/local/share/") + kApp);
    add(std::string("/usr/share/") + kApp);
    if (!exe.empty()) add(prefix + "/data");  // source tree: build/osca -> data/
    return dirs;
}

std::string find_data(const std::string& name) {
    for (const auto& d : data_dirs()) {
        const std::string p = d + "/" + name;
        if (exists(p)) return p;
    }
    return "";
}

std::string config_dir() { return xdg("XDG_CONFIG_HOME", ".config") + "/" + kApp; }
std::string user_data_dir() { return xdg("XDG_DATA_HOME", ".local/share") + "/" + kApp; }

std::string pictures_dir() {
    const std::string p = home() + "/Pictures";
    return is_dir(p) ? p : home();
}

std::string runtime_dir() {
    const std::string r = env("XDG_RUNTIME_DIR");
    return r.empty() ? "/tmp" : r;
}

std::string absolute(const std::string& path) {
    if (path.empty() || path[0] == '/') return path;
    char cwd[PATH_MAX];
    if (!getcwd(cwd, sizeof(cwd))) return path;
    std::string p = path;
    while (p.compare(0, 2, "./") == 0) p.erase(0, 2);
    return std::string(cwd) + "/" + p;
}

bool ensure_dir(const std::string& dir) {
    if (dir.empty() || is_dir(dir)) return true;
    const size_t slash = dir.find_last_of('/');
    if (slash != std::string::npos && slash > 0 && !ensure_dir(dir.substr(0, slash))) return false;
    return mkdir(dir.c_str(), 0755) == 0 || is_dir(dir);
}

}  // namespace paths
