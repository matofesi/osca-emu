// SD card in SPI mode, backed by a raw disk image file.
//
// - Sectors are read from / written to the file directly (no in-memory copy); every
//   completed write is flushed, so the file on disk is always current.
// - The card can be ejected and re-inserted at any time (e.g. after changing the image
//   from outside the emulator); re-insertion resets the card, so the OS must
//   re-initialise it (FLOS: MOUNT).
// - Standard capacity (byte addressing, CSD v1) by default; SDHC (block addressing,
//   CSD v2) optionally.
// - After a command, the response (R1) comes after one $FF byte (NCR = 1): the OSCA SD
//   driver always discards the first byte after a command.
#pragma once

#include "core/state.h"
#include <cstdint>
#include <cstdio>
#include <deque>
#include <string>
#include <vector>

namespace osca {

class SdCard {
public:
    SdCard() = default;
    ~SdCard();
    // Card protocol state (save states). The image file and its contents are not included: the
    // card that is inserted now stays.
    void state(StateIO& io);
    SdCard(const SdCard&) = delete;
    SdCard& operator=(const SdCard&) = delete;

    // Attach an image file. Returns false (with an error message) if it cannot be opened.
    bool insert(const std::string& path, bool read_only, bool sdhc, std::string* error);
    void eject();
    bool inserted() const { return file_ != nullptr; }
    bool read_only() const { return read_only_; }
    bool sdhc() const { return sdhc_; }
    const std::string& path() const { return path_; }
    uint64_t sectors() const { return sectors_; }

    // Bus signals from the FPGA.
    void set_power(bool on);
    void set_cs(bool selected);

    // One SPI byte exchange: mosi = byte sent to the card, returns the card's reply (MISO).
    uint8_t exchange(uint8_t mosi);

    // Statistics / debug.
    uint64_t sectors_read() const { return sectors_read_; }
    uint64_t sectors_written() const { return sectors_written_; }
    uint8_t last_command() const { return last_cmd_; }
    const std::string& last_error() const { return io_error_; }

private:
    enum class Mode { Command, ReadMulti, WaitWriteToken, WriteData, WriteBusy };

    void reset_state();
    void handle_command();
    void r1(uint8_t value);
    bool read_block(uint64_t lba, uint8_t* out);
    bool write_block(uint64_t lba, const uint8_t* in);
    void queue_read_block(uint64_t lba);
    uint64_t address_to_lba(uint32_t arg) const { return sdhc_ ? arg : arg / 512; }
    void build_csd(uint8_t* csd) const;
    void build_cid(uint8_t* cid) const;
    void queue_register(const uint8_t* data16);

    std::FILE* file_ = nullptr;
    std::string path_;
    bool read_only_ = false;
    bool sdhc_ = false;
    uint64_t sectors_ = 0;

    bool powered_ = false;
    bool selected_ = false;
    bool idle_ = true;        // in idle state (not yet initialised by ACMD41/CMD1)
    bool spi_mode_ = false;   // CMD0 received with /CS low
    bool app_cmd_ = false;    // previous command was CMD55
    int acmd41_count_ = 0;

    Mode mode_ = Mode::Command;
    uint8_t cmd_[6] = {};
    int cmd_len_ = 0;
    uint8_t last_cmd_ = 0xFF;
    std::deque<uint8_t> out_;

    uint64_t multi_lba_ = 0;     // next block for CMD18 / CMD25
    uint64_t write_lba_ = 0;
    bool write_multi_ = false;
    std::vector<uint8_t> wbuf_;  // block being received (512 data + 2 CRC)

    uint64_t sectors_read_ = 0;
    uint64_t sectors_written_ = 0;
    std::string io_error_;
};

}  // namespace osca
