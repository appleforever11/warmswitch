// uh_combo.h - parse Ultrahand's open-combo string ("/config/ultrahand/config.ini"
// key_combo / mode_combos, e.g. "ZL+ZR+DDOWN") into a HidNpadButton_* bitmask.
// Names match libultrahand's KEYS_INFO table (tsl_utils.cpp).
#pragma once

#include <string.h>
#include <switch.h>

#ifdef __cplusplus
extern "C" {
#endif

// Returns the OR of HidNpadButton_* for a "+-joined combo string, or 0 if the
// string is empty or any token is unrecognized. Whitespace is ignored.
static inline u64 uh_combo_from_text(const char* s) {
    if (!s || !*s) return 0;
    u64 mask = 0;
    char token[24];
    while (*s) {
        // collect one token up to '+' or end
        size_t n = 0;
        while (*s && *s != '+') {
            if (*s != ' ' && *s != '\t' && *s != '\r' && *s != '\n') {
                if (n + 1 < sizeof(token)) token[n++] = *s;
            }
            ++s;
        }
        token[n] = 0;
        if (*s == '+') ++s;
        if (n == 0) continue;   // tolerate "ZL++ZR" / trailing '+'

        u64 bit = 0;
        if      (!strcmp(token, "L"))      bit = HidNpadButton_L;
        else if (!strcmp(token, "R"))      bit = HidNpadButton_R;
        else if (!strcmp(token, "ZL"))     bit = HidNpadButton_ZL;
        else if (!strcmp(token, "ZR"))     bit = HidNpadButton_ZR;
        else if (!strcmp(token, "SL") || !strcmp(token, "ANYSL"))  bit = HidNpadButton_AnySL;
        else if (!strcmp(token, "SR") || !strcmp(token, "ANYSR"))  bit = HidNpadButton_AnySR;
        else if (!strcmp(token, "DLEFT") || !strcmp(token, "LEFT"))  bit = HidNpadButton_Left;
        else if (!strcmp(token, "DUP")   || !strcmp(token, "UP"))    bit = HidNpadButton_Up;
        else if (!strcmp(token, "DRIGHT")|| !strcmp(token, "RIGHT")) bit = HidNpadButton_Right;
        else if (!strcmp(token, "DDOWN") || !strcmp(token, "DOWN"))  bit = HidNpadButton_Down;
        else if (!strcmp(token, "A"))      bit = HidNpadButton_A;
        else if (!strcmp(token, "B"))      bit = HidNpadButton_B;
        else if (!strcmp(token, "X"))      bit = HidNpadButton_X;
        else if (!strcmp(token, "Y"))      bit = HidNpadButton_Y;
        else if (!strcmp(token, "LS") || !strcmp(token, "LSTICK"))   bit = HidNpadButton_StickL;
        else if (!strcmp(token, "RS") || !strcmp(token, "RSTICK"))   bit = HidNpadButton_StickR;
        else if (!strcmp(token, "MINUS"))  bit = HidNpadButton_Minus;
        else if (!strcmp(token, "PLUS"))   bit = HidNpadButton_Plus;
        else return 0;   // unknown token: the whole combo is unusable
        mask |= bit;
    }
    return mask;
}

#ifdef __cplusplus
}
#endif
