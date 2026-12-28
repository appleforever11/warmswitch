// vi2_overlay.h - the ONE overlay plane plumbing shared by warmtint.nro and
// redtint.nso: ONE grvisor (vi2:v sel=7) session, ONE UserQuick, ONE nvmap,
// ONE vi2:m2, ONE layer on screen1 (display "overlay").
//
// This is the code path that WORKED on-console in the blend-test: image_desc
// hdr 0x02CF04FF00008402 (pitch-linear RGBA8888, blend bits 14..15 = 2,
// premultiplied).  Wire layouts are ported 1:1 from vi2_surface.cpp.
//
// LIFETIME (why both binaries exist): the entire overlay state lives in the
// process - and the grvisor session (vi2:v sel=7) is a SINGLE SHARED INSTANCE
// for the whole system, NOT per process: a second open by ANY process is
// rejected with rc=0x1872.  The plugin (its own process) holds that instance;
// warmtint.nro therefore NEVER opens it - the config UI renders on its own
// screen0 application framebuffer and previews the tint in software.  The
// nvmap is bound to the process key through
// grvBindProcessKeyed(kGrvProcKey, CUR_PROCESS_HANDLE), and the vi2:m2 route
// maps screen1 to that process's UserQuick client.  When the process dies
// (a foreground NRO is terminated on game launch) the overlay dies with it.
#pragma once

#include <switch.h>
#include <switch2/services/vi2.h>

#define VI2_OVERLAY_W 1280u
#define VI2_OVERLAY_H 720u
#define VI2_NUM_BUFS  2u

typedef void (*Vi2PaintFn)(void* ctx, u8* buf, u32 pitch, u32 w, u32 h);

typedef struct {
    TipcService vi2v_root, grv, uqs, m2_root, m2;
    Handle      notif_event;
    u32  uqs_slot, nvmap_handle;
    u8*  mem;                    // both buffers, one allocation
    u32  pitch_bytes, buf_bytes, total_bytes;
    u64  client_id, display_name, endpoint_name, layer_token;
    u8   cur_buf;
    int  m2_enabled;
    u64  last_s0_pid;
    int  vi2v_open, grv_open, uqs_open, m2_root_open, m2_open, nvmap_ok;
    int  display_open, layer_open, layer_attach, layer_select, ready, presented;
} Vi2Overlay;

Result vi2_overlay_init(Vi2Overlay* ov);

// Paints both buffers through the callback and presents one immediately.
void   vi2_overlay_apply(Vi2Overlay* ov, Vi2PaintFn paint, void* ctx);

// The transparent tint fill (floor_v, 0, 0, a8) with no UI at all.
void   vi2_overlay_apply_uniform(Vi2Overlay* ov, u8 floor_v, u8 a8);

int    vi2_overlay_next_free(Vi2Overlay* ov);
Result vi2_overlay_present(Vi2Overlay* ov);
// Empties the layer ("no image"): the tint is removed entirely.
void   vi2_overlay_present_nothing(Vi2Overlay* ov);
void   vi2_overlay_shutdown(Vi2Overlay* ov);

// Keep screen0 routed to the PID that is CURRENTLY in front (game/app or HOME),
// decided by the caller from the play-event log; re-routes only when it changes.
void   vi2_overlay_set_behind(Vi2Overlay* ov, u64 behind_pid);

// Full ordered takeover: route screen0 behind_pid, route screen1 to us, paint
// and present uniform tint, enable m2 LAST, present again once live.
int    vi2_overlay_show_uniform(Vi2Overlay* ov, u8 floor_v, u8 a8, u64 behind_pid);

// Route helpers the ownership handoff needs.
// Empties the layer AND takes screen1 off this client's route AND disables
// the m2 route - so NOTHING this process owns is composited, not merely drawn
// with alpha.  Used whenever the plugin stands down or is disabled.
void vi2_overlay_remove_from_screen(Vi2Overlay* ov);

Result vi2_overlay_route_screen1(Vi2Overlay* ov, u64 client_id);
Result vi2_overlay_set_enabled(Vi2Overlay* ov, int enable);
