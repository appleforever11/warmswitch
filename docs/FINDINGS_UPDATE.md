# Red tint — findings update (2026-12-27, post codefs-dump)

## Decisive negative: `disp:s` cannot do a red tint
`ISystemDisplayService` cmds 3208–3217 params decoded from `nn::settings::system::TvSettings`
(Lichii `settings_types.h:519`, 0x20 bytes):
```
TvFlag flags; TvResolution tv_resolution; HdmiContentType hdmi_content_type; RgbRange rgb_range;
CmuMode cmu_mode;   // u32: None=0, ColorInvert=1, HighContrast=2, GrayScale=3
u32 tv_underscan;   f32 tv_gama;   f32 contrast_ratio;
```
- 3209 `SetDisplayCmuMode` = enum (None/Invert/HighContrast/GrayScale) — **no hue/red mode**
- 3211 `SetDisplayContrastRatio` = f32 (scalar)
- 3215 `SetDisplayGamma` = f32 (scalar, single gamma)
- 3217 `SetDisplayCmuLuma` = f32 (scalar luma)
- 3208/3210/3214/3216 = matching Getters; 3218 `SetDisplayCrcMode`
**All scalar. No RGB matrix / per-channel gain on the `disp:s` surface.** A hue shift (red) is
impossible here. Fizeau's advantage was bypassing `disp:s` for the raw `NVDISP_SET_CMU` ioctl —
that raw primitive is NOT exposed as a `disp:s` command.

Command IDs appear **nowhere** as immediates in `vi2_text.asm` (no cmp/mov for 3208–3218 / 1200 /
9000 / 0x2328) and no dense ID table in data — dispatch is a generated cmif lookup not yet cracked.
The "3208 as u32" hits (0x371100, 0x3aa28c, 0x3aacc4) are coincident offsets in monotonic
~3000–3400 lookup tables, false positives.

## The real per-channel paths (what's left)

### Path A — `nvdisp_panel_custom_white_point` (the Fizeau-equivalent white balance)
- NVIDIA driver-config store (key prefix `nvdisp_*`), read via internal config-getter `bl 0xab1d0`
  signature `x3=namespace(0x36de33), x4=key, x0=out u64, x1=out buf, w2=bufsize`.
- Two `adr x4, key` sites: text **0x33cee8** (`nvdisp_panel_custom_white_point`) and **0x33cf84**
  (`nvdisp_desktop_debug_screen`). Both are **capability checks**: read 17-byte value, test first
  `u16 == 0x31` (tag/presence), then set a BSS flag. NOT the RGB application site.
- White point is per-channel RGB **by definition** — if writable (per-panel factory calibration vs
  user-settable?) it is the clean scan-out red tint. **UNCONFIRMED: writability + RGB byte format.**
- Sibling keys: `premul_alpha` (0x36951a), `debug_brightness_mapping_enabled` (0x36c9ba),
  `internal_display_hdr_eotf`, `tonemap_function`, `nvdisp_panel_colorspace`.

### Path B — VI2 overlay multiply blend
- Ultrahand `vi2_surface.cpp:163-178`: 128B `image_desc`, hdr `= 0x02 | (color_fam<<2)<<8 |
  (blend<<14) | (w-1)<<32 | (h-1)<<48`. Blend = header bits **14..15**, Ultrahand hardcodes **2**
  (premultiplied). `premul_alpha` config key exists (driver-side).
- Premultiplied-alpha compositing is `out = src + dst·(1−a)` → **uniform dim only, no per-channel**.
  A true red tint needs a **multiply / dst-color blend** (`out = src·dst`; src=(1,k,k)). Whether
  bits 14..15 value 0/1/3 = multiply is **UNVERIFIED** (only 2 seen). Worst case of a wrong value =
  transient wrong-looking overlay (NOT persistent display state) — safe to probe empirically.
- `setPixelBlendDst` (tesla.cpp:2029) shows the renderer can multiply in software, but that's the
  overlay's own elements, not the overlay-over-game layer blend.

## Path A RESULT (2026-12-27, live set:sys probe) — RULED OUT
`wp-probe.nro` (read-only `setsysGetSettingsItemValue{,Size}`, chained back to sshd) enumerated the
display keys. Only `set:sys` namespace **`nv`** returns data:
- `nv`/`nvdisp_panel_custom_white_point` = 2B `30 00`  (a tag, NOT an RGB white point)
- `nv`/`nvdisp_panel_colorspace`         = 3B `70 33 00` (small enum/flags)
- `nv`/`nvdisp_desktop_debug_screen`     = 2B `30 00`
- all CSC / rgb_gain / csc_lut / degamma / regamma / gamma / brightness_mapping_*_coefficient keys = EMPTY
Conclusion: there is **no writable per-channel RGB color value** in settings. A red tint cannot be
done via `set:sys`. The `nvdisp_panel_custom_white_point` is a 2-byte tag (vi2 reads a 17-byte wrap
via its internal config-getter 0xab1d0, capability-checks first u16 == 0x31). The true per-channel
CSC is sealed inside vi2.autogen (ConfigureCsc0C6/precompCscLut), reached only by `disp:s` (scalar-
only) or raw disp:ev DSI writes (forbidden: blind, persistent display risk).

## Path B is the only non-destructive route left
Overlay multiply blend. Big build (the Vi2Surface/libtesla stack) AND depends on a multiply mode
existing in blend bits 14..15 (0/1/3 untested; enum might be opaque/alpha/premult only, in which
case additive red washes blacks + adds light = counterproductive for light sensitivity).

## Recommendation
Both remaining paths need either deeper RE or one safe empirical step:
- **Path B empirical (recommended, low-risk):** render the overlay with blend = 0/1/3 and read the
  composited result (VI2 capture `vi2:scd` / PocVi2Capture) to see which yields multiply. No
  persistent display risk.
- **Path A empirical:** a read-only settings/config probe to dump `nvdisp_panel_custom_white_point`
  format + check writability via set:sys `GetSettingsItemValue`(37/38) — read-only, safe.

`disp:s` CMU route is CLOSED for red. Do NOT probe `disp:s` blindly (cmd 0 = persistent inversion).
