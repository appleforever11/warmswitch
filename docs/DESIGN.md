# WarmSwitch design notes, safety rules and hardware gotchas

Detailed background moved out of the top-level `README.md` to keep it short. Code paths are relative to the repository root.

## The tint

The compositor has no `src*dst` multiply blend (image_desc blend bits 14..15:
`0` opaque, `1` straight alpha, `2` premultiplied, `3` = 2). So the overlay
uses premultiplied `(F, 0, 0, A)`:

```
out = (F, 0, 0) + dst * (1 - A)        A = round(a_pct * 255 / 100)
```

- **Alpha** (`a` in config, 0..95 %) — overlay opacity / dim strength. `0` = no dim.
- **Red Floor** (`f` in config, 0..60) — constant red added to every pixel.
  **Red Floor = 0 keeps pure black pure black** (no "milky" blacks);
  small `Red Floor` values (8–18) give a gentle warm lift without washing blacks out.

## Simplified UI: Night Light temperature + hidden Advanced

By default the ctl app shows **one slider: `NIGHT LIGHT TEMP`**, with **16 presets**
in `common/nl_presets.h`:

- Indices 0..7: Android Night Light's 8 temperatures (`4082, 3800, 3500, 3200, 3000, 2850, 2700, 2596 K`; **2850 K** is the default).
- Indices 8..15: 8 extra-warm temperatures for people who like it really warm (`2400, 2200, 2000, 1800, 1600, 1400, 1200, 1000 K`).

| K | 4082 | 3800 | 3500 | 3200 | 3000 | **2850** | 2700 | 2596 | 2400 | 2200 | 2000 | 1800 | 1600 | 1400 | 1200 | 1000 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| Alpha % | 12 | 13 | 14 | 15 | 17 | **18** | 19 | 20 | 22 | 24 | 27 | 30 | 34 | 38 | 43 | 48 |
| Red Floor | 8 | 8 | 9 | 9 | 10 | **11** | 11 | 12 | 12 | 13 | 14 | 15 | 15 | 16 | 17 | 18 |

Why the curve keeps `Alpha` well above `Red Floor`: with `out = (F,0,0) + dst*(1-A)`
and no `src*dst` multiply, pushing `Red Floor` high turns shadows and blue skies
maroon/plum and lifts black levels. Keeping `Red Floor` small while `Alpha` leads
gives a warm-dim shift that stays comfortable on dark screens.

Android's exact Night Light is a **per-channel linear-light matrix**
(`out = M(T) * in`, black → black). Exact Night Light needs `vi2` CMU/HWC color
transforms that this hardware does not expose to homebrew (`disp:s` CMU modes are
only None / Invert / HighContrast / Grayscale; Fizeau's `nvdisp` ioctl is
Switch-1-only; blind overlay probing was abandoned after disassembling the blend
modes). So the presets are warm-dim approximations, not true per-channel Kelvin
multiplies: blue skies become muted slate/dusty blue rather than amber, and
shadows keep a slight warm cast.

**Advanced view (hidden by default)** is opened with **`A`** (and `A` again goes
back to the temperature view):

- `UP`/`DOWN`: **ALPHA (DIM)** (`L`/`R` shoulder: ±5 %)
- `LEFT`/`RIGHT`: **RED FLOOR**
- Editing values away from a preset shows `NIGHT LIGHT TEMP: CUSTOM` on return.

### Controls (config UI)

| Button | Main view | Advanced view |
|---|---|---|
| `L` / `R` / `ZL` / `ZR` / `←` / `→` | Cooler / warmer temperature | `L`/`R` = Alpha ±5 %, `←`/`→` = Red Floor |
| `↑` / `↓` | (unused) | Alpha (dim) % |
| `A` | Open Advanced | Back to temperature view |
| `X` | Toggle tint on/off | Toggle tint on/off |
| `B` | Hide panel (press `B` again to show it again) | Same |
| L-stick click | Start / stop `warmswitch-daemon` (the **only** start path in ctl) | Same |
| `+` or **HOME** | Exit cleanly (tint stays controlled by the daemon) | Same |

Holding a direction repeats at **20 steps/s** (2× the original speed).
`ui_owner` heartbeat updates coalesce SD writes (at most one write per 150 ms
when changing, at least one per 1 s while open). The config UI **never**
auto-starts the plugin and never auto-exits after 30 s (`autostop_sec` only
applies to the daemon).

### Previews

Rendered host-side directly from `paint_config_ui()` in `source/main.c`:

- `ui_preview_main.png` — main Night Light temperature view (plugin OFF, so the right pane previews the tint in software)
- `ui_preview_advanced.png` — Advanced view

## Lock screen, quick settings and power menu (why the lock screen used to go red-black)

While `vi2:m2` is enabled, our route **overrides `screen0`** and pins it to a
single PID (HOME = `adraw`, or the running game). On Switch 2, the sleep/wake
lock screen ("press 3 times to unlock") renders through `am`/`adraw`'s own
compositor state, **not** that pinned application PID — and **no applet logs an
`InFocus` event before the lock screen is passed**. Keeping `m2` on with
`screen0` pinned to HOME's PID showed a black surface plus our red overlay:
a solid reddish-black lock screen.

The daemon now runs a pure-C state machine (`common/sys_gate.c` /
`common/sys_gate.h`, unit-tested in `tests/test_sys_gate.c`) modeled on
`libtesla` (`libultrahand-nx2`) and `nx2-imgui`:

- **Sleep / lock screen:** `pdm:qry` `PowerStateChange` `2` (sleep) or `3` (wake)
  sets `asleep=1`. While `asleep=1` the daemon turns **`m2` OFF**, empties the
  layer, and unroutes `screen1` — `screen0` and `screen1` go **100% back to the
  system** (`am`/`adraw`), so the lock screen renders natively, untinted and
  fully visible. `asleep` clears **only** on a fresh applet `InFocus` event
  (which Switch 2 logs only after unlock), never on wake (`Power(3)`) or on a
  button press. At daemon start it replays the recent play log (last 64 entries)
  so starting while unlocked turns tint on immediately and starting on the lock
  screen keeps tint off until unlock.
- **HOME / quick settings:** a HOME press hides the tint during the press +
  350 ms transition settle; a short press then returns the tint on HOME (which
  is verified working). A ≥500 ms HOME hold flags quick settings open; tint
  stays OFF until closed by `B`, touch put down and lifted outside the panel
  (`x < 797`), a `HOME`/`POWER` press, or a post-open applet `InFocus` event
  (compared against the event's own `timestamp_user` wall time).
- **Power menu:** flagged on a ≥3000 ms power hold (or `Power(2)` from sleep).
  Closes on `B`, on `A` (after 700 ms, covering the Power-Off/Restart
  confirmation that follows), on a tap of the `Close` row, or on HOME/POWER/sleep.
  Touching elsewhere does not close it.
- **Screenshots:** capture-button press hides the tint for 600 ms so the system
  screenshot succeeds without our `screen0` route in it.
- **When the tint re-appears:** `screen0` is freshly re-resolved via `pm:dmnt`
  (`pmdmntGetApplicationProcessId` vs HOME `0x0400000000000072` fallback
  `0x0400000000001000`, gated by `game_in_front` from `pdm:qry`) right before
  showing, never using a cached pre-sleep PID.
- **Honest tradeoff:** because tint hides on the lock screen and quick settings,
  those screens are at **normal brightness** (tint off), not tinted.

- **Volume OSD (`System Speakers`):** the stock volume indicator renders in the system composition that `vi2:m2` overrides, so it is hidden while the tint overlay is active. When read-only `audctl` polling sees the target volume, default output target, or mute state change, the daemon calls `sys_gate_notify_volume()` which sets an independent `vol_hide_until` timer (`SYS_GATE_VOLUME_HIDE_MS = 2800` ms). While active, `m2` turns OFF so the stock volume bar draws normally. Each further change refreshes the timer, and the tint returns automatically 2.8 s after the last change. `vol_hide_until` is separate from `hide_until` so HOME/settle logic never clears it early.

## Safety rules

- **Never opens `disp:s`** (its cmd 0 = persistent color inversion). Never blind-probes display services.
- **Never does `disp:ev` DSI writes.**
- Never modifies HEN/Kanso files. Never calls `HenHomebrewCommand` 106 or 107.
  The only HEN command used is `RunPluginAction` (100), only on an explicit L-stick click.
- Overlay work is render-only and transient: **a power cycle always clears it.**
  Every stand-down / hide / disable / shutdown calls `vi2_overlay_remove_from_screen()`
  first (`m2SetEnabled(false)` → hands `screen0` and `screen1` back to `am`/`adraw`,
  then empties the layer and unroutes `screen1`).
- `flags/manual.flag` is honored by HEN at boot: **no surprise autostart.**
- The daemon never calls `fsInitialize()`/`fsdevMountSdmc()` (that would
  domain-convert HEN's shared `fsp-srv` override). It mounts SD through
  `pluginRuntimeBorrowFilesystemRoot()` + `FsProxyCommand_OpenSdCardFileSystem` (cmd 18).
  Without an SD card the daemon runs idle with tint hidden.

## Design notes / gotchas learned on hardware

- `vi2:v` sel=7 (`IGrvisorSession`) is a **single shared instance system-wide**;
  a second open by any process fails with `0x1872`. Only the daemon opens it.
- The display keeps a picture only while frames keep arriving: the daemon
  re-presents the tint every 100 ms while showing.
- HID setup in the daemon uses `HidNpadStyleSet_NpadStandard | HidNpadStyleTag_NpadSystemExt`
  for players 1–8 + Handheld (libkaihen `PLUGINS.md` rule so HEN's controller
  checks at game launch keep working) and `hidsysActivateHomeButton` /
  `hidsysActivateSleepButton` / `hidsysActivateCaptureButton` (no applet session needed).
- Heartbeats between the two processes use wall clock (`timeGetCurrentTime`,
  Unix ms), not `armGetSystemTick()` (per-process, incomparable).
- Keep the plugin's log as append-and-close per line; a `FILE*` held open is
  unreadable over ftpd/sshd.
- `sshd` on TCP 2222 provides a minimal built-in shell (`ls`/`cat`/`mv`/`launch`, not ash) plus SFTP for file transfer; `scp` exec is unsupported. FTP on TCP 5000 is only up when the `ftpd` plugin is running.
- Volume-button GPIO pads 25/26 return `0x1f866` when opened by the plugin on hardware, so volume-OSD detection uses read-only `audctl` polling (`audctlGetTargetVolume` / `audctlGetDefaultTarget` / `audctlIsTargetMute`), which succeeds (`rc=0`).
