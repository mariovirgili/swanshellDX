// SPDX-License-Identifier: GPL-3.0-or-later
// IPSTEST: what a WonderSwan's screen - the stock one or an IPS kit -
// shows when the frame is made longer than the console's own 159 lines
// (the plugins' REFRESH setting: src/ggswan/ws/refresh.h). README.md.
//
// The frame's last line is port 16h. The pulse that starts a frame for
// the screen comes a few lines before the first line: on the WS and WSC
// where port 17h says (the plugins write "last line - 3"); the
// SwanCrystal has no port 17h and, by what Gio's console with an IPS
// kit shows (the picture moved down by the lines added), gives it at
// line 155 whatever the last line. A kit takes the picture as the 144
// lines that start 4 lines after the pulse.
//
// The "split" modes keep line 155 four lines before a first line: the
// frame is two runs of the line counter, A the console's own 159 lines
// (pulse at 155, last line 158) and B a short one of N lines (last line
// N-1, no line 155, no pulse), 159 + N lines in all: N = 41 is 200 lines,
// 60.00 Hz; N = 81 is 240 lines, 50.00 Hz. What follows the pulse is B
// and then A, so the picture's rows 0..N-1 are drawn in B and its rows
// N..143 in A's lines 0..143-N (the screen scrolled by N there; A's
// lines after those are drawn and not shown). A sprite is in the table
// twice: as it is, shown inside the sprite window only, and N lines
// higher, shown outside it only; the window is everything in B and
// nothing in A.
#include <string.h>
#include <wonderful.h>
#include <ws.h>
#include <wse/memory.h>

WSE_RESERVE_TILES(64, 0);

// Digits, 8x8, a bit a pixel.
static const uint8_t __far font[10][8] = {
	{0x3C,0x66,0x6E,0x76,0x66,0x66,0x3C,0x00}, {0x18,0x38,0x18,0x18,0x18,0x18,0x7E,0x00},
	{0x3C,0x66,0x06,0x0C,0x30,0x60,0x7E,0x00}, {0x3C,0x66,0x06,0x1C,0x06,0x66,0x3C,0x00},
	{0x0C,0x1C,0x3C,0x6C,0x7E,0x0C,0x0C,0x00}, {0x7E,0x60,0x7C,0x06,0x06,0x66,0x3C,0x00},
	{0x3C,0x66,0x60,0x7C,0x66,0x66,0x3C,0x00}, {0x7E,0x06,0x0C,0x18,0x30,0x30,0x30,0x00},
	{0x3C,0x66,0x66,0x3C,0x66,0x66,0x3C,0x00}, {0x3C,0x66,0x66,0x3E,0x06,0x66,0x3C,0x00},
};

#define T_BLANK 0
#define T_GRID 1    // a light line on its first row and its first column
#define T_TOP 2     // a dark line on its first row: the picture's line 0
#define T_BOTTOM 3  // a dark line on its last row: the picture's line 143
#define T_BLOCK 4   // the sprites
#define T_DIGIT 16

#define MODES 6
// { the last line, port 17h, B's lines (0: one run), the figure shown }
static const uint8_t __far modes[MODES][4] = {
	{158, 155,  0, 75},     // 0: the console's own
	{200, 197,  0, 60},     // 1: 201 lines, port 17h moved (the plugins' 60 Hz)
	{238, 235,  0, 50},     // 2: 239 lines, port 17h moved (the plugins' 50 Hz)
	{158, 155, 41, 60},     // 3: split, 159 + 41 lines
	{158, 155, 81, 50},     // 4: split, 159 + 81 lines
	{200, 155,  0, 60},     // 5: 201 lines, port 17h left at 155
};

static volatile uint8_t vbl, split_n, next_b, wait_n = 0;
static uint8_t mode;

#define SPRITES 4
static uint8_t sx[SPRITES] = {20, 90, 150, 200}, sy[SPRITES] = {10, 60, 100, 130};
static int8_t dx[SPRITES] = {1, -1, 1, -1}, dy[SPRITES] = {1, 1, -1, -1};

__attribute__((interrupt)) static void __far on_vblank(void) {
	vbl = 1;
	if (split_n) {
		// (line 144 of A: B is next, with the picture's first rows)
		next_b = 1;
		outportb(WS_SCR1_SCRL_Y_PORT, 0);
		outportw(WS_SPR_WIN_X1_PORT, 0x0000);
		outportw(WS_SPR_WIN_X2_PORT, 0xFFFF);
		outportb(WS_DISPLAY_LINE_IRQ_PORT, 1);
	}
	ws_int_ack(WS_INT_ACK_VBLANK);
}

__attribute__((interrupt)) static void __far on_line(void) {
	uint8_t n = split_n;
	if (n) {
		if (inportb(WS_DISPLAY_LINE_IRQ_PORT) != 1) {
			// B's last line: A is next, drawn from the picture's row n.
			// Written at the line's end (wait_n: Y1/Y3 set it)
			for (volatile uint8_t i = wait_n; i; i--) ;
			outportb(WS_SCR1_SCRL_Y_PORT, n);
			// (the window one column wide past the screen's 224: nothing
			// shown is inside. Left past right - FFh, 00h, the first try -
			// hid the sprites meant for A on Gio's SwanCrystal)
			outportw(WS_SPR_WIN_X1_PORT, 0x00FF);
			outportw(WS_SPR_WIN_X2_PORT, 0xFFFF);
			outportb(WS_DISPLAY_LINE_IRQ_PORT, 1);
		} else if (next_b) {
			// line 1 of B: it ends at line n-1
			next_b = 0;
			outportb(WS_LCD_VTOTAL_PORT, n - 1);
			outportb(WS_DISPLAY_LINE_IRQ_PORT, n - 1);
		} else {
			// line 1 of A: the console's own 159 lines
			outportb(WS_LCD_VTOTAL_PORT, 158);
		}
	}
	ws_int_ack(WS_INT_ACK_LINE_MATCH);
}

static void tile_1bpp(uint8_t t, const uint8_t __far *rows, uint8_t plane0, uint8_t plane1) {
	uint8_t *p = (uint8_t*) WS_TILE_MEM(t);
	for (uint8_t i = 0; i < 8; i++) { *p++ = plane0 ? rows[i] : 0; *p++ = plane1 ? rows[i] : 0; }
}

static void put2(uint8_t x, uint8_t y, uint8_t v) {
	ws_screen_put_tile(&wse_screen1, T_DIGIT + v / 10, x, y);
	ws_screen_put_tile(&wse_screen1, T_DIGIT + v % 10, x + 1, y);
}

static void show(void) {
	ws_screen_put_tile(&wse_screen1, T_DIGIT + mode, 12, 8);
	put2(15, 8, modes[mode][3]);
	put2(19, 8, wait_n);
}

static void apply(void) {
	ia16_disable_irq();
	uint8_t v = modes[mode][0];
	split_n = 0;
	next_b = 0;
	outportb(WS_SCR1_SCRL_Y_PORT, 0);
	// (port 17h before and after, as the plugins do: refresh.h)
	outportb(WS_LCD_STN_VSYNC_PORT, modes[mode][1]);
	outportb(WS_LCD_VTOTAL_PORT, v);
	outportb(WS_LCD_STN_VSYNC_PORT, modes[mode][1]);
	if (modes[mode][2]) {
		outportw(WS_SPR_WIN_X1_PORT, 0x0000);
		outportw(WS_SPR_WIN_X2_PORT, 0xFFFF);
		outportb(WS_DISPLAY_LINE_IRQ_PORT, 1);
		ws_display_set_control(WS_DISPLAY_CTRL_SCR1_ENABLE | WS_DISPLAY_CTRL_SPR_ENABLE | WS_DISPLAY_CTRL_SPR_WIN_ENABLE);
		ws_int_enable(WS_INT_ENABLE_LINE_MATCH);
		split_n = modes[mode][2];
	} else {
		ws_int_disable(WS_INT_ENABLE_LINE_MATCH);
		ws_display_set_control(WS_DISPLAY_CTRL_SCR1_ENABLE | WS_DISPLAY_CTRL_SPR_ENABLE);
	}
	show();
	ia16_enable_irq();
}

void main(void) {
	static const uint8_t __far full[8] = {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF};
	static const uint8_t __far grid[8] = {0xFF,0x80,0x80,0x80,0x80,0x80,0x80,0x80};
	static const uint8_t __far top[8] = {0xFF,0,0,0,0,0,0,0};
	static const uint8_t __far bottom[8] = {0,0,0,0,0,0,0,0xFF};

	ws_display_set_control(0);
	ws_display_set_screen_addresses(&wse_screen1, &wse_screen2);
	ws_display_scroll_screen1_to(0, 0);
	ws_display_set_shade_lut(WS_DISPLAY_SHADE_LUT_DEFAULT);
	// (screens: white, light, mid, black; sprites: clear, -, -, black)
	outportw(WS_SCR_PAL_0_PORT, 0x7420);
	outportw(WS_SCR_PAL_8_PORT + 8, 0x7420);    // (palette 12: the sprites', colour 0 clear)

	memset(WS_TILE_MEM(0), 0, 64 * 16);
	tile_1bpp(T_GRID, grid, 1, 0);
	tile_1bpp(T_TOP, top, 1, 1);
	tile_1bpp(T_BOTTOM, bottom, 1, 1);
	tile_1bpp(T_BLOCK, full, 1, 1);
	for (uint8_t i = 0; i < 10; i++) tile_1bpp(T_DIGIT + i, font[i], 1, 1);

	// The picture: a grid, its row's number (0-17, 8 lines each) at the
	// left and the right, a dark line at the very top and the very
	// bottom. Under the 18 rows nothing: what shows there is not the
	// picture.
	ws_screen_fill_tiles(&wse_screen1, T_BLANK, 0, 0, 32, 32);
	for (uint8_t y = 0; y < 18; y++) {
		for (uint8_t x = 0; x < 28; x++)
			ws_screen_put_tile(&wse_screen1, y == 0 ? T_TOP : y == 17 ? T_BOTTOM : T_GRID, x, y);
		put2(1, y, y);
		put2(25, y, y);
	}

	ws_display_set_sprite_address(&wse_sprites1);
	outportb(WS_SPR_FIRST_PORT, 0);
	outportb(WS_SPR_COUNT_PORT, SPRITES * 2);

	ws_int_set_handler(WS_INT_VBLANK, on_vblank);
	ws_int_set_handler(WS_INT_LINE_MATCH, on_line);
	ws_int_enable(WS_INT_ENABLE_VBLANK);
	apply();

	uint16_t last = 0;
	while (1) {
		vbl = 0;
		while (!vbl) ia16_halt();

		uint8_t n = modes[mode][2];
		for (uint8_t i = 0; i < SPRITES; i++) {
			sx[i] += dx[i]; sy[i] += dy[i];
			if (sx[i] == 0 || sx[i] == 216) dx[i] = -dx[i];
			if (sy[i] == 0 || sy[i] == 136) dy[i] = -dy[i];
			ws_sprite_t *s = &wse_sprites1.entry[i * 2];
			s[0].attr = WS_SPRITE_ATTR_TILE(T_BLOCK) | WS_SPRITE_ATTR_PALETTE(4) | WS_SPRITE_ATTR_PRIORITY;
			s[0].x = sx[i]; s[0].y = sy[i];
			// (the second time, for the lines of A: off the screen when there is one run)
			s[1].attr = s[0].attr | WS_SPRITE_ATTR_OUTSIDE;
			s[1].x = n ? sx[i] : 224; s[1].y = n ? (uint8_t) (sy[i] - n) : 200;
		}

		uint16_t keys = ws_keypad_scan(), hit = keys & ~last;
		last = keys;
		if (hit & WS_KEY_X2) { mode = mode + 1 < MODES ? mode + 1 : 0; apply(); }
		if (hit & WS_KEY_X4) { mode = mode ? mode - 1 : MODES - 1; apply(); }
		if (hit & WS_KEY_Y1) { if (wait_n < 99) wait_n++; show(); }
		if (hit & WS_KEY_Y3) { if (wait_n > 0) wait_n--; show(); }
	}
}
