# Red Tint — Confirmed Target & Status

Goal (user, 2026-12-27): a **warm/red overall tint** for concussion / eye-strain relief,
**applied system-wide** (HOME + games), that **does NOT tint pure blacks** — black must
stay black. User viewed a 3-panel on-content reference and picked the **multiply /
per-channel** look over the premultiplied one specifically because it preserves blacks.

## Confirmed target transform (per-channel warm, blacks preserved)
Reference image: `reference/warm_reference_comparison.jpg` (bottom panel), `reference/target_multiply_warm.jpg`.

    out_R = dst_R * 0.82
    out_G = dst_G * 0.48
    out_B = dst_B * 0.40

- pure black (0,0,0) -> (0,0,0)   [preserved — the key requirement]
- pure white (255,255,255) -> (209,122,102)  [warm white]
- Equivalent Fizeau-style form: CSC `diag(1, k, k)` + regamma, or a per-channel regamma LUT
  that boosts R and cuts G,B with a `0->0` mapping.

Intensity is tunable (user will set final strength), but the SHAPE is fixed: warm, and
black-preserving. Contrast this with the REJECTED current approach:

    out_c = (87,0,0)_c + dst_c*0.48   # premultiplied: black -> (87,0,0) MILKY RED  [rejected]

## Why the overlay (VI2 compositor) cannot do this
VI2 layer blend = Android-HWC set only: 0=opaque, 1=straight alpha, 2=premultiplied, 3=2.
None is `dst*tint` (multiply). All three add a floor to black. So a pure transparent
overlay still milky-reddens blacks. The transparent-overlay fix (no readout panel) is
still required for the final product but does NOT solve black preservation.

## The mechanism that CAN do it
A **per-channel regamma LUT** at scan-out (Fizeau approach; a LUT maps 0->0). Switch 2's
**CSC matrix is baked** (ConfigureCsc0C6 0x3290e0, identity-skip + hardcoded ICtCp/BT.2020;
only a uniform scalar gain is programmable). The **regamma LUT is a SEPARATE block** and
may be programmable — that is the open question being RE'd now.

## RESOLVED (2026-12-27): per-channel LUT is SEALED
RE (deleg_ec2d98a3) verdict: NO. Switch 2 has a real 3x1024-per-channel regamma LUT but its
contents are generated INSIDE the driver from baked curve math (generator fn 0x183eb0, two
1024-entry f64 tables, hardcoded constants). No IPC / config key / CalDB item can write or
offset it per channel. LUT-update fn 0x306f20–0x30743c (validator 0x306de0 via HAL thunk
0x1ee8, fn-ptr slot 0x426e98), reached only from nvSetDispModeEvo modeset apply 0x325c38.
`SetOverridePanelColorProfile` / `SetOverrideOledColorProfile` / `regamma_lut` DO NOT EXIST
(zero hits in strings/RTTI/raw scan of every module). `SetInternalDisplayEotf(u8)` (disp:ev)
= uniform luminance-curve selector {1,2,4,8}, not a LUT loader; identical across R/G/B.
`custom_02h/04h/08h` / `gamma2_2` are just NAME STRINGS for the display.ounce key
`internal_display_hdr_eotf` (fn 0x48be0 -> mode codes 1/2/4/8 at [x19+4]); curves computed by
baked math (LutACES::UpdateLUT 0x1ff2c0 exp2 / 0x1ff3d0 PQ / 0x1ff540 linear). Every
homebrew knob (EOTF, SetDimming, SetLinearOetfForced, HDR boost, uniform record+0x3D8 gain)
is uniform across R/G/B -> cannot skew hue while keeping black at zero.
=> Clean warm+black-preserving tint is NOT reachable safely. Per-channel transform sealed.

## DECISION (user, 2026-12-27): A now, C later
- **NOW = option A**: tunable, purely-transparent warm+dim premultiplied overlay
  `out = (F,0,0) + dst*(1-A)` (blend=2). Fix the opaque-panel bug (transparent tint only, no
  opaque readout panel). F tunable DOWN TO 0 (F=0 = pure uniform dim, blacks preserved).
  User dials F until blacks look acceptably black. + a self-contained reference mode (rich
  test image with the tint applied in software) so the look is judgeable on real content.
  Build delegated (deleg_685889ae). Safe, reversible.
- **LATER = option C**: panel-gamma register writes — the ONLY true warm+black-preserving
  path. Write the OLED panel's gamma ramp via `SendLongWrite` DCS writes (IHwEvaluatorSession:
  SendShortWrite0/1, SendLongWrite). To do it RESPONSIBLY (not blind): first RE the panel's
  init/modeset command sequence (SetInitCommandInModesetEnabled; the panel-init DCS commands
  live in the panel descriptor / CalDB) to recover the ACTUAL gamma-write command + register
  map, THEN a targeted, reversible write. Mitigations from RE: panel state RESETS at every
  modeset/reboot (SetInitCommandInModesetEnabled re-sends init), so a bad write is NOT
  permanent (recovery = reboot/modeset); there is no readback (verify by eye). This violates
  the okaihen display-safety rule as-is ("Do not send display-system commands without
  recovering their exact semantics first") — hence the RE-first requirement. No blind probes.
