#include "core/fat_image.h"

#include <algorithm>
#include <cstring>

#if defined(_WIN32)
#define OSCA_FAT_FSEEK _fseeki64
#else
#define OSCA_FAT_FSEEK fseeko
#endif

namespace osca {

namespace {

uint16_t rd16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | p[1] << 8); }
uint32_t rd32(const uint8_t* p) { return static_cast<uint32_t>(p[0] | p[1] << 8 | p[2] << 16 | p[3] << 24); }
void wr16(uint8_t* p, uint16_t v) {
    p[0] = static_cast<uint8_t>(v);
    p[1] = static_cast<uint8_t>(v >> 8);
}
void wr32(uint8_t* p, uint32_t v) {
    wr16(p, static_cast<uint16_t>(v));
    wr16(p + 2, static_cast<uint16_t>(v >> 16));
}

// UTF-8 <-> UTF-16 (BMP and surrogate pairs). Returns false on invalid UTF-8.
bool utf8_to_utf16(const std::string& s, std::u16string* out) {
    out->clear();
    for (size_t i = 0; i < s.size();) {
        const uint8_t c = static_cast<uint8_t>(s[i]);
        uint32_t cp;
        int n;
        if (c < 0x80) { cp = c; n = 1; }
        else if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; n = 2; }
        else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; n = 3; }
        else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; n = 4; }
        else return false;
        if (i + n > s.size()) return false;
        for (int k = 1; k < n; ++k) {
            const uint8_t cc = static_cast<uint8_t>(s[i + k]);
            if ((cc & 0xC0) != 0x80) return false;
            cp = cp << 6 | (cc & 0x3F);
        }
        if ((n == 2 && cp < 0x80) || (n == 3 && cp < 0x800) || (n == 4 && cp < 0x10000) || cp > 0x10FFFF ||
            (cp >= 0xD800 && cp < 0xE000)) {
            return false;
        }
        if (cp >= 0x10000) {
            cp -= 0x10000;
            out->push_back(static_cast<char16_t>(0xD800 + (cp >> 10)));
            out->push_back(static_cast<char16_t>(0xDC00 + (cp & 0x3FF)));
        } else {
            out->push_back(static_cast<char16_t>(cp));
        }
        i += static_cast<size_t>(n);
    }
    return true;
}

void put_utf8(std::string& s, uint32_t cp) {
    if (cp < 0x80) {
        s += static_cast<char>(cp);
    } else if (cp < 0x800) {
        s += static_cast<char>(0xC0 | cp >> 6);
        s += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        s += static_cast<char>(0xE0 | cp >> 12);
        s += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        s += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        s += static_cast<char>(0xF0 | cp >> 18);
        s += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        s += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        s += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

std::string utf16_to_utf8(const std::u16string& w) {
    std::string s;
    for (size_t i = 0; i < w.size(); ++i) {
        uint32_t cp = w[i];
        if (cp >= 0xD800 && cp < 0xDC00 && i + 1 < w.size() && w[i + 1] >= 0xDC00 && w[i + 1] < 0xE000) {
            cp = 0x10000 + ((cp - 0xD800) << 10) + (w[i + 1] - 0xDC00);
            ++i;
        } else if (cp >= 0xD800 && cp < 0xE000) {
            cp = 0xFFFD;
        }
        put_utf8(s, cp);
    }
    return s;
}

// ASCII-only case folding is enough to compare names the way FAT does for 8.3 names; long
// names with other letters compare exactly (as FLOS and most tools would).
std::string fold(const std::string& s) {
    std::string r = s;
    for (char& c : r) {
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 32);
    }
    return r;
}

bool short_char_ok(char c) {
    if (c >= 'A' && c <= 'Z') return true;
    if (c >= '0' && c <= '9') return true;
    return std::strchr("!#$%&'()-@^_`{}~", c) != nullptr && c != 0;
}

uint8_t lfn_checksum(const uint8_t* name11) {
    uint8_t sum = 0;
    for (int i = 0; i < 11; ++i) {
        sum = static_cast<uint8_t>(((sum & 1) << 7) + (sum >> 1) + name11[i]);
    }
    return sum;
}

std::string short_to_string(const uint8_t* e, bool base_lower, bool ext_lower) {
    auto part = [](const uint8_t* p, int n, bool lower) {
        std::string s;
        for (int i = 0; i < n; ++i) {
            uint8_t c = p[i];
            if (i == 0 && c == 0x05) c = 0xE5;
            if (lower && c >= 'A' && c <= 'Z') c = static_cast<uint8_t>(c + 32);
            put_utf8(s, c);  // shown as Latin-1
        }
        while (!s.empty() && s.back() == ' ') s.pop_back();
        return s;
    };
    std::string name = part(e, 8, base_lower);
    const std::string ext = part(e + 8, 3, ext_lower);
    if (!ext.empty()) name += "." + ext;
    return name;
}

// Can the name be stored as a plain 8.3 entry? Sets the 11-byte name and the case flags.
bool fits_short(const std::string& name, uint8_t* name11, uint8_t* nt_flags) {
    if (name.empty() || name[0] == '.' || name.size() > 12) return false;
    const size_t dot = name.find('.');
    if (dot != std::string::npos && name.find('.', dot + 1) != std::string::npos) return false;
    const std::string base = name.substr(0, dot);
    const std::string ext = dot == std::string::npos ? "" : name.substr(dot + 1);
    if (base.empty() || base.size() > 8 || ext.size() > 3 || (dot != std::string::npos && ext.empty())) return false;
    uint8_t flags = 0;
    auto part_ok = [&](const std::string& p, uint8_t lower_flag) {
        bool upper = false, lower = false;
        for (char c : p) {
            if (c >= 'a' && c <= 'z') lower = true;
            else if (c >= 'A' && c <= 'Z') upper = true;
            else if (!short_char_ok(c)) return false;
        }
        if (upper && lower) return false;  // mixed case needs a long name
        if (lower) flags |= lower_flag;
        return true;
    };
    if (!part_ok(base, 0x08) || !part_ok(ext, 0x10)) return false;
    std::memset(name11, ' ', 11);
    const std::string ub = fold(base), ue = fold(ext);
    std::memcpy(name11, ub.data(), ub.size());
    std::memcpy(name11 + 8, ue.data(), ue.size());
    *nt_flags = flags;
    return true;
}

// NAME~N.EXT basis for a long name (Windows' algorithm, simplified).
void short_basis(const std::string& name, std::string* base, std::string* ext) {
    std::string n = name;
    while (!n.empty() && n[0] == '.') n.erase(0, 1);
    const size_t dot = n.rfind('.');
    std::string b = dot == std::string::npos ? n : n.substr(0, dot);
    std::string e = dot == std::string::npos ? "" : n.substr(dot + 1);
    auto clean = [](const std::string& s, size_t max) {
        std::string r;
        for (size_t i = 0; i < s.size() && r.size() < max; ++i) {
            const unsigned char c = static_cast<unsigned char>(s[i]);
            if (c == ' ' || c == '.') continue;
            if (c >= 0x80) {  // a non-ASCII character: one '_' for its whole UTF-8 sequence
                while (i + 1 < s.size() && (static_cast<unsigned char>(s[i + 1]) & 0xC0) == 0x80) ++i;
                r += '_';
                continue;
            }
            char u = static_cast<char>(c >= 'a' && c <= 'z' ? c - 32 : c);
            r += short_char_ok(u) ? u : '_';
        }
        return r;
    };
    *base = clean(b, 8);
    *ext = clean(e, 3);
    if (base->empty()) *base = "_";
}

}  // namespace

uint16_t FatImage::fat_date(int year, int month, int day) {
    year = std::clamp(year, 1980, 2107);
    return static_cast<uint16_t>((year - 1980) << 9 | month << 5 | day);
}

uint16_t FatImage::fat_time(int hour, int minute, int second) {
    return static_cast<uint16_t>(hour << 11 | minute << 5 | second / 2);
}

bool FatImage::valid_name(const std::string& name, std::string* why) {
    std::u16string w;
    if (name.empty()) {
        *why = "The name is empty";
        return false;
    }
    if (!utf8_to_utf16(name, &w)) {
        *why = "The name is not valid UTF-8";
        return false;
    }
    if (w.size() > 255) {
        *why = "The name is longer than 255 characters";
        return false;
    }
    if (name == "." || name == "..") {
        *why = "\".\" and \"..\" are reserved";
        return false;
    }
    for (char16_t c : w) {
        if (c < 0x20 || (c < 0x80 && std::strchr("\"*/:<>?\\|", static_cast<char>(c)))) {
            *why = "Names can't contain control characters or any of \" * / : < > ? \\ |";
            return false;
        }
    }
    if (name.back() == ' ' || name.back() == '.') {
        *why = "Names can't end with a space or a dot";
        return false;
    }
    return true;
}

bool FatImage::open(const std::string& path, bool read_only, std::string* error) {
    close();
    read_only_ = read_only;
    file_ = std::fopen(path.c_str(), read_only ? "rb" : "r+b");
    if (!file_) {
        *error = "Can't open " + path;
        return false;
    }
    uint8_t s0[512];
    if (!read_at(0, 512, s0)) {
        *error = "Can't read the image";
        close();
        return false;
    }
    // A FAT boot sector (BPB) at lba?
    uint8_t bs[512];
    auto bpb_at = [&](uint64_t lba) {
        if (!read_at(lba * 512, 512, bs)) return false;
        const uint32_t spc = bs[13];
        return (bs[0] == 0xEB || bs[0] == 0xE9) && rd16(bs + 11) == 512 && spc && !(spc & (spc - 1)) &&
               rd16(bs + 14) > 0 && bs[16] >= 1 && bs[16] <= 2 && bs[510] == 0x55 && bs[511] == 0xAA;
    };
    bool found = false;
    if (s0[510] == 0x55 && s0[511] == 0xAA) {
        for (int p = 0; p < 4 && !found; ++p) {
            const uint8_t* e = s0 + 446 + p * 16;
            const uint8_t type = e[4];
            if (type == 0x04 || type == 0x06 || type == 0x0B || type == 0x0C || type == 0x0E || type == 0x01) {
                const uint32_t lba = rd32(e + 8);
                if (lba && bpb_at(lba)) {
                    part_lba_ = lba;
                    found = true;
                }
            }
        }
    }
    if (!found && bpb_at(0)) {
        part_lba_ = 0;
        found = true;
    }
    if (!found) {
        *error = "No FAT file system found on the image";
        close();
        return false;
    }
    sec_per_clus_ = bs[13];
    reserved_ = rd16(bs + 14);
    nfats_ = bs[16];
    root_entries_ = rd16(bs + 17);
    const uint32_t total = rd16(bs + 19) ? rd16(bs + 19) : rd32(bs + 32);
    fat_sectors_ = rd16(bs + 22) ? rd16(bs + 22) : rd32(bs + 36);
    const uint32_t root_secs = (root_entries_ * 32 + 511) / 512;
    fat_start_ = reserved_;
    root_start_ = fat_start_ + static_cast<uint64_t>(nfats_) * fat_sectors_;
    data_start_ = root_start_ + root_secs;
    if (!fat_sectors_ || total <= data_start_) {
        *error = "The FAT boot sector is damaged";
        close();
        return false;
    }
    clusters_ = static_cast<uint32_t>((total - data_start_) / sec_per_clus_);
    if (clusters_ < 4085) {
        *error = "FAT12 is not supported";
        close();
        return false;
    }
    fat32_ = clusters_ >= 65525;
    if (fat32_) {
        root_cluster_ = rd32(bs + 44);
        fsinfo_sector_ = rd16(bs + 48);
        if (bs[66] == 0x29) label_.assign(reinterpret_cast<const char*>(bs + 71), 11);
    } else if (bs[38] == 0x29) {
        label_.assign(reinterpret_cast<const char*>(bs + 43), 11);
    }
    while (!label_.empty() && label_.back() == ' ') label_.pop_back();
    if (label_ == "NO NAME") label_.clear();
    // The FAT can't describe more clusters than it has entries for.
    clusters_ = std::min<uint32_t>(clusters_, fat_sectors_ * 512 / (fat32_ ? 4 : 2) - 2);
    fat_.resize(static_cast<size_t>(fat_sectors_) * 512);
    if (!read_sectors(fat_start_, fat_sectors_, fat_.data())) {
        *error = "Can't read the FAT (is the image shorter than its file system?)";
        close();
        return false;
    }
    // The volume label from the root directory wins (it is what tools change).
    std::vector<uint64_t> slots;
    std::string err;
    if (dir_slots(0, &slots, &err)) {
        for (uint64_t off : slots) {
            uint8_t e[32];
            if (!read_at(off, 32, e) || e[0] == 0) break;
            if (e[0] != 0xE5 && e[11] != 0x0F && (e[11] & 0x08)) {
                label_.assign(reinterpret_cast<const char*>(e), 11);
                while (!label_.empty() && label_.back() == ' ') label_.pop_back();
                break;
            }
        }
    }
    return true;
}

bool FatImage::format(const std::string& path, uint32_t megabytes, const std::string& label, std::string* error) {
    if (megabytes < 16 || megabytes > 2047) {
        *error = "A FAT16 card has 16 to 2047 MB";
        return false;
    }
    constexpr uint32_t kPart = 2048, kReserved = 1, kFats = 2, kRootEntries = 512, kRootSectors = kRootEntries * 32 / 512;
    const uint32_t fs = megabytes * 2048 - kPart;
    // The smallest clusters (from 1 KB) that FAT16's 65524 can cover.
    uint32_t spc = 2, fat_sectors = 0;
    for (;; spc *= 2) {
        fat_sectors = 1;
        uint32_t clusters;
        for (;;) {
            clusters = (fs - kReserved - kFats * fat_sectors - kRootSectors) / spc;
            const uint32_t need = ((clusters + 2) * 2 + 511) / 512;
            if (need <= fat_sectors) break;
            fat_sectors = need;
        }
        if (clusters <= 65524) break;
    }
    char name[12];
    std::snprintf(name, sizeof(name), "%-11.11s", label.c_str());
    uint8_t mbr[512] = {}, bs[512] = {}, fat[512] = {}, root[512] = {};
    mbr[446] = 0x80;
    std::memset(&mbr[447], 0xFE, 3);  // CHS fields: "use the LBA ones"
    mbr[450] = 0x06;
    std::memset(&mbr[451], 0xFE, 3);
    wr32(&mbr[454], kPart);
    wr32(&mbr[458], fs);
    bs[0] = 0xEB; bs[1] = 0x3C; bs[2] = 0x90;
    std::memcpy(&bs[3], "MSWIN4.1", 8);
    wr16(&bs[11], 512);
    bs[13] = static_cast<uint8_t>(spc);
    wr16(&bs[14], kReserved);
    bs[16] = kFats;
    wr16(&bs[17], kRootEntries);
    if (fs < 65536) wr16(&bs[19], static_cast<uint16_t>(fs));
    else wr32(&bs[32], fs);
    bs[21] = 0xF8;
    wr16(&bs[22], static_cast<uint16_t>(fat_sectors));
    wr16(&bs[24], 63);
    wr16(&bs[26], 255);
    wr32(&bs[28], kPart);
    bs[36] = 0x80;
    bs[38] = 0x29;
    wr32(&bs[39], 0x4F534341);
    std::memcpy(&bs[43], name, 11);
    std::memcpy(&bs[54], "FAT16   ", 8);
    mbr[510] = bs[510] = 0x55;
    mbr[511] = bs[511] = 0xAA;
    wr16(&fat[0], 0xFFF8);
    wr16(&fat[2], 0xFFFF);
    std::memcpy(root, name, 11);
    root[11] = 0x08;  // volume label
    std::FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) {
        *error = "Can't create " + path;
        return false;
    }
    const uint8_t zero = 0;
    auto put = [f](uint64_t sector, const uint8_t* data) {
        return OSCA_FAT_FSEEK(f, static_cast<int64_t>(sector * 512), SEEK_SET) == 0 &&
               std::fwrite(data, 1, 512, f) == 512;
    };
    // The rest of the file is never written: it reads as zeros and takes no space where the
    // host's file system has sparse files.
    bool ok = put(0, mbr) && put(kPart, bs);
    for (uint32_t c = 0; c < kFats; ++c) ok = ok && put(kPart + kReserved + c * fat_sectors, fat);
    ok = ok && put(kPart + kReserved + kFats * fat_sectors, root) &&
         OSCA_FAT_FSEEK(f, static_cast<int64_t>(megabytes) * 1024 * 1024 - 1, SEEK_SET) == 0 &&
         std::fwrite(&zero, 1, 1, f) == 1;
    if (std::fclose(f) != 0 || !ok) {
        *error = "Can't write " + path;
        return false;
    }
    return true;
}

void FatImage::close() {
    if (file_) {
        std::fclose(file_);
        file_ = nullptr;
    }
    fat_.clear();
    dirty_fat_.clear();
    fsinfo_done_ = false;
    label_.clear();
}

bool FatImage::read_at(uint64_t offset, size_t size, uint8_t* out) {
    if (OSCA_FAT_FSEEK(file_, static_cast<int64_t>(offset), SEEK_SET) != 0) return false;
    return std::fread(out, 1, size, file_) == size;
}

bool FatImage::write_at(uint64_t offset, size_t size, const uint8_t* in) {
    if (read_only_) return false;
    if (OSCA_FAT_FSEEK(file_, static_cast<int64_t>(offset), SEEK_SET) != 0) return false;
    const bool ok = std::fwrite(in, 1, size, file_) == size;
    return std::fflush(file_) == 0 && ok;
}

bool FatImage::read_sectors(uint64_t lba, uint32_t count, uint8_t* out) {
    return read_at((part_lba_ + lba) * 512, static_cast<size_t>(count) * 512, out);
}

bool FatImage::write_sectors(uint64_t lba, uint32_t count, const uint8_t* in) {
    return write_at((part_lba_ + lba) * 512, static_cast<size_t>(count) * 512, in);
}

uint32_t FatImage::fat_get(uint32_t c) const {
    if (fat32_) return rd32(&fat_[c * 4u]) & 0x0FFFFFFF;
    return rd16(&fat_[c * 2u]);
}

void FatImage::fat_set(uint32_t c, uint32_t v) {
    if (fat32_) {
        const uint32_t old = rd32(&fat_[c * 4u]);
        wr32(&fat_[c * 4u], (old & 0xF0000000) | (v & 0x0FFFFFFF));  // top 4 bits are reserved
        dirty_fat_.insert(c * 4u / 512);
    } else {
        wr16(&fat_[c * 2u], static_cast<uint16_t>(v));
        dirty_fat_.insert(c * 2u / 512);
    }
}

bool FatImage::flush_fat(std::string* error) {
    for (uint32_t sec : dirty_fat_) {
        for (uint32_t copy = 0; copy < nfats_; ++copy) {
            if (!write_sectors(fat_start_ + static_cast<uint64_t>(copy) * fat_sectors_ + sec, 1, &fat_[sec * 512u])) {
                *error = "Can't write the FAT";
                return false;
            }
        }
    }
    dirty_fat_.clear();
    return true;
}

void FatImage::invalidate_fsinfo() {
    // FAT32 keeps a free-cluster hint; mark it unknown rather than keep it exact.
    if (!fat32_ || fsinfo_done_ || !fsinfo_sector_ || fsinfo_sector_ >= reserved_) return;
    fsinfo_done_ = true;
    uint8_t s[512];
    if (!read_sectors(fsinfo_sector_, 1, s) || rd32(s) != 0x41615252 || rd32(s + 484) != 0x61417272) return;
    wr32(s + 488, 0xFFFFFFFF);
    wr32(s + 492, 0xFFFFFFFF);
    write_sectors(fsinfo_sector_, 1, s);
}

uint64_t FatImage::cluster_offset(uint32_t c) const {
    return (part_lba_ + data_start_ + static_cast<uint64_t>(c - 2) * sec_per_clus_) * 512;
}

uint64_t FatImage::free_bytes() const {
    uint64_t n = 0;
    for (uint32_t c = 2; c < clusters_ + 2; ++c) {
        if (fat_get(c) == 0) ++n;
    }
    return n * cluster_bytes();
}

bool FatImage::chain(uint32_t first, std::vector<uint32_t>* out, std::string* error) const {
    out->clear();
    uint32_t c = first;
    while (c >= 2 && c < clusters_ + 2) {
        out->push_back(c);
        if (out->size() > clusters_) {
            *error = "A cluster chain loops (the file system is damaged)";
            return false;
        }
        const uint32_t next = fat_get(c);
        if (is_eoc(next)) return true;
        c = next;
    }
    if (c != first || first >= 2) {
        *error = "A cluster chain is broken (the file system is damaged)";
        return false;
    }
    return true;  // first == 0: empty
}

bool FatImage::alloc_chain(uint32_t count, std::vector<uint32_t>* out, std::string* error) {
    out->clear();
    for (uint32_t c = 2; c < clusters_ + 2 && out->size() < count; ++c) {
        if (fat_get(c) == 0) out->push_back(c);
    }
    if (out->size() < count) {
        *error = "Not enough free space on the card";
        out->clear();
        return false;
    }
    for (size_t i = 0; i < out->size(); ++i) {
        fat_set((*out)[i], i + 1 < out->size() ? (*out)[i + 1] : eoc());
    }
    return true;
}

void FatImage::free_chain(uint32_t first) {
    std::vector<uint32_t> cl;
    std::string err;
    chain(first, &cl, &err);  // frees what can be followed even if damaged
    for (uint32_t c : cl) fat_set(c, 0);
}

bool FatImage::zero_cluster(uint32_t c) {
    const std::vector<uint8_t> z(cluster_bytes(), 0);
    return write_at(cluster_offset(c), z.size(), z.data());
}

bool FatImage::dir_slots(uint32_t dir, std::vector<uint64_t>* out, std::string* error) {
    out->clear();
    if (dir == 0 && !fat32_) {
        for (uint32_t i = 0; i < root_entries_; ++i) {
            out->push_back((part_lba_ + root_start_) * 512 + i * 32u);
        }
        return true;
    }
    std::vector<uint32_t> cl;
    if (!chain(dir == 0 ? root_cluster_ : dir, &cl, error)) return false;
    for (uint32_t c : cl) {
        const uint64_t base = cluster_offset(c);
        for (uint32_t i = 0; i < cluster_bytes() / 32; ++i) out->push_back(base + i * 32u);
    }
    return true;
}

bool FatImage::list(uint32_t dir, std::vector<Entry>* out, std::string* error) {
    out->clear();
    std::vector<uint64_t> slots;
    if (!dir_slots(dir, &slots, error)) return false;
    std::vector<uint8_t> raw(slots.size() * 32);
    // Slots are contiguous per cluster: read them in runs.
    for (size_t i = 0; i < slots.size();) {
        size_t j = i + 1;
        while (j < slots.size() && slots[j] == slots[j - 1] + 32) ++j;
        if (!read_at(slots[i], (j - i) * 32, &raw[i * 32])) {
            *error = "Can't read a directory";
            return false;
        }
        i = j;
    }
    std::u16string lfn;
    std::vector<uint64_t> lfn_slots;
    int lfn_next = 0;  // expected next sequence number (counting down), 0 = none in progress
    uint8_t lfn_sum = 0;
    for (size_t i = 0; i < slots.size(); ++i) {
        const uint8_t* e = &raw[i * 32];
        if (e[0] == 0x00) break;
        if (e[0] == 0xE5) {
            lfn_next = 0;
            continue;
        }
        if (e[11] == 0x0F) {
            const int seq = e[0] & 0x1F;
            if (e[0] & 0x40) {
                lfn.assign(static_cast<size_t>(seq) * 13, u'\0');
                lfn_slots.clear();
                lfn_next = seq;
                lfn_sum = e[13];
            }
            if (seq == 0 || seq != lfn_next || e[13] != lfn_sum) {
                lfn_next = 0;
                continue;
            }
            static const int kPos[13] = {1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30};
            for (int k = 0; k < 13; ++k) {
                lfn[static_cast<size_t>(seq - 1) * 13 + k] = static_cast<char16_t>(rd16(e + kPos[k]));
            }
            lfn_slots.push_back(slots[i]);
            --lfn_next;
            if (lfn_next == 0) lfn_next = -1;  // complete: a short entry must follow
            continue;
        }
        const bool have_lfn = lfn_next == -1 && lfn_checksum(e) == lfn_sum;
        lfn_next = 0;
        if (e[11] & 0x08) continue;  // volume label
        Entry en;
        en.short_name = short_to_string(e, false, false);
        if (en.short_name == "." || en.short_name == "..") continue;
        en.name = short_to_string(e, e[12] & 0x08, e[12] & 0x10);
        if (have_lfn) {
            std::u16string n = lfn;
            const size_t end = n.find(u'\0');
            if (end != std::u16string::npos) n.resize(end);
            if (!n.empty()) {
                en.name = utf16_to_utf8(n);
                en.slots = lfn_slots;
            }
        }
        en.slots.push_back(slots[i]);
        en.attr = e[11];
        en.dir = e[11] & 0x10;
        en.size = rd32(e + 28);
        en.cluster = rd16(e + 26) | (fat32_ ? static_cast<uint32_t>(rd16(e + 20)) << 16 : 0);
        en.time = rd16(e + 22);
        en.date = rd16(e + 24);
        out->push_back(en);
    }
    return true;
}

bool FatImage::read_file(const Entry& e, std::vector<uint8_t>* data, std::string* error) {
    data->clear();
    std::vector<uint32_t> cl;
    if (!chain(e.cluster, &cl, error)) return false;
    data->resize(static_cast<size_t>(cl.size()) * cluster_bytes());
    for (size_t i = 0; i < cl.size(); ++i) {
        if (!read_at(cluster_offset(cl[i]), cluster_bytes(), &(*data)[i * cluster_bytes()])) {
            *error = "Can't read the file's data";
            return false;
        }
    }
    if (!e.dir) {
        if (data->size() < e.size) {
            *error = "The file is shorter than its directory entry says";
            return false;
        }
        data->resize(e.size);
    }
    return true;
}

bool FatImage::name_taken(const std::vector<Entry>& entries, const std::string& name, const Entry* exclude) const {
    const std::string f = fold(name);
    for (const auto& e : entries) {
        if (exclude && e.slots == exclude->slots) continue;
        if (fold(e.name) == f || fold(e.short_name) == f) return true;
    }
    return false;
}

bool FatImage::find_free_slots(uint32_t dir, size_t n, std::vector<uint64_t>* out, std::string* error) {
    for (int attempt = 0; attempt < 64; ++attempt) {
        std::vector<uint64_t> slots;
        if (!dir_slots(dir, &slots, error)) return false;
        size_t run = 0;
        bool end = false;  // past the end marker: everything is free
        for (size_t i = 0; i < slots.size(); ++i) {
            uint8_t b = 0;
            if (!end) {
                if (!read_at(slots[i], 1, &b)) {
                    *error = "Can't read a directory";
                    return false;
                }
                if (b == 0) end = true;
            }
            const bool free = end || b == 0xE5;
            run = free ? run + 1 : 0;
            if (run == n) {
                out->assign(slots.begin() + static_cast<long>(i + 1 - n), slots.begin() + static_cast<long>(i + 1));
                return true;
            }
        }
        if (dir == 0 && !fat32_) {
            *error = "The root directory is full";
            return false;
        }
        // Grow the directory by one zeroed cluster.
        std::vector<uint32_t> cl, extra;
        if (!chain(dir == 0 ? root_cluster_ : dir, &cl, error) || cl.empty()) {
            if (error->empty()) *error = "A directory has no clusters";
            return false;
        }
        if (!alloc_chain(1, &extra, error)) return false;
        if (!zero_cluster(extra[0])) {
            *error = "Can't write to the image";
            return false;
        }
        fat_set(cl.back(), extra[0]);
        if (!flush_fat(error)) return false;
        invalidate_fsinfo();
    }
    *error = "Can't make room in the directory";
    return false;
}

bool FatImage::create_entry(uint32_t dir, const std::string& name, uint8_t attr, uint32_t cluster, uint32_t size,
                            uint16_t date, uint16_t time, const Entry* exclude, std::string* error) {
    std::vector<Entry> entries;
    if (!list(dir, &entries, error)) return false;
    if (name_taken(entries, name, exclude)) {
        *error = "\"" + name + "\" already exists here";
        return false;
    }
    uint8_t short11[11];
    uint8_t nt = 0;
    std::u16string lfn;
    const bool plain = fits_short(name, short11, &nt);
    if (!plain) {
        utf8_to_utf16(name, &lfn);
        std::string base, ext;
        short_basis(name, &base, &ext);
        std::set<std::string> taken;
        for (const auto& e : entries) {
            if (exclude && e.slots == exclude->slots) continue;
            taken.insert(fold(e.short_name));
        }
        bool done = false;
        for (int n = 1; n < 1000000 && !done; ++n) {
            const std::string tail = "~" + std::to_string(n);
            const std::string b = base.substr(0, std::min(base.size(), 8 - tail.size())) + tail;
            const std::string candidate = ext.empty() ? b : b + "." + ext;
            if (!taken.count(candidate)) {
                std::memset(short11, ' ', 11);
                std::memcpy(short11, b.data(), b.size());
                std::memcpy(short11 + 8, ext.data(), ext.size());
                done = true;
            }
        }
        if (!done) {
            *error = "No free short name";
            return false;
        }
    }
    const size_t lfn_slots = plain ? 0 : (lfn.size() + 12) / 13;
    std::vector<uint64_t> where;
    if (!find_free_slots(dir, lfn_slots + 1, &where, error)) return false;
    std::vector<uint8_t> buf((lfn_slots + 1) * 32, 0);
    const uint8_t sum = lfn_checksum(short11);
    for (size_t k = 0; k < lfn_slots; ++k) {
        const size_t seq = lfn_slots - k;  // the last part comes first
        uint8_t* e = &buf[k * 32];
        e[0] = static_cast<uint8_t>(seq | (k == 0 ? 0x40 : 0));
        e[11] = 0x0F;
        e[13] = sum;
        static const int kPos[13] = {1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30};
        for (int j = 0; j < 13; ++j) {
            const size_t idx = (seq - 1) * 13 + static_cast<size_t>(j);
            uint16_t c = idx < lfn.size() ? lfn[idx] : (idx == lfn.size() ? 0x0000 : 0xFFFF);
            wr16(e + kPos[j], c);
        }
    }
    uint8_t* s = &buf[lfn_slots * 32];
    std::memcpy(s, short11, 11);
    s[11] = attr;
    s[12] = nt;
    wr16(s + 14, time);
    wr16(s + 16, date);
    wr16(s + 18, date);
    wr16(s + 20, fat32_ ? static_cast<uint16_t>(cluster >> 16) : 0);
    wr16(s + 22, time);
    wr16(s + 24, date);
    wr16(s + 26, static_cast<uint16_t>(cluster));
    wr32(s + 28, size);
    for (size_t k = 0; k < where.size(); ++k) {
        if (!write_at(where[k], 32, &buf[k * 32])) {
            *error = "Can't write the directory";
            return false;
        }
    }
    return true;
}

bool FatImage::add_file(uint32_t dir, const std::string& name, const std::vector<uint8_t>& data, uint16_t date,
                        uint16_t time, std::string* error) {
    if (read_only_) {
        *error = "The card is read-only";
        return false;
    }
    if (!valid_name(name, error)) return false;
    if (data.size() > 0xFFFFFFFFull) {
        *error = "Files can't be larger than 4 GB";
        return false;
    }
    std::vector<Entry> entries;
    if (!list(dir, &entries, error)) return false;
    if (name_taken(entries, name, nullptr)) {
        *error = "\"" + name + "\" already exists here";
        return false;
    }
    const uint32_t n = static_cast<uint32_t>((data.size() + cluster_bytes() - 1) / cluster_bytes());
    std::vector<uint32_t> cl;
    if (n && !alloc_chain(n, &cl, error)) return false;
    std::vector<uint8_t> buf(cluster_bytes());
    for (uint32_t i = 0; i < n; ++i) {
        std::fill(buf.begin(), buf.end(), 0);
        const size_t off = static_cast<size_t>(i) * cluster_bytes();
        std::memcpy(buf.data(), data.data() + off, std::min<size_t>(cluster_bytes(), data.size() - off));
        if (!write_at(cluster_offset(cl[i]), buf.size(), buf.data())) {
            for (uint32_t c : cl) fat_set(c, 0);
            dirty_fat_.clear();
            *error = "Can't write to the image";
            return false;
        }
    }
    if (!flush_fat(error)) return false;
    invalidate_fsinfo();
    if (!create_entry(dir, name, 0x20, n ? cl[0] : 0, static_cast<uint32_t>(data.size()), date, time, nullptr,
                      error)) {
        for (uint32_t c : cl) fat_set(c, 0);  // give the space back
        std::string e2;
        flush_fat(&e2);
        return false;
    }
    return true;
}

bool FatImage::make_dir(uint32_t dir, const std::string& name, uint16_t date, uint16_t time, std::string* error) {
    if (read_only_) {
        *error = "The card is read-only";
        return false;
    }
    if (!valid_name(name, error)) return false;
    std::vector<Entry> entries;
    if (!list(dir, &entries, error)) return false;
    if (name_taken(entries, name, nullptr)) {
        *error = "\"" + name + "\" already exists here";
        return false;
    }
    std::vector<uint32_t> cl;
    if (!alloc_chain(1, &cl, error)) return false;
    std::vector<uint8_t> c(cluster_bytes(), 0);
    auto dot = [&](uint8_t* e, const char* nm, uint32_t clus) {
        std::memset(e, ' ', 11);
        std::memcpy(e, nm, std::strlen(nm));
        e[11] = 0x10;
        wr16(e + 14, time);
        wr16(e + 16, date);
        wr16(e + 18, date);
        wr16(e + 20, fat32_ ? static_cast<uint16_t>(clus >> 16) : 0);
        wr16(e + 22, time);
        wr16(e + 24, date);
        wr16(e + 26, static_cast<uint16_t>(clus));
    };
    uint8_t dots[64] = {};
    dot(dots, ".", cl[0]);
    dot(dots + 32, "..", dir == root_cluster_ && fat32_ ? 0 : dir);  // the root is cluster 0 in ".."
    std::memcpy(c.data(), dots, sizeof(dots));  // a cluster is at least 512 bytes
    if (!write_at(cluster_offset(cl[0]), c.size(), c.data())) {
        fat_set(cl[0], 0);
        dirty_fat_.clear();
        *error = "Can't write to the image";
        return false;
    }
    if (!flush_fat(error)) return false;
    invalidate_fsinfo();
    if (!create_entry(dir, name, 0x10, cl[0], 0, date, time, nullptr, error)) {
        fat_set(cl[0], 0);
        std::string e2;
        flush_fat(&e2);
        return false;
    }
    return true;
}

bool FatImage::remove(uint32_t dir, const Entry& e, std::string* error) {
    if (read_only_) {
        *error = "The card is read-only";
        return false;
    }
    if (e.dir && e.cluster >= 2) {
        std::vector<Entry> children;
        if (!list(e.cluster, &children, error)) return false;
        for (const auto& c : children) {
            if (!remove(e.cluster, c, error)) return false;
        }
    }
    const uint8_t deleted = 0xE5;
    for (uint64_t off : e.slots) {
        if (!write_at(off, 1, &deleted)) {
            *error = "Can't write the directory";
            return false;
        }
    }
    if (e.cluster >= 2) {
        free_chain(e.cluster);
        if (!flush_fat(error)) return false;
        invalidate_fsinfo();
    }
    (void)dir;
    return true;
}

bool FatImage::rename(uint32_t dir, const Entry& e, const std::string& new_name, std::string* error) {
    if (read_only_) {
        *error = "The card is read-only";
        return false;
    }
    if (!valid_name(new_name, error)) return false;
    if (new_name == e.name) return true;
    std::vector<Entry> entries;
    if (!list(dir, &entries, error)) return false;
    if (name_taken(entries, new_name, &e)) {
        *error = "\"" + new_name + "\" already exists here";
        return false;
    }
    // Keep the old entries to put back if the new name doesn't fit.
    std::vector<uint8_t> old(e.slots.size() * 32);
    for (size_t k = 0; k < e.slots.size(); ++k) {
        if (!read_at(e.slots[k], 32, &old[k * 32])) {
            *error = "Can't read the directory";
            return false;
        }
    }
    const uint8_t* s = &old[(e.slots.size() - 1) * 32];
    const uint8_t deleted = 0xE5;
    for (uint64_t off : e.slots) {
        if (!write_at(off, 1, &deleted)) {
            *error = "Can't write the directory";
            return false;
        }
    }
    if (!create_entry(dir, new_name, s[11], e.cluster, rd32(s + 28), rd16(s + 24), rd16(s + 22), &e, error)) {
        for (size_t k = 0; k < e.slots.size(); ++k) write_at(e.slots[k], 32, &old[k * 32]);
        return false;
    }
    return true;
}

}  // namespace osca
