# Red tint — Fizeau (Switch 1) prior art → Switch 2 mapping

Source: `research/Fizeau` (averne/Fizeau, default branch = Tegra X1 / T210).
User pointed here 2026-12-27. Verdict: **conceptually the exact right architecture + reusable
color math, but its write primitive does NOT port** (the ioctl node is gone on Switch 2).

## What Fizeau does (Switch 1) — the pattern to reproduce
- A sysmodule (`sysmodule/src/`) runs persistently and owns the color transform.
- Opens `/dev/nvdisp-disp0` (and `disp1` for HDMI) via `nvOpen`.
- One ioctl: `nvIoctl(fd, _NV_IOWR(2, 14, Cmu), &cmu)` = **NVDISP_SET_CMU** (switchbrew: `0xC99A020E`, Inout 2458 bytes).
- The display controller (T210 "DC"/nvdisp) applies it **at scan-out** → system-wide, over HOME + every game, zero per-app hooking. This is the key property we want.
- Pipeline: input sRGB → **degamma LUT1** (256×u16, 12-bit) → **3×3 CSC matrix** → **regamma LUT2** (960 entries, 8-bit) → panel.

## `Cmu` struct (nvdisp.hpp) — target layout
```
u16   enable;                                  // CMU_ENABLE (bit 20 of DC_DISP_DISP_COLOR_CONTROL)
QS18  krr,kgr,kbr, krg,kgg,kbg, krb,kgb,kbb;   // 3x3 CSC, QS18 fixed = sign+1int+8frac, int16
u16   lut_1[256];                              // degamma ramp (12-bit)
u16   lut_2[960];                              // regamma ramp (8-bit), 512 dark + 448 bright split
u16   csc_modified, lut1_modified, lut2_modified; // out
```
QS18: 1.0f == 0x100, -1.0f == 0xff00.

## T210 CMU registers (t210_regs.hpp)
`DC_COM_CMU_CSC_KRR..KBB = 0xca8..0xcc8` (9 coeffs), `DC_COM_CMU_LUT1=0xcd8`, `LUT2=0xcdc`,
`LUT1_READ=0xce0`, `LUT2_READ=0xce4`, `CMU_ENABLE = 1<<20`.

## Red-tint math (common/src/color.cpp) — DIRECTLY reusable
- `filter_matrix(Component::Red)` → row R = (0.2126, 0.7152, 0.0722) = luminance, rows G,B = 0
  ⇒ output-R = luminance, G=B=0 (monochrome red). Too strong alone.
- **Softer adjustable warm/red** = `whitepoint(temperature)` (f.lux-style): Tanner-Helland CCT→RGB;
  temp/100; low temp = warm/red. This is the classic night-mode tint for eye strain.
- **Adjustable per-channel gain** (ideal red tint) = diagonal CSC `diag(1.0, k, k)` with k∈[0,1]
  scaling G and B down. Preserves red hue relationships, dims G/B. Not a named Fizeau preset but
  trivially expressible as the CSC matrix.
- `saturation_matrix(sat)`, `hue_matrix(hue)`, `contrast_slant(c)`, `degamma/regamma` (sRGB segments),
  `apply_luma(luma)`, `apply_range(lo,hi)` — all reusable.
- Composition order in `calculate_cmu`: filter → whitepoint(degamma 2.4) → contrast → saturation → hue,
  each `dot()`-accumulated into the 3×3; LUT1 = fixed degamma(DEFAULT_GAMMA,12); LUT2 = regamma split
  0..0.125 / 0.125..1.0 then luma then range.

## Switch 2 gap (why Fizeau can't just be recompiled)
- `nvservices` (0400000000000019, dumped 2026-12-27) exposes **NO `/dev/nvdisp-disp0`/`disp1`** node.
  Only `/dev/nvmap-disp` (DMA buffers) + GPU nodes (`nvhost-*`, `nvmap`, `nvmap-vm1..7`). But it does
  carry `perfmon_nvdisplay0`, so the newer **NVDisplay** block exists — just not ioctl-reachable.
- The whole display HAL moved into **`vi2.autogen` (0400000000000063)**, which owns NVDISPLAY MMIO
  `0x13800000` (size 0xf0000) per its NPDM — **unreachable from homebrew/plugin KAC**. It contains the
  NVIDIA display driver verbatim: `ConfigureCsc0C6` (str 0x36d539, fn ~0x329130), `ConfigureCsc1C6`
  (str 0x36689f, fn ~0x329fa4), `precompCscLut`, `tonemap_function`, `nv_display_intr_handler`.
  These are the Switch 2 analog of the T210 CMU CSC/LUT write.
- ⇒ A red tint must be **requested through vi2's IPC** (`disp:s` / `vi2:*`) or via the **VI2 overlay plane**.

## Two viable Switch 2 paths
1. **disp:s CMU commands** (the clean Fizeau analog). Switch 1 `ISystemDisplayService` = `3208/3209`
   CmuMode, `3210/3211` ContrastRatio, `3214/3215` Gamma, `3216/3217` CmuLuma, `3218` CrcMode.
   `CmuMode` enum = `None, ColorInvert, HighContrast, GrayScale` (no red). BUT `SetDisplayCmuLuma`
   (3216/3217) and the underlying `ConfigureCsc0C6/1C6` + `precompCscLut` suggest a programmable CSC
   exists below the mode enum. **Param semantics still unknown — need the handler decode** (the current
   sub-goal). NEVER blind-probe: `disp:s` cmd 0 = persistent inversion.
2. **VI2 overlay plane multiply blend** (safest). Ultrahand `vi2_surface.cpp` registers a full-screen
   overlay via `grvRegisterImages241` (vi2 cmd 241) with a 128-byte image desc; blend mode = header
   bits 14..15, currently hardcoded `2` = premultiplied alpha (`hdr |= 2ULL<<14`, line ~173). Other
   values unverified. Premultiplied-additive red washes out blacks (acceptable-ish for eye strain);
   a **multiply** blend (dst-color) would keep blacks black and tint whites red = ideal. Needs the
   blend-enum decode.

## display.ounce settings keys found in vi2.autogen rodata (the HAL config surface)
`nvdisp_panel_custom_white_point` (0x3694bf — per-channel white point = red-tint primitive IF writable),
`nvdisp_panel_colorspace` (0x36ebb0), `internal_display_hdr_eotf`, `tonemap_function`, `sdr_luminance_nits`,
`dimming_brightness`, `backlight_control_type`, `hdr_boost_brightness`, `debug_brightness_mapping_*_coefficient`,
`vr_brightness_*`, `is_limit_sdr_max_brightness_enabled`, `is_auto_update_sdr_luminance_scaler_enabled`.
These are read generically (schema table, not adrp-addressed) — likely via `set:sys`
`GetSettingsItemValue("display.ounce", key)` from the system calibration DB. Whether writable from
homebrew (vs read-only `GetSettingsItemValue` cmd 37/38) is UNVERIFIED.

## disp:s RTTI surface (vi2.autogen) — confirmed method names
`ISystemMenuSession`/`SystemMenuSessionImpl`: `SetColorInversion(bool)`, `GetColorInversion`,
`SetColorEnhancementMode(ColorEnhancementMode)`, `GetColorEnhancementMode`, `SetDimming(float)`,
`SetHdrCapability(bool)`, `GetHdrEnabled`, `GetCurrentDisplayHdrSupported`, `GetRefreshRateStatus`,
`SetInternalDisplay120HzPermission`, `SetInternalDisplayVrrPermission`, `SetInternalDisplayHdrPermission`,
`SetExternalDisplayHdrCalibrationInfo(HdrCalibrationInfo, PosixTime)`, `GetExternalDisplayHdrCalibrated`.
`OmmSessionImpl`: `SetDimmingForOmm(float)`, `SetDimmingForIdle(float)`, `SwitchInternalDisplayBacklightOn/Off`.
`IHwEvaluatorSession`: `SetInternalDisplayEotf(u8)`, `SetLinearOetfForced(bool)`, `SetInternalDisplayCrcMode`,
`SetInternalDisplayVTotal`, `SendShortWrite0/1`, `SendLongWrite`, `TurnOn/OffVideoMode`.
NOTE: `ColorEnhancementMode` is the accessibility filter (Default/Invert/Grayscale/HighContrast), NOT a red tint.
