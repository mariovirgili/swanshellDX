/**
 * gbswan - the plugin's parts, to one another.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef GB_WS_H
#define GB_WS_H

#include <stdint.h>

void gb_run(void);              // gb_asm.s: the stack moved, then gb_emulate
void gb_emulate(void);
void gb_vblank_entry(void);
void gb_line_entry(void);
void gb_vblank_irq(void);
uint8_t gbv_sprites_asm(void);           // gb_asm.s: the WS sprite table from the OAM; how many
void gb_frame_keys(void);       // gb_main.c: the keys, once a frame (and the way out)
extern volatile uint16_t gbv_vblanks;
void gbv_stats_toggle(void);
uint8_t gbv_stats_shown(void);  // the figures on (gbv_stats_toggle)
extern uint8_t gbv_fps_only;
extern uint8_t gbv_fs_mode;     // frameskip: 0 off, 1 AUTO, 2-5: 1, 2, 3, 5 frames (the menu's VIDEO)    // the figures: the FPS only (the menu's PROFILER: FPS)
extern volatile uint8_t gbv_menu;   // the menu open: the vertical blank only counts
extern uint8_t gb_snd_vol, gb_snd_mute;   // the menu's AUDIO (gb_sound.c)
void gbv_note(const char __far *t);
// the border's bezel (gb_video.c, gb_main.c bezel_load): its screen 1
// entries, 18 rows of 8 (the left border's 4, then the right one's), in
// the free internal RAM after the menu's copy of screen 1 (9000h-947Fh)
#define GBV_BEZEL_MAP ((uint16_t*) 0x9480)      // (gbcswan: never used, no bezel: video bank 1 there)
#define GBV_BEZEL_TILES 103     // WS tiles 976-1022 (after the menu's font, 928-975), then 584-639
extern uint8_t gbv_bezel_n, gbv_border_black;
void gbv_sides(void);
#define GBV_PALETTES 5          // the shades' sets (gb_video.c: GREY, GREEN, POCKET, LIGHT, SOFT)
extern uint8_t gbv_palette;
void gbv_palette_set(uint8_t n);           // both borders drawn again (black or the bezel)
extern uint8_t gbv_lcd_raw;                // the Color's palettes as written (VIDEO > COLOR FIX off)
void gbv_lcd_raw_set(uint8_t off);
void gbv_mp_flush(void);            // the maps' entries a DMA wrote, put in place (gb_video.c)
void gbv_solid_all(void);           // the solid layer's plane 3 for every pattern (gb_video.c)
void gbv_resync(void);
extern uint8_t gbv_pat_dirty;       // gb_video.c: a pattern written since the sprites' copies were compared
void gbv_refresh(void);
void gbv_line_set(void);            // (gb_drc.c, dynamic regions: the line interrupt's routine for drc_reg_multi)
void gb_line_entry_r(void);
void gb_line_entry_ips_r(void);
void gb_line_entry_ips(void);
uint16_t gbv_now_lines(void);
void gb_sound_init(void);       // gb_sound.c
void gb_sound_frame(void);
void gb_sound_resync(void);     // after a state is loaded: the ports written again at the next frame
// what the plugin is doing (the figures on the screen)
#define GB_PHASE_RUN   0    // translated code, its routines, what they call
#define GB_PHASE_DISP  1    // the dispatcher, the events, the interpreter's steps
#define GB_PHASE_TRANS 2    // translating
#define GB_PHASE_VIDEO 3    // the frame's end: the lists, the sprites, the keys
#define GB_PHASE_IDLE  4    // waiting for the frame's time
#define GB_PHASES 5
// PROFILER SAVE: the last second's numbers (gb_video.c), in this order
enum { GBV_PF_SECOND, GBV_PF_FPS, GBV_PF_SKIP, GBV_PF_SAMPLES, GBV_PF_PHASE,
       GBV_PF_BLOCKS = GBV_PF_PHASE + GB_PHASES, GBV_PF_FLUSHES, GBV_PF_REFRESH,
       GBV_PF_FRAMESKIP, GBV_PF_REGIONS, GBV_PF_N };
extern uint16_t gbv_pf[GBV_PF_N];
extern volatile uint8_t gb_phase;
extern uint16_t drc_blocks, drc_flushes;
extern uint8_t drc_mflush;

#endif
