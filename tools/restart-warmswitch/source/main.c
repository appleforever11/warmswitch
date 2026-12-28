// Restart warmswitch-daemon cleanly (Stop -> Start) via HenHomebrewCommand 100
// (RunPluginAction) only — never 106/107. Chains back to sshd.nro afterwards.
#include <switch.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <kaihen.h>

static FILE* g_log;
static void logf_line(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    if (g_log) {
        vfprintf(g_log, fmt, ap);
        fprintf(g_log, "\n");
        fflush(g_log);
    }
    va_end(ap);
}

static int plugin_present(Service* hen, u64* out_pid) {
    HenPluginName n;
    memset(&n, 0, sizeof(n));
    snprintf(n.name, sizeof(n.name), "warmswitch-daemon");
    HenPluginProcess p;
    memset(&p, 0, sizeof(p));
    Result rc = henGetPluginProcess(hen, &n, &p);
    if (out_pid) *out_pid = p.process_id;
    return R_SUCCEEDED(rc) && p.process_id != 0;
}

static void do_action(Service* hen, u32 action, const char* label) {
    HenPluginName n;
    memset(&n, 0, sizeof(n));
    snprintf(n.name, sizeof(n.name), "warmswitch-daemon");
    Result rc = henRunPluginAction(hen, &n, action);
    logf_line("action %s (%u) -> rc=%#x", label, action, rc);
    for (int i = 0; i < 80; i++) {
        svcSleepThread(100000000LL);
        HenPluginActionStatus st;
        memset(&st, 0, sizeof(st));
        Result rcs = henGetPluginActionStatus(hen, &st);
        if (i % 10 == 0 || R_FAILED(rcs) || st.phase == HenPluginActionPhase_Finished || st.phase == HenPluginActionPhase_None) {
            logf_line("  t=%.1fs status rc=%#x phase=%u result=%#x outcome=%u pid=%llu",
                      i * 0.1, rcs, st.phase, st.result, st.outcome, (unsigned long long)st.process_id);
        }
        if (!R_FAILED(rcs) && (st.phase == HenPluginActionPhase_Finished || st.phase == HenPluginActionPhase_None)) {
            logf_line("  finished result=%#x outcome=%u", st.result, st.outcome);
            break;
        }
    }
}

int main(int argc, char** argv) {
    (void)argc; (void)argv;
    fsInitialize();
    fsdevMountSdmc();
    g_log = fopen("sdmc:/switch/warmswitch-daemon/restart.log", "w");
    logf_line("restart-warmswitch starting");

    Service ro = {0}, hen = {0};
    Result rc = kaihenGetRoSession(&ro);
    if (R_SUCCEEDED(rc)) rc = kaihenOpenHomebrewSession(&ro, &hen);
    logf_line("open hen session rc=%#x", rc);

    if (R_SUCCEEDED(rc)) {
        u64 pid = 0;
        int present = plugin_present(&hen, &pid);
        logf_line("before: present=%d pid=%llu", present, (unsigned long long)pid);
        if (present) {
            do_action(&hen, 2 /*Stop*/, "Stop");
            for (int i = 0; i < 30 && plugin_present(&hen, &pid); i++) svcSleepThread(100000000LL);
            if (plugin_present(&hen, &pid)) {
                logf_line("still present after Stop (pid=%llu), trying ForceStop", (unsigned long long)pid);
                do_action(&hen, 4 /*ForceStop*/, "ForceStop");
                for (int i = 0; i < 20 && plugin_present(&hen, &pid); i++) svcSleepThread(100000000LL);
            }
        }
        logf_line("before Start: present=%d pid=%llu", plugin_present(&hen, &pid), (unsigned long long)pid);
        do_action(&hen, 1 /*Start*/, "Start");
        for (int i = 0; i < 30 && !plugin_present(&hen, &pid); i++) svcSleepThread(100000000LL);
        logf_line("after Start: present=%d pid=%llu", plugin_present(&hen, &pid), (unsigned long long)pid);
        serviceClose(&hen);
    }
    serviceClose(&ro);
    logf_line("chaining back to sshd.nro");
    if (g_log) { fclose(g_log); g_log = NULL; }
    envSetNextLoad("sdmc:/switch/sshd/sshd.nro", "sdmc:/switch/sshd/sshd.nro");
    return 0;
}
