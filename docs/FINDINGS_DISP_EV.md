# disp:ev (IHwEvaluatorSession) handler map — vi2.autogen (0400000000000063)

Addresses are offsets into main.img (= vi2_text.asm line addresses). Objdump has no
symbols; all names come from RTTI typeinfo read mechanically through each impl's
constructed `nn::util::detail::Function` vptr → typeinfo → name. This corrects an
earlier off-by-one method↔lambda pairing.

## Method table (dispatch table @ 0x41bc30, 8-byte fn-ptr entries, idx=(addr-0x41bc30)/8)

| idx | method | stub | impl (enqueue) | λ (work fn) |
|-----|--------|------|----------------|-------------|
| 20 | IsVrrActive(Out<bool>) | 0x42e10 | 0x448c0 | 0x45490 |
| 21 | (unidentified; stub 0x42e20 loads 2 req fields → bl 0x4d220) | 0x42e20 | — | — |
| 22 | TurnOffVideoMode | 0x42e40 | 0x449b0 | 0x455b0 |
| 23 | TurnOnVideoMode | 0x42e50 | 0x44a90 | 0x45650 |
| 24 | SendShortWrite0(u8) | 0x42e60 | 0x44b70 | 0x45740 |
| 25 | SendShortWrite1(u8,u8) | 0x42e70 | 0x44c60 | 0x45850 |
| 26 | SendLongWrite(InBuffer) | 0x42e80 | 0x44d60 | 0x45970 |
| 27 | SetInitCommandInModesetEnabled(bool) | 0x42e90 | 0x44e50 | 0x459b0 |
| 28 | SetInternalDisplayEotf(u8) | 0x42ea0 | 0x44f40 | 0x45a60 |
| 29 | SetInternalDisplayCrcMode(int) | 0x42eb0 | 0x45030 | 0x45ad0 |
| 30 | SetInternalDisplayRawPreferred(bool) | 0x42ec0 | 0x45120 | 0x45b80 |
| 31 | SetLinearOetfForced(bool) | 0x42ed0 | 0x45210 | 0x45bf0 |
| 32 | SetInternalDisplayVTotal(int) | 0x42ee0 | 0x45300 | 0x45c10 |

Caveat: absolute command-ID base unverified. The generic cmif dispatcher indexes
0x41bc30 at runtime; no static reference to the table base exists in the image.
If entries are indexed directly by command ID, SetInternalDisplayEotf = cmd 28.

Dispatch chain per method: cmif stub (0x42e00s, arg marshalling) → impl (captures
args into a Function{vptr,&result} and enqueues on the display-object work queue at
obj+0x10, CAS-locked, notify bl 0x14560) → λ runs on the display thread → panel work.

## SetInternalDisplayEotf(u8) — λ 0x45a60 (THE key finding)

- Arg validated as a MODE CODE: canonical set {1,2,4,8} (guard: arg≤8 must satisfy
  (1<<arg) & 0x116 != 0; values 0,3,5,6,7 → Result 0x272). CAVEAT: values ≥9 bypass
  the mask check unchecked and reach the panel write.
- Calls 0x58b50(PanelState=obj+0x420, value=[obj+1377], byte=arg):
  0x58b50 builds a FIXED 32-byte descriptor 0x28626f4 and does TWO panel writes via
  0xa6100(dev, 0x40200507 /* sub-op 0x507 */, desc, 0x20):
    write 1: desc+16 = 1, desc+20 = value&0xff (0x00/0x80, from SetInternalDisplayCrcMode cache)
    write 2: desc+24 = 1, desc+28 = byte&0xff (the EOTF mode code, our arg)
  After success the bytes are cached at PanelState+0x141 (value) and +0x140 (byte).
- Only these two bytes vary; no RGB / CSC / white-point / temperature field exists
  anywhere in the descriptor or the write path.
- The EOTF mode byte is also re-sent alongside CRC state changes: SetInternalDisplayCrcMode
  (λ 0x45ad0) calls the same 0x58b50 with value=0x00 (int 0) / 0x80 (int 1), and also
  forwards a bool to display-driver virtual fn #130 via 0x494e0 (eval-state object
  obj+0x1e0). CrcMode is idempotent (no-op if cached byte already matches) and skips the
  panel write when [obj+0xFD8]+152 & 0x1FFFFFFFF == 0x100000001 (display-state gate).
- Persistence: in-RAM only. No settings/CalDB/fs writes anywhere in the path. Panel
  registers are volatile (lost on sleep/power cycle); sysmodule state lost on restart.
  SetInitCommandInModesetEnabled(true) (λ 0x459b0: writes desc 0x28629e4 +12 = !arg
  via 0xa6100(0x40200507)) re-sends panel init commands at modeset and will restore
  panel defaults (wiping an EOTF override).
- Revert: call SetInternalDisplayEotf(previous value). The λ does not short-circuit
  on unchanged values, so re-asserting always re-issues the panel write.

## What the u8 selects

EOTF = luminance transfer curve family, matching the boot config strings
`internal_display_hdr_eotf` (0x36c887) and `gamma2_2` (0x36c528). The four canonical
codes {1,2,4,8} are curve/mode selectors (bit-flag style). They change tone response
(brightness/contrast/mid-tone saturation), NOT chromaticity. White point lives in a
separate mechanism (`panel_101_white_point_degK` = 9822 K, `custom_nvdisp_panel_white_point`,
`nvdisp_panel_custom_white_point` — adr sites 0x33cee8/0x33d19c = capability checks).
Verdict: SetInternalDisplayEotf CANNOT warm/redden the image.

## Other handlers (semantics + risk)

- SendShortWrite0(u8) — λ 0x45740: raw DCS short write, no param. Descriptor
  0x2862838 {+12 = 5, +13 = user byte} → 0x35bf50 → 0xa6100(dev, 0xc1ac0506, 0x1ac).
  BLIND user byte to panel.
- SendShortWrite1(u8,u8) — λ 0x45850: raw DCS short write + 1 param. {+12 = 21,
  +13 = byte a, +14 = byte b} → same 0xc1ac0506 path (428-byte struct, 0x104 response
  copied back). BLIND register+value pair.
- SendLongWrite(InBuffer) — λ 0x45970 → 0x59960(buf, len≤0x80, 0): raw DCS long write,
  kind 57 at desc+12, payload packed from +18; length bounds only (error 0x872).
  BLIND arbitrary payload.
- These three are the risky ones: arbitrary panel register writes (power, timing,
  gamma LUTs, vendor regs), no readback, no undo unless you know the prior value.
  Panel state is volatile across power cycle, but a bad write can blank/flicker the
  display until corrected.
- SetLinearOetfForced(bool) — λ 0x45bf0: sets flag byte display-obj+393 only (no panel
  write). Forces linear OETF in the output path (debug/capture). In-RAM, trivially
  reversible. Brightness/contrast effect, not color tint.
- SetInternalDisplayCrcMode(int) — λ 0x45ad0: {0,1} → value byte 0x00/0x80 to desc+20
  + driver vfn#130 bool. Frame-checksum capture mode. No visual color effect expected.
- SetInternalDisplayRawPreferred(bool) — λ 0x45b80: sets nested-config flag (+17 of
  [obj+1360]+32) and obj+1378; re-runs 0x475c0(obj, 0) + 0x475c0(obj, [obj+376]).
  Bypass-preference for raw scanout. In-RAM, reversible.
- SetInternalDisplayVTotal(int) — λ 0x45c10 → 0x58dc0(PanelState, vtotal): preconditions
  ([P+148]==1, [P+108]==8, [P+328]!=0) else 0x1072; device-table walk (0x284d800,
  stride 0x1748, count 0x2852250); named HAL command 0x215a00(cmd 21, struct 0x28579e8
  {+12 = 38, +16 = vtotal}, 0x50). Timing change (vertical total): wrong values risk
  scanout desync/flicker. Restore known value to revert. Not color.
- TurnOnVideoMode — λ 0x45650: 0x215a00(cmd 9, {1,1,1,1}, 0x1b38) (re)arms video mode.
  TurnOffVideoMode (λ 0x455b0) is the counterpart (disables scanout → blank screen).

## Common error codes
0x272 (626) = invalid parameter / invalid device state; 0x7ce72 (52850) = device not
initialized (global 0x42a990 == -1 or dev id/ptr zero at 0x2851dd8/0x2851dd0);
0x1072 (4210) = VTotal precondition failed; 0x872 (2162) = LongWrite buffer too large.

## Shared low-level plumbing
0xa6100(dev, cmd, desc, len) = driver virtual-call wrapper (vfn #5 at vtable+40 of the
driver object at [0x2883000+1224]); cmd 0x40200507 = 32-byte config write (sub-op
0x507), cmd 0xc1ac0506 = 428-byte raw short-write command (sub-op 0x506).
0x215a00(cmd, struct, size) = named display-HAL command submit (cmd 9 = video-state
refresh, cmd 21 = panel config, cmd 38 = pre-write step). 0x35bf50 = struct
copy/validate helper.

## Safety verdict
SetInternalDisplayEotf(u8): SAFE & REVERSIBLE (for a display-state change) — strictly
validated mode selector, fixed internally-built descriptor, single target byte, in-RAM
state, revert by re-calling with the previous value, defaults restored at
modeset/reboot when init commands are enabled. It is NOT a raw-DSI primitive and NOT
persistent like disp:s cmd 0 (color inversion). But it is also NOT a warm/red-tint
tool: it changes only the luminance transfer curve.
