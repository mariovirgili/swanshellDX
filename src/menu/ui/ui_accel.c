/**
 * Copyright (c) 2025, 2026 Adrian Siekierka
 *
 * SwanShellDX is free software: you can redistribute it and/or modify it under
 * the terms of the GNU General Public License as published by the Free
 * Software Foundation, either version 3 of the License, or (at your option)
 * any later version.
 *
 * SwanShellDX is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 * FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License for
 * more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with SwanShellDX. If not, see <https://www.gnu.org/licenses/>.
 */

/*
 * Settings > System info > Accelerometer: the nileswan's accelerometer, read
 * live (SwanShellDX). The MCU samples it (ACCEL_POLL, Hz) and ACCEL_READ
 * gives the last X, Y, Z as signed 16-bit values. Shown: the raw values,
 * a bar for each, the lowest and highest seen, and the values relative to
 * a zero taken with A (the console laid flat). Its first use is measuring
 * the sensor's scale and axes on the console, for the menu's automatic
 * rotation and anything else that may use it later.
 *
 * Keys: A takes the zero (and clears the lowest/highest), Y1 (Y up) clears
 * the zero, B goes back.
 */

#include <nile.h>
#include <nile/mcu.h>
#include <nile/mcu/protocol.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <ws.h>
#include "cart/mcu.h"
#include "cart/status.h"
#include "lang.h"
#include "lang_gen.h"
#include "main.h"
#include "ui/bitmap.h"
#include "ui/ui.h"
#include "util/input.h"
#include "ui_accel.h"

#define ACCEL_POLL_HZ 25
// a new sample read every this many frames (75 a second: 15 a second)
#define ACCEL_READ_FRAMES 5

static const char __far s_accel_axis[] = "%c %6d  (%d .. %d)";
static const char __far s_accel_rel[] = "From zero: %d %d %d";
static const char __far s_accel_zero[] = "Zero: %d %d %d";
static const char __far s_accel_reads[] = "Reads %d, errors %d";
static const char __far s_accel_no_zero[] = "Zero: none (A, console flat)";
static const char __far s_accel_keys[] = "A: zero  Y1: no zero  B: back";
static const char __far s_accel_unsupported[] = "No accelerometer on this cartridge (or firmware before 1.1.0).";
static const char __far s_accel_noresp[] = "No answer from the MCU.";

static bool accel_poll(uint8_t hz) {
    if (!mcu_native_start()) return false;
    nile_mcu_native_send_cmd(NILE_MCU_NATIVE_CMD(NILE_MCU_NATIVE_CMD_ACCEL_POLL, hz), NULL, 0);
    int16_t r = nile_mcu_native_recv_cmd(NULL, 0);
    mcu_native_finish();
    return r >= 0;
}

static bool accel_read(int16_t *xyz) {
    if (!mcu_native_start()) return false;
    nile_mcu_native_send_cmd(NILE_MCU_NATIVE_CMD(NILE_MCU_NATIVE_CMD_ACCEL_READ, 0), NULL, 0);
    int16_t r = nile_mcu_native_recv_cmd(xyz, 6);
    mcu_native_finish();
    return r >= 6;
}

static uint16_t abs16(int16_t v) {
    return v < 0 ? (uint16_t) -(int32_t) v : (uint16_t) v;
}

// a bar from the middle of the row: v of scale fills half of it
static void draw_bar(int x, int y, int w, int16_t v, uint16_t scale) {
    int half = w >> 1;
    bitmap_rect_clear(&ui_bitmap, x, y, w, 5);
    bitmap_rect_fill(&ui_bitmap, x + half, y, 1, 5, BITMAP_COLOR_4BPP(3));
    uint16_t a = abs16(v);
    int len = (int) (((uint32_t) a * half) / scale);
    if (len > half) len = half;
    if (len <= 0) return;
    if (v > 0)
        bitmap_rect_fill(&ui_bitmap, x + half + 1, y + 1, len, 3, BITMAP_COLOR_4BPP(3));
    else
        bitmap_rect_fill(&ui_bitmap, x + half - len, y + 1, len, 3, BITMAP_COLOR_4BPP(3));
}

static void draw_line(int y, const char __far *buf) {
    bitmap_rect_clear(&ui_bitmap, 0, y, screen_width, bitmapfont_get_font_height());
    bitmapfont_draw_string(&ui_bitmap, 4, y, buf, screen_width - 8);
}

void ui_accel(void) {
    char buf[96];

    ui_layout_bars();
    ui_draw_titlebar(lang_keys[LK_SETTINGS_SYS_INFO_ACCELEROMETER]);
    ui_draw_statusbar(NULL);
    bitmapfont_set_active_font(font8_bitmap);
    int lh = bitmapfont_get_font_height();
    int y0 = 12;

    cart_status_update();
    if (cart_status.version < CART_FW_VERSION_1_1_0 || !cart_status_mcu_info_valid()
            || !(cart_status.mcu_info.caps & NILE_MCU_NATIVE_INFO_CAP_ACCEL)) {
        bitmapfont_draw_string_box(&ui_bitmap, 4, y0, s_accel_unsupported, screen_width - 8, 1, 0);
        input_wait_any_key();
        return;
    }
    if (!accel_poll(ACCEL_POLL_HZ)) {
        bitmapfont_draw_string_box(&ui_bitmap, 4, y0, s_accel_noresp, screen_width - 8, 1, 0);
        input_wait_any_key();
        return;
    }

    int16_t xyz[3] = {0, 0, 0}, mn[3], mx[3], zero[3] = {0, 0, 0};
    bool have = false, have_zero = false;
    uint16_t reads = 0, errors = 0;
    uint8_t frame = 0;
    // the bars: rows below the three axis lines
    int bar_w = screen_width - 8;

    draw_line(screen_height - 12 - lh, s_accel_keys);
    input_reset();
    while (true) {
        idle_until_vblank();
        input_update();
        if (input_pressed & WS_KEY_B)
            break;
        if ((input_pressed & WS_KEY_A) && have) {
            memcpy(zero, xyz, sizeof(zero));
            memcpy(mn, xyz, sizeof(mn));
            memcpy(mx, xyz, sizeof(mx));
            have_zero = true;
            frame = 0;   // (redraw now)
        }
        if (input_pressed & KEY_AUP) {
            have_zero = false;
            frame = 0;
        }
        if (frame) {
            frame--;
            continue;
        }
        frame = ACCEL_READ_FRAMES - 1;

        if (accel_read(xyz)) {
            reads++;
            if (!have) {
                memcpy(mn, xyz, sizeof(mn));
                memcpy(mx, xyz, sizeof(mx));
                have = true;
            }
            for (int i = 0; i < 3; i++) {
                if (xyz[i] < mn[i]) mn[i] = xyz[i];
                if (xyz[i] > mx[i]) mx[i] = xyz[i];
            }
        } else {
            errors++;
        }
        if (!have)
            continue;

        // the bars' scale: the largest value seen, at least 256
        uint16_t scale = 256;
        for (int i = 0; i < 3; i++) {
            if (abs16(mn[i]) > scale) scale = abs16(mn[i]);
            if (abs16(mx[i]) > scale) scale = abs16(mx[i]);
        }

        for (int i = 0; i < 3; i++) {
            int y = y0 + i * (lh + 6);
            sprintf(buf, s_accel_axis, 'X' + i, xyz[i], mn[i], mx[i]);
            draw_line(y, buf);
            draw_bar(4, y + lh, bar_w, xyz[i], scale);
        }
        int y = y0 + 3 * (lh + 6) + 2;
        if (have_zero) {
            sprintf(buf, s_accel_zero, zero[0], zero[1], zero[2]);
            draw_line(y, buf);
            sprintf(buf, s_accel_rel, xyz[0] - zero[0], xyz[1] - zero[1], xyz[2] - zero[2]);
            draw_line(y + lh, buf);
        } else {
            draw_line(y, s_accel_no_zero);
            bitmap_rect_clear(&ui_bitmap, 0, y + lh, screen_width, lh);
        }
        sprintf(buf, s_accel_reads, (int) reads, (int) errors);
        draw_line(y + 2 * lh, buf);
    }

    // the sampling as the menu had it: 2 Hz for the automatic rotation, or off
    accel_poll((cart_status.orientation_state & 0x80) ? 2 : 0);
}
