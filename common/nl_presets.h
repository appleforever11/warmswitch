// nl_presets.h - the 16 Night Light temperature presets, shared by the UI and docs.
//
// Indices 0..7: the original 8 temperatures (4082 K down to 2596 K; index 5 =
// 2850 K is Android Night Light's default).
// Indices 8..15: 8 extra-warm temperatures below 2596 K down to 1000 K, for
// people who like it really warm.
//
// Slider order: index 0 = coolest (left end of bar), index 15 = warmest (right).
// (Alpha, Red Floor) curve: Alpha leads (12% -> 48%) while Red Floor stays low
// and rises gently (8 -> 18).  Keeping Red Floor well below Alpha is what stops
// blue pixels from turning violet under out = (F,0,0) + dst*(1-A), and keeps
// black levels deep (F = 8..18 out of 255 instead of 21..49 which went plum).
#pragma once

#include <switch.h>

#define NL_PRESET_COUNT          16
#define NL_PRESET_DEFAULT_INDEX  5     // 2850 K (Android Night Light default)

static const int nl_preset_k[NL_PRESET_COUNT] = {
    4082, 3800, 3500, 3200, 3000, 2850, 2700, 2596,
    2400, 2200, 2000, 1800, 1600, 1400, 1200, 1000
};
static const u8 nl_preset_a[NL_PRESET_COUNT] = {
    12, 13, 14, 15, 17, 18, 19, 20,
    22, 24, 27, 30, 34, 38, 43, 48
};
static const u8 nl_preset_f[NL_PRESET_COUNT] = {
    8, 8, 9, 9, 10, 11, 11, 12,
    12, 13, 14, 15, 15, 16, 17, 18
};

// Return the preset index matching (a_pct, f), or -1 for a custom pair.
static inline int nl_preset_match(int a_pct, int f) {
    for (int i = 0; i < NL_PRESET_COUNT; i++)
        if (nl_preset_a[i] == (u8)a_pct && nl_preset_f[i] == (u8)f) return i;
    return -1;
}

// Nearest preset by Alpha/Red Floor distance (used to resume stepping from a
// custom Advanced setting without jumping to a fixed default).
static inline int nl_preset_nearest(int a_pct, int f) {
    int best = NL_PRESET_DEFAULT_INDEX, best_d = 0x7fffffff;
    for (int i = 0; i < NL_PRESET_COUNT; i++) {
        int da = nl_preset_a[i] - a_pct; if (da < 0) da = -da;
        int df = nl_preset_f[i] - f;     if (df < 0) df = -df;
        int d = da * 3 + df * 2;
        if (d < best_d) { best_d = d; best = i; }
    }
    return best;
}
