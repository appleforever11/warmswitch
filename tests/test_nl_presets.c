// Host unit tests for Night Light temperature presets (16 presets) and slider stepping.
// Run via tests/run_tests.sh
#include <stdio.h>
#include "nl_presets.h"

static int checks = 0, fails = 0;
static void check(int c, const char* m) { checks++; if (!c) { fails++; printf("FAIL: %s\n", m); } }

// Mirror of the simple-view temperature stepping in source/main.c:
static int step_temp(int cur_idx, int warmer) {
    int next = warmer ? cur_idx + 1 : cur_idx - 1;
    if (next < 0) next = 0;
    if (next >= NL_PRESET_COUNT) next = NL_PRESET_COUNT - 1;
    return next;
}

int main(void) {
    check(NL_PRESET_COUNT == 16, "16 presets total (8 Android + 8 extra-warm)");
    check(nl_preset_k[0] == 4082 && nl_preset_k[7] == 2596, "first 8 span 4082..2596 K (Android range)");
    check(nl_preset_k[5] == 2850, "index 5 is 2850 K (Android default)");
    check(NL_PRESET_DEFAULT_INDEX == 5, "NL_PRESET_DEFAULT_INDEX is 5");
    check(nl_preset_k[15] == 1000 && nl_preset_k[8] == 2400, "8 extra-warm below 2596 K down to 1000 K");
    for (int i = 1; i < NL_PRESET_COUNT; i++) {
        check(nl_preset_k[i] < nl_preset_k[i-1], "Kelvin strictly decreases toward warm end");
        check(nl_preset_a[i] >= nl_preset_a[i-1], "Alpha non-decreasing toward warm end");
        check(nl_preset_f[i] >= nl_preset_f[i-1], "Red Floor non-decreasing toward warm end");
        check(nl_preset_f[i] <= 18, "Red Floor stays low (<=18, avoids violet)");
    }
    check(step_temp(0, 1) == 1, "warmer from 4082K -> 3800K");
    check(step_temp(1, 0) == 0, "cooler from 3800K -> 4082K");
    check(step_temp(0, 0) == 0, "clamped at coolest end (4082K)");
    check(step_temp(15, 1) == 15, "clamped at warmest end (1000K)");
    check(nl_preset_match(18, 11) == NL_PRESET_DEFAULT_INDEX, "config (18,11) resolves to 2850K preset");
    check(nl_preset_match(0, 60) == -1, "user custom (0,60) resolves to -1 (CUSTOM)");
    int steps = 0, cur = NL_PRESET_DEFAULT_INDEX;
    while (step_temp(cur, 1) != cur) { cur = step_temp(cur, 1); steps++; }
    check(steps == 10 && cur == 15, "from default 2850K (index 5) 10 steps to 1000K (index 15)");
    printf("%d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
