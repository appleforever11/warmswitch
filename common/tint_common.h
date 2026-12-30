// tint_common.h - logging + clock shared by warmtint.nro and redtint.nso.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

#include <stdio.h>
#include <switch.h>
#include "pkg.h"

u8  tint_clamp8(int v);

// Milliseconds from THIS process's tick counter (uptime-like).  Fine for
// intervals inside one process; NOT comparable between the NRO and the plugin.
u64 tint_now_ms(void);

// Shared wall clock in Unix ms - the same value in the NRO and the plugin.
// Use this for anything the OTHER process must judge (ui_owner heartbeat).
u64 tint_wall_ms(void);

// Logging: an optional file plus an optional line hook (the NRO hooks the
// console, the plugin has no console and logs to file only).
void tint_log_set_file(FILE* f);
void tint_log_set_hook(void (*hook)(const char* line));
void tint_logf(const char* fmt, ...);

// Controller-free kill switch: 1 (and sets *out_path to the matching path,
// optional) when either STOP file exists on SD.  Pure stat() - never creates,
// opens-for-write, or deletes the file, so it is safe to call every loop tick.
// Paths come from pkg.h (follow the package name).
#define TINT_KILL_PATH_SWITCH  PATH_STOP_SWITCH
#define TINT_KILL_PATH_KAIHEN  PATH_STOP_KAIHEN
int tint_kill_file_present(const char** out_path);

#ifdef __cplusplus
}
#endif