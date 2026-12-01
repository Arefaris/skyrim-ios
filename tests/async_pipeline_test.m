// A pipeline is built off the frame's thread, and the draw that wanted it is skipped until it
// exists. This drives that through the real D3D9 layer and a real Metal device, with authored
// shader bytecode, and checks the three things that have to hold:
//
//   1. a draw whose pipeline is not ready does not stall the frame, and does not draw;
//   2. the same draw renders once the pipeline lands -- nothing is lost, only late;
//   3. past the deadline the frame waits for the pipeline rather than skipping it forever.
//
// The shaders are written here as D3D9 bytecode rather than taken from the game: the repository
// holds no game data, and a four-instruction shader is enough to tell one pipeline from another.
#import <Foundation/Foundation.h>
#include "FNVGuestMemory.h"
#include "shims.h"
#include "../upstream/recomp/host/d3d9_metal.m"
#include <assert.h>

uint8_t *MEM;
HostImport host_imports[MAX_IMPORTS];
int host_import_count;
extern D3DState g_d3d;
extern const ShimTable d3d9_shims;
static uint32_t test_stack, device;
static int failures;
enum { TEST_W = 128, TEST_H = 96 };

CAMetalLayer *fnv_surface(id<MTLDevice> d, CGSize s) { (void)d; (void)s; abort(); }
void fnv_resize_surface(CGSize s) { (void)s; }
void fnv_wait_active(void) {}
void input_script_tick(uint64_t f) { (void)f; }
void input_frame_draws(uint64_t n) { (void)n; }
int input_take_dump_request(void) { return 0; }
void rt_trap(CPU *c, int kind, uint32_t address) { (void)c; fprintf(stderr, "unexpected trap %d at %#x\n", kind, address); abort(); }
// The per-frame diagnostics live in host.c, which this fixture does not need.
void host_import_tick(void) {}
int host_import_frame_report(char *out, size_t cap) { if (cap) out[0] = 0; return 0; }
int host_wait_report(char *out, size_t cap) { (void)out; (void)cap; return 0; }
int host_wait_threads(char *out, size_t cap) { (void)out; (void)cap; return 0; }
// Counted in shims_sync.c, which this fixture does not link: a frame here reads no files.
void host_io_totals(uint64_t *ns, uint64_t *bytes, uint32_t *calls) { if (ns) *ns = 0; if (bytes) *bytes = 0; if (calls) *calls = 0; }

static void check(const char *name, int ok) { printf("%s: %s\n", ok ? "PASS" : "FAIL", name); failures += !ok; }
static uint32_t invoke(ShimFn fn, const uint32_t *args, unsigned n) {
    CPU c = {0}; SETREG(&c, R_ESP, test_stack); P32(test_stack, 0x12345678);
    for (unsigned i = 0; i < n; i++) P32(test_stack + 4 + 4 * i, args[i]);
    fn(&c); assert(REG(&c, R_ESP) == test_stack + 4 + 4 * n); return REG(&c, R_EAX);
}
static uint32_t method(uint32_t object, unsigned slot, const uint32_t *extra, unsigned n) {
    uint32_t thunk = G32(G32(object) + 4 * slot), args[16] = {object};
    assert(n < 16 && thunk >= IMPORT_THUNK_BASE && (thunk - IMPORT_THUNK_BASE) % 4 == 0);
    unsigned i = (thunk - IMPORT_THUNK_BASE) / 4; assert(i < (unsigned)host_import_count);
    for (unsigned j = 0; j < n; j++) args[j + 1] = extra[j];
    return invoke(host_imports[i].fn, args, n + 1);
}
#define COM(o, s, ...) method(o, s, (uint32_t[]){__VA_ARGS__}, sizeof((uint32_t[]){__VA_ARGS__}) / 4)
#define HR(o, s, ...) assert(COM(o, s, __VA_ARGS__) == 0)
static uint32_t float_bits(float f) { uint32_t v; memcpy(&v, &f, 4); return v; }

// ---- authored shader bytecode ----------------------------------------------------------------
// Destination/source parameter tokens: bit 31 set, register number in bits 0-10, write mask in
// 16-19, and the register type split across bits 28-30 and 11-12 as D3D9 encodes it.
#define DST(type, num, mask) (0x80000000u | ((uint32_t)(num) & 0x7FF) | (((uint32_t)(mask) & 0xF) << 16) \
                              | ((((uint32_t)(type)) & 7u) << 28) | ((((uint32_t)(type)) & 0x18u) << 8))
#define SRC(type, num)       (0x80000000u | ((uint32_t)(num) & 0x7FF) | (0xE4u << 16) /* .xyzw */ \
                              | ((((uint32_t)(type)) & 7u) << 28) | ((((uint32_t)(type)) & 0x18u) << 8))
#define INS(op, len)         ((uint32_t)(op) | ((uint32_t)(len) << 24))
enum { T_TEMP = 0, T_INPUT, T_CONST, T_ADDR, T_RASTOUT, T_ATTROUT, T_OUTPUT, T_CONSTINT, T_COLOROUT };
enum { O_MOV = 1, O_DCL = 31, O_END = 0xFFFF };

// vs_3_0: dcl_position v0; dcl_position o0; mov o0, v0 -- a pass-through of clip-space positions.
static const uint32_t vs_code[] = {
    0xFFFE0300u,
    INS(O_DCL, 2), 0x80000000u, DST(T_INPUT, 0, 0xF),
    INS(O_DCL, 2), 0x80000000u, DST(T_OUTPUT, 0, 0xF),
    INS(O_MOV, 2), DST(T_OUTPUT, 0, 0xF), SRC(T_INPUT, 0),
    O_END,
};
// ps_3_0: mov oC0, c<n>. Five of them, reading five different constant registers, so that each
// is a different shader with a different translation -- which is what makes them separate
// pipelines rather than one pipeline drawn several times.
static uint32_t ps_code[5][4];
static void build_pixel_shaders(void) {
    for (unsigned i = 0; i < 5; i++) {
        ps_code[i][0] = 0xFFFF0300u;
        ps_code[i][1] = INS(O_MOV, 2);
        ps_code[i][2] = DST(T_COLOROUT, 0, 0xF);
        ps_code[i][3] = SRC(T_CONST, i);
        // The terminator is the fifth token; the array is sized for four, so write the stream out
        // into guest memory with the end token appended there instead.
    }
}
static uint32_t upload_shader(const uint32_t *code, size_t n, int pixel) {
    uint32_t buf = gmalloc((uint32_t)(4 * (n + 1)));
    memcpy(MEM + buf, code, 4 * n);
    P32(buf + (uint32_t)(4 * n), 0x0000FFFFu);                 // END
    uint32_t out = gmalloc(4);
    HR(device, pixel ? 106 : 91, buf, out);                    // CreatePixelShader / CreateVertexShader
    uint32_t o = G32(out); assert(o); gfree(out);
    return o;
}

static void create_device(void) {
    uint32_t d3d = 0;
    for (int i = 0; i < d3d9_shims.count; i++)
        if (!strcmp(d3d9_shims.list[i].name, "Direct3DCreate9"))
            d3d = invoke(d3d9_shims.list[i].fn, (uint32_t[]){32}, 1);
    assert(d3d);
    uint32_t pp = gmalloc(56), out = gmalloc(4); memset(MEM + pp, 0, 56);
    P32(pp, TEST_W); P32(pp + 4, TEST_H); P32(pp + 8, 21); P32(pp + 12, 1); P32(pp + 32, 1);
    HR(d3d, 16, 0, 1, 0, 0, pp, out); device = G32(out); assert(device);
    uint32_t vp = gmalloc(24);
    const uint32_t viewport[6] = {0, 0, TEST_W, TEST_H, 0, 0x3f800000};
    memcpy(MEM + vp, viewport, sizeof viewport);
    HR(device, 47, vp);
    // POSITION as four floats at offset zero of stream zero, then D3DDECL_END.
    const uint8_t elements[16] = {0, 0, 0, 0, 3, 0, 0, 0, 255, 0, 0, 0, 17, 0, 0, 0};
    uint32_t decl = gmalloc(sizeof elements); memcpy(MEM + decl, elements, sizeof elements);
    HR(device, 86, decl, out); HR(device, 87, G32(out));
}

typedef struct { float x, y, z, w; } Vertex;
// One triangle that covers the whole clip-space box, so every pixel of the target is written.
static const Vertex triangle[3] = {{-3, -1, 0, 1}, {3, -1, 0, 1}, {0, 3, 0, 1}};

static NSData *read_pixels(void) {
    end_pass(); ensure_cmd();
    NSUInteger level, slice;
    id<MTLTexture> target = surf_target(g_d3d.rt[0], &level, &slice); assert(target);
    NSUInteger pitch = TEST_W * 4;
    id<MTLBuffer> buffer = [dev newBufferWithLength:pitch * TEST_H options:MTLResourceStorageModeShared];
    id<MTLBlitCommandEncoder> blitter = [cmd blitCommandEncoder];
    [blitter copyFromTexture:target sourceSlice:slice sourceLevel:level sourceOrigin:MTLOriginMake(0, 0, 0)
                  sourceSize:MTLSizeMake(TEST_W, TEST_H, 1) toBuffer:buffer destinationOffset:0
       destinationBytesPerRow:pitch destinationBytesPerImage:pitch * TEST_H];
    [blitter endEncoding]; [cmd commit]; [cmd waitUntilCompleted];
    if (cmd.error) fprintf(stderr, "Metal: %s\n", cmd.error.localizedDescription.UTF8String);
    cmd = nil;
    return [NSData dataWithBytes:buffer.contents length:pitch * TEST_H];
}
// Draw the triangle with the given pixel shader and read the middle pixel back.
static void draw_once(uint32_t vs, uint32_t ps) {
    uint32_t data = gmalloc(sizeof triangle); memcpy(MEM + data, triangle, sizeof triangle);
    HR(device, 92, vs); HR(device, 107, ps);
    HR(device, 57, 7, 0); HR(device, 57, 14, 0);          // no depth test, no depth write
    HR(device, 57, 168, 15);                              // write every colour channel
    HR(device, 83, 4, 1, data, (uint32_t)sizeof(Vertex)); // DrawPrimitiveUP, one triangle list
    gfree(data);
}
static void clear_black(void) { HR(device, 43, 0, 0, 1, 0xff000000, float_bits(1), 0); }
static void centre(NSData *d, uint8_t out[4]) { memcpy(out, (const uint8_t *)d.bytes + 4 * ((TEST_H / 2) * TEST_W + TEST_W / 2), 4); }
static int is_black(NSData *d) { uint8_t p[4]; centre(d, p); return !p[0] && !p[1] && !p[2]; }
static int near_bgr(NSData *d, int b, int g, int r) {
    uint8_t p[4]; centre(d, p);
    int ok = abs((int)p[0] - b) <= 8 && abs((int)p[1] - g) <= 8 && abs((int)p[2] - r) <= 8;
    if (!ok) fprintf(stderr, "centre pixel BGRA=%u,%u,%u,%u expected B=%d G=%d R=%d\n", p[0], p[1], p[2], p[3], b, g, r);
    return ok;
}
static void set_ps_const(unsigned reg, float r, float g, float b) {
    uint32_t p = gmalloc(16);
    P32(p, float_bits(r)); P32(p + 4, float_bits(g)); P32(p + 8, float_bits(b)); P32(p + 12, float_bits(1));
    HR(device, 109, reg, p, 1); gfree(p);
}
static int pipeline_ready_for(uint32_t ps) {
    (void)ps;
    for (uint32_t i = 0; i < PIPE_TAB; i++)
        if (__atomic_load_n(&pipe_tab[i].state, __ATOMIC_ACQUIRE) == PIPE_PENDING) return 0;
    return 1;
}

int main(void) {
    @autoreleasepool {
        setenv("FNV_HEADLESS", "1", 1);
        setenv("FNV_PIPELINE_JOBS", "1", 1);      // one pump, so the test can hold it shut
        unsetenv("FNV_PIPELINE_SYNC"); unsetenv("FNV_NO_PREWARM"); unsetenv("FNV_SHADER_COLD");
        unsetenv("FNV_RECORD"); unsetenv("FNV_DUMP_FRAMES");
        if (!MTLCreateSystemDefaultDevice()) { puts("SKIP: no Metal device; the pipeline path was not exercised."); return 77; }
        MEM = fnv_reserve_guest(); assert(MEM != MAP_FAILED);
        test_stack = gmalloc(256);
        build_pixel_shaders();
        create_device();
        uint32_t vs = upload_shader(vs_code, sizeof vs_code / 4, 0);
        uint32_t ps[5];
        for (unsigned i = 0; i < 5; i++) ps[i] = upload_shader(ps_code[i], 4, 1);
        set_ps_const(0, 1, 0, 0); set_ps_const(1, 0, 1, 0); set_ps_const(2, 0, 0, 1);
        set_ps_const(3, 1, 1, 0); set_ps_const(4, 0, 1, 1);

        // ---- 1: the prewarm leaves a function behind, which is the point of keeping it -------
        // Six shaders were created, so six prewarm compiles are owed. The old prewarm threw its
        // result away and this lookup would have come back empty.
        for (int i = 0; i < 1200 && __atomic_load_n(&compile_bg_count, __ATOMIC_RELAXED) < 6; i++) usleep(5000);
        uint32_t plain = shader_var_key(NULL, 0, 0);
        check("the prewarm leaves the vertex shader's default variant compiled and findable",
              shader_var_find(host_shader(vs), plain) != nil);
        check("and the pixel shader's", shader_var_find(host_shader(ps[0]), plain) != nil);

        // A variant the prewarm has not reached is what the asynchronous path is for -- on the
        // device that is a pixel shader's depth_mask variant, met for the first time mid-combat.
        // Forgetting the compiled variant is how this fixture puts a draw in that position.
        #define FORGET_VARIANT(o) do { HShader *h_ = host_shader(o); h_->nvar = 0; } while (0)

        // ---- 2: a pipeline that is not ready costs the frame nothing and draws nothing -------
        FORGET_VARIANT(ps[1]);
        pipe_pump_max = 0;                        // no pump may start, so no job can run yet
        uint64_t stall_before = stall_ns, skipped_before = pipe_draws_skipped;
        uint64_t fg_before = __atomic_load_n(&compile_fg_count, __ATOMIC_RELAXED);
        uint64_t async_before = pipe_async;
        clear_black(); draw_once(vs, ps[1]);
        NSData *first = read_pixels();
        check("a draw whose pipeline is not ready is skipped", pipe_draws_skipped > skipped_before && is_black(first));
        check("and it costs the frame's thread no compile time", stall_ns == stall_before);
        check("and nothing was compiled on the frame's thread", __atomic_load_n(&compile_fg_count, __ATOMIC_RELAXED) == fg_before);
        check("the pipeline was asked for, not built here", pipe_async == async_before + 1);

        // ---- 3: the same draw renders once the pipeline lands --------------------------------
        pipe_pump_max = 1;
        pipe_post(^{}, 1);                        // a pump starts and drains what is waiting
        for (int i = 0; i < 2000 && !pipeline_ready_for(ps[1]); i++) usleep(2000);
        clear_black(); draw_once(vs, ps[1]);
        NSData *second = read_pixels();
        check("the skipped draw renders once its pipeline is built", near_bgr(second, 0, 255, 0));
        check("still nothing compiled on the frame's thread",
              __atomic_load_n(&compile_fg_count, __ATOMIC_RELAXED) == fg_before && stall_ns == stall_before);

        // ---- 4: past the deadline the frame waits, and the wait is bounded -------------------
        // With no pump running, the pipeline cannot arrive. The first draw asks for it; the
        // second is past the deadline, so it waits -- and has to give up rather than hold the
        // frame for ever on work nobody is doing. That is the case which, unbounded, stopped the
        // game dead once, with the whole process waiting on an exhausted thread pool.
        FORGET_VARIANT(ps[2]);
        pipe_pump_max = 0;
        clear_black(); draw_once(vs, ps[2]);                      // asks, and is skipped
        pipe_deadline_frames = 0;
        uint64_t waits_before = pipe_waits;
        uint64_t t0 = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
        draw_once(vs, ps[2]);                                     // past the deadline: waits
        uint64_t waited = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - t0;
        NSData *third = read_pixels();
        check("past the deadline the frame waits for the pipeline", pipe_waits == waits_before + 1);
        check("the wait is bounded by the frame's budget, and gives up rather than hold the frame",
              waited >= pipe_wait_budget_ns && waited < 20 * pipe_wait_budget_ns && is_black(third));
        // The budget is per frame, and nothing has presented since, so there is none left.
        draw_once(vs, ps[2]);
        check("and once the budget is spent the frame stops waiting at all", pipe_waits == waits_before + 1);
        pipe_deadline_frames = 90;
        pipe_pump_max = 1; pipe_post(^{}, 1);
        for (int i = 0; i < 2000 && !pipeline_ready_for(ps[2]); i++) usleep(2000);
        clear_black(); draw_once(vs, ps[2]);
        check("and the draw appears once the pipeline is there after all", near_bgr(read_pixels(), 255, 0, 0));

        // ---- 5: the synchronous path still works, which is what the comparison runs use ------
        pipe_sync_mode = 1;
        FORGET_VARIANT(ps[0]);
        async_before = pipe_async;
        clear_black(); draw_once(vs, ps[0]);
        NSData *fourth = read_pixels();
        check("FNV_PIPELINE_SYNC builds the pipeline in the draw", pipe_async == async_before && near_bgr(fourth, 0, 0, 255));
        check("which is a compile on the frame's thread, counted as one",
              __atomic_load_n(&compile_fg_count, __ATOMIC_RELAXED) > fg_before && stall_ns > stall_before);

        // ---- 6: a pipeline is asked for once, however many draws want it --------------------
        pipe_sync_mode = 0;
        uint64_t asked = pipe_async;
        for (int i = 0; i < 4; i++) { clear_black(); draw_once(vs, ps[1]); }
        check("a ready pipeline is not asked for again", pipe_async == asked);
        check("and it still renders", near_bgr(read_pixels(), 0, 255, 0));

        // ---- 7: once pipelines stop costing anything, nothing is skipped at all -------------
        //
        // The asynchronous path is there for the first run after an installation, where Metal
        // has to compile each shader's MSL for real. On every later run it has its own copy and
        // a pipeline costs a fraction of a millisecond -- at which point skipping the draw buys
        // nothing and costs the player an object with a pass missing. These check that switch
        // from both sides, by telling the renderer what the jobs so far have cost.
        uint64_t keep_done = pipe_jobs_done, keep_ns = pipe_jobs_ns, keep_streak = pipe_cheap_streak;
        pipe_inline_after = 1;
        pipe_jobs_done = 8; pipe_jobs_ns = 8 * 100000; pipe_cheap_streak = 8;   // 0.1 ms each
        FORGET_VARIANT(ps[3]);          // so the only thing deciding is what the jobs have cost
        async_before = pipe_async;
        skipped_before = pipe_draws_skipped;
        clear_black(); draw_once(vs, ps[3]);
        check("a pipeline that costs nothing is built in the draw rather than asked for",
              pipe_async == async_before && pipe_draws_skipped == skipped_before);
        check("so the draw renders in the very frame that wanted it", near_bgr(read_pixels(), 0, 255, 255));

        // One job that cost real time is enough to put the frame's thread out of bounds again,
        // however cheap the average still looks: that one job is the hitch this path exists for.
        // It is a streak rather than a high-water mark, so the next cheap jobs win it back.
        pipe_cheap_streak = 0;
        FORGET_VARIANT(ps[4]);
        async_before = pipe_async;
        skipped_before = pipe_draws_skipped;
        clear_black(); draw_once(vs, ps[4]);
        check("but one expensive job anywhere in the run keeps it asynchronous",
              pipe_async == async_before + 1 && pipe_draws_skipped == skipped_before + 1 && is_black(read_pixels()));
        pipe_jobs_done = keep_done; pipe_jobs_ns = keep_ns; pipe_cheap_streak = keep_streak;
    }
    return failures ? 1 : 0;
}
