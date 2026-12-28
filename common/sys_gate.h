// sys_gate.h - decides when the persistent tint is allowed on screen.
//
// Pure C with no libnx dependency so the exact state machine can be unit-tested
// on a host PC (tests/test_sys_gate.c).
//
// Modelled on libtesla (libultrahand-nx2/libtesla/source/vi2_backend.cpp) and
// nx2-imgui (src/overlay/system.cpp, src/overlay/hud_gate.h), both proven on
// Switch 2 hardware:
//
// 1. SLEEP / LOCK SCREEN (libtesla lockScreenUp):
//    PowerStateChange value 2 (going to sleep) or 3 (waking up) sets asleep=1.
//    On Switch 2 the lock screen (press 3x / touch to unlock) sits on top of
//    screen0 until unlock and logs NO applet InFocus before unlock, while our
//    m2 override routes screen0 to one process's layer only.  So while asleep=1
//    the tint is OFF (m2 route disabled, layer emptied, screen0 back with am).
//    asleep clears ONLY on a fresh Applet InFocus event (logged once the lock
//    screen is passed), never on wake (Power(3)) and never on a button press.
//    At process start the daemon replays the last ~16-64 log entries (newest
//    decisive entry wins: Power(2|3) -> locked, InFocus -> unlocked) so starting
//    while already unlocked turns tint on immediately, and starting ON the lock
//    screen keeps it off until the user unlocks.
//
// 2. HOME / QUICK SETTINGS / POWER MENU (libtesla hostThreadEntry button logic):
//    - Button down (HOME or POWER): tint hides immediately (hide_until =
//      now + BUTTON_HIDE_MS refreshed each tick while held).  This covers the
//      transition animation and any menu opening.
//    - HOME down edge: closes an already-open menu (sysmenu_open = 0), marks
//      this press can_open_menu = 0 so it never re-opens it.
//      Else (fresh press): after >= SYS_GATE_QS_HOLD_MS (500 ms) of continuous
//      HOME hold, quick settings is flagged open (sysmenu_open = 1).
//    - POWER down edge: closes any open menu, can_open_menu = 0.  Power menu is
//      flagged at >= SYS_GATE_POWER_HOLD_MS (3000 ms) of POWER hold (libtesla
//      kPowerMenuMs; note in practice sleep fires first, and sleep's Power(2)
//      hides us anyway).
//    - While sysmenu_open: tint stays OFF.  It closes on:
//        * B button press edge
//        * touch put down AND lifted outside the panel (x < 797)
//        * HOME or POWER button down edge (handled by the press edge itself)
//        * an applet InFocus event (game or HOME, timestamp > QS open wall sec)
//      For the POWER MENU (libtesla lines 564-574, 3834-3864), close is:
//        * B press edge
//        * A press edge -> closes 700 ms later (libtesla kPowerMenuEndMs)
//        * touch put down AND lifted on the Close row (x 456..824, y 483..558)
//        * HOME / POWER down edge, or sleep (Power 2)
//        * a touch anywhere else does NOT close the power menu
//      Closing applies SYS_GATE_CLOSE_MS (500 ms) settle before tint returns.
//    - Short HOME release with sysmenu_open == 0: tint RETURNS after the press
//      settle (user explicitly wants tint on HOME).
//
// 3. CAPTURE BUTTON: tint hides for SYS_GATE_CAPTURE_MS (600 ms) on press so
//    the system screenshot succeeds without the overlay's screen0 route in it.
// 4. VOLUME OSD: our 0x8001 m2 session replaces system composition while enabled,
//    which hides the 'System Speakers' OSD. On a volume change / key edge we stand
//    m2 down for SYS_GATE_VOLUME_HIDE_MS (2800 ms after last change, so the OSD's
//    own lifetime finishes on system composition), then tint returns by itself.
//    Lock screen (asleep) and Quick Settings (sysmenu_open) rules are unchanged.
#pragma once

#include <stdint.h>

#define SYS_GATE_QS_HOLD_MS        500u
#define SYS_GATE_POWER_HOLD_MS     3000u
#define SYS_GATE_BUTTON_HIDE_MS    350u    // hidden during press + 350 ms transition settle
#define SYS_GATE_CLOSE_MS          500u    // settle after a menu closes
#define SYS_GATE_CAPTURE_MS        600u    // screenshot window off screen
#define SYS_GATE_VOLUME_HIDE_MS    2800u   // hand system composition back for volume OSD
// Poll interval upper bound + OSD fade margin: tint steps aside for this long after
// the last volume change / physical volume-key edge, then returns automatically.

#define SYS_GATE_PANEL_LEFT_X      797     // quick settings panel left edge (of 1280)
#define SYS_GATE_PM_CLOSE_L        456     // power menu 'Close' row bounds (1280x720)
#define SYS_GATE_PM_CLOSE_R        824
#define SYS_GATE_PM_CLOSE_T        483
#define SYS_GATE_PM_CLOSE_B        558
#define SYS_GATE_PM_A_CLOSE_MS     700     // libtesla kPowerMenuEndMs after A press

typedef struct {
    // Focus / lock state (from pdm:qry)
    int asleep;            // 1 from Power(2)/Power(3) until an InFocus event
    int seen_focus;        // saw at least one InFocus applet event
    int game_in_front;     // last non-Launch AppletId_application event was InFocus

    // System menus (quick settings / power menu)
    int sysmenu_open;      // 1 while quick settings or power menu is open
    int power_menu;        // 1 when the open menu is the power menu (not QS)
    uint64_t power_menu_end_ms;  // A pressed in power menu: closes at this tick
    int was_home, a_edge_b, touch_on_pm_close;
    int can_open_menu;
    uint64_t button_since;
    uint64_t hide_until;
    uint64_t vol_hide_until;        // independent of hide_until so HOME/settle never clears it early
    uint64_t sysmenu_opened_at;     // monotonic ms (diagnostics)
    uint64_t sysmenu_opened_wall;   // wall seconds when menu flagged open

    int was_button, was_power, was_capture, was_b, was_touching, touch_outside;
} SysGate;

void sys_gate_init(SysGate* g);

// Feed one play-event log entry:
//   ev_type: 0 = Applet, 2 = PowerStateChange (PdmPlayEventType_*)
//   now_ms:  caller's monotonic clock (for settle timers)
//   ev_wall_sec: event's own wall-clock time (timestamp_user), 0 if N/A
//   value:   for PowerStateChange: power_state_change.value (2 sleep, 3 wake)
//            for Applet: applet.event_type (0 Launch, 1 Exit, 2 InFocus, 3/4 OutOfFocus, 5/6 Exit)
//   applet_id: for Applet: applet.applet_id (1 = application, 2 = overlay, 3 = system menu)
//   program_id: for Applet: reconstructed program id ((u64)pid[0]<<32)|pid[1]
void sys_gate_event(SysGate* g, uint64_t now_ms, uint64_t ev_wall_sec, int ev_type, uint8_t value, uint8_t applet_id, uint64_t program_id);

// Poll buttons/touch once per loop tick. All flags 0/1; touch_x in 0..1280.
void sys_gate_poll(SysGate* g, uint64_t now_ms, uint64_t wall_sec,
                   int home_down, int power_down, int b_down,
                   int touching, int touch_x, int touch_y, int capture_down, int a_down);

// 1 when the tint may be shown (unlocked, not on a system menu, not settling).
int sys_gate_allow(const SysGate* g, uint64_t now_ms);

// Call when a volume change or physical volume-button edge is detected.
// Temporarily stands the tint down (m2 OFF) so the stock 'System Speakers' OSD
// (part of system composition) renders. Never touches asleep or sysmenu_open.
void sys_gate_notify_volume(SysGate* g, uint64_t now_ms);
int sys_gate_volume_hiding(const SysGate* g, uint64_t now_ms);
