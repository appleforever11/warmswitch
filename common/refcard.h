// refcard.h - the reference image for warmswitch-ctl.nro: Van Gogh's "The Starry
// Night" (public domain) with a compact calibration strip on top.
//
// Layout (1280x720):
//   y   0..80    16-step grayscale ramp (pure black at the left)
//   y  80..160   8 color patches (white/yellow/cyan/green/magenta/red/blue/black)
//   y 160..240   near-black patches 0/2/4/8/12/16/24/32 - the milkiness test
//   y 240..640   THE STARRY NIGHT twice side by side (each pane 640x400):
//                LEFT = original, RIGHT = this NRO's tint applied to the very
//                same pixels.  A 2px white divider marks the seam at x=640.
//   y 640..720   analysis legend: 10 source colors under the IDEAL multiply
//                (top row) vs THIS NRO's approximation at the live A/F (bottom)
//
// With tint OFF both panes show the original.  refcard_paint() applies the
// current tint to the RIGHT pane of the painting only; the calibration strips
// stay untinted as a true source reference and the legend always shows both
// math results side by side.
#pragma once

#include <switch.h>

#define REF_BAND_RAMP    0u
#define REF_BAND_BARS    80u
#define REF_BAND_BLACK   160u
#define REF_BAND_SCENE   240u
#define REF_BAND_SKIN    440u
#define REF_BAND_HUE     536u
#define REF_BAND_WARM    592u
#define REF_LEGEND_Y     640u
#define REF_LEGEND_CELLS 10u
#define REF_LEGEND_CELL_W (1280u / REF_LEGEND_CELLS)

// Starry Night window: the painting is 640x507; each pane shows it whole at
// 640x400 (slightly squashed vertically, aspect 1.6 vs the original 1.25).
#define REF_STARRY_X      0u
#define REF_STARRY_Y      REF_BAND_SCENE      // 240
#define REF_STARRY_PANE_W 640u
#define REF_STARRY_DST_W  (2u * REF_STARRY_PANE_W)        // 1280
#define REF_STARRY_DST_H  (REF_LEGEND_Y - REF_STARRY_Y)   // 400
#define REF_SPLIT_X       REF_STARRY_PANE_W               // 640

// Procedural calibration strips only (y < REF_STARRY_Y or y >= REF_BAND_HUE).
void refcard_source_pixel(u32 x, u32 y, u8* out_r, u8* out_g, u8* out_b);

// Paints the whole 1280x720 card.  tinted != 0 bakes out=(F,0,0)+src*(1-A)
// into the right pane of the painting; tinted == 0 shows both panes original
// (the legend still shows both math results).
void refcard_paint(u8* buf, u32 pitch, u32 w, u32 h,
                   u8 floor_v, u8 a8, int tinted);
