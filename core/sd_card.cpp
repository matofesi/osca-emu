#include "core/sd_card.h"

#include <cstring>

#if defined(_WIN32)
#define OSCA_FSEEK _fseeki64
#define OSCA_FTELL _ftelli64
#else
#define OSCA_FSEEK fseeko
#define OSCA_FTELL ftello
#endif

namespace osca {

namespace {
constexpr uint32_t kBlock = 512;
}

SdCard::~SdCard() {
    eject();
}

bool SdCard::insert(const std::string& path, bool read_only, bool sdhc, std::string* error) {
    eject();
    std::FILE* f = std::fopen(path.c_str(), read_only ? "rb" : "r+b");
    if (!f) {
        if (error) *error = "cannot open " + path + (read_only ? "" : " for read/write");
        return false;
    }
    OSCA_FSEEK(f, 0, SEEK_END);
    const int64_t size = static_cast<int64_t>(OSCA_FTELL(f));
    if (size < static_cast<int64_t>(64 * kBlock)) {
        std::fclose(f);
        if (error) *error = path + " is too small to be an SD card image";
        return false;
    }
    file_ = f;
    path_ = path;
    read_only_ = read_only;
    sdhc_ = sdhc;
    sectors_ = static_cast<uint64_t>(size) / kBlock;
    io_error_.clear();
    reset_state();
    return true;
}

void SdCard::eject() {
    if (file_) {
        std::fflush(file_);
        std::fclose(file_);
        file_ = nullptr;
    }
    reset_state();
}

void SdCard::reset_state() {
    idle_ = true;
    spi_mode_ = false;
    app_cmd_ = false;
    acmd41_count_ = 0;
    mode_ = Mode::Command;
    cmd_len_ = 0;
    out_.clear();
    wbuf_.clear();
}

void SdCard::set_power(bool on) {
    if (on != powered_) {
        powered_ = on;
        reset_state();  // power cycle
    }
}

void SdCard::set_cs(bool selected) {
    if (selected != selected_) {
        selected_ = selected;
        if (!selected_) {
            cmd_len_ = 0;
        }
    }
}

// ---------------------------------------------------------------------------
// File access
// ---------------------------------------------------------------------------

bool SdCard::read_block(uint64_t lba, uint8_t* out) {
    if (!file_ || lba >= sectors_) {
        return false;
    }
    if (OSCA_FSEEK(file_, static_cast<int64_t>(lba * kBlock), SEEK_SET) != 0 ||
        std::fread(out, 1, kBlock, file_) != kBlock) {
        io_error_ = "read error at sector " + std::to_string(lba);
        return false;
    }
    ++sectors_read_;
    return true;
}

bool SdCard::write_block(uint64_t lba, const uint8_t* in) {
    if (!file_ || read_only_ || lba >= sectors_) {
        return false;
    }
    if (OSCA_FSEEK(file_, static_cast<int64_t>(lba * kBlock), SEEK_SET) != 0 ||
        std::fwrite(in, 1, kBlock, file_) != kBlock || std::fflush(file_) != 0) {
        io_error_ = "write error at sector " + std::to_string(lba);
        return false;
    }
    ++sectors_written_;
    return true;
}

// ---------------------------------------------------------------------------
// SPI protocol
// ---------------------------------------------------------------------------

void SdCard::r1(uint8_t value) {
    out_.push_back(static_cast<uint8_t>(value | (idle_ ? 0x01 : 0x00)));
}

void SdCard::queue_read_block(uint64_t lba) {
    uint8_t buf[kBlock];
    out_.push_back(0xFF);  // access time
    if (!read_block(lba, buf)) {
        out_.push_back(0x08);  // data error token: out of range / error
        return;
    }
    out_.push_back(0xFE);  // start block token
    out_.insert(out_.end(), buf, buf + kBlock);
    out_.push_back(0xFF);  // CRC (not checked by the host)
    out_.push_back(0xFF);
}

void SdCard::queue_register(const uint8_t* data16) {
    out_.push_back(0xFF);
    out_.push_back(0xFE);
    out_.insert(out_.end(), data16, data16 + 16);
    out_.push_back(0xFF);
    out_.push_back(0xFF);
}

void SdCard::build_cid(uint8_t* cid) const {
    std::memset(cid, 0, 16);
    cid[0] = 0x02;                      // manufacturer ID
    cid[1] = 'O'; cid[2] = 'E';         // OEM ID
    std::memcpy(&cid[3], "OSCAE", 5);   // product name
    cid[8] = 0x10;                      // product revision 1.0
    cid[9] = 0x12; cid[10] = 0x34; cid[11] = 0x56; cid[12] = 0x78;  // serial number
    cid[13] = 0x01; cid[14] = 0xAC;     // manufacturing date (2026-12)
    cid[15] = 0x01;
}

void SdCard::build_csd(uint8_t* csd) const {
    std::memset(csd, 0, 16);
    if (sdhc_) {
        // CSD v2.0: capacity = (C_SIZE + 1) * 512 KB
        const uint32_t c_size = static_cast<uint32_t>(sectors_ / 1024) - 1;
        csd[0] = 0x40;
        csd[1] = 0x0E;
        csd[3] = 0x32;
        csd[4] = 0x5B;
        csd[5] = 0x59;  // CCC low nibble, READ_BL_LEN = 9
        csd[7] = static_cast<uint8_t>((c_size >> 16) & 0x3F);
        csd[8] = static_cast<uint8_t>(c_size >> 8);
        csd[9] = static_cast<uint8_t>(c_size);
        csd[10] = 0x7F;
        csd[11] = 0x80;
        csd[12] = 0x0A;
        csd[13] = 0x40;
        csd[15] = 0x01;
        return;
    }
    // CSD v1.0: capacity = (C_SIZE + 1) * 2^(C_SIZE_MULT + 2) * 2^READ_BL_LEN
    const uint64_t bytes = sectors_ * kBlock;
    uint32_t bl_len = 9, mult = 0, c_size1 = 1;
    bool found = false;
    for (uint32_t bl = 9; bl <= 11 && !found; ++bl) {
        for (uint32_t m = 0; m <= 7 && !found; ++m) {
            const uint64_t unit = 1ull << (m + 2 + bl);
            if (bytes / unit <= 4096) {
                bl_len = bl;
                mult = m;
                c_size1 = static_cast<uint32_t>(bytes / unit);
                found = true;
            }
        }
    }
    const uint32_t c_size = (c_size1 ? c_size1 : 1) - 1;
    csd[0] = 0x00;
    csd[1] = 0x26;  // TAAC
    csd[3] = 0x32;  // TRAN_SPEED 25 MHz
    csd[4] = 0x5F;
    csd[5] = static_cast<uint8_t>(0x50 | bl_len);
    csd[6] = static_cast<uint8_t>(0x80 | ((c_size >> 10) & 3));
    csd[7] = static_cast<uint8_t>(c_size >> 2);
    csd[8] = static_cast<uint8_t>(((c_size & 3) << 6) | 0x2D);
    csd[9] = static_cast<uint8_t>(0xB4 | ((mult >> 1) & 3));
    csd[10] = static_cast<uint8_t>(((mult & 1) << 7) | 0x7F);
    csd[11] = 0x80;
    csd[12] = 0x0A;
    csd[13] = 0x40;
    csd[15] = 0x01;
}

void SdCard::handle_command() {
    const uint8_t cmd = cmd_[0] & 0x3F;
    const uint32_t arg = (static_cast<uint32_t>(cmd_[1]) << 24) | (cmd_[2] << 16) | (cmd_[3] << 8) | cmd_[4];
    const bool app = app_cmd_;
    app_cmd_ = false;
    last_cmd_ = cmd;

    out_.clear();
    if (!spi_mode_ && cmd != 0) {
        return;  // after power-up the card is in SD bus mode until CMD0 with /CS low
    }
    out_.push_back(0xFF);  // NCR: response follows after one byte

    if (app && cmd == 41) {  // ACMD41: initialise (needs a couple of polls, like a real card)
        if (++acmd41_count_ >= 2) {
            idle_ = false;
        }
        r1(0);
        return;
    }

    switch (cmd) {
        case 0:  // GO_IDLE_STATE
            idle_ = true;
            spi_mode_ = true;
            acmd41_count_ = 0;
            mode_ = Mode::Command;
            r1(0);
            return;
        case 1:  // SEND_OP_COND (MMC)
            idle_ = false;
            r1(0);
            return;
        case 8:  // SEND_IF_COND
            r1(0);
            out_.push_back(0x00);
            out_.push_back(0x00);
            out_.push_back(static_cast<uint8_t>((arg >> 8) & 0x0F));
            out_.push_back(static_cast<uint8_t>(arg & 0xFF));
            return;
        case 9: {  // SEND_CSD
            uint8_t csd[16];
            build_csd(csd);
            r1(0);
            queue_register(csd);
            return;
        }
        case 10: {  // SEND_CID
            uint8_t cid[16];
            build_cid(cid);
            r1(0);
            queue_register(cid);
            return;
        }
        case 12:  // STOP_TRANSMISSION
            mode_ = Mode::Command;
            out_.clear();
            out_.push_back(0xFF);  // stuff byte
            r1(0);
            return;
        case 13:  // SEND_STATUS (R2)
            r1(0);
            out_.push_back(0x00);
            return;
        case 16:  // SET_BLOCKLEN
            r1(0);
            return;
        case 17:  // READ_SINGLE_BLOCK
        case 18: {  // READ_MULTIPLE_BLOCK
            const uint64_t lba = address_to_lba(arg);
            if (lba >= sectors_) {
                r1(0x40);  // parameter / address error
                return;
            }
            r1(0);
            queue_read_block(lba);
            if (cmd == 18) {
                multi_lba_ = lba + 1;
                mode_ = Mode::ReadMulti;
            }
            return;
        }
        case 24:  // WRITE_BLOCK
        case 25: {  // WRITE_MULTIPLE_BLOCK
            const uint64_t lba = address_to_lba(arg);
            if (lba >= sectors_) {
                r1(0x40);
                return;
            }
            r1(0);
            write_lba_ = lba;
            write_multi_ = cmd == 25;
            mode_ = Mode::WaitWriteToken;
            return;
        }
        case 55:  // APP_CMD
            app_cmd_ = true;
            r1(0);
            return;
        case 58:  // READ_OCR
            r1(0);
            out_.push_back(static_cast<uint8_t>(0x80 | (sdhc_ && !idle_ ? 0x40 : 0x00)));
            out_.push_back(0xFF);
            out_.push_back(0x80);
            out_.push_back(0x00);
            return;
        case 59:  // CRC_ON_OFF
            r1(0);
            return;
        default:
            r1(0x04);  // illegal command
            return;
    }
}

uint8_t SdCard::exchange(uint8_t mosi) {
    if (!file_ || !powered_ || !selected_) {
        return 0xFF;  // no card / not powered / not selected: D_out not driven
    }
    uint8_t reply = 0xFF;
    if (!out_.empty()) {
        reply = out_.front();
        out_.pop_front();
    }

    switch (mode_) {
        case Mode::WaitWriteToken:
            if (mosi == 0xFE || (write_multi_ && mosi == 0xFC)) {
                mode_ = Mode::WriteData;
                wbuf_.clear();
            } else if (write_multi_ && mosi == 0xFD) {  // stop transmission token
                out_.push_back(0xFF);
                out_.push_back(0x00);  // busy
                out_.push_back(0x00);
                mode_ = Mode::Command;
            }
            return reply;

        case Mode::WriteData:
            wbuf_.push_back(mosi);
            if (wbuf_.size() == kBlock + 2) {
                const bool ok = write_block(write_lba_, wbuf_.data());
                out_.clear();
                out_.push_back(ok ? 0x05 : 0x0D);  // data response: accepted / write error
                for (int i = 0; i < 4; ++i) {
                    out_.push_back(0x00);  // busy while programming
                }
                ++write_lba_;
                mode_ = (write_multi_ && ok) ? Mode::WaitWriteToken : Mode::Command;
            }
            return reply;

        case Mode::Command:
        case Mode::ReadMulti:
        case Mode::WriteBusy:
            break;
    }

    // Command assembly: a command starts with a byte of the form 01xxxxxx.
    if (cmd_len_ == 0) {
        if ((mosi & 0xC0) == 0x40) {
            cmd_[cmd_len_++] = mosi;
        }
    } else {
        cmd_[cmd_len_++] = mosi;
        if (cmd_len_ == 6) {
            cmd_len_ = 0;
            handle_command();
            return reply;
        }
    }

    if (mode_ == Mode::ReadMulti && out_.size() < 2 && cmd_len_ == 0) {
        queue_read_block(multi_lba_++);
    }
    return reply;
}

void SdCard::state(StateIO& io) {
    io(powered_); io(selected_); io(spi_mode_); io(app_cmd_); io(acmd41_count_); io(mode_); io(cmd_);
    io(cmd_len_); io(last_cmd_); io.deq(out_); io(multi_lba_); io(write_lba_); io(write_multi_);
    io(idle_); io.vec(wbuf_);
}

}  // namespace osca
