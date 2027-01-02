// The stage's graphics card side: meshes, textures and one picture per call, drawn off screen
// and read back as RGBA for the window. Everything about where and how lives in stage.blood.
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <math.h>
#include "stage-paint.h"
#include <webgpu/wgpu.h>
static const char code[] = {
#embed "stage.wgsl" suffix(,)
    0};
static const uint8_t room[] = {
#embed "room.r16f"
};
static const uint8_t fresnel[] = {
#embed "dfg.rg16f"
};
enum { SHADOW = 1024, CRISP = 4096, MESHES = 4096, TEXTURES = 4096, BIG = 2048, SMALL = 512, LAMP = 176, RING = 3, SLOTS = 32, VIEW = 1536, ITEM = 144, LOOK = 112, SKIN = 128, CORNER = 48, SPARK = 36, EYE = 1536, SHEETS = 24, WAYS = 16, WAY = 1024 }; // SHEETS: shadow maps of lamps. WAYS: ways to the sky, each with a map
enum { P_BODY, P_BODY_BOTH, P_CLEAR, P_CAST, P_CAST_BACK, P_CUT, P_CAST_FLOOR, P_DOWN, P_ACROSS, P_BACK, P_FLOOR, P_GRID, P_FILL, P_LINE, P_HALF, P_HALF_PLAIN, P_OVER, P_MASK, P_OUTLINE, P_FIRST, P_FIRST_BOTH, P_FINE, P_FINE_BOTH, P_FINE_CLEAR, P_FINE_FLOOR, P_FINE_CAST, P_FINE_FRONT, P_FINE_CUT, P_CLEAR_IN, P_FINE_CLEAR_IN, P_TINT, P_TINT_IN, P_GLASS, P_GLASS_IN, P_FINE_GLASS, P_FINE_GLASS_IN, P_POOL, P_STUDIO, P_STUDIO_BOTH, P_SKY, P_PALE, P_FIRST_CUT, P_SPARK, P_SPARK_ADD, P_ROUND, P_ROUND_ADD, P_COUNT }; // _IN: the far side of what is see-through
typedef struct { uint32_t first, count, flags; WGPUBindGroup skin; WGPUBuffer params; float look[28], mid[3], wide; uint32_t maps[5]; } Part;
typedef struct { WGPUBuffer corners, order, lines; uint32_t count; uint32_t parts, room; Part *part; uint64_t born; uint32_t points, trees, *named, *leafs; float *at, mid[3], wide; struct Node *tree; } Mesh; // named, at: order and places, kept for trace.h
typedef struct { WGPUBuffer buf; size_t bytes; uint32_t w, h; WGPUSubmissionIndex sent; atomic_int state; } Slot; // 0 free, 1 on its way, 2 ready, 3 failed, 4 read by a lane, 5 given back by it
static struct {
    WGPUInstance inst; WGPUAdapter adapter; WGPUDevice dev; WGPUQueue q; WGPUShaderModule mod, lit_mod;
    WGPUBindGroupLayout l_view, l_shadow, l_skin, l_down, l_across, l_half, l_none, l_fine; WGPURenderPipeline p[P_COUNT], lit[P_COUNT]; int light; // lit: those that keep light, for a scene; light: whether they are in use

    WGPUBuffer view, items, sparks; uint32_t item_cap; uint64_t spark_cap; WGPUBindGroup g_view, g_shadow, g_down, g_across, g_none, g_crisp, g_mask; WGPUSampler linear, paint[4], cmp, around; const void *sky, *seen, *fill; WGPUTexture no_cube_t, nothing_t; WGPUTextureView no_cube, nothing; int pool_lit;
    WGPUTexture lamp_t, pool_t, pool_ms_t, pool_z_t; WGPUTextureView lamp, pool, pool_ms, pool_z; WGPUBuffer pool_view; uint32_t sheets, sheet; WGPUTexture way_t; WGPUTextureView way; int ways; // the lamps' shadows; what water mirrors
    WGPUTexture depth_t, soft_t, pass_t; WGPUTextureView depth, soft, pass, room, fres; WGPUTexture crisp_t; WGPUTextureView crisp;
    WGPUTexture color_t, ms_t, z_t, mask_t, mask_ms_t; WGPUTextureView color, ms, z, mask, mask_ms; uint32_t w, h;
    WGPUTexture tex[TEXTURES]; WGPUTextureView tv[TEXTURES]; Mesh *mesh[MESHES]; Slot ring[SLOTS]; uint32_t next, taken;
    WGPUTexture big_t, small_t; uint32_t suns, lamps; // a fine picture's shadows, kept until an ordinary one is drawn
    char name[128]; int slow, can_trace, posed; uint64_t most, born; atomic_int broken;
} S;
static WGPUStringView sv(const char *s) { return (WGPUStringView){s, strlen(s)}; }
static void got_device(WGPURequestDeviceStatus st, WGPUDevice d, WGPUStringView m, void *u, void *w) { (void)m; (void)u; (void)w; if (st == WGPURequestDeviceStatus_Success) S.dev = d; }
static void trouble(WGPUDevice const *d, WGPUErrorType t, WGPUStringView m, void *u, void *w) { (void)d; (void)u; (void)w; fprintf(stderr, "stage %d: %.*s\n", (int)t, (int)m.length, m.data ? m.data : ""); atomic_store(&S.broken, 1); }
static void mapped(WGPUMapAsyncStatus st, WGPUStringView m, void *u, void *w) { (void)m; (void)w; atomic_store(&((Slot *)u)->state, st == WGPUMapAsyncStatus_Success ? 2 : 3); }

static WGPUTexture texture(uint32_t w, uint32_t h, WGPUTextureFormat f, WGPUTextureUsage u, uint32_t mips, uint32_t samples) {
    WGPUTextureDescriptor d = WGPU_TEXTURE_DESCRIPTOR_INIT;
    d.size = (WGPUExtent3D){w, h, 1}; d.format = f; d.usage = u; d.mipLevelCount = mips; d.sampleCount = samples; d.dimension = WGPUTextureDimension_2D;
    return wgpuDeviceCreateTexture(S.dev, &d);
}
static WGPUBuffer buffer(uint64_t n, WGPUBufferUsage u, const void *data) {
    WGPUBufferDescriptor d = WGPU_BUFFER_DESCRIPTOR_INIT; d.size = (n + 3) & ~3ull; d.usage = u | WGPUBufferUsage_CopyDst;
    WGPUBuffer b = wgpuDeviceCreateBuffer(S.dev, &d);
    if (b && data) wgpuQueueWriteBuffer(S.q, b, 0, data, n & ~3ull);
    return b;
}
static void write_texture(WGPUTexture t, const void *px, uint32_t w, uint32_t h, uint32_t row) {
    WGPUTexelCopyTextureInfo to = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT; to.texture = t;
    WGPUTexelCopyBufferLayout lay = {.offset = 0, .bytesPerRow = row, .rowsPerImage = h}; WGPUExtent3D e = {w, h, 1};
    wgpuQueueWriteTexture(S.q, &to, px, (size_t)row * h, &lay, &e);
}
typedef struct { int kind; WGPUTextureSampleType st; WGPUSamplerBindingType sm; } Bind; // kind 0 uniform, 1 storage, 2 texture, 3 sampler, 4 a stack of textures, 5 a cube of them, -1 none
static WGPUBindGroupLayout layout(const Bind *b, uint32_t n, uint32_t base) {
    WGPUBindGroupLayoutEntry e[20]; uint32_t k = 0;
    for (uint32_t i = 0; i < n; i++) {
        if (b[i].kind < 0) continue;
        e[k] = (WGPUBindGroupLayoutEntry)WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT; e[k].binding = base + i; e[k].visibility = WGPUShaderStage_Vertex | WGPUShaderStage_Fragment;
        if (b[i].kind == 0) e[k].buffer.type = WGPUBufferBindingType_Uniform;
        if (b[i].kind == 1) e[k].buffer.type = WGPUBufferBindingType_ReadOnlyStorage;
        if (b[i].kind == 2) { e[k].texture.sampleType = b[i].st; e[k].texture.viewDimension = WGPUTextureViewDimension_2D; }
        if (b[i].kind == 4) { e[k].texture.sampleType = b[i].st; e[k].texture.viewDimension = WGPUTextureViewDimension_2DArray; }
        if (b[i].kind == 5) { e[k].texture.sampleType = b[i].st; e[k].texture.viewDimension = WGPUTextureViewDimension_Cube; }
        if (b[i].kind == 3) e[k].sampler.type = b[i].sm;
        k++;
    }
    WGPUBindGroupLayoutDescriptor d = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT; d.entryCount = k; d.entries = e;
    return wgpuDeviceCreateBindGroupLayout(S.dev, &d);
}
typedef struct { WGPUBuffer b; WGPUTextureView t; WGPUSampler s; uint64_t at, size; } Thing;
static WGPUBindGroup group(WGPUBindGroupLayout l, const Thing *t, uint32_t n, uint32_t base) {
    WGPUBindGroupEntry e[20]; uint32_t k = 0;
    for (uint32_t i = 0; i < n; i++) if (t[i].b || t[i].t || t[i].s) { e[k] = (WGPUBindGroupEntry)WGPU_BIND_GROUP_ENTRY_INIT; e[k].binding = base + i; e[k].buffer = t[i].b; e[k].offset = t[i].at; e[k].size = t[i].size ? t[i].size : WGPU_WHOLE_SIZE; e[k].textureView = t[i].t; e[k++].sampler = t[i].s; }
    WGPUBindGroupDescriptor d = WGPU_BIND_GROUP_DESCRIPTOR_INIT; d.layout = l; d.entryCount = k; d.entries = e;
    return wgpuDeviceCreateBindGroup(S.dev, &d);
}
typedef struct { const char *vs, *fs; WGPUTextureFormat color; int samples, corners, blend, depth, write, cull, lines, offset; WGPUBindGroupLayout l[3]; int small, three; } Shape; // corners: how many things each corner of a mesh tells, SPARK for a corner of an effect. three: it draws three pictures at once
static WGPURenderPipeline pipeline(Shape s) {
    uint32_t n = 0; while (n < 3 && s.l[n]) n++;
    WGPUPipelineLayoutDescriptor pd = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT; pd.bindGroupLayoutCount = n; pd.bindGroupLayouts = s.l;
    WGPUPipelineLayout pl = wgpuDeviceCreatePipelineLayout(S.dev, &pd);
    WGPUVertexAttribute at[4] = {WGPU_VERTEX_ATTRIBUTE_INIT, WGPU_VERTEX_ATTRIBUTE_INIT, WGPU_VERTEX_ATTRIBUTE_INIT, WGPU_VERTEX_ATTRIBUTE_INIT};
    static const uint32_t off[4] = {0, 12, 24, 32}; static const WGPUVertexFormat fm[4] = {WGPUVertexFormat_Float32x3, WGPUVertexFormat_Float32x3, WGPUVertexFormat_Float32x2, WGPUVertexFormat_Float32x4};
    for (uint32_t i = 0; i < 4; i++) { at[i].format = fm[i]; at[i].offset = off[i]; at[i].shaderLocation = i; }
    WGPUVertexBufferLayout vb = WGPU_VERTEX_BUFFER_LAYOUT_INIT; vb.stepMode = WGPUVertexStepMode_Vertex; vb.arrayStride = CORNER; vb.attributeCount = (size_t)s.corners; vb.attributes = at;
    if (s.corners == SPARK) { vb.arrayStride = SPARK; vb.attributeCount = 3; at[1].format = WGPUVertexFormat_Float32x4; at[2].offset = 28; }
    WGPUBlendState over = {.color = {WGPUBlendOperation_Add, WGPUBlendFactor_SrcAlpha, WGPUBlendFactor_OneMinusSrcAlpha}, .alpha = {WGPUBlendOperation_Add, WGPUBlendFactor_One, WGPUBlendFactor_OneMinusSrcAlpha}};
    WGPUColorTargetState ct = WGPU_COLOR_TARGET_STATE_INIT; ct.format = s.color; ct.writeMask = s.blend < 0 ? WGPUColorWriteMask_None : WGPUColorWriteMask_All; if (s.blend > 0) ct.blend = &over;
    WGPUFragmentState f = WGPU_FRAGMENT_STATE_INIT; f.module = s.color == WGPUTextureFormat_RGBA16Float ? S.lit_mod : S.mod; f.entryPoint = sv(s.fs ? s.fs : ""); f.targetCount = s.color ? 1 : 0; f.targets = &ct; WGPUColorTargetState ct3[3]; if (s.three) { ct3[0] = ct3[1] = ct3[2] = ct; f.targetCount = 3; f.targets = ct3; }
    WGPUDepthStencilState z = WGPU_DEPTH_STENCIL_STATE_INIT; z.format = s.small ? WGPUTextureFormat_Depth16Unorm : WGPUTextureFormat_Depth32Float; z.depthCompare = s.depth == 2 ? WGPUCompareFunction_Always : WGPUCompareFunction_LessEqual; z.depthWriteEnabled = s.write ? WGPUOptionalBool_True : WGPUOptionalBool_False;
    WGPUBlendState tint = {.color = {WGPUBlendOperation_Add, WGPUBlendFactor_Dst, WGPUBlendFactor_Zero}, .alpha = {WGPUBlendOperation_Add, WGPUBlendFactor_Zero, WGPUBlendFactor_One}}, add = {.color = {WGPUBlendOperation_Add, WGPUBlendFactor_One, WGPUBlendFactor_One}, .alpha = {WGPUBlendOperation_Add, WGPUBlendFactor_One, WGPUBlendFactor_OneMinusSrcAlpha}};
    if (s.blend == 2) ct.blend = &tint; if (s.blend == 3) ct.blend = &add; WGPUBlendState lay = add; lay.color.dstFactor = WGPUBlendFactor_OneMinusSrcAlpha; if (s.blend == 4) ct.blend = &lay; WGPUBlendComponent some = {WGPUBlendOperation_Add, WGPUBlendFactor_Constant, WGPUBlendFactor_OneMinusConstant}; WGPUBlendState share = {some, some}; if (s.blend == 5) ct.blend = &share;
    if (s.offset) { z.depthBias = s.offset; z.depthBiasSlopeScale = s.offset < 0 ? -1 : 1; }
    WGPURenderPipelineDescriptor d = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
    d.layout = pl; d.vertex.module = S.mod; d.vertex.entryPoint = sv(s.vs); if (s.corners) { d.vertex.bufferCount = 1; d.vertex.buffers = &vb; }
    d.primitive.topology = s.lines ? WGPUPrimitiveTopology_LineList : WGPUPrimitiveTopology_TriangleList; d.primitive.cullMode = s.cull == 1 ? WGPUCullMode_Back : s.cull == 2 ? WGPUCullMode_Front : WGPUCullMode_None; d.primitive.frontFace = WGPUFrontFace_CCW;
    d.multisample.count = (uint32_t)s.samples; d.multisample.mask = 0xFFFFFFFFu; if (s.fs) d.fragment = &f; if (s.depth) d.depthStencil = &z;
    WGPURenderPipeline p = wgpuDeviceCreateRenderPipeline(S.dev, &d); wgpuPipelineLayoutRelease(pl); return p;
}
static WGPUTexture stack(uint32_t size, uint32_t layers, WGPUTextureFormat f) {
    WGPUTextureDescriptor d = WGPU_TEXTURE_DESCRIPTOR_INIT; d.size = (WGPUExtent3D){size, size, layers}; d.format = f; d.usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_RenderAttachment; d.mipLevelCount = 1; d.sampleCount = 1; d.dimension = WGPUTextureDimension_2D;
    return wgpuDeviceCreateTexture(S.dev, &d);
}
static WGPUTextureView sheets(WGPUTexture t, uint32_t first, uint32_t n, int all) {
    WGPUTextureViewDescriptor d = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT; d.dimension = all ? WGPUTextureViewDimension_2DArray : WGPUTextureViewDimension_2D; d.baseArrayLayer = first; d.arrayLayerCount = n;
    return wgpuTextureCreateView(t, &d);
}
static void ways_for(int n) { if (S.way_t) { wgpuTextureViewRelease(S.way); wgpuTextureRelease(S.way_t); } S.ways = n; S.way_t = stack(n > 1 ? WAY : 1, (uint32_t)n, WGPUTextureFormat_Depth16Unorm); S.way = sheets(S.way_t, 0, (uint32_t)n, 1); }
static void sheets_for(uint32_t n) { // room for the lamps' shadows, and what a picture needs to read them and the sun's
    if (S.sheets != n) { if (S.lamp_t) { wgpuTextureViewRelease(S.lamp); wgpuTextureRelease(S.lamp_t); } S.sheets = n; S.sheet = n > 8 ? 512 : 1024; S.lamp_t = stack(S.sheet, n, WGPUTextureFormat_Depth32Float); S.lamp = sheets(S.lamp_t, 0, n, 1); }
    if (S.g_shadow) wgpuBindGroupRelease(S.g_shadow); if (S.g_crisp) wgpuBindGroupRelease(S.g_crisp);
    S.g_shadow = group(S.l_shadow, (Thing[]){{.t = S.soft}, {.t = S.depth}, {.s = S.cmp}, {0}, {0}, {0}, {.t = S.lamp}, {.t = S.way}}, 8, 0); S.g_crisp = S.crisp ? group(S.l_shadow, (Thing[]){{.t = S.soft}, {.t = S.crisp}, {.s = S.cmp}, {0}, {0}, {0}, {.t = S.lamp}, {.t = S.way}}, 8, 0) : NULL;
}
static WGPUShaderModule module(const char *text, int raw) {
    static const char *const say[2] = {"const RAW = false;\n", "const RAW = true;\n"}; const size_t a = strlen(say[raw]), b = strlen(text) + 1; char *all = malloc(a + b); if (!all) return NULL; memcpy(all, say[raw], a); memcpy(all + a, text, b);
    WGPUShaderSourceWGSL src = WGPU_SHADER_SOURCE_WGSL_INIT; src.code = sv(all); WGPUShaderModuleDescriptor md = WGPU_SHADER_MODULE_DESCRIPTOR_INIT; md.nextInChain = &src.chain;
    WGPUShaderModule m = wgpuDeviceCreateShaderModule(S.dev, &md); free(all); return m;
}
static WGPUTexture cube(uint32_t size, uint32_t mips, WGPUTextureUsage u) {
    WGPUTextureDescriptor d = WGPU_TEXTURE_DESCRIPTOR_INIT; d.size = (WGPUExtent3D){size, size, 6}; d.format = WGPUTextureFormat_RGBA16Float; d.usage = u; d.mipLevelCount = mips; d.sampleCount = 1; d.dimension = WGPUTextureDimension_2D; return wgpuDeviceCreateTexture(S.dev, &d);
}
static WGPUTextureView cube_view(WGPUTexture t, uint32_t mip, uint32_t mips) { WGPUTextureViewDescriptor d = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT; d.dimension = WGPUTextureViewDimension_Cube; d.baseMipLevel = mip; d.mipLevelCount = mips; d.arrayLayerCount = 6; return wgpuTextureCreateView(t, &d); }
// Opening can run on a worker. After it returns only the card owner builds
// pipelines, using layouts and shader entry names that live with the device.
static Shape shapes[P_COUNT]; static int lights[P_COUNT]; // lights: it can also draw light, for a scene (S.light)
static WGPURenderPipeline *made(int id) { return (S.light && lights[id] ? S.lit : S.p) + id; }
static int prepare(int id) {
    WGPURenderPipeline *p = made(id); if (*p) return 1;
    Shape s = shapes[id]; if (S.light && lights[id]) s.color = WGPUTextureFormat_RGBA16Float;
    *p = pipeline(s); if (!*p) atomic_store(&S.broken, 1);
    return !atomic_load(&S.broken);
}
static int build(void) {
    S.mod = module(code, 0); if (!S.mod) return 0;
    const WGPUTextureSampleType F = WGPUTextureSampleType_Float, D = WGPUTextureSampleType_Depth; const WGPUSamplerBindingType L = WGPUSamplerBindingType_Filtering, C = WGPUSamplerBindingType_Comparison;
    S.l_view = layout((Bind[]){{0}, {1}, {2, F}, {2, F}, {3, 0, L}, {-1}, {-1}, {-1}, {-1}, {-1}, {-1}, {-1}, {-1}, {2, F}, {2, F}, {3, 0, L}, {5, F}, {2, F}}, 18, 0);
    S.l_shadow = layout((Bind[]){{2, F}, {2, D}, {3, 0, C}, {-1}, {-1}, {-1}, {4, D}, {4, D}}, 8, 0);
    S.l_skin = layout((Bind[]){{0}, {3, 0, L}, {2, F}, {2, F}, {2, F}, {2, F}, {2, F}}, 7, 0);
    S.l_fine = layout((Bind[]){{3, 0, C}, {4, D}, {4, D}, {1}, {4, D}}, 5, 2);
    S.l_across = layout((Bind[]){{2, F}}, 1, 0); S.l_down = layout((Bind[]){{2, WGPUTextureSampleType_UnfilterableFloat}}, 1, 1); S.l_half = layout((Bind[]){{2, F}, {3, 0, L}}, 2, 0); S.l_none = layout(NULL, 0, 0);
    const WGPUTextureFormat RGBA = WGPUTextureFormat_RGBA8Unorm, RG = WGPUTextureFormat_RG16Float;
    WGPUBindGroupLayout v = S.l_view, s = S.l_shadow, k = S.l_skin;
    shapes[P_STUDIO] = (Shape){"body_vs", "studio_fs", RGBA, 4, 4, 0, 1, 1, 1, 0, 0, {v, s, k}};
    shapes[P_STUDIO_BOTH] = (Shape){"body_vs", "studio_fs", RGBA, 4, 4, 0, 1, 1, 0, 0, 0, {v, s, k}};
    shapes[P_BODY] = (Shape){"body_vs", "body_fs", RGBA, 4, 4, 0, 1, 1, 1, 0, 0, {v, s, k}};
    shapes[P_BODY_BOTH] = (Shape){"body_vs", "body_fs", RGBA, 4, 4, 0, 1, 1, 0, 0, 0, {v, s, k}};
    for (int i = 0; i < 2; i++) { // the far side is drawn before the near one
        shapes[i ? P_CLEAR_IN : P_CLEAR] = (Shape){"body_vs", "body_fs", RGBA, 4, 4, 1, 1, 0, 1 + i, 0, 0, {v, s, k}}; shapes[i ? P_FINE_CLEAR_IN : P_FINE_CLEAR] = (Shape){"body_vs", "body_fine_fs", RGBA, 4, 4, 1, 1, 0, 1 + i, 0, 0, {v, S.l_fine, k}};
        shapes[P_TINT + i] = (Shape){"tint_vs", "tint_fs", RGBA, 4, 4, 2, 1, 0, 1 + i, 0, 0, {v, S.l_none, k}}; shapes[P_GLASS + i] = (Shape){"body_vs", "glass_fs", RGBA, 4, 4, 3, 1, 0, 1 + i, 0, 0, {v, s, k}}; shapes[P_FINE_GLASS + i] = (Shape){"body_vs", "glass_fine_fs", RGBA, 4, 4, 3, 1, 0, 1 + i, 0, 0, {v, S.l_fine, k}};
    }
    shapes[P_POOL] = (Shape){"pool_vs", "pool_fs", RGBA, 4, 0, 1, 1, 0, 0, 0, 0, {v, S.l_across}};
    shapes[P_CAST] = (Shape){"cast_vs", NULL, 0, 1, 1, 0, 1, 1, 0, 0, 0, {v}};
    shapes[P_CAST_BACK] = (Shape){"cast_vs", NULL, 0, 1, 1, 0, 1, 1, 1, 0, 0, {v}};
    shapes[P_CUT] = (Shape){"cut_vs", "cut_fs", 0, 1, 4, 0, 1, 1, 0, 0, 0, {v, S.l_none, k}};
    shapes[P_CAST_FLOOR] = (Shape){"floor_cast_vs", NULL, 0, 1, 0, 0, 1, 1, 0, 0, 0, {v}};
    shapes[P_DOWN] = (Shape){"page_vs", "down_fs", RG, 1, 0, 0, 0, 0, 0, 0, 0, {v, S.l_down}};
    shapes[P_ACROSS] = (Shape){"page_vs", "across_fs", RG, 1, 0, 0, 0, 0, 0, 0, 0, {v, S.l_across}};
    shapes[P_SKY] = (Shape){"back_vs", "sky_fs", RGBA, 4, 0, 0, 2, 0, 0, 0, 0, {v}};
    shapes[P_BACK] = (Shape){"back_vs", "back_fs", RGBA, 4, 0, 0, 2, 0, 0, 0, 0, {v}};
    shapes[P_FLOOR] = (Shape){"floor_vs", "floor_fs", RGBA, 4, 0, 1, 1, 0, 0, 0, 0, {v, s}};
    shapes[P_GRID] = (Shape){"floor_vs", "grid_fs", RGBA, 4, 0, 1, 1, 0, 0, 0, -2, {v}};
    shapes[P_FILL] = (Shape){"body_vs", "lined_fs", RGBA, 4, 4, 0, 1, 1, 1, 0, 1, {v, s, k}};
    shapes[P_LINE] = (Shape){"body_vs", "line_fs", RGBA, 4, 4, 1, 1, 0, 0, 1, 0, {v}};
    shapes[P_HALF] = (Shape){"page_vs", "half_fs", WGPUTextureFormat_RGBA8UnormSrgb, 1, 0, 0, 0, 0, 0, 0, 0, {S.l_half}};
    shapes[P_HALF_PLAIN] = (Shape){"page_vs", "half_fs", RGBA, 1, 0, 0, 0, 0, 0, 0, 0, {S.l_half}};
    shapes[P_OVER] = (Shape){"body_vs", "over_fs", RGBA, 4, 4, 1, 2, 0, 0, 0, 0, {v}};
    shapes[P_MASK] = (Shape){"body_vs", "mask_fs", WGPUTextureFormat_R8Unorm, 4, 4, 0, 0, 0, 0, 0, 0, {v}};
    shapes[P_OUTLINE] = (Shape){"page_vs", "outline_fs", RGBA, 1, 0, 1, 0, 0, 0, 0, 0, {S.l_half, v}};
    shapes[P_FIRST] = (Shape){"body_vs", "first_fs", RGBA, 4, 4, -1, 1, 1, 1, 0, 0, {v}};
    shapes[P_FIRST_BOTH] = (Shape){"body_vs", "first_fs", RGBA, 4, 4, -1, 1, 1, 0, 0, 0, {v}};
    shapes[P_PALE] = (Shape){"body_vs", "pale_fs", WGPUTextureFormat_RGBA16Float, 1, 4, 0, 1, 1, 0, 0, 0, {v, S.l_none, k}};
    shapes[P_FIRST_CUT] = (Shape){"body_vs", "cut_fs", RGBA, 4, 4, -1, 1, 1, 0, 0, 0, {v, S.l_none, k}};
    static const char *const spark[4] = {"spark_over_fs", "spark_add_fs", "round_over_fs", "round_add_fs"};
    for (int i = 0; i < 4; i++) shapes[P_SPARK + i] = (Shape){i < 2 ? "spark_vs" : "spark_round_vs", spark[i], RGBA, 4, SPARK, i & 1 ? 3 : 1, 1, 0, 0, 0, 0, {v, S.l_half}};
    const int both[] = {P_BODY, P_BODY_BOTH, P_CLEAR, P_CLEAR_IN, P_TINT, P_TINT_IN, P_GLASS, P_GLASS_IN, P_POOL, P_SKY, P_BACK, P_FILL, P_LINE, P_FIRST, P_FIRST_BOTH, P_FIRST_CUT, P_SPARK, P_SPARK_ADD, P_ROUND, P_ROUND_ADD};
    for (size_t i = 0; i < sizeof both / sizeof *both; i++) lights[both[i]] = 1;
    WGPUBindGroupLayout m = S.l_fine;
    shapes[P_FINE] = (Shape){"body_vs", "body_fine_fs", RGBA, 4, 4, 0, 1, 1, 1, 0, 0, {v, m, k}};
    shapes[P_FINE_BOTH] = (Shape){"body_vs", "body_fine_fs", RGBA, 4, 4, 0, 1, 1, 0, 0, 0, {v, m, k}};
    shapes[P_FINE_FLOOR] = (Shape){"floor_vs", "floor_fine_fs", RGBA, 4, 0, 1, 1, 0, 0, 0, 0, {v, m}};
    shapes[P_FINE_CAST] = (Shape){"cast_vs", NULL, 0, 1, 1, 0, 1, 1, 0, 0, 0, {v}, 1};
    shapes[P_FINE_FRONT] = (Shape){"cast_vs", NULL, 0, 1, 1, 0, 1, 1, 2, 0, 0, {v}, 1};
    shapes[P_FINE_CUT] = (Shape){"cut_vs", "cut_fs", 0, 1, 4, 0, 1, 1, 0, 0, 0, {v, S.l_none, k}, 1};
    // Ordinary textured models, soft shadows and mipmaps are ready before
    // the first picture. Editor and transparent passes wait for their first use.
    const int studio[] = {P_STUDIO, P_STUDIO_BOTH, P_BACK, P_FLOOR, P_CAST, P_CAST_BACK, P_CAST_FLOOR, P_CUT, P_DOWN, P_ACROSS, P_HALF, P_HALF_PLAIN};
    for (size_t i = 0; i < sizeof studio / sizeof *studio; i++) if (!prepare(studio[i])) return 0;
    WGPUSamplerDescriptor sd = WGPU_SAMPLER_DESCRIPTOR_INIT; sd.addressModeU = sd.addressModeV = WGPUAddressMode_ClampToEdge; sd.magFilter = sd.minFilter = WGPUFilterMode_Linear; sd.maxAnisotropy = 1;
    S.linear = wgpuDeviceCreateSampler(S.dev, &sd);
    WGPUSamplerDescriptor cd = sd; cd.compare = WGPUCompareFunction_LessEqual; S.cmp = wgpuDeviceCreateSampler(S.dev, &cd);
    sd.addressModeU = sd.addressModeV = WGPUAddressMode_Repeat; sd.mipmapFilter = WGPUMipmapFilterMode_Linear; sd.maxAnisotropy = 16;
    for (int i = 0; i < 4; i++) { sd.addressModeU = i & 1 ? WGPUAddressMode_ClampToEdge : WGPUAddressMode_Repeat; sd.addressModeV = i & 2 ? WGPUAddressMode_ClampToEdge : WGPUAddressMode_Repeat; S.paint[i] = wgpuDeviceCreateSampler(S.dev, &sd); }
    sd.addressModeU = WGPUAddressMode_Repeat; sd.addressModeV = WGPUAddressMode_ClampToEdge; sd.maxAnisotropy = 1; S.around = wgpuDeviceCreateSampler(S.dev, &sd); // a sky goes round, but not over the top
    const WGPUTextureUsage in = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst, out = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_RenderAttachment;
    WGPUTexture rt = texture(384, 512, WGPUTextureFormat_R16Float, in, 1, 1), ft = texture(16, 16, RG, in, 1, 1); write_texture(rt, room, 384, 512, 768); write_texture(ft, fresnel, 16, 16, 64);
    S.room = wgpuTextureCreateView(rt, NULL); S.fres = wgpuTextureCreateView(ft, NULL);
    S.depth_t = texture(SHADOW, SHADOW, WGPUTextureFormat_Depth32Float, out, 1, 1); S.soft_t = texture(SHADOW, SHADOW, RG, out, 1, 1); S.pass_t = texture(SHADOW, SHADOW, RG, out, 1, 1);
    S.depth = wgpuTextureCreateView(S.depth_t, NULL); S.soft = wgpuTextureCreateView(S.soft_t, NULL); S.pass = wgpuTextureCreateView(S.pass_t, NULL);
    S.view = buffer(VIEW, WGPUBufferUsage_Uniform, NULL);
    S.no_cube_t = cube(1, 1, WGPUTextureUsage_TextureBinding); S.no_cube = cube_view(S.no_cube_t, 0, 1); S.nothing_t = texture(1, 1, RGBA, WGPUTextureUsage_TextureBinding, 1, 1); S.nothing = wgpuTextureCreateView(S.nothing_t, NULL); ways_for(1); sheets_for(1); S.pool_view = buffer(VIEW, WGPUBufferUsage_Uniform, NULL);
    S.g_none = group(S.l_none, NULL, 0, 0); S.g_down = group(S.l_down, (Thing[]){{.t = S.depth}}, 1, 1); S.g_across = group(S.l_across, (Thing[]){{.t = S.pass}}, 1, 0);
    return 1;
}
// low: 0 the strongest card, 1 the one that saves power, 2 the processor. 1 a card draws, 2 the processor draws, 0 nothing can.
static void card_name(void) {
    WGPUAdapterInfo in = WGPU_ADAPTER_INFO_INIT; wgpuAdapterGetInfo(S.adapter, &in); snprintf(S.name, sizeof S.name, "%.*s, %s", (int)in.device.length, in.device.data, in.backendType == WGPUBackendType_Vulkan ? "Vulkan" : in.backendType == WGPUBackendType_D3D12 ? "D3D12" : in.backendType == WGPUBackendType_Metal ? "Metal" : "OpenGL"); S.slow = in.adapterType == WGPUAdapterType_CPU; wgpuAdapterInfoFreeMembers(in);
}

#ifdef __linux__
// Only the patched window supplies a shared Vulkan device. Preserve the
// standalone adapter search for explicit low-power and software requests.
extern int auto_ui_stage_device(WGPUInstance *, WGPUAdapter *, WGPUDevice *) __attribute__((weak));
void stage_host_error(void) { atomic_store(&S.broken, 1); }
#endif

static int device(uint32_t low, int preferred_only) {
    WGPUInstanceDescriptor id = WGPU_INSTANCE_DESCRIPTOR_INIT;
    WGPUInstanceExtras extra = {.chain.sType = (WGPUSType)WGPUSType_InstanceExtras, .backends = WGPUInstanceBackend_Vulkan};
#if defined(_WIN32) && defined(AUTO_STAGE_SHARED_DX12)
    // D3D12 returns the same native device to both clients on one adapter.
    // Only the window build with the small-block runtime opts in.
    if (preferred_only && !low) extra.backends = WGPUInstanceBackend_DX12;
#endif
    if (preferred_only) id.nextInChain = &extra.chain;
    S.inst = wgpuCreateInstance(&id); if (!S.inst) return 0;
    // The strong card, then any card, then the processor pretending to be one.
    WGPUInstanceBackend way[2] = {WGPUInstanceBackend_Primary, WGPUInstanceBackend_Secondary};
    if (preferred_only) way[0] = extra.backends;
    for (int k = 0; k < (preferred_only ? 1 : 2) && !S.adapter; k++) {
        WGPUInstanceEnumerateAdapterOptions eo = {.backends = way[k]}; WGPUAdapter all[16]; size_t n = wgpuInstanceEnumerateAdapters(S.inst, &eo, NULL); if (n > 16) continue; n = wgpuInstanceEnumerateAdapters(S.inst, &eo, all);
        int best = -1, rank = 0;
        for (size_t i = 0; i < n; i++) {
            WGPUAdapterInfo f = WGPU_ADAPTER_INFO_INIT; wgpuAdapterGetInfo(all[i], &f);
            int r = f.adapterType == WGPUAdapterType_DiscreteGPU ? (low ? 3 : 4) : f.adapterType == WGPUAdapterType_IntegratedGPU ? (low ? 4 : 3) : f.adapterType == WGPUAdapterType_CPU ? 1 : 2;
            if (low == 2) r = f.adapterType == WGPUAdapterType_CPU ? 5 : 0;
            // A different backend may expose a better match on a hybrid machine.
            if (preferred_only && r < 4) r = 0;
            if (r > rank) { rank = r; best = (int)i; } wgpuAdapterInfoFreeMembers(f);
        }
        for (size_t i = 0; i < n; i++) if ((int)i == best) S.adapter = all[i]; else wgpuAdapterRelease(all[i]);
    }
    if (!S.adapter) return 0;
    card_name();
    WGPUDeviceDescriptor dd = WGPU_DEVICE_DESCRIPTOR_INIT; dd.uncapturedErrorCallbackInfo.callback = trouble;
    WGPULimits most = WGPU_LIMITS_INIT, ask = WGPU_LIMITS_INIT; // room for a finished picture's buffers, where the card has it
    if (wgpuAdapterGetLimits(S.adapter, &most) == WGPUStatus_Success && most.maxStorageBuffersPerShaderStage >= 10 && most.maxComputeInvocationsPerWorkgroup >= 64) {
        ask.maxStorageBuffersPerShaderStage = 10; ask.maxBufferSize = most.maxBufferSize; ask.maxStorageBufferBindingSize = most.maxStorageBufferBindingSize; S.can_trace = 1; S.most = most.maxStorageBufferBindingSize < most.maxBufferSize ? most.maxStorageBufferBindingSize : most.maxBufferSize; dd.requiredLimits = &ask;
    }
#if defined(_WIN32) && defined(AUTO_STAGE_SHARED_DX12)
    WGPUNativeLimits native = WGPU_NATIVE_LIMITS_INIT;
    if (preferred_only && extra.backends == WGPUInstanceBackend_DX12) {
        native.maxNonSamplerBindings = 32768;
        ask.nextInChain = &native.chain;
        dd.requiredLimits = &ask;
    }
#endif
    WGPURequestDeviceCallbackInfo di = WGPU_REQUEST_DEVICE_CALLBACK_INFO_INIT; di.mode = WGPUCallbackMode_AllowSpontaneous; di.callback = got_device;
    wgpuAdapterRequestDevice(S.adapter, &dd, di);
    return S.dev != NULL;
}

static int initialize(uint32_t low) {
#ifdef __linux__
    if (!low && auto_ui_stage_device && auto_ui_stage_device(&S.inst, &S.adapter, &S.dev)) {
        card_name();
        WGPULimits lim = WGPU_LIMITS_INIT;
        if (wgpuDeviceGetLimits(S.dev, &lim) == WGPUStatus_Success &&
            lim.maxStorageBuffersPerShaderStage >= 10 && lim.maxComputeInvocationsPerWorkgroup >= 64) {
            S.can_trace = 1;
            S.most = lim.maxStorageBufferBindingSize < lim.maxBufferSize ? lim.maxStorageBufferBindingSize : lim.maxBufferSize;
        }
    }
#endif
#ifdef _WIN32
    // Try a single backend before paying for full adapter enumeration.
    // Explicit software mode still searches every backend.
    if (low != 2 && !device(low, 1)) {
        if (S.adapter) wgpuAdapterRelease(S.adapter);
        if (S.inst) wgpuInstanceRelease(S.inst);
        S.adapter = NULL; S.inst = NULL; S.can_trace = 0; S.most = 0;
    }
#endif
    if (!S.dev && !device(low, 0)) return 0;
    S.q = wgpuDeviceGetQueue(S.dev);
    if (!build() || atomic_load(&S.broken)) return 0;
    const uint8_t white[4] = {255, 255, 255, 255}, up[4] = {128, 128, 255, 255}; extern int32_t stage_texture(const uint8_t *, size_t, uint32_t, uint32_t, uint32_t);
    if (stage_texture(white, 4, 1, 1, 0) != 0 || stage_texture(up, 4, 1, 1, 0) != 1) return 0;
    return S.slow ? 2 : 1;
}
void stage_card(uint8_t *out, size_t n) { memset(out, 0, n); size_t k = strlen(S.name); memcpy(out, S.name, k < n ? k : n); }

#include "sky.h"
enum DepthUse { NormalDepth, KeepDepth, ReadDepth };
static WGPURenderPassEncoder depth_pass(WGPUCommandEncoder e, WGPUTextureView c, WGPUTextureView resolve, WGPUTextureView z, enum DepthUse depth) {
    WGPURenderPassColorAttachment ca = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT; ca.view = c; ca.resolveTarget = resolve; ca.loadOp = WGPULoadOp_Clear; ca.storeOp = resolve ? WGPUStoreOp_Discard : WGPUStoreOp_Store;
    WGPURenderPassDepthStencilAttachment za = WGPU_RENDER_PASS_DEPTH_STENCIL_ATTACHMENT_INIT; za.view = z; za.depthLoadOp = depth == ReadDepth ? WGPULoadOp_Load : WGPULoadOp_Clear; za.depthStoreOp = c && depth == NormalDepth ? WGPUStoreOp_Discard : WGPUStoreOp_Store; za.depthClearValue = 1;
    WGPURenderPassDescriptor d = WGPU_RENDER_PASS_DESCRIPTOR_INIT; d.colorAttachmentCount = c ? 1 : 0; d.colorAttachments = &ca; if (z) d.depthStencilAttachment = &za;
    return wgpuCommandEncoderBeginRenderPass(e, &d);
}
static WGPURenderPassEncoder pass(WGPUCommandEncoder e, WGPUTextureView c, WGPUTextureView resolve, WGPUTextureView z) {
    return depth_pass(e, c, resolve, z, NormalDepth);
}
static WGPUSubmissionIndex submit(WGPUCommandEncoder e) { WGPUCommandBuffer c = wgpuCommandEncoderFinish(e, NULL); WGPUSubmissionIndex n = wgpuQueueSubmitForIndex(S.q, 1, &c); wgpuCommandBufferRelease(c); wgpuCommandEncoderRelease(e); return n; }
#include "finish.h"
// color: 1 for paint and glow, 0 for roughness and bumps
int32_t stage_texture(const uint8_t *px, size_t n, uint32_t w, uint32_t h, uint32_t color) {
    if (!w || !h || w > 8192 || h > 8192 || n < (size_t)w * h * 4) return -1;
    int32_t id = 0; while (id < TEXTURES && S.tex[id]) id++; if (id == TEXTURES) return -1;
    uint32_t mips = 1; while ((w >> mips) || (h >> mips)) mips++;
    WGPUTextureFormat f = color ? WGPUTextureFormat_RGBA8UnormSrgb : WGPUTextureFormat_RGBA8Unorm;
    WGPUTexture t = texture(w, h, f, WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst | WGPUTextureUsage_CopySrc | WGPUTextureUsage_RenderAttachment, mips, 1); if (!t) return -1;
    write_texture(t, px, w, h, w * 4);
    WGPUCommandEncoder e = wgpuDeviceCreateCommandEncoder(S.dev, NULL);
    WGPUTextureViewDescriptor vd = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT; vd.mipLevelCount = 1; WGPUTextureView last = wgpuTextureCreateView(t, &vd);
    for (uint32_t m = 1; m < mips; m++) {
        vd.baseMipLevel = m; WGPUTextureView to = wgpuTextureCreateView(t, &vd); WGPUBindGroup g = group(S.l_half, (Thing[]){{.t = last}, {.s = S.linear}}, 2, 0);
        WGPURenderPassEncoder p = pass(e, to, NULL, NULL); wgpuRenderPassEncoderSetPipeline(p, S.p[color ? P_HALF : P_HALF_PLAIN]); wgpuRenderPassEncoderSetBindGroup(p, 0, g, 0, NULL); wgpuRenderPassEncoderDraw(p, 3, 1, 0, 0); wgpuRenderPassEncoderEnd(p); wgpuRenderPassEncoderRelease(p);
        wgpuBindGroupRelease(g); wgpuTextureViewRelease(last); last = to;
    }
    wgpuTextureViewRelease(last); submit(e);
    S.tex[id] = t; S.tv[id] = wgpuTextureCreateView(t, NULL); return id;
}
void stage_drop_texture(uint32_t id) { if (id > 1 && id < TEXTURES && S.tex[id]) { wgpuTextureViewRelease(S.tv[id]); wgpuTextureRelease(S.tex[id]); S.tex[id] = NULL; S.tv[id] = NULL; } }
static void ball(const float *at, const uint32_t *named, uint32_t count, float *mid, float *wide) { // round these triangles
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f}; for (uint32_t i = 0; i < count; i++) for (int k = 0; k < 3; k++) { float x = at[named[i] * 3 + k]; lo[k] = fminf(lo[k], x); hi[k] = fmaxf(hi[k], x); }
    for (int k = 0; k < 3; k++) mid[k] = count ? (lo[k] + hi[k]) / 2 : 0;
    *wide = count ? apart(lo, hi) / 2 : 0;
}
int32_t stage_mesh(const float *corners, size_t floats, const uint32_t *order, size_t count) {
    int32_t id = 0; while (id < MESHES && S.mesh[id]) id++;
    if (!S.dev || id == MESHES || !floats || floats % 12 || !count || count % 3) return -1;
    for (size_t i = 0; i < count; i++) if (order[i] >= floats / 12) return -1;
    Mesh *m = calloc(1, sizeof *m); if (!m) return -1;
    m->corners = buffer(floats * 4, WGPUBufferUsage_Vertex | WGPUBufferUsage_CopySrc, corners); m->order = buffer(count * 4, WGPUBufferUsage_Index, order); m->count = (uint32_t)count;
    uint32_t *l = malloc(count * 8); if (l) { for (size_t i = 0; i < count; i += 3) for (int k = 0; k < 3; k++) { l[(i + k) * 2] = order[i + k]; l[(i + k) * 2 + 1] = order[i + (k + 1) % 3]; } m->lines = buffer(count * 8, WGPUBufferUsage_Index, l); free(l); }
    m->points = (uint32_t)(floats / 12); m->born = ++S.born; m->at = malloc((size_t)m->points * 12); m->named = malloc(count * 4); if (!m->at || !m->named) { free(m->at); free(m->named); wgpuBufferRelease(m->corners); wgpuBufferRelease(m->order); if (m->lines) wgpuBufferRelease(m->lines); free(m); return -1; }
    for (uint32_t i = 0; i < m->points; i++) memcpy(m->at + i * 3, corners + i * 12, 12);
    memcpy(m->named, order, count * 4); ball(m->at, m->named, (uint32_t)count, m->mid, &m->wide); S.mesh[id] = m; return id;
}
#include "pieces.h"
// skin: 28 floats as Skin in stage.wgsl, but how far apart its pictures end is in the last of `through` with whether it is thick; maps: base, rough, bump, glow, clear
int32_t stage_part(uint32_t mesh, uint32_t first, uint32_t count, const float *skin, size_t ns, const uint32_t *maps, size_t nm) {
    if (mesh >= MESHES || !S.mesh[mesh] || !S.mesh[mesh]->named || ns != LOOK / 4 + 1 || nm != 5) return 0;
    Mesh *m = S.mesh[mesh]; if ((uint64_t)first + count > m->count) return 0;
    for (int i = 0; i < 5; i++) if (maps[i] >= TEXTURES || !S.tv[maps[i]]) return 0;
    if (m->parts == m->room) { uint32_t more = m->room ? m->room * 2 : 4; Part *q = realloc(m->part, more * sizeof *q); if (!q) return 0; m->part = q; m->room = more; }
    Part *p = &m->part[m->parts++]; // flags: 1 both sides, 2 holes, 4 see-through, 8 throws no shadow, 16 glass, 32 and 64 its pictures end at their edges, 128 thick, 256 metal
    memcpy(p->look, skin, LOOK); memcpy(p->maps, maps, 20); p->first = first; p->count = count;
    p->flags = (skin[11] > 0 ? 1u : 0u) | (skin[9] > 0 ? 2u : 0u) | (skin[9] < 0 ? 4u : 0u) | (skin[15] > 0 && !(skin[20] > 0) ? 0u : 8u) | (skin[20] > 0 ? 16u : 0u) | ((uint32_t)skin[28] & 3) << 5 | (skin[23] > 0 ? 128u : 0u) | (skin[8] > 0.5f ? 256u : 0u);
    ball(m->at, m->named + first, count, p->mid, &p->wide); float full[SKIN / 4] = {0}; memcpy(full, skin, LOOK); memcpy(full + LOOK / 4, p->mid, 12); p->params = buffer(SKIN, WGPUBufferUsage_Uniform, full);
    p->skin = group(S.l_skin, (Thing[]){{.b = p->params}, {.s = S.paint[p->flags >> 5 & 3]}, {.t = S.tv[maps[0]]}, {.t = S.tv[maps[1]]}, {.t = S.tv[maps[2]]}, {.t = S.tv[maps[3]]}, {.t = S.tv[maps[4]]}}, 7, 0);
    return 1;
}
// Positions and normals change together. The order, parts, maps and GPU
// allocation survive. Picking and finished pictures use the same new points.
int32_t stage_pose(uint32_t id, float *corners, size_t size, const float *xyz, size_t n,
                   const float *normals, size_t nn, float *box, size_t len) {
    Mesh *m = id < MESHES ? S.mesh[id] : NULL;
    if (!m || !m->at || !m->named || n != (size_t)m->points*3 || nn != n || size != n*4 || len != 6) return 0;
    for (size_t i = 0; i < n; ++i) if (!isfinite(xyz[i]) || !isfinite(normals[i])) return 0;
    memcpy(box, xyz, 12); memcpy(box+3, xyz, 12);
    for (size_t i = 0; i < n; i += 3) {
        memcpy(corners+4*i, xyz+i, 12);
        memcpy(corners+4*i+3, normals+i, 12);
        for (int j = 0; j < 3; ++j) {
            if (xyz[i+j] < box[j]) box[j] = xyz[i+j];
            if (xyz[i+j] > box[j+3]) box[j+3] = xyz[i+j];
        }
    }
    memcpy(m->at, xyz, n * sizeof(float));
    ball(m->at, m->named, m->count, m->mid, &m->wide);
    for (uint32_t i = 0; i < m->parts; ++i) {
        Part *p = m->part+i;
        ball(m->at, m->named+p->first, p->count, p->mid, &p->wide);
        wgpuQueueWriteBuffer(S.q, p->params, LOOK, p->mid, 12);
    }
    wgpuQueueWriteBuffer(S.q, m->corners, 0, corners, size * sizeof(float));
    free(m->tree); free(m->leafs); m->tree = NULL; m->leafs = NULL;
    m->born = ++S.born; S.posed = 1;
    return 1;
}
void stage_drop_mesh(uint32_t id) {
    if (id >= MESHES || !S.mesh[id]) return; Mesh *m = S.mesh[id];
    for (uint32_t i = 0; i < m->parts; i++) { wgpuBindGroupRelease(m->part[i].skin); wgpuBufferRelease(m->part[i].params); }
    wgpuBufferRelease(m->corners); wgpuBufferRelease(m->order); if (m->lines) wgpuBufferRelease(m->lines); free(m->part); free(m->at); free(m->named); free(m->leafs); free(m->tree); free(m); S.mesh[id] = NULL;
}
static int video_size(uint32_t w, uint32_t h);
static int target(uint32_t w, uint32_t h, int drawn) { // drawn: with four samples and depth, not only the picture itself
    if (!video_size(w,h)) return 0;
    if (S.w != w || S.h != h) { F.reusable = 0; gone(&S.color_t, &S.color); gone(&S.ms_t, &S.ms); gone(&S.z_t, &S.z); gone(&S.pool_t, &S.pool); gone(&S.pool_ms_t, &S.pool_ms); gone(&S.pool_z_t, &S.pool_z); if (S.mask) wgpuBindGroupRelease(S.g_mask); gone(&S.mask_t, &S.mask); gone(&S.mask_ms_t, &S.mask_ms); S.w = w; S.h = h; }
    const WGPUTextureUsage out = WGPUTextureUsage_RenderAttachment; make(&S.color_t, &S.color, w, h, WGPUTextureFormat_RGBA8Unorm, out | WGPUTextureUsage_CopySrc | WGPUTextureUsage_TextureBinding, 1);
    if (drawn) make(&S.z_t, &S.z, w, h, WGPUTextureFormat_Depth32Float, out, 4);
    return S.color && (!drawn || S.z);
}
static int use(WGPURenderPassEncoder p, int *now, int want) {
    if (*now == want) return 1;
    if (!prepare(want)) return 0;
    wgpuRenderPassEncoderSetPipeline(p, *made(want)); *now = want;
    return 1;
}
// What a camera or a lamp can see: its six planes, from the matrix it looks with.
typedef struct { float side[6][4]; const float *items; } Sight;
static Sight sight(const float *m, const float *items) {
    Sight s = {.items = items};
    for (int k = 0; k < 6; k++) { // row 3 with row 0 and row 1, added and taken away; then the near and the far end
        const int row = k / 2; const float with = k & 1 ? -1 : 1; for (int g = 0; g < 4; g++) s.side[k][g] = (k == 4 ? 0 : m[g * 4 + 3]) + with * m[g * 4 + row];
        const float n = sqrtf(s.side[k][0] * s.side[k][0] + s.side[k][1] * s.side[k][1] + s.side[k][2] * s.side[k][2]); if (n > 0) for (int g = 0; g < 4; g++) s.side[k][g] /= n;
    }
    return s;
}
static int in_sight(const Sight *s, const uint32_t *which, size_t i) {
    const Mesh *m = which[i] < MESHES ? S.mesh[which[i]] : NULL; if (!m) return 0;
    const float *a = s->items + i * (ITEM / 4); float q[3], grown = 0;
    for (int g = 0; g < 3; g++) { q[g] = a[g] * m->mid[0] + a[4 + g] * m->mid[1] + a[8 + g] * m->mid[2] + a[12 + g]; grown += a[g] * a[g] + a[4 + g] * a[4 + g] + a[8 + g] * a[8 + g]; } // all three sides: never too small
    const float wide = m->wide * sqrtf(grown) * 1.001f; for (int k = 0; k < 6; k++) if (s->side[k][0] * q[0] + s->side[k][1] * q[1] + s->side[k][2] * q[2] + s->side[k][3] < -wide) return 0;
    return 1;
}
// The next things that are drawn in one go, neighbours with the same mesh: from *i, which moves past what can't be seen. A few unseen ones between them come along. 0 at the end.
static size_t runs(const Sight *s, const uint32_t *which, size_t n, size_t *i) {
    while (*i < n && s && !in_sight(s, which, *i)) ++*i;
    size_t k = *i, last = k; for (; k < n && which[k] == which[*i] && k <= last + 8; k++) if (!s || in_sight(s, which, k)) last = k;
    return *i < n ? last + 1 - *i : 0;
}
static Mesh *hold(WGPURenderPassEncoder p, uint32_t id) {
    Mesh *m = id < MESHES ? S.mesh[id] : NULL; if (!m) return NULL;
    wgpuRenderPassEncoderSetVertexBuffer(p, 0, m->corners, 0, WGPU_WHOLE_SIZE); wgpuRenderPassEncoderSetIndexBuffer(p, m->order, WGPUIndexFormat_Uint32, 0, WGPU_WHOLE_SIZE); return m;
}
static void leave(WGPURenderPassEncoder p) { wgpuRenderPassEncoderEnd(p); wgpuRenderPassEncoderRelease(p); }
static void cast(WGPURenderPassEncoder p, const float *look, const float *items, const uint32_t *which, size_t n, int whole, int shut, int cut_out) { // look: the matrix of the light
    int now = -1; Mesh *m;
    const Sight s = sight(look, items); for (size_t i = 0, r; (r = runs(&s, which, n, &i)); i += r) {
        if (!(m = hold(p, which[i]))) continue;
        for (uint32_t k = 0; k < m->parts; k++) {
            Part *t = &m->part[k]; if (t->flags & 8) continue; int cut = t->flags & 2; if (!use(p, &now, cut ? cut_out : t->flags & 1 ? whole : shut)) return;
            if (cut) { wgpuRenderPassEncoderSetBindGroup(p, 1, S.g_none, 0, NULL); wgpuRenderPassEncoderSetBindGroup(p, 2, t->skin, 0, NULL); }
            wgpuRenderPassEncoderDrawIndexed(p, t->count, (uint32_t)r, t->first, 0, (uint32_t)i);
        }
    }
}
static void plain(void) { if (S.big_t) { wgpuTextureRelease(S.big_t); wgpuTextureRelease(S.small_t); S.big_t = S.small_t = NULL; S.suns = S.lamps = 0; } }
// Every lamp's two shadows, a few at a time so that a slow card is never busy for long, and what the picture needs to read them.
static WGPUBindGroup lamps(const float *view, const float *lamp, uint32_t n, uint32_t suns, const float *places, const uint32_t *which, size_t items) {
    if (S.suns != suns || S.lamps != n) { plain(); S.big_t = stack(BIG, suns, WGPUTextureFormat_Depth16Unorm); S.small_t = stack(SMALL, n * 2, WGPUTextureFormat_Depth16Unorm); S.suns = suns; S.lamps = n; }
    enum { STEP = EYE }; uint8_t *all = calloc(n * 2, STEP); if (!all || !S.big_t || !S.small_t) { free(all); return NULL; }
    for (uint32_t i = 0; i < n * 2; i++) { memcpy(all + i * STEP, view, VIEW); memcpy(all + i * STEP + 192, lamp + (i % n) * (LAMP / 4) + (i < n ? 0 : 16), 64); }
    WGPUBuffer eyes = buffer((uint64_t)n * 2 * STEP, WGPUBufferUsage_Uniform, all), list = buffer((uint64_t)n * LAMP, WGPUBufferUsage_Storage, lamp);
    WGPUCommandEncoder e = NULL;
    for (uint32_t i = 0; i < n * 2; i++) {
        if (!e) e = wgpuDeviceCreateCommandEncoder(S.dev, NULL);
        WGPUTextureView to = i < suns ? sheets(S.big_t, i, 1, 0) : sheets(S.small_t, i, 1, 0);
        WGPUBindGroup g = seen(eyes, (uint64_t)i * STEP, sky_in(view), S.no_cube, S.nothing);
        WGPURenderPassEncoder p = pass(e, NULL, NULL, to); wgpuRenderPassEncoderSetBindGroup(p, 0, g, 0, NULL); cast(p, (float *)(all + i * STEP) + 48, places, which, items, P_FINE_CAST, P_FINE_FRONT, P_FINE_CUT); leave(p);
        wgpuBindGroupRelease(g); wgpuTextureViewRelease(to);
        if (i % 8 == 7 || i + 1 == n * 2) { submit(e); e = NULL; }
    }
    free(all);
    WGPUTextureView big = sheets(S.big_t, 0, suns, 1), little = sheets(S.small_t, 0, n * 2, 1);
    WGPUBindGroup g = group(S.l_fine, (Thing[]){{.s = S.cmp}, {.t = big}, {.t = little}, {.b = list}, {.t = S.lamp}}, 5, 2);
    wgpuTextureViewRelease(big); wgpuTextureViewRelease(little); wgpuBufferRelease(eyes); wgpuBufferRelease(list); return g;
}
// The shadow maps of the lamps: one along the way of a cone, six round a lamp without one. As lamp_seen in stage.wgsl reads them.
static void aims(const float *view, const float *places, const uint32_t *which, size_t items) {
    const float *bulb = view + 144; uint32_t need = 0; uint8_t *all = calloc(SHEETS, EYE); if (!all) return;
    for (int i = 0; i < (int)view[143]; i++) {
        const float *l = bulb + i * 16; const uint32_t first = (uint32_t)l[13]; if (l[13] < 0) continue; const int cone = l[11] > -1; const float c = fmaxf(l[11], 0.17f), k = cone ? 0.97f * c / sqrtf(fmaxf(1 - c * c, 0.0001f)) : 0.98f, far = l[3] / (l[3] - 0.05f);
        for (uint32_t j = 0; j < (cone ? 1u : 6u) && first + j < SHEETS; j++) {
            float f[3] = {0}, s[3], u[3]; if (cone) memcpy(f, l + 8, 12); else f[j / 2] = j & 1 ? -1 : 1; const int tall = fabsf(f[1]) > 0.9f; // s = f x up, u = s x f
            if (tall) { s[0] = f[1]; s[1] = -f[0]; s[2] = 0; } else { s[0] = -f[2]; s[1] = 0; s[2] = f[0]; }
            const float n = sqrtf(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]); for (int g = 0; g < 3; g++) s[g] /= n;
            u[0] = s[1] * f[2] - s[2] * f[1]; u[1] = s[2] * f[0] - s[0] * f[2]; u[2] = s[0] * f[1] - s[1] * f[0]; float *m = (float *)(all + (first + j) * EYE); memcpy(m, view, VIEW); m += 48; float at[3] = {0};
            for (int g = 0; g < 3; g++) { m[g * 4] = s[g] * k; m[g * 4 + 1] = u[g] * k; m[g * 4 + 2] = f[g] * far; m[g * 4 + 3] = f[g]; at[0] -= s[g] * l[g]; at[1] -= u[g] * l[g]; at[2] -= f[g] * l[g]; }
            m[12] = at[0] * k; m[13] = at[1] * k; m[14] = (at[2] - 0.05f) * far; m[15] = at[2]; if (first + j + 1 > need) need = first + j + 1;
        }
    }
    if (!need) { free(all); if (S.sheets != 1) sheets_for(1); return; }
    if (need != S.sheets) sheets_for(need); WGPUBuffer eyes = buffer((uint64_t)need * EYE, WGPUBufferUsage_Uniform, all); WGPUCommandEncoder e = wgpuDeviceCreateCommandEncoder(S.dev, NULL);
    for (uint32_t i = 0; i < need; i++) {
        WGPUTextureView to = sheets(S.lamp_t, i, 1, 0); WGPUBindGroup g = seen(eyes, (uint64_t)i * EYE, sky_in(view), S.no_cube, S.nothing); WGPURenderPassEncoder p = pass(e, NULL, NULL, to);
        wgpuRenderPassEncoderSetBindGroup(p, 0, g, 0, NULL); cast(p, (float *)(all + i * EYE) + 48, places, which, items, P_CAST, P_CAST, P_CUT); leave(p); wgpuBindGroupRelease(g); wgpuTextureViewRelease(to);
    }
    submit(e); wgpuBufferRelease(eyes); free(all);
}
// Which ways to the sky are free: as openness in stage.wgsl reads them.
static void skies(const float *view, const float *places, const uint32_t *which, size_t items) {
    if (S.ways != WAYS) { ways_for(WAYS); sheets_for(S.sheets); }
    uint8_t *all = calloc(WAYS, EYE); if (!all) return; const float c[3] = {view[84], view[130], view[85]}, r = view[86];
    for (int i = 0; i < WAYS; i++) {
        const float y = ((float)i + 0.5f) / WAYS, a = (float)i * 2.3999632f + view[142] * 1.9416f, q = sqrtf(1 - y * y), f[3] = {cosf(a) * q, y, sinf(a) * q}, n = sqrtf(f[0] * f[0] + f[2] * f[2]), s[3] = {-f[2] / n, 0, f[0] / n};
        const float u[3] = {s[1] * f[2] - s[2] * f[1], s[2] * f[0] - s[0] * f[2], s[0] * f[1] - s[1] * f[0]}; float *m = (float *)(all + i * EYE); memcpy(m, view, VIEW); m += 48; float at[3] = {0};
        for (int g = 0; g < 3; g++) { m[g * 4] = s[g] / r; m[g * 4 + 1] = u[g] / r; m[g * 4 + 2] = -0.5f * f[g] / r; m[g * 4 + 3] = 0; at[0] -= s[g] * c[g] / r; at[1] -= u[g] * c[g] / r; at[2] += 0.5f * f[g] * c[g] / r; }
        m[12] = at[0]; m[13] = at[1]; m[14] = at[2] + 0.5f; m[15] = 1;
    }
    WGPUBuffer eyes = buffer(WAYS * EYE, WGPUBufferUsage_Uniform, all); WGPUCommandEncoder e = wgpuDeviceCreateCommandEncoder(S.dev, NULL);
    for (uint32_t i = 0; i < WAYS; i++) {
        WGPUTextureView to = sheets(S.way_t, i, 1, 0); WGPUBindGroup g = seen(eyes, (uint64_t)i * EYE, sky_in(view), S.no_cube, S.nothing); WGPURenderPassEncoder p = pass(e, NULL, NULL, to);
        wgpuRenderPassEncoderSetBindGroup(p, 0, g, 0, NULL); cast(p, (float *)(all + i * EYE) + 48, places, which, items, P_FINE_CAST, P_FINE_CAST, P_FINE_CUT); leave(p); wgpuBindGroupRelease(g); wgpuTextureViewRelease(to);
    }
    submit(e); wgpuBufferRelease(eyes); free(all);
}
// Effects: corners of nine numbers, and batches of four: first, count, paint, 1 round and 2 adds.
typedef struct { const uint32_t *batch; size_t n; } Sparks;
static int sparks_in(Sparks *s, const float *corners, size_t floats, const uint32_t *batch, size_t nb) { // 0 when they make no sense
    s->batch = batch; s->n = nb / 4; const uint64_t all = floats / (SPARK / 4); if (floats % (SPARK / 4) || nb % 4) return 0;
    for (size_t i = 0; i < nb; i += 4) if ((uint64_t)batch[i] + batch[i + 1] > all || batch[i + 1] % 3 || batch[i + 2] >= TEXTURES || !S.tv[batch[i + 2]]) return 0;
    if (!all) s->n = 0; if (!s->n) return 1;
    if (floats * 4 > S.spark_cap) { if (S.sparks) wgpuBufferRelease(S.sparks); S.spark_cap = floats * 8; S.sparks = buffer(S.spark_cap, WGPUBufferUsage_Vertex, NULL); }
    wgpuQueueWriteBuffer(S.q, S.sparks, 0, corners, floats * 4); return 1;
}
static void sparks(WGPURenderPassEncoder p, Sparks s) {
    int now = -1; if (!s.n) return; wgpuRenderPassEncoderSetVertexBuffer(p, 0, S.sparks, 0, WGPU_WHOLE_SIZE);
    for (const uint32_t *b = s.batch, *end = b + s.n * 4; b < end; b += 4) {
        if (!b[1]) continue; if (!use(p, &now, P_SPARK + (b[3] & 1) * 2 + (b[3] >> 1 & 1))) return;
        WGPUBindGroup g = group(S.l_half, (Thing[]){{.t = S.tv[b[2]]}, {.s = S.paint[3]}}, 2, 0); wgpuRenderPassEncoderSetBindGroup(p, 1, g, 0, NULL); wgpuBindGroupRelease(g);
        wgpuRenderPassEncoderDraw(p, b[1], 1, b[0], 0);
    }
}
typedef struct { float far; uint32_t item, part; } Far; // see-through things, the farthest first
static int farther(const void *a, const void *b) { const float x = ((const Far *)a)->far, y = ((const Far *)b)->far; return x < y ? 1 : x > y ? -1 : 0; }
typedef struct { const float *view, *items; const uint32_t *which; size_t n; uint32_t what; int fine, pool; WGPUBindGroup lit, mirror; } Scene;
static void see_through(WGPURenderPassEncoder p, Scene s, Far *all, size_t n, int *now) {
    for (size_t i = 0; i < n; i++) {
        Mesh *m = hold(p, s.which[all[i].item]); Part *t = &m->part[all[i].part]; wgpuRenderPassEncoderSetBindGroup(p, 2, t->skin, 0, NULL);
        for (int in = t->flags & 1 || (t->flags & 144) == 144; in >= 0; in--) for (int k = 0; k < (t->flags & 16 && (!in || t->flags & 1) ? 2 : 1); k++) {
            const int glass = t->flags & 16; if (!use(p, now, glass ? (k ? (s.fine ? P_FINE_GLASS : P_GLASS) : P_TINT) + in : in ? (s.fine ? P_FINE_CLEAR_IN : P_CLEAR_IN) : s.fine ? P_FINE_CLEAR : P_CLEAR)) return;
            wgpuRenderPassEncoderSetBindGroup(p, 1, glass && !k ? S.g_none : s.lit, 0, NULL); wgpuRenderPassEncoderDrawIndexed(p, t->count, 1, t->first, 0, all[i].item);
        }
    }
}
static void scene(WGPURenderPassEncoder p, WGPUBindGroup eye, Scene s) {
    Mesh *m; int now = -1; const uint32_t *which = s.which, what = s.what; const size_t n = s.n; const int fine = s.fine, crisp = (what & 16) != 0; wgpuRenderPassEncoderSetBindGroup(p, 0, eye, 0, NULL); const Sight from = sight(s.view, s.items);
    // View.back 4 and 5 need the painted or photographic sky. View.pool.w counts lamps.
    const int body = fine ? P_FINE : (crisp || s.view[143] > 0) ? P_BODY : P_STUDIO; // each is followed by its two-sided variant
    if (!use(p, &now, s.view[107] >= 4 ? P_SKY : P_BACK)) return;
    wgpuRenderPassEncoderDraw(p, 3, 1, 0, 0); wgpuRenderPassEncoderSetBindGroup(p, 1, s.lit, 0, NULL); size_t clear = 0;
    if (n > 8 && !(what & 4) && s.pool >= 0) for (size_t i = 0, r; (r = runs(&from, which, n, &i)); i += r) { // many things: how near everything is comes first, so what is covered is never lit
        if (!(m = hold(p, which[i]))) continue;
        for (uint32_t k = 0; k < m->parts; k++) { Part *t = &m->part[k]; if (t->flags & 22) continue; if (!use(p, &now, t->flags & 1 ? P_FIRST_BOTH : P_FIRST)) return; wgpuRenderPassEncoderDrawIndexed(p, t->count, (uint32_t)r, t->first, 0, (uint32_t)i); }
    }
    for (int round = 0; round < 2; round++) { // solid, then the ground and mesh lines
        if (round == 1) {
            if (what & 2) { if (!use(p, &now, P_GRID)) return; wgpuRenderPassEncoderDraw(p, 6, 1, 6, 0); }
            if (!(what & 8) && (fine || !crisp)) { if (!use(p, &now, fine ? P_FINE_FLOOR : P_FLOOR)) return; wgpuRenderPassEncoderDraw(p, 6, 1, 0, 0); }
            if (!(what & 4)) continue;
        }
        for (size_t i = 0, r; (r = runs(&from, which, n, &i)); i += r) {
            if (!(m = hold(p, which[i]))) continue;
            if (round == 1) { if (!use(p, &now, P_LINE)) return; wgpuRenderPassEncoderSetIndexBuffer(p, m->lines, WGPUIndexFormat_Uint32, 0, WGPU_WHOLE_SIZE); wgpuRenderPassEncoderDrawIndexed(p, m->count * 2, (uint32_t)r, 0, 0, (uint32_t)i); continue; }
            for (uint32_t k = 0; k < m->parts; k++) {
                Part *t = &m->part[k]; if (!(what & 4) && t->flags & 4) continue;
                if (!use(p, &now, what & 4 ? P_FILL : body + (t->flags & 1))) return;
                wgpuRenderPassEncoderSetBindGroup(p, 2, t->skin, 0, NULL); wgpuRenderPassEncoderDrawIndexed(p, t->count, (uint32_t)r, t->first, 0, (uint32_t)i);
            }
        }
    }
    if (what & 4) return; for (size_t i = 0; i < n; i++) if (in_sight(&from, which, i)) for (uint32_t k = 0; k < S.mesh[which[i]]->parts; k++) clear += (S.mesh[which[i]]->part[k].flags & 20) != 0;
    if (!clear && s.pool <= 0) return;
    Far *all = malloc((clear + 1) * sizeof *all); if (!all) return; size_t low = 0, high = clear; const float *e = s.view + 64; const float level = s.view[140];
    for (size_t i = 0; i < n && clear; i++) { // what is on the far side of the water comes before it
        if (!in_sight(&from, which, i)) continue; m = S.mesh[which[i]]; const float *a = s.items + i * (ITEM / 4);
        for (uint32_t k = 0; k < m->parts; k++) {
            Part *t = &m->part[k]; if (!(t->flags & 20)) continue; float q[3], d = 0; for (int g = 0; g < 3; g++) { q[g] = a[g] * t->mid[0] + a[4 + g] * t->mid[1] + a[8 + g] * t->mid[2] + a[12 + g]; d += (q[g] - e[g]) * (q[g] - e[g]); }
            all[s.pool > 0 && (q[1] < level) == (e[1] >= level) ? low++ : --high] = (Far){d, (uint32_t)i, k};
        }
    }
    qsort(all, low, sizeof *all, farther); qsort(all + high, clear - high, sizeof *all, farther); see_through(p, s, all, low, &now);
    if (s.pool > 0 && use(p, &now, P_POOL)) { wgpuRenderPassEncoderSetBindGroup(p, 1, s.mirror, 0, NULL); wgpuRenderPassEncoderDraw(p, 6, 1, 0, 0); }
    see_through(p, s, all + high, clear - high, &now); free(all);
}
// What water mirrors: the scene as the eye would see it from below, half as large, with left and right exchanged so that what faces the eye still does.
static void mirrored(WGPUCommandEncoder e, Scene s, uint32_t w, uint32_t h) {
    w = w > 1 ? w / 2 : 1; h = h > 1 ? h / 2 : 1; float v[VIEW / 4]; memcpy(v, s.view, VIEW); const float level = v[140];
    if (S.pool_lit != S.light) { gone(&S.pool_t, &S.pool); gone(&S.pool_ms_t, &S.pool_ms); S.pool_lit = S.light; } const WGPUTextureFormat f = S.light ? WGPUTextureFormat_RGBA16Float : WGPUTextureFormat_RGBA8Unorm; const WGPUTextureUsage out = WGPUTextureUsage_RenderAttachment;
    make(&S.pool_t, &S.pool, w, h, f, out | WGPUTextureUsage_TextureBinding, 1); make(&S.pool_ms_t, &S.pool_ms, w, h, f, out, 4); make(&S.pool_z_t, &S.pool_z, w, h, WGPUTextureFormat_Depth32Float, out, 4);
    for (int k = 0; k < 4; k++) { v[12 + k] += 2 * level * v[4 + k]; v[4 + k] = -v[4 + k]; } // y becomes 2 * level - y before the eye sees it
    for (int k = 0; k < 4; k++) { v[k * 4] = -v[k * 4]; v[16 + k] = -v[16 + k]; } // and x of the picture turns round
    for (int k = 0; k < 4; k++) v[16 + k * 4 + 1] = 2 * level * v[16 + k * 4 + 3] - v[16 + k * 4 + 1];
    v[65] = 2 * level - v[65]; v[101] = -v[101]; v[88] = (float)w; v[89] = (float)h; v[379] = 1;
    wgpuQueueWriteBuffer(S.q, S.pool_view, 0, v, VIEW); WGPUBindGroup g = seen(S.pool_view, 0, sky_in(s.view), around(s.view), filled(s.view)); s.view = v; s.pool = -1;
    WGPURenderPassEncoder p = pass(e, S.pool_ms, S.pool, S.pool_z); scene(p, g, s); leave(p); wgpuBindGroupRelease(g);
}
// The six sides of a cube with left and right exchanged, as views from `at`, `side` dots wide.
static void six(uint8_t *all, const float *view, const float *at, float near, float far, float side) {
    static const float way[6][3] = {{-1, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}}, up[6][3] = {{0, 1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}, {0, 1, 0}, {0, 1, 0}}; const float k = far / (far - near);
    for (int i = 0; i < 6; i++) {
        const float *f = way[i], *u = up[i], r[3] = {f[1] * u[2] - f[2] * u[1], f[2] * u[0] - f[0] * u[2], f[0] * u[1] - f[1] * u[0]}; float *v = (float *)(all + (size_t)i * EYE), o[3] = {0}; memcpy(v, view, VIEW);
        for (int g = 0; g < 3; g++) { v[g * 4] = r[g]; v[g * 4 + 1] = u[g]; v[g * 4 + 2] = f[g] * k; v[g * 4 + 3] = f[g]; o[0] -= r[g] * at[g]; o[1] -= u[g] * at[g]; o[2] -= f[g] * at[g]; v[16 + g] = r[g]; v[20 + g] = u[g]; v[24 + g] = 0; v[28 + g] = at[g] + f[g]; v[64 + g] = at[g]; v[100 + g] = f[g]; }
        v[12] = o[0]; v[13] = o[1]; v[14] = (o[2] - near) * k; v[15] = o[2]; v[19] = v[23] = v[27] = 0; v[31] = 1; v[88] = v[89] = side; v[103] = 0; v[107] = 6; v[115] = 0; v[379] = 0; v[PROBE + 3] = 0; // no fog, no mirror in the mirror, and the light itself behind everything
    }
}
// How much of the lamps' light walls and ground give back: a few of the lamps look around, the others use what the nearest of these saw.
static void fills(WGPUCommandEncoder e, float *view, const float *items, const uint32_t *which, size_t n, int parts) {
    const int many = (int)view[143]; int from[FILLS], got = 0; if (!many) return; const WGPUTextureUsage out = WGPUTextureUsage_RenderAttachment;
    if (!F.pale) {
        F.pale_t = cube(PALE, 1, out | WGPUTextureUsage_TextureBinding); F.pale = cube_view(F.pale_t, 0, 1); make(&F.pale_z_t, &F.pale_z, PALE, PALE, WGPUTextureFormat_Depth32Float, out, 1);
        for (uint32_t k = 0; k < 6; k++) F.pale_side[k] = one_side(F.pale_t, 0, k);
        F.fill_t = texture(FILLS, 1, WGPUTextureFormat_RGBA16Float, out | WGPUTextureUsage_TextureBinding, 1, 1); F.fill = wgpuTextureCreateView(F.fill_t, NULL);
    }
    while (got < FILLS && got < many) { // the brightest, then always the one farthest from those taken
        int best = 0; float most = -1; for (int i = 0; i < many; i++) { const float *l = view + 144 + i * 16; float d = l[4] + l[5] + l[6]; if (got) { d = 1e30f; for (int k = 0; k < got; k++) d = fminf(d, apart(l, view + 144 + from[k] * 16)); } if (d > most) { most = d; best = i; } } from[got++] = best;
    }
    for (int i = 0; i < many; i++) { int best = 0; float *l = view + 144 + i * 16; for (int k = 1; k < got; k++) if (apart(l, view + 144 + from[k] * 16) < apart(l, view + 144 + from[best] * 16)) best = k; l[14] = (float)best + 1; }
    if (!e) return; if (got != F.got || memcmp(from, F.from, (size_t)got * sizeof *from)) parts = 3; F.got = got; memcpy(F.from, from, (size_t)got * sizeof *from);
    uint8_t *all = calloc((size_t)got * 6, EYE); if (!all) return;
    for (int i = 0; i < got; i++) { const float *l = view + 144 + from[i] * 16; six(all + (size_t)i * 6 * EYE, view, l, 0.03f, fmaxf(l[3], 0.1f), PALE); for (int k = 0; k < 6; k++) ((float *)(all + (size_t)(i * 6 + k) * EYE))[PROBE] = l[3], memcpy((float *)(all + (size_t)(i * 6 + k) * EYE) + PROBE + 1, l + 4, 12); }
    WGPUBuffer eyes = buffer((uint64_t)got * 6 * EYE, WGPUBufferUsage_Uniform, all); const Sky *sky = sky_in(view);
    for (int i = 0; i < got * 6; i++) if (parts >> (i / 6 & 1) & 1) {
        WGPUBindGroup g = seen(eyes, (uint64_t)i * EYE, sky, S.no_cube, S.nothing); const float reach = view[144 + from[i / 6] * 16 + 3];
        WGPURenderPassColorAttachment ca = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT; ca.view = F.pale_side[i % 6]; ca.loadOp = WGPULoadOp_Clear; ca.storeOp = WGPUStoreOp_Store; ca.clearValue.a = fmin(reach * reach, 2000);
        WGPURenderPassDepthStencilAttachment za = WGPU_RENDER_PASS_DEPTH_STENCIL_ATTACHMENT_INIT; za.view = F.pale_z; za.depthLoadOp = WGPULoadOp_Clear; za.depthStoreOp = WGPUStoreOp_Discard; za.depthClearValue = 1;
        WGPURenderPassDescriptor d = WGPU_RENDER_PASS_DESCRIPTOR_INIT; d.colorAttachmentCount = 1; d.colorAttachments = &ca; d.depthStencilAttachment = &za; WGPURenderPassEncoder p = wgpuCommandEncoderBeginRenderPass(e, &d); Mesh *m;
        wgpuRenderPassEncoderSetPipeline(p, S.p[P_PALE]); wgpuRenderPassEncoderSetBindGroup(p, 0, g, 0, NULL); wgpuRenderPassEncoderSetBindGroup(p, 1, S.g_none, 0, NULL);
        const Sight s = sight((float *)(all + (size_t)i * EYE), items); for (size_t j = 0, r; (r = runs(&s, which, n, &j)); j += r) { if (!(m = hold(p, which[j]))) continue; for (uint32_t k = 0; k < m->parts; k++) { Part *t = &m->part[k]; if (t->flags & 20) continue; wgpuRenderPassEncoderSetBindGroup(p, 2, t->skin, 0, NULL); wgpuRenderPassEncoderDrawIndexed(p, t->count, (uint32_t)r, t->first, 0, (uint32_t)j); } }
        leave(p);
        if (i % 6 == 5) { // its one dot of F.fill
            ca.view = F.fill; ca.loadOp = WGPULoadOp_Load; d.depthStencilAttachment = NULL; p = wgpuCommandEncoderBeginRenderPass(e, &d); WGPUBindGroup f = group(F.l_cube, (Thing[]){{.t = F.pale}}, 1, 0);
            wgpuRenderPassEncoderSetScissorRect(p, (uint32_t)i / 6, 0, 1, 1); wgpuRenderPassEncoderSetPipeline(p, F.gather); wgpuRenderPassEncoderSetBindGroup(p, 0, g, 0, NULL); wgpuRenderPassEncoderSetBindGroup(p, 1, f, 0, NULL); wgpuRenderPassEncoderDraw(p, 3, 1, 0, 0); leave(p); wgpuBindGroupRelease(f);
        }
        wgpuBindGroupRelease(g);
    }
    wgpuBufferRelease(eyes); free(all);
}
static void cube_ready(void) {
    const WGPUTextureUsage out = WGPUTextureUsage_RenderAttachment;
    if (!F.cube) {
        for (int c = 0; c < 2; c++) {
            const WGPUTexture t = cube(SIDE, STEPS, out | WGPUTextureUsage_TextureBinding); if (c) { F.cube_t = t; F.cube = cube_view(t, 0, STEPS); } else { F.raw_t = t; F.raw = cube_view(t, 0, STEPS); }
            for (uint32_t i = 0; i < STEPS; i++) { if (!c) F.step[i] = cube_view(t, i, 1); for (uint32_t k = 0; k < 6; k++) F.side[c][i][k] = one_side(t, i, k); }
        }
        make(&F.cube_ms_t, &F.cube_ms, SIDE, SIDE, WGPUTextureFormat_RGBA16Float, out, 4); make(&F.cube_z_t, &F.cube_z, SIDE, SIDE, WGPUTextureFormat_Depth32Float, out, 4);
    }
}
// What metal mirrors, from the place spot found: six pictures, each side of a cube with left and right exchanged, then its softer copies.
static void look_around(WGPUCommandEncoder e, Scene s, int without, float near, int parts) {
    uint8_t *all = calloc(6, EYE); uint32_t *rest = malloc((s.n + 1) * 4); if (!all || !rest) { free(all); free(rest); return; }
    memcpy(rest, s.which, s.n * 4); if (without < (int)s.n) rest[without] = MESHES; s.which = rest; s.pool = -1; s.what &= ~6u; six(all, s.view, F.at, near, s.view[86] * 8 + near, SIDE);
    WGPUBuffer eyes = buffer(6 * EYE, WGPUBufferUsage_Uniform, all); const Sky *sky = sky_in(s.view);
    for (uint32_t i = 0; i < 6; i++) if (parts >> (i & 1) & 1) { WGPUBindGroup g = seen(eyes, (uint64_t)i * EYE, sky, S.no_cube, filled(s.view)); s.view = (float *)(all + i * EYE); WGPURenderPassEncoder p = pass(e, F.cube_ms, F.side[0][0][i], F.cube_z); scene(p, g, s); leave(p); wgpuBindGroupRelease(g); }
    WGPUBindGroup g = seen(eyes, 0, sky, S.no_cube, S.nothing);
    for (uint32_t i = 1; i < STEPS; i++) sides(e, F.halve, g, F.step[i - 1], F.side[0][i], i, 3);
    for (uint32_t i = 0; i < STEPS; i++) sides(e, F.soften, g, F.raw, F.side[1][i], i, F.moved ? parts : 3); // the last picture of a move makes all of them
    wgpuBindGroupRelease(g);
    free(all); free(rest); wgpuBufferRelease(eyes);
}
#include "video.h"
static uint32_t most(void) { return video.bytes > 8 << 20 ? 10 : video.bytes ? SLOTS : RING; } // a film keeps the card busy, a window keeps close to the hand
static int video_size(uint32_t w, uint32_t h) { return !video.bytes || (video.w == w && video.h == h); }
static int hand_over(Slot *s, WGPUCommandEncoder e, uint32_t w, uint32_t h) {
    uint32_t row = (w * 4 + 255) & ~255u;
    size_t bytes = video.bytes ? video.bytes : (size_t)row*h;
    if (!s->buf || s->bytes != bytes) {
        if (s->buf) wgpuBufferRelease(s->buf);
        s->buf = buffer(bytes,WGPUBufferUsage_MapRead,NULL);
        if (!s->buf) { wgpuCommandEncoderRelease(e); return 0; }
    }
    s->bytes = bytes; s->w = w; s->h = h;
    if (video.bytes) {
        convert_video(e,s->buf);
    } else {
        WGPUTexelCopyTextureInfo from = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT; from.texture = S.color_t;
        WGPUTexelCopyBufferInfo to = WGPU_TEXEL_COPY_BUFFER_INFO_INIT;
        to.buffer = s->buf; to.layout.bytesPerRow = row; to.layout.rowsPerImage = h;
        WGPUExtent3D ex = {w, h, 1};
        wgpuCommandEncoderCopyTextureToBuffer(e, &from, &to, &ex);
    }
    s->sent = submit(e); atomic_store(&s->state, 1); WGPUBufferMapCallbackInfo mi = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT; mi.mode = WGPUCallbackMode_AllowSpontaneous; mi.callback = mapped; mi.userdata1 = s;
    wgpuBufferMapAsync(s->buf, WGPUMapMode_Read, 0, bytes, mi); S.next++; return atomic_load(&S.broken) ? 0 : 1;
}
int32_t stage_paint(uint32_t w, uint32_t h, StagePaint paint, void *context) {
    if (!S.dev || atomic_load(&S.broken) || !paint || !w || !h || w>8192 || h>8192) return 0;
    if (S.next-S.taken >= most()) return -1;
    if (!target(w,h,0)) return 0;
    WGPUCommandEncoder e = wgpuDeviceCreateCommandEncoder(S.dev,NULL);
    if (!e) return 0;
    if (!paint(S.dev,S.q,e,S.color,w,h,context)) { wgpuCommandEncoderRelease(e); return 0; }
    return hand_over(&S.ring[S.next % SLOTS],e,w,h);
}
static void trace_free(void);
static void room_for(size_t items) { if (items > S.item_cap || !S.items) { if (S.items) wgpuBufferRelease(S.items); S.item_cap = items < 64 ? 64 : (uint32_t)items * 2; S.items = buffer((uint64_t)S.item_cap * ITEM, WGPUBufferUsage_Storage, NULL); S.sky = NULL; } }
static WGPUBindGroup eye_for(const float *view) { // what S.view shows
    const Sky *sky = sky_in(view); WGPUTextureView c = around(view), f = filled(view); if (S.sky != sky || S.seen != c || S.fill != f || !S.g_view) { if (S.g_view) wgpuBindGroupRelease(S.g_view); S.g_view = seen(S.view, 0, sky, c, f); S.sky = sky; S.seen = c; S.fill = f; } return S.g_view;
}
// Which halves of what metal mirrors, and of the lamps that look around, are seen anew: 1, 2 or 3 for both. While something
// moves, one half each time. The next picture without a move makes up for the other.
static int due(const float *view, uint32_t w, uint32_t h, size_t n, uint32_t what) {
    const float now[7] = {view[84], view[130], view[85], view[86], (float)w, (float)h, (float)n}; const int same = !memcmp(now, F.last, sizeof now); memcpy(F.last, now, sizeof now); int parts;
    if (what & 1) { parts = F.moved && same && !(what & 32) ? 1 << (F.turn++ & 1) : 3; F.owed = 3 & ~parts; } else { parts = same ? F.owed : 0; F.owed = 0; }
    F.moved = (what & 33) == 1; return parts;
}
// Only the work contributes to this key. Handles and outlines may change freely.
static uint64_t work_key(const float *items, const uint32_t *which, size_t n, uint32_t what) {
    uint64_t key = (what & 30) + n * 32;
    for (size_t i = 0; i < n; i++) {
        const Mesh *m = which[i] < MESHES ? S.mesh[which[i]] : NULL;
        key = (key ^ (m ? m->born : 0)) * 1099511628211ull;
        key = (key ^ (m ? m->parts : 0)) * 1099511628211ull;
    }
    const uint8_t *bytes = (const uint8_t *)items;
    for (size_t i = 0; i < n * ITEM; i += 8) {
        uint64_t value; memcpy(&value, bytes+i, 8);
        key = (key ^ value) * 1099511628211ull;
    }
    return key;
}
// lamp: nothing, or the lights of a fine picture, 44 floats each as Lamp in stage.wgsl, the suns first.
// what: 1 shadows changed, 2 grid, 4 mesh lines, 8 no shadow on the ground, 16 crisp shadows, 32 a picture to keep, 64 the same picture again, as step view[142] of settling, 128 marks only.
// The items come in three groups: the work, then outlines, then handles. Neighbours with the same mesh are drawn in one go.
int32_t stage_draw(const float *told, size_t nv, const float *items, size_t ni, const uint32_t *which, size_t all, uint32_t picked, uint32_t over, uint32_t w, uint32_t h, uint32_t what, const float *lamp, size_t nl, uint32_t suns, const float *corners, size_t nc, const uint32_t *batch, size_t nb) {
    if (!S.dev || atomic_load(&S.broken) || nv * 4 != VIEW || ni != all * (ITEM / 4) || (uint64_t)picked + over > all || !w || !h || w > 8192 || h > 8192 || nl % (LAMP / 4) || nl / (LAMP / 4) > 128 || (nl && (!suns || suns > nl / (LAMP / 4))) || !target(w, h, 1)) return 0;
    if (S.next-S.taken >= most()) return -1;
    Slot *s = &S.ring[S.next % SLOTS];
    float view[VIEW / 4]; memcpy(view, told, VIEW); int shades = what & 1; Sparks fx; if (!sparks_in(&fx, corners, nc, batch, nb)) return 0;
    size_t n = all - picked - over; const int crisp = (what & 16) != 0, step = what & 64 ? (int)view[142] : 0;
    const int marks = (what & 128) != 0;
    if (S.posed && !marks) {
        if (step) return 0;
        shades = 1; what |= 1; S.posed = 0;
    }
    if (marks && (!F.reusable || F.rested < 0 || step || nl || nc || nb || !crisp ||
        F.w != w || F.h != h || memcmp(F.original, told, VIEW) ||
        F.scene_key != work_key(items, which, n, what))) return 0;
    if (step && (step != F.rested + 1 || !crisp || nl || what & 1 || S.slow || F.w != w || F.h != h || !rest(step))) return 0;
    if (!marks && !step && F.stirred && crisp && !nl) { shades = 1; F.stirred = 0; } if (step) shades = F.stirred = 1;
    if (picked && (!prepare(P_MASK) || !prepare(P_OUTLINE))) return 0;
    room_for(all); const int fine = nl > 0, light = crisp && !fine; int without = -1; float near = 0;
    int parts = marks ? 0 : light ? due(view, w, h, n, what) : (F.moved = 0);
    if (light) {
        if (!finish_for(w, h)) return 0; if (view[143] > 0 && !prepare(P_PALE)) return 0;
        make(&F.ms_t, &F.ms, w, h, WGPUTextureFormat_RGBA16Float, WGPUTextureUsage_RenderAttachment, 4);
        if (parts) { float was[4]; memcpy(was, F.at, 16); without = S.slow ? (F.at[3] = 0, -1) : spot(view, items, which, n, &near); if (memcmp(was, F.at, 16)) { parts = 3; F.owed = 0; } }
        if (without >= 0) cube_ready();
        memcpy(view + PROBE, F.at, 16); fills(NULL, view, items, which, n, 0); // which lamp uses what
    }
    if (!light || over || (what & 2)) make(&S.ms_t, &S.ms, w, h, WGPUTextureFormat_RGBA8Unorm, WGPUTextureUsage_RenderAttachment, 4);
    if (crisp && !S.crisp) { // the sun's shadow of a scene
        S.crisp_t = texture(CRISP, CRISP, WGPUTextureFormat_Depth32Float, WGPUTextureUsage_TextureBinding | WGPUTextureUsage_RenderAttachment, 1, 1); S.crisp = wgpuTextureCreateView(S.crisp_t, NULL);
        sheets_for(S.sheets);
    }
    wgpuQueueWriteBuffer(S.q, S.view, 0, view, VIEW); if (all) wgpuQueueWriteBuffer(S.q, S.items, 0, items, ni * 4);
    if (what & 1) aims(view, items, which, n); if (shades && crisp && !S.slow) skies(view, items, which, n); // before what reads them
    WGPUBindGroup lit = NULL; if (fine) { if (!(lit = lamps(view, lamp, (uint32_t)(nl / (LAMP / 4)), suns, items, which, n))) return 0; } else { plain(); trace_free(); }
    WGPUCommandEncoder e = wgpuDeviceCreateCommandEncoder(S.dev, NULL); int now = -1; WGPURenderPassEncoder p; Mesh *m;
    if (shades && !fine) {
        p = pass(e, NULL, NULL, crisp ? S.crisp : S.depth); wgpuRenderPassEncoderSetBindGroup(p, 0, eye_for(view), 0, NULL);
        if (!(what & 24) && use(p, &now, P_CAST_FLOOR)) { wgpuRenderPassEncoderDraw(p, 6, 1, 0, 0); }
        cast(p, view + 48, items, which, n, P_CAST, crisp ? P_CAST : P_CAST_BACK, P_CUT); leave(p);
        for (int k = 0; k < 2 && !crisp; k++) {
            p = pass(e, k ? S.soft : S.pass, NULL, NULL); wgpuRenderPassEncoderSetPipeline(p, S.p[k ? P_ACROSS : P_DOWN]); wgpuRenderPassEncoderSetBindGroup(p, 0, eye_for(view), 0, NULL); wgpuRenderPassEncoderSetBindGroup(p, 1, k ? S.g_across : S.g_down, 0, NULL);
            wgpuRenderPassEncoderDraw(p, 3, 1, 0, 0); leave(p);
        }
    }
    Scene all_of = {view, items, which, n, what, fine, view[139] > 0 && !(what & 4), fine ? lit : crisp ? S.g_crisp : S.g_shadow, NULL};
    // White grid ink is a display colour. In an HDR scene blend it with the
    // handles after tone mapping, keeping the scene depth to hide covered lines.
    const int grid = light && (what & 2);
    // Settling jitters the projection. Keep the unjittered overlay from the first draw.
    const int reuse_overlay = grid && step && F.over;
    if (grid) all_of.what &= ~2u;
    WGPUBindGroup eye;
    if (marks) {
        eye = eye_for(view);
        p = NULL;
    } else {
        if (!step) {
            F.reusable = light && !nc && !nb;
            if (F.reusable) {
                memcpy(F.original, told, VIEW);
                F.scene_key = work_key(items, which, n, what);
            }
        }
        if (reuse_overlay) make(&F.jitter_t, &F.jitter, w, h, WGPUTextureFormat_Depth32Float, WGPUTextureUsage_RenderAttachment, 4);
        S.light = light; if (light && parts) fills(e, view, items, which, n, parts); if (without >= 0) look_around(e, all_of, without, near, parts); eye = eye_for(view);
        if (all_of.pool) { mirrored(e, all_of, w, h); all_of.mirror = group(S.l_across, (Thing[]){{.t = S.pool}}, 1, 0); }
        p = depth_pass(e, light ? F.ms : S.ms, light ? F.light : S.color, reuse_overlay ? F.jitter : S.z, grid && !reuse_overlay ? KeepDepth : NormalDepth); scene(p, eye, all_of); sparks(p, fx); now = -1; if (all_of.mirror) wgpuBindGroupRelease(all_of.mirror);
        S.light = 0;
    }
    if (light && (over || grid) && !reuse_overlay) {
        if (p) leave(p);
        make(&F.over_t, &F.over, w, h, WGPUTextureFormat_RGBA8Unorm, WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding, 1);
        p = depth_pass(e, S.ms, F.over, S.z, grid ? ReadDepth : NormalDepth);
        wgpuRenderPassEncoderSetBindGroup(p, 0, eye, 0, NULL);
        if (grid && use(p, &now, P_GRID)) wgpuRenderPassEncoderDraw(p, 6, 1, 6, 0);
    }
    if (!reuse_overlay) for (size_t i = n + picked, r; (r = runs(NULL, which, all, &i)); i += r) { if (!(m = hold(p, which[i]))) continue; if (!use(p, &now, P_OVER)) break; wgpuRenderPassEncoderDrawIndexed(p, m->count, (uint32_t)r, 0, 0, (uint32_t)i); }
    if (p) leave(p); if (lit) wgpuBindGroupRelease(lit); if (step) settle(e, eye, step);
    if (!marks) F.rested = light ? step : -1; if (light) finish(e, eye, view, (over || grid) ? F.over : F.none);
    if (picked) {
        if (!S.mask) {
            S.mask_t = texture(w, h, WGPUTextureFormat_R8Unorm, WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding, 1, 1); S.mask_ms_t = texture(w, h, WGPUTextureFormat_R8Unorm, WGPUTextureUsage_RenderAttachment, 1, 4);
            S.mask = wgpuTextureCreateView(S.mask_t, NULL); S.mask_ms = wgpuTextureCreateView(S.mask_ms_t, NULL); S.g_mask = group(S.l_half, (Thing[]){{.t = S.mask}, {.s = S.linear}}, 2, 0);
        }
        p = pass(e, S.mask_ms, S.mask, NULL); wgpuRenderPassEncoderSetBindGroup(p, 0, eye, 0, NULL); wgpuRenderPassEncoderSetPipeline(p, S.p[P_MASK]);
        for (size_t i = n, r; (r = runs(NULL, which, n + picked, &i)); i += r) { if ((m = hold(p, which[i]))) wgpuRenderPassEncoderDrawIndexed(p, m->count, (uint32_t)r, 0, 0, (uint32_t)i); }
        leave(p);
        WGPURenderPassColorAttachment ca = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT; ca.view = S.color; ca.loadOp = WGPULoadOp_Load; ca.storeOp = WGPUStoreOp_Store; WGPURenderPassDescriptor d = WGPU_RENDER_PASS_DESCRIPTOR_INIT; d.colorAttachmentCount = 1; d.colorAttachments = &ca;
        p = wgpuCommandEncoderBeginRenderPass(e, &d); wgpuRenderPassEncoderSetPipeline(p, S.p[P_OUTLINE]); wgpuRenderPassEncoderSetBindGroup(p, 0, S.g_mask, 0, NULL); wgpuRenderPassEncoderSetBindGroup(p, 1, eye, 0, NULL); wgpuRenderPassEncoderDraw(p, 3, 1, 0, 0); leave(p);
    }
    return hand_over(s, e, w, h);
}
#include "trace.h"
// Copies the oldest finished picture. 1 copied, 0 nothing finished yet, -1 trouble. wait: sit until it is there.
static int32_t take_frame(uint8_t *out, size_t n, uint32_t *w, uint32_t *h, uint32_t wait) {
    if (S.taken == S.next) return 0;
    Slot *s = &S.ring[S.taken % SLOTS]; wgpuDevicePoll(S.dev, wait != 0, wait ? &s->sent : NULL); // only for this one: those behind it go on meanwhile
    int st = atomic_load(&s->state); if (st == 1) return 0; S.taken++;
    if (st != 2) { atomic_store(&s->state, 0); return -1; }
    int ok = n >= (video.bytes ? video.bytes : (size_t)s->w * s->h * 4); uint32_t row = (s->w * 4 + 255) & ~255u;
    if (ok) {
        const uint8_t *px = wgpuBufferGetConstMappedRange(s->buf,0,s->bytes);
        if (!px) ok = 0;
        else if (video.bytes || row == s->w * 4) memcpy(out,px,s->bytes);
        else for (uint32_t y = 0; y < s->h; y++) memcpy(out + (size_t)y * s->w * 4, px + (size_t)y * row, s->w * 4);
    }
    *w = s->w; *h = s->h; wgpuBufferUnmap(s->buf); atomic_store(&s->state, 0); return ok ? 1 : -1;
}
int32_t stage_take(uint8_t *out, size_t n, uint32_t *w, uint32_t *h, uint32_t wait) {
    return video.bytes ? -1 : take_frame(out,n,w,h,wait);
}
// For lane.c. See there.
int32_t stage_slot_take(uint32_t wait, const uint8_t **px, uint32_t *slot) {
    if (!video.bytes || S.taken == S.next) return -1;
    Slot *s = &S.ring[S.taken % SLOTS];
    wgpuDevicePoll(S.dev, wait != 0, wait ? &s->sent : NULL);
    int st = atomic_load(&s->state);
    if (st == 1) return 0;
    *slot = S.taken % SLOTS; S.taken++;
    *px = st == 2 ? wgpuBufferGetConstMappedRange(s->buf, 0, s->bytes) : NULL;
    if (*px) { atomic_store(&s->state, 4); return 1; }
    if (st == 2) wgpuBufferUnmap(s->buf);
    atomic_store(&s->state, 0);
    return -1;
}
void stage_slot_back(uint32_t slot) { atomic_store(&S.ring[slot].state, 5); }
// Whether the next picture has a slot. The card's owner takes back here what the lanes have read.
int32_t stage_slot_free(void) {
    for (int i = 0; i < SLOTS; i++) if (atomic_load(&S.ring[i].state) == 5) { wgpuBufferUnmap(S.ring[i].buf); atomic_store(&S.ring[i].state, 0); }
    uint32_t held = 0; for (int i = 0; i < SLOTS; i++) held += atomic_load(&S.ring[i].state) != 0;
    return held < most() && !atomic_load(&S.ring[S.next % SLOTS].state);
}
int32_t stage_take_video(uint8_t *out, size_t n, uint32_t wait) {
    uint32_t w,h;
    return video.bytes ? take_frame(out,n,&w,&h,wait) : -1;
}
void stage_end_video(void) {
    if (!video.bytes) return;
    while (S.next != S.taken) stage_take_video(NULL,0,1);
    // The lanes have ended by now, perhaps without reading everything.
    for (int i = 0; i < SLOTS; i++) if (atomic_load(&S.ring[i].state) >= 4) stage_slot_back(i);
    stage_slot_free();
    wgpuBindGroupRelease(video.group); wgpuBufferRelease(video.packed);
    video.bytes = 0;
}
uint32_t stage_waiting(void) { return S.next - S.taken; }

// Serialize the two Blood entry points, including a failed first attempt.
// S.dev alone is not a readiness flag: pipelines and default textures follow it.
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static SRWLOCK opening = SRWLOCK_INIT;
#else
#include <pthread.h>
static pthread_mutex_t opening = PTHREAD_MUTEX_INITIALIZER;
#endif

// A scene editor can choose to pay for interactive tools on its opening
// worker. Even then, the many-light fallback waits for a fine picture.
static int open_once(uint32_t low, int editor) {
    static int result = -1;
#ifdef _WIN32
    AcquireSRWLockExclusive(&opening);
#else
    pthread_mutex_lock(&opening);
#endif
    if (result < 0) {
        result = initialize(low);
        if (result && editor) {
            const int preview[] = {P_BODY, P_BODY_BOTH, P_CLEAR, P_CLEAR_IN, P_TINT, P_TINT_IN, P_GLASS, P_GLASS_IN,
                P_SKY, P_BACK, P_POOL, P_GRID, P_FILL, P_LINE, P_OVER, P_MASK, P_OUTLINE, P_FIRST, P_FIRST_BOTH, P_PALE, P_SPARK, P_SPARK_ADD, P_ROUND, P_ROUND_ADD};
            if (!finish_for(1, 1)) result = 0; // the glow and the tone curve of a scene
            S.light = 1; for (size_t i = 0; result && i < sizeof preview / sizeof *preview; i++) if (!prepare(preview[i])) result = 0;
            S.light = 0;
        }
    }
#ifdef _WIN32
    ReleaseSRWLockExclusive(&opening);
#else
    pthread_mutex_unlock(&opening);
#endif
    return result;
}
int32_t stage_open(uint32_t low) { return open_once(low, 0); }
int32_t stage_open_editor(uint32_t low) { return open_once(low, 1); }
