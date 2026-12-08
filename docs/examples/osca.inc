; osca.inc - OSCA hardware equates, FLOS kernal jump table and FLOS system equates
; in one file (constants from the V6Z80P project's OSCA_hardware_equates.asm,
; kernal_jump_table.asm and system_equates.asm). For OSCA v676 / FLOS 6.14.

;------------------------------------------------------------------------------
; OSCA hardware
;------------------------------------------------------------------------------
sys_mem_select      equ $00
sys_irq_ps2_flags   equ $01
sys_irq_enable      equ $01
sys_keyboard_data   equ $02
sys_clear_irq_flags equ $02
sys_mouse_data      equ $03
sys_ps2_joy_control equ $03
sys_serial_port     equ $04
sys_joy_com_flags   equ $05
sys_sdcard_ctrl1    equ $05
sys_sdcard_ctrl2    equ $06
sys_timer           equ $07
sys_vreg_read       equ $07
sys_audio_enable    equ $08
sys_audio_flags     equ $08
sys_hw_flags        equ $09
sys_hw_settings     equ $09
sys_spi_port        equ $0a
sys_alt_write_page  equ $0b
sys_baud_rate       equ $0c
sys_pic_comms       equ $0d
sys_eeprom_byte     equ $0d
sys_io_pins         equ $0e
sys_io_dir          equ $0f
sys_low_page        equ $20
sys_vram_location   equ $21
sys_audio_panning   equ $22
sys_mult_read        equ $28
sys_mult_read_lo    equ $28
sys_mult_read_hi    equ $29
sys_mult_write        equ $28
sys_mult_write_lo    equ $28
sys_mult_write_hi    equ $29
sys_mult_index        equ $2a
audchan0_loc        equ $10
audchan0_len        equ $11
audchan0_per        equ $12
audchan0_vol        equ $13
audchan1_loc        equ $14
audchan1_len        equ $15
audchan1_per        equ $16
audchan1_vol        equ $17
audchan2_loc        equ $18
audchan2_len        equ $19
audchan2_per        equ $1a
audchan2_vol        equ $1b
audchan3_loc        equ $1c
audchan3_len        equ $1d
audchan3_per        equ $1e
audchan3_vol        equ $1f
aud_panning         equ $22             ;alternative name for "sys_audio_panning"
audchan0_loc_hi     equ $24
audchan1_loc_hi     equ $25
audchan2_loc_hi     equ $26
audchan3_loc_hi     equ $27
palette             equ $0
video_registers     equ $200
vreg_xhws           equ $200            ; video control registers
vreg_vidctrl        equ $201
vreg_window         equ $202
vreg_window_size    equ $202        ; new name for above
vreg_yhws_bplcount  equ $203
vreg_rasthi         equ $204
vreg_rastlo         equ $205
vreg_vidpage        equ $206
vreg_sprctrl        equ $207
mult_write          equ $208            ; SIGNED WORD
mult_index          equ $20a            ; BYTE
linedraw_colour     equ $20b
vreg_ext_vidctrl    equ $20c
linecop_addr0          equ $20d
linecop_addr1       equ $20e
linecop_addr2       equ $20f
vreg_palette_ctrl   equ $20f
blit_src_loc        equ $210            ; blitter set-up registers
blit_dst_loc        equ $212
blit_src_mod        equ $214
blit_dst_mod        equ $215
blit_height         equ $216
blit_width          equ $217
blit_misc           equ $218
blit_src_msb        equ $219
blit_dst_msb        equ $21a
linedraw_reg0       equ $220            ; line draw set-up registers (WORDS)
linedraw_reg1       equ $222
linedraw_reg2       equ $224
linedraw_reg3       equ $226
linedraw_reg4       equ $228
linedraw_reg5       equ $22a
linedraw_reg6       equ $22c
linedraw_reg7       equ $22e
linedraw_lut0       equ $230            ; line draw look-up table (WORDS)
linedraw_lut1       equ $232
linedraw_lut2       equ $234
linedraw_lut3       equ $236
linedraw_lut4       equ $238
linedraw_lut5       equ $23a
linedraw_lut6       equ $23c
linedraw_lut7       equ $23e
bitplane0a_loc      equ $240
bitplane1a_loc      equ $244
bitplane2a_loc      equ $248
bitplane3a_loc      equ $24c
bitplane4a_loc      equ $250
bitplane5a_loc      equ $254
bitplane6a_loc      equ $258
bitplane7a_loc      equ $25c
bitplane0b_loc      equ $260
bitplane1b_loc      equ $264
bitplane2b_loc      equ $268
bitplane3b_loc      equ $26c
bitplane4b_loc      equ $270
bitplane5b_loc      equ $274
bitplane6b_loc      equ $278
bitplane7b_loc      equ $27c
bitplane_reset      equ $243
bitplane_modulo     equ $247
priority_registers  equ $280
sprite_registers    equ $400            ; sprite coord/def/size registers
spr_registers       equ $400            ; alternate name
mult_table          equ $600            ; maths table (256 SIGNED WORDS)
vreg_read           equ $700            ; video status read register
mult_read           equ $704            ; SIGNED WORD
sprite_base         equ $1000           ; 4KB when banked in
video_base          equ $2000           ; 8KB when banked in
vreg_linecop_lo     equ $20d
vreg_linecop_hi     equ $20e

;------------------------------------------------------------------------------
; FLOS kernal jump table
;------------------------------------------------------------------------------
os_start equ $1000
kjt_print_string              equ os_start + $13
kjt_clear_screen              equ os_start + $16
kjt_page_in_video             equ os_start + $19
kjt_page_out_video            equ os_start + $1c
kjt_wait_vrt                  equ os_start + $1f
kjt_keyboard_irq_code         equ os_start + $22
kjt_hex_byte_to_ascii         equ os_start + $25
kjt_ascii_to_hex_word         equ os_start + $28
kjt_dont_store_registers      equ os_start + $2b
kjt_get_input_string          equ os_start + $2e
kjt_check_volume_format       equ os_start + $31
kjt_change_volume             equ os_start + $34
kjt_read_baddr                equ os_start + $37  ;added in v603
kjt_get_volume_info           equ os_start + $3a
kjt_format_device             equ os_start + $3d
kjt_make_dir                  equ os_start + $40
kjt_change_dir                equ os_start + $43
kjt_parent_dir                equ os_start + $46
kjt_root_dir                  equ os_start + $49
kjt_delete_dir                equ os_start + $4c
kjt_find_file                 equ os_start + $4f
kjt_open_file                 equ os_start + $4f  ; alternative name for above
kjt_load_file                 equ os_start + $52
kjt_save_file                 equ os_start + $55
kjt_erase_file                equ os_start + $58
kjt_get_total_sectors         equ os_start + $5b
kjt_wait_key_press            equ os_start + $5e
kjt_get_key                   equ os_start + $61
kjt_forcebank                 equ os_start + $64
kjt_force_bank                equ os_start + $64  ; alternative name for above
kjt_set_bank                  equ os_start + $64  ; alternative name for above
kjt_getbank                   equ os_start + $67
kjt_get_bank                  equ os_start + $67  ; alternative name for above
kjt_create_file               equ os_start + $6a
kjt_incbank                   equ os_start + $6d
kjt_inc_bank                  equ os_start + $6d  ; alternative name for above
kjt_compare_strings           equ os_start + $70
kjt_write_bytes_to_file       equ os_start + $73
kjt_write_to_file             equ os_start + $73  ; alternative name for above
kjt_bchl_memfill              equ os_start + $76
kjt_force_load                equ os_start + $79
kjt_read_from_file            equ os_start + $79  ; alternative name for above
kjt_set_file_pointer          equ os_start + $7c
kjt_set_load_length           equ os_start + $7f
kjt_set_read_length           equ os_start + $7f  ; alternative name for above
kjt_serial_receive_header     equ os_start + $82
kjt_serial_receive_file       equ os_start + $85
kjt_serial_send_file          equ os_start + $88
kjt_enable_mouse              equ os_start + $8b  ; changed from "kjt_enable_pointer" in v571
kjt_get_mouse_position        equ os_start + $8e
kjt_get_version               equ os_start + $91
kjt_set_cursor_position       equ os_start + $94
kjt_serial_tx_byte            equ os_start + $97
kjt_serial_rx_byte            equ os_start + $9a
kjt_dir_list_first_entry      equ os_start + $9d
kjt_dir_list_get_entry        equ os_start + $a0
kjt_dir_list_next_entry       equ os_start + $a3
kjt_get_cursor_position       equ os_start + $a6
kjt_read_sector               equ os_start + $a9
kjt_write_sector              equ os_start + $ac
kjt_set_commander             equ os_start + $af   ; added in v590
kjt_plot_char                 equ os_start + $b2
kjt_set_pen                   equ os_start + $b5
kjt_get_flos_bank             equ os_start + $b8   ; added/changed in v603
kjt_draw_cursor               equ os_start + $bb
kjt_get_pen                   equ os_start + $be
kjt_scroll_up                 equ os_start + $c1
kjt_flos_display              equ os_start + $c4
kjt_flos_settings          equ os_start + $c4   ; new name for above
kjt_get_dir_name              equ os_start + $c7
kjt_get_key_mod_flags         equ os_start + $ca
kjt_get_display_size          equ os_start + $cd   ; added in v559
kjt_timer_wait                equ os_start + $d0   ; added in v559
kjt_get_charmap_addr_xy       equ os_start + $d3   ; added in v559
kjt_store_dir_position        equ os_start + $d6   ; added in v560
kjt_restore_dir_position      equ os_start + $d9   ; added in v560
kjt_mount_volumes             equ os_start + $dc   ; added in v562
kjt_get_device_info           equ os_start + $df   ; added in v565
kjt_read_sysram_flat          equ os_start + $e2   ; added in v570
kjt_write_sysram_flat         equ os_start + $e5   ; added in v570
kjt_get_mouse_motion          equ os_start + $e8   ; added in v571
kjt_get_dir_cluster           equ os_start + $eb   ; added in v572
kjt_set_dir_cluster           equ os_start + $ee   ; added in v572
kjt_rename_file               equ os_start + $f1   ; added in v572
kjt_set_envar                 equ os_start + $f4   ; added in v575
kjt_get_envar                 equ os_start + $f7   ; added in v572
kjt_delete_envar              equ os_start + $fa   ; added in v572
kjt_file_sector_list          equ os_start + $fd   ; added in v575
kjt_mouse_irq_code            equ os_start + $100  ; added in v579
kjt_get_sector_read_addr      equ os_start + $103  ; added in v588
kjt_get_key_buffer            equ os_start + $106  ; added in v591
kjt_get_colours               equ os_start + $109  ; added in v593
kjt_set_colours               equ os_start + $10c  ; added in v593
kjt_patch_font                equ os_start + $10f  ; added in v595
kjt_get_fs_vars_location      equ os_start + $112  ; added in v599
kjt_continue_file_read        equ os_start + $115  ; added in v599
kjt_set_load_address          equ os_start + $118  ; added in v599
kjt_write_baddr               equ os_start + $11b  ; added in v603
kjt_parse_path                equ os_start + $11e  ; added in v607
kjt_ascii_to_hex32            equ os_start + $121  ; added in v608

;------------------------------------------------------------------------------
; FLOS system equates
;------------------------------------------------------------------------------
new_bootcode_location         equ $200            ; bootcode 6.10+
new_bootcode_length           equ $DC0
new_rom_stack                 equ $FFF
keymaps                       equ $200            ; "under" the video registers (to $37f)
host_device_hardware_info     equ $380            ; "under" the video registers (to $3ff)
volume_mount_list             equ $400            ; "under" the video registers (to $47f)
max_envars                    equ 16
env_var_list                  equ $480            ; "under" the video registers (to $4ff)
colours_mirror                equ $500            ; "under" the video registers (to $523)
sector_buffer                 equ $800
irq_jp_inst                   equ $a00
irq_vector                    equ $a01            ; to $a02
nmi_jp_inst                   equ $a03
nmi_vector                    equ $a04            ; to $a05
scratch_pad                   equ $a08            ; general work RAM (WARNING: MAY APPROACH STACK)
stack                         equ $aff            ; max stack height = 250 byes
OS_variables                  equ $b00            ; max length = 256 bytes
OS_charmap                    equ $c00            ; 25 x 40 chars
master_commandstring          equ $fe8            ; extends to $100F (IE: overwrites OS header)
OS_location                   equ $1000

