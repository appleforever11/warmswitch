#include "sys_gate.h"
#include <string.h>

// PdmPlayEventType values from switch/services/pdm.h
#define EV_TYPE_APPLET   0
#define EV_TYPE_POWER    2

// PdmAppletEventType values
#define AP_IN_FOCUS      2

#define APPLET_ID_APPLICATION 1
#define POWER_STATE_SLEEP     2
#define POWER_STATE_WAKE      3

void sys_gate_init(SysGate* g) {
    memset(g, 0, sizeof(*g));
    g->asleep = 1;          // safe default until first play-log replay / InFocus
    g->game_in_front = 1;
    g->can_open_menu = 0;
}

static int is_home_program(uint64_t pid) {
    uint32_t hi = (uint32_t)(pid >> 32);
    uint32_t lo = (uint32_t)(pid & 0xffffffffu);
    if (lo == 0x04000000u || lo == 0x01000000u) { uint32_t t = hi; hi = lo; lo = t; }
    if (hi != 0x04000000u && hi != 0x01000000u) return 0;
    if (lo == 0x0072u) return 1;   // adraw (Switch 2 HOME layer host)
    if (lo == 0x1000u) return 1;   // qlaunch ONLY (0x100C overlayDisp, 0x1008 swkbd etc are NOT HOME)
    return 0;
}

void sys_gate_event(SysGate* g, uint64_t now_ms, uint64_t ev_wall_sec, int ev_type, uint8_t value, uint8_t applet_id, uint64_t program_id) {
    if (ev_type == EV_TYPE_POWER) {
        if (value == POWER_STATE_SLEEP || value == POWER_STATE_WAKE) {
            g->asleep = 1;
            if (value == POWER_STATE_SLEEP) { g->sysmenu_open = 0; g->power_menu = 0; }  // sleep dismisses menus
        }
        return;
    }
    if (ev_type != EV_TYPE_APPLET) return;

    if (value == AP_IN_FOCUS) {
        // Nothing receives InFocus before the lock screen is passed on Switch 2.
        g->asleep = 0;
        g->seen_focus = 1;
        // libtesla: game/HOME returning to focus after QS opened closes QS
        // (e.g. Close button in QS, launching something from QS, or touch-A
        // return to game from HOME).  Uses the event's OWN wall timestamp
        // strictly newer than qsOpenSec so historical InFocus entries in a
        // replay batch never close a just-opened menu.  overlayDisp (0x100C)
        // and other LibraryApplets do not match is_home_program().
        if (g->sysmenu_open && (applet_id == APPLET_ID_APPLICATION || is_home_program(program_id)) &&
            (ev_wall_sec ? (ev_wall_sec > g->sysmenu_opened_wall) : (now_ms > g->sysmenu_opened_at))) {
            g->sysmenu_open = 0;
            g->power_menu = 0;
            if (g->hide_until < now_ms + SYS_GATE_CLOSE_MS)
                g->hide_until = now_ms + SYS_GATE_CLOSE_MS;
        }
        if (applet_id == APPLET_ID_APPLICATION) g->game_in_front = 1;
    } else if (applet_id == APPLET_ID_APPLICATION) {
        // nx2-imgui System_FindFocus: any non-Launch application event clears in_front.
        g->game_in_front = 0;
    }
}

void sys_gate_poll(SysGate* g, uint64_t now_ms, uint64_t wall_sec,
                   int home_down, int power_down, int b_down,
                   int touching, int touch_x, int touch_y, int capture_down, int a_down) {
    // Screenshot button: system capture fails while our m2 route is up.
    if (capture_down && !g->was_capture) {
        if (g->hide_until < now_ms + SYS_GATE_CAPTURE_MS) g->hide_until = now_ms + SYS_GATE_CAPTURE_MS;
    }
    g->was_capture = capture_down ? 1 : 0;

    home_down  = home_down ? 1 : 0;
    power_down = power_down ? 1 : 0;
    b_down     = b_down ? 1 : 0;
    a_down     = a_down ? 1 : 0;
    touching   = touching ? 1 : 0;

    // -- Power button (libtesla lines 3541-3565) --
    // Down edge (handled in unified button block below) closes any open menu and
    // anchors button_since; hold >= 3000 ms opens the power menu.
    // -- HOME button (libtesla lines 3588-3620) --
    // Down edge closes an open menu and marks this press as closing (never re-opens).
    // Fresh hold >= 500 ms without an intervening press opens quick settings.
    if ((home_down || power_down) && !g->was_button) {
        g->button_since = now_ms;
        if (g->sysmenu_open) {
            // This press closed a menu: holding it down must not re-open one.
            g->sysmenu_open = 0;
            g->power_menu = 0;
            g->power_menu_end_ms = 0;
            g->can_open_menu = 0;
            if (g->hide_until < now_ms + SYS_GATE_BUTTON_HIDE_MS)
                g->hide_until = now_ms + SYS_GATE_BUTTON_HIDE_MS;
        } else {
            g->can_open_menu = home_down && !power_down;
        }
    }
    if (home_down && !power_down) {
        if (g->can_open_menu && now_ms - g->button_since >= SYS_GATE_QS_HOLD_MS) {
            g->sysmenu_open = 1;
            g->power_menu = 0;
            g->sysmenu_opened_at = now_ms;
            g->sysmenu_opened_wall = wall_sec;
            g->can_open_menu = 0;
            g->was_b = 1;            // libtesla qsPrevB = true: B held during open doesn't close
        }
    }
    if (power_down && now_ms - g->button_since >= SYS_GATE_POWER_HOLD_MS && !g->sysmenu_open) {
        g->sysmenu_open = 1;
        g->power_menu = 1;
        g->sysmenu_opened_at = now_ms;
        g->sysmenu_opened_wall = wall_sec;
        g->power_menu_end_ms = 0;
        g->was_b = 1;                // qsPrevB = powerPrevA = true on open
        g->a_edge_b = 1;
        g->can_open_menu = 0;
    }

    if (home_down || power_down) {
        g->hide_until = now_ms + SYS_GATE_BUTTON_HIDE_MS;   // hidden while held + 350 ms
    }
    g->was_home  = home_down;
    g->was_power = power_down;
    g->was_button = home_down || power_down;

    // -- Close rules while a menu is open and buttons are not held down --
    if (g->sysmenu_open && !home_down && !power_down) {
        const int b_edge = b_down && !g->was_b;
        const int a_edge = a_down && !g->a_edge_b;

        if (b_edge) {
            g->sysmenu_open = 0;
            g->power_menu = 0;
            g->power_menu_end_ms = 0;
            g->hide_until = now_ms + SYS_GATE_CLOSE_MS;
        } else if (g->power_menu) {
            // Power menu: A press closes after 700 ms; Close-row tap closes; other touch doesn't.
            if (a_edge && !g->power_menu_end_ms)
                g->power_menu_end_ms = now_ms + SYS_GATE_PM_A_CLOSE_MS;
            if (touching) {
                if (!g->was_touching) {
                    g->touch_on_pm_close =
                        (touch_x >= SYS_GATE_PM_CLOSE_L && touch_x <= SYS_GATE_PM_CLOSE_R &&
                         touch_y >= SYS_GATE_PM_CLOSE_T && touch_y <= SYS_GATE_PM_CLOSE_B);
                } else {
                    if (!(touch_x >= SYS_GATE_PM_CLOSE_L && touch_x <= SYS_GATE_PM_CLOSE_R &&
                          touch_y >= SYS_GATE_PM_CLOSE_T && touch_y <= SYS_GATE_PM_CLOSE_B))
                        g->touch_on_pm_close = 0;
                }
            } else if (g->was_touching) {
                if (g->touch_on_pm_close) {
                    g->sysmenu_open = 0;
                    g->power_menu = 0;
                    g->power_menu_end_ms = 0;
                    g->hide_until = now_ms + SYS_GATE_CLOSE_MS;
                }
                g->touch_on_pm_close = 0;
            }
            if (g->power_menu_end_ms && now_ms >= g->power_menu_end_ms) {
                g->sysmenu_open = 0;
                g->power_menu = 0;
                g->power_menu_end_ms = 0;
                g->hide_until = now_ms + SYS_GATE_CLOSE_MS;
            }
        } else {
            // Quick settings: touch put down AND lifted outside the panel (x < 797).
            if (touching) {
                if (!g->was_touching) g->touch_outside = (touch_x < SYS_GATE_PANEL_LEFT_X);
                else if (touch_x >= SYS_GATE_PANEL_LEFT_X) g->touch_outside = 0;
            } else if (g->was_touching) {
                if (g->touch_outside) {
                    g->sysmenu_open = 0;
                    g->power_menu = 0;
                    g->hide_until = now_ms + SYS_GATE_CLOSE_MS;
                }
                g->touch_outside = 0;
            }
        }
    }
    g->was_b = b_down;
    g->a_edge_b = a_down;
    g->was_touching = touching;
    if (!touching && !g->sysmenu_open) { g->touch_outside = 0; g->touch_on_pm_close = 0; }
}

int sys_gate_allow(const SysGate* g, uint64_t now_ms) {
    if (g->asleep) return 0;
    if (g->sysmenu_open) return 0;
    if (now_ms < g->hide_until) return 0;
    if (now_ms < g->vol_hide_until) return 0;
    return 1;
}

void sys_gate_notify_volume(SysGate* g, uint64_t now_ms) {
    g->vol_hide_until = now_ms + SYS_GATE_VOLUME_HIDE_MS;
}

int sys_gate_volume_hiding(const SysGate* g, uint64_t now_ms) {
    return (!g->asleep && !g->sysmenu_open && now_ms < g->vol_hide_until) ? 1 : 0;
}
