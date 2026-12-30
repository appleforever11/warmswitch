# warmswitch

![WarmSwitch config UI — The Starry Night with Night Light temperature preview](docs/ui_preview_main.png)

**WarmSwitch** is an implementation of Android's "night light" feature (aka "Night Mode" in SteamOS, "Night Shift" in MacOS) for Nintendo Switch 2. It applies a configurable red tint to the screen while gaming to limit blue light exposure, which may help to reduce eye strain or post-concussive symptoms, or some people just prefer it. For technical reasons, the color filter isn't exactly the same as Android's but a best-effort approximation.

To prevent bugs, the tint is disabled on the lock screen, quick settings / volume, and power menu.

## Install

Start with kaiHEN 1.0.0 or later and the [Switch 2 build of Ultrahand Overlay](https://github.com/ppkantorski/Ultrahand-Overlay#switch-2) (2.7.0 or later). Ultrahand's `sdout-ounce.zip` includes the overlay loader.

Extract the WarmSwitch release ZIP to the root of your SD card, or copy these four files individually.

```
sdmc:/kaihen/plugins/warmswitch-daemon/warmswitch-daemon.nso
sdmc:/kaihen/plugins/warmswitch-daemon/toolbox.json
sdmc:/switch/warmswitch/warmswitch-ctl.nro
sdmc:/switch/.overlays/warmswitch-overlay.ovl
```

For manual startup, create an empty `sdmc:/kaihen/plugins/warmswitch-daemon/flags/manual.flag`. This lets Ultrahand start the daemon when you enable the tint.

When replacing the `.nso` manually, delete the auto-generated `warmswitch-daemon.nsp` file as well.

To manually change config, edit these files (written by the ctl app):

```
sdmc:/kaihen/plugins/warmswitch-daemon/config.ini   (primary)
sdmc:/switch/warmswitch-daemon/config.ini           (fallback)
```

Default `config.ini`: `enabled=1`, `a=18`, `f=11` (2850 K preset), `autostop_sec=0`.

## Use

1. Open **WarmSwitch** in Ultrahand and adjust **Warmth** with `←/→`.
2. Turn on **Enable WarmSwitch tint**. If the daemon was already running and the toggle is on, switch it off and back on to request the tint.
3. WarmSwitch takes over the display overlay while the tint is active. Hold your Ultrahand button combo (default `ZL + ZR + D-pad Down`) to release the tint and restart the overlay loader.

The **WarmSwitch** app in hbmenu (`warmswitch-ctl.nro`) previews the same settings. Adjust temperature with `←/→`, `L/R` or `ZL/ZR`, or press **A** for advanced settings. Clicking the left stick starts or stops the daemon. Use the Ultrahand toggle to request the in-game tint.

To force a stop, create `sdmc:/switch/warmswitch-daemon/STOP` via FTP. Delete it before starting again.

## Build & test

Build in the `ounce-devkit` Docker container:

```sh
docker run --rm -v "$PWD":/work -w /work -e DEVKITPRO=/opt/devkitpro \
  ounce-devkit:latest make            # both halves
# custom display title / package stem:
#   make PKG_TITLE="WarmSwitch" PKG=warmswitch
docker run --rm -v "$PWD":/work -w /work -e DEVKITPRO=/opt/devkitpro \
  ounce-devkit:latest make nro        # ctl only
docker run --rm -v "$PWD":/work -w /work -e DEVKITPRO=/opt/devkitpro \
  ounce-devkit:latest make plugin     # daemon only
```

Host unit tests (no console or devkit needed):

```sh
./tests/run_tests.sh
```

Toolchain: `aarch64-none-elf-gcc -mcpu=cortex-a78c+crypto` with libounce (`-lounce -lnx` for ctl; `-lkaihen_plugin -lounce_core` for daemon).
Outputs: `warmswitch-ctl.nro` and `plugins/warmswitch-daemon/warmswitch-daemon.nso`.

`tools/` also contains `start-warmswitch`, `kill-redtint` and `restart-warmswitch` NRO sources used for debugging.

### Ultrahand overlay

From the repository root, check out [ppkantorski's libultrahand](https://github.com/ppkantorski/libultrahand/tree/v2.7.0) and build the Switch 2 target. Mount the entire repository so the overlay can use the shared code in `common/`.

```sh
git clone --depth 1 --branch v2.7.0 https://github.com/ppkantorski/libultrahand.git overlay/lib/libultrahand
docker run --rm -v "$PWD":/work -w /work -e DEVKITPRO=/opt/devkitpro \
  ghcr.io/doofenshmirtz-homebrew-incorporated/buildcontainer:latest make -C overlay ounce
```

With the devkit installed locally, run `make -C overlay ounce`. The output is `overlay/warmswitch-overlay.ovl`.

## License / attribution

Code: **AGPL-3.0-only**, see [`LICENSE`](LICENSE).
