#include "app/paths.h"

#include <sys/stat.h>

#include <climits>
#include <cstdlib>

#if defined(_WIN32)
#include <windows.h>
#include <shlobj.h>
#else
#include <unistd.h>
#endif

namespace paths {

namespace {
const char* kApp = "osca-emu";

std::string env(const char* name) {
    const char* v = std::getenv(name);
    return v && *v ? v : "";
}

#if defined(_WIN32)
// Paths are UTF-8 with '/' separators inside the program (Windows accepts both); the manifest
// makes the C runtime's narrow file functions take UTF-8 too.
std::wstring wide(const std::string& s) {
    if (s.empty()) return L"";
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(static_cast<size_t>(n > 0 ? n - 1 : 0), L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    return w;
}

std::string utf8(const wchar_t* w) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n > 0 ? n - 1 : 0), '\0');
    if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    for (char& c : s) {
        if (c == '\\') c = '/';
    }
    return s;
}

std::string known_folder(REFKNOWNFOLDERID id, const char* fallback_env) {
    PWSTR p = nullptr;
    std::string r;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p))) r = utf8(p);
    CoTaskMemFree(p);
    return r.empty() ? env(fallback_env) : r;
}

std::string home() {
    const std::string h = known_folder(FOLDERID_Profile, "USERPROFILE");
    return h.empty() ? "." : h;
}

bool exists(const std::string& p) { return GetFileAttributesW(wide(p).c_str()) != INVALID_FILE_ATTRIBUTES; }

bool is_dir(const std::string& p) {
    const DWORD a = GetFileAttributesW(wide(p).c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

std::string exe_dir() {
    wchar_t buf[32768];
    const DWORD n = GetModuleFileNameW(nullptr, buf, sizeof(buf) / sizeof(buf[0]));
    if (n == 0 || n >= sizeof(buf) / sizeof(buf[0])) return "";
    const std::string p = utf8(buf);
    return p.substr(0, p.find_last_of('/'));
}

std::string app_data() { return known_folder(FOLDERID_RoamingAppData, "APPDATA") + "/" + kApp; }
#else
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
#endif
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
#if defined(_WIN32)
    if (!exe.empty()) add(exe + "/data");     // portable zip: data next to osca.exe
    if (!exe.empty()) add(prefix + "/data");  // source tree: build/osca.exe -> data/
#else
    if (!exe.empty()) add(prefix + "/share/" + kApp);
    add(std::string("/usr/local/share/") + kApp);
    add(std::string("/usr/share/") + kApp);
    if (!exe.empty()) add(prefix + "/data");  // source tree: build/osca -> data/
#endif
    return dirs;
}

std::string find_data(const std::string& name) {
    for (const auto& d : data_dirs()) {
        const std::string p = d + "/" + name;
        if (exists(p)) return p;
    }
    return "";
}

#if defined(_WIN32)
std::string config_dir() { return app_data(); }
std::string user_data_dir() { return app_data(); }

std::string pictures_dir() {
    const std::string p = known_folder(FOLDERID_Pictures, "");
    return !p.empty() && is_dir(p) ? p : home();
}

std::string runtime_dir() {
    wchar_t buf[MAX_PATH + 1];
    const DWORD n = GetTempPathW(MAX_PATH + 1, buf);
    std::string t = n ? utf8(buf) : ".";
    while (t.size() > 1 && t.back() == '/') t.pop_back();
    return t;
}

bool is_absolute(const std::string& p) {
    return (p.size() >= 2 && p[1] == ':') || (!p.empty() && (p[0] == '/' || p[0] == '\\'));
}

std::string absolute(const std::string& path) {
    if (path.empty() || is_absolute(path)) return path;
    wchar_t buf[32768];
    const DWORD n = GetCurrentDirectoryW(sizeof(buf) / sizeof(buf[0]), buf);
    if (n == 0) return path;
    std::string p = path;
    while (p.compare(0, 2, "./") == 0 || p.compare(0, 2, ".\\") == 0) p.erase(0, 2);
    return utf8(buf) + "/" + p;
}

bool ensure_dir(const std::string& dir) {
    if (dir.empty() || is_dir(dir)) return true;
    const size_t slash = dir.find_last_of("/\\");
    if (slash != std::string::npos && slash > 2 && !ensure_dir(dir.substr(0, slash))) return false;
    return CreateDirectoryW(wide(dir).c_str(), nullptr) || is_dir(dir);
}
#else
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
#endif

}  // namespace paths
