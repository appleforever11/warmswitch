// tint_warmth.h - the ONE mapping between a "warmth" slider and the Night Light
// presets, shared by warmswitch-ctl.nro and the Ultrahand overlay (.ovl).
//
// The slider is just an index 0..15 over nl_presets.h (index 0 = coolest,
// 15 = warmest).  Both UIs use this header so the warmth a user picks in
// Ultrahand and the temperature shown in the ctl app always agree.
#pragma once

#include "nl_presets.h"
#include "tint_config.h"

#define WARMTH_COUNT NL_PRESET_COUNT

static inline int warmth_default_index(void) { return NL_PRESET_DEFAULT_INDEX; }

static inline int warmth_clamp_index(int i) {
    if (i < 0) return 0;
    if (i >= WARMTH_COUNT) return WARMTH_COUNT - 1;
    return i;
}

// Temperature label in Kelvin for a slider index (clamped).
static inline int warmth_kelvin(int i)      { return nl_preset_k[warmth_clamp_index(i)]; }
// Alpha (dim) percent and red floor for a slider index (clamped).
static inline int warmth_alpha_pct(int i)   { return nl_preset_a[warmth_clamp_index(i)]; }
static inline int warmth_floor(int i)       { return nl_preset_f[warmth_clamp_index(i)]; }

// Which slider position corresponds to an (a_pct, f) pair?  An exact preset
// match returns that index; a custom pair snaps to the nearest preset so the
// slider resumes stepping smoothly from an Advanced edit.
static inline int warmth_from_values(int a_pct, int f) {
    const int exact = nl_preset_match(a_pct, f);
    return exact >= 0 ? exact : nl_preset_nearest(a_pct, f);
}

// Apply a slider index to a config: sets a/f from the preset and turns the tint
// on (choosing a warmth is an explicit "I want the tint" gesture; there is no
// separate tint on/off flag anymore - the plugin's enable/disable is the only
// on/off).  Other config fields (autostop_sec, ui_owner, heartbeat) are left
// alone for the caller to manage.
static inline void warmth_apply(TintConfig* c, int i) {
    if (!c) return;
    const int k = warmth_clamp_index(i);
    c->a_pct   = nl_preset_a[k];
    c->f       = nl_preset_f[k];
    c->enabled = 1;
}
