/**
 * Copyright (c) 2026 Gio-74 (SwanShellDX), made with Claude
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
 * Advanced > Hardware diagnostics > Keys (SwanShellDX): every key of the
 * console read as it is (no remapping for the vertical layout), once a
 * frame (75 a second, 13.3 ms): held or not, how many presses, the
 * shortest press and the shortest gap before a press again (in frames),
 * and the bounces: a press of one frame, or a press again within three
 * frames of letting go (worn rubber or dirty contacts show here).
 *
 * START + B held for a second goes back (so B and START alone can be
 * tested); A + B held for a second clears the counts.
 */

#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <ws.h>
#include "lang.h"
#include "lang_gen.h"
#include "main.h"
#include "ui/bitmap.h"
#include "ui/ui.h"
#include "util/input.h"
#include "ui_keytest.h"

#define KT_KEYS 11
#define KT_HOLD_FRAMES 75      // START + B, A + B: a second
#define KT_BOUNCE_GAP 3        // pressed again within this many frames
#define KT_BOUNCE_PRESS 1      // a press this short

static const uint16_t __far kt_mask[KT_KEYS] = {
    WS_KEY_X1, WS_KEY_X2, WS_KEY_X3, WS_KEY_X4,
    WS_KEY_Y1, WS_KEY_Y2, WS_KEY_Y3, WS_KEY_Y4,
    WS_KEY_A, WS_KEY_B, WS_KEY_START
};
static const char __far kt_name[KT_KEYS][9] = {
    "X1 up", "X2 right", "X3 down", "X4 left",
    "Y1 up", "Y2 right", "Y3 down", "Y4 left",
    "A", "B", "START"
};

static const char __far s_kt_n[] = "%u  press ";
static const char __far s_kt_g[] = "  gap ";
static const char __far s_kt_b[] = "  bounce %u";
static const char __far s_kt_legend[] = "press, gap: shortest, in frames of 13 ms";
static const char __far s_kt_num[] = "%u";
static const char __far s_kt_line0[] = "-";
static const char __far s_kt_keys[] = "START+B: back  A+B: clear";

typedef struct {
    uint16_t presses, bounces;
    uint8_t min_press, min_gap;   // frames; 0xFF: none yet
    uint8_t run;                  // frames in the current state
    bool down;
} kt_key_t;

static void kt_clear(kt_key_t *k) {
    memset(k, 0, sizeof(kt_key_t) * KT_KEYS);
    for (uint8_t i = 0; i < KT_KEYS; i++) {
        k[i].min_press = 0xFF;
        k[i].min_gap = 0xFF;
        k[i].run = 0xFF;
    }
}

void ui_keytest(void) {
    kt_key_t key[KT_KEYS];
    char buf[64];

    ui_layout_bars();
    ui_draw_titlebar(lang_keys[LK_SETTINGS_DIAG_KEYS]);
    ui_draw_statusbar(NULL);
    bitmapfont_set_active_font(font8_bitmap);
    int lh = bitmapfont_get_font_height();
    int y0 = 10;
    int col = (screen_width > 160) ? 64 : 52;

    kt_clear(key);
    for (uint8_t i = 0; i < KT_KEYS; i++)
        bitmapfont_draw_string(&ui_bitmap, 12, y0 + i * lh, kt_name[i], col - 12);
    bitmapfont_draw_string(&ui_bitmap, 4, y0 + KT_KEYS * lh + 3, s_kt_legend, screen_width - 8);
    bitmapfont_draw_string(&ui_bitmap, 4, y0 + (KT_KEYS + 1) * lh + 3, s_kt_keys, screen_width - 8);

    // (keys held when coming in: not presses until let go)
    uint16_t prev = ws_keypad_scan();
    for (uint8_t i = 0; i < KT_KEYS; i++)
        key[i].down = (prev & kt_mask[i]) != 0;
    uint8_t exit_held = 0, clear_held = 0;
    bool redraw = true;

    while (true) {
        idle_until_vblank();
        uint16_t k = ws_keypad_scan();

        if ((k & (WS_KEY_START | WS_KEY_B)) == (WS_KEY_START | WS_KEY_B)) {
            if (++exit_held >= KT_HOLD_FRAMES) break;
        } else exit_held = 0;
        if ((k & (WS_KEY_A | WS_KEY_B)) == (WS_KEY_A | WS_KEY_B)) {
            if (++clear_held == KT_HOLD_FRAMES) { kt_clear(key); redraw = true; }
        } else clear_held = 0;

        for (uint8_t i = 0; i < KT_KEYS; i++) {
            kt_key_t *c = &key[i];
            bool d = (k & kt_mask[i]) != 0;
            if (d != c->down) {
                if (d) {
                    // pressed: after a gap of c->run frames
                    if (c->run != 0xFF) {
                        if (c->run < c->min_gap) c->min_gap = c->run;
                        if (c->presses && c->run <= KT_BOUNCE_GAP) c->bounces++;
                    }
                    c->presses++;
                } else {
                    // let go: a press of c->run frames
                    if (c->run != 0xFF) {
                        if (c->run < c->min_press) c->min_press = c->run;
                        if (c->run <= KT_BOUNCE_PRESS) c->bounces++;
                    }
                }
                c->down = d;
                c->run = 1;
                redraw = true;
            } else if (c->run < 0xFE) {
                c->run++;
            }
        }

        if (!redraw)
            continue;
        redraw = false;
        for (uint8_t i = 0; i < KT_KEYS; i++) {
            kt_key_t *c = &key[i];
            int y = y0 + i * lh;
            // held: a mark before the name
            bitmap_rect_fill(&ui_bitmap, 4, y + 1, 5, lh - 3, BITMAP_COLOR_4BPP(c->down ? 3 : 0));
            bitmap_rect_clear(&ui_bitmap, col, y, screen_width - col, lh);
            if (c->presses) {
                // (sprintf here takes its format and its %s strings far:
                // the parts one by one)
                char *e = buf + sprintf(buf, s_kt_n, c->presses);
                if (c->min_press != 0xFF) e += sprintf(e, s_kt_num, c->min_press);
                else { *e++ = '-'; *e = 0; }
                e += sprintf(e, s_kt_g);
                if (c->min_gap != 0xFF) e += sprintf(e, s_kt_num, c->min_gap);
                else { *e++ = '-'; *e = 0; }
                sprintf(e, s_kt_b, c->bounces);
                bitmapfont_draw_string(&ui_bitmap, col, y, buf, screen_width - col - 2);
            } else {
                bitmapfont_draw_string(&ui_bitmap, col, y, s_kt_line0, screen_width - col - 2);
            }
        }
    }
    // (START and B let go before the settings see them)
    input_wait_clear();
}
