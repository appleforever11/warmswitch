#include "tint_common.h"

#include <stdarg.h>
#include <string.h>
#include <sys/stat.h>

static FILE* g_log_file = NULL;
static void (*g_log_hook)(const char*) = NULL;

u8 tint_clamp8(int v) {
    return (u8)(v < 0 ? 0 : (v > 255 ? 255 : v));
}

u64 tint_now_ms(void) {
    return armGetSystemTick() * 1000ULL / armGetSystemTickFreq();
}

// Wall clock (Unix ms) from the user system clock - the SAME value in the NRO
// and the plugin, so the ui_owner heartbeat written by one is judged correctly
// by the other.  (armGetSystemTick is per-process and unrelated between them,
// which made the plugin see a "stale" heartbeat and flash the tint.)
// Falls back to the tick clock if time: is not available.
u64 tint_wall_ms(void) {
    static int s_time_ok = -1;
    if (s_time_ok < 0) s_time_ok = R_SUCCEEDED(timeInitialize()) ? 1 : 0;
    if (!s_time_ok) return tint_now_ms();
    u64 secs = 0;
    if (R_FAILED(timeGetCurrentTime(TimeType_UserSystemClock, &secs))) return tint_now_ms();
    return secs * 1000ULL;      // timeGetCurrentTime returns Unix seconds here
}

void tint_log_set_file(FILE* f) { g_log_file = f; }
void tint_log_set_hook(void (*hook)(const char*)) { g_log_hook = hook; }

void tint_logf(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    char buf[1024];
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (g_log_hook) g_log_hook(buf);
    if (g_log_file) { fprintf(g_log_file, "%s\n", buf); fflush(g_log_file); }
}

static int file_exists(const char* path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

int tint_kill_file_present(const char** out_path) {
    if (file_exists(TINT_KILL_PATH_SWITCH)) {
        if (out_path) *out_path = TINT_KILL_PATH_SWITCH;
        return 1;
    }
    if (file_exists(TINT_KILL_PATH_KAIHEN)) {
        if (out_path) *out_path = TINT_KILL_PATH_KAIHEN;
        return 1;
    }
    return 0;
}
