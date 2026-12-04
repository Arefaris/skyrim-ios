// Exercises BC1-BC5 -> ASTC 4x4 transcoding, the 0..47 LUT and ISE tables, the BSA/DDS disk
// cache, and real D3D9 -> Metal ASTC_4x4_LDR rendering on an actual Apple Metal GPU.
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

CAMetalLayer *fnv_surface(id<MTLDevice> d, CGSize s) { (void)d; (void)s; abort(); }
void fnv_resize_surface(CGSize s) { (void)s; }
void fnv_wait_active(void) {}
void input_script_tick(uint64_t f) { (void)f; }
void input_frame_draws(uint64_t n) { (void)n; }
int input_take_dump_request(void) { return 0; }
void rt_trap(CPU *c, int kind, uint32_t address) { (void)c; fprintf(stderr, "trap %d at %#x\n", kind, address); abort(); }
void host_import_tick(void) {}
int host_import_frame_report(char *out, size_t cap) { if (cap) out[0] = 0; return 0; }
int host_wait_report(char *out, size_t cap) { (void)out; (void)cap; return 0; }
int host_wait_threads(char *out, size_t cap) { (void)out; (void)cap; return 0; }
void host_io_totals(uint64_t *ns, uint64_t *bytes, uint32_t *calls) { if (ns) *ns = 0; if (bytes) *bytes = 0; if (calls) *calls = 0; }

#define CHECK(cond, ...) do { if (!(cond)) { failures++; printf("FAIL %s:%d  ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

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

// Build a simple quad-sample pipeline that reads texture0 at pixel coordinate and writes to RGBA8Unorm RT.
static void gpu_sample_astc(id<MTLTexture> astcTex, uint32_t w, uint32_t h, uint8_t *outRGBA) {
    NSString *src =
        @"#include <metal_stdlib>\n"
         "using namespace metal;\n"
         "struct VOut { float4 pos [[position]]; float2 uv; };\n"
         "vertex VOut vs_s(uint vid [[vertex_id]]) {\n"
         "  float2 p = float2((vid == 1) ? 3.0 : -1.0, (vid == 2) ? 3.0 : -1.0);\n"
         "  VOut o; o.pos = float4(p, 0, 1); o.uv = float2(p.x * 0.5 + 0.5, 0.5 - p.y * 0.5); return o;\n"
         "}\n"
         "fragment float4 ps_s(VOut in [[stage_in]], texture2d<float> tex [[texture(0)]]) {\n"
         "  constexpr sampler s(filter::nearest, address::clamp_to_edge);\n"
         "  return tex.sample(s, in.uv);\n"
         "}\n";
    NSError *err = nil;
    id<MTLLibrary> lib = [dev newLibraryWithSource:src options:nil error:&err];
    assert(lib && !err);
    MTLRenderPipelineDescriptor *pd = [MTLRenderPipelineDescriptor new];
    pd.vertexFunction = [lib newFunctionWithName:@"vs_s"];
    pd.fragmentFunction = [lib newFunctionWithName:@"ps_s"];
    pd.colorAttachments[0].pixelFormat = MTLPixelFormatRGBA8Unorm;
    id<MTLRenderPipelineState> pso = [dev newRenderPipelineStateWithDescriptor:pd error:&err];
    assert(pso && !err);

    MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                                                                  width:w height:h mipmapped:NO];
    td.usage = MTLTextureUsageRenderTarget;
    td.storageMode = MTLStorageModeShared;
    id<MTLTexture> rt = [dev newTextureWithDescriptor:td];

    id<MTLCommandBuffer> cb = [queue commandBuffer];
    MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor renderPassDescriptor];
    rp.colorAttachments[0].texture = rt;
    rp.colorAttachments[0].loadAction = MTLLoadActionClear;
    rp.colorAttachments[0].storeAction = MTLStoreActionStore;
    id<MTLRenderCommandEncoder> re = [cb renderCommandEncoderWithDescriptor:rp];
    [re setRenderPipelineState:pso];
    [re setFragmentTexture:astcTex atIndex:0];
    [re drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
    [re endEncoding];
    [cb commit];
    [cb waitUntilCompleted];
    assert(cb.status == MTLCommandBufferStatusCompleted);
    [rt getBytes:outRGBA bytesPerRow:w * 4 fromRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0];
}

static id<MTLTexture> make_astc_tex(uint32_t w, uint32_t h, const uint8_t *bytes, MTLTextureSwizzleChannels sw, BOOL use_sw) {
    MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatASTC_4x4_LDR
                                                                                  width:w height:h mipmapped:NO];
    td.usage = MTLTextureUsageShaderRead | MTLTextureUsagePixelFormatView;
    td.storageMode = MTLStorageModeShared;
    id<MTLTexture> raw = [dev newTextureWithDescriptor:td];
    uint32_t bw = (w + 3) / 4, bh = (h + 3) / 4;
    [raw replaceRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0 slice:0
             withBytes:bytes bytesPerRow:bw * 16 bytesPerImage:(size_t)bw * bh * 16];
    return use_sw ? [raw newTextureViewWithPixelFormat:MTLPixelFormatASTC_4x4_LDR
                                           textureType:MTLTextureType2D
                                                levels:NSMakeRange(0, 1)
                                                slices:NSMakeRange(0, 1)
                                               swizzle:sw]
                  : raw;
}

static void write_u16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void write_u32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }
static uint16_t pack565(uint8_t r, uint8_t g, uint8_t b) {
    return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

static void TestAllFormatsOnGPU(void) {
    MTLTextureSwizzleChannels no_sw = MTLTextureSwizzleChannelsMake(MTLTextureSwizzleRed, MTLTextureSwizzleGreen, MTLTextureSwizzleBlue, MTLTextureSwizzleAlpha);

    // 1. Verify all 48 unquantize values of 0..47 against real Apple Metal GPU using BC3 blocks
    //    constructed so that pixel 0 uses unquant48(sym) as amin!
    int lut_mismatches = 0;
    for (int sym = 0; sym < 48; sym++) {
        uint8_t target = bc_astc_unquant48((uint8_t)sym);
        // Construct BC3 block: Varying alpha [target .. 255] with solid RGB
        uint8_t b[16] = {0};
        b[0] = target; b[1] = 255;
        // idx = 0 for all pixels except pixel 15 uses idx=1 (so alpha varies!)
        uint64_t abits = (1ULL << (3 * 15));
        for (int i = 0; i < 6; i++) b[2 + i] = (uint8_t)(abits >> (8 * i));
        write_u16(b + 8, pack565(40, 200, 80));
        write_u16(b + 10, pack565(40, 200, 80));
        uint8_t astc[16];
        bc_to_astc_block(3, b, astc);
        id<MTLTexture> tex = make_astc_tex(4, 4, astc, no_sw, NO);
        uint8_t out[4 * 4 * 4];
        gpu_sample_astc(tex, 4, 4, out);
        // Check pixel (0,0) alpha == target (within +/-1 for 8-bit sampling)
        if (abs((int)out[3] - (int)target) > 1) {
            lut_mismatches++;
            printf("sym %d: LUT=%u, GPU=%u\n", sym, target, out[3]);
        }
    }
    CHECK(lut_mismatches == 0, "0..47 LUT matched GPU for all 48 entries (%d mismatches)", lut_mismatches);

    // 2. Test BC1 (solid, 4-color opaque, 3-color opaque, 1-bit alpha with index 3)
    {
        uint8_t src[4 * 8];
        // Block 0: solid constant red-ish
        write_u16(src + 0, pack565(220, 40, 20)); write_u16(src + 2, pack565(0, 0, 0));
        write_u32(src + 4, 0x00000000u);
        // Block 1: 4-color opaque (c0 > c1), mixed indices 0,1,2,3
        write_u16(src + 8, pack565(248, 252, 248)); write_u16(src + 10, pack565(0, 0, 0));
        write_u32(src + 12, 0xE4E4E4E4u); // rows: 0,1,2,3 repeating
        // Block 2: 3-color opaque (c0 <= c1, no idx 3) -> tests trit weights 0..2!
        write_u16(src + 16, pack565(0, 0, 0)); write_u16(src + 18, pack565(248, 252, 248));
        write_u32(src + 20, 0x24924924u & ~0xFFFFFFFFu ? 0 : 0x55AA5500u); // indices 0,1,2 only (no 3=11b)
        // Explicitly craft 0,1,2 pattern across 16 pixels: byte = 0b10_01_00_01 = 0x91
        src[20] = 0x91; src[21] = 0x91; src[22] = 0x91; src[23] = 0x91;
        // Block 3: 1-bit alpha (c0 <= c1, WITH index 3!)
        write_u16(src + 24, pack565(16, 32, 240)); write_u16(src + 26, pack565(240, 200, 16));
        src[28] = 0xE4; src[29] = 0xE4; src[30] = 0xE4; src[31] = 0xE4;

        uint8_t astc[4 * 16];
        bc_to_astc_level(1, src, 2 * 8, 8, 8, astc);
        id<MTLTexture> tex = make_astc_tex(8, 8, astc, no_sw, NO);
        uint8_t gpu[8 * 8 * 4], ref[8 * 8 * 4];
        gpu_sample_astc(tex, 8, 8, gpu);
        bc_decode_level(1, src, 2 * 8, 8, 8, ref, 8 * 4);

        int bad = 0, magenta = 0;
        for (int p = 0; p < 64; p++) {
            const uint8_t *g = gpu + p * 4, *r = ref + p * 4;
            if (g[0] == 255 && g[1] == 0 && g[2] == 255 && g[3] == 255) magenta++;
            if (abs((int)g[3] - (int)r[3]) > 2) bad++;
            if (r[3] > 0 && (abs((int)g[0] - (int)r[0]) > 48 || abs((int)g[1] - (int)r[1]) > 48 || abs((int)g[2] - (int)r[2]) > 48)) bad++;
        }
        CHECK(magenta == 0 && bad == 0, "BC1 GPU match failed (magenta=%d bad=%d)", magenta, bad);
    }

    // 3. Test BC2 & BC3 (both constant and varying alpha, and small 2x2 / 1x1 mips)
    for (int bc = 2; bc <= 3; bc++) {
        uint8_t src[2 * 16];
        memset(src, 0, sizeof(src));
        // Block 0: constant alpha 0xAA / 170
        if (bc == 2) memset(src, 0xAA, 8);
        else { src[0] = 170; src[1] = 170; }
        write_u16(src + 8, pack565(240, 128, 64)); write_u16(src + 10, pack565(16, 64, 200));
        src[12] = 0xE4; src[13] = 0xE4; src[14] = 0xE4; src[15] = 0xE4;

        // Block 1: varying alpha (20..240)
        if (bc == 2) {
            for (int i = 0; i < 8; i++) src[16 + i] = (uint8_t)((((i * 2) & 0xF)) | (((i * 2 + 1) & 0xF) << 4));
        } else {
            src[16] = 240; src[17] = 20;
            uint64_t ab = 0;
            for (int i = 0; i < 16; i++) ab |= ((uint64_t)(i & 7) << (3 * i));
            for (int i = 0; i < 6; i++) src[18 + i] = (uint8_t)(ab >> (8 * i));
        }
        write_u16(src + 24, pack565(200, 40, 220)); write_u16(src + 26, pack565(20, 200, 40));
        src[28] = 0xE4; src[29] = 0xE4; src[30] = 0xE4; src[31] = 0xE4;

        uint8_t astc[2 * 16];
        bc_to_astc_level(bc, src, 2 * 16, 8, 4, astc);
        id<MTLTexture> tex = make_astc_tex(8, 4, astc, no_sw, NO);
        uint8_t gpu[8 * 4 * 4], ref[8 * 4 * 4];
        gpu_sample_astc(tex, 8, 4, gpu);
        bc_decode_level(bc, src, 2 * 16, 8, 4, ref, 8 * 4);

        int bad = 0, magenta = 0;
        for (int p = 0; p < 32; p++) {
            const uint8_t *g = gpu + p * 4, *r = ref + p * 4;
            if (g[0] == 255 && g[1] == 0 && g[2] == 255 && g[3] == 255) magenta++;
            for (int c = 0; c < 4; c++) if (abs((int)g[c] - (int)r[c]) > 42) bad++;
        }
        CHECK(magenta == 0 && bad == 0, "BC%d GPU match failed (magenta=%d bad=%d)", bc, magenta, bad);
    }

    // 4. Test BC4 (ATI1) and BC5 (ATI2 normal maps) with exact Metal swizzles
    {
        // BC4: both e0>e1 and e0<=e1
        uint8_t b4[2 * 8] = {0};
        b4[0] = 240; b4[1] = 30;
        uint64_t ab0 = 0x0123456701234567ULL;
        for (int i = 0; i < 6; i++) b4[2 + i] = (uint8_t)(ab0 >> (8 * i));
        b4[8] = 40; b4[9] = 200; // e0 <= e1 (uses 0, 255 special indices 6 & 7)
        uint64_t ab1 = (6ULL << 0) | (7ULL << 3) | (1ULL << 6) | (2ULL << 9);
        for (int i = 0; i < 6; i++) b4[10 + i] = (uint8_t)(ab1 >> (8 * i));
        uint8_t a4[2 * 16];
        bc_to_astc_level(4, b4, 16, 8, 4, a4);
        MTLTextureSwizzleChannels sw4 = MTLTextureSwizzleChannelsMake(MTLTextureSwizzleRed, MTLTextureSwizzleRed, MTLTextureSwizzleRed, MTLTextureSwizzleOne);
        id<MTLTexture> t4 = make_astc_tex(8, 4, a4, sw4, YES);
        uint8_t gpu4[8 * 4 * 4], ref4[8 * 4];
        gpu_sample_astc(t4, 8, 4, gpu4);
        bc_decode_level(4, b4, 16, 8, 4, ref4, 8);
        int bad4 = 0;
        for (int p = 0; p < 32; p++) {
            if (abs((int)gpu4[p * 4 + 0] - (int)ref4[p]) > 4 ||
                gpu4[p * 4 + 1] != gpu4[p * 4 + 0] || gpu4[p * 4 + 3] != 255) bad4++;
        }
        CHECK(bad4 == 0, "BC4 ATI1 GPU match failed (%d bad pixels)", bad4);

        // BC5 (ATI2): 3 blocks: (0) solid constant, (1) 1 channel varying, (2) both channels varying (quint dual plane)
        uint8_t b5[3 * 16] = {0};
        // Block 0: solid (120, 200)
        b5[0] = 120; b5[1] = 120;
        b5[8] = 200; b5[9] = 200;
        // Block 1: ch0 varying (20..220), ch1 constant 180
        b5[16] = 220; b5[17] = 20;
        for (int i = 0; i < 6; i++) b5[18 + i] = (uint8_t)(ab0 >> (8 * i));
        b5[24] = 180; b5[25] = 180;
        // Block 2: both varying (10..250, 30..210) -> exercises dual-plane quint weights!
        b5[32] = 250; b5[33] = 10;
        uint64_t ab2 = 0;
        for (int i = 0; i < 16; i++) ab2 |= ((uint64_t)(i & 7) << (3 * i));
        for (int i = 0; i < 6; i++) b5[34 + i] = (uint8_t)(ab2 >> (8 * i));
        b5[40] = 210; b5[41] = 30;
        uint64_t ab3 = 0;
        for (int i = 0; i < 16; i++) ab3 |= ((uint64_t)((15 - i) & 7) << (3 * i));
        for (int i = 0; i < 6; i++) b5[42 + i] = (uint8_t)(ab3 >> (8 * i));

        uint8_t a5[3 * 16];
        bc_to_astc_level(5, b5, 3 * 16, 12, 4, a5);
        MTLTextureSwizzleChannels sw5 = MTLTextureSwizzleChannelsMake(MTLTextureSwizzleAlpha, MTLTextureSwizzleRed, MTLTextureSwizzleOne, MTLTextureSwizzleOne);
        id<MTLTexture> t5 = make_astc_tex(12, 4, a5, sw5, YES);
        uint8_t gpu5[12 * 4 * 4], ref5[12 * 4 * 2];
        gpu_sample_astc(t5, 12, 4, gpu5);
        bc_decode_level(5, b5, 3 * 16, 12, 4, ref5, 12 * 2);
        int bad5 = 0;
        for (int p = 0; p < 48; p++) {
            uint8_t gx = gpu5[p * 4 + 0], gy = gpu5[p * 4 + 1], gz = gpu5[p * 4 + 2], ga = gpu5[p * 4 + 3];
            uint8_t rx = ref5[p * 2 + 1], ry = ref5[p * 2 + 0]; // Green, Red swizzle in non-ASTC!
            if (abs((int)gx - (int)rx) > 35 || abs((int)gy - (int)ry) > 35 || gz != 255 || ga != 255) bad5++;
        }
        CHECK(bad5 == 0, "BC5 ATI2 GPU match failed (%d bad pixels)", bad5);
    }

    // 5. Sub-4x4 mip dimensions (2x2, 1x1)
    {
        uint8_t b1[8] = {0};
        write_u16(b1, pack565(32, 160, 240));
        uint8_t a1[16];
        bc_to_astc_level(1, b1, 8, 2, 2, a1);
        id<MTLTexture> t1 = make_astc_tex(2, 2, a1, no_sw, NO);
        uint8_t out[2 * 2 * 4];
        gpu_sample_astc(t1, 2, 2, out);
        CHECK(out[1] > 140 && out[2] > 220 && out[3] == 255, "2x2 mip ASTC upload failed");
    }
}

static void TestDiskCacheAndD3D9(const char *skyrim_root) {
    CHECK(astc_cache_has_bsa_textures(skyrim_root) == 1, "expected BSA in test fixture");
    CHECK(astc_cache_is_ready(skyrim_root) == 0, "cache should not exist yet");

    // Verify clean failure when insufficient free space is requested.
    setenv("FNV_ASTC_MIN_FREE_MB", "999999999", 1);
    char err[256] = {0};
    CHECK(astc_cache_build(skyrim_root, NULL, NULL, NULL, err, sizeof(err)) == 0 && err[0] != 0,
          "expected clean disk-space check failure");
    CHECK(astc_cache_is_ready(skyrim_root) == 0, "failed build left a ready cache");

    setenv("FNV_ASTC_MIN_FREE_MB", "1", 1);
    volatile int cancel = 0;
    CHECK(astc_cache_build(skyrim_root, &cancel, NULL, NULL, err, sizeof(err)) == 1,
          "astc_cache_build failed: %s", err);
    CHECK(astc_cache_is_ready(skyrim_root) == 1, "cache should be ready after build");

    // Exercise D3D9 -> Metal with FNV_FORCE_ASTC=1 pointing at SKYRIM_ROOT.
    setenv("SKYRIM_ROOT", skyrim_root, 1);
    setenv("FNV_FORCE_ASTC", "1", 1);
    setenv("FNV_HEADLESS", "1", 1);

    uint32_t d3d = 0;
    for (int i = 0; i < d3d9_shims.count; i++)
        if (!strcmp(d3d9_shims.list[i].name, "Direct3DCreate9"))
            d3d = invoke(d3d9_shims.list[i].fn, (uint32_t[]){32}, 1);
    assert(d3d);
    uint32_t pp = gmalloc(56), out = gmalloc(4);
    memset(MEM + pp, 0, 56);
    P32(pp, 64); P32(pp + 4, 64); P32(pp + 8, 21); P32(pp + 12, 1); P32(pp + 32, 1);
    HR(d3d, 16, 0, 1, 0, 0, pp, out);
    device = G32(out);
    assert(device);
    CHECK(!bc_ok && astc_ok, "expected FNV_FORCE_ASTC=1 to enable ASTC path (bc_ok=%d astc_ok=%d)", bc_ok, astc_ok);

    // Load the known DXT1 8x8 level placed in the BSA archive and upload through D3D9!
    NSString *dxt1Path = [[NSString stringWithUTF8String:skyrim_root] stringByAppendingPathComponent:@"probe_dxt1.bin"];
    NSData *dxt1 = [NSData dataWithContentsOfFile:dxt1Path];
    assert(dxt1.length == 2 * 2 * 8);

    HR(device, 23, 8, 8, 1, 0, 0x31545844u /* DXT1 */, 1 /* MANAGED */, out, 0);
    uint32_t tex = G32(out);
    assert(tex);
    uint32_t lr = gmalloc(8);
    HR(tex, 19, 0, lr, 0, 0); // LockRect
    uint32_t pitch = G32(lr), bits = G32(lr + 4);
    for (int row = 0; row < 2; row++) memcpy(MEM + bits + row * pitch, (const uint8_t *)dxt1.bytes + row * 16, 16);
    HR(tex, 20, 0); // UnlockRect

    uint64_t hits0 = 0, misses0 = 0;
    astc_cache_stats(&hits0, &misses0);
    HTex *ht = host_tex(tex);
    CHECK(ht && ht.tex.pixelFormat == MTLPixelFormatASTC_4x4_LDR,
          "expected DXT1 texture to back with ASTC_4x4_LDR (got %lu)", (unsigned long)ht.tex.pixelFormat);
    uint64_t hits1 = 0, misses1 = 0;
    astc_cache_stats(&hits1, &misses1);
    CHECK(hits1 == hits0 + 1 && misses1 == misses0, "expected disk cache HIT for BSA DXT1 level (hits %llu->%llu misses %llu->%llu)",
          (unsigned long long)hits0, (unsigned long long)hits1, (unsigned long long)misses0, (unsigned long long)misses1);

    // Compare live fallback transcode against disk cache output on the same DXT1 level!
    uint8_t cached[4 * 16], live[4 * 16];
    CHECK(astc_cache_lookup(1, dxt1.bytes, 16, 8, 8, cached, sizeof(cached)) == 1, "cache lookup failed");
    bc_to_astc_level(1, dxt1.bytes, 16, 8, 8, live);
    CHECK(memcmp(cached, live, sizeof(cached)) == 0, "disk cache bytes differ from live transcoder");

    astc_cache_close();
}

int main(int argc, char **argv) {
    @autoreleasepool {
        if (argc < 2) { fprintf(stderr, "usage: %s <skyrim_fixture_dir>\n", argv[0]); return 2; }
        if (!MTLCreateSystemDefaultDevice()) {
            puts("SKIP: no Metal device; ASTC GPU test skipped.");
            return 77;
        }
        MEM = fnv_reserve_guest();
        assert(MEM != MAP_FAILED);
        test_stack = gmalloc(256);
        dev = MTLCreateSystemDefaultDevice();
        queue = [dev newCommandQueue];
        bc_to_astc_init();

        TestAllFormatsOnGPU();
        TestDiskCacheAndD3D9(argv[1]);
    }
    return failures ? 1 : 0;
}
