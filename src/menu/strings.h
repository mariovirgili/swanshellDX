/**
 * Copyright (c) 2024 Adrian Siekierka
 *
 * swanshell is free software: you can redistribute it and/or modify it under
 * the terms of the GNU General Public License as published by the Free
 * Software Foundation, either version 3 of the License, or (at your option)
 * any later version.
 *
 * swanshell is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 * FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License for
 * more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with swanshell. If not, see <https://www.gnu.org/licenses/>.
 */

#ifndef _STRINGS_H_
#define _STRINGS_H_

#define DEFINE_STRING_LOCAL(name, value) static const char __far name[] = value
#ifdef STRINGS_H_IMPLEMENTATION
#define DEFINE_STRING(name, value) const char __far name[] = value
#else
#define DEFINE_STRING(name, value) extern const char __far name[]
#endif

DEFINE_STRING(s_color, "#%03x");
DEFINE_STRING(s_percent, "%d%%");
DEFINE_STRING(s_hex_byte, "%02x");

DEFINE_STRING(s_path_sep, "/");
DEFINE_STRING(s_comma, ",");
DEFINE_STRING(s_dot, ".");
DEFINE_STRING(s_nileswan_dir_name, "NILESWAN");
DEFINE_STRING(s_media_dir_name, "media");
DEFINE_STRING(s_dotdot, "..");

DEFINE_STRING(s_file_ext_bfb, ".bfb");
DEFINE_STRING(s_file_ext_bmp, ".bmp");
DEFINE_STRING(s_file_ext_icn, ".icn");
DEFINE_STRING(s_thumb_bmp, "thumb.bmp");
DEFINE_STRING(s_file_ext_bin, ".bin");
DEFINE_STRING(s_file_ext_com, ".com");
DEFINE_STRING(s_file_ext_fr, ".fr");
DEFINE_STRING(s_file_ext_fx, ".fx");
DEFINE_STRING(s_file_ext_gg, ".gg");
DEFINE_STRING(s_file_ext_htm, ".htm");
DEFINE_STRING(s_file_ext_html, ".html");
DEFINE_STRING(s_file_ext_il, ".il");
DEFINE_STRING(s_file_ext_pc2, ".pc2");
DEFINE_STRING(s_file_ext_raw, ".raw");
DEFINE_STRING(s_file_ext_rom, ".rom");
DEFINE_STRING(s_file_ext_uxn, ".uxn");
DEFINE_STRING(s_file_ext_gb, ".gb");
DEFINE_STRING(s_file_ext_gbc, ".gbc");
DEFINE_STRING(s_file_ext_sf, ".sf");
DEFINE_STRING(s_file_ext_sna, ".sna");
DEFINE_STRING(s_file_ext_z80, ".z80");
DEFINE_STRING(s_file_ext_tap, ".tap");
DEFINE_STRING(s_file_ext_sg, ".sg");
DEFINE_STRING(s_file_ext_col, ".col");
DEFINE_STRING(s_file_ext_mx1, ".mx1");
DEFINE_STRING(s_file_ext_sms, ".sms");
DEFINE_STRING(s_file_ext_txt, ".txt");
DEFINE_STRING(s_file_ext_vgm, ".vgm");
DEFINE_STRING(s_file_ext_vgz, ".vgz");
DEFINE_STRING(s_file_ext_wav, ".wav");
DEFINE_STRING(s_file_ext_ws, ".ws");
DEFINE_STRING(s_file_ext_ips, ".ips");
DEFINE_STRING(s_file_ext_bps, ".bps");
DEFINE_STRING(s_file_ext_wsc, ".wsc");
DEFINE_STRING(s_file_ext_wsr, ".wsr");
DEFINE_STRING(s_file_ext_zip, ".zip");

// Follow ares convention on save filenames.
DEFINE_STRING(s_file_ext_sram, ".ram");
DEFINE_STRING(s_file_ext_eeprom, ".eeprom");
DEFINE_STRING(s_file_ext_flash, ".flash");
DEFINE_STRING(s_file_ext_rtc, ".rtc");
// the emulator plugins: a game's save and its savestate
DEFINE_STRING(s_file_ext_sav, ".sav");
DEFINE_STRING(s_file_ext_state, ".st0");
// the plugins' menu settings for one game (the plugin's are in /NILESWAN)
DEFINE_STRING(s_file_ext_cfg, ".cfg");
// the plugins' list of a game's translated code blocks (ggswan main.c dyn_save)
DEFINE_STRING(s_file_ext_dyn, ".dyn");

DEFINE_STRING(s_path_save_ini, "/NILESWAN/SAVE.INI");
// the last file opened from the file browser, its whole path ("Last
// directory": the browser opens there with the cursor on it)
DEFINE_STRING(s_path_last_file, "/NILESWAN/LASTFILE.TXT");
DEFINE_STRING(s_path_config_ini, "/NILESWAN/CONFIG.INI");
DEFINE_STRING(s_path_wallpaper_bmp, "/NILESWAN/WALLPAPER.BMP");
DEFINE_STRING(s_path_wallpapers_dir, "/NILESWAN/WALLPAPERS");
DEFINE_STRING(s_path_icons_dir, "/NILESWAN/ICONS");
DEFINE_STRING(s_path_images_dir, "/NILESWAN/IMAGES");
DEFINE_STRING(s_title_nileswan, "NileSwan");
DEFINE_STRING(s_images_indicator_tpl, "IMG %u");
DEFINE_STRING(s_images_indicator_short_tpl, "IMG%u");
DEFINE_STRING(s_title_right_reserve, "MMMMM");
DEFINE_STRING(s_file_index_name, "SWANSHELL.IDX");
DEFINE_STRING(s_path_favorites_txt, "/NILESWAN/FAVORITE.TXT");
DEFINE_STRING(s_path_recent_txt, "/NILESWAN/RECENT.TXT");
DEFINE_STRING(s_path_pinned_txt, "/NILESWAN/PINNED.TXT");
DEFINE_STRING(s_path_stats_txt, "/NILESWAN/STATS.TXT");
DEFINE_STRING(s_path_saves_dir, "/NILESWAN/SAVES");
DEFINE_STRING(s_path_list_tmp, "/NILESWAN/LIST.TMP");
DEFINE_STRING(s_rom_info_pcv2, "PCv2");
DEFINE_STRING(s_stats_count_tpl, "%ux");
DEFINE_STRING(s_rom_info_mb_tpl, "%u MB");
DEFINE_STRING(s_rom_info_kb_tpl, "%u KB");
DEFINE_STRING(s_rom_info_sram_tpl, "SRAM %u KB");
DEFINE_STRING(s_rom_info_eeprom_kb_tpl, "EEPROM %u KB");
DEFINE_STRING(s_rom_info_eeprom_b_tpl, "EEPROM %u B");
DEFINE_STRING(s_zx_info_48k, "48K");
DEFINE_STRING(s_zx_info_16k, "16K");
DEFINE_STRING(s_zx_info_128k, "128K");
DEFINE_STRING(s_zx_info_plus2, "+2");
DEFINE_STRING(s_zx_info_plus2a, "+2A");
DEFINE_STRING(s_zx_info_plus3, "+3");
DEFINE_STRING(s_zx_info_pentagon, "PENTAGON");
DEFINE_STRING(s_zx_info_other, "OTHER MACHINE");
DEFINE_STRING(s_zx_info_not_yet, "NOT YET");
DEFINE_STRING(s_zx_info_rom_loader, "ROM LOADER");
DEFINE_STRING(s_zx_info_custom_loader, "OWN LOADER");
DEFINE_STRING(s_zx_info_blocks_tpl, "%u BLOCKS");

DEFINE_STRING(s_path_plugin_uxn, "/NILESWAN/PLUG_UXN.BIN");
DEFINE_STRING(s_path_plugin_gg, "/NILESWAN/PLUG_GG.BIN");
DEFINE_STRING(s_path_plugin_sms, "/NILESWAN/PLUG_SMS.BIN");
DEFINE_STRING(s_path_plugin_sg, "/NILESWAN/PLUG_SG.BIN");
DEFINE_STRING(s_path_plugin_gb, "/NILESWAN/PLUG_GB.BIN");
DEFINE_STRING(s_path_plugin_gbc, "/NILESWAN/PLUG_GBC.BIN");
DEFINE_STRING(s_path_plugin_sf, "/NILESWAN/PLUG_SF.BIN");
DEFINE_STRING(s_path_plugin_cv, "/NILESWAN/PLUG_CV.BIN");
DEFINE_STRING(s_path_plugin_msx, "/NILESWAN/PLUG_MSX.BIN");
DEFINE_STRING(s_path_plugin_zx, "/NILESWAN/PLUG_ZX.BIN");

DEFINE_STRING(s_error_unknown, "Error %d");

DEFINE_STRING(s_milliseconds_tpl, "%d ms");

DEFINE_STRING(s_path_fbin, "/NILESWAN/fbin");
DEFINE_STRING(s_path_athenabios_compatible, "/NILESWAN/BIOSATHC.RAW");
DEFINE_STRING(s_path_athenabios_native, "/NILESWAN/BIOSATHN.RAW");
DEFINE_STRING(s_path_athenaos_fx, "/NILESWAN/ATHENAFX.RAW");
DEFINE_STRING(s_bios, "bios");
DEFINE_STRING(s_freya, "freya");
DEFINE_STRING(s_athenabios_tpl, "AthenaBIOS (%s)");
DEFINE_STRING(s_freyabios_tpl, "FreyaBIOS %c.%c.%s");
DEFINE_STRING(s_freyaos_tpl, "FreyaOS %c.%c.%s");

DEFINE_STRING(s_path_font8, "/NILESWAN/FONT8/DEFAULT.SFF");
DEFINE_STRING(s_path_font8v, "/NILESWAN/FONT8/VDEFAULT.SFF");
DEFINE_STRING(s_path_font16, "/NILESWAN/FONT16/DEFAULT.SFF");
DEFINE_STRING(s_path_font16v, "/NILESWAN/FONT16/VDEFAULT.SFF");
DEFINE_STRING(s_path_font16hans, "/NILESWAN/FONT16/ZH_HANS/DEFAULT.SFF");
DEFINE_STRING(s_path_font16hansv, "/NILESWAN/FONT16/ZH_HANS/VDEFAULT.SFF");
DEFINE_STRING(s_path_tbl_shiftjis, "/NILESWAN/UNICODE/SHIFTJIS.TBL");

DEFINE_STRING(s_save_ini_start, "[Save]\n");
DEFINE_STRING(s_save_ini_id, "ID");
DEFINE_STRING(s_save_ini_sram, "SRAM");
DEFINE_STRING(s_save_ini_eeprom, "EEPROM");
DEFINE_STRING(s_save_ini_flash, "Flash");
DEFINE_STRING(s_save_ini_path, "Path");
DEFINE_STRING(s_save_ini_freya_ram0, "FreyaRam0");
DEFINE_STRING(s_save_ini_entry, "%s=%ld|%s%s\n");
DEFINE_STRING(s_save_ini_id_entry, "ID=%ld\n");
DEFINE_STRING(s_save_ini_path_entry, "Path=%s\n");
DEFINE_STRING(s_save_ini_freya_ram0_entry, "FreyaRam0=%s\n");

DEFINE_STRING(s_my_board_revision, "rev. %d%c");
DEFINE_STRING(s_my_firmware_version, "%d.%d.%d (%02x%02x%02x%02x)");
DEFINE_STRING(s_my_mcu_protocol_version, "%d.%d");

DEFINE_STRING(s_key_x1, "X1");
DEFINE_STRING(s_key_x2, "X2");
DEFINE_STRING(s_key_x3, "X3");
DEFINE_STRING(s_key_x4, "X4");
DEFINE_STRING(s_key_y1, "Y1");
DEFINE_STRING(s_key_y2, "Y2");
DEFINE_STRING(s_key_y3, "Y3");
DEFINE_STRING(s_key_y4, "Y4");
DEFINE_STRING(s_key_b, "B");
DEFINE_STRING(s_key_a, "A");
DEFINE_STRING(s_key_start, "Start");
DEFINE_STRING(s_key_sound, "Sound");

DEFINE_STRING(s_key_x, "X");
DEFINE_STRING(s_key_y, "Y");

DEFINE_STRING(s_key_pcv2_view, "View");
DEFINE_STRING(s_key_pcv2_clear, "Clear");
DEFINE_STRING(s_key_pcv2_circle, "Circle");
DEFINE_STRING(s_key_pcv2_pass, "Pass");
DEFINE_STRING(s_key_pcv2_esc, "Esc");

#endif /* _STRINGS_H_ */
