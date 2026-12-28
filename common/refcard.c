#include "refcard.h"
#include "tint_math.h"
#include "tint_common.h"

#include <string.h>

// Embedded reference image: Vincent van Gogh, "The Starry Night" (1889),
// MoMA / Google Art Project scan - PUBLIC DOMAIN.  Raw RGB888, 640x507,
// no header (common/starry_640x507.rgb, embedded with .incbin in the Makefile).
// Uncompressed so the console paint path is a plain row copy - no decoder.
extern const u8 _binary_starry_640x507_rgb_start[];
extern const u8 _binary_starry_640x507_rgb_end[];
#define STARRY_W 640u
#define STARRY_H 507u

static void starry_pixel(u32 sx, u32 sy, u8* r, u8* g, u8* b) {
    if (sx >= STARRY_W || sy >= STARRY_H) { *r = 0; *g = 0; *b = 0; return; }
    const u8* p = _binary_starry_640x507_rgb_start + ((size_t)sy * STARRY_W + sx) * 3u;
    *r = p[0]; *g = p[1]; *b = p[2];
}

static void hsv2rgb(u32 h360, u8 s255, u8 v255, u8* r, u8* g, u8* b) {
    u32 h = h360 % 360;
    u32 region = h / 60;
    u32 rem = (h % 60) * 255 / 60;
    u32 p = (u32)v255 * (255 - s255) / 255;
    u32 q = (u32)v255 * (255 - (s255 * rem) / 255) / 255;
    u32 t = (u32)v255 * (255 - (s255 * (255 - rem)) / 255) / 255;
    switch (region) {
        case 0: *r = (u8)v255; *g = (u8)t;     *b = (u8)p; break;
        case 1: *r = (u8)q;    *g = (u8)v255;  *b = (u8)p; break;
        case 2: *r = (u8)p;    *g = (u8)v255;  *b = (u8)t; break;
        case 3: *r = (u8)p;    *g = (u8)q;     *b = (u8)v255; break;
        case 4: *r = (u8)t;    *g = (u8)p;     *b = (u8)v255; break;
        default:*r = (u8)v255; *g = (u8)p;     *b = (u8)q; break;
    }
}

// Calibration strips (procedural): grayscale ramp, color patches, and the
// near-black milkiness test.  Kept because a painting alone cannot show
// whether pure black stays black.
void refcard_source_pixel(u32 x, u32 y, u8* out_r, u8* out_g, u8* out_b) {
    if (y < REF_BAND_BARS) {
        u32 step = x / (1280u / 16); if (step > 15) step = 15;
        u8 v = (u8)(step * 17);
        *out_r = v; *out_g = v; *out_b = v;
        return;
    }
    if (y < REF_BAND_BLACK) {
        static const u8 bars[8][3] = {
            {255,255,255}, {255,255,0}, {0,255,255}, {0,255,0},
            {255,0,255},   {255,0,0},   {0,0,255},   {0,0,0}
        };
        u32 i = x / (1280u / 8); if (i > 7) i = 7;
        *out_r = bars[i][0]; *out_g = bars[i][1]; *out_b = bars[i][2];
        return;
    }
    if (y < REF_BAND_SCENE) {
        static const u8 lvl[8] = { 0, 2, 4, 8, 12, 16, 24, 32 };
        u32 i = x / (1280u / 8); if (i > 7) i = 7;
        *out_r = *out_g = *out_b = lvl[i];
        return;
    }
    if (y < REF_BAND_HUE) {
        // hue sweep
        hsv2rgb((x * 360) / 1280u, 255, 255, out_r, out_g, out_b);
        return;
    }
    // warm gradient: black -> deep red -> orange -> warm white
    {
        u32 v = (x * 255) / 1279u;
        *out_r = (u8)v;
        *out_g = (u8)((v * 180) / 255);
        *out_b = (u8)((v * 150) / 255);
    }
}

static void legend_source(u32 i, u8* r, u8* g, u8* b) {
    static const u8 cols[REF_LEGEND_CELLS][3] = {
        {0, 0, 0},        {64, 64, 64},     {128, 128, 128},  {192, 192, 192},
        {255, 255, 255},  {220, 40, 40},    {40, 180, 70},    {50, 90, 220},
        {235, 190, 160},  {240, 210, 80},
    };
    if (i >= REF_LEGEND_CELLS) i = 0;
    *r = cols[i][0]; *g = cols[i][1]; *b = cols[i][2];
}

// Source color for ANY pixel of the card (before tint).  Splits the canvas
// into: top calibration strips, then the Starry Night reference window
// (ORIGINAL on the left half | THIS NRO's tint on the right half), then the
// analysis legend at the bottom.
static void card_source(u32 x, u32 y, u8* r, u8* g, u8* b, u8 floor_v, u8 a8) {
    if (y >= REF_LEGEND_Y) { legend_source(x / REF_LEGEND_CELL_W, r, g, b); return; }
    if (y >= REF_STARRY_Y && y < REF_STARRY_Y + REF_STARRY_DST_H) {
        u32 u = x - REF_STARRY_X;                 // 0 .. REF_STARRY_DST_W-1
        if (u >= REF_STARRY_PANE_W) u -= REF_STARRY_PANE_W;   // right pane: same picture
        u32 sx = u * STARRY_W / REF_STARRY_PANE_W;
        u32 sy = (y - REF_STARRY_Y) * STARRY_H / REF_STARRY_DST_H;
        starry_pixel(sx, sy, r, g, b);
        // Right pane shows what the real overlay does to this exact pixel.
        if (x >= REF_SPLIT_X) tint_apply_rgb(*r, *g, *b, floor_v, a8, r, g, b);
        return;
    }
    refcard_source_pixel(x, y, r, g, b);
}

void refcard_paint(u8* buf, u32 pitch, u32 w, u32 h,
                   u8 floor_v, u8 a8, int tinted) {
    for (u32 y = 0; y < h; y++) {
        u8* row = buf + (size_t)y * pitch;
        for (u32 x = 0; x < w; x++) {
            u8 r, g, b;
            if (y >= REF_LEGEND_Y) {
                u32 cell = x / REF_LEGEND_CELL_W;
                u8 sr, sg, sb;
                legend_source(cell, &sr, &sg, &sb);
                if (y < REF_LEGEND_Y + 40) tint_ideal_multiply(sr, sg, sb, &r, &g, &b);
                else                       tint_apply_rgb(sr, sg, sb, floor_v, a8, &r, &g, &b);
                if (y == REF_LEGEND_Y + 40 || y == REF_LEGEND_Y + 41) { r = 255; g = 255; b = 255; }
            } else if (y >= REF_STARRY_Y && y < REF_STARRY_Y + REF_STARRY_DST_H) {
                card_source(x, y, &r, &g, &b, floor_v, a8);   // left=original, right=tinted
                if (tinted == 0) {
                    // tint OFF: both panes show the untouched original
                    u32 u = x - REF_STARRY_X; if (u >= REF_STARRY_PANE_W) u -= REF_STARRY_PANE_W;
                    starry_pixel(u * STARRY_W / REF_STARRY_PANE_W,
                                 (y - REF_STARRY_Y) * STARRY_H / REF_STARRY_DST_H, &r, &g, &b);
                }
                if (x == REF_SPLIT_X || x == REF_SPLIT_X - 1) { r = 255; g = 255; b = 255; }
            } else {
                // Calibration strips are always shown UNTINTED (true source
                // reference); the painting's right pane carries the before/after.
                refcard_source_pixel(x, y, &r, &g, &b);
            }
            u8* p = row + (size_t)x * 4;
            p[0] = r; p[1] = g; p[2] = b; p[3] = 255;   // opaque: this view IS content
        }
    }

    // Labels: white with a 2px black shadow so they read over anything.
    struct { u32 y; const char* s; } labels[] = {
        { 6,   "GRAY RAMP" },
        { 86,  "COLOR PATCHES" },
        { 166, "BLACK PATCHES 0/2/4/8/12/16/24/32" },
    };
    for (unsigned i = 0; i < sizeof(labels) / sizeof(labels[0]); i++) {
        tint_draw_text(buf, pitch, w, h, 8 + 2, labels[i].y + 2, 1, labels[i].s, 0, 0, 0, 255);
        tint_draw_text(buf, pitch, w, h, 8, labels[i].y, 1, labels[i].s, 255, 255, 255, 255);
    }
    // Below the config gray box (which ends at y=256 main / y=270 advanced):
    const u32 pane_lbl_y = REF_STARRY_Y + 34;   // y = 274
    tint_draw_text(buf, pitch, w, h, REF_STARRY_X + 12, pane_lbl_y + 2, 2, "ORIGINAL", 0, 0, 0, 255);
    tint_draw_text(buf, pitch, w, h, REF_STARRY_X + 10, pane_lbl_y,  2, "ORIGINAL", 255, 255, 255, 255);
    tint_draw_text(buf, pitch, w, h, REF_SPLIT_X + 12, pane_lbl_y + 2, 2, "WARM TINT", 0, 0, 0, 255);
    tint_draw_text(buf, pitch, w, h, REF_SPLIT_X + 10, pane_lbl_y,  2, "WARM TINT", 255, 255, 255, 255);
    tint_draw_text(buf, pitch, w, h, 8, REF_LEGEND_Y + 12, 2, "IDEAL", 255, 255, 255, 255);
    tint_draw_text(buf, pitch, w, h, 8, REF_LEGEND_Y + 54, 2, "NRO", 255, 255, 255, 255);
}
