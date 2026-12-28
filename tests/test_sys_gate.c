// Host unit tests for the plugin's lock-screen / system-menu gate (sys_gate.c).
// Build & run:
//   gcc -Wall -Wextra -O2 -Icommon tests/test_sys_gate.c common/sys_gate.c -o /tmp/test_sys_gate
//   /tmp/test_sys_gate
#include <stdio.h>
#include "sys_gate.h"

static int checks = 0, failures = 0;
static void check(int cond, const char* msg) {
    checks++;
    if (!cond) { failures++; printf("FAIL: %s\n", msg); }
}

#define EV_APPLET 0
#define EV_POWER  2
#define IN_FOCUS  2
#define OUT_FOCUS 3
#define LAUNCH    0
#define APP_GAME  1
#define APP_HOME  3     // AppletId_SystemAppletMenu = 3 (HOME/qlaunch); adraw uses prog id

static const uint64_t GAME_TID = 0x0000000100000000ULL;

static uint64_t g_wclock = 1000;
static void ev(SysGate* g, uint64_t t, int type, int val, int aid) {
    // Advance test wall clock per event so successive events are strictly ordered.
    g_wclock += 2;
    sys_gate_event(g, t, g_wclock, type, (uint8_t)val, (uint8_t)aid,
                   aid == APP_GAME ? GAME_TID : (aid == APP_HOME ? 0x0400000000001000ULL : 0));
}

int main(void) {
    SysGate g;
    uint64_t t = 10000;

    // 1) Initial state: hidden until play-log replay / first InFocus.
    sys_gate_init(&g);
    check(!sys_gate_allow(&g, t), "no tint before any InFocus has been seen (no guessing at boot)");

    // Replay of recent log with InFocus (daemon starts while game is in front).
    ev(&g, t, EV_APPLET, LAUNCH, APP_GAME);
    ev(&g, t + 1, EV_APPLET, IN_FOCUS, APP_GAME);
    sys_gate_poll(&g, t + 10, g_wclock, 0, 0, 0, 0, 0, 300, 0, 0);
    check(sys_gate_allow(&g, t + 10), "tint on in game after replay sees InFocus");
    check(g.game_in_front == 1, "game_in_front tracked");

    // 2) Short HOME press: hidden during press + 350 ms settle, then tint RETURNS ON HOME.
    for (uint64_t ms = 0; ms < 300; ms += 50) {
        t += 50;
        sys_gate_poll(&g, t, g_wclock, 1, 0, 0, 0, 0, 300, 0, 0);
        check(!sys_gate_allow(&g, t), "short HOME press hidden during press");
    }
    sys_gate_poll(&g, t + 50, g_wclock, 0, 0, 0, 0, 0, 300, 0, 0); t += 50;
    ev(&g, t, EV_APPLET, OUT_FOCUS, APP_GAME);
    ev(&g, t + 1, EV_APPLET, IN_FOCUS, APP_HOME);
    t += 20;
    check(!sys_gate_allow(&g, t), "still settling 20 ms after HOME release (no menu flagged open)");
    check(g.sysmenu_open == 0, "short HOME press does NOT flag quick settings open");
    t += 400;   // past 350 ms post-release settle
    sys_gate_poll(&g, t, g_wclock, 0, 0, 0, 0, 0, 300, 0, 0);
    check(sys_gate_allow(&g, t), "tint RETURNS on HOME once settle passes (user wants tint on HOME)");
    check(g.game_in_front == 0, "game_in_front false on HOME");

    // 3) Power button sleep -> wake to lock screen -> stays off until unlock InFocus.
    t += 100;
    sys_gate_poll(&g, t, g_wclock, 0, 1, 0, 0, 0, 300, 0, 0);
    check(!sys_gate_allow(&g, t), "power button press hides tint immediately (before sleep log)");
    t += 40;
    ev(&g, t, EV_POWER, 2, 0);
    t += 100;
    check(!sys_gate_allow(&g, t), "tint off while asleep");
    sys_gate_poll(&g, t, g_wclock, 0, 0, 0, 0, 0, 300, 0, 0);
    ev(&g, t, EV_POWER, 3, 0);
    t += 200;
    check(!sys_gate_allow(&g, t), "tint STILL off on lock screen after Power(3) wake");
    t += 10000;
    sys_gate_poll(&g, t, g_wclock, 0, 0, 0, 0, 0, 300, 0, 0);
    check(!sys_gate_allow(&g, t), "tint STILL off on lock screen 10 s after wake");
    // Touching the lock-screen button three times to unlock:
    sys_gate_poll(&g, t, g_wclock, 0, 0, 0, 1, 600, 300, 0, 0);
    sys_gate_poll(&g, t + 50, g_wclock, 0, 0, 0, 0, 0, 300, 0, 0);
    check(!sys_gate_allow(&g, t + 50), "tint still off on lock screen while touching unlock button");
    ev(&g, t + 200, EV_APPLET, IN_FOCUS, APP_HOME);
    t += 250;
    sys_gate_poll(&g, t, g_wclock, 0, 0, 0, 0, 0, 300, 0, 0);
    check(sys_gate_allow(&g, t), "tint returns AFTER unlock InFocus");
    check(g.game_in_front == 0, "HOME in front after unlock (not stale game)");

    // 4) Daemon started fresh WHILE console is on the lock screen.
    {
        SysGate fresh;
        sys_gate_init(&fresh);
        uint64_t ft = 50000;
        ev(&fresh, ft, EV_APPLET, IN_FOCUS, APP_GAME);   // older focus before sleep
        ev(&fresh, ft + 100, EV_POWER, 2, 0);            // sleep entry
        ev(&fresh, ft + 5000, EV_POWER, 3, 0);           // wake
        sys_gate_poll(&fresh, ft + 5100, g_wclock, 0, 0, 0, 0, 0, 300, 0, 0);
        check(!sys_gate_allow(&fresh, ft + 5100), "daemon started ON lock screen stays hidden (replay sees sleep/wake last)");
        ev(&fresh, ft + 15000, EV_APPLET, IN_FOCUS, APP_GAME); // user unlocks
        sys_gate_poll(&fresh, ft + 15100, g_wclock, 0, 0, 0, 0, 0, 300, 0, 0);
        check(sys_gate_allow(&fresh, ft + 15100), "tint shows once user unlocks after daemon started locked");
    }

    // 5) Long HOME hold -> quick settings opens, tint hides; B closes it -> tint returns.
    t += 1000;
    sys_gate_poll(&g, t, g_wclock, 1, 0, 0, 0, 0, 300, 0, 0);
    sys_gate_poll(&g, t + 400, g_wclock, 1, 0, 0, 0, 0, 300, 0, 0);
    sys_gate_poll(&g, t + 450, g_wclock, 1, 0, 0, 0, 0, 300, 0, 0);
    check(g.sysmenu_open == 0 && !sys_gate_allow(&g, t + 450), "450 ms into HOME hold: SettleMs hides tint, menu not flagged open yet");
    sys_gate_poll(&g, t + 550, g_wclock, 1, 0, 0, 0, 0, 300, 0, 0);
    check(!sys_gate_allow(&g, t + 550), "quick settings open on HOME hold >= 500 ms: tint OFF");
    sys_gate_poll(&g, t + 700, g_wclock, 0, 0, 0, 0, 0, 300, 0, 0);
    check(!sys_gate_allow(&g, t + 700), "quick settings still open after release: tint OFF");
    sys_gate_poll(&g, t + 900, g_wclock, 0, 0, 1, 0, 0, 300, 0, 0);
    check(!sys_gate_allow(&g, t + 900), "closing edge hides tint during settle");
    sys_gate_poll(&g, t + 1000, g_wclock, 0, 0, 0, 0, 0, 300, 0, 0);
    t += 1600; // > CloseMs after close
    sys_gate_poll(&g, t, g_wclock, 0, 0, 0, 0, 0, 300, 0, 0);
    check(sys_gate_allow(&g, t), "tint back on after quick settings closed with B");

    // 6) Press that closes a menu never re-opens it while held.
    t += 1000;
    sys_gate_poll(&g, t, g_wclock, 1, 0, 0, 0, 0, 300, 0, 0);
    sys_gate_poll(&g, t + 600, g_wclock, 1, 0, 0, 0, 0, 300, 0, 0);
    check(g.sysmenu_open, "QS open again");
    sys_gate_poll(&g, t + 700, g_wclock, 0, 0, 0, 0, 0, 300, 0, 0);
    sys_gate_poll(&g, t + 900, g_wclock, 1, 0, 0, 0, 0, 300, 0, 0);
    check(!g.sysmenu_open, "HOME press closes open QS");
    sys_gate_poll(&g, t + 2000, g_wclock, 1, 0, 0, 0, 0, 300, 0, 0);
    check(!g.sysmenu_open, "press that closed QS never re-opens it while held");
    sys_gate_poll(&g, t + 2100, g_wclock, 0, 0, 0, 0, 0, 300, 0, 0);

    // 7) Touch outside quick settings panel (x < 797) closes it and returns tint.
    sys_gate_poll(&g, t + 3000, g_wclock, 1, 0, 0, 0, 0, 300, 0, 0);
    sys_gate_poll(&g, t + 3600, g_wclock, 1, 0, 0, 0, 0, 300, 0, 0);
    sys_gate_poll(&g, t + 3700, g_wclock, 0, 0, 0, 0, 0, 300, 0, 0);
    check(g.sysmenu_open, "QS open before touch");
    sys_gate_poll(&g, t + 3800, g_wclock, 0, 0, 0, 1, 500, 300, 0, 0);
    sys_gate_poll(&g, t + 3900, g_wclock, 0, 0, 0, 0, 0, 300, 0, 0);
    check(!g.sysmenu_open, "touch outside panel closed QS");
    t = t + 3900 + 600;
    sys_gate_poll(&g, t, g_wclock, 0, 0, 0, 0, 0, 300, 0, 0);
    check(sys_gate_allow(&g, t), "tint back after touch-outside close + settle");

    // 8) Touch INSIDE panel (Close button on power menu) -> HOME/app InFocus closes QS after delay.
    sys_gate_poll(&g, t, g_wclock, 1, 0, 0, 0, 0, 300, 0, 0);
    sys_gate_poll(&g, t + 600, g_wclock, 1, 0, 0, 0, 0, 300, 0, 0);
    sys_gate_poll(&g, t + 700, g_wclock, 0, 0, 0, 0, 0, 300, 0, 0);
    check(g.sysmenu_open, "QS open before Close tap");
    sys_gate_poll(&g, t + 800, g_wclock, 0, 0, 0, 1, 900, 300, 0, 0);
    sys_gate_poll(&g, t + 900, g_wclock, 0, 0, 0, 0, 0, 300, 0, 0);
    check(g.sysmenu_open, "touch inside quick settings panel keeps tint hidden while tapped");
    t += 2300;
    ev(&g, t, EV_APPLET, IN_FOCUS, APP_HOME); // Close returns focus to HOME
    check(!g.sysmenu_open, "HOME InFocus after QS opened closes QS (Close button case)");
    ev(&g, t + 2300, EV_APPLET, IN_FOCUS, APP_GAME);

    // 9) Sleep via Home Menu sleep option (no power button press):
    t += 2000; // past 3s SettleMs after last button press
    sys_gate_poll(&g, t, g_wclock, 0, 0, 0, 0, 0, 300, 0, 0);
    check(sys_gate_allow(&g, t), "baseline on before menu-sleep");
    ev(&g, t + 20, EV_POWER, 2, 0);
    sys_gate_poll(&g, t + 30, g_wclock, 0, 0, 0, 0, 0, 300, 0, 0);
    check(!sys_gate_allow(&g, t + 30), "Power(2) from menu sleep hides tint with no power button press");
    ev(&g, t + 5000, EV_POWER, 3, 0);
    check(!sys_gate_allow(&g, t + 5200), "still hidden on lock screen after menu sleep");
    ev(&g, t + 9000, EV_APPLET, IN_FOCUS, APP_GAME);
    sys_gate_poll(&g, t + 9050, g_wclock, 0, 0, 0, 0, 0, 300, 0, 0);
    check(sys_gate_allow(&g, t + 9050), "tint back on unlock after menu sleep");

    // 10) Leaving HOME back to game updates game_in_front.
    ev(&g, t + 10000, EV_APPLET, OUT_FOCUS, APP_GAME);
    ev(&g, t + 10010, EV_APPLET, IN_FOCUS, APP_HOME);
    check(g.game_in_front == 0, "HOME in front");
    ev(&g, t + 20000, EV_APPLET, IN_FOCUS, APP_GAME);
    check(g.game_in_front == 1, "game back in front via play log (touch/A return to game)");


    // 11) Capture button briefly hides tint (600 ms), then restores without any log event.
    t += 1000;
    sys_gate_poll(&g, t, g_wclock, 0, 0, 0, 0, 0, 300, 1, 0);
    check(!sys_gate_allow(&g, t), "capture button press hides tint immediately");
    sys_gate_poll(&g, t + 300, g_wclock, 0, 0, 0, 0, 0, 300, 1, 0);
    check(!sys_gate_allow(&g, t + 300), "tint still hidden 300 ms into capture");
    sys_gate_poll(&g, t + 650, g_wclock, 0, 0, 0, 0, 0, 300, 0, 0);
    check(sys_gate_allow(&g, t + 650), "tint restored after capture window without focus event");

    // 12) Power hold 1s is NOT the power menu (sleep happens earlier); 3s IS power menu.
    t += 1000;
    sys_gate_poll(&g, t, g_wclock, 0, 1, 0, 0, 0, 300, 0, 0);
    sys_gate_poll(&g, t + 1500, g_wclock, 0, 1, 0, 0, 0, 300, 0, 0);
    check(!g.sysmenu_open, "power held 1.5 s is NOT flagged as power menu (3000 ms threshold)");
    sys_gate_poll(&g, t + 3100, g_wclock, 0, 1, 0, 0, 0, 300, 0, 0);
    check(g.sysmenu_open, "power held 3.1 s IS flagged as power menu");

    // 13) Touch INSIDE panel put down inside then dragged outside & released: must NOT close QS
    //     (libtesla rule: put down AND lifted outside).  Also HOME InFocus closes QS after delay.
    {
        SysGate h;
        sys_gate_init(&h);
        uint64_t ht = 500000;
        ev(&h, ht, EV_APPLET, IN_FOCUS, APP_HOME);
        h.asleep = 0;
        sys_gate_poll(&h, ht + 10, g_wclock, 0, 0, 0, 0, 0, 300, 0, 0);
        check(sys_gate_allow(&h, ht + 10), "13: baseline HOME tint on");
        // Hold HOME 600ms to open QS
        sys_gate_poll(&h, ht + 100, g_wclock, 1, 0, 0, 0, 0, 300, 0, 0);
        sys_gate_poll(&h, ht + 650, g_wclock, 1, 0, 0, 0, 0, 300, 0, 0);
        sys_gate_poll(&h, ht + 700, g_wclock, 0, 0, 0, 0, 0, 300, 0, 0);
        check(h.sysmenu_open, "13: QS flagged open after 600ms HOME hold");
        // Touch starts inside panel (x=1000), moves outside (x=400), lifts outside -> NOT closed (put down inside)
        sys_gate_poll(&h, ht + 900, g_wclock, 0, 0, 0, 1, 1000, 300, 0, 0);
        sys_gate_poll(&h, ht + 950, g_wclock, 0, 0, 0, 1, 400, 300, 0, 0);
        sys_gate_poll(&h, ht + 1000, g_wclock, 0, 0, 0, 0, 0, 300, 0, 0);
        check(h.sysmenu_open, "13: touch started inside panel does not close QS on lift outside");
        // Touch starts outside panel (x=300) and lifts outside -> closes QS
        sys_gate_poll(&h, ht + 1100, g_wclock, 0, 0, 0, 1, 300, 300, 0, 0);
        sys_gate_poll(&h, ht + 1200, g_wclock, 0, 0, 0, 0, 0, 300, 0, 0);
        check(!h.sysmenu_open, "13: touch put down AND lifted outside closes QS");
        // While QS closed there is 500ms settle, then tint returns on HOME
        sys_gate_poll(&h, ht + 1900, g_wclock, 0, 0, 0, 0, 0, 300, 0, 0);
        check(sys_gate_allow(&h, ht + 1900), "13: tint back on HOME after touch-outside close");

        // overlayDisp (AppletId_OverlayApplet=2, prog 0x040000000000100C) InFocus must NOT close QS
        sys_gate_poll(&h, ht + 2000, g_wclock, 1, 0, 0, 0, 0, 300, 0, 0);
        sys_gate_poll(&h, ht + 2600, g_wclock, 1, 0, 0, 0, 0, 300, 0, 0);
        sys_gate_poll(&h, ht + 2700, g_wclock, 0, 0, 0, 0, 0, 300, 0, 0);
        check(h.sysmenu_open, "13: QS open again");
        sys_gate_event(&h, ht + 6000, g_wclock + 100, EV_APPLET, IN_FOCUS, 2, 0x040000000000100CULL); // overlayDisp InFocus
        check(h.sysmenu_open, "13: overlayDisp InFocus does NOT close QS");
        // HOME (qlaunch, AppletId_SystemAppletMenu=3, prog 0x0400000000001000) InFocus after 2s delay DOES close QS
        sys_gate_event(&h, ht + 6001, g_wclock + 101, EV_APPLET, IN_FOCUS, APP_HOME, 0x0400000000001000ULL);
        check(!h.sysmenu_open, "13: HOME (qlaunch) InFocus closes QS after delay");
        // Screenshot InFocus on HOME did not set asleep:
        check(!h.asleep, "13: InFocus clears asleep");

        // Non-Launch application Exit clears game_in_front (nx2-imgui rule)
        ev(&h, ht + 6100, EV_APPLET, 1 /*Exit*/, APP_GAME);
        check(h.game_in_front == 0, "13: application Exit clears game_in_front");
    }

    // 14) Power menu exact rules (libtesla):
    //  - Power held 3s opens power menu (power_menu=1, sysmenu_open=1, tint OFF).
    //  - Touching outside Close row does NOT close power menu.
    //  - Tapping inside Close row (x=600, y=520) closes it.
    //  - B closes it immediately.
    //  - A closes it after 700 ms (not immediately).
    //  - Pressing HOME while QS is open closes QS, and holding that HOME press for 2s does NOT re-open QS.
    {
        SysGate p;
        sys_gate_init(&p);
        uint64_t t = 900000, w = 5000;
        sys_gate_event(&p, t, w, EV_APPLET, IN_FOCUS, APP_GAME, GAME_TID);
        p.asleep = 0;
        sys_gate_poll(&p, t, w, 0, 0, 0, 0, 0, 0, 0, 0);
        check(sys_gate_allow(&p, t), "14: baseline unlocked tint on");

        // Hold POWER: at 1.5s still NOT open (threshold 3s), at 3.1s power menu open
        sys_gate_poll(&p, t + 100, w, 0, 1, 0, 0, 0, 0, 0, 0);
        sys_gate_poll(&p, t + 1600, w, 0, 1, 0, 0, 0, 0, 0, 0);
        check(!p.sysmenu_open, "14: POWER held 1.5s has not opened power menu yet");
        sys_gate_poll(&p, t + 3200, w, 0, 1, 0, 0, 0, 0, 0, 0);
        check(p.sysmenu_open && p.power_menu, "14: POWER held >=3s opens power menu");
        sys_gate_poll(&p, t + 3300, w, 0, 0, 0, 0, 0, 0, 0, 0);
        check(!sys_gate_allow(&p, t + 3300), "14: tint OFF while power menu open after release");

        // Touch outside Close row (x=100, y=100): must NOT close power menu
        sys_gate_poll(&p, t + 3400, w, 0, 0, 0, 1, 100, 100, 0, 0);
        sys_gate_poll(&p, t + 3500, w, 0, 0, 0, 0, 100, 100, 0, 0);
        check(p.sysmenu_open && p.power_menu, "14: touch outside Close row does NOT close power menu");

        // Tap Close row (x=600, y=520): closes it
        sys_gate_poll(&p, t + 3600, w, 0, 0, 0, 1, 600, 520, 0, 0);
        sys_gate_poll(&p, t + 3700, w, 0, 0, 0, 0, 600, 520, 0, 0);
        check(!p.sysmenu_open && !p.power_menu, "14: tapping Close row closes power menu");
        t += 4400; sys_gate_poll(&p, t, w, 0, 0, 0, 0, 0, 0, 0, 0);
        check(sys_gate_allow(&p, t), "14: tint back after Close tap settle");

        // Re-open power menu and press A -> closes after 700 ms, not at 0 ms
        sys_gate_poll(&p, t + 100, w, 0, 1, 0, 0, 0, 0, 0, 0);
        sys_gate_poll(&p, t + 3200, w, 0, 1, 0, 0, 0, 0, 0, 0);
        sys_gate_poll(&p, t + 3300, w, 0, 0, 0, 0, 0, 0, 0, 0);
        check(p.power_menu, "14: power menu open again");
        sys_gate_poll(&p, t + 3400, w, 0, 0, 0, 0, 0, 0, 0, 1);   // A down
        check(p.power_menu, "14: A down does NOT close power menu at t=0");
        sys_gate_poll(&p, t + 3450, w, 0, 0, 0, 0, 0, 0, 0, 0);   // A release
        sys_gate_poll(&p, t + 4050, w, 0, 0, 0, 0, 0, 0, 0, 0);   // +650 ms (<700)
        check(p.power_menu, "14: power menu still open at +650 ms after A");
        sys_gate_poll(&p, t + 4150, w, 0, 0, 0, 0, 0, 0, 0, 0);   // +750 ms (>=700)
        check(!p.power_menu, "14: A closes power menu after 700 ms");

        // Quick settings: HOME opens it, then another HOME press closes it and holding it does NOT reopen.
        t += 5000;
        sys_gate_poll(&p, t + 100, w, 1, 0, 0, 0, 0, 0, 0, 0);
        sys_gate_poll(&p, t + 650, w, 1, 0, 0, 0, 0, 0, 0, 0);
        check(p.sysmenu_open && !p.power_menu, "14: HOME held 550ms opens quick settings");
        sys_gate_poll(&p, t + 700, w, 0, 0, 0, 0, 0, 0, 0, 0);
        // Press HOME again to close and KEEP HOLDING for 1.5s: must NOT re-open QS!
        sys_gate_poll(&p, t + 800, w, 1, 0, 0, 0, 0, 0, 0, 0);
        sys_gate_poll(&p, t + 2300, w, 1, 0, 0, 0, 0, 0, 0, 0);
        check(!p.sysmenu_open, "14: press that closed QS never re-opens QS while still held");
        sys_gate_poll(&p, t + 3000, w, 0, 0, 0, 0, 0, 0, 0, 0);
    }


    // 15) Volume OSD temporary stand-down:
    //  - notify hides tint for SYS_GATE_VOLUME_HIDE_MS without touching asleep/sysmenu_open
    //  - repeated notifications extend the window
    //  - tint returns after window expires
    //  - never unlocks asleep or closes QS
    {
        SysGate v;
        sys_gate_init(&v);
        uint64_t t = 700000, w = 6000;
        sys_gate_event(&v, t, w, EV_APPLET, IN_FOCUS, APP_GAME, GAME_TID);
        v.asleep = 0;
        sys_gate_poll(&v, t, w, 0, 0, 0, 0, 0, 0, 0, 0);
        check(sys_gate_allow(&v, t), "15: baseline tint on before volume");

        sys_gate_notify_volume(&v, t + 100);
        check(!sys_gate_allow(&v, t + 100), "15: tint OFF immediately after volume change");
        check(sys_gate_volume_hiding(&v, t + 100), "15: volume_hiding true");
        check(!v.sysmenu_open && !v.asleep, "15: volume does not set sysmenu_open or asleep");

        // At +2000 ms from first press still hidden; press again at +1500 extends window.
        sys_gate_notify_volume(&v, t + 1500);
        check(!sys_gate_allow(&v, t + 100 + SYS_GATE_VOLUME_HIDE_MS), "15: repeated volume extends window past first deadline");
        uint64_t end2 = t + 1500 + SYS_GATE_VOLUME_HIDE_MS;
        check(!sys_gate_allow(&v, end2 - 1), "15: still hidden 1 ms before extended deadline");
        check(sys_gate_allow(&v, end2), "15: tint back once volume OSD window ends");
        check(!sys_gate_volume_hiding(&v, end2), "15: volume_hiding false after window");

        // While asleep: volume must not unlock or show tint, even after window.
        v.asleep = 1;
        sys_gate_notify_volume(&v, end2 + 10);
        check(!sys_gate_allow(&v, end2 + 20) && v.asleep, "15: volume while asleep keeps tint OFF and asleep=1");
        check(!sys_gate_volume_hiding(&v, end2 + 20), "15: volume_hiding reports 0 while asleep (asleep owns hide)");
        check(!sys_gate_allow(&v, end2 + 10 + SYS_GATE_VOLUME_HIDE_MS + 50) && v.asleep, "15: after volume window asleep still OFF");

        // While QS open: volume must not close QS.
        v.asleep = 0;
        v.sysmenu_open = 1;
        v.power_menu = 0;
        sys_gate_notify_volume(&v, end2 + 20);
        check(v.sysmenu_open && !sys_gate_allow(&v, end2 + 20), "15: volume during QS leaves QS open and tint OFF");
        check(!sys_gate_volume_hiding(&v, end2 + 20), "15: volume_hiding reports 0 while QS open");
        v.sysmenu_open = 0;
    }

    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
