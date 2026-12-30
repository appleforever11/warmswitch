// WarmSwitch overlay for Ultrahand (Switch 2 only): a plugin on/off toggle and
// a warmth slider, nothing else.  Adjusting warmth writes the SAME config.ini
// warmswitch-ctl.nro writes, so the two UIs never disagree (common/tint_warmth.h).
#define TESLA_INIT_IMPL
#include <tesla.hpp>
#include <kaihen.h>
#include <cstdio>
#include <cstring>
#include <sys/stat.h>
#include "tint_config.h"
#include "tint_common.h"
#include "tint_warmth.h"

static Service g_hen;
static bool    g_hen_ok = false;
static bool    g_sd_ok  = false;

static void hen_connect() {
    if (g_hen_ok) return;
    Service ro = {};
    if (R_FAILED(kaihenGetRoSession(&ro))) return;
    if (R_FAILED(kaihenOpenHomebrewSession(&ro, &g_hen))) return;
    g_hen_ok = true;
}

// 1 = running, 0 = not, -1 = unknown (no HEN session).
static int plugin_running() {
    if (!g_hen_ok) return -1;
    HenPluginName n;
    for (u32 i = 0; i < 32; ++i) {
        if (R_FAILED(henGetRunningPluginName(&g_hen, i, &n))) break;
        if (std::strncmp(n.name, DAEMON_NAME, HEN_PLUGIN_NAME_SIZE) == 0) return 1;
    }
    return 0;
}

#define WS_TINT_REQUEST_FLAG "sdmc:/switch/warmswitch-daemon/TINT_REQUESTED"

// Tell the daemon to take over: it will ForceStop nx-ovlloader (a different process) and open
// vi2:v itself, then tint. We just drop the flag and close this overlay page; no ForceStop from
// here (we are inside the loader and must not kill ourselves mid-action).
static void request_daemon_tint(void) {
    mkdir("sdmc:/switch", 0777);
    mkdir("sdmc:/switch/warmswitch-daemon", 0777);
    FILE* f = fopen(WS_TINT_REQUEST_FLAG, "wb");
    if (f) fclose(f);
}

// Start/stop the warm tint daemon directly (used for the plain on/off without a hand-off).
static void plugin_set_running(bool want) {
    if (!g_hen_ok) return;
    const int cur = plugin_running();
    if (cur < 0 || (want ? cur == 1 : cur == 0)) return;   // already there
    HenPluginName name = {};
    std::snprintf(name.name, sizeof(name.name), "%s", DAEMON_NAME);
    henRunPluginAction(&g_hen, &name, want ? HenPluginAction_Start : HenPluginAction_Stop);
}

// Current slider position, read fresh from the config on disk.
static int current_warmth() {
    TintConfig c;
    tint_config_load(&c);
    return warmth_from_values(c.a_pct, c.f);
}

static void save_warmth(int index) {
    TintConfig c;
    tint_config_load(&c);          // preserves autostop_sec, heartbeat, ui_owner
    warmth_apply(&c, index);       // a/f from the preset + enabled=1
    c.ui_owner = 0;                // the overlay does NOT own the screen; the daemon keeps tinting
    c.heartbeat_ms = tint_wall_ms();
    tint_config_save(&c);
}

class WarmSwitchGui : public tsl::Gui {
public:
    WarmSwitchGui() = default;

    virtual tsl::elm::Element* createUI() override {
        auto* frame = new tsl::elm::OverlayFrame(PKG_TITLE, "Warm tint");
        auto* list  = new tsl::elm::List();

        const int running = plugin_running();
        m_toggle = new tsl::elm::ToggleListItem("Enable WarmSwitch tint", running == 1);
        m_toggle->setStateChangedListener([this](bool on) {
            if (m_transition) return;
            if (on) {
                m_transition = true;
                // Start the daemon if it isn't already running (after a plugin reload it is stopped).
                // HEN launches it in a separate process, so it survives our own close. Then drop
                // the request flag: the DAEMON ForceStops nx-ovlloader and opens vi2:v for the tint.
                HenPluginName dn = {};
                std::snprintf(dn.name, sizeof(dn.name), "%s", DAEMON_NAME);
                if (g_hen_ok) (void)henRunPluginAction(&g_hen, &dn, HenPluginAction_Start);
                svcSleepThread(200'000'000LL);   // give it a moment to come up
                request_daemon_tint();
                tsl::Overlay::get()->close();
            } else {
                plugin_set_running(false);
            }
            m_transition = false;
        });
        list->addItem(m_toggle);

        const int warmth = current_warmth();
        m_bar = new tsl::elm::StepTrackBarV2("Warmth", "", WARMTH_COUNT, 0, WARMTH_COUNT - 1, "K");
        m_bar->setValueAndIndex(warmth);
        m_bar->setSimpleCallback([this](s16 value, s16) {
            save_warmth(value);
            this->updateBarLabel(value);
        });
        list->addItem(m_bar);

        m_warmthDetail = new tsl::elm::ListItem("Temperature");
        list->addItem(m_warmthDetail);
        this->updateBarLabel(warmth);

        m_status = new tsl::elm::ListItem("");
        list->addItem(m_status);
        this->updateStatus();

        m_hint = new tsl::elm::ListItem("Enabling closes Ultrahand and starts the tint.\n"
                                        "Hold your open combo later to return here.\n"
                                        "Left/right = cooler/warmer. B = back.");
        list->addItem(m_hint);

        frame->setContent(list);
        return frame;
    }

    void updateBarLabel(int index) {
        char text[64];
        std::snprintf(text, sizeof text, "%d K  (alpha %d%%, floor %d)",
                      warmth_kelvin(index), warmth_alpha_pct(index), warmth_floor(index));
        m_warmthDetail->setValue(text);
    }

    void updateStatus() {
        const int r = plugin_running();
        const char* s = r < 0 ? "kaiHEN not reachable (start from hbmenu?)"
                        : r ? "warmswitch-daemon: RUNNING"
                            : "warmswitch-daemon: STOPPED - toggle on to tint";
        m_status->setText(s);
    }

    virtual void update() override {
        // Refresh the status text only. We deliberately do NOT call m_toggle->setState() here:
        // that would fire the listener and issue a start/stop, which during the hand-off
        // (Ultrahand closing, daemon still starting) would kill the daemon we just launched.
        // The toggle's visual state is driven by the listener (user action) and by updateStatus.
        this->updateStatus();
    }

private:
    tsl::elm::ToggleListItem*  m_toggle = nullptr;
    tsl::elm::StepTrackBarV2*  m_bar    = nullptr;
    tsl::elm::ListItem*        m_warmthDetail = nullptr;
    tsl::elm::ListItem*        m_status = nullptr;
    tsl::elm::ListItem*        m_hint   = nullptr;
    bool                       m_transition = false;
};

class WarmSwitchOverlay : public tsl::Overlay {
public:
    virtual void initServices() override {
        tsl::hlp::doWithSmSession([this] {
            Result rc_fs = fsInitialize();
            Result rc_sd = fsdevMountSdmc();
            g_sd_ok = R_SUCCEEDED(rc_sd);
            (void)rc_fs;
            mkdir("sdmc:/kaihen", 0777);
            mkdir("sdmc:/kaihen/plugins", 0777);
            mkdir(PATH_DAEMON_DIR, 0777);
            mkdir("sdmc:/switch", 0777);
            mkdir(PATH_DIR_SWITCH, 0777);
            hen_connect();
        });
    }
    virtual void exitServices() override {
        if (g_hen_ok) { serviceClose(&g_hen); g_hen_ok = false; }
        fsdevUnmountAll();
        fsExit();
    }
    virtual std::unique_ptr<tsl::Gui> loadInitialGui() override {
        return std::make_unique<WarmSwitchGui>();
    }
};

int main(int argc, char* argv[]) {
    (void)g_sd_ok;
    return tsl::loop<WarmSwitchOverlay>(argc, argv);
}
