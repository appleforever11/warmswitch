// tint_config.h - the single config file shared by warmtint.nro (config UI)
// and redtint.nso (persistent kaiHEN plugin).
//
//   [redtint]
//   enabled=1            0 = tint removed entirely
//   a=45                 dim percent 0..95  -> alpha = round(A*255/100)
//   f=14                 warm red floor 0..60 (0 = pure dim, blacks preserved)
//   schedule=0           1 = tint only inside the time window below
//   sched_start=22:00    local time, window may wrap midnight
//   sched_end=06:00
//   ui_owner=0           1 while the config UI (NRO) owns the screen
//   heartbeat=0          tint_now_ms() of the last NRO write
//   autostop_sec=0       daemon-only wall-clock safety auto-stop (s; 0 = off)
//                        start (0 = no limit).  Default 30 for this test
//                        build; set 0 ONLY if you explicitly want the tint
//                        or UI to run with no time limit.
//
// Kill switch (checked every loop tick, <=200 ms): if either
//   sdmc:/switch/<pkg>-daemon/STOP
//   sdmc:/kaihen/plugins/<pkg>-daemon/STOP
// exists on SD, BOTH processes immediately release everything they own and
// exit cleanly (create the file over FTP to kill without a controller).
//
// The plugin stands down while ui_owner=1 with a heartbeat fresher than
// TINT_UI_TIMEOUT_MS, so the config UI is never double-tinted; when the NRO
// dies without a clean exit (a game launch terminates it) the stale heartbeat
// hands the tint back to the plugin automatically.
//
// Read order: primary path first, then the fallback.  Every save writes both,
// so the two can never disagree for long.
#pragma once

#include <switch.h>

#include "pkg.h"
#define TINT_CFG_PATH_PRIMARY  PATH_CFG_PRIMARY
#define TINT_CFG_PATH_FALLBACK PATH_CFG_FALLBACK

#define TINT_A_MAX             95
#define TINT_F_MAX             60
#define TINT_UI_TIMEOUT_MS     3000ULL

typedef struct {
    int enabled;
    int a_pct;          // 0..95
    int f;              // 0..60
    int schedule;       // 1 = only inside the window
    int sched_start;    // minutes since midnight (local time)
    int sched_end;      // minutes since midnight (exclusive)
    int ui_owner;       // 1 = config UI owns the screen
    u64 heartbeat_ms;   // tint_now_ms() at the last config-UI save
    int autostop_sec;   // daemon wall-clock auto-stop from start (0 = no limit; default 0)
} TintConfig;

void tint_config_defaults(TintConfig* c);

// Parses INI-ish text into c (keeps c's values for missing keys).
void tint_config_parse(const char* text, TintConfig* c);

// Formats c into buf; returns the number of bytes written (excluding NUL).
int  tint_config_format(const TintConfig* c, char* buf, int cap);

// Returns 1 if a file was read, 0 if defaults are in effect.
int  tint_config_load(TintConfig* c);

// Writes both paths (best effort).  Returns the number of files written.
int  tint_config_save(const TintConfig* c);

// 1 while the config UI is on screen (fresh heartbeat).
int  tint_config_ui_active(const TintConfig* c, u64 now_ms);

// Window check: 1 when the tint should be shown at minute_of_day.
int  tint_schedule_active(const TintConfig* c, int minute_of_day);

// Local minute of day from the time service (caller: timeInitialize()).
// Returns -1 when the clock is unavailable.
int  tint_local_minute_of_day(void);
