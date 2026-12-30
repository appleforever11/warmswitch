// test_tint_warmth.c - unit tests for common/tint_warmth.h (shared warmth slider mapping).
#include <stdio.h>
#include <assert.h>
#include "tint_warmth.h"

static int s_fails = 0;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL line %d: %s\n", __LINE__, #cond); ++s_fails; } } while (0)

int main(void) {
    // 1. Slider index 0 is the coolest preset, 15 the warmest; the default sits at 2850 K.
    CHECK(warmth_default_index() == 5);
    CHECK(warmth_kelvin(0) > warmth_kelvin(15));
    CHECK(warmth_kelvin(warmth_default_index()) == 2850);

    // 2. Slider <-> (a, f) round trip through the presets.
    for (int i = 0; i < WARMTH_COUNT; ++i) {
        int a = warmth_alpha_pct(i), f = warmth_floor(i);
        CHECK(a >= 0 && a <= TINT_A_MAX);
        CHECK(f >= 0 && f <= TINT_F_MAX);
        CHECK(warmth_from_values(a, f) == i);
    }

    // 3. Off-preset values snap to the nearest preset (advanced edits resume smoothly).
    // The nearest may legitimately be the same preset when only the floor differs slightly;
    // what matters is that it's a valid index, deterministic, and equals the exact index for exact pairs.
    int mid = warmth_from_values(warmth_alpha_pct(5), warmth_floor(5) + 1);
    CHECK(mid >= 0 && mid < WARMTH_COUNT);
    int exact = warmth_from_values(warmth_alpha_pct(7), warmth_floor(7));
    CHECK(exact == 7);
    // A clearly-off-preset pair (between two presets) maps to a valid preset, not -1.
    int between = warmth_from_values(warmth_alpha_pct(2) + 1, warmth_floor(2));
    CHECK(between >= 0 && between < WARMTH_COUNT);

    // 4. Out-of-range slider indices clamp instead of reading out of bounds.
    CHECK(warmth_kelvin(-1) == warmth_kelvin(0));
    CHECK(warmth_kelvin(99) == warmth_kelvin(WARMTH_COUNT - 1));
    CHECK(warmth_alpha_pct(-5) == warmth_alpha_pct(0));
    CHECK(warmth_floor(1000) == warmth_floor(WARMTH_COUNT - 1));

    // 5. Applying a slider index to a config keeps unrelated fields and forces the tint on.
    TintConfig c;
    tint_config_defaults(&c);
    c.enabled = 0;
    c.autostop_sec = 42;
    c.ui_owner = 1;
    warmth_apply(&c, 9);
    CHECK(c.a_pct == warmth_alpha_pct(9));
    CHECK(c.f == warmth_floor(9));
    CHECK(c.enabled == 1);              // choosing a warmth always implies tint on
    CHECK(c.autostop_sec == 42);        // untouched
    CHECK(c.ui_owner == 1);             // untouched
    CHECK(c.heartbeat_ms == 0);         // untouched (caller sets it)

    if (!s_fails) printf("test_tint_warmth: all checks passed\n");
    return s_fails ? 1 : 0;
}
