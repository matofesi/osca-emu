// FAT16 / FAT32 image access (core/fat_image), on images made by a small formatter here.
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "core/fat_image.h"
#include "tests/testing.h"

using osca::FatImage;

namespace {

void put16(std::vector<uint8_t>& b, size_t at, uint32_t v) {
    b[at] = static_cast<uint8_t>(v);
    b[at + 1] = static_cast<uint8_t>(v >> 8);
}
void put32(std::vector<uint8_t>& b, size_t at, uint32_t v) {
    put16(b, at, v & 0xFFFF);
    put16(b, at + 2, v >> 16);
}

// Formats an image: FAT16 (2 KB clusters, 512 root entries) or FAT32 (512-byte clusters),
// as a superfloppy or inside an MBR partition starting at sector 2048.
void make_image(const char* path, uint32_t total, bool fat32, bool mbr) {
    std::vector<uint8_t> img(static_cast<size_t>(total) * 512, 0);
    const uint32_t part = mbr ? 2048 : 0;
    const uint32_t fs = total - part;
    const uint32_t spc = fat32 ? 1 : 4, reserved = fat32 ? 32 : 1, nfats = 2, root_entries = fat32 ? 0 : 512;
    const uint32_t root_secs = root_entries * 32 / 512, entry = fat32 ? 4 : 2;
    uint32_t fatsz = 1;
    for (;;) {
        const uint32_t clus = (fs - reserved - nfats * fatsz - root_secs) / spc;
        const uint32_t need = ((clus + 2) * entry + 511) / 512;
        if (need <= fatsz) break;
        fatsz = need;
    }
    std::vector<uint8_t> bs(512, 0);
    bs[0] = 0xEB; bs[1] = 0x3C; bs[2] = 0x90;
    std::memcpy(&bs[3], "MSWIN4.1", 8);
    put16(bs, 11, 512);
    bs[13] = static_cast<uint8_t>(spc);
    put16(bs, 14, reserved);
    bs[16] = static_cast<uint8_t>(nfats);
    put16(bs, 17, root_entries);
    if (fs < 65536) put16(bs, 19, fs); else put32(bs, 32, fs);
    bs[21] = 0xF8;
    put16(bs, 24, 63);
    put16(bs, 26, 255);
    put32(bs, 28, part);
    if (fat32) {
        put32(bs, 36, fatsz);
        put32(bs, 44, 2);
        put16(bs, 48, 1);
        put16(bs, 50, 6);
        bs[64] = 0x80;
        bs[66] = 0x29;
        std::memcpy(&bs[71], "TESTVOL    FAT32   ", 19);
    } else {
        put16(bs, 22, fatsz);
        bs[36] = 0x80;
        bs[38] = 0x29;
        std::memcpy(&bs[43], "TESTVOL    FAT16   ", 19);
    }
    bs[510] = 0x55; bs[511] = 0xAA;
    std::memcpy(&img[part * 512ull], bs.data(), 512);
    if (fat32) {
        std::vector<uint8_t> fi(512, 0);
        put32(fi, 0, 0x41615252);
        put32(fi, 484, 0x61417272);
        put32(fi, 488, 0xFFFFFFFF);
        put32(fi, 492, 0xFFFFFFFF);
        put32(fi, 508, 0xAA550000);
        std::memcpy(&img[(part + 1) * 512ull], fi.data(), 512);
    }
    for (uint32_t c = 0; c < nfats; ++c) {
        const size_t f = (part + reserved + c * fatsz) * 512ull;
        if (fat32) {
            put32(img, f, 0x0FFFFFF8);
            put32(img, f + 4, 0x0FFFFFFF);
            put32(img, f + 8, 0x0FFFFFFF);  // root directory cluster
        } else {
            put16(img, f, 0xFFF8);
            put16(img, f + 2, 0xFFFF);
        }
    }
    if (mbr) {
        const size_t e = 446;
        img[e + 4] = fat32 ? 0x0C : 0x06;
        put32(img, e + 8, part);
        put32(img, e + 12, fs);
        img[510] = 0x55; img[511] = 0xAA;
    }
    FILE* f = std::fopen(path, "wb");
    std::fwrite(img.data(), 1, img.size(), f);
    std::fclose(f);
}

std::vector<uint8_t> pattern(size_t n, int seed) {
    std::vector<uint8_t> d(n);
    for (size_t i = 0; i < n; ++i) d[i] = static_cast<uint8_t>(i * 7 + seed + (i >> 9));
    return d;
}

const FatImage::Entry* find(const std::vector<FatImage::Entry>& v, const std::string& name) {
    for (const auto& e : v) {
        if (e.name == name) return &e;
    }
    return nullptr;
}

const uint16_t kDate = FatImage::fat_date(2026, 12, 4), kTime = FatImage::fat_time(12, 34, 56);

}  // namespace

TEST(fat16_add_read_delete) {
    const char* path = "test_fat16.img";
    make_image(path, 32768, false, false);
    FatImage fat;
    std::string err;
    CHECK(fat.open(path, false, &err));
    CHECK(fat.fat_bits() == 16);
    CHECK(fat.label() == "TESTVOL");
    const uint64_t free0 = fat.free_bytes();
    const auto data = pattern(5000, 1);
    CHECK(fat.add_file(0, "HELLO.TXT", data, kDate, kTime, &err));
    CHECK(fat.free_bytes() == free0 - 3 * 2048);
    CHECK(fat.add_file(0, "empty.bin", {}, kDate, kTime, &err));
    CHECK(!fat.add_file(0, "hello.txt", data, kDate, kTime, &err));  // exists (any case)
    fat.close();

    CHECK(fat.open(path, false, &err));  // written to the image
    std::vector<FatImage::Entry> list;
    CHECK(fat.list(0, &list, &err));
    CHECK(list.size() == 2);
    const auto* h = find(list, "HELLO.TXT");
    CHECK(h && h->size == 5000 && !h->dir && h->slots.size() == 1 && h->date == kDate && h->time == kTime);
    std::vector<uint8_t> back;
    CHECK(h && fat.read_file(*h, &back, &err) && back == data);
    const auto* e = find(list, "empty.bin");  // lower case 8.3: no LFN, case flags
    CHECK(e && e->short_name == "EMPTY.BIN" && e->slots.size() == 1 && e->size == 0 && e->cluster == 0);
    CHECK(h && fat.remove(0, *h, &err));
    CHECK(e && fat.remove(0, *e, &err));
    CHECK(fat.free_bytes() == free0);
    CHECK(fat.list(0, &list, &err) && list.empty());
    fat.close();
    std::remove(path);
}

TEST(fat_long_names) {
    const char* path = "test_fat_lfn.img";
    make_image(path, 32768, false, true);  // MBR partition
    FatImage fat;
    std::string err;
    CHECK(fat.open(path, false, &err));
    const std::string polish = "Za\xC5\xBC\xC3\xB3\xC5\x82\xC4\x87 g\xC4\x99\xC5\x9Bl\xC4\x85 ja\xC5\xBA\xC5\x84.bin";
    const std::string longest(251, 'x');
    CHECK(fat.add_file(0, "A long file name.txt", pattern(100, 2), kDate, kTime, &err));
    CHECK(fat.add_file(0, "A long file name 2.txt", pattern(100, 3), kDate, kTime, &err));
    CHECK(fat.add_file(0, "MixedCase.Txt", pattern(10, 4), kDate, kTime, &err));
    CHECK(fat.add_file(0, polish, pattern(3000, 5), kDate, kTime, &err));
    CHECK(fat.add_file(0, longest + ".bin", pattern(1, 6), kDate, kTime, &err));  // 255 characters
    CHECK(!fat.add_file(0, longest + ".bins", pattern(1, 6), kDate, kTime, &err));  // 256
    CHECK(!fat.add_file(0, "a:b", {}, kDate, kTime, &err));
    CHECK(!fat.add_file(0, "trailing.", {}, kDate, kTime, &err));
    fat.close();
    CHECK(fat.open(path, false, &err));
    std::vector<FatImage::Entry> list;
    CHECK(fat.list(0, &list, &err) && list.size() == 5);
    const auto* a = find(list, "A long file name.txt");
    const auto* b = find(list, "A long file name 2.txt");
    const auto* m = find(list, "MixedCase.Txt");
    const auto* p = find(list, polish);
    const auto* l = find(list, longest + ".bin");
    CHECK(a && a->short_name == "ALONGF~1.TXT" && a->slots.size() == 3);
    CHECK(b && b->short_name == "ALONGF~2.TXT");
    CHECK(m && m->short_name == "MIXEDC~1.TXT");
    CHECK(p && p->short_name == "ZA____~1.BIN");
    CHECK(l && l->slots.size() == 21);
    std::vector<uint8_t> back;
    CHECK(p && fat.read_file(*p, &back, &err) && back == pattern(3000, 5));
    fat.close();
    std::remove(path);
}

TEST(fat_rename) {
    const char* path = "test_fat_ren.img";
    make_image(path, 32768, false, false);
    FatImage fat;
    std::string err;
    CHECK(fat.open(path, false, &err));
    const auto data = pattern(4096, 7);
    CHECK(fat.add_file(0, "HELLO.TXT", data, kDate, kTime, &err));
    CHECK(fat.add_file(0, "OTHER.TXT", {}, kDate, kTime, &err));
    std::vector<FatImage::Entry> list;
    CHECK(fat.list(0, &list, &err));
    const FatImage::Entry h = *find(list, "HELLO.TXT");
    CHECK(!fat.rename(0, h, "other.txt", &err));  // taken
    CHECK(fat.rename(0, h, "A much longer name for hello.txt", &err));
    CHECK(fat.list(0, &list, &err) && list.size() == 2);
    const auto* r = find(list, "A much longer name for hello.txt");
    std::vector<uint8_t> back;
    CHECK(r && r->date == kDate && fat.read_file(*r, &back, &err) && back == data);
    const FatImage::Entry r2 = *r;
    CHECK(fat.rename(0, r2, "Hello.txt", &err));  // mixed case: LFN again
    CHECK(fat.list(0, &list, &err) && list.size() == 2);
    const auto* r3 = find(list, "Hello.txt");
    CHECK(r3 && r3->slots.size() == 2 && fat.read_file(*r3, &back, &err) && back == data);
    const FatImage::Entry r4 = *r3;
    CHECK(fat.rename(0, r4, "HELLO.TXT", &err));  // case only
    CHECK(fat.list(0, &list, &err) && find(list, "HELLO.TXT") && find(list, "HELLO.TXT")->slots.size() == 1);
    fat.close();
    std::remove(path);
}

TEST(fat_directories) {
    const char* path = "test_fat_dir.img";
    make_image(path, 32768, false, false);
    FatImage fat;
    std::string err;
    CHECK(fat.open(path, false, &err));
    const uint64_t free0 = fat.free_bytes();
    CHECK(fat.make_dir(0, "Sub directory", kDate, kTime, &err));
    std::vector<FatImage::Entry> list;
    CHECK(fat.list(0, &list, &err));
    const auto* d = find(list, "Sub directory");
    CHECK(d && d->dir && d->cluster >= 2);
    const uint32_t sub = d ? d->cluster : 0;
    CHECK(fat.make_dir(sub, "DEEPER", kDate, kTime, &err));
    // Enough files to grow the directory past its first cluster (64 slots).
    for (int i = 0; i < 30; ++i) {
        CHECK(fat.add_file(sub, "file number " + std::to_string(i) + ".dat", pattern(700, i), kDate, kTime, &err));
    }
    CHECK(fat.list(sub, &list, &err) && list.size() == 31);
    const auto* f = find(list, "file number 29.dat");
    std::vector<uint8_t> back;
    CHECK(f && fat.read_file(*f, &back, &err) && back == pattern(700, 29));
    const auto* deeper = find(list, "DEEPER");
    CHECK(deeper && fat.add_file(deeper->cluster, "x.txt", pattern(10, 1), kDate, kTime, &err));
    CHECK(fat.list(0, &list, &err));
    CHECK(fat.remove(0, *find(list, "Sub directory"), &err));  // with everything in it
    CHECK(fat.free_bytes() == free0);
    CHECK(fat.list(0, &list, &err) && list.empty());
    fat.close();
    std::remove(path);
}

TEST(fat16_root_full_and_read_only) {
    const char* path = "test_fat_full.img";
    make_image(path, 32768, false, false);
    FatImage fat;
    std::string err;
    CHECK(fat.open(path, false, &err));
    bool ok = true;
    for (int i = 0; i < 512 && ok; ++i) {
        ok = fat.add_file(0, "F" + std::to_string(i), {}, kDate, kTime, &err);
    }
    CHECK(ok);
    CHECK(!fat.add_file(0, "ONEMORE", {}, kDate, kTime, &err) && err == "The root directory is full");
    fat.close();
    CHECK(fat.open(path, true, &err));
    CHECK(!fat.add_file(0, "X", {}, kDate, kTime, &err));
    std::vector<FatImage::Entry> list;
    CHECK(fat.list(0, &list, &err) && list.size() == 512);
    fat.close();
    std::remove(path);
}

TEST(fat32_root_grows) {
    const char* path = "test_fat32.img";
    make_image(path, 81920, true, true);
    FatImage fat;
    std::string err;
    CHECK(fat.open(path, false, &err));
    CHECK(fat.fat_bits() == 32);
    CHECK(fat.label() == "TESTVOL");
    for (int i = 0; i < 40; ++i) {  // 3 slots each: the 16-slot root cluster grows
        CHECK(fat.add_file(0, "long file name " + std::to_string(i) + ".bin", pattern(1500, i), kDate, kTime, &err));
    }
    CHECK(fat.make_dir(0, "A folder", kDate, kTime, &err));
    fat.close();
    CHECK(fat.open(path, false, &err));
    std::vector<FatImage::Entry> list;
    CHECK(fat.list(0, &list, &err) && list.size() == 41);
    std::vector<uint8_t> back;
    for (int i = 0; i < 40; ++i) {
        const auto* e = find(list, "long file name " + std::to_string(i) + ".bin");
        CHECK(e && fat.read_file(*e, &back, &err) && back == pattern(1500, i));
    }
    const auto* d = find(list, "A folder");
    CHECK(d && d->dir && d->cluster >= 2);
    CHECK(d && fat.add_file(d->cluster, "inner.txt", pattern(5, 1), kDate, kTime, &err));
    CHECK(d && fat.list(d->cluster, &list, &err) && list.size() == 1);
    fat.close();
    std::remove(path);
}
