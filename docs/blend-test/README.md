# blend-test — Switch 2 overlay blend-value probe (image_desc bits 14..15)

Empirically determines which of the four `image_desc` blend values (header bits
14..15 = 0/1/2/3) gives **MULTIPLY / dst-color** blending (`out = src*dst`)
instead of premultiplied alpha (`out = src + dst*(1-a)`), so a red tint overlay
(`R=1, G=0.35, B=0.35`) can be used to tint the game/HOME screen while keeping
blacks black.

Render-only and transient: worst case is a wrong-looking overlay that is torn
down at exit. It never opens `disp:s`, never touches HEN/Kanso files, and every
NRO chains back to `sdmc:/switch/sshd/sshd.nro`.

## How the test works

Two static full-screen overlay planes are stacked through the VI2 overlay route
(`vi2:v` IGrvisorSession sel=7 / `vi2:m2` sel=0x8001 handshake, ported 1:1 from
libtesla's `Vi2Surface` in libultrahand-nx2):

| Plane | Screen | Display name | Content | image_desc blend |
|---|---|---|---|---|
| LOWER | screen1 | `overlay` | two-tone TEST PATTERN: left half pure black `(0,0,0)`, right half pure white `(255,255,255)`, alpha 255 | 2 (premultiplied + opaque = opaque replace) |
| UPPER | screen2 | `overlay0` (fallback `overlay2`) | RED TINT source: uniform `(255,89,89,255)` = `(1.0, 0.35, 0.35)` | **0/1/2/3 — the value under test** |

screen2 composites above screen1 and screen0 (game/HOME), so the tint blends
against the guaranteed dark (left) and bright (right) halves of the pattern.
The pattern is the `dst` of the blend; the tint is the `src`.

Expected on-screen result per blend value:

| Blend value | Left half (black dst) | Right half (white dst) | Verdict |
|---|---|---|---|
| **MULTIPLY** (`out = src*dst`) | stays **BLACK** | turns **RED** | this is the one wanted for the red tint |
| **ADDITIVE** (`out = src+dst`) | turns **RED** | saturates **WHITE** | wrong for a tint |
| **PREMULTIPLIED** (`out = src + dst*(1-a)`, a=255) | uniform **RED** | uniform **RED** | red wash on both halves |
| other/none | any of the above, or pattern shows through unchanged | | record what you see |

Run the four NROs in order and read the table: the blend value whose result row
matches is the multiply/dst-color value. That is the value to put in bits 14..15
of the `image_desc` for the red-tint overlay.

## Files

- `source/main.c` — the whole probe (VI2 handshake, two planes, present loop,
  teardown, chain-back). `#define BLEND_VALUE 0..3` at the top, overridable at
  runtime by `argv[1]` (`'0'`..'`'3'`).
- `Makefile` — devkitPro/libounce Switch 2 build (template: `wp-probe`).

Built NROs (run one per blend value):

- `blend-test.nro` — default build (BLEND_VALUE 0, same as b0)
- `blend-test-b0.nro`, `blend-test-b1.nro`, `blend-test-b2.nro`,
  `blend-test-b3.nro` — one per blend value

## Build

```sh
cd /home/habs/swi/redtint/blend-test
docker run --rm -v "$PWD":/work -w /work -e DEVKITPRO=/opt/devkitpro ounce-devkit:latest make
```

(Verified locally: clean build, exit 0, all five NROs produced, `NRO0` magic.)

## Test procedure (on console)

1. Copy the NROs to the SD card, e.g. `sdmc:/switch/redtint/`:
   `blend-test-b0.nro`, `blend-test-b1.nro`, `blend-test-b2.nro`,
   `blend-test-b3.nro`.
2. Make sure the console shows something behind the overlay (any game or the
   HOME menu — irrelevant to the result, the pattern supplies the dark/bright
   halves, but it confirms the overlay renders over game/HOME).
3. Launch `blend-test-b0.nro` from the homebrew menu (via sshd as usual).
   Within ~2 s the screen should show: **left half black, right half white
   under a red tint**, full screen. The overlay stays up (route enabled).
4. Compare the halves against the table above. Write down what you see.
5. Press **+** on the controller to end the test (or wait 300 s). The NRO
   empties its layers, disables the route, gives every session/handle back and
   returns to `sshd.nro` (mandatory chain-back).
6. Repeat steps 3–5 with `blend-test-b1.nro`, `-b2`, `-b3`.
7. The value whose observed result matches the **MULTIPLY** row
   (left stays black, right turns red) is the multiply/dst-color blend value.
   Use it in bits 14..15 of the tint image's `image_desc`.

A log is written to `sdmc:/switch/redtint/blend_test.log` (fallback
`sdmc:/switch/blend_test.log`) with every IPC result, the active blend value and
the teardown sequence.

## Interpreting ambiguous results

- **All four values look identical (uniform red over both halves):** the tint
  plane is replacing instead of blending (or screen2 does not blend against
  screen1). The blend bits then have no effect in this stacking; note it and
  re-test with the pattern behind a game's dark/bright scene instead.
- **Pattern is not visible at all:** the lower plane failed — check the log for
  `FATAL: pattern plane`. Only `vi2:m2`/`vi2:v`/UserQuick are used; nothing else
  touches display state.
- **Tint plane fails (`FATAL: tint plane`):** only the black/white pattern shows;
  no blend test possible. Log shows which display name (`overlay0`/`overlay2`)
  failed to open.
- **Left half shows game content:** the pattern plane is not opaque; alpha 255
  plus blend=2 should prevent this.
- **Tint looks blue instead of red:** the swizzle order differs from RGBA8888;
  the blend comparison is still valid.

## Safety constraints (enforced in code)

- No `disp:s` session is ever opened (its cmd 0 = persistent color inversion).
- No HEN/Kanso files touched; `HenHomebrewCommand 107` never called.
- Every NRO ends with `envSetNextLoad("sdmc:/switch/sshd/sshd.nro",
  "sdmc:/switch/sshd/sshd.nro")`.
- Render-only, transient: teardown presents "nothing" on each layer, disables
  the vi2:m2 route, detaches/closes layers and displays, destroys the UserQuick
  surfaces, frees the nvmap allocations and unbinds the process key. Worst case
  is a wrong-looking overlay while it is up.
