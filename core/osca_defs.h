// OSCA v676 hardware definitions (from the OSCA Hardware Manual).
#pragma once

#include <cstdint>

namespace osca {

// --- I/O ports (low 8 bits of the Z80 port address) ---
namespace port {
constexpr uint8_t kMemSelect     = 0x00;  // R/W sys_mem_select
constexpr uint8_t kIrqPs2Flags   = 0x01;  // R  sys_irq_ps2_flags   / W sys_irq_enable
constexpr uint8_t kKeyboardData  = 0x02;  // R  sys_keyboard_data   / W sys_clear_irq_flags
constexpr uint8_t kMouseData     = 0x03;  // R  sys_mouse_data      / W sys_ps2_joy_control
constexpr uint8_t kSerial        = 0x04;  // R/W sys_serial_port
constexpr uint8_t kJoyComFlags   = 0x05;  // R  sys_joy_com_flags   / W sys_sdcard_ctrl1
constexpr uint8_t kSdCtrl2       = 0x06;  // R/W sys_sdcard_ctrl2
constexpr uint8_t kVregRead      = 0x07;  // R  sys_vreg_read       / W sys_timer
constexpr uint8_t kAudio         = 0x08;  // R  sys_audio_flags     / W sys_audio_enable
constexpr uint8_t kHwFlags       = 0x09;  // R  sys_hw_flags        / W sys_hw_settings
constexpr uint8_t kSpi           = 0x0A;  // R/W sys_spi_port
constexpr uint8_t kAltWritePage  = 0x0B;  // R/W sys_alt_write_page
constexpr uint8_t kBaudRate      = 0x0C;  // W  sys_baud_rate
constexpr uint8_t kEeprom        = 0x0D;  // R  sys_eeprom_byte     / W sys_pic_comms
constexpr uint8_t kIoPins        = 0x0E;  // R/W sys_io_pins
constexpr uint8_t kIoDir         = 0x0F;  // W  sys_io_dir
constexpr uint8_t kAudioFirst    = 0x10;  // $10-$1F audio channel registers
constexpr uint8_t kAudioLast     = 0x1F;
constexpr uint8_t kLowPage       = 0x20;  // R/W sys_low_page
constexpr uint8_t kVramLocation  = 0x21;  // W  sys_vram_location
constexpr uint8_t kAudioPanning  = 0x22;  // W  aud_panning
constexpr uint8_t kAudioLocHi0   = 0x24;  // $24-$27 W audchanN_loc_hi
constexpr uint8_t kAudioLocHi3   = 0x27;
constexpr uint8_t kMultLo        = 0x28;  // R sys_mult_read_lo / W sys_mult_write_lo
constexpr uint8_t kMultHi        = 0x29;  // R sys_mult_read_hi / W sys_mult_write_hi
constexpr uint8_t kMultIndex     = 0x2A;  // W sys_mult_index
}  // namespace port

// --- IRQ source bits (sys_irq_enable / flags) ---
namespace irq {
constexpr uint8_t kKeyboard = 0x01;
constexpr uint8_t kMouse    = 0x02;
constexpr uint8_t kTimer    = 0x04;
constexpr uint8_t kVideo    = 0x08;
constexpr uint8_t kAudio    = 0x10;
constexpr uint8_t kSerial   = 0x40;
}  // namespace irq

// --- Hardware register addresses in Z80 space ($0000-$07FF overlay) ---
namespace reg {
constexpr uint16_t kPalette        = 0x000;  // $000-$1FF  W palette (256 x 16 bit)
constexpr uint16_t kXhws           = 0x200;
constexpr uint16_t kVidCtrl        = 0x201;
constexpr uint16_t kWindowSize     = 0x202;
constexpr uint16_t kYhwsBplCount   = 0x203;
constexpr uint16_t kRastHi         = 0x204;
constexpr uint16_t kRastLo         = 0x205;
constexpr uint16_t kVidPage        = 0x206;
constexpr uint16_t kSprCtrl        = 0x207;
constexpr uint16_t kMultWrite      = 0x208;  // 16 bit
constexpr uint16_t kMultIndex      = 0x20A;
constexpr uint16_t kLinedrawColour = 0x20B;
constexpr uint16_t kExtVidCtrl     = 0x20C;
constexpr uint16_t kLinecopAddr0   = 0x20D;
constexpr uint16_t kLinecopAddr1   = 0x20E;
constexpr uint16_t kLinecopAddr2   = 0x20F;  // bit 7 = 1
constexpr uint16_t kPaletteCtrl    = 0x20F;  // bit 7 = 0
constexpr uint16_t kBlitFirst      = 0x210;  // $210-$21A blitter
constexpr uint16_t kBlitLast       = 0x21A;
constexpr uint16_t kLinedrawFirst  = 0x220;  // $220-$23F line draw regs + LUT
constexpr uint16_t kLinedrawLast   = 0x23F;
constexpr uint16_t kBitplaneFirst  = 0x240;  // $240-$27F bitplane location registers
constexpr uint16_t kBitplaneLast   = 0x27F;
constexpr uint16_t kPriorityFirst  = 0x280;  // $280-$28F sprite priority masks
constexpr uint16_t kPriorityLast   = 0x28F;
constexpr uint16_t kSpriteRegs     = 0x400;  // $400-$5FF sprite control registers
constexpr uint16_t kMultTable      = 0x600;  // $600-$7FF maths table (W)
constexpr uint16_t kVregRead       = 0x700;  // R status register
constexpr uint16_t kMultRead       = 0x704;  // R maths result (16 bit)
}  // namespace reg

// Hardware version word read serially from port $09 bit 7: [15:12] PCB version, [11:0] OSCA version.
// PCB: 1 = V6Z80P, 2 = V6Z80P+, 3 = V6Z80P+ v1.1
constexpr uint16_t kOscaVersion = 0x676;

}  // namespace osca
