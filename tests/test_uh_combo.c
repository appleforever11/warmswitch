// test_uh_combo.c - unit tests for common/uh_combo.h (Ultrahand open-combo parsing).
#include <stdio.h>
#include "uh_combo.h"

static int s_fails = 0;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL line %d: %s\n", __LINE__, #cond); ++s_fails; } } while (0)

int main(void) {
    // 1. Default Ultrahand combo.
    CHECK(uh_combo_from_text("ZL+ZR+DDOWN") == (HidNpadButton_ZL | HidNpadButton_ZR | HidNpadButton_Down));
    // 2. The stock secondary combo.
    CHECK(uh_combo_from_text("L+DDOWN+RS") == (HidNpadButton_L | HidNpadButton_Down | HidNpadButton_StickR));
    // 3. Order-independent, plus-separated, arbitrary count.
    CHECK(uh_combo_from_text("DDOWN+ZL+ZR") == (HidNpadButton_ZL | HidNpadButton_ZR | HidNpadButton_Down));
    CHECK(uh_combo_from_text("A") == HidNpadButton_A);
    // 4. Whitespace tolerated around tokens.
    CHECK(uh_combo_from_text(" ZL + ZR ") == (HidNpadButton_ZL | HidNpadButton_ZR));
    // 5. Empty / garbage yields 0 (no combo), never a phantom button.
    CHECK(uh_combo_from_text("") == 0);
    CHECK(uh_combo_from_text("NOTABUTTON") == 0);
    CHECK(uh_combo_from_text("ZL+NOTABUTTON") == 0);   // whole combo invalid if any token unknown
    CHECK(uh_combo_from_text(NULL) == 0);
    // 6. The HidNpadButton values match libnx (sanity on the bit positions).
    CHECK(HidNpadButton_ZL == (1ULL << 8));
    CHECK(HidNpadButton_ZR == (1ULL << 9));

    if (!s_fails) printf("test_uh_combo: all checks passed\n");
    return s_fails ? 1 : 0;
}
