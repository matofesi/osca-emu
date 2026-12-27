// Files on a FAT16 / FAT32 disk image (the SD card image), for the emulator's file browser.
//
// - The image is a raw disk: an MBR with the first FAT partition, or a "superfloppy" (the boot
//   sector at sector 0). 512-byte sectors only; FAT12 is not supported.
// - Long file names (VFAT LFN) are read and written. A name that fits 8.3 (with the whole base
//   or extension in lower case at most, as Windows / Linux store it) gets no LFN entries, so
//   FLOS 6.x sees exactly that name; other names get an LFN and a NAME~N.EXT short name.
//   FLOS 6.x ignores the LFN entries (it skips volume-label-type entries).
// - Names are UTF-8 here, UTF-16 on the disk. Short names are shown as Latin-1.
// - Directories are identified by their first cluster; 0 is the root (FAT16 fixed root, or
//   the FAT32 root cluster).
// - Every change is written to the image at once (data, then the FAT copies, then the
//   directory). The FAT is kept in memory while the image is open.
#pragma once

#include <cstdint>
#include <cstdio>
#include <set>
#include <string>
#include <vector>

namespace osca {

class FatImage {
public:
    struct Entry {
        std::string name;        // long name, or the short one ("readme.txt" if stored lower case)
        std::string short_name;  // 8.3 as stored ("README.TXT")
        bool dir = false;
        uint8_t attr = 0;
        uint32_t size = 0;
        uint32_t cluster = 0;    // first cluster (0 = none)
        uint16_t date = 0, time = 0;  // FAT format (modified)
        std::vector<uint64_t> slots;  // image byte offsets: its LFN entries, then the short entry
    };

    FatImage() = default;
    ~FatImage() { close(); }
    FatImage(const FatImage&) = delete;
    FatImage& operator=(const FatImage&) = delete;

    // Creates an empty image: one FAT16 partition (MBR), 16-2047 MB. Overwrites the file.
    static bool format(const std::string& path, uint32_t megabytes, const std::string& label, std::string* error);

    bool open(const std::string& path, bool read_only, std::string* error);
    void close();
    bool is_open() const { return file_ != nullptr; }
    bool read_only() const { return read_only_; }
    int fat_bits() const { return fat32_ ? 32 : 16; }
    std::string label() const { return label_; }
    uint32_t cluster_bytes() const { return sec_per_clus_ * 512u; }
    uint64_t free_bytes() const;

    // Entries of a directory except ".", ".." and the volume label, in disk order.
    bool list(uint32_t dir, std::vector<Entry>* out, std::string* error);
    bool read_file(const Entry& e, std::vector<uint8_t>* data, std::string* error);
    // New file / directory in dir. Fails if the name exists (any case).
    bool add_file(uint32_t dir, const std::string& name, const std::vector<uint8_t>& data, uint16_t date,
                  uint16_t time, std::string* error);
    bool make_dir(uint32_t dir, const std::string& name, uint16_t date, uint16_t time, std::string* error);
    // Deletes a file, or a directory with everything in it.
    bool remove(uint32_t dir, const Entry& e, std::string* error);
    bool rename(uint32_t dir, const Entry& e, const std::string& new_name, std::string* error);

    // A long name FAT accepts (also checked by add / rename / make_dir).
    static bool valid_name(const std::string& name, std::string* why);
    static uint16_t fat_date(int year, int month, int day);
    static uint16_t fat_time(int hour, int minute, int second);

private:
    bool read_sectors(uint64_t lba, uint32_t count, uint8_t* out);
    bool write_sectors(uint64_t lba, uint32_t count, const uint8_t* in);
    bool read_at(uint64_t offset, size_t size, uint8_t* out);
    bool write_at(uint64_t offset, size_t size, const uint8_t* in);
    uint32_t fat_get(uint32_t cluster) const;
    void fat_set(uint32_t cluster, uint32_t value);
    bool flush_fat(std::string* error);
    bool is_eoc(uint32_t value) const { return value >= (fat32_ ? 0x0FFFFFF8u : 0xFFF8u); }
    uint32_t eoc() const { return fat32_ ? 0x0FFFFFFFu : 0xFFFFu; }
    uint64_t cluster_offset(uint32_t cluster) const;
    bool chain(uint32_t first, std::vector<uint32_t>* out, std::string* error) const;
    bool alloc_chain(uint32_t count, std::vector<uint32_t>* out, std::string* error);
    void free_chain(uint32_t first);
    // Byte offsets of every 32-byte slot of a directory.
    bool dir_slots(uint32_t dir, std::vector<uint64_t>* out, std::string* error);
    // Finds (or makes, by growing the directory) n consecutive free slots.
    bool find_free_slots(uint32_t dir, size_t n, std::vector<uint64_t>* out, std::string* error);
    bool create_entry(uint32_t dir, const std::string& name, uint8_t attr, uint32_t cluster, uint32_t size,
                      uint16_t date, uint16_t time, const Entry* exclude, std::string* error);
    bool name_taken(const std::vector<Entry>& entries, const std::string& name, const Entry* exclude) const;
    void invalidate_fsinfo();
    bool zero_cluster(uint32_t cluster);

    std::FILE* file_ = nullptr;
    bool read_only_ = false;
    uint64_t part_lba_ = 0;
    uint32_t sec_per_clus_ = 0, reserved_ = 0, nfats_ = 0, root_entries_ = 0;
    uint32_t fat_sectors_ = 0, root_cluster_ = 0, fsinfo_sector_ = 0;
    uint64_t fat_start_ = 0, root_start_ = 0, data_start_ = 0;  // sectors from part_lba_
    uint32_t clusters_ = 0;  // data clusters: 2 .. clusters_ + 1
    bool fat32_ = false;
    bool fsinfo_done_ = false;
    std::string label_;
    std::vector<uint8_t> fat_;      // first FAT copy
    std::set<uint32_t> dirty_fat_;  // FAT sectors changed since the last flush
};

}  // namespace osca
