// SPDX-License-Identifier: GPL-3.0-or-later
// The screen's refresh (the plugins' VIDEO page, REFRESH): the WonderSwan's
// own 75.47 Hz (159 lines a frame: the default), 59.70 Hz or 50.21 Hz. Lines go at
// 12,000 a second (3.072 MHz, 256 cycles a line) whatever the setting;
// LCD_VTOTAL (port 16h) is the frame's last line, even values only (the
// ports' notes in wonderful), LCD_STN_VSYNC (17h) three less on the WS
// and WSC's STN screens. A frame of 201 lines is the nearest to the Game
// Gear's 59.92 Hz and the Game Boy's 59.73 Hz; 239 lines to 50 Hz.
// The plugins' timing (frame credits, the frames-per-second count,
// the Game Boy's frame start in lines) follows refresh_lines.
#ifndef GGSWAN_REFRESH_H
#define GGSWAN_REFRESH_H

#include <stdint.h>

#ifndef WS_LCD_VTOTAL_PORT          // (the PC's builds: host/)
#define WS_LCD_VTOTAL_PORT 0x16
#define WS_LCD_STN_VSYNC_PORT 0x17
#endif

// (the indexes as patch 346 left them, in the settings files: 60 Hz 0.
// The default is 75 Hz since patch 352 - Gio's SwanCrystal with its Y1P
// screen kit shows only the WS's own 159-line frame in its place, the
// picture moved down by the lines added otherwise (as Fire Lancer, made
// 75 Hz for it); a file from before 352, pad[6] 0, is taken as 75 Hz)
#define REFRESH_60 0
#define REFRESH_75 1
#define REFRESH_50 2
#define REFRESH_MODES 3

static const uint8_t __far refresh_vtotal[REFRESH_MODES] = { 200, 158, 238 };
// (whole frames a second: the counters that show a figure a second)
static const uint8_t __far refresh_hz[REFRESH_MODES] = { 60, 75, 50 };

// A SwanCrystal with an IPS screen kit (patch 453; tools/ipstest, seen on
// one with a HiSpeedido kit): the SwanCrystal has no port 17h, the pulse
// that starts a frame for the screen stays at line 155 whatever the last
// line, and the kit takes as the picture the 144 lines that start 4 lines
// after it - with a longer frame the picture is down by the lines added.
// For such a screen (refresh_ips, the plugin's VIDEO > SCREEN: IPS) the
// frame is made of two runs of the line counter: A, the console's own 159
// lines with the pulse, and B, a short one of refresh_split lines with
// none (the last line set to refresh_split - 1 while it is drawn). The
// first line after the pulse is then B's first: 159 + 41 lines are 60.00
// frames a second, 159 + 81 are 50.00. The picture's rows 0 to
// refresh_split - 1 are B's lines and the rest A's first ones: the plugin
// has to draw it so (gbswan: gb_video.c). The ports here are the
// console's own; the two runs are the plugin's interrupts' work.
static const uint8_t __far refresh_split_n[REFRESH_MODES] = { 41, 0, 81 };

// (defined in the file that includes this with REFRESH_DEFINE: main.c,
// gb_video.c)
#ifdef REFRESH_DEFINE
uint8_t refresh_mode = REFRESH_75;   // (as the console starts, until refresh_apply)
uint8_t refresh_lines = 159;
uint8_t refresh_ips;                 // 1: the frame in two runs at 60 and 50 Hz (a plugin that can)
uint8_t refresh_split;               // B's lines now (0: the frame is one run)
#else
extern uint8_t refresh_mode, refresh_lines, refresh_ips, refresh_split;
#endif

static inline void refresh_apply(uint8_t mode) {
    if (mode >= REFRESH_MODES)
        mode = REFRESH_75;
    refresh_mode = mode;
    uint8_t v = refresh_vtotal[mode];
    refresh_split = refresh_ips ? refresh_split_n[mode] : 0;
    if (refresh_split) {
        refresh_lines = 159 + refresh_split;
        outportb(WS_LCD_STN_VSYNC_PORT, 155);
        outportb(WS_LCD_VTOTAL_PORT, 158);
        outportb(WS_LCD_STN_VSYNC_PORT, 155);
        return;
    }
    refresh_lines = v + 1;
    // (the back porch line written before and after the last line: Gio's
    // SwanCrystal, patch 346, showed the picture moved down by the lines
    // added at 60 and 50 Hz - as if the back porch had stayed at 155, a
    // value over the last line of the moment perhaps not taken; written
    // again once the last line is the new one, either way round)
    outportb(WS_LCD_STN_VSYNC_PORT, v - 3);
    outportb(WS_LCD_VTOTAL_PORT, v);
    outportb(WS_LCD_STN_VSYNC_PORT, v - 3);
}

// back to the WonderSwan's own (before leaving for the menu)
static inline void refresh_restore(void) {
    refresh_apply(REFRESH_75);
}

static inline const char __far *refresh_name(void) {
    return refresh_mode == REFRESH_60 ? "60 HZ" : refresh_mode == REFRESH_50 ? "50 HZ" : "75 HZ";
}

#endif
