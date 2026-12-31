// The stage's graphics card side: meshes, textures and one picture per call, drawn off screen
// and read back as RGBA for the window. Everything about where and how lives in stage.blood.
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <webgpu/webgpu.h>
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
enum { SHADOW = 1024, CRISP = 4096, MESHES = 4096, TEXTURES = 4096, BIG = 2048, SMALL = 512, LAMP = 176, RING = 3, VIEW = 448, ITEM = 144, SKIN = 80, CORNER = 48 };
enum { P_BODY, P_BODY_BOTH, P_CLEAR, P_CAST, P_CAST_BACK, P_CUT, P_CAST_FLOOR, P_DOWN, P_ACROSS, P_BACK, P_FLOOR, P_GRID, P_FILL, P_LINE, P_HALF, P_HALF_PLAIN, P_CAST_FRONT, P_OVER, P_MASK, P_OUTLINE, P_FIRST, P_FIRST_BOTH, P_FINE, P_FINE_BOTH, P_FINE_CLEAR, P_FINE_FLOOR, P_FINE_CAST, P_FINE_FRONT, P_FINE_CUT, P_COUNT };
typedef struct { uint32_t first, count, flags; WGPUBindGroup skin; WGPUBuffer params; } Part;
typedef struct { WGPUBuffer corners, order, lines; uint32_t count; uint32_t parts, room; Part *part; } Mesh;
typedef struct { WGPUBuffer buf; uint32_t w, h; atomic_int state; } Slot; // 0 free, 1 on its way, 2 ready, 3 failed
static struct {
    WGPUInstance inst; WGPUAdapter adapter; WGPUDevice dev; WGPUQueue q; WGPUShaderModule mod;
    WGPUBindGroupLayout l_view, l_shadow, l_skin, l_down, l_across, l_half, l_none, l_fine; WGPURenderPipeline p[P_COUNT];
    WGPUBuffer view, items; uint32_t item_cap; WGPUBindGroup g_view, g_shadow, g_down, g_across, g_none, g_crisp, g_mask; WGPUSampler linear, paint, cmp;
    WGPUTexture depth_t, soft_t, pass_t; WGPUTextureView depth, soft, pass, room, fres; WGPUTexture crisp_t; WGPUTextureView crisp;
    WGPUTexture color_t, ms_t, z_t, mask_t, mask_ms_t; WGPUTextureView color, ms, z, mask, mask_ms; uint32_t w, h;
    WGPUTexture tex[TEXTURES]; WGPUTextureView tv[TEXTURES]; Mesh *mesh[MESHES]; Slot ring[RING]; uint32_t next, taken;
    WGPUTexture big_t, small_t; uint32_t suns, lamps; // a fine picture's shadows, kept until an ordinary one is drawn
    char name[128]; int slow; atomic_int broken;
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
typedef struct { int kind; WGPUTextureSampleType st; WGPUSamplerBindingType sm; } Bind; // kind 0 uniform, 1 storage, 2 texture, 3 sampler, 4 a stack of textures
static WGPUBindGroupLayout layout(const Bind *b, uint32_t n, uint32_t base) {
    WGPUBindGroupLayoutEntry e[8];
    for (uint32_t i = 0; i < n; i++) {
        e[i] = (WGPUBindGroupLayoutEntry)WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT; e[i].binding = base + i; e[i].visibility = WGPUShaderStage_Vertex | WGPUShaderStage_Fragment;
        if (b[i].kind == 0) e[i].buffer.type = WGPUBufferBindingType_Uniform;
        if (b[i].kind == 1) e[i].buffer.type = WGPUBufferBindingType_ReadOnlyStorage;
        if (b[i].kind == 2) { e[i].texture.sampleType = b[i].st; e[i].texture.viewDimension = WGPUTextureViewDimension_2D; }
        if (b[i].kind == 4) { e[i].texture.sampleType = b[i].st; e[i].texture.viewDimension = WGPUTextureViewDimension_2DArray; }
        if (b[i].kind == 3) e[i].sampler.type = b[i].sm;
    }
    WGPUBindGroupLayoutDescriptor d = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT; d.entryCount = n; d.entries = e;
    return wgpuDeviceCreateBindGroupLayout(S.dev, &d);
}
typedef struct { WGPUBuffer b; WGPUTextureView t; WGPUSampler s; uint64_t at, size; } Thing;
static WGPUBindGroup group(WGPUBindGroupLayout l, const Thing *t, uint32_t n, uint32_t base) {
    WGPUBindGroupEntry e[8];
    for (uint32_t i = 0; i < n; i++) { e[i] = (WGPUBindGroupEntry)WGPU_BIND_GROUP_ENTRY_INIT; e[i].binding = base + i; e[i].buffer = t[i].b; e[i].offset = t[i].at; e[i].size = t[i].size ? t[i].size : WGPU_WHOLE_SIZE; e[i].textureView = t[i].t; e[i].sampler = t[i].s; }
    WGPUBindGroupDescriptor d = WGPU_BIND_GROUP_DESCRIPTOR_INIT; d.layout = l; d.entryCount = n; d.entries = e;
    return wgpuDeviceCreateBindGroup(S.dev, &d);
}
typedef struct { const char *vs, *fs; WGPUTextureFormat color; int samples, corners, blend, depth, write, cull, lines, offset; WGPUBindGroupLayout l[3]; int small; } Shape;
static WGPURenderPipeline pipeline(Shape s) {
    uint32_t n = 0; while (n < 3 && s.l[n]) n++;
    WGPUPipelineLayoutDescriptor pd = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT; pd.bindGroupLayoutCount = n; pd.bindGroupLayouts = s.l;
    WGPUPipelineLayout pl = wgpuDeviceCreatePipelineLayout(S.dev, &pd);
    WGPUVertexAttribute at[4] = {WGPU_VERTEX_ATTRIBUTE_INIT, WGPU_VERTEX_ATTRIBUTE_INIT, WGPU_VERTEX_ATTRIBUTE_INIT, WGPU_VERTEX_ATTRIBUTE_INIT};
    static const uint32_t off[4] = {0, 12, 24, 32}; static const WGPUVertexFormat fm[4] = {WGPUVertexFormat_Float32x3, WGPUVertexFormat_Float32x3, WGPUVertexFormat_Float32x2, WGPUVertexFormat_Float32x4};
    for (uint32_t i = 0; i < 4; i++) { at[i].format = fm[i]; at[i].offset = off[i]; at[i].shaderLocation = i; }
    WGPUVertexBufferLayout vb = WGPU_VERTEX_BUFFER_LAYOUT_INIT; vb.stepMode = WGPUVertexStepMode_Vertex; vb.arrayStride = CORNER; vb.attributeCount = (size_t)s.corners; vb.attributes = at;
    WGPUBlendState over = {.color = {WGPUBlendOperation_Add, WGPUBlendFactor_SrcAlpha, WGPUBlendFactor_OneMinusSrcAlpha}, .alpha = {WGPUBlendOperation_Add, WGPUBlendFactor_One, WGPUBlendFactor_OneMinusSrcAlpha}};
    WGPUColorTargetState ct = WGPU_COLOR_TARGET_STATE_INIT; ct.format = s.color; ct.writeMask = s.blend < 0 ? WGPUColorWriteMask_None : WGPUColorWriteMask_All; if (s.blend > 0) ct.blend = &over;
    WGPUFragmentState f = WGPU_FRAGMENT_STATE_INIT; f.module = S.mod; f.entryPoint = sv(s.fs ? s.fs : ""); f.targetCount = s.color ? 1 : 0; f.targets = &ct;
    WGPUDepthStencilState z = WGPU_DEPTH_STENCIL_STATE_INIT; z.format = s.small ? WGPUTextureFormat_Depth16Unorm : WGPUTextureFormat_Depth32Float; z.depthCompare = s.depth == 2 ? WGPUCompareFunction_Always : WGPUCompareFunction_LessEqual; z.depthWriteEnabled = s.write ? WGPUOptionalBool_True : WGPUOptionalBool_False;
    if (s.offset) { z.depthBias = 1; z.depthBiasSlopeScale = 1; }
    WGPURenderPipelineDescriptor d = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
    d.layout = pl; d.vertex.module = S.mod; d.vertex.entryPoint = sv(s.vs); if (s.corners) { d.vertex.bufferCount = 1; d.vertex.buffers = &vb; }
    d.primitive.topology = s.lines ? WGPUPrimitiveTopology_LineList : WGPUPrimitiveTopology_TriangleList; d.primitive.cullMode = s.cull == 1 ? WGPUCullMode_Back : s.cull == 2 ? WGPUCullMode_Front : WGPUCullMode_None; d.primitive.frontFace = WGPUFrontFace_CCW;
    d.multisample.count = (uint32_t)s.samples; d.multisample.mask = 0xFFFFFFFFu; if (s.fs) d.fragment = &f; if (s.depth) d.depthStencil = &z;
    WGPURenderPipeline p = wgpuDeviceCreateRenderPipeline(S.dev, &d); wgpuPipelineLayoutRelease(pl); return p;
}
static int build(void) {
    WGPUShaderSourceWGSL src = WGPU_SHADER_SOURCE_WGSL_INIT; src.code = sv(code);
    WGPUShaderModuleDescriptor md = WGPU_SHADER_MODULE_DESCRIPTOR_INIT; md.nextInChain = &src.chain; S.mod = wgpuDeviceCreateShaderModule(S.dev, &md);
    if (!S.mod) return 0;
    const WGPUTextureSampleType F = WGPUTextureSampleType_Float, D = WGPUTextureSampleType_Depth; const WGPUSamplerBindingType L = WGPUSamplerBindingType_Filtering, C = WGPUSamplerBindingType_Comparison;
    S.l_view = layout((Bind[]){{0}, {1}, {2, F}, {2, F}, {3, 0, L}}, 5, 0);
    S.l_shadow = layout((Bind[]){{2, F}, {2, D}, {3, 0, C}}, 3, 0);
    S.l_skin = layout((Bind[]){{0}, {3, 0, L}, {2, F}, {2, F}, {2, F}, {2, F}}, 6, 0);
    S.l_fine = layout((Bind[]){{3, 0, C}, {4, D}, {4, D}, {1}}, 4, 2);
    S.l_across = layout((Bind[]){{2, F}}, 1, 0); S.l_down = layout((Bind[]){{2, WGPUTextureSampleType_UnfilterableFloat}}, 1, 1); S.l_half = layout((Bind[]){{2, F}, {3, 0, L}}, 2, 0); S.l_none = layout(NULL, 0, 0);
    const WGPUTextureFormat RGBA = WGPUTextureFormat_RGBA8Unorm, RG = WGPUTextureFormat_RG16Float;
    WGPUBindGroupLayout v = S.l_view, s = S.l_shadow, k = S.l_skin;
    S.p[P_BODY] = pipeline((Shape){"body_vs", "body_fs", RGBA, 4, 4, 0, 1, 1, 1, 0, 0, {v, s, k}});
    S.p[P_BODY_BOTH] = pipeline((Shape){"body_vs", "body_fs", RGBA, 4, 4, 0, 1, 1, 0, 0, 0, {v, s, k}});
    S.p[P_CLEAR] = pipeline((Shape){"body_vs", "body_fs", RGBA, 4, 4, 1, 1, 0, 0, 0, 0, {v, s, k}});
    S.p[P_CAST] = pipeline((Shape){"cast_vs", NULL, 0, 1, 1, 0, 1, 1, 0, 0, 0, {v}});
    S.p[P_CAST_BACK] = pipeline((Shape){"cast_vs", NULL, 0, 1, 1, 0, 1, 1, 1, 0, 0, {v}});
    S.p[P_CUT] = pipeline((Shape){"cut_vs", "cut_fs", 0, 1, 4, 0, 1, 1, 0, 0, 0, {v, S.l_none, k}});
    S.p[P_CAST_FLOOR] = pipeline((Shape){"floor_cast_vs", NULL, 0, 1, 0, 0, 1, 1, 0, 0, 0, {v}});
    S.p[P_DOWN] = pipeline((Shape){"page_vs", "down_fs", RG, 1, 0, 0, 0, 0, 0, 0, 0, {v, S.l_down}});
    S.p[P_ACROSS] = pipeline((Shape){"page_vs", "across_fs", RG, 1, 0, 0, 0, 0, 0, 0, 0, {v, S.l_across}});
    S.p[P_BACK] = pipeline((Shape){"back_vs", "back_fs", RGBA, 4, 0, 0, 2, 0, 0, 0, 0, {v}});
    S.p[P_FLOOR] = pipeline((Shape){"floor_vs", "floor_fs", RGBA, 4, 0, 1, 1, 0, 0, 0, 0, {v, s}});
    S.p[P_GRID] = pipeline((Shape){"floor_vs", "grid_fs", RGBA, 4, 0, 1, 1, 0, 0, 0, 0, {v}});
    S.p[P_FILL] = pipeline((Shape){"body_vs", "fill_fs", RGBA, 4, 4, 0, 1, 1, 1, 0, 1, {v, s, k}});
    S.p[P_LINE] = pipeline((Shape){"body_vs", "line_fs", RGBA, 4, 4, 1, 1, 0, 0, 1, 0, {v}});
    S.p[P_HALF] = pipeline((Shape){"page_vs", "half_fs", WGPUTextureFormat_RGBA8UnormSrgb, 1, 0, 0, 0, 0, 0, 0, 0, {S.l_half}});
    S.p[P_HALF_PLAIN] = pipeline((Shape){"page_vs", "half_fs", RGBA, 1, 0, 0, 0, 0, 0, 0, 0, {S.l_half}});
    S.p[P_CAST_FRONT] = pipeline((Shape){"cast_vs", NULL, 0, 1, 1, 0, 1, 1, 2, 0, 0, {v}});
    S.p[P_OVER] = pipeline((Shape){"body_vs", "over_fs", RGBA, 4, 4, 1, 2, 0, 0, 0, 0, {v}});
    S.p[P_MASK] = pipeline((Shape){"body_vs", "mask_fs", WGPUTextureFormat_R8Unorm, 4, 4, 0, 0, 0, 0, 0, 0, {v}});
    S.p[P_OUTLINE] = pipeline((Shape){"page_vs", "outline_fs", RGBA, 1, 0, 1, 0, 0, 0, 0, 0, {S.l_half}});
    S.p[P_FIRST] = pipeline((Shape){"body_vs", "first_fs", RGBA, 4, 4, -1, 1, 1, 1, 0, 0, {v}});
    S.p[P_FIRST_BOTH] = pipeline((Shape){"body_vs", "first_fs", RGBA, 4, 4, -1, 1, 1, 0, 0, 0, {v}});
    WGPUBindGroupLayout m = S.l_fine;
    S.p[P_FINE] = pipeline((Shape){"body_vs", "body_fine_fs", RGBA, 4, 4, 0, 1, 1, 1, 0, 0, {v, m, k}});
    S.p[P_FINE_BOTH] = pipeline((Shape){"body_vs", "body_fine_fs", RGBA, 4, 4, 0, 1, 1, 0, 0, 0, {v, m, k}});
    S.p[P_FINE_CLEAR] = pipeline((Shape){"body_vs", "body_fine_fs", RGBA, 4, 4, 1, 1, 0, 0, 0, 0, {v, m, k}});
    S.p[P_FINE_FLOOR] = pipeline((Shape){"floor_vs", "floor_fine_fs", RGBA, 4, 0, 1, 1, 0, 0, 0, 0, {v, m}});
    S.p[P_FINE_CAST] = pipeline((Shape){"cast_vs", NULL, 0, 1, 1, 0, 1, 1, 0, 0, 0, {v}, 1});
    S.p[P_FINE_FRONT] = pipeline((Shape){"cast_vs", NULL, 0, 1, 1, 0, 1, 1, 2, 0, 0, {v}, 1});
    S.p[P_FINE_CUT] = pipeline((Shape){"cut_vs", "cut_fs", 0, 1, 4, 0, 1, 1, 0, 0, 0, {v, S.l_none, k}, 1});
    for (int i = 0; i < P_COUNT; i++) if (!S.p[i]) return 0;
    WGPUSamplerDescriptor sd = WGPU_SAMPLER_DESCRIPTOR_INIT; sd.addressModeU = sd.addressModeV = WGPUAddressMode_ClampToEdge; sd.magFilter = sd.minFilter = WGPUFilterMode_Linear; sd.maxAnisotropy = 1;
    S.linear = wgpuDeviceCreateSampler(S.dev, &sd);
    WGPUSamplerDescriptor cd = sd; cd.compare = WGPUCompareFunction_LessEqual; S.cmp = wgpuDeviceCreateSampler(S.dev, &cd);
    sd.addressModeU = sd.addressModeV = WGPUAddressMode_Repeat; sd.mipmapFilter = WGPUMipmapFilterMode_Linear; S.paint = wgpuDeviceCreateSampler(S.dev, &sd);
    const WGPUTextureUsage in = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst, out = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_RenderAttachment;
    WGPUTexture rt = texture(384, 512, WGPUTextureFormat_R16Float, in, 1, 1), ft = texture(16, 16, RG, in, 1, 1); write_texture(rt, room, 384, 512, 768); write_texture(ft, fresnel, 16, 16, 64);
    S.room = wgpuTextureCreateView(rt, NULL); S.fres = wgpuTextureCreateView(ft, NULL);
    S.depth_t = texture(SHADOW, SHADOW, WGPUTextureFormat_Depth32Float, out, 1, 1); S.soft_t = texture(SHADOW, SHADOW, RG, out, 1, 1); S.pass_t = texture(SHADOW, SHADOW, RG, out, 1, 1);
    S.depth = wgpuTextureCreateView(S.depth_t, NULL); S.soft = wgpuTextureCreateView(S.soft_t, NULL); S.pass = wgpuTextureCreateView(S.pass_t, NULL);
    S.view = buffer(VIEW, WGPUBufferUsage_Uniform, NULL);
    S.g_shadow = group(S.l_shadow, (Thing[]){{.t = S.soft}, {.t = S.depth}, {.s = S.cmp}}, 3, 0);
    S.g_none = group(S.l_none, NULL, 0, 0); S.g_down = group(S.l_down, (Thing[]){{.t = S.depth}}, 1, 1); S.g_across = group(S.l_across, (Thing[]){{.t = S.pass}}, 1, 0);
    return 1;
}
// low: 0 the strongest card, 1 the one that saves power, 2 the processor. 1 a card draws, 2 the processor draws, 0 nothing can.
int32_t stage_open(uint32_t low) {
    if (S.dev) return S.slow ? 2 : 1;
    WGPUInstanceDescriptor id = WGPU_INSTANCE_DESCRIPTOR_INIT; S.inst = wgpuCreateInstance(&id); if (!S.inst) return 0;
    // The strong card, then any card, then the processor pretending to be one.
    WGPUInstanceBackend way[2] = {WGPUInstanceBackend_Primary, WGPUInstanceBackend_Secondary};
    for (int k = 0; k < 2 && !S.adapter; k++) {
        WGPUInstanceEnumerateAdapterOptions eo = {.backends = way[k]}; WGPUAdapter all[16]; size_t n = wgpuInstanceEnumerateAdapters(S.inst, &eo, NULL); if (n > 16) continue; n = wgpuInstanceEnumerateAdapters(S.inst, &eo, all);
        int best = -1, rank = 0;
        for (size_t i = 0; i < n; i++) {
            WGPUAdapterInfo f = WGPU_ADAPTER_INFO_INIT; wgpuAdapterGetInfo(all[i], &f);
            int r = f.adapterType == WGPUAdapterType_DiscreteGPU ? (low ? 3 : 4) : f.adapterType == WGPUAdapterType_IntegratedGPU ? (low ? 4 : 3) : f.adapterType == WGPUAdapterType_CPU ? 1 : 2;
            if (low == 2) r = f.adapterType == WGPUAdapterType_CPU ? 5 : 0;
            if (r > rank) { rank = r; best = (int)i; } wgpuAdapterInfoFreeMembers(f);
        }
        for (size_t i = 0; i < n; i++) if ((int)i == best) S.adapter = all[i]; else wgpuAdapterRelease(all[i]);
    }
    if (!S.adapter) return 0;
    WGPUAdapterInfo in = WGPU_ADAPTER_INFO_INIT; wgpuAdapterGetInfo(S.adapter, &in); snprintf(S.name, sizeof S.name, "%.*s, %s", (int)in.device.length, in.device.data, in.backendType == WGPUBackendType_Vulkan ? "Vulkan" : in.backendType == WGPUBackendType_D3D12 ? "D3D12" : "OpenGL"); S.slow = in.adapterType == WGPUAdapterType_CPU; wgpuAdapterInfoFreeMembers(in);
    WGPUDeviceDescriptor dd = WGPU_DEVICE_DESCRIPTOR_INIT; dd.uncapturedErrorCallbackInfo.callback = trouble;
    WGPURequestDeviceCallbackInfo di = WGPU_REQUEST_DEVICE_CALLBACK_INFO_INIT; di.mode = WGPUCallbackMode_AllowSpontaneous; di.callback = got_device;
    wgpuAdapterRequestDevice(S.adapter, &dd, di); if (!S.dev) return 0;
    S.q = wgpuDeviceGetQueue(S.dev);
    if (!build() || atomic_load(&S.broken)) return 0;
    const uint8_t white[4] = {255, 255, 255, 255}, up[4] = {128, 128, 255, 255}; extern int32_t stage_texture(const uint8_t *, size_t, uint32_t, uint32_t, uint32_t);
    if (stage_texture(white, 4, 1, 1, 0) != 0 || stage_texture(up, 4, 1, 1, 0) != 1) return 0;
    return S.slow ? 2 : 1;
}
void stage_card(uint8_t *out, size_t n) { memset(out, 0, n); size_t k = strlen(S.name); memcpy(out, S.name, k < n ? k : n); }

static WGPURenderPassEncoder pass(WGPUCommandEncoder e, WGPUTextureView c, WGPUTextureView resolve, WGPUTextureView z) {
    WGPURenderPassColorAttachment ca = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT; ca.view = c; ca.resolveTarget = resolve; ca.loadOp = WGPULoadOp_Clear; ca.storeOp = resolve ? WGPUStoreOp_Discard : WGPUStoreOp_Store;
    WGPURenderPassDepthStencilAttachment za = WGPU_RENDER_PASS_DEPTH_STENCIL_ATTACHMENT_INIT; za.view = z; za.depthLoadOp = WGPULoadOp_Clear; za.depthStoreOp = c ? WGPUStoreOp_Discard : WGPUStoreOp_Store; za.depthClearValue = 1;
    WGPURenderPassDescriptor d = WGPU_RENDER_PASS_DESCRIPTOR_INIT; d.colorAttachmentCount = c ? 1 : 0; d.colorAttachments = &ca; if (z) d.depthStencilAttachment = &za;
    return wgpuCommandEncoderBeginRenderPass(e, &d);
}
static void submit(WGPUCommandEncoder e) { WGPUCommandBuffer c = wgpuCommandEncoderFinish(e, NULL); wgpuQueueSubmit(S.q, 1, &c); wgpuCommandBufferRelease(c); wgpuCommandEncoderRelease(e); }
// color: 1 for paint and glow, 0 for roughness and bumps
int32_t stage_texture(const uint8_t *px, size_t n, uint32_t w, uint32_t h, uint32_t color) {
    if (!w || !h || w > 8192 || h > 8192 || n < (size_t)w * h * 4) return -1;
    int32_t id = 0; while (id < TEXTURES && S.tex[id]) id++; if (id == TEXTURES) return -1;
    uint32_t mips = 1; while ((w >> mips) || (h >> mips)) mips++;
    WGPUTextureFormat f = color ? WGPUTextureFormat_RGBA8UnormSrgb : WGPUTextureFormat_RGBA8Unorm;
    WGPUTexture t = texture(w, h, f, WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst | WGPUTextureUsage_RenderAttachment, mips, 1); if (!t) return -1;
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
int32_t stage_mesh(const float *corners, size_t floats, const uint32_t *order, size_t count) {
    int32_t id = 0; while (id < MESHES && S.mesh[id]) id++;
    if (id == MESHES || !floats || floats % 12 || !count || count % 3) return -1;
    for (size_t i = 0; i < count; i++) if (order[i] >= floats / 12) return -1;
    Mesh *m = calloc(1, sizeof *m); if (!m) return -1;
    m->corners = buffer(floats * 4, WGPUBufferUsage_Vertex, corners); m->order = buffer(count * 4, WGPUBufferUsage_Index, order); m->count = (uint32_t)count;
    uint32_t *l = malloc(count * 8); if (l) { for (size_t i = 0; i < count; i += 3) for (int k = 0; k < 3; k++) { l[(i + k) * 2] = order[i + k]; l[(i + k) * 2 + 1] = order[i + (k + 1) % 3]; } m->lines = buffer(count * 8, WGPUBufferUsage_Index, l); free(l); }
    S.mesh[id] = m; return id;
}
// skin: 20 floats as Skin in stage.wgsl; maps: base, rough, bump, glow
int32_t stage_part(uint32_t mesh, uint32_t first, uint32_t count, const float *skin, size_t ns, const uint32_t *maps, size_t nm) {
    if (mesh >= MESHES || !S.mesh[mesh] || ns != SKIN / 4 || nm != 4) return 0;
    Mesh *m = S.mesh[mesh]; if ((uint64_t)first + count > m->count) return 0;
    for (int i = 0; i < 4; i++) if (maps[i] >= TEXTURES || !S.tv[maps[i]]) return 0;
    if (m->parts == m->room) { uint32_t more = m->room ? m->room * 2 : 4; Part *q = realloc(m->part, more * sizeof *q); if (!q) return 0; m->part = q; m->room = more; }
    Part *p = &m->part[m->parts++]; // flags: 1 both sides, 2 holes, 4 see-through, 8 throws no shadow
    p->first = first; p->count = count; p->params = buffer(SKIN, WGPUBufferUsage_Uniform, skin);
    p->flags = (skin[11] > 0 ? 1u : 0u) | (skin[9] > 0 ? 2u : 0u) | (skin[9] < 0 ? 4u : 0u) | (skin[15] > 0 ? 0u : 8u);
    p->skin = group(S.l_skin, (Thing[]){{.b = p->params}, {.s = S.paint}, {.t = S.tv[maps[0]]}, {.t = S.tv[maps[1]]}, {.t = S.tv[maps[2]]}, {.t = S.tv[maps[3]]}}, 6, 0);
    return 1;
}
void stage_drop_mesh(uint32_t id) {
    if (id >= MESHES || !S.mesh[id]) return; Mesh *m = S.mesh[id];
    for (uint32_t i = 0; i < m->parts; i++) { wgpuBindGroupRelease(m->part[i].skin); wgpuBufferRelease(m->part[i].params); }
    wgpuBufferRelease(m->corners); wgpuBufferRelease(m->order); if (m->lines) wgpuBufferRelease(m->lines); free(m->part); free(m); S.mesh[id] = NULL;
}
static int target(uint32_t w, uint32_t h) {
    if (S.w == w && S.h == h) return 1;
    if (S.color) { wgpuTextureViewRelease(S.color); wgpuTextureViewRelease(S.ms); wgpuTextureViewRelease(S.z); wgpuTextureRelease(S.color_t); wgpuTextureRelease(S.ms_t); wgpuTextureRelease(S.z_t); if (S.mask) { wgpuBindGroupRelease(S.g_mask); wgpuTextureViewRelease(S.mask); wgpuTextureViewRelease(S.mask_ms); wgpuTextureRelease(S.mask_t); wgpuTextureRelease(S.mask_ms_t); S.mask = NULL; } }
    S.color_t = texture(w, h, WGPUTextureFormat_RGBA8Unorm, WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopySrc, 1, 1);
    S.ms_t = texture(w, h, WGPUTextureFormat_RGBA8Unorm, WGPUTextureUsage_RenderAttachment, 1, 4); S.z_t = texture(w, h, WGPUTextureFormat_Depth32Float, WGPUTextureUsage_RenderAttachment, 1, 4);
    S.color = wgpuTextureCreateView(S.color_t, NULL); S.ms = wgpuTextureCreateView(S.ms_t, NULL); S.z = wgpuTextureCreateView(S.z_t, NULL); S.w = w; S.h = h;
    return S.color && S.ms && S.z;
}
static void use(WGPURenderPassEncoder p, int *now, int want) { if (*now != want) wgpuRenderPassEncoderSetPipeline(p, S.p[want]); *now = want; }
static int runs(const uint32_t *which, size_t n, size_t i) { size_t k = i; while (k < n && which[k] == which[i]) k++; return (int)(k - i); }
static Mesh *hold(WGPURenderPassEncoder p, uint32_t id) {
    Mesh *m = id < MESHES ? S.mesh[id] : NULL; if (!m) return NULL;
    wgpuRenderPassEncoderSetVertexBuffer(p, 0, m->corners, 0, WGPU_WHOLE_SIZE); wgpuRenderPassEncoderSetIndexBuffer(p, m->order, WGPUIndexFormat_Uint32, 0, WGPU_WHOLE_SIZE); return m;
}
static void leave(WGPURenderPassEncoder p) { wgpuRenderPassEncoderEnd(p); wgpuRenderPassEncoderRelease(p); }
static void cast(WGPURenderPassEncoder p, const uint32_t *which, size_t n, int whole, int shut, int cut_out) {
    int now = -1; Mesh *m;
    for (size_t i = 0, r; i < n; i += r) {
        r = (size_t)runs(which, n, i); if (!(m = hold(p, which[i]))) continue;
        for (uint32_t k = 0; k < m->parts; k++) {
            Part *t = &m->part[k]; if (t->flags & 8) continue; int cut = t->flags & 2; use(p, &now, cut ? cut_out : t->flags & 1 ? whole : shut);
            if (cut) { wgpuRenderPassEncoderSetBindGroup(p, 1, S.g_none, 0, NULL); wgpuRenderPassEncoderSetBindGroup(p, 2, t->skin, 0, NULL); }
            wgpuRenderPassEncoderDrawIndexed(p, t->count, (uint32_t)r, t->first, 0, (uint32_t)i);
        }
    }
}
static WGPUTexture stack(uint32_t size, uint32_t layers) {
    WGPUTextureDescriptor d = WGPU_TEXTURE_DESCRIPTOR_INIT; d.size = (WGPUExtent3D){size, size, layers}; d.format = WGPUTextureFormat_Depth16Unorm; d.usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_RenderAttachment; d.mipLevelCount = 1; d.sampleCount = 1; d.dimension = WGPUTextureDimension_2D;
    return wgpuDeviceCreateTexture(S.dev, &d);
}
static WGPUTextureView sheets(WGPUTexture t, uint32_t first, uint32_t n, int all) {
    WGPUTextureViewDescriptor d = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT; d.dimension = all ? WGPUTextureViewDimension_2DArray : WGPUTextureViewDimension_2D; d.baseArrayLayer = first; d.arrayLayerCount = n;
    return wgpuTextureCreateView(t, &d);
}
static void plain(void) { if (S.big_t) { wgpuTextureRelease(S.big_t); wgpuTextureRelease(S.small_t); S.big_t = S.small_t = NULL; S.suns = S.lamps = 0; } }
// Every lamp's two shadows, a few at a time so that a slow card is never busy for long, and what the picture needs to read them.
static WGPUBindGroup lamps(const float *view, const float *lamp, uint32_t n, uint32_t suns, const uint32_t *which, size_t items) {
    if (S.suns != suns || S.lamps != n) { plain(); S.big_t = stack(BIG, suns); S.small_t = stack(SMALL, n * 2); S.suns = suns; S.lamps = n; }
    enum { STEP = 512 }; uint8_t *all = calloc(n * 2, STEP); if (!all || !S.big_t || !S.small_t) { free(all); return NULL; }
    for (uint32_t i = 0; i < n * 2; i++) { memcpy(all + i * STEP, view, VIEW); memcpy(all + i * STEP + 192, lamp + (i % n) * (LAMP / 4) + (i < n ? 0 : 16), 64); }
    WGPUBuffer eyes = buffer((uint64_t)n * 2 * STEP, WGPUBufferUsage_Uniform, all), list = buffer((uint64_t)n * LAMP, WGPUBufferUsage_Storage, lamp); free(all);
    WGPUCommandEncoder e = NULL;
    for (uint32_t i = 0; i < n * 2; i++) {
        if (!e) e = wgpuDeviceCreateCommandEncoder(S.dev, NULL);
        WGPUTextureView to = i < suns ? sheets(S.big_t, i, 1, 0) : sheets(S.small_t, i, 1, 0);
        WGPUBindGroup g = group(S.l_view, (Thing[]){{.b = eyes, .at = (uint64_t)i * STEP, .size = VIEW}, {.b = S.items}, {.t = S.room}, {.t = S.fres}, {.s = S.linear}}, 5, 0);
        WGPURenderPassEncoder p = pass(e, NULL, NULL, to); wgpuRenderPassEncoderSetBindGroup(p, 0, g, 0, NULL); cast(p, which, items, P_FINE_CAST, P_FINE_FRONT, P_FINE_CUT); leave(p);
        wgpuBindGroupRelease(g); wgpuTextureViewRelease(to);
        if (i % 8 == 7 || i + 1 == n * 2) { submit(e); e = NULL; }
    }
    WGPUTextureView big = sheets(S.big_t, 0, suns, 1), little = sheets(S.small_t, 0, n * 2, 1);
    WGPUBindGroup g = group(S.l_fine, (Thing[]){{.s = S.cmp}, {.t = big}, {.t = little}, {.b = list}}, 4, 2);
    wgpuTextureViewRelease(big); wgpuTextureViewRelease(little); wgpuBufferRelease(eyes); wgpuBufferRelease(list); return g;
}
// lamp: nothing, or the lights of a fine picture, 44 floats each as Lamp in stage.wgsl, the suns first.
// what: 1 shadows changed, 2 grid, 4 mesh lines, 8 no shadow on the ground, 16 crisp shadows.
// The items come in three groups: the work, then outlines, then handles. Neighbours with the same mesh are drawn in one go.
int32_t stage_draw(const float *view, size_t nv, const float *items, size_t ni, const uint32_t *which, size_t all, uint32_t picked, uint32_t over, uint32_t w, uint32_t h, uint32_t what, const float *lamp, size_t nl, uint32_t suns) {
    if (!S.dev || atomic_load(&S.broken) || nv * 4 != VIEW || ni != all * (ITEM / 4) || (uint64_t)picked + over > all || !w || !h || w > 8192 || h > 8192 || nl % (LAMP / 4) || nl / (LAMP / 4) > 128 || (nl && (!suns || suns > nl / (LAMP / 4))) || !target(w, h)) return 0;
    Slot *s = &S.ring[S.next % RING]; if (atomic_load(&s->state) == 1) return -1; // the card is still busy
    size_t n = all - picked - over; const int crisp = (what & 16) != 0;
    if (all > S.item_cap || !S.g_view) {
        if (S.items) wgpuBufferRelease(S.items);
        if (S.g_view) wgpuBindGroupRelease(S.g_view);
        S.item_cap = all < 64 ? 64 : (uint32_t)all * 2; S.items = buffer((uint64_t)S.item_cap * ITEM, WGPUBufferUsage_Storage, NULL);
        S.g_view = group(S.l_view, (Thing[]){{.b = S.view}, {.b = S.items}, {.t = S.room}, {.t = S.fres}, {.s = S.linear}}, 5, 0);
    }
    if (crisp && !S.crisp) {
        S.crisp_t = texture(CRISP, CRISP, WGPUTextureFormat_Depth32Float, WGPUTextureUsage_TextureBinding | WGPUTextureUsage_RenderAttachment, 1, 1); S.crisp = wgpuTextureCreateView(S.crisp_t, NULL);
        S.g_crisp = group(S.l_shadow, (Thing[]){{.t = S.soft}, {.t = S.crisp}, {.s = S.cmp}}, 3, 0);
    }
    wgpuQueueWriteBuffer(S.q, S.view, 0, view, VIEW); if (all) wgpuQueueWriteBuffer(S.q, S.items, 0, items, ni * 4);
    const int fine = nl > 0; WGPUBindGroup lit = NULL; if (fine) { if (!(lit = lamps(view, lamp, (uint32_t)(nl / (LAMP / 4)), suns, which, n))) return 0; } else plain();
    WGPUCommandEncoder e = wgpuDeviceCreateCommandEncoder(S.dev, NULL); int now = -1; WGPURenderPassEncoder p; Mesh *m;
    if ((what & 1) && !fine) {
        p = pass(e, NULL, NULL, crisp ? S.crisp : S.depth); wgpuRenderPassEncoderSetBindGroup(p, 0, S.g_view, 0, NULL);
        if (!(what & 24)) { use(p, &now, P_CAST_FLOOR); wgpuRenderPassEncoderDraw(p, 6, 1, 0, 0); }
        cast(p, which, n, P_CAST, crisp ? P_CAST_FRONT : P_CAST_BACK, P_CUT); leave(p);
        for (int k = 0; k < 2 && !crisp; k++) {
            p = pass(e, k ? S.soft : S.pass, NULL, NULL); wgpuRenderPassEncoderSetPipeline(p, S.p[k ? P_ACROSS : P_DOWN]); wgpuRenderPassEncoderSetBindGroup(p, 0, S.g_view, 0, NULL); wgpuRenderPassEncoderSetBindGroup(p, 1, k ? S.g_across : S.g_down, 0, NULL);
            wgpuRenderPassEncoderDraw(p, 3, 1, 0, 0); leave(p);
        }
    }
    p = pass(e, S.ms, S.color, S.z); wgpuRenderPassEncoderSetBindGroup(p, 0, S.g_view, 0, NULL); now = -1;
    use(p, &now, P_BACK); wgpuRenderPassEncoderDraw(p, 3, 1, 0, 0);
    wgpuRenderPassEncoderSetBindGroup(p, 1, fine ? lit : crisp ? S.g_crisp : S.g_shadow, 0, NULL);
    if (n > 8 && !(what & 4)) for (size_t i = 0, r; i < n; i += r) { // many things: how near everything is comes first, so what is covered is never lit
        r = (size_t)runs(which, n, i); if (!(m = hold(p, which[i]))) continue;
        for (uint32_t k = 0; k < m->parts; k++) { Part *t = &m->part[k]; if (t->flags & 6) continue; use(p, &now, t->flags & 1 ? P_FIRST_BOTH : P_FIRST); wgpuRenderPassEncoderDrawIndexed(p, t->count, (uint32_t)r, t->first, 0, (uint32_t)i); }
    }
    for (int round = 0; round < 3; round++) { // solid, then the ground and mesh lines, then see-through
        if (round == 1) {
            if (what & 2) { use(p, &now, P_GRID); wgpuRenderPassEncoderDraw(p, 6, 1, 6, 0); }
            if (!(what & 8) && (fine || !crisp)) { use(p, &now, fine ? P_FINE_FLOOR : P_FLOOR); wgpuRenderPassEncoderDraw(p, 6, 1, 0, 0); }
            if (!(what & 4)) continue;
        }
        for (size_t i = 0, r; i < n; i += r) {
            r = (size_t)runs(which, n, i); if (!(m = hold(p, which[i]))) continue;
            if (round == 1) { use(p, &now, P_LINE); wgpuRenderPassEncoderSetIndexBuffer(p, m->lines, WGPUIndexFormat_Uint32, 0, WGPU_WHOLE_SIZE); wgpuRenderPassEncoderDrawIndexed(p, m->count * 2, (uint32_t)r, 0, 0, (uint32_t)i); continue; }
            for (uint32_t k = 0; k < m->parts; k++) {
                Part *t = &m->part[k]; int clear = !(what & 4) && (t->flags & 4); if (clear != (round == 2)) continue;
                use(p, &now, what & 4 ? P_FILL : clear ? (fine ? P_FINE_CLEAR : P_CLEAR) : t->flags & 1 ? (fine ? P_FINE_BOTH : P_BODY_BOTH) : fine ? P_FINE : P_BODY);
                wgpuRenderPassEncoderSetBindGroup(p, 2, t->skin, 0, NULL); wgpuRenderPassEncoderDrawIndexed(p, t->count, (uint32_t)r, t->first, 0, (uint32_t)i);
            }
        }
    }
    for (size_t i = n + picked, r; i < all; i += r) { r = (size_t)runs(which, all, i); if (!(m = hold(p, which[i]))) continue; use(p, &now, P_OVER); wgpuRenderPassEncoderDrawIndexed(p, m->count, (uint32_t)r, 0, 0, (uint32_t)i); }
    leave(p); if (lit) wgpuBindGroupRelease(lit);
    if (picked) {
        if (!S.mask) {
            S.mask_t = texture(w, h, WGPUTextureFormat_R8Unorm, WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding, 1, 1); S.mask_ms_t = texture(w, h, WGPUTextureFormat_R8Unorm, WGPUTextureUsage_RenderAttachment, 1, 4);
            S.mask = wgpuTextureCreateView(S.mask_t, NULL); S.mask_ms = wgpuTextureCreateView(S.mask_ms_t, NULL); S.g_mask = group(S.l_half, (Thing[]){{.t = S.mask}, {.s = S.linear}}, 2, 0);
        }
        p = pass(e, S.mask_ms, S.mask, NULL); wgpuRenderPassEncoderSetBindGroup(p, 0, S.g_view, 0, NULL); wgpuRenderPassEncoderSetPipeline(p, S.p[P_MASK]);
        for (size_t i = n, r; i < n + picked; i += r) { r = (size_t)runs(which, n + picked, i); if ((m = hold(p, which[i]))) wgpuRenderPassEncoderDrawIndexed(p, m->count, (uint32_t)r, 0, 0, (uint32_t)i); }
        leave(p);
        WGPURenderPassColorAttachment ca = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT; ca.view = S.color; ca.loadOp = WGPULoadOp_Load; ca.storeOp = WGPUStoreOp_Store; WGPURenderPassDescriptor d = WGPU_RENDER_PASS_DESCRIPTOR_INIT; d.colorAttachmentCount = 1; d.colorAttachments = &ca;
        p = wgpuCommandEncoderBeginRenderPass(e, &d); wgpuRenderPassEncoderSetPipeline(p, S.p[P_OUTLINE]); wgpuRenderPassEncoderSetBindGroup(p, 0, S.g_mask, 0, NULL); wgpuRenderPassEncoderDraw(p, 3, 1, 0, 0); leave(p);
    }
    uint32_t row = (w * 4 + 255) & ~255u;
    if (s->w != w || s->h != h || !s->buf) { if (s->buf) wgpuBufferRelease(s->buf); s->buf = buffer((uint64_t)row * h, WGPUBufferUsage_MapRead, NULL); s->w = w; s->h = h; }
    WGPUTexelCopyTextureInfo from = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT; from.texture = S.color_t; WGPUTexelCopyBufferInfo to = WGPU_TEXEL_COPY_BUFFER_INFO_INIT; to.buffer = s->buf; to.layout.bytesPerRow = row; to.layout.rowsPerImage = h; WGPUExtent3D ex = {w, h, 1};
    wgpuCommandEncoderCopyTextureToBuffer(e, &from, &to, &ex); submit(e);
    atomic_store(&s->state, 1); WGPUBufferMapCallbackInfo mi = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT; mi.mode = WGPUCallbackMode_AllowSpontaneous; mi.callback = mapped; mi.userdata1 = s;
    wgpuBufferMapAsync(s->buf, WGPUMapMode_Read, 0, (size_t)row * h, mi); S.next++;
    return atomic_load(&S.broken) ? 0 : 1;
}
// Copies the oldest finished picture. 1 copied, 0 nothing finished yet, -1 trouble. wait: sit until it is there.
int32_t stage_take(uint8_t *out, size_t n, uint32_t *w, uint32_t *h, uint32_t wait) {
    if (S.taken == S.next) return 0;
    Slot *s = &S.ring[S.taken % RING]; wgpuDevicePoll(S.dev, wait != 0, NULL);
    int st = atomic_load(&s->state); if (st == 1) return 0; S.taken++;
    if (st != 2) { atomic_store(&s->state, 0); return -1; }
    int ok = n >= (size_t)s->w * s->h * 4; uint32_t row = (s->w * 4 + 255) & ~255u;
    if (ok) { const uint8_t *px = wgpuBufferGetConstMappedRange(s->buf, 0, (size_t)row * s->h); if (row == s->w * 4) memcpy(out, px, (size_t)row * s->h); else for (uint32_t y = 0; y < s->h; y++) memcpy(out + (size_t)y * s->w * 4, px + (size_t)y * row, s->w * 4); }
    *w = s->w; *h = s->h; wgpuBufferUnmap(s->buf); atomic_store(&s->state, 0); return ok ? 1 : -1;
}
uint32_t stage_waiting(void) { return S.next - S.taken; }
