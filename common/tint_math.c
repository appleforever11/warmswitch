#include "tint_math.h"
#include "tint_common.h"

#include <string.h>

// ---------------------------------------------------------------------------
// Color math (the whole point of this project, kept in ONE place).
// ---------------------------------------------------------------------------

// out = (F,0,0) + dst*(1-A).  Warms brights (R floor) but puts a red floor F
// under blacks; F=0 gives pure dim with blacks preserved.
void tint_apply_rgb(u8 r, u8 g, u8 b, u8 floor_v, u8 a8,
                    u8* out_r, u8* out_g, u8* out_b) {
    u32 keep = 255u - a8;
    *out_r = tint_clamp8((int)floor_v + (int)((u32)r * keep / 255u));
    *out_g = (u8)((u32)g * keep / 255u);
    *out_b = (u8)((u32)b * keep / 255u);
}

// The target look from the reference image: R*0.82 G*0.48 B*0.40.
// White -> (209,122,102); black -> black.  Not achievable in the compositor;
// used by the reference card's analysis legend so the gap is visible.
void tint_ideal_multiply(u8 r, u8 g, u8 b, u8* out_r, u8* out_g, u8* out_b) {
    *out_r = (u8)(((u32)r * 209u) / 255u);
    *out_g = (u8)(((u32)g * 122u) / 255u);
    *out_b = (u8)(((u32)b * 102u) / 255u);
}

// ---------------------------------------------------------------------------
// Framebuffer primitives
// ---------------------------------------------------------------------------
void tint_put_px(u8* buf, u32 pitch, u32 w, u32 h, u32 x, u32 y,
                 u8 r, u8 g, u8 b, u8 a) {
    if (x >= w || y >= h) return;
    u8* p = buf + (size_t)y * pitch + (size_t)x * 4;
    p[0] = r; p[1] = g; p[2] = b; p[3] = a;
}

void tint_fill_rect(u8* buf, u32 pitch, u32 w, u32 h, u32 x0, u32 y0,
                    u32 rw, u32 rh, u8 r, u8 g, u8 b, u8 a) {
    for (u32 y = y0; y < y0 + rh && y < h; y++)
        for (u32 x = x0; x < x0 + rw && x < w; x++)
            tint_put_px(buf, pitch, w, h, x, y, r, g, b, a);
}

void tint_fill_uniform(u8* buf, u32 pitch, u32 w, u32 h, u8 floor_v, u8 a8) {
    for (u32 y = 0; y < h; y++) {
        u8* row = buf + (size_t)y * pitch;
        for (u32 x = 0; x < w; x++) {
            u8* p = row + (size_t)x * 4;
            p[0] = floor_v; p[1] = 0; p[2] = 0; p[3] = a8;
        }
    }
}

// ---------------------------------------------------------------------------
// 5x7 font.  Row bit 4 = leftmost column, bit 0 = rightmost.  Uppercase only.
// ---------------------------------------------------------------------------
const u8* tint_glyph_for(char c) {
    static const u8 blank[7] = {0,0,0,0,0,0,0};
    static const u8 g0[7] = {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E};
    static const u8 g1[7] = {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E};
    static const u8 g2[7] = {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F};
    static const u8 g3[7] = {0x1F,0x02,0x04,0x02,0x01,0x11,0x0E};
    static const u8 g4[7] = {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02};
    static const u8 g5[7] = {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E};
    static const u8 g6[7] = {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E};
    static const u8 g7[7] = {0x1F,0x01,0x02,0x04,0x08,0x08,0x08};
    static const u8 g8[7] = {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E};
    static const u8 g9[7] = {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C};
    static const u8 gA[7] = {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11};
    static const u8 gB[7] = {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E};
    static const u8 gC[7] = {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E};
    static const u8 gD[7] = {0x1E,0x11,0x11,0x11,0x11,0x11,0x1E};
    static const u8 gE[7] = {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F};
    static const u8 gF[7] = {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10};
    static const u8 gG[7] = {0x0E,0x11,0x10,0x17,0x11,0x11,0x0F};
    static const u8 gH[7] = {0x11,0x11,0x11,0x1F,0x11,0x11,0x11};
    static const u8 gI[7] = {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E};
    static const u8 gJ[7] = {0x07,0x02,0x02,0x02,0x02,0x12,0x0C};
    static const u8 gK[7] = {0x11,0x12,0x14,0x18,0x14,0x12,0x11};
    static const u8 gL[7] = {0x10,0x10,0x10,0x10,0x10,0x10,0x1F};
    static const u8 gM[7] = {0x11,0x1B,0x15,0x15,0x11,0x11,0x11};
    static const u8 gN[7] = {0x11,0x19,0x15,0x13,0x11,0x11,0x11};
    static const u8 gO[7] = {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E};
    static const u8 gP[7] = {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10};
    static const u8 gQ[7] = {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D};
    static const u8 gR[7] = {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11};
    static const u8 gS[7] = {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E};
    static const u8 gT[7] = {0x1F,0x04,0x04,0x04,0x04,0x04,0x04};
    static const u8 gU[7] = {0x11,0x11,0x11,0x11,0x11,0x11,0x0E};
    static const u8 gV[7] = {0x11,0x11,0x11,0x11,0x11,0x0A,0x04};
    static const u8 gW[7] = {0x11,0x11,0x11,0x15,0x15,0x1B,0x11};
    static const u8 gX[7] = {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11};
    static const u8 gY[7] = {0x11,0x11,0x0A,0x04,0x04,0x04,0x04};
    static const u8 gZ[7] = {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F};
    static const u8 gEq[7]  = {0x00,0x00,0x1F,0x00,0x1F,0x00,0x00};
    static const u8 gMin[7] = {0x00,0x00,0x00,0x1F,0x00,0x00,0x00};
    static const u8 gDot[7] = {0x00,0x00,0x00,0x00,0x00,0x0C,0x0C};
    static const u8 gSla[7] = {0x01,0x01,0x02,0x04,0x08,0x10,0x10};
    static const u8 gCol[7] = {0x00,0x0C,0x0C,0x00,0x0C,0x0C,0x00};
    static const u8 gPct[7] = {0x18,0x19,0x02,0x04,0x08,0x13,0x03};
    static const u8 gPls[7] = {0x00,0x04,0x04,0x1F,0x04,0x04,0x00};
    static const u8 gPar[7] = {0x02,0x04,0x08,0x08,0x08,0x04,0x02};
    static const u8 gQPar[7]= {0x08,0x04,0x02,0x02,0x02,0x04,0x08};
    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    switch (c) {
        case '0': return g0;  case '1': return g1;  case '2': return g2;
        case '3': return g3;  case '4': return g4;  case '5': return g5;
        case '6': return g6;  case '7': return g7;  case '8': return g8;
        case '9': return g9;
        case 'A': return gA;  case 'B': return gB;  case 'C': return gC;
        case 'D': return gD;  case 'E': return gE;  case 'F': return gF;
        case 'G': return gG;  case 'H': return gH;  case 'I': return gI;
        case 'J': return gJ;  case 'K': return gK;  case 'L': return gL;
        case 'M': return gM;  case 'N': return gN;  case 'O': return gO;
        case 'P': return gP;  case 'Q': return gQ;  case 'R': return gR;
        case 'S': return gS;  case 'T': return gT;  case 'U': return gU;
        case 'V': return gV;  case 'W': return gW;  case 'X': return gX;
        case 'Y': return gY;  case 'Z': return gZ;
        case '=': return gEq; case '-': return gMin; case '.': return gDot;
        case '/': return gSla; case ':': return gCol; case '%': return gPct;
        case '+': return gPls; case '(': return gPar; case ')': return gQPar;
        default:  return blank;
    }
}

void tint_draw_text(u8* buf, u32 pitch, u32 w, u32 h, u32 x, u32 y, u32 scale,
                    const char* s, u8 r, u8 g, u8 b, u8 a) {
    for (u32 i = 0; s[i]; i++) {
        const u8* gl = tint_glyph_for(s[i]);
        for (u32 row = 0; row < 7; row++) {
            for (u32 col = 0; col < 5; col++) {
                if (!((gl[row] >> (4 - col)) & 1u)) continue;
                tint_fill_rect(buf, pitch, w, h,
                               x + (i * 6 + col) * scale, y + row * scale,
                               scale, scale, r, g, b, a);
            }
        }
    }
}

// ---------------------------------------------------------------------------
// Readouts
// ---------------------------------------------------------------------------
void tint_draw_readout_soft(u8* buf, u32 pitch, u32 w, u32 h, u32 x, u32 y,
                            const char* line1, const char* line2,
                            u8 floor_v, u8 a8) {
    const u8 glyph_floor = tint_clamp8((int)floor_v + 140);
    // 1px drop shadow in pure-dim pixels (0,0,0,A): same opacity as the tint.
    tint_draw_text(buf, pitch, w, h, x + 2, y + 2, 2, line1, 0, 0, 0, a8);
    tint_draw_text(buf, pitch, w, h, x + 2, y + 20, 2, line2, 0, 0, 0, a8);
    tint_draw_text(buf, pitch, w, h, x, y, 2, line1, glyph_floor, 0, 0, a8);
    tint_draw_text(buf, pitch, w, h, x, y + 18, 2, line2, glyph_floor, 0, 0, a8);
}

void tint_draw_readout_solid(u8* buf, u32 pitch, u32 w, u32 h, u32 x, u32 y,
                             const char* line1, const char* line2) {
    tint_draw_text(buf, pitch, w, h, x + 2, y + 2, 2, line1, 0, 0, 0, 255);
    tint_draw_text(buf, pitch, w, h, x + 2, y + 20, 2, line2, 0, 0, 0, 255);
    tint_draw_text(buf, pitch, w, h, x, y, 2, line1, 255, 255, 255, 255);
    tint_draw_text(buf, pitch, w, h, x, y + 18, 2, line2, 255, 255, 255, 255);
}

// Software alpha-blend of a rectangle over the destination (the screen0
// application layer is content: final pixels must be opaque).  out =
// src*a + dst*(1-a) per channel, alpha forced to 255.
static void blend_rect(u8* buf, u32 pitch, u32 w, u32 h, u32 x0, u32 y0,
                      u32 rw, u32 rh, u8 r, u8 g, u8 b, u8 a) {
    const u32 ia = 255u - a;
    for (u32 y = y0; y < y0 + rh && y < h; y++)
        for (u32 x = x0; x < x0 + rw && x < w; x++) {
            u8* p = buf + (size_t)y * pitch + (size_t)x * 4;
            p[0] = (u8)(((u32)r * a + (u32)p[0] * ia) / 255u);
            p[1] = (u8)(((u32)g * a + (u32)p[1] * ia) / 255u);
            p[2] = (u8)(((u32)b * a + (u32)p[2] * ia) / 255u);
            p[3] = 255;
        }
}

void tint_draw_slider(u8* buf, u32 pitch, u32 w, u32 h, u32 x, u32 y,
                      u32 bar_x, u32 bar_w, u32 bar_h, const char* label, u32 pct255, int enabled) {
    if (pct255 > 255) pct255 = 255;
    // label at x (caller reserves a fixed-width label column); bar at bar_x_off
    tint_draw_text(buf, pitch, w, h, x, y + 1, 2, label, 255, 255, 255, 255);
    u32 bx = bar_x, by = y;
    blend_rect(buf, pitch, w, h, bx, by, bar_w, bar_h, 0, 0, 0, 150);       // translucent chip
    blend_rect(buf, pitch, w, h, bx, by, bar_w, 1, 235, 235, 235, 210);     // outline
    blend_rect(buf, pitch, w, h, bx, by + bar_h - 1, bar_w, 1, 235, 235, 235, 210);
    blend_rect(buf, pitch, w, h, bx, by, 1, bar_h, 235, 235, 235, 210);
    blend_rect(buf, pitch, w, h, bx + bar_w - 1, by, 1, bar_h, 235, 235, 235, 210);
    u32 fw = (bar_w - 2) * pct255 / 255u;
    if (enabled)
        blend_rect(buf, pitch, w, h, bx + 1, by + 1, fw, bar_h - 2, 255, 80, 50, 225);
    else
        blend_rect(buf, pitch, w, h, bx + 1, by + 1, fw, bar_h - 2, 120, 120, 120, 200);
}
