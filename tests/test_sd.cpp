// SD card (SPI) tests through the OSCA ports, following the FLOS driver's sequences.
#include <cstdio>
#include <string>
#include <vector>

#include "core/machine.h"
#include "core/osca_defs.h"
#include "tests/testing.h"

using osca::Machine;
namespace port = osca::port;

namespace {

const char* kImage = "test_sd.img";
constexpr int kSectors = 4096;  // 2 MB

void make_image() {
    std::vector<uint8_t> data(static_cast<size_t>(kSectors) * 512);
    for (size_t i = 0; i < data.size(); ++i) {
        data[i] = static_cast<uint8_t>((i / 512) ^ (i & 0xFF));
    }
    FILE* f = std::fopen(kImage, "wb");
    std::fwrite(data.data(), 1, data.size(), f);
    std::fclose(f);
}

uint8_t spi(Machine& m, uint8_t v = 0xFF) {
    m.port_write(port::kSpi, v);
    m.run(20);
    CHECK(!(m.port_read(port::kHwFlags) & 0x40));  // not busy any more
    return m.port_read(port::kSpi);
}

// As sd_send_command_string: select, 8 clocks, 6 command bytes, skip one byte, wait for R1.
uint8_t command(Machine& m, uint8_t cmd, uint32_t arg) {
    m.port_write(port::kSdCtrl2, 0x00);  // power on, /CS low
    spi(m);
    spi(m, static_cast<uint8_t>(0x40 | cmd));
    spi(m, static_cast<uint8_t>(arg >> 24));
    spi(m, static_cast<uint8_t>(arg >> 16));
    spi(m, static_cast<uint8_t>(arg >> 8));
    spi(m, static_cast<uint8_t>(arg));
    spi(m, cmd == 0 ? 0x95 : (cmd == 8 ? 0x87 : 0x01));
    spi(m);  // skipped
    for (int i = 0; i < 256; ++i) {
        const uint8_t r = spi(m);
        if (!(r & 0x80)) return r;
    }
    return 0xFF;
}

bool wait_token(Machine& m) {
    for (int i = 0; i < 100; ++i) {
        if (spi(m) == 0xFE) return true;
    }
    return false;
}

void init_card(Machine& m, bool sdhc) {
    m.port_write(port::kJoyComFlags, 0xC0);  // SPI enabled, fast
    m.port_write(port::kSdCtrl2, 0x04);      // power on, deselected
    for (int i = 0; i < 10; ++i) spi(m);
    CHECK_EQ(command(m, 0, 0), 0x01);
    CHECK_EQ(command(m, 8, 0x1AA), 0x01);
    uint8_t r7[4];
    for (auto& b : r7) b = spi(m);
    CHECK_EQ(r7[2], 0x01);
    CHECK_EQ(r7[3], 0xAA);
    int tries = 0;
    uint8_t r;
    do {
        CHECK_EQ(command(m, 55, 0) & 0xFE, 0);
        r = command(m, 41, 0x40000000);
    } while (r != 0 && ++tries < 10);
    CHECK_EQ(r, 0);
    CHECK_EQ(command(m, 58, 0), 0);
    const uint8_t ocr0 = spi(m);
    CHECK_EQ((ocr0 & 0x40) != 0, sdhc);
    for (int i = 0; i < 3; ++i) spi(m);
}

// FLOS capacity calculation for a CSD v1 / v2 register.
uint32_t csd_sectors(const uint8_t* c) {
    if (c[0] & 0x40) {
        return ((static_cast<uint32_t>(c[8]) << 8 | c[9]) + 1) * 1024;  // FLOS ignores bits 21:16
    }
    const uint32_t c_size = ((c[6] & 3u) << 10) | (c[7] << 2) | (c[8] >> 6);
    const uint32_t mult = ((c[9] & 3u) << 1) | (c[10] >> 7);
    const uint32_t bl = c[5] & 0xF;
    return static_cast<uint32_t>((uint64_t(c_size + 1) << (mult + 2 + bl)) / 512);
}

}  // namespace

TEST(sd_no_card_reads_ff) {
    Machine m;
    m.port_write(port::kJoyComFlags, 0xC0);
    m.port_write(port::kSdCtrl2, 0x00);
    CHECK_EQ(spi(m, 0x40), 0xFF);
    CHECK_EQ(spi(m), 0xFF);
}

TEST(sd_busy_timing) {
    Machine m;
    m.port_write(port::kJoyComFlags, 0x40);  // slow clock
    m.port_write(port::kSpi, 0xFF);
    m.run(100);
    CHECK(m.port_read(port::kHwFlags) & 0x40);
    m.run(500);
    CHECK(!(m.port_read(port::kHwFlags) & 0x40));
}

TEST(sd_init_read_write_sdsc) {
    make_image();
    Machine m;
    std::string err;
    CHECK(m.sd().insert(kImage, false, false, &err));
    init_card(m, false);

    // CSD capacity as FLOS computes it.
    CHECK_EQ(command(m, 9, 0), 0);
    CHECK(wait_token(m));
    uint8_t csd[18];
    for (auto& b : csd) b = spi(m);
    CHECK_EQ(csd_sectors(csd), static_cast<uint32_t>(kSectors));

    // Read sector 5 (byte address).
    CHECK_EQ(command(m, 17, 5 * 512), 0);
    CHECK(wait_token(m));
    bool ok = true;
    for (int i = 0; i < 512; ++i) ok &= spi(m) == static_cast<uint8_t>(5 ^ i);
    CHECK(ok);
    spi(m);
    spi(m);

    // Write sector 7.
    CHECK_EQ(command(m, 24, 7 * 512), 0);
    spi(m);
    spi(m, 0xFE);
    for (int i = 0; i < 512; ++i) spi(m, static_cast<uint8_t>(0xA5 ^ i));
    spi(m);
    spi(m);
    CHECK_EQ((spi(m) & 0x1F) >> 1, 2);  // data accepted
    int busy = 0;
    while (spi(m) != 0xFF && busy < 100) ++busy;
    CHECK(busy < 100);
    CHECK_EQ(m.sd().sectors_written(), 1u);

    // The image file is updated immediately.
    FILE* f = std::fopen(kImage, "rb");
    std::fseek(f, 7 * 512 + 3, SEEK_SET);
    CHECK_EQ(std::fgetc(f), 0xA5 ^ 3);
    std::fclose(f);

    // Eject: card no longer answers.
    m.sd().eject();
    CHECK_EQ(command(m, 0, 0), 0xFF);
    std::remove(kImage);
}

TEST(sd_sdhc_block_addressing) {
    make_image();
    Machine m;
    std::string err;
    CHECK(m.sd().insert(kImage, true, true, &err));
    init_card(m, true);
    CHECK_EQ(command(m, 17, 9), 0);
    CHECK(wait_token(m));
    CHECK_EQ(spi(m), 9 ^ 0);
    CHECK_EQ(spi(m), 9 ^ 1);
    for (int i = 0; i < 512; ++i) spi(m);
    // Read-only card rejects the data.
    CHECK_EQ(command(m, 24, 9), 0);
    spi(m);
    spi(m, 0xFE);
    for (int i = 0; i < 514; ++i) spi(m, 0);
    CHECK_EQ((spi(m) & 0x1F) >> 1, 6);  // write error
    std::remove(kImage);
}

TEST(sd_power_cycle_needs_reinit) {
    make_image();
    Machine m;
    std::string err;
    CHECK(m.sd().insert(kImage, false, false, &err));
    init_card(m, false);
    m.port_write(port::kSdCtrl2, 0x08);  // power off
    m.port_write(port::kSdCtrl2, 0x00);  // power on
    CHECK_EQ(command(m, 17, 0), 0xFF);  // card is back in SD mode: no SPI response until CMD0
    CHECK_EQ(command(m, 0, 0), 0x01);
    std::remove(kImage);
}

#include "core/sd_host.h"

TEST(sd_host_reinserts_after_external_change) {
    make_image();
    Machine m;
    osca::SdHost host;
    host.path = kImage;
    std::string msg;
    CHECK(host.insert(m.sd(), &msg));
    host.eject(m.sd());
    CHECK(!m.sd().inserted());
    CHECK(!host.poll(m.sd(), &msg));  // unchanged: stays ejected

    // Change the image from "outside" (bigger file => size and mtime change).
    FILE* f = std::fopen(kImage, "ab");
    std::vector<uint8_t> extra(512 * 16, 0);
    std::fwrite(extra.data(), 1, extra.size(), f);
    std::fclose(f);

    CHECK(!host.poll(m.sd(), &msg));  // change seen, waiting for it to settle
    CHECK(host.changed_since_eject());
    CHECK(!host.poll(m.sd(), &msg));
    CHECK(host.poll(m.sd(), &msg));   // stable for two polls: re-inserted
    CHECK(m.sd().inserted());
    CHECK_EQ(m.sd().sectors(), static_cast<uint64_t>(kSectors + 16));
    std::remove(kImage);
}
