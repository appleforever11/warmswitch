# warmswitch-daemon.nso — the persistent warm tint (kaiHEN plugin)

The transparent-tint half of **warmswitch**. See `../../docs/DESIGN.md` for
the design, tint math, lock-screen handling and safety rules (and `../../README.md`
for install/usage).

## What it does

Holds the **single shared `vi2:v` grvisor session** and composites a
premultiplied `(F, 0, 0, A)` plane over `screen1`, so whatever is in front
(HOME, a game, or the `warmswitch-ctl` config UI) keeps rendering underneath:

```
out = (F, 0, 0) + dst * (1 - A)
```

- Re-reads `config.ini` every 100 ms and applies `enabled` / `a` / `f` live.
- Re-routes `screen0` to the **focused** process (`pmdmntGetApplicationProcessId`
  for games vs HOME `0x0400000000000072`, fallback `0x0400000000001000`, gated by
  `game_in_front` from `pdm:qry`), and re-resolves a fresh PID right before
  re-showing the tint after any hide.
- Re-presents the tint every 100 ms: the display keeps a picture only while
  frames keep arriving, and a single present leaves the layer empty (black).
- **System gate (`common/sys_gate.c`)**: turns `m2` **OFF** (full system control
  of `screen0`/`screen1`, tint removed) during sleep/lock screen (`PowerStateChange`
  2/3 until a fresh applet `InFocus` after unlock), quick settings (HOME hold
  ≥500 ms, or B/touch/HOME-close), power menu (POWER hold ≥3000 ms, closed by B,
  A+700 ms, Close-row tap, or HOME/POWER/sleep), HOME button transition settle
  (350 ms), screenshot capture (600 ms), and physical volume changes (via
  read-only `audctl` polling, 2.8 s after the last change so the System Speakers
  OSD shows). Short HOME presses return to tint on HOME after the transition settles.
- While `warmswitch-ctl` is in front (fresh `ui_owner` heartbeat, wall clock),
  the tint **stays on** over HOME/games behind it — that is the live preview;
  the ctl app leaves both painting panes untinted when `PLUGIN: ON` so the real
  overlay is never doubled.

## Install

```
sdmc:/kaihen/plugins/warmswitch-daemon/warmswitch-daemon.nso
sdmc:/kaihen/plugins/warmswitch-daemon/toolbox.json
sdmc:/kaihen/plugins/warmswitch-daemon/flags/manual.flag      # keep: no boot autostart
```

Delete any stale `warmswitch-daemon.nsp` next to the `.nso` when updating it
(HEN re-packages the `.nso` on launch).

The folder name **must** equal the plugin name (`$(PKG)-daemon`): HEN
registers it under that name and `warmswitch-ctl` starts/stops it by that name.
`warmswitch-ctl` never starts the daemon on launch — only on an explicit
**L-stick** click (`HenHomebrewCommand` 100, `RunPluginAction`).

## Stopping it (all clean)

- **HEN menu → Stop / Restart**: the daemon publishes a control service
  (`pluginRuntimeInitializeWithService` + `pluginServiceAcceptExit`), so the
  request becomes a clean exit instead of `pmshellTerminateProcess`.
- **STOP file** (controller-free): create
  `sdmc:/switch/warmswitch-daemon/STOP` or
  `sdmc:/kaihen/plugins/warmswitch-daemon/STOP`. Checked every 100 ms.
  Delete it before starting the daemon again.
- **Power cycle**: the overlay is render-only state in this process.

Every exit path turns the `vi2:m2` route OFF first (hands `screen0` and
`screen1` back to the system), empties the layer, then runs the full
`vi2_overlay_shutdown()` and releases HID / `pdm:qry` sessions.

## Filesystem & HID

The daemon never calls `fsInitialize()`/`fsdevMountSdmc()`: on Switch 2 that
domain-converts HEN's shared `fsp-srv` override. It mounts the SD card through
`pluginRuntimeBorrowFilesystemRoot()` + `FsProxyCommand_OpenSdCardFileSystem`
(cmd 18) and `fsdevMountDevice("sdmc", …)`. This happens **before** the control
service starts (the service threads use the same bootstrap session).

HID uses `HidNpadStyleSet_NpadStandard | HidNpadStyleTag_NpadSystemExt` for
players 1–8 + Handheld (so HEN's input works normally) plus
`hidsysActivateHomeButton` / `hidsysActivateSleepButton` /
`hidsysActivateCaptureButton`. Without an SD card the daemon runs idle (tint hidden).

## Build

From the project root:

    docker run --rm -v "$PWD":/work -w /work -e DEVKITPRO=/opt/devkitpro \
      ounce-devkit:latest make plugin

## Log

`sdmc:/switch/warmswitch-daemon/daemon.log` (append-and-close per line, so it
is readable over ftpd/sshd while the daemon runs). Lock-state transitions are
logged as `[daemon] play-log lock state -> LOCKED/ASLEEP|UNLOCKED ...` and
`[gate] allow=... lock=... qs=... game_front=...`.
