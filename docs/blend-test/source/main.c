// blend-test: find which image_desc blend value (header bits 14..15 = 0/1/2/3) gives
// MULTIPLY / dst-color (out = src*dst) instead of premultiplied alpha.
//
// TWO static full-screen overlay planes are stacked through ONE shared VI2 overlay
// session stack (vi2:v IGrvisorSession sel=7 / vi2:m2 sel=0x8001 handshake, as used by
// libtesla's Vi2Surface in libultrahand-nx2):
//
//   LOWER plane  - screen1 ("overlay"): the two-tone TEST PATTERN, left half pure
//                  black (0,0,0), right half pure white (255,255,255), fully opaque.
//                  It is the "dst" of the blend.  Registered with blend=2
//                  (premultiplied) + alpha=255 so it is an opaque replace regardless
//                  of which value is being tested.  Images 1..2.
//   UPPER plane  - screen2 ("overlay0"/"overlay2"): the RED TINT source, uniform
//                  (R=255, G=89, B=89, A=255) = (1.0, 0.35, 0.35), registered with
//                  blend = BLEND_VALUE (the value under test).  Images 3..4.
//                  screen2 composites above screen1 and screen0 (the game/HOME),
//                  so the tint blends against the guaranteed dark (left) and bright
//                  (right) halves.
//
// IMPORTANT (fixed after the first on-console run): there is exactly ONE grvisor
// (vi2:v sel=7) session, ONE keyed process bind, ONE UserQuick and ONE vi2:m2
// session for BOTH planes.  A second grvisor session open is rejected with
// rc=0x1872 (single-session-per-process limit), which silently killed the tint
// plane on the first run.  Both images are registered through the single session
// (two grvRegisterImages241 calls with different base_image_id and memory ranges,
// exactly as Vi2Surface::registerCover registers its cover image as id 3), and
// both layers are created on the single UserQuick (two displays, as in
// Vi2Surface::moveOutside).  grep check: grvOpenSelector() is called exactly
// once in this file (stackInit).
//
// Expected on-screen result per blend value (over the black|white pattern):
//   MULTIPLY  (out = src*dst):        left stays BLACK, right turns RED
//   ADDITIVE  (out = src+dst):        left turns RED,  right saturates WHITE
//   PREMULT   (out = src+dst*(1-a)):  both halves uniform RED wash (a=255 -> pure red)
//
// NEVER opens disp:s (its cmd 0 = persistent color inversion). Render-only and
// transient: at exit the layers present "nothing", the route is disabled, and every
// session/handle is given back.  Always chains back to sshd.nro.
//
// BLEND_VALUE: 0..3, baked into the tint image_desc.  Overridden at runtime by
// argv[1] ('0'..'3') if the launcher passes one.  Build one NRO per value with
// -DBLEND_VALUE=n (see Makefile targets blend-test-b0..b3).
#ifndef BLEND_VALUE
#define BLEND_VALUE 0
#endif

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>
#include <switch2/services/vi2.h>   // Vi2PresentOptions + vi2MakeBasicPresentOptions (libounce)

// Two planes x 2 buffers x 1280x720 RGBA8888 pitch-linear ~= 14.8 MB of framebuffers.
size_t __nx_heap_size = 0x2800000;

// ---------------------------------------------------------------------------
// Constants (from libtesla/source/vi2_surface.cpp, libultrahand-nx2)
// ---------------------------------------------------------------------------
#define OVERLAY_W        1280u
#define OVERLAY_H        720u
#define NUM_BUFS         2u
#define HOLD_SECONDS     300          // max time the overlay stays up (+ button ends early)

static const u64 kGrvProcKey  = 0x4B484F5600000001ULL; // 'KHOV' + 1
static const u64 kUqsKind     = 1ULL;
static const u64 kUqsClientId = 0x4B484F56ULL;         // 'KHOV'
static const u64 kNoClientId  = 0x4B484F55ULL;         // nobody: a screen routed to it shows nothing
static const u32 kClientIds   = 16;
static const Result kNameTaken = MAKERESULT(114, 9);   // 0x1272
static const s64 kRefreshNs   = 17000000LL;

// Image ids inside the one shared UserQuick: the pattern plane uses 1..2
// (base 1), the tint plane uses 3..4 (base 3), in one shared nvmap with the
// pattern buffers first and the tint buffers after (as registerCover's id 3).
static const u32 kPatternBaseImage = 1;
static const u32 kTintBaseImage    = 3;

static FILE* g_log = NULL;

static void logf_both(const char* fmt, ...) {
    va_list ap; va_start(ap, fmt);
    char buf[1024]; vsnprintf(buf, sizeof(buf), fmt, ap); va_end(ap);
    printf("%s\n", buf); consoleUpdate(NULL);
    if (g_log) { fprintf(g_log, "%s\n", buf); fflush(g_log); }
}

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
// session is single-per-process (second open = rc=0x1872), so it is opened
// exactly once, in stackInit, and shared by both planes.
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
//   bit 14..  BLEND (2 bits)          <- the value under test
//   bit 32..  (width - 1)
//   bit 48..  (height - 1)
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

// --- vi2 UserQuick (uqs): displays / layers / presents ----------------------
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
// Shared session stack: ONE grvisor (vi2:v sel=7), ONE UserQuick, ONE nvmap,
// ONE vi2:m2.  Both planes (pattern + tint) live on this single stack; opening
// a second grvisor session is rejected (rc=0x1872).
// ---------------------------------------------------------------------------
typedef struct {
    TipcService vi2v_root, grv, uqs, m2_root, m2;
    Handle      notif_event;
    u32  uqs_slot, nvmap_handle;
    u8*  mem;                    // one allocation: [pattern buffers][tint buffers]
    u32  pitch_bytes, buf_bytes, plane_bytes, total_bytes;
    u64  client_id, endpoint_name;
    int  vi2v_open, grv_open, uqs_open, m2_root_open, m2_open, nvmap_ok, ready;
} Vi2Stack;

// One overlay layer on the shared stack (its own display, layer token, images).
typedef struct {
    Vi2Stack* st;
    u8*  fb;                     // points into st->mem
    u32  mem_offset;             // offset of this plane's buffers in st->mem
    u32  base_image_id;          // this plane's first image id (present uses base+slot)
    u64  display_name, layer_token, screen_name;
    u8   cur_buf;
    u8   blend;                  // image_desc blend value (bits 14..15)
    int  display_open, layer_open, layer_attach, layer_select, ready, presented;
} Plane;

static u32 alignPitch(u32 bytes) { return (bytes + 0xFFu) & ~0xFFu; }

// Pattern: left half pure black (0,0,0,255), right half pure white (255,255,255,255).
static void paintTwotone(u8* buf, u32 pitch, u32 w, u32 h) {
    for (u32 y = 0; y < h; y++) {
        u8* row = buf + (size_t)y * pitch;
        for (u32 x = 0; x < w; x++) {
            u8* p = row + (size_t)x * 4;
            if (x < w / 2) { p[0] = 0;   p[1] = 0;   p[2] = 0;   p[3] = 255; }
            else           { p[0] = 255; p[1] = 255; p[2] = 255; p[3] = 255; }
        }
    }
}

// Tint source: uniform red (1.0, 0.35, 0.35) = (255, 89, 89), fully opaque.
static void paintTint(u8* buf, u32 pitch, u32 w, u32 h) {
    (void)w;
    for (u32 y = 0; y < h; y++) {
        u8* row = buf + (size_t)y * pitch;
        for (u32 x = 0; x < w; x++) {
            u8* p = row + (size_t)x * 4;
            p[0] = 255; p[1] = 89; p[2] = 89; p[3] = 255;
        }
    }
}

typedef void (*PaintFn)(u8*, u32, u32, u32);

// Open the single shared stack.  This is the only handshake in the program:
// vi2:v sel=7 -> bind process -> UserQuick -> one nvmap over all buffers ->
// notifications -> vi2:m2 sel=0x8001.  Never call twice.
static Result stackInit(Vi2Stack* st) {
    memset(st, 0, sizeof(*st));
    st->notif_event = INVALID_HANDLE;

    st->pitch_bytes = alignPitch(OVERLAY_W * 4);
    st->buf_bytes   = (st->pitch_bytes * OVERLAY_H + 0xFFFu) & ~0xFFFu;
    st->plane_bytes = st->buf_bytes * NUM_BUFS;   // one plane's two buffers
    st->total_bytes = st->plane_bytes * 2u;       // pattern + tint

    // -- the ONE AND ONLY grvisor (vi2:v sel=7) session open --
    Result rc = openTipcService("vi2:v", &st->vi2v_root);
    if (R_FAILED(rc)) { logf_both("[vi2] sm('vi2:v') failed rc=%#x", rc); return rc; }
    st->vi2v_open = 1;

    rc = grvOpenSelector(&st->vi2v_root, 7, &st->grv);
    if (R_FAILED(rc)) { logf_both("[vi2] vi2:v sel=7 failed rc=%#x", rc); return rc; }
    st->grv_open = 1;
    logf_both("[vi2] shared grvisor session open (sel=7) - both planes use this one");

    (void)grvUnbindProcessKeyed(&st->grv, kGrvProcKey);
    rc = grvBindProcessKeyed(&st->grv, kGrvProcKey, CUR_PROCESS_HANDLE);
    if (R_FAILED(rc)) { logf_both("[vi2] bind keyed proc failed rc=%#x", rc); return rc; }

    for (u32 i = 0; i < kClientIds; i++) {
        st->client_id = kUqsClientId + i;
        rc = grvCreateUserQuick(&st->grv, st->client_id, 0, &st->uqs, &st->uqs_slot);
        if (rc != kNameTaken) break;
    }
    if (R_FAILED(rc)) { logf_both("[vi2] create UserQuick failed rc=%#x", rc); return rc; }
    st->uqs_open = 1;
    logf_both("[vi2] shared UserQuick up (client %#llx, slot %u)",
              (unsigned long long)st->client_id, st->uqs_slot);

    // One allocation holds all four buffers; framebuffers MUST come from
    // MemType_Heap (aligned_alloc), never static .bss.
    st->mem = (u8*)aligned_alloc(0x1000, st->total_bytes);
    if (!st->mem) { logf_both("[vi2] aligned_alloc(%#x) failed", st->total_bytes); return MAKERESULT(Module_Libnx, LibnxError_OutOfMemory); }
    memset(st->mem, 0, st->total_bytes);
    armDCacheFlush(st->mem, st->total_bytes);

    rc = grvNvmapAllocKeyed(&st->grv, kGrvProcKey, (u64)st->mem, st->total_bytes, &st->nvmap_handle);
    if (R_FAILED(rc)) { logf_both("[vi2] nvmap alloc failed rc=%#x", rc); return rc; }
    st->nvmap_ok = 1;

    u32 max_event_slot = 0, limit = 0;
    rc = uqsGetEventSlotCount(&st->uqs, &max_event_slot);
    if (R_FAILED(rc)) { logf_both("[vi2] uqs event slot count rc=%#x", rc); return rc; }
    rc = uqsGetNotificationLimit(&st->uqs, &limit);
    if (R_FAILED(rc)) { logf_both("[vi2] uqs notif limit rc=%#x", rc); return rc; }
    if (limit > 0x3ff) limit = 0x3ff;
    rc = uqsConfigureNotifications(&st->uqs, limit, &st->notif_event);
    if (R_FAILED(rc)) { logf_both("[vi2] uqs configure notifs rc=%#x", rc); return rc; }

    // -- the ONE AND ONLY vi2:m2 session (route control) --
    rc = openTipcService("vi2:m2", &st->m2_root);
    if (R_FAILED(rc)) { logf_both("[vi2] sm('vi2:m2') failed rc=%#x", rc); return rc; }
    st->m2_root_open = 1;
    rc = m2OpenSelector(&st->m2_root, 0x8001, &st->m2);
    if (R_FAILED(rc)) { logf_both("[vi2] vi2:m2 sel=0x8001 failed rc=%#x", rc); return rc; }
    st->m2_open = 1;

    st->endpoint_name = packName8("default");
    st->ready = 1;
    return 0;
}

// Register one plane's two images through the shared grv session (a second
// grvRegisterImages241 call in the SAME session with its own base_image_id and
// memory range, exactly like Vi2Surface::registerCover registers image id 3),
// route its screen on the shared vi2:m2, then open display + layer + select.
static Result planeSetup(Vi2Stack* st, Plane* pl, u32 mem_offset, u32 base_image_id,
                         u64 screen_name, const char* const* display_names, u32 n_names,
                         u64 layer_token, u8 blend, PaintFn paint) {
    memset(pl, 0, sizeof(*pl));
    pl->st            = st;
    pl->mem_offset    = mem_offset;
    pl->base_image_id = base_image_id;
    pl->screen_name   = screen_name;
    pl->layer_token   = layer_token;
    pl->blend         = blend;
    pl->fb            = st->mem + mem_offset;

    paint(pl->fb, st->pitch_bytes, OVERLAY_W, OVERLAY_H);
    paint(pl->fb + st->buf_bytes, st->pitch_bytes, OVERLAY_W, OVERLAY_H);
    armDCacheFlush(pl->fb, st->plane_bytes);

    struct GrvRegisterImages241In r241;
    memset(&r241, 0, sizeof(r241));
    r241.slot          = st->uqs_slot;
    r241.base_image_id = base_image_id;
    fillPitchLinearRgba8888Desc(r241.image_desc, OVERLAY_W, OVERLAY_H,
                                st->pitch_bytes, st->buf_bytes, 1, blend);
    r241.flags         = 0;
    r241.count         = NUM_BUFS;
    r241.base_addr     = ((u64)st->nvmap_handle << 32) | mem_offset;
    r241.end_addr      = ((u64)st->nvmap_handle << 32) | (mem_offset + st->plane_bytes - 1);
    r241.nvmap_id      = st->nvmap_handle;
    r241.extra         = 0;
    Result rc = grvRegisterImages241(&st->grv, &r241);
    if (R_FAILED(rc)) { logf_both("[vi2] register images (base id %u, blend=%u) failed rc=%#x", base_image_id, blend, rc); return rc; }
    logf_both("[vi2] images %u..%u registered in shared session (blend=%u)",
              base_image_id, base_image_id + NUM_BUFS - 1, blend);

    rc = m2RouteScreen(&st->m2, screen_name, kUqsKind, st->client_id);
    logf_both("[vi2] route screen '%.8s' -> client %#llx rc=%#x",
              (const char*)&screen_name, (unsigned long long)st->client_id, rc);

    int opened = 0;
    for (u32 n = 0; n < n_names; n++) {
        const u64 dname = packName8(display_names[n]);
        rc = uqsOpenDisplay(&st->uqs, dname, 1);
        if (R_FAILED(rc)) {
            logf_both("[vi2] display '%s' didn't open: rc=%#x", display_names[n], rc);
            continue;
        }
        pl->display_name = dname;
        pl->display_open = 1;

        rc = uqsCreateLayer(&st->uqs, pl->layer_token, 2, 3);
        if (R_FAILED(rc)) { uqsCloseDisplay(&st->uqs, dname); pl->display_open = 0; continue; }
        pl->layer_open = 1;

        rc = uqsAttachLayer(&st->uqs, pl->layer_token, pl->display_name);
        if (R_FAILED(rc)) {
            uqsCloseLayer(&st->uqs, pl->layer_token); pl->layer_open = 0;
            uqsCloseDisplay(&st->uqs, dname); pl->display_open = 0; continue;
        }
        pl->layer_attach = 1;

        rc = uqsSelectLayer(&st->uqs, pl->display_name, st->endpoint_name, pl->layer_token);
        if (R_FAILED(rc)) {
            uqsDetachLayer(&st->uqs, pl->layer_token); pl->layer_attach = 0;
            uqsCloseLayer(&st->uqs, pl->layer_token); pl->layer_open = 0;
            uqsCloseDisplay(&st->uqs, dname); pl->display_open = 0; continue;
        }
        pl->layer_select = 1;
        pl->ready = 1;
        pl->cur_buf = 0;
        logf_both("[vi2] plane ready on display '%s' (blend=%u)", display_names[n], blend);
        opened = 1;
        break;
    }
    return opened ? 0 : (R_FAILED(rc) ? rc : MAKERESULT(Module_Libnx, LibnxError_NotFound));
}

// Present this plane's current buffer (image id = base_image_id + slot), then flip.
static Result planePresent(Plane* pl) {
    if (!pl->ready) return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    Vi2Stack* st = pl->st;
    armDCacheFlush(pl->fb + (size_t)pl->cur_buf * st->buf_bytes, st->buf_bytes);
    u64 avail = 0;
    Result rc = uqsPresentLayer(&st->uqs, pl->layer_token, pl->cur_buf,
                                pl->base_image_id + (u32)pl->cur_buf,
                                OVERLAY_W, OVERLAY_H, &avail);
    if (R_SUCCEEDED(rc)) pl->presented = 1;
    pl->cur_buf ^= 1u;
    return rc;
}

// Present only when the display has given the slot back (1 = free).
static int planeNextFree(Plane* pl) {
    u64 slots = 0;
    if (R_FAILED(uqsGetAvailability(&pl->st->uqs, pl->layer_token, &slots))) return -1;
    return (int)((slots >> pl->cur_buf) & 1u);
}

// Empty and close one plane's layer/display; the shared stack stays up.
static void planeClose(Plane* pl) {
    Vi2Stack* st = pl->st;
    if (pl->ready && st->uqs_open) {
        if (pl->presented) {
            (void)uqsPresentNothing(&st->uqs, pl->layer_token, pl->cur_buf, OVERLAY_W, OVERLAY_H);
            svcSleepThread(3 * kRefreshNs);
        }
        if (pl->layer_attach) uqsDetachLayer(&st->uqs, pl->layer_token);
        if (pl->layer_select) uqsClearLayerSelection(&st->uqs, pl->display_name, st->endpoint_name);
        svcSleepThread(kRefreshNs);
        if (pl->layer_open)   uqsCloseLayer(&st->uqs, pl->layer_token);
        if (pl->display_open) uqsCloseDisplay(&st->uqs, pl->display_name);
    }
    pl->ready = 0;
}

// Transient teardown of the whole shared stack: route off, everything handed back.
static void stackShutdown(Vi2Stack* st) {
    if (!st->vi2v_open && !st->uqs_open && !st->m2_open) return;
    if (st->m2_open) {
        (void)m2RouteScreen(&st->m2, packName8("screen1"), kUqsKind, kNoClientId);
        (void)m2RouteScreen(&st->m2, packName8("screen2"), kUqsKind, kNoClientId);
        (void)m2SetEnabled(&st->m2, false);
    }
    svcSleepThread(kRefreshNs);
    if (st->uqs_open) {
        int quick_gone = 0;
        for (u32 tries = 0; tries < 12; tries++) {
            svcSleepThread(kRefreshNs);
            if (!quick_gone && R_SUCCEEDED(grvDestroyUserQuick(&st->grv, st->uqs_slot))) quick_gone = 1;
            if (st->nvmap_ok) {
                Result rm = grvNvmapFreeKeyed(&st->grv, kGrvProcKey, st->nvmap_handle);
                if (R_SUCCEEDED(rm)) st->nvmap_ok = 0;
            }
            if (quick_gone && !st->nvmap_ok) break;
        }
    }
    if (st->grv_open) grvUnbindProcessKeyed(&st->grv, kGrvProcKey);
    if (st->notif_event != INVALID_HANDLE) { svcCloseHandle(st->notif_event); st->notif_event = INVALID_HANDLE; }
    if (st->uqs_open)     { tipcClose(&st->uqs); st->uqs_open = 0; }
    if (st->grv_open)     { tipcClose(&st->grv); st->grv_open = 0; }
    if (st->vi2v_open)    { tipcClose(&st->vi2v_root); st->vi2v_open = 0; }
    if (st->m2_open)      { tipcClose(&st->m2); st->m2_open = 0; }
    if (st->m2_root_open) { tipcClose(&st->m2_root); st->m2_root_open = 0; }
    if (st->mem) { free(st->mem); st->mem = NULL; }
    st->ready = 0;
}

// Route screen0 to whatever the game/HOME is (keeps it live behind the overlay),
// exactly as Vi2Surface::refreshScreen0 does.
static void routeScreen0(TipcService* m2) {
    u64 app_pid = 0, adraw_pid = 0, qlaunch_pid = 0;
    if (R_SUCCEEDED(pmdmntInitialize())) {
        if (R_FAILED(pmdmntGetApplicationProcessId(&app_pid))) app_pid = 0;
        (void)pmdmntGetProcessId(&adraw_pid, 0x0400000000000072ULL);
        (void)pmdmntGetProcessId(&qlaunch_pid, 0x0400000000001000ULL);
        pmdmntExit();
    }
    const u64 home_id = adraw_pid ? adraw_pid : qlaunch_pid;
    const u64 s0_id   = app_pid ? app_pid : home_id;
    if (s0_id) {
        Result rc = m2RouteScreen(m2, packName8("screen0"), kUqsKind, s0_id);
        logf_both("[vi2] screen0 -> %s (pid %llu) rc=%#x",
                  app_pid ? "application" : "Home Menu", (unsigned long long)s0_id, rc);
    } else {
        logf_both("[vi2] no application/Home pid found; screen0 left as-is");
    }
}

// ---------------------------------------------------------------------------
int main(int argc, char** argv) {
    consoleInit(NULL);
    printf("blend-test: overlay blend probe (image_desc bits 14..15)\n");
    consoleUpdate(NULL);

    Result rc_fs = fsInitialize();
    Result rc_sd = fsdevMountSdmc();
    g_log = fopen("sdmc:/switch/redtint/blend_test.log", "w");
    if (!g_log) g_log = fopen("sdmc:/switch/blend_test.log", "w");

    u32 blend = BLEND_VALUE & 3u;
    if (argc > 1 && argv[1] && argv[1][0] >= '0' && argv[1][0] <= '3')
        blend = (u32)(argv[1][0] - '0');

    logf_both("blend-test starting: BLEND_VALUE=%u (argv=%s)", blend, argc > 1 ? argv[1] : "-");
    logf_both("fsInitialize rc=%#x fsdevMountSdmc rc=%#x", rc_fs, rc_sd);
    logf_both("pattern: left=black(0,0,0) right=white(255,255,255) on screen1");
    logf_both("tint:    uniform red(255,89,89) on screen2, blend=%u", blend);
    logf_both("both planes share ONE grvisor session (single-session limit rc=0x1872)");

    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    PadState pad;
    padInitializeDefault(&pad);

    // One shared session stack for BOTH planes (no second grvisor open).
    Vi2Stack st;
    Result rc = stackInit(&st);
    if (R_FAILED(rc))
        logf_both("FATAL: shared vi2 stack failed rc=%#x - no overlay possible", rc);

    // Lower plane: the two-tone dst pattern, opaque (blend=2 + a=255 = replace),
    // images 1..2 at the start of the shared nvmap.
    static const char* const pattern_names[] = { "overlay" };
    Plane pattern;
    Result rc1 = 0;
    if (R_SUCCEEDED(rc))
        rc1 = planeSetup(&st, &pattern, 0, kPatternBaseImage,
                         packName8("screen1"), pattern_names, 1,
                         0x4B484F5600000001ULL, 2, paintTwotone);
    if (R_FAILED(rc1))
        logf_both("FATAL: pattern plane (screen1) failed rc=%#x - no test possible", rc1);

    // Upper plane: the red tint with the blend value under test, images 3..4
    // after the pattern buffers, SAME nvmap / SAME grv session / SAME UserQuick.
    static const char* const tint_names[] = { "overlay0", "overlay2" };
    Plane tint;
    Result rc2 = 0;
    if (R_SUCCEEDED(rc))
        rc2 = planeSetup(&st, &tint, st.plane_bytes, kTintBaseImage,
                         packName8("screen2"), tint_names, 2,
                         0x4B484F5600000002ULL, (u8)blend, paintTint);
    if (R_FAILED(rc2))
        logf_both("FATAL: tint plane (screen2) failed rc=%#x - pattern only, no blend test", rc2);

    // Present both planes before the route goes on.
    if (pattern.ready) { Result rp = planePresent(&pattern); logf_both("pattern present rc=%#x", rp); }
    if (tint.ready)    { Result rp = planePresent(&tint);    logf_both("tint present rc=%#x", rp); }

    // Keep screen0 (game/HOME) routed behind, then enable the overlay route.
    if (st.m2_open) {
        routeScreen0(&st.m2);
        Result re = m2SetEnabled(&st.m2, true);
        logf_both("route enable rc=%#x", re);
    }

    logf_both("overlay up: blend=%u over black|white. HOLD %ds or press + to end.",
              blend, HOLD_SECONDS);

    // Static overlay: re-present each plane when its slot is free so the display
    // keeps the picture, until + is pressed or HOLD_SECONDS elapses.
    const u64 start_ns = armTicksToNs(armGetSystemTick());
    u32 ticks = 0;
    while (1) {
        svcSleepThread(500000000LL);   // 0.5 s
        ticks++;

        padUpdate(&pad);
        u64 down = padGetButtonsDown(&pad);
        if (down & HidNpadButton_Plus) { logf_both("+ pressed: ending test"); break; }
        const u64 elapsed = (armTicksToNs(armGetSystemTick()) - start_ns) / 1000000000ULL;
        if (elapsed >= (u64)HOLD_SECONDS) { logf_both("%u s elapsed: ending test", HOLD_SECONDS); break; }

        if (pattern.ready && planeNextFree(&pattern) == 1) (void)planePresent(&pattern);
        if (tint.ready && planeNextFree(&tint) == 1)        (void)planePresent(&tint);

        if ((ticks % 20) == 0)
            logf_both("holding overlay: %llu s elapsed (blend=%u)",
                      (unsigned long long)elapsed, blend);
    }

    // Transient teardown: empty layers, route off, everything handed back.
    logf_both("tearing down (transient overlay, no persistent display state)...");
    planeClose(&tint);       // upper plane first
    planeClose(&pattern);
    stackShutdown(&st);
    logf_both("overlay down.");

    logf_both("DONE. Returning to sshd if next-load supported (hasNext=%d)", envHasNextLoad());
    if (envHasNextLoad()) {
        Result nlrc = envSetNextLoad("sdmc:/switch/sshd/sshd.nro", "sdmc:/switch/sshd/sshd.nro");
        logf_both("envSetNextLoad(sshd.nro) rc=%#x", nlrc);
    }
    if (g_log) fclose(g_log);
    fsdevUnmountAll();
    if (R_SUCCEEDED(rc_fs)) fsExit();
    consoleExit(NULL);
    return 0;
}
