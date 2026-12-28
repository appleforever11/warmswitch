#include "vi2_overlay.h"
#include "tint_common.h"
#include "tint_math.h"

#include <stdlib.h>
#include <string.h>

static const u64 kGrvProcKey  = 0x4B484F5600000001ULL; // 'KHOV' + 1
static const u64 kUqsKind     = 1ULL;
static const u64 kUqsClientId = 0x4B484F56ULL;         // 'KHOV'
static const u64 kNoClientId  = 0x4B484F55ULL;         // nobody: shows nothing
static const u32 kClientIds   = 16;
static const Result kNameTaken = MAKERESULT(114, 9);   // 0x1272
static const s64 kRefreshNs   = 17000000LL;

// ---------------------------------------------------------------------------
// TIPC helpers (wire layout ported 1:1 from vi2_surface.cpp)
// ---------------------------------------------------------------------------
static u64 packName8(const char* s) {
    u64 v = 0;
    if (!s) return 0;
    size_t n = strlen(s);
    memcpy(&v, s, n < 8 ? n : 8);
    return v;
}

static Result openTipcService(const char* name, TipcService* out) {
    Handle h = INVALID_HANDLE;
    Result rc = smGetServiceOriginal(&h, smEncodeName(name));
    if (R_SUCCEEDED(rc))
        tipcCreate(out, h);
    return rc;
}

// The ONLY grvOpenSelector call site in this file: the grvisor (vi2:v sel=7)
// session is a SINGLE SHARED INSTANCE system-wide (a second open by any
// process = rc=0x1872) - only redtint.nso may open it; the config UI
// (warmtint.nro) renders on screen0 and never touches this path.
static Result grvOpenSelector(TipcService* root, u32 selector, TipcService* out_grv) {
    return tipcDispatchIn(root, 1, selector,
        .out_num_objects = 1,
        .out_objects = out_grv,
    );
}

static Result grvCreateUserQuick(TipcService* grv, u64 client_id, u64 flags,
                                 TipcService* out_uqs, u32* out_slot) {
    const struct { u64 id; u64 flags; } in = { client_id, flags };
    return tipcDispatchInOut(grv, 101, in, *out_slot,
        .out_num_objects = 1,
        .out_objects = out_uqs,
    );
}

static Result grvDestroyUserQuick(TipcService* grv, u32 slot) {
    return tipcDispatchIn(grv, 102, slot);
}

static Result grvBindProcessKeyed(TipcService* grv, u64 key, Handle process_handle) {
    const struct __attribute__((packed)) {
        u64 key;
        u8  mode;
        u8  pad[3];
    } in = { key, 0, {0, 0, 0} };
    return tipcDispatchIn(grv, 321, in,
        .in_num_handles = 1,
        .in_handles = { process_handle },
    );
}

static Result grvUnbindProcessKeyed(TipcService* grv, u64 key) {
    return tipcDispatchIn(grv, 322, key);
}

static Result grvNvmapAllocKeyed(TipcService* grv, u64 key, u64 cpu_addr, u64 size, u32* out_handle) {
    const struct { u64 key; u64 addr; u64 size; } in = { key, cpu_addr, size };
    return tipcDispatchInOut(grv, 323, in, *out_handle);
}

static Result grvNvmapFreeKeyed(TipcService* grv, u64 key, u32 nvmap_handle) {
    const struct __attribute__((packed)) {
        u64 key;
        u32 handle;
    } in = { key, nvmap_handle };
    return tipcDispatchIn(grv, 324, in);
}

struct __attribute__((packed)) GrvRegisterImages241In {
    u32 slot;
    u32 base_image_id;
    u8  image_desc[128];
    u8  flags;
    u8  pad[3];
    u32 count;
    u64 base_addr;
    u64 end_addr;
    u32 nvmap_id;
    u64 extra;
};
_Static_assert(sizeof(struct GrvRegisterImages241In) == 172, "GrvRegisterImages241In must be 172 bytes");

// 128-byte image_desc for a pitch-linear RGBA8888 image.  hdr layout (u64 at 0x00):
//   bit 0..   0x02 (pitch-linear kind tag)
//   bit 8..   (color_fam << 2)        color family, 1 = RGBA8888
//   bit 14..  blend (2 bits): 0 = opaque, 1 = straight alpha, 2 = premultiplied
//   bit 32..  (width - 1)
//   bit 48..  (height - 1)
// Proven on-console value for 1280x720 premultiplied: 0x02CF04FF00008402.
static void fillPitchLinearRgba8888Desc(u8 desc[128], u32 width, u32 height,
                                        u32 pitch_bytes, u32 image_stride,
                                        u8 color_fam, u8 blend) {
    memset(desc, 0, 128);
    const u64 hdr = 0x02ULL
                  | ((u64)(color_fam << 2) << 8)
                  | ((u64)(blend & 3u) << 14)
                  | ((u64)(width - 1) << 32)
                  | ((u64)(height - 1) << 48);
    memcpy(desc + 0x00, &hdr, 8);

    const u32 base_offset = 0;
    memcpy(desc + 0x08, &base_offset, 4);
    memcpy(desc + 0x0C, &image_stride, 4);

    // Plane 0 (+0x18): Kind=1 (PitchLinear), Components=6, SampleFormat=3, Swizzle=0xE4 (RGBA)
    const u64 plane0_q0 = 0xE4030601ULL;
    const u64 plane0_q1 = (u64)pitch_bytes;
    memcpy(desc + 0x18, &plane0_q0, 8);
    memcpy(desc + 0x20, &plane0_q1, 8);
}

// 16Bx2 block-linear (Kind=8, 2-GOB / 16-row blocks, pitch in 64-byte GOBs),
// premultiplied blend=2.  Ported 1:1 from libtesla's
// Vi2Surface::fillBlockLinearRgba8888Desc.
// CRITICAL (libtesla vi2_surface.hpp:45-48, vi2_surface.cpp:546-547):
// the Switch 2 display compositor BLENDS block-linear premultiplied images,
// and does NOT blend pitch-linear ones ("pitch-linear, the video capture
// neither blends nor turns it" -> opaque rectangle).  Our tint pixels are a
// single uniform RGBA word, so GOB block placement is order-independent.
static void fillBlockLinearRgba8888Desc(u8 desc[128], u32 width, u32 height,
                                        u32 pitch_bytes, u32 image_stride, u8 color_fam) {
    fillPitchLinearRgba8888Desc(desc, width, height, pitch_bytes, image_stride, color_fam, 2);
    u64 hdr = 0;
    memcpy(&hdr, desc + 0x00, 8);
    hdr |= 2ULL << 14;   // blend = 2 (premultiplied)
    memcpy(desc + 0x00, &hdr, 8);
    const u64 plane0_q0 = 0xE4030608ULL;                     // Kind=8, Comp=6, Fmt=3, Swizzle=0xE4
    const u64 plane0_q1 = (u64)(pitch_bytes / 64u) | (1ULL << 32);  // pitch in GOBs, blockheight log2=1
    memcpy(desc + 0x18, &plane0_q0, 8);
    memcpy(desc + 0x20, &plane0_q1, 8);
}

static Result grvRegisterImages241(TipcService* grv, const struct GrvRegisterImages241In* in) {
    return tipcDispatchIn(grv, 241, *in);
}

// --- vi2:m2 (route control), ONE shared session ------------------------------
static Result m2OpenSelector(TipcService* root, u32 selector, TipcService* out_m2) {
    return tipcDispatchIn(root, 1, selector,
        .out_num_objects = 1,
        .out_objects = out_m2,
    );
}

static Result m2RouteScreen(TipcService* m2, u64 screen_name, u64 display_name, u64 endpoint_name) {
    const struct {
        u64 screen_name;
        u64 display_name;
        u64 endpoint_name;
    } in = { screen_name, display_name, endpoint_name };
    return tipcDispatchIn(m2, 521, in);
}

static Result m2SetEnabled(TipcService* m2, bool enable) {
    const struct { u8 mode; u8 pad[3]; } in = { (u8)(enable ? 2 : 1), {0, 0, 0} };
    return tipcDispatchIn(m2, 526, in);
}

// --- vi2 UserQuick (uqs): display / layer / presents -------------------------
static Result uqsGetEventSlotCount(TipcService* uqs, u32* out_max) {
    return tipcDispatchOut(uqs, 3, *out_max);
}
static Result uqsGetNotificationLimit(TipcService* uqs, u32* out_limit) {
    return tipcDispatchOut(uqs, 1, *out_limit);
}
static Result uqsConfigureNotifications(TipcService* uqs, u32 limit, Handle* out_event) {
    return tipcDispatchIn(uqs, 11, limit,
        .out_handle_attrs = { SfOutHandleAttr_HipcCopy },
        .out_handles = out_event,
    );
}
static Result uqsOpenDisplay(TipcService* uqs, u64 display_name, u32 notif_idx) {
    const struct __attribute__((packed)) { u64 name; u32 notif_idx; } in = { display_name, notif_idx };
    return tipcDispatchIn(uqs, 101, in);
}
static Result uqsCloseDisplay(TipcService* uqs, u64 display_name) {
    return tipcDispatchIn(uqs, 102, display_name);
}
static Result uqsCreateLayer(TipcService* uqs, u64 layer_token, u32 destroy_notif, u32 avail_notif) {
    const struct { u64 token; u32 destroy_notif; u32 avail_notif; } in = { layer_token, destroy_notif, avail_notif };
    return tipcDispatchIn(uqs, 201, in);
}
static Result uqsCloseLayer(TipcService* uqs, u64 layer_token) {
    return tipcDispatchIn(uqs, 202, layer_token);
}
static Result uqsAttachLayer(TipcService* uqs, u64 layer_token, u64 display_name) {
    const struct { u64 token; u64 display_name; } in = { layer_token, display_name };
    return tipcDispatchIn(uqs, 251, in);
}
static Result uqsDetachLayer(TipcService* uqs, u64 layer_token) {
    return tipcDispatchIn(uqs, 252, layer_token);
}
static Result uqsSelectLayer(TipcService* uqs, u64 display_name, u64 endpoint_name, u64 layer_token) {
    const struct { u64 display_name; u64 endpoint_name; u64 layer_token; } in = { display_name, endpoint_name, layer_token };
    return tipcDispatchIn(uqs, 111, in);
}
static Result uqsClearLayerSelection(TipcService* uqs, u64 display_name, u64 endpoint_name) {
    const struct { u64 display_name; u64 endpoint_name; } in = { display_name, endpoint_name };
    return tipcDispatchIn(uqs, 112, in);
}
static Result uqsGetAvailability(TipcService* uqs, u64 layer_token, u64* out_slots) {
    return tipcDispatchInOut(uqs, 212, layer_token, *out_slots);
}

struct UqsPresentIn {
    u64               layer_token;
    u8                slot;
    u8                pad[3];
    u32               image_id;
    Vi2PresentOptions options;
    Vi2Dependency     producer;
};
_Static_assert(sizeof(struct UqsPresentIn) == 96, "UqsPresentIn must be 96 bytes");

struct UqsPresentOut {
    u64           avail_slots;
    Vi2Dependency release;
};
_Static_assert(sizeof(struct UqsPresentOut) == 24, "UqsPresentOut must be 24 bytes");

static Result uqsPresentLayer(TipcService* uqs, u64 layer_token, u8 slot, u32 image_id,
                              u32 width, u32 height, u64* out_slots) {
    struct UqsPresentIn in;
    memset(&in, 0, sizeof(in));
    in.layer_token = layer_token;
    in.slot        = slot;
    in.image_id    = image_id;
    vi2MakeBasicPresentOptions(&in.options, width, height, armGetSystemTick());
    struct UqsPresentOut out;
    memset(&out, 0, sizeof(out));
    Result rc = tipcDispatchInOut(uqs, 229, in, out);
    if (R_SUCCEEDED(rc) && out_slots)
        *out_slots = out.avail_slots;
    return rc;
}

// A present without an image (228): the layer is emptied ("no image" flag).
static Result uqsPresentNothing(TipcService* uqs, u64 layer_token, u8 slot, u32 width, u32 height) {
    struct __attribute__((packed)) {
        u64               token;
        u8                slot;
        u8                pad[3];
        Vi2PresentOptions options;
    } in;
    Vi2PresentOptions opts;
    memset(&in, 0, sizeof(in));
    vi2MakeBasicPresentOptions(&opts, width, height, armGetSystemTick());
    opts.flags &= ~(u64)1;             // (no image)
    memcpy(&in.options, &opts, sizeof(opts));
    in.token = layer_token;
    in.slot  = slot;
    struct UqsPresentOut out;
    memset(&out, 0, sizeof(out));
    return tipcDispatchInOut(uqs, 228, in, out);
}

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------
static u32 alignPitch(u32 bytes) { return (bytes + 0xFFu) & ~0xFFu; }

Result vi2_overlay_init(Vi2Overlay* ov) {
    memset(ov, 0, sizeof(*ov));
    ov->notif_event = INVALID_HANDLE;
    ov->layer_token = 0x4B484F5600000001ULL;

    ov->pitch_bytes = alignPitch(VI2_OVERLAY_W * 4);
    ov->buf_bytes   = (ov->pitch_bytes * VI2_OVERLAY_H + 0xFFFu) & ~0xFFFu;
    ov->total_bytes = ov->buf_bytes * VI2_NUM_BUFS;

    // -- the ONE AND ONLY grvisor (vi2:v sel=7) session open --
    Result rc = openTipcService("vi2:v", &ov->vi2v_root);
    if (R_FAILED(rc)) { tint_logf("[vi2] sm('vi2:v') failed rc=%#x", rc); return rc; }
    ov->vi2v_open = 1;

    rc = grvOpenSelector(&ov->vi2v_root, 7, &ov->grv);
    if (R_FAILED(rc)) { tint_logf("[vi2] vi2:v sel=7 failed rc=%#x", rc); return rc; }
    ov->grv_open = 1;
    tint_logf("[vi2] grvisor session open (sel=7, single session)");

    (void)grvUnbindProcessKeyed(&ov->grv, kGrvProcKey);
    rc = grvBindProcessKeyed(&ov->grv, kGrvProcKey, CUR_PROCESS_HANDLE);
    if (R_FAILED(rc)) { tint_logf("[vi2] bind keyed proc failed rc=%#x", rc); return rc; }

    for (u32 i = 0; i < kClientIds; i++) {
        ov->client_id = kUqsClientId + i;
        rc = grvCreateUserQuick(&ov->grv, ov->client_id, 0, &ov->uqs, &ov->uqs_slot);
        if (rc != kNameTaken) break;
    }
    if (R_FAILED(rc)) { tint_logf("[vi2] create UserQuick failed rc=%#x", rc); return rc; }
    ov->uqs_open = 1;

    // Framebuffers MUST come from MemType_Heap (aligned_alloc), never static .bss.
    ov->mem = (u8*)aligned_alloc(0x1000, ov->total_bytes);
    if (!ov->mem) { tint_logf("[vi2] aligned_alloc(%#x) failed", ov->total_bytes); return MAKERESULT(Module_Libnx, LibnxError_OutOfMemory); }
    memset(ov->mem, 0, ov->total_bytes);
    armDCacheFlush(ov->mem, ov->total_bytes);

    rc = grvNvmapAllocKeyed(&ov->grv, kGrvProcKey, (u64)ov->mem, ov->total_bytes, &ov->nvmap_handle);
    if (R_FAILED(rc)) { tint_logf("[vi2] nvmap alloc failed rc=%#x", rc); return rc; }
    ov->nvmap_ok = 1;

    // Images 1..2 (both buffers), block-linear Kind=8 premultiplied (blend=2) RGBA8888.
    struct GrvRegisterImages241In r241;
    memset(&r241, 0, sizeof(r241));
    r241.slot          = ov->uqs_slot;
    r241.base_image_id = 1;
    fillBlockLinearRgba8888Desc(r241.image_desc, VI2_OVERLAY_W, VI2_OVERLAY_H,
                                ov->pitch_bytes, ov->buf_bytes, 1);
    r241.flags         = 0;
    r241.count         = VI2_NUM_BUFS;
    r241.base_addr     = (u64)ov->nvmap_handle << 32;
    r241.end_addr      = ((u64)ov->nvmap_handle << 32) | (ov->total_bytes - 1);
    r241.nvmap_id      = ov->nvmap_handle;
    r241.extra         = 0;
    rc = grvRegisterImages241(&ov->grv, &r241);
    if (R_FAILED(rc)) { tint_logf("[vi2] register images failed rc=%#x", rc); return rc; }
    tint_logf("[vi2] images 1..2 registered (BLOCK-LINEAR Kind=8, blend=2 premultiplied, RGBA8888)");

    u32 max_event_slot = 0, limit = 0;
    rc = uqsGetEventSlotCount(&ov->uqs, &max_event_slot);
    if (R_FAILED(rc)) { tint_logf("[vi2] uqs event slot count rc=%#x", rc); return rc; }
    rc = uqsGetNotificationLimit(&ov->uqs, &limit);
    if (R_FAILED(rc)) { tint_logf("[vi2] uqs notif limit rc=%#x", rc); return rc; }
    if (limit > 0x3ff) limit = 0x3ff;
    rc = uqsConfigureNotifications(&ov->uqs, limit, &ov->notif_event);
    if (R_FAILED(rc)) { tint_logf("[vi2] uqs configure notifs rc=%#x", rc); return rc; }

    rc = openTipcService("vi2:m2", &ov->m2_root);
    if (R_FAILED(rc)) { tint_logf("[vi2] sm('vi2:m2') failed rc=%#x", rc); return rc; }
    ov->m2_root_open = 1;
    rc = m2OpenSelector(&ov->m2_root, 0x8001, &ov->m2);
    if (R_FAILED(rc)) { tint_logf("[vi2] vi2:m2 sel=0x8001 failed rc=%#x", rc); return rc; }
    ov->m2_open = 1;

    // Do NOT route screen1 during init: the layer stays unrouted and m2 disabled
    // until take_ownership paints a buffer and turns the route on in order.
    ov->m2_enabled = 0;
    ov->last_s0_pid = 0;
    (void)m2SetEnabled(&ov->m2, false);

    ov->endpoint_name = packName8("default");
    const u64 dname = packName8("overlay");
    rc = uqsOpenDisplay(&ov->uqs, dname, 1);
    if (R_FAILED(rc)) { tint_logf("[vi2] display 'overlay' didn't open: rc=%#x", rc); return rc; }
    ov->display_name = dname;
    ov->display_open = 1;

    rc = uqsCreateLayer(&ov->uqs, ov->layer_token, 2, 3);
    if (R_FAILED(rc)) { tint_logf("[vi2] create layer rc=%#x", rc); return rc; }
    ov->layer_open = 1;

    rc = uqsAttachLayer(&ov->uqs, ov->layer_token, ov->display_name);
    if (R_FAILED(rc)) { tint_logf("[vi2] attach layer rc=%#x", rc); return rc; }
    ov->layer_attach = 1;

    rc = uqsSelectLayer(&ov->uqs, ov->display_name, ov->endpoint_name, ov->layer_token);
    if (R_FAILED(rc)) { tint_logf("[vi2] select layer rc=%#x", rc); return rc; }
    ov->layer_select = 1;
    ov->ready = 1;
    ov->cur_buf = 0;
    tint_logf("[vi2] overlay ready on display 'overlay' (screen1)");
    return 0;
}

void vi2_overlay_apply(Vi2Overlay* ov, Vi2PaintFn paint, void* ctx) {
    if (!ov->ready) return;
    paint(ctx, ov->mem, ov->pitch_bytes, VI2_OVERLAY_W, VI2_OVERLAY_H);
    paint(ctx, ov->mem + ov->buf_bytes, ov->pitch_bytes, VI2_OVERLAY_W, VI2_OVERLAY_H);
    armDCacheFlush(ov->mem, ov->total_bytes);
    (void)uqsPresentLayer(&ov->uqs, ov->layer_token, ov->cur_buf,
                          1u + (u32)ov->cur_buf, VI2_OVERLAY_W, VI2_OVERLAY_H, NULL);
    ov->presented = 1;
    ov->cur_buf ^= 1u;
}

// Fill an entire block-linear buffer with one uniform RGBA word (order-independent).
static void fill_block_uniform(u8* buf, u32 bytes, u8 floor_v, u8 a8) {
    const u32 word = (u32)floor_v | ((u32)a8 << 24);
    u32* p = (u32*)buf;
    const u32 n = bytes / 4u;
    for (u32 i = 0; i < n; i++) p[i] = word;
}

static void paint_block_uniform_into_buffers(Vi2Overlay* ov, u8 floor_v, u8 a8) {
    fill_block_uniform(ov->mem, ov->buf_bytes, floor_v, a8);
    fill_block_uniform(ov->mem + ov->buf_bytes, ov->buf_bytes, floor_v, a8);
    armDCacheFlush(ov->mem, ov->total_bytes);
}

void vi2_overlay_apply_uniform(Vi2Overlay* ov, u8 floor_v, u8 a8) {
    if (!ov->ready) return;
    paint_block_uniform_into_buffers(ov, floor_v, a8);
    (void)vi2_overlay_present(ov);
}

int vi2_overlay_next_free(Vi2Overlay* ov) {
    u64 slots = 0;
    if (R_FAILED(uqsGetAvailability(&ov->uqs, ov->layer_token, &slots))) return -1;
    return (int)((slots >> ov->cur_buf) & 1u);
}

Result vi2_overlay_present(Vi2Overlay* ov) {
    if (!ov->ready) return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    armDCacheFlush(ov->mem + (size_t)ov->cur_buf * ov->buf_bytes, ov->buf_bytes);
    Result rc = uqsPresentLayer(&ov->uqs, ov->layer_token, ov->cur_buf,
                                1u + (u32)ov->cur_buf, VI2_OVERLAY_W, VI2_OVERLAY_H, NULL);
    if (R_SUCCEEDED(rc)) ov->presented = 1;
    ov->cur_buf ^= 1u;
    return rc;
}

void vi2_overlay_present_nothing(Vi2Overlay* ov) {
    if (!ov->ready || !ov->uqs_open) return;
    (void)uqsPresentNothing(&ov->uqs, ov->layer_token, ov->cur_buf,
                            VI2_OVERLAY_W, VI2_OVERLAY_H);
    ov->cur_buf ^= 1u;
}

// Ported 1:1 from libtesla Vi2Surface::shutdown() for a screen1 ("overlay") surface:
// disable m2 route FIRST (returns screen0 AND screen1 to the system at once),
// then clear selection -> detach -> close layer -> close display -> destroy
// UserQuick / free nvmap (with retries) -> unbind process key -> close handles.
void vi2_overlay_shutdown(Vi2Overlay* ov) {
    if (!ov) return;
    if (ov->m2_open) {
        if (ov->m2_enabled) {
            Result r = m2SetEnabled(&ov->m2, false);
            ov->m2_enabled = 0;
            tint_logf("[vi2] shutdown: m2 disabled rc=%#x", r);
        }
    }
    if (ov->uqs_open) {
        if (ov->layer_select) {
            uqsClearLayerSelection(&ov->uqs, ov->display_name, ov->endpoint_name);
            ov->layer_select = 0;
        }
        if (ov->layer_attach) {
            uqsDetachLayer(&ov->uqs, ov->layer_token);
            ov->layer_attach = 0;
        }
        if (ov->layer_open) {
            uqsCloseLayer(&ov->uqs, ov->layer_token);
            ov->layer_open = 0;
        }
        if (ov->display_open) {
            uqsCloseDisplay(&ov->uqs, ov->display_name);
            ov->display_open = 0;
        }
    }
    svcSleepThread(kRefreshNs);
    if (ov->grv_open) {
        int quick_gone = 0;
        for (u32 tries = 0; tries < 12; tries++) {
            if (!quick_gone && R_SUCCEEDED(grvDestroyUserQuick(&ov->grv, ov->uqs_slot))) quick_gone = 1;
            if (ov->nvmap_ok) {
                if (R_SUCCEEDED(grvNvmapFreeKeyed(&ov->grv, kGrvProcKey, ov->nvmap_handle))) ov->nvmap_ok = 0;
            }
            if (quick_gone && !ov->nvmap_ok) break;
            svcSleepThread(kRefreshNs);
        }
        grvUnbindProcessKeyed(&ov->grv, kGrvProcKey);
    }
    if (ov->notif_event != INVALID_HANDLE) { svcCloseHandle(ov->notif_event); ov->notif_event = INVALID_HANDLE; }
    if (ov->uqs_open)     { tipcClose(&ov->uqs); ov->uqs_open = 0; }
    if (ov->grv_open)     { tipcClose(&ov->grv); ov->grv_open = 0; }
    if (ov->vi2v_open)    { tipcClose(&ov->vi2v_root); ov->vi2v_open = 0; }
    if (ov->m2_open)      { tipcClose(&ov->m2); ov->m2_open = 0; }
    if (ov->m2_root_open) { tipcClose(&ov->m2_root); ov->m2_root_open = 0; }
    if (ov->mem) { free(ov->mem); ov->mem = NULL; }
    ov->ready = 0;
    ov->presented = 0;
}

// Continuous screen0 route refresh (like libtesla's refreshScreen0).  `behind_pid`
// is the PID of the process CURRENTLY in front (HOME or game/app), decided by
// the caller via the play-event log — never pinned to a stale PID.
void vi2_overlay_set_behind(Vi2Overlay* ov, u64 behind_pid) {
    if (!ov || !ov->m2_open) return;
    if (behind_pid == 0 || behind_pid == ov->last_s0_pid) return;
    Result rc = m2RouteScreen(&ov->m2, packName8("screen0"), kUqsKind, behind_pid);
    tint_logf("[vi2] screen0 -> pid %llu rc=%#x", (unsigned long long)behind_pid, rc);
    if (R_SUCCEEDED(rc)) ov->last_s0_pid = behind_pid;
}

// Show the transparent tint overlay following libtesla's setRouteEnabled(true) order:
// 1) route screen0 to the in-front PID, 2) route screen1 to our client,
// 3) paint + present the tint image, 4) enable m2 LAST (never take over the
// screen with an uninitialized/stale layer), 5) present again once live.
int vi2_overlay_show_uniform(Vi2Overlay* ov, u8 floor_v, u8 a8, u64 behind_pid) {
    if (!ov || !ov->ready || !ov->m2_open) return -1;
    paint_block_uniform_into_buffers(ov, floor_v, a8);
    ov->last_s0_pid = 0;
    if (behind_pid) vi2_overlay_set_behind(ov, behind_pid);
    Result r1 = m2RouteScreen(&ov->m2, packName8("screen1"), kUqsKind, ov->client_id);
    Result rp1 = vi2_overlay_present(ov);
    Result re  = m2SetEnabled(&ov->m2, true);
    if (R_SUCCEEDED(re)) ov->m2_enabled = 1;
    svcSleepThread(kRefreshNs);
    Result rp2 = vi2_overlay_present(ov);
    tint_logf("[vi2] show uniform (F=%u A=%u a8=%u behind=%llu): route1=%#x present1=%#x m2on=%#x present2=%#x",
              floor_v, a8, a8, (unsigned long long)behind_pid, r1, rp1, re, rp2);
    return R_FAILED(r1) || R_FAILED(re) ? -1 : 0;
}

Result vi2_overlay_route_screen1(Vi2Overlay* ov, u64 client_id) {
    if (!ov->m2_open) return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    return m2RouteScreen(&ov->m2, packName8("screen1"), kUqsKind, client_id);
}

Result vi2_overlay_set_enabled(Vi2Overlay* ov, int enable) {
    if (!ov->m2_open) return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    Result rc = m2SetEnabled(&ov->m2, enable != 0);
    if (R_SUCCEEDED(rc)) ov->m2_enabled = enable ? 1 : 0;
    return rc;
}

// Stand down: hand screen0 AND screen1 back to the system by turning the m2
// route OFF (exactly libtesla's setRouteEnabled(false) / nx2-imgui Screen_Hide).
// Do this FIRST and fast so screen0 never stays routed to us/dead PID.
void vi2_overlay_remove_from_screen(Vi2Overlay* ov) {
    if (!ov || !ov->m2_open) return;
    if (ov->m2_enabled) {
        Result rc = m2SetEnabled(&ov->m2, false);
        ov->m2_enabled = 0;
        ov->last_s0_pid = 0;
        tint_logf("[vi2] stand down: m2 route OFF rc=%#x (screen0 & screen1 returned to system)", rc);
        svcSleepThread(kRefreshNs);
    }
    if (ov->ready && ov->uqs_open && ov->presented) {
        // Clear our layer's image while it is NOT routed (off-screen) so it is
        // clean for the next takeover, then unroute screen1 from our client id.
        (void)uqsPresentNothing(&ov->uqs, ov->layer_token, ov->cur_buf,
                                VI2_OVERLAY_W, VI2_OVERLAY_H);
        ov->presented = 0;
        (void)m2RouteScreen(&ov->m2, packName8("screen1"), kUqsKind, kNoClientId);
    }
}
