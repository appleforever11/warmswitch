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

static int plugin_pid(Service* hen, const char* name, u64* out_pid) {
    HenPluginName n;
    memset(&n, 0, sizeof(n));
    snprintf(n.name, sizeof(n.name), "%s", name);
    HenPluginProcess p;
    memset(&p, 0, sizeof(p));
    Result rc = henGetPluginProcess(hen, &n, &p);
    if (R_FAILED(rc)) return 0;
    if (out_pid) *out_pid = p.process_id;
    // state field if present
    return 1;
}

static void list_running(Service* hen) {
    for (u32 i = 0; i < 32; i++) {
        HenPluginName n;
        memset(&n, 0, sizeof(n));
        Result rc = henGetRunningPluginName(hen, i, &n);
        if (R_FAILED(rc)) break;
        HenPluginProcess p;
        memset(&p, 0, sizeof(p));
        Result rc2 = henGetPluginProcess(hen, &n, &p);
        logf_line("running[%u]: '%s' proc_rc=%#x pid=%llu", i, n.name, rc2, (unsigned long long)p.process_id);
    }
}

static void do_action(Service* hen, const char* name, u32 action, const char* label) {
    HenPluginName n;
    memset(&n, 0, sizeof(n));
    snprintf(n.name, sizeof(n.name), "%s", name);
    Result rc = henRunPluginAction(hen, &n, action);
    logf_line("action %s (%u) on '%s' -> rc=%#x", label, action, name, rc);
    for (int i = 0; i < 60; i++) {
        svcSleepThread(100000000LL); // 0.1s
        HenPluginActionStatus st;
        memset(&st, 0, sizeof(st));
        Result rcs = henGetPluginActionStatus(hen, &st);
        if (i % 10 == 0 || R_FAILED(rcs) || st.phase == HenPluginActionPhase_Finished || st.phase == HenPluginActionPhase_None) {
            logf_line("  t=%.1fs status rc=%#x phase=%u stage=%u result=%#x outcome=%u pid=%llu",
                      i * 0.1, rcs, st.phase, st.stage, st.result, st.outcome, (unsigned long long)st.process_id);
        }
        if (!R_FAILED(rcs) && (st.phase == HenPluginActionPhase_Finished || st.phase == HenPluginActionPhase_None)) break;
    }
    list_running(hen);
}

int main(int argc, char** argv) {
    (void)argc; (void)argv;
    fsInitialize();
    fsdevMountSdmc();
    g_log = fopen("sdmc:/switch/redtint/kill.log", "w");
    logf_line("kill-redtint starting");

    Service ro = {0}, hen = {0};
    Result rc = kaihenGetRoSession(&ro);
    logf_line("kaihenGetRoSession rc=%#x", rc);
    if (R_SUCCEEDED(rc)) {
        rc = kaihenOpenHomebrewSession(&ro, &hen);
        logf_line("kaihenOpenHomebrewSession rc=%#x", rc);
    }

    if (R_SUCCEEDED(rc)) {
        logf_line("-- BEFORE --");
        list_running(&hen);

        // First try graceful stop (5s max wait)
        do_action(&hen, "redtint", 2 /*Stop*/, "Stop");

        // Check whether redtint is still listed/running; if so ForceStop
        u64 pid = 0;
        int present = plugin_pid(&hen, "redtint", &pid);
        logf_line("after Stop: present=%d pid=%llu", present, (unsigned long long)pid);
        (void)present;
        do_action(&hen, "redtint", 4 /*ForceStop*/, "ForceStop");
        u64 pid2 = 0;
        int present2 = plugin_pid(&hen, "redtint", &pid2);
        logf_line("after ForceStop: present=%d pid=%llu", present2, (unsigned long long)pid2);
        serviceClose(&hen);
    }

    logf_line("kill-redtint done; chaining back to sshd.nro");
    if (g_log) { fclose(g_log); g_log = NULL; }
    Result rce = envSetNextLoad("sdmc:/switch/sshd/sshd.nro", "sdmc:/switch/sshd/sshd.nro");
    (void)rce;
    return 0;
}
