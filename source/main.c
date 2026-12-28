// warmswitch-ctl.nro: the CONFIG UI for warmswitch (PKG_TITLE, default "WarmSwitch").
//
// RENDERING: SCREEN0 ONLY - this NRO NEVER touches the vi2/grvisor overlay.
//   warmswitch-daemon.nso (the persistent kaiHEN plugin) holds the single shared
//   vi2:v session + vi2:m2 route and applies the live tint over HOME, games,
//   system UI and THIS UI (live preview).  When the daemon reports itself running
//   (PLUGIN ON) the right pane stays untinted so the live overlay is never doubled
//   (note: during lock-screen/menu gate pauses the daemon also reports ON); when
//   the plugin is OFF the right pane previews the tint in software.
//
// UI MODES:
//   MAIN (default): one NIGHT LIGHT TEMPERATURE slider over 16 presets
//     (4082 K..2596 K = Android Night Light's 8; 2400 K..1000 K = 8 extra-warm).
//     "A" opens ADVANCED (Alpha / Red Floor sliders); "A" again returns.
//     No Y=red-floor-0 shortcut, no HOME hint line.
//
// SAFETY:
//   - Never auto-starts warmswitch-daemon.nso (only explicit L-stick click).
//   - Never calls HenHomebrewCommand 106/107; never opens disp:s / disp:ev.
//   - STOP file on SD exits cleanly; UI closes on '+' or HOME (autostop is daemon-only).
//   - Plain return from main() (no envSetNextLoad chaining).
#include <stdio.h>
#include <string.h>
#include <switch.h>
#include <kaihen.h>

#include "tint_common.h"
#include "tint_config.h"
#include "tint_math.h"
#include "refcard.h"
#include "pkg.h"
#include "nl_presets.h"

// Screen0 framebuffers: 2 x 1280x720 RGBA8888 linear (~7.4 MB) plus the
// framebufferMakeLinear shadow buffer, plus headroom.
size_t __nx_heap_size = 0x1800000;

#define POLL_NS 50000000LL    // 50 ms loop: input + STOP file + auto-stop

#define SCR_W 1280u
#define SCR_H 720u

typedef void (*PaintFn)(void* ctx, u8* buf, u32 pitch, u32 w, u32 h);


typedef struct {
    u32 dim_pct;      // Alpha (dim) 0..TINT_A_MAX
    u32 floor_v;      // Red Floor 0..TINT_F_MAX
    int enabled;
    int show_ui;      // gray panel shown (B toggles)
    int advanced;     // 0 = simple temperature view, 1 = Advanced (alpha/red floor)
    int nl_preset;    // 0..NL_PRESET_COUNT-1 preset index, or -1 = custom
} UiCtx;

static char g_plugin_short[16] = "?";
static char g_plugin_shown[16] = "";

// --------------------------------------------------------------------------
// SCREEN0 renderer: a plain software framebuffer on the default application
// window.  No vi2, no grvisor, no overlay route: this process owns only its
// own application layer, which the compositor hides itself on HOME.
// --------------------------------------------------------------------------
typedef struct {
    Framebuffer fb;
    int ok;
} Screen0;

static int screen0_init(Screen0* s) {
    memset(s, 0, sizeof(*s));
    Result rc = framebufferCreate(&s->fb, nwindowGetDefault(),
                                 SCR_W, SCR_H, PIXEL_FORMAT_RGBA_8888, 2);
    if (R_FAILED(rc)) {
        tint_logf("[scr0] framebufferCreate rc=%#x", rc);
        return 0;
    }
    rc = framebufferMakeLinear(&s->fb);
    if (R_FAILED(rc)) {
        tint_logf("[scr0] framebufferMakeLinear rc=%#x", rc);
        framebufferClose(&s->fb);
        return 0;
    }
    s->ok = 1;
    tint_logf("[scr0] screen0 framebuffer up (1280x720 RGBA8888 linear, no overlay)");
    return 1;
}

static void screen0_paint(Screen0* s, PaintFn paint, void* ctx) {
    if (!s->ok) return;
    u32 stride = 0;
    u8* buf = (u8*)framebufferBegin(&s->fb, &stride);
    if (!buf) return;
    paint(ctx, buf, stride, SCR_W, SCR_H);
    // Screen0 is opaque content: force alpha=255 on every pixel.
    for (u32 y = 0; y < SCR_H; y++) {
        u8* row = buf + (size_t)y * stride;
        for (u32 x = 0; x < SCR_W; x++)
            row[(size_t)x * 4 + 3] = 255;
    }
    framebufferEnd(&s->fb);
}

static void screen0_close(Screen0* s) {
    if (s->ok) { framebufferClose(&s->fb); s->ok = 0; }
}

// --------------------------------------------------------------------------
// Painting
// --------------------------------------------------------------------------
static void paint_panel_box(u8* buf, u32 pitch, u32 w, u32 h, u32 py1) {
    const u32 px0 = 16, py0 = 16, px1 = 16 + 680;
    tint_fill_rect(buf, pitch, w, h, px0, py0, px1 - px0, py1 - py0, 40, 40, 44, 255);
    // 1 px light-gray border on all four sides
    tint_fill_rect(buf, pitch, w, h, px0, py0, px1 - px0, 1, 150, 150, 150, 255);
    tint_fill_rect(buf, pitch, w, h, px0, py1 - 1, px1 - px0, 1, 150, 150, 150, 255);
    tint_fill_rect(buf, pitch, w, h, px0, py0, 1, py1 - py0, 150, 150, 150, 255);
    tint_fill_rect(buf, pitch, w, h, px1 - 1, py0, 1, py1 - py0, 150, 150, 150, 255);
}

static void hint_line(u8* buf, u32 pitch, u32 w, u32 h, u32 y, const char* s) {
    tint_draw_text(buf, pitch, w, h, 30, y + 2, 2, s, 0, 0, 0, 255);
    tint_draw_text(buf, pitch, w, h, 28, y, 2, s, 255, 255, 255, 255);
}

static void paint_config_ui(void* ctxv, u8* buf, u32 pitch, u32 w, u32 h) {
    UiCtx* s = (UiCtx*)ctxv;
    u8 a8 = (u8)((s->dim_pct * 255u) / 100u);
    // Live preview: when the daemon is applying the tint over this screen,
    // keep the card pixels original so the screen is never double-tinted.
    const int plugin_live = (strcmp(g_plugin_short, "ON") == 0);
    refcard_paint(buf, pitch, w, h, (u8)s->floor_v, a8, s->enabled && !plugin_live);
    if (!s->show_ui) return;

    char status[48];
    if (s->enabled) {
        snprintf(status, sizeof(status), "%s", plugin_live ? "ON (LIVE)" : "ON");
    } else {
        snprintf(status, sizeof(status), "TINT OFF");
    }

    if (!s->advanced) {
        // ---------------- MAIN VIEW: Night Light temperature only -------------
        paint_panel_box(buf, pitch, w, h, 256);

        // Package title from PKG_TITLE at the top of the gray box (scale 3).
        tint_draw_text(buf, pitch, w, h, 30, 28, 3, PKG_TITLE, 0, 0, 0, 255);
        tint_draw_text(buf, pitch, w, h, 28, 26, 3, PKG_TITLE, 255, 230, 180, 255);
        tint_fill_rect(buf, pitch, w, h, 28, 56, 656, 1, 110, 110, 114, 255);

        char line[80];
        if (s->nl_preset >= 0 && s->nl_preset < NL_PRESET_COUNT) {
            if (s->nl_preset == NL_PRESET_DEFAULT_INDEX)
                snprintf(line, sizeof(line), "NIGHT LIGHT TEMP: %dK (DEFAULT)", nl_preset_k[s->nl_preset]);
            else
                snprintf(line, sizeof(line), "NIGHT LIGHT TEMP: %dK", nl_preset_k[s->nl_preset]);
        } else {
            snprintf(line, sizeof(line), "NIGHT LIGHT TEMP: CUSTOM");
        }
        tint_draw_text(buf, pitch, w, h, 30, 70, 2, line, 0, 0, 0, 255);
        tint_draw_text(buf, pitch, w, h, 28, 68, 2, line, 255, 220, 140, 255);
        tint_draw_text(buf, pitch, w, h, 500, 68, 2, status, 255, 255, 255, 255);

        // Temperature slider: left = coolest (4082 K, index 0), right = warmest (1000 K, index 15).
        const int pos_idx = (s->nl_preset >= 0 && s->nl_preset < NL_PRESET_COUNT)
                          ? s->nl_preset : nl_preset_nearest((int)s->dim_pct, (int)s->floor_v);
        const u32 pct255 = (u32)pos_idx * 255u / (NL_PRESET_COUNT - 1);
        tint_draw_slider(buf, pitch, w, h, 28, 98, 140, 460, 18, "TEMP", pct255, s->enabled);
        tint_draw_text(buf, pitch, w, h, 140, 124, 2, "COOL", 180, 200, 255, 255);
        tint_draw_text(buf, pitch, w, h, 552, 124, 2, "WARM", 255, 170, 120, 255);

        hint_line(buf, pitch, w, h, 152, "L/R OR LEFT/RIGHT: TEMPERATURE");
        hint_line(buf, pitch, w, h, 176, "X: TINT ON/OFF    A: ADVANCED");
        hint_line(buf, pitch, w, h, 200, "B: HIDE PANEL     STICK L: PLUGIN");
        char l4[64];
        snprintf(l4, sizeof(l4), "PLUS (+): EXIT    PLUGIN: %s", g_plugin_short);
        hint_line(buf, pitch, w, h, 224, l4);
    } else {
        // ---------------- ADVANCED VIEW: Alpha + Red Floor sliders ------------
        paint_panel_box(buf, pitch, w, h, 270);

        tint_draw_text(buf, pitch, w, h, 30, 28, 3, PKG_TITLE, 0, 0, 0, 255);
        tint_draw_text(buf, pitch, w, h, 28, 26, 3, PKG_TITLE, 255, 230, 180, 255);
        tint_fill_rect(buf, pitch, w, h, 28, 56, 656, 1, 110, 110, 114, 255);

        tint_draw_text(buf, pitch, w, h, 28, 68, 2, "ADVANCED SETTINGS", 255, 220, 140, 255);
        tint_draw_text(buf, pitch, w, h, 500, 68, 2, status, 255, 255, 255, 255);

        char vbuf[16];
        tint_draw_slider(buf, pitch, w, h, 28, 100, 176, 300, 18, "ALPHA (DIM)",
                         s->dim_pct * 255u / TINT_A_MAX, s->enabled);
        snprintf(vbuf, sizeof(vbuf), "%u%%", (unsigned)s->dim_pct);
        tint_draw_text(buf, pitch, w, h, 490, 102, 2, vbuf, 255, 255, 255, 255);
        tint_draw_text(buf, pitch, w, h, 560, 102, 2, "UP/DN", 200, 200, 200, 255);

        tint_draw_slider(buf, pitch, w, h, 28, 132, 176, 300, 18, "RED FLOOR",
                         s->floor_v * 255u / TINT_F_MAX, s->enabled);
        snprintf(vbuf, sizeof(vbuf), "%u", (unsigned)s->floor_v);
        tint_draw_text(buf, pitch, w, h, 490, 134, 2, vbuf, 255, 255, 255, 255);
        tint_draw_text(buf, pitch, w, h, 560, 134, 2, "L/R", 200, 200, 200, 255);

        hint_line(buf, pitch, w, h, 166, "UP/DN: ALPHA    L/R: RED FLOOR");
        hint_line(buf, pitch, w, h, 190, "A: BACK TO TEMPERATURE");
        hint_line(buf, pitch, w, h, 214, "X: TINT ON/OFF    B: HIDE PANEL");
        char l4[64];
        snprintf(l4, sizeof(l4), "PLUS (+): EXIT    PLUGIN: %s", g_plugin_short);
        hint_line(buf, pitch, w, h, 238, l4);
    }
}

static void repaint(Screen0* s0, UiCtx* s) {
    screen0_paint(s0, paint_config_ui, s);
}

// --------------------------------------------------------------------------
// Config persistence (shared with warmswitch-daemon.nso)
// --------------------------------------------------------------------------
static void save_config(const UiCtx* s) {
    TintConfig c;
    tint_config_load(&c);                 // keep schedule/autostop settings from disk
    c.enabled  = s->enabled;
    c.a_pct    = (int)s->dim_pct;
    c.f        = (int)s->floor_v;
    c.ui_owner = 1;
    c.heartbeat_ms = tint_wall_ms();
    tint_config_save(&c);
}

// Hand the tint back to the plugin WITHOUT touching enabled/A/F: just clears
// ui_owner so a running plugin (if any) resumes on its next poll.
static void release_config_ownership(const UiCtx* s) {
    TintConfig c;
    tint_config_load(&c);
    c.enabled  = s->enabled;              // preserved, never forced to 0
    c.a_pct    = (int)s->dim_pct;
    c.f        = (int)s->floor_v;
    c.ui_owner = 0;                       // clear UI ownership only
    c.heartbeat_ms = tint_wall_ms();
    tint_config_save(&c);
}

// --------------------------------------------------------------------------
// HOME button + focus
// --------------------------------------------------------------------------
static int g_home_ok = 0;

static int homePressed(void) {
    if (!g_home_ok) return 0;
    HidHomeButtonState st[8];
    size_t n = hidGetHomeButtonStates(st, sizeof(st) / sizeof(st[0]));
    for (size_t i = 0; i < n; i++)
        if (st[i].buttons) return 1;
    return 0;
}

static int focusLost(void) {
    return appletGetFocusState() != AppletFocusState_InFocus;
}

// --------------------------------------------------------------------------
// kaiHEN plugin session: used ONLY to report plugin status and to START/STOP
// on an explicit L-stick click.  NEVER starts the plugin automatically.
// Never calls HenHomebrewCommand 106 (CancelReload) or 107 (ReloadHen).
// --------------------------------------------------------------------------
static Service g_hen;
static int g_hen_ok = 0;

static void hen_connect(void) {
    Service ro = {0};
    Result rc = kaihenGetRoSession(&ro);
    if (R_FAILED(rc)) {
        tint_logf("[hen] no ldr:ro override rc=%#x (not started from hbloader?)", rc);
        return;
    }
    rc = kaihenOpenHomebrewSession(&ro, &g_hen);   // we own g_hen
    if (R_FAILED(rc)) {
        tint_logf("[hen] homebrew session rc=%#x", rc);
        return;
    }
    g_hen_ok = 1;
    tint_logf("[hen] homebrew session open (status only; plugin NOT auto-started)");
}

static void hen_close(void) {
    if (g_hen_ok) { serviceClose(&g_hen); g_hen_ok = 0; }
}

static int hen_plugin_running(void) {
    if (!g_hen_ok) return -1;
    HenPluginName n;
    for (u32 i = 0; i < 32; i++) {
        Result rc = henGetRunningPluginName(&g_hen, i, &n);
        if (R_FAILED(rc)) break;
        if (strncmp(n.name, DAEMON_NAME, HEN_PLUGIN_NAME_SIZE) == 0) return 1;
    }
    return 0;
}

static void refresh_plugin_state(void) {
    const int r = hen_plugin_running();
    snprintf(g_plugin_short, sizeof(g_plugin_short), "%s",
             r < 0 ? "NO-HEN" : (r ? "ON" : "OFF"));
}

static void hen_log_action(const char* what) {
    if (!g_hen_ok) return;
    HenPluginActionStatus st;
    Result rc = henGetPluginActionStatus(&g_hen, &st);
    if (R_FAILED(rc)) { tint_logf("[hen] %s: action status rc=%#x", what, rc); return; }
    tint_logf("[hen] %s: phase=%u stage=%u result=%#x outcome=%u pid=%llu",
              what, (unsigned)st.phase, (unsigned)st.stage, st.result,
              (unsigned)st.outcome, (unsigned long long)st.process_id);
}

// Manual START/STOP (L-stick click): the ONLY place this NRO asks HEN to
// start warmswitch-daemon.nso.  Explicit user action -> allowed past manual.flag.
static void hen_toggle_daemon(void) {   // the ONLY place the daemon is started
    if (!g_hen_ok) { tint_logf("[hen] no session: cannot start/stop"); return; }
    const int running = hen_plugin_running();
    HenPluginName name;
    memset(&name, 0, sizeof(name));
    snprintf(name.name, sizeof(name.name), "%s", DAEMON_NAME);
    const HenPluginAction act = (running == 1) ? HenPluginAction_Stop : HenPluginAction_Start;
    Result rc = henRunPluginAction(&g_hen, &name, act);
    tint_logf("[hen] manual %s %s rc=%#x%s",
              act == HenPluginAction_Stop ? "STOP" : "START", DAEMON_NAME, rc,
              rc == MAKERESULT(Module_Libnx, LibnxError_AlreadyInitialized)
                  ? " (already running, benign)" : "");
    hen_log_action("toggle");
    refresh_plugin_state();
}

// --------------------------------------------------------------------------
int main(int argc, char** argv) {
    (void)argc; (void)argv;
    const char* exit_reason = "init failure";

    Result rc_fs = fsInitialize();
    Result rc_sd = fsdevMountSdmc();
    FILE* log = fopen(PATH_CTL_LOG, "w");
    tint_log_set_file(log);
    tint_logf("%s: config UI on screen0 (PKG_TITLE=%s, software tint out=(F,0,0)+dst*(1-A), no vi2 overlay)", PKG_CTL_NAME, PKG_TITLE);

    TintConfig cfg;
    if (!tint_config_load(&cfg)) {
        cfg.a_pct = nl_preset_a[NL_PRESET_DEFAULT_INDEX];
        cfg.f     = nl_preset_f[NL_PRESET_DEFAULT_INDEX];
        tint_logf("no config file yet: using defaults (2850K preset A=%d%% F=%d enabled=1)", cfg.a_pct, cfg.f);
    }
    const int autostop_sec = cfg.autostop_sec;   // daemon-only safety timeout (0 = off; UI never auto-exits on it)
    tint_logf("config: enabled=%d A=%d%% F=%d schedule=%d %02d:%02d-%02d:%02d autostop_sec=%d",
              cfg.enabled, cfg.a_pct, cfg.f, cfg.schedule,
              cfg.sched_start / 60, cfg.sched_start % 60,
              cfg.sched_end / 60, cfg.sched_end % 60, autostop_sec);
    tint_logf("fsInitialize rc=%#x fsdevMountSdmc rc=%#x", rc_fs, rc_sd);
    tint_logf("daemon autostop_sec=%d (safety timeout applies to plugin only; UI closes on + or HOME)", autostop_sec);

    UiCtx s;
    s.dim_pct = (u32)cfg.a_pct;
    s.floor_v = (u32)cfg.f;
    s.enabled = cfg.enabled;
    s.show_ui = 1;
    s.advanced = 0;
    s.nl_preset = nl_preset_match(s.dim_pct, s.floor_v);

    // Claim screen0 ownership flag BEFORE painting so an already-running
    // plugin stands down.  (Never spawns the plugin.)
    save_config(&s);

    Screen0 s0;
    memset(&s0, 0, sizeof(s0));
    int ok_ui = 0;
    if (!screen0_init(&s0)) {
        tint_logf("FATAL: screen0 framebuffer init failed (see [scr0] lines)");
        release_config_ownership(&s);
        goto out;
    }
    ok_ui = 1;
    repaint(&s0, &s);
    tint_logf("CONFIG state: reference card + config UI up on screen0 (Alpha=%u%% RedFloor=%u tint %s).",
              s.dim_pct, s.floor_v, s.enabled ? "ON" : "OFF");

    // Open the HEN session for status display ONLY.  Deliberately NO
    // RunPluginAction here: warmswitch-daemon.nso is never auto-started by this app.
    hen_connect();
    refresh_plugin_state();
    tint_logf("plugin state: %s (not auto-started; L-stick click START/STOP)", g_plugin_short);
    snprintf(g_plugin_shown, sizeof(g_plugin_shown), "%s", g_plugin_short);
    repaint(&s0, &s);

    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    PadState pad;
    padInitializeDefault(&pad);

    Result rc_hs = hidsysInitialize();
    if (R_SUCCEEDED(rc_hs)) rc_hs = hidsysActivateHomeButton();
    g_home_ok = R_SUCCEEDED(rc_hs);
    tint_logf("home button channel rc=%#x (usable=%d)", rc_hs, g_home_ok);

    const u64 kRepeatMask =
        HidNpadButton_Up | HidNpadButton_Down | HidNpadButton_Left | HidNpadButton_Right |
        HidNpadButton_L | HidNpadButton_R | HidNpadButton_ZL | HidNpadButton_ZR;
    u64 held_prev = 0;
    u32 held_ticks = 0;
    u32 alive_ticks = 0;
    exit_reason = "+ button";
    u64 focus_lost_since = 0;
    for (;;) {
        svcSleepThread(POLL_NS);
        padUpdate(&pad);

        // 1) Controller-free kill switch, checked EVERY 50 ms iteration.
        const char* kill_path = NULL;
        if (tint_kill_file_present(&kill_path)) {
            tint_logf("STOP file detected at %s: immediate clean exit", kill_path);
            exit_reason = "STOP file";
            break;
        }

        // HOME pressed (or applet stays out of focus >=500ms): exit cleanly so
        // HOME shows immediately with the persistent tint on it.
        const u64 now_tick = tint_now_ms();
        const int fl = focusLost();
        const int hm = homePressed();
        if (fl || hm) {
            if (!focus_lost_since) focus_lost_since = now_tick;
            if (hm || now_tick - focus_lost_since >= 500) {
                release_config_ownership(&s);
                tint_logf("HOME pressed / focus left: exiting cleanly to HOME (tint stays on HOME via daemon)");
                exit_reason = "HOME";
                break;
            }
        } else {
            focus_lost_since = 0;
        }
        u64 pressed = padGetButtonsDown(&pad);
        if (pressed & HidNpadButton_Plus) { tint_logf("+ pressed: exiting"); break; }
        {
            int changed = 0;
            if (pressed & HidNpadButton_X) {
                s.enabled = !s.enabled;
                tint_logf("X: tint %s", s.enabled ? "ENABLED" : "DISABLED (tint removed entirely)");
                changed = 1;
            }
            if (pressed & HidNpadButton_A) {
                s.advanced = !s.advanced;
                tint_logf("A: %s view", s.advanced ? "ADVANCED" : "temperature");
                changed = 1;
            }
            if (pressed & HidNpadButton_B) {
                s.show_ui = !s.show_ui;
                changed = 1;
            }
            if (pressed & HidNpadButton_StickL) {
                hen_toggle_daemon();          // ONLY place plugin START/STOP is issued
                changed = 1;
            }

            // Auto-repeat: after 250 ms (5 x 50 ms ticks), repeat EVERY tick
            // (20 steps/s).  Original was 10 steps/s -> d-pad hold is 2x faster.
            u64 dirs = padGetButtons(&pad) & kRepeatMask;
            if (dirs != held_prev) { held_prev = dirs; held_ticks = 0; }
            else if (dirs) held_ticks++;
            u64 act = pressed | ((held_ticks >= 5) ? held_prev : 0);
            act &= kRepeatMask;

            if (!s.advanced) {
                // Simple Night Light temperature slider:
                //   cooler (higher K, toward index 0): L / ZL / LEFT
                //   warmer (lower K, toward index 15): R / ZR / RIGHT
                const int cooler = (act & (HidNpadButton_Left | HidNpadButton_ZL | HidNpadButton_L)) != 0;
                const int warmer = (act & (HidNpadButton_Right | HidNpadButton_ZR | HidNpadButton_R)) != 0;
                if (cooler != warmer) {
                    int cur = (s.nl_preset >= 0 && s.nl_preset < NL_PRESET_COUNT)
                            ? s.nl_preset : nl_preset_nearest((int)s.dim_pct, (int)s.floor_v);
                    int next = warmer ? cur + 1 : cur - 1;
                    if (next < 0) next = 0;
                    if (next >= NL_PRESET_COUNT) next = NL_PRESET_COUNT - 1;
                    if (next != cur || s.nl_preset != next) {
                        s.nl_preset = next;
                        s.dim_pct = nl_preset_a[next];
                        s.floor_v = nl_preset_f[next];
                        changed = 1;
                        tint_logf("Night Light temp: %dK -> Alpha=%u%% RedFloor=%u",
                                  nl_preset_k[next], s.dim_pct, s.floor_v);
                    }
                }
            } else {
                // Advanced view (hidden by default):
                //   UP/DOWN (and L/R shoulder): Alpha (dim) percent
                //   LEFT/RIGHT d-pad: Red Floor
                if (act & HidNpadButton_Up)    { if (s.dim_pct < TINT_A_MAX) { s.dim_pct++; changed = 1; } }
                if (act & HidNpadButton_Down)  { if (s.dim_pct > 0)          { s.dim_pct--; changed = 1; } }
                if (act & HidNpadButton_Left)  { if (s.floor_v > 0)          { s.floor_v--; changed = 1; } }
                if (act & HidNpadButton_Right) { if (s.floor_v < TINT_F_MAX) { s.floor_v++; changed = 1; } }
                if (act & HidNpadButton_R)     { s.dim_pct = (s.dim_pct + 5 > TINT_A_MAX) ? TINT_A_MAX : s.dim_pct + 5; changed = 1; }
                if (act & HidNpadButton_L)     { s.dim_pct = (s.dim_pct > 5) ? s.dim_pct - 5 : 0; changed = 1; }
                if (changed) s.nl_preset = nl_preset_match((int)s.dim_pct, (int)s.floor_v);
            }

            if (changed) {
                repaint(&s0, &s);
                tint_logf("Alpha=%u%% RedFloor=%u tint=%d%s", s.dim_pct, s.floor_v, s.enabled,
                          s.floor_v == 0 ? " [RedFloor=0: pure dim, blacks preserved]" : "");
            }

            // Heartbeat + change coalescing: write config at most once per 150 ms
            // (coalescing rapid d-pad holds into a write every 150 ms) and at
            // least once per 1 s while open, never multiple times per tick.
            static u32 hb_tick = 0;
            hb_tick++;
            if ((changed && hb_tick >= 3) || hb_tick >= 20) {
                save_config(&s);
                hb_tick = 0;
            }
            if (++alive_ticks >= 20) {
                alive_ticks = 0;
                refresh_plugin_state();
                if (strcmp(g_plugin_shown, g_plugin_short) != 0) {
                    snprintf(g_plugin_shown, sizeof(g_plugin_shown), "%s", g_plugin_short);
                    repaint(&s0, &s);
                }
            }
        }
    }

    tint_logf("EXIT (%s): clean teardown", exit_reason);

out:
    // Preserve enabled/A/F and clear ui_owner only.  Never touch enabled=0.
    release_config_ownership(&s);

    // Screen0 is the ONLY display object this process ever created; closing
    // it releases the buffers and the application layer so hbmenu/HOME draw
    // on a completely clean screen.  No vi2 session/route/nvmap exists here.
    screen0_close(&s0);
    tint_logf("screen0 closed (framebufferClose). No overlay held by %s.", PKG_CTL_NAME);
    hen_close();

    // Plain normal homebrew return from main() -> back to hbmenu cleanly.
    // NO envSetNextLoad (chaining to sshd.nro is what left hbmenu layered over
    // HOME / caused "warmtint opened sshd").
    tint_logf("DONE (%s). Returning normally to launcher (no envSetNextLoad; ui_owner=0, enabled preserved).",
              exit_reason);
    if (log) { fclose(log); tint_log_set_file(NULL); }
    fsdevUnmountAll();
    if (R_SUCCEEDED(rc_fs)) fsExit();
    (void)ok_ui;
    return 0;
}
