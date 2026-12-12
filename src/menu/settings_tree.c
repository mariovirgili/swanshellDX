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

#include <stdio.h>
#include <string.h>
#include <ws/display.h>
#include <ws/system.h>

#include "cart/status.h"
#include "lang_gen.h"
#include "main.h"
#include "menu_music.h"
#include "settings.h"
#include "lang.h"
#include "strings.h"
#include "ui/bitmap.h"
#include "ui/ui.h"
#include "ui/ui_about.h"
#include "ui/ui_accel.h"
#include "ui/ui_keytest.h"
#include "ui/ui_dialog.h"
#include "ui/ui_popup_dialog.h"
#include "ui/ui_rtc_clock.h"
#include "ui/ui_wallpaper.h"
#include "ui/ui_icons.h"

DEFINE_STRING_LOCAL(s_file_show_hidden_key, "FileShowHidden");
DEFINE_STRING_LOCAL(s_file_show_save_key, "FileShowSave");
DEFINE_STRING_LOCAL(s_file_sort_order_key, "FileSortOrder");
DEFINE_STRING_LOCAL(s_file_initial_path_key, "FileInitialPath");
DEFINE_STRING_LOCAL(s_file_view_key, "FileView");
DEFINE_STRING_LOCAL(s_file_show_ext_key, "FileShowExt");
DEFINE_STRING_LOCAL(s_theme_favorites_key, "ThemeFavorites");
DEFINE_STRING_LOCAL(s_theme_favorites_top_key, "ThemeFavoritesOnTop");
DEFINE_STRING_LOCAL(s_file_scroll_speed_key, "FileScrollSpeed");
DEFINE_STRING_LOCAL(s_file_vgm_play_mode_key, "FileVgmPlayMode");
DEFINE_STRING_LOCAL(s_file_images_preview_key, "FileImagesPreview");
DEFINE_STRING_LOCAL(s_file_hide_icons_key, "FileHideIcons");
DEFINE_STRING_LOCAL(s_file_hide_nileswan_key, "FileHideNileswan");
DEFINE_STRING_LOCAL(s_save_backups_key, "SaveBackups");
DEFINE_STRING_LOCAL(s_save_ask_backup_key, "SaveAskBackup");
DEFINE_STRING_LOCAL(s_save_manage_key, "SaveManage");
DEFINE_STRING_LOCAL(s_program_fast_sram_key, "ProgFastSRAM");
DEFINE_STRING_LOCAL(s_program_verify_saves_key, "ProgVerifySave");
DEFINE_STRING_LOCAL(s_program_fx_bios_key, "ProgFxCmptBios");
DEFINE_STRING_LOCAL(s_program_keypad_reset_key, "ProgStartY1Menu");
DEFINE_STRING_LOCAL(s_cart_mcu_spi_speed_key, "CartMcuSpiSpeed");
DEFINE_STRING_LOCAL(s_display_orientation_key, "DispOrient");
DEFINE_STRING_LOCAL(s_language, "Language");
DEFINE_STRING_LOCAL(s_theme_accent_color_key, "ThemeAccentColor");
DEFINE_STRING_LOCAL(s_theme_dark_mode_key, "ThemeDarkMode");
DEFINE_STRING_LOCAL(s_text_reader_font_key, "TextReaderFont");
DEFINE_STRING_LOCAL(s_scroll_long_names_key, "ThemeScrollLongNames");
DEFINE_STRING_LOCAL(s_theme_menu_music_key, "ThemeMenuMusic");
DEFINE_STRING_LOCAL(s_theme_menu_music_volume_key, "ThemeMenuMusicVol");
DEFINE_STRING_LOCAL(s_percent_tpl, "%d%%");
DEFINE_STRING_LOCAL(s_joy_repeat_first, "JoyRepeatFirst");
DEFINE_STRING_LOCAL(s_joy_repeat_next, "JoyRepeatNext");

settings_t settings;

static const setting_category_t __far settings_system;
static const setting_category_t __far settings_interface;

static const setting_t __far setting_file_show_hidden = {
    s_file_show_hidden_key,
    LK_SETTINGS_FILE_SHOW_HIDDEN_KEY,
    LK_SETTINGS_FILE_SHOW_HIDDEN_HELP,
    SETTING_TYPE_FLAG,
    0,
    .flag = {
        &settings.file_flags,
        SETTING_FILE_SHOW_HIDDEN_SHIFT,
        LK_NO, LK_YES
    }
};

static const setting_t __far setting_file_show_saves = {
    s_file_show_save_key,
    LK_SETTINGS_FILE_SHOW_SAVES_KEY,
    LK_SETTINGS_FILE_SHOW_SAVES_HELP,
    SETTING_TYPE_FLAG,
    0,
    .flag = {
        &settings.file_flags,
        SETTING_FILE_SHOW_SAVES_SHIFT,
        LK_NO, LK_YES
    }
};

static const setting_t __far setting_file_hide_icons = {
    s_file_hide_icons_key,
    LK_SETTINGS_FILE_HIDE_ICONS_KEY,
    LK_SETTINGS_FILE_HIDE_ICONS_HELP,
    SETTING_TYPE_FLAG,
    0,
    .flag = {
        &settings.file_flags,
        SETTING_FILE_HIDE_ICONS_SHIFT,
        LK_NO, LK_YES
    }
};

static const uint16_t __wf_rom settings_file_sort_order_name_table[] = {
    LK_SETTINGS_FILE_SORT_FILESYSTEM,
    LK_SETTINGS_FILE_SORT_NAME_ASC,
    LK_SETTINGS_FILE_SORT_NAME_DESC,
    LK_SETTINGS_FILE_SORT_DATE_ASC,
    LK_SETTINGS_FILE_SORT_DATE_DESC,
    LK_SETTINGS_FILE_SORT_SIZE_ASC,
    LK_SETTINGS_FILE_SORT_SIZE_DESC
};

static void settings_file_sort_order_name(uint16_t value, char *buf, int buf_len) {
    strncpy(buf, lang_keys[settings_file_sort_order_name_table[value % 7]], buf_len);
}

static const setting_t __far setting_file_sort_order = {
    s_file_sort_order_key,
    LK_SETTINGS_FILE_SORT_KEY,
    LK_SETTINGS_FILE_SORT_HELP,
    SETTING_TYPE_CHOICE_BYTE,
    0,
    NULL,
    .choice = {
        &settings.file_sort,
        0, 6,
        NULL,
        settings_file_sort_order_name
    }
};

static const setting_t __far setting_file_initial_path = {
    s_file_initial_path_key,
    LK_SETTINGS_FILE_OPEN_DIRECTORY_KEY,
    LK_SETTINGS_FILE_OPEN_DIRECTORY_HELP,
    SETTING_TYPE_FLAG,
    0,
    .flag = {
        &settings.file_flags,
        SETTING_FILE_OPEN_LAST_DIRECTORY_SHIFT,
        LK_SETTINGS_FILE_OPEN_ROOT_DIRECTORY, LK_SETTINGS_FILE_OPEN_LAST_DIRECTORY
    }
};

static const uint16_t __wf_rom settings_file_view_name_table[] = {
    LK_SETTINGS_FILE_VIEW_LARGE,
    LK_SETTINGS_FILE_VIEW_SMALL
};

static void settings_file_view_name(uint16_t value, char *buf, int buf_len) {
    strncpy(buf, lang_keys[settings_file_view_name_table[value & 1]], buf_len);
}

static const setting_t __far setting_file_view = {
    s_file_view_key,
    LK_SETTINGS_FILE_VIEW_KEY,
    LK_SETTINGS_FILE_VIEW_HELP,
    SETTING_TYPE_CHOICE_BYTE,
    0,
    NULL,
    .choice = {
        &settings.file_view,
        0, 1,
        NULL,
        settings_file_view_name
    }
};

static const uint16_t __wf_rom settings_file_show_ext_name_table[] = {
    LK_SETTINGS_FILE_SHOW_EXT_ALL,
    LK_SETTINGS_FILE_SHOW_EXT_EXCEPT_ROMS,
    LK_SETTINGS_FILE_SHOW_EXT_NONE
};

static void settings_file_show_ext_name(uint16_t value, char *buf, int buf_len) {
    if (value > SETTING_FILE_SHOW_EXT_NONE) value = SETTING_FILE_SHOW_EXT_ALL;
    strncpy(buf, lang_keys[settings_file_show_ext_name_table[value]], buf_len);
}

static const setting_t __far setting_file_show_ext = {
    s_file_show_ext_key,
    LK_SETTINGS_FILE_SHOW_EXT_KEY,
    LK_SETTINGS_FILE_SHOW_EXT_HELP,
    SETTING_TYPE_CHOICE_BYTE,
    0,
    NULL,
    .choice = {
        &settings.file_show_ext,
        SETTING_FILE_SHOW_EXT_ALL, SETTING_FILE_SHOW_EXT_NONE,
        NULL,
        settings_file_show_ext_name
    }
};

static const setting_t __far setting_scroll_long_names = {
    s_scroll_long_names_key,
    LK_SETTINGS_SCROLL_LONG_NAMES_KEY,
    LK_SETTINGS_SCROLL_LONG_NAMES_HELP,
    SETTING_TYPE_FLAG,
    0,
    NULL,
    .flag = {
        &settings.accent_color_high,
        SETTING_THEME_SCROLL_LONG_NAMES_SHIFT,
        LK_NO,
        LK_YES
    }
};

static const uint16_t __wf_rom settings_scroll_speed_name_table[] = {
    LK_SETTINGS_SCROLL_SPEED_NORMAL,
    LK_SETTINGS_SCROLL_SPEED_FAST
};

static void settings_scroll_speed_name(uint16_t value, char *buf, int buf_len) {
    if (value > SETTING_SCROLL_SPEED_FAST) value = SETTING_SCROLL_SPEED_NORMAL;
    strncpy(buf, lang_keys[settings_scroll_speed_name_table[value]], buf_len);
}

static const setting_t __far setting_scroll_speed = {
    s_file_scroll_speed_key,
    LK_SETTINGS_SCROLL_SPEED_KEY,
    LK_SETTINGS_SCROLL_SPEED_HELP,
    SETTING_TYPE_CHOICE_BYTE,
    0,
    NULL,
    .choice = {
        &settings.scroll_speed,
        SETTING_SCROLL_SPEED_NORMAL, SETTING_SCROLL_SPEED_FAST,
        NULL,
        settings_scroll_speed_name
    }
};

static const uint16_t __wf_rom settings_vgm_play_mode_name_table[] = {
    LK_SETTINGS_VGM_PLAY_NEXT,
    LK_SETTINGS_VGM_PLAY_SHUFFLE,
    LK_SETTINGS_VGM_PLAY_REPEAT
};

static void settings_vgm_play_mode_name(uint16_t value, char *buf, int buf_len) {
    if (value > SETTING_VGM_PLAY_REPEAT) value = SETTING_VGM_PLAY_NEXT;
    strncpy(buf, lang_keys[settings_vgm_play_mode_name_table[value]], buf_len);
}

static const setting_t __far setting_vgm_play_mode = {
    s_file_vgm_play_mode_key,
    LK_SETTINGS_VGM_PLAY_MODE_KEY,
    LK_SETTINGS_VGM_PLAY_MODE_HELP,
    SETTING_TYPE_CHOICE_BYTE,
    0,
    NULL,
    .choice = {
        &settings.vgm_play_mode,
        SETTING_VGM_PLAY_NEXT, SETTING_VGM_PLAY_REPEAT,
        NULL,
        settings_vgm_play_mode_name
    }
};

#ifdef CONFIG_ENABLE_WALLPAPER
static const uint16_t __wf_rom settings_images_preview_name_table[] = {
    LK_SETTINGS_IMAGES_PREVIEW_OFF,
    LK_SETTINGS_IMAGES_PREVIEW_BACKGROUND,
    LK_SETTINGS_IMAGES_PREVIEW_THUMBNAIL
};

static void settings_images_preview_name(uint16_t value, char *buf, int buf_len) {
    if (value > SETTING_IMAGES_PREVIEW_THUMBNAIL) value = SETTING_IMAGES_PREVIEW_OFF;
    strncpy(buf, lang_keys[settings_images_preview_name_table[value]], buf_len);
}

// (the key is the one of the former Yes/No setting: 1 stays "Background")
static const setting_t __far setting_images_preview = {
    s_file_images_preview_key,
    LK_SETTINGS_IMAGES_PREVIEW_KEY,
    LK_SETTINGS_IMAGES_PREVIEW_HELP,
    SETTING_TYPE_CHOICE_BYTE,
    SETTING_FLAG_COLOR_ONLY,
    NULL,
    .choice = {
        &settings.images_preview,
        SETTING_IMAGES_PREVIEW_OFF, SETTING_IMAGES_PREVIEW_THUMBNAIL,
        NULL,
        settings_images_preview_name
    }
};
#endif

static const setting_category_t __far settings_file = {
    LK_SETTINGS_FILE_KEY,
    0,
    &settings_interface,
#ifdef CONFIG_ENABLE_WALLPAPER
    11,
#else
    10,
#endif
    {
        &setting_file_view,
        &setting_file_show_ext,
        &setting_file_sort_order,
        &setting_file_initial_path,
        &setting_scroll_long_names,
        &setting_scroll_speed,
        &setting_vgm_play_mode,
#ifdef CONFIG_ENABLE_WALLPAPER
        &setting_images_preview,
#endif
        &setting_file_show_saves,
        &setting_file_show_hidden,
        &setting_file_hide_icons
    }
};

static const setting_t __far setting_file = {
    NULL,
    LK_SETTINGS_FILE_KEY,
    LK_SETTINGS_FILE_HELP,
    SETTING_TYPE_CATEGORY,
    0,
    NULL,
    .category = { &settings_file }
};

static const uint16_t __wf_rom settings_display_orientation_table[] = {
    LK_SETTINGS_DISPLAY_ORIENTATION_AUTO,
    LK_SETTINGS_DISPLAY_ORIENTATION_HORIZONTAL,
    LK_SETTINGS_DISPLAY_ORIENTATION_VERTICAL
};

static void settings_display_orientation_name(uint16_t value, char *buf, int buf_len) {
    strncpy(buf, lang_keys[settings_display_orientation_table[value]], buf_len);
}

static void settings_display_orientation_on_change(const struct setting __far *set) {
    if (settings.display_orientation > SETTING_DISPLAY_ORIENTATION_AUTO) {
        bitmap_set_screen_rotation(settings.display_orientation == SETTING_DISPLAY_ORIENTATION_VERTICAL);
    }
    cart_status_set_orientation_auto(settings.display_orientation == SETTING_DISPLAY_ORIENTATION_AUTO);
}

static const setting_t __far setting_display_orientation = {
    s_display_orientation_key,
    LK_SETTINGS_DISPLAY_ORIENTATION,
    LK_SETTINGS_DISPLAY_ORIENTATION_HELP,
    SETTING_TYPE_CHOICE_BYTE,
    SETTING_FLAG_CHOICE_LIST,
    settings_display_orientation_on_change,
    .choice = {
        &settings.display_orientation,
        0, 2,
        NULL,
        settings_display_orientation_name
    }
};

#define LANGUAGE_COUNT 8

static const uint16_t __wf_rom settings_language_name_table[] = {
    LK_LANG_EN,
    LK_LANG_PL,
    LK_LANG_DE,
    LK_LANG_FR,
    LK_LANG_ES,
    LK_LANG_ZH_HANS,
    LK_LANG_JA,
    LK_LANG_IT
};

static const void __far* __far settings_language_table[] = {
    lang_keys_en,
    lang_keys_pl,
    lang_keys_de,
    lang_keys_fr,
    lang_keys_es,
    lang_keys_zh_Hans,
    lang_keys_ja,
    lang_keys_it
};

void settings_language_update(void) {
    lang_keys = settings_language_table[settings.language];
}

static void settings_language_on_change(const struct setting __far *set) {
    settings_language_update();
}

static void settings_language_name(uint16_t value, char *buf, int buf_len) {
    strncpy(buf, lang_keys[settings_language_name_table[value % LANGUAGE_COUNT]], buf_len);
}

const setting_t __far setting_language = {
    s_language,
    LK_SETTINGS_LANGUAGE_KEY,
    LK_SETTINGS_LANGUAGE_HELP,
    SETTING_TYPE_CHOICE_BYTE,
    SETTING_FLAG_CHOICE_LIST,
    settings_language_on_change,
    .choice = {
        &settings.language,
        0, LANGUAGE_COUNT - 1,
        NULL,
        settings_language_name
    }
};

static const setting_t __far setting_program_fast_sram = {
    s_program_fast_sram_key,
    LK_SETTINGS_PROG_SRAM_OVERCLOCK,
    LK_SETTINGS_PROG_SRAM_OVERCLOCK_HELP,
    SETTING_TYPE_FLAG,
    0,
    .flag = {
        &settings.prog.flags,
        SETTING_PROG_FLAG_SRAM_OVERCLOCK_SHIFT,
        LK_NO, LK_YES
    }
};

static const setting_t __far setting_program_verify_saves = {
    s_program_verify_saves_key,
    LK_SETTINGS_PROG_VERIFY_SAVES,
    LK_SETTINGS_PROG_VERIFY_SAVES_HELP,
    SETTING_TYPE_FLAG,
    0,
    .flag = {
        &settings.file_flags,
        SETTING_FILE_VERIFY_SAVES_SHIFT,
        LK_NO, LK_YES
    }
};

static const setting_t __far setting_program_fx_bios = {
    s_program_fx_bios_key,
    LK_SETTINGS_PROG_FX_BIOS,
    LK_SETTINGS_PROG_FX_BIOS_HELP,
    SETTING_TYPE_FLAG,
    0,
    .flag = {
        &settings.prog.flags,
        SETTING_PROG_FLAG_FX_COMPATIBLE_BIOS_SHIFT,
        LK_ATHENABIOS_SUFFIX_NATIVE, LK_ATHENABIOS_SUFFIX_COMPATIBLE
    }
};

// SwanShellDX: START + Y1 in a game back to the menu
static const setting_t __far setting_program_keypad_reset = {
    s_program_keypad_reset_key,
    LK_SETTINGS_PROG_KEYPAD_RESET,
    LK_SETTINGS_PROG_KEYPAD_RESET_HELP,
    SETTING_TYPE_FLAG,
    0,
    .flag = {
        &settings.prog.flags,
        SETTING_PROG_FLAG_KEYPAD_RESET_SHIFT,
        LK_NO, LK_YES
    }
};

static const uint16_t __wf_rom settings_spi_speed_table[] = {
    LK_SETTINGS_CART_MCU_SPI_SPEED_384KHZ,
    LK_SETTINGS_CART_MCU_SPI_SPEED_6MHZ,
    LK_SETTINGS_CART_MCU_SPI_SPEED_24MHZ
};

static void settings_spi_speed_name(uint16_t value, char *buf, int buf_len) {
    strncpy(buf, lang_keys[settings_spi_speed_table[value]], buf_len);
}

static const setting_t __far setting_cart_mcu_spi_speed = {
    s_cart_mcu_spi_speed_key,
    LK_SETTINGS_CART_MCU_SPI_SPEED,
    LK_SETTINGS_CART_MCU_SPI_SPEED_HELP,
    SETTING_TYPE_CHOICE_BYTE,
    0,
    .choice = {
        &settings.mcu_spi_speed,
        0, SETTING_MCU_SPI_SPEED_COUNT - 1,
        NULL,
        settings_spi_speed_name
    }
};

static void setting_cart_set_rtc_time_action(const struct setting __far *set) {
    bitmap_set_screen_force_horizontal(true);
    int16_t result = ui_rtc_clock();
    bitmap_set_screen_force_horizontal(false);
    ui_layout_bars();
    ui_dialog_error_check(result, lang_keys[LK_SETTINGS_CART_SET_RTC_TIME], 0);
}

static const setting_t __far setting_cart_set_rtc_time = {
    NULL,
    LK_SETTINGS_CART_SET_RTC_TIME,
    LK_SETTINGS_CART_SET_RTC_TIME_HELP,
    SETTING_TYPE_ACTION,
    0,
    setting_cart_set_rtc_time_action
};

void setting_factory_reset_action(const struct setting __far *set) {
    ui_popup_dialog_config_t dlg = {0};

    ui_layout_bars_pattern();

    dlg.title = lang_keys[LK_SETTINGS_FACTORY_RESET];
    dlg.description = lang_keys[LK_SETTINGS_FACTORY_RESET_WARNING];
    dlg.buttons[0] = LK_YES;
    dlg.buttons[1] = LK_NO;

    ui_popup_dialog_draw(&dlg);
    ui_show();

    if (ui_popup_dialog_action(&dlg, 1) == 0) {
        factory_reset();
    }
}

static const setting_t __far setting_factory_reset = {
    NULL,
    LK_SETTINGS_FACTORY_RESET,
    LK_SETTINGS_FACTORY_RESET_HELP,
    SETTING_TYPE_ACTION,
    0,
    setting_factory_reset_action
};

// SwanShellDX: the accelerometer's live values
static void setting_accel_action(const struct setting __far *set) {
    ui_accel();
    ui_layout_bars();
}

static const setting_t __far setting_accel = {
    NULL,
    LK_SETTINGS_SYS_INFO_ACCELEROMETER,
    LK_SETTINGS_SYS_INFO_ACCELEROMETER_HELP,
    SETTING_TYPE_ACTION,
    SETTING_FLAG_ACTION_NO_ARROW,
    setting_accel_action
};

// SwanShellDX: the keys test
static void setting_keytest_action(const struct setting __far *set) {
    ui_keytest();
    ui_layout_bars();
}

static const setting_t __far setting_keytest = {
    NULL,
    LK_SETTINGS_DIAG_KEYS,
    LK_SETTINGS_DIAG_KEYS_HELP,
    SETTING_TYPE_ACTION,
    SETTING_FLAG_ACTION_NO_ARROW,
    setting_keytest_action
};

// SwanShellDX: Advanced > Hardware diagnostics (the tests of the console
// and the cartridge)
static const setting_category_t __far settings_sys_advanced;

static const setting_category_t __far settings_diag = {
    LK_SETTINGS_DIAG,
    0,
    &settings_sys_advanced,
    2,
    {
        &setting_keytest,
        &setting_accel
    }
};

static const setting_t __far setting_diag = {
    NULL,
    LK_SETTINGS_DIAG,
    LK_SETTINGS_DIAG_HELP,
    SETTING_TYPE_CATEGORY,
    0,
    NULL,
    .category = { &settings_diag }
};

static const setting_category_t __far settings_sys_advanced = {
    LK_SETTINGS_ADVANCED_KEY,
    0,
    &settings_system,
    6,
    {
        &setting_program_fast_sram,
        &setting_cart_mcu_spi_speed,
        &setting_program_fx_bios,
        &setting_program_keypad_reset,
        &setting_diag,
        &setting_factory_reset
    }
};

static const setting_t __far setting_sys_advanced = {
    NULL,
    LK_SETTINGS_ADVANCED_KEY,
    LK_SETTINGS_ADVANCED_HELP,
    SETTING_TYPE_CATEGORY,
    0,
    NULL,
    .category = { &settings_sys_advanced }
};

static const setting_t __far setting_file_hide_nileswan = {
    s_file_hide_nileswan_key,
    LK_SETTINGS_HIDE_NILESWAN_KEY,
    LK_SETTINGS_HIDE_NILESWAN_HELP,
    SETTING_TYPE_FLAG,
    0,
    .flag = {
        &settings.file_flags,
        SETTING_FILE_HIDE_NILESWAN_SHIFT,
        LK_NO, LK_YES
    }
};

static const uint16_t __wf_rom settings_save_backups_name_table[] = {
    LK_SETTINGS_SAVE_BACKUPS_OFF,
    LK_SETTINGS_SAVE_BACKUPS_1,
    LK_SETTINGS_SAVE_BACKUPS_3,
    LK_SETTINGS_SAVE_BACKUPS_5
};

static void settings_save_backups_name(uint16_t value, char *buf, int buf_len) {
    if (value > SETTING_SAVE_BACKUPS_5) value = SETTING_SAVE_BACKUPS_OFF;
    strncpy(buf, lang_keys[settings_save_backups_name_table[value]], buf_len);
}

static const setting_t __far setting_save_backups = {
    s_save_backups_key,
    LK_SETTINGS_SAVE_BACKUPS_KEY,
    LK_SETTINGS_SAVE_BACKUPS_HELP,
    SETTING_TYPE_CHOICE_BYTE,
    0,
    NULL,
    .choice = {
        &settings.save_backups,
        SETTING_SAVE_BACKUPS_OFF, SETTING_SAVE_BACKUPS_5,
        NULL,
        settings_save_backups_name
    }
};

static const setting_t __far setting_save_ask_backup = {
    s_save_ask_backup_key,
    LK_SETTINGS_SAVE_ASK_BACKUP_KEY,
    LK_SETTINGS_SAVE_ASK_BACKUP_HELP,
    SETTING_TYPE_FLAG,
    0,
    .flag = {
        &settings.save_flags,
        SETTING_SAVE_ASK_BACKUP_SHIFT,
        LK_NO, LK_YES
    }
};

// Off: no save data is loaded at launch and none is written back when the
// menu starts again (launch.c). For where the cartridge's save memory cannot
// be trusted: not the physical cartridge
static const setting_t __far setting_save_manage = {
    s_save_manage_key,
    LK_SETTINGS_SAVE_MANAGE_KEY,
    LK_SETTINGS_SAVE_MANAGE_HELP,
    SETTING_TYPE_FLAG,
    0,
    .flag = {
        &settings.save_flags,
        SETTING_SAVE_MANAGE_SHIFT,
        LK_NO, LK_YES
    }
};

static const setting_category_t __far settings_system = {
    LK_SETTINGS_SYSTEM_KEY,
    0,
    &settings_root,
    7,
    {
        &setting_save_manage,
        &setting_program_verify_saves,
        &setting_save_backups,
        &setting_save_ask_backup,
        &setting_file_hide_nileswan,
        &setting_cart_set_rtc_time,
        &setting_sys_advanced
    }
};

static const setting_t __far setting_system = {
    NULL,
    LK_SETTINGS_SYSTEM_KEY,
    LK_SETTINGS_SYSTEM_HELP,
    SETTING_TYPE_CATEGORY,
    0,
    NULL,
    .category = { &settings_system }
};

static void settings_theme_accent_color_on_change(const struct setting __far *set) {
    bool dark = settings.accent_color_high & SETTING_THEME_DARK_MODE;
    int shade = ui_rgb_to_shade(settings.accent_color);
    bool dark_titlebar_text = shade <= (dark ? 5 : 1);
    if (ws_system_is_color_active()) {
        WS_DISPLAY_COLOR_MEM(2)[2] = settings.accent_color;
        WS_DISPLAY_COLOR_MEM(2)[3] = dark_titlebar_text ? 0x000 : 0xFFF;
    }
    outportb(WS_SCR_PAL_2_PORT + 1, shade | (dark_titlebar_text ? 0x70 : 0x00));
}

static void settings_theme_dark_mode_on_change(const struct setting __far *set) {
    bool dark = settings.accent_color_high & SETTING_THEME_DARK_MODE;
    if (ws_system_is_color_active()) {
        if (!ui_has_wallpaper())
            WS_DISPLAY_COLOR_MEM(0)[0] = dark ? 0x000 : 0xFFF;
        WS_DISPLAY_COLOR_MEM(0)[2] = dark ? 0x000 : 0xFFF;
        WS_DISPLAY_COLOR_MEM(0)[3] = dark ? 0xFFF : 0x000;
        WS_DISPLAY_COLOR_MEM(1)[3] = dark ? 0x000 : 0xFFF;
        WS_DISPLAY_COLOR_MEM(1)[2] = dark ? 0xFFF : 0x000;
    }
    outportb(WS_SCR_PAL_0_PORT + 1, dark ? 0x07 : 0x70);
    outportb(WS_SCR_PAL_1_PORT + 1, dark ? 0x70 : 0x07);
    outportb(WS_SCR_PAL_2_PORT, dark ? 0x07 : 0x70);
    settings_theme_accent_color_on_change(set);
}

static const setting_t __far setting_theme_dark_mode = {
    s_theme_dark_mode_key,
    LK_SETTINGS_THEME_DARK_MODE,
    LK_SETTINGS_THEME_DARK_MODE_HELP,
    SETTING_TYPE_FLAG,
    0,
    settings_theme_dark_mode_on_change,
    .flag = {
        &settings.accent_color_high,
        SETTING_THEME_DARK_MODE_SHIFT,
        LK_SETTINGS_THEME_LIGHT, LK_SETTINGS_THEME_DARK
    }
};

static const setting_t __far setting_theme_accent_color = {
    s_theme_accent_color_key,
    LK_SETTINGS_THEME_ACCENT_COLOR,
    LK_SETTINGS_THEME_ACCENT_COLOR_HELP,
    SETTING_TYPE_COLOR,
    0,
    settings_theme_accent_color_on_change,
    .color = { &settings.accent_color }
};

static const setting_t __far setting_txtview_font_size = {
    s_text_reader_font_key,
    LK_SETTINGS_TEXT_READER_FONT_SIZE_KEY,
    LK_SETTINGS_TEXT_READER_FONT_SIZE_HELP,
    SETTING_TYPE_FLAG,
    0,
    NULL,
    .flag = {
        &settings.file_flags,
        SETTING_FILE_TEXT_READER_SMALL_SHIFT,
        LK_SETTINGS_FONT_SIZE_LARGE,
        LK_SETTINGS_FONT_SIZE_SMALL
    }
};

static void settings_theme_menu_music_on_change(const struct setting __far *set) {
    if (settings.file_flags & SETTING_FILE_MENU_MUSIC)
        menu_music_start();
    else
        menu_music_stop();
}

static const setting_t __far setting_theme_menu_music = {
    s_theme_menu_music_key,
    LK_SETTINGS_MENU_MUSIC_KEY,
    LK_SETTINGS_MENU_MUSIC_HELP,
    SETTING_TYPE_FLAG,
    0,
    settings_theme_menu_music_on_change,
    .flag = {
        &settings.file_flags,
        SETTING_FILE_MENU_MUSIC_SHIFT,
        LK_NO,
        LK_YES
    }
};

static void settings_theme_menu_music_volume_on_change(const struct setting __far *set) {
    menu_music_apply_volume();
}

static void settings_percent_name(uint16_t value, char *buf, int buf_len) {
    snprintf(buf, buf_len, s_percent_tpl, value * 10);
}

static const setting_t __far setting_theme_menu_music_volume = {
    s_theme_menu_music_volume_key,
    LK_SETTINGS_MENU_MUSIC_VOLUME_KEY,
    LK_SETTINGS_MENU_MUSIC_VOLUME_HELP,
    SETTING_TYPE_CHOICE_BYTE,
    SETTING_FLAG_CHOICE_LIST,
    settings_theme_menu_music_volume_on_change,
    .choice = {
        &settings.menu_music_volume,
        SETTING_MENU_MUSIC_VOLUME_MIN, SETTING_MENU_MUSIC_VOLUME_MAX,
        NULL,
        settings_percent_name
    }
};

#ifdef CONFIG_ENABLE_WALLPAPER
static void setting_theme_wallpaper_action(const struct setting __far *set) {
    ui_wallpaper_picker();
}

static const setting_t __far setting_theme_wallpaper = {
    NULL,
    LK_SETTINGS_WALLPAPER_KEY,
    LK_SETTINGS_WALLPAPER_HELP,
    SETTING_TYPE_ACTION,
    SETTING_FLAG_COLOR_ONLY,
    setting_theme_wallpaper_action
};
#endif

static void setting_theme_icons_action(const struct setting __far *set) {
    ui_icons_picker();
}

static const setting_t __far setting_theme_icons = {
    NULL,
    LK_SETTINGS_ICONS_KEY,
    LK_SETTINGS_ICONS_HELP,
    SETTING_TYPE_ACTION,
    0,
    setting_theme_icons_action
};

static const uint16_t __wf_rom settings_theme_favorites_name_table[] = {
    LK_SETTINGS_FAVORITES_FILE_LIST,
    LK_SETTINGS_FAVORITES_START_MENU,
    LK_SETTINGS_FAVORITES_OFF
};

static void settings_theme_favorites_name(uint16_t value, char *buf, int buf_len) {
    if (value > SETTING_FAVORITES_OFF) value = SETTING_FAVORITES_FILE_LIST;
    strncpy(buf, lang_keys[settings_theme_favorites_name_table[value]], buf_len);
}

static const setting_t __far setting_theme_favorites = {
    s_theme_favorites_key,
    LK_SETTINGS_FAVORITES_KEY,
    LK_SETTINGS_FAVORITES_HELP,
    SETTING_TYPE_CHOICE_BYTE,
    0,
    NULL,
    .choice = {
        &settings.favorites_mode,
        SETTING_FAVORITES_FILE_LIST, SETTING_FAVORITES_OFF,
        NULL,
        settings_theme_favorites_name
    }
};

static const setting_t __far setting_theme_favorites_top = {
    s_theme_favorites_top_key,
    LK_SETTINGS_FAVORITES_ON_TOP_KEY,
    LK_SETTINGS_FAVORITES_ON_TOP_HELP,
    SETTING_TYPE_FLAG,
    0,
    .flag = {
        &settings.extra_flags,
        SETTING_EXTRA_FAVORITES_ON_TOP_SHIFT,
        LK_NO, LK_YES
    }
};

static const setting_category_t __far settings_theme = {
    LK_SETTINGS_THEME_KEY,
    0,
    &settings_interface,
#ifdef CONFIG_ENABLE_WALLPAPER
    9,
#else
    8,
#endif
    {
        &setting_theme_dark_mode,
        &setting_theme_accent_color,
#ifdef CONFIG_ENABLE_WALLPAPER
        &setting_theme_wallpaper,
#endif
        &setting_theme_icons,
        &setting_txtview_font_size,
        &setting_theme_favorites,
        &setting_theme_favorites_top,
        &setting_theme_menu_music,
        &setting_theme_menu_music_volume
    }
};

static const setting_t __far setting_theme = {
    NULL,
    LK_SETTINGS_THEME_KEY,
    LK_SETTINGS_THEME_HELP,
    SETTING_TYPE_CATEGORY,
    0,
    NULL,
    .category = { &settings_theme }
};

// TODO: Implement friendlier configuration method for repeat delay/rate
static void settings_ticks_name(uint16_t value, char *buf, int buf_len) {
    uint16_t value_ms = ((value * 53) >> 2);
    value_ms = ((value_ms + 4) / 5) * 5;

    snprintf(buf, buf_len, s_milliseconds_tpl, value_ms);
}

static const setting_t __far setting_repeat_delay = {
    s_joy_repeat_first,
    LK_SETTINGS_CONTROLS_REPEAT_DELAY,
    LK_SETTINGS_CONTROLS_REPEAT_DELAY_HELP,
    SETTING_TYPE_CHOICE_BYTE,
    SETTING_FLAG_CHOICE_LIST,
    NULL,
    .choice = {
        &settings.joy_repeat_first_ticks,
        9, 37,
        NULL,
        settings_ticks_name
    }
};

static const setting_t __far setting_repeat_next_delay = {
    s_joy_repeat_next,
    LK_SETTINGS_CONTROLS_REPEAT_RATE,
    LK_SETTINGS_CONTROLS_REPEAT_RATE_HELP,
    SETTING_TYPE_CHOICE_BYTE,
    SETTING_FLAG_CHOICE_LIST,
    NULL,
    .choice = {
        &settings.joy_repeat_next_ticks,
        5, 36,
        NULL,
        settings_ticks_name
    }
};

static const setting_category_t __far settings_controls = {
    LK_SETTINGS_CONTROLS_KEY,
    0,
    &settings_root,
    2,
    {
        &setting_repeat_delay,
        &setting_repeat_next_delay
    }
};

static const setting_t __far setting_controls = {
    NULL,
    LK_SETTINGS_CONTROLS_KEY,
    LK_SETTINGS_CONTROLS_HELP,
    SETTING_TYPE_CATEGORY,
    0,
    NULL,
    .category = { &settings_controls }
};

static void setting_about_action(const struct setting __far *set) {
    ui_about();
    ui_layout_bars();
}

static const setting_t __far setting_about = {
    NULL,
    LK_SETTINGS_ABOUT,
    LK_SETTINGS_ABOUT_HELP,
    SETTING_TYPE_ACTION,
    SETTING_FLAG_ACTION_NO_ARROW,
    setting_about_action
};

static void setting_about_cartridge_action(const struct setting __far *set) {
    ui_about_cartridge();
    ui_layout_bars();
}

static const setting_t __far setting_about_cartridge = {
    NULL,
    LK_SETTINGS_SYS_INFO_MY_CARTRIDGE,
    LK_SETTINGS_SYS_INFO_MY_CARTRIDGE_HELP,
    SETTING_TYPE_ACTION,
    SETTING_FLAG_ACTION_NO_ARROW,
    setting_about_cartridge_action
};

static const setting_category_t __far settings_sys_info = {
    LK_SETTINGS_SYS_INFO,
    0,
    &settings_root,
    2,
    {
        &setting_about_cartridge,
        &setting_about
    }
};

static const setting_t __far setting_sys_info = {
    NULL,
    LK_SETTINGS_SYS_INFO,
    LK_SETTINGS_SYS_INFO_HELP,
    SETTING_TYPE_CATEGORY,
    0,
    NULL,
    .category = { &settings_sys_info }
};

static const setting_category_t __far settings_interface = {
    LK_SETTINGS_INTERFACE_KEY,
    0,
    &settings_root,
    3,
    {
        &setting_display_orientation,
        &setting_theme,
        &setting_file
    }
};

static const setting_t __far setting_interface = {
    NULL,
    LK_SETTINGS_INTERFACE_KEY,
    LK_SETTINGS_INTERFACE_HELP,
    SETTING_TYPE_CATEGORY,
    0,
    NULL,
    .category = { &settings_interface }
};

const setting_category_t __far settings_root = {
    LK_SETTINGS_KEY,
    0,
    NULL,
    5,
    {
        &setting_interface,
        &setting_controls,
        &setting_system,
        &setting_sys_info,
        &setting_language
    }
};
