// A scene is drawn as light, four samples a dot. Here it becomes a picture: glow, tone curve, dark corners, colour,
// then the handles. A finished picture (trace.h) ends the same way. And what metal mirrors: everything as seen from one place.
enum { GLOWS = 5, SIDE = 256, STEPS = 7, PROBE = 380, PALE = 32, FILLS = 4 };
static struct {
    WGPUTexture light_t, ms_t, over_t, sparks_t, first_t, sum_t, glow_t[GLOWS * 2 + 1]; WGPUTextureView light, ms, over, sparks, first, sum, none, glow[GLOWS * 2 + 1]; uint32_t w, h; // glow: bright, then each size across and down
    WGPUBindGroupLayout l_one, l_all, l_cube; WGPURenderPipeline bright, smear, lay, share, finish, halve, soften;
    WGPUTexture cube_t, raw_t, cube_ms_t, cube_z_t; WGPUTextureView cube, raw, cube_ms, cube_z, side[2][STEPS][6], step[STEPS]; // raw: as drawn, and smaller copies. cube: one level for each roughness. side 0 of raw, 1 of cube
    // Keep the first view's depth for the grid while subsequent samples jitter.
    WGPUTexture jitter_t; WGPUTextureView jitter;
    float original[VIEW/4]; uint64_t scene_key; int reusable;
    float at[4], last[7]; int from[FILLS], got, turn, moved, owed, rested, stirred; // rested: how far a picture at rest has settled; stirred: its shadows are not those of a window. The rest: see due and fills in stage.c
    WGPUTexture pale_t, pale_z_t, fill_t; WGPUTextureView pale, pale_z, fill, pale_side[6]; WGPURenderPipeline gather; // how pale things are seen from a lamp
} F;
static void gone(WGPUTexture *t, WGPUTextureView *v) { if (*t) { wgpuTextureViewRelease(*v); wgpuTextureRelease(*t); *t = NULL; *v = NULL; } }
static void make(WGPUTexture *t, WGPUTextureView *v, uint32_t w, uint32_t h, WGPUTextureFormat f, WGPUTextureUsage u, uint32_t samples) { if (!*t) { *t = texture(w ? w : 1, h ? h : 1, f, u, 1, samples); *v = wgpuTextureCreateView(*t, NULL); } }
static WGPURenderPipeline after(const char *vs, const char *fs, WGPUTextureFormat f, WGPUBindGroupLayout l) { return pipeline((Shape){vs, fs, f, 1, 0, 0, 0, 0, 0, 0, 0, {S.l_view, l}}); }
static int finish_for(uint32_t w, uint32_t h) {
    const WGPUTextureFormat LIGHT = WGPUTextureFormat_RGBA16Float; const WGPUTextureSampleType T2 = WGPUTextureSampleType_Float;
    if (!F.finish) {
        if (!(S.lit_mod = module(code, 1))) return 0;
        F.l_one = layout((Bind[]){{2, T2}}, 1, 0); F.l_all = layout((Bind[]){{2, T2}, {2, T2}, {2, T2}, {2, T2}, {2, T2}, {2, T2}, {2, T2}}, 7, 0); F.l_cube = layout((Bind[]){{5, T2}}, 1, 0);
        F.bright = after("smear_vs", "bright_fs", LIGHT, F.l_one); F.smear = after("smear_vs", "smear_fs", LIGHT, F.l_one); F.halve = pipeline((Shape){"smear_vs", "half_cube_fs", LIGHT, 1, .l = {S.l_view, F.l_cube}, .three = 1}); F.gather = after("smear_vs", "fill_fs", LIGHT, F.l_cube); F.soften = pipeline((Shape){"smear_vs", "cube_fs", LIGHT, 1, .l = {S.l_view, F.l_cube}, .three = 1}); F.finish = after("smear_vs", "finish_fs", WGPUTextureFormat_RGBA8Unorm, F.l_all);
        F.none = S.nothing;
    }
    if (F.w != w || F.h != h) { gone(&F.jitter_t, &F.jitter); gone(&F.light_t, &F.light); gone(&F.ms_t, &F.ms); gone(&F.over_t, &F.over); gone(&F.sparks_t, &F.sparks); gone(&F.first_t, &F.first); gone(&F.sum_t, &F.sum); F.rested = 0; for (int i = 0; i <= GLOWS * 2; i++) gone(&F.glow_t[i], &F.glow[i]); F.w = w; F.h = h; }
    make(&F.light_t, &F.light, w, h, LIGHT, WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding | WGPUTextureUsage_StorageBinding, 1);
    return F.finish && F.light && !atomic_load(&S.broken);
}
static void page(WGPUCommandEncoder e, WGPURenderPipeline how, WGPUBindGroup eye, WGPUBindGroup from, WGPUTextureView to, uint32_t turn) {
    WGPURenderPassEncoder p = pass(e, to, NULL, NULL); wgpuRenderPassEncoderSetPipeline(p, how); wgpuRenderPassEncoderSetBindGroup(p, 0, eye, 0, NULL); wgpuRenderPassEncoderSetBindGroup(p, 1, from, 0, NULL); wgpuRenderPassEncoderDraw(p, 3, 1, 0, turn); wgpuRenderPassEncoderEnd(p); wgpuRenderPassEncoderRelease(p); wgpuBindGroupRelease(from);
}
static void sides(WGPUCommandEncoder e, WGPURenderPipeline how, WGPUBindGroup eye, WGPUTextureView from, WGPUTextureView *to, uint32_t level, int parts) { // the six sides of one level, three at a time. parts: 1 the first three, 2 the others
    WGPUBindGroup g = group(F.l_cube, (Thing[]){{.t = from}}, 1, 0);
    for (uint32_t k = 0; k < 6; k += 3) if (parts >> k / 3 & 1) {
        WGPURenderPassColorAttachment ca[3]; for (int i = 0; i < 3; i++) { ca[i] = (WGPURenderPassColorAttachment)WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT; ca[i].view = to[k + i]; ca[i].loadOp = WGPULoadOp_Clear; ca[i].storeOp = WGPUStoreOp_Store; }
        WGPURenderPassDescriptor d = WGPU_RENDER_PASS_DESCRIPTOR_INIT; d.colorAttachmentCount = 3; d.colorAttachments = ca; WGPURenderPassEncoder p = wgpuCommandEncoderBeginRenderPass(e, &d);
        wgpuRenderPassEncoderSetPipeline(p, how); wgpuRenderPassEncoderSetBindGroup(p, 0, eye, 0, NULL); wgpuRenderPassEncoderSetBindGroup(p, 1, g, 0, NULL); wgpuRenderPassEncoderDraw(p, 3, 1, 0, level * 6 + k); wgpuRenderPassEncoderEnd(p); wgpuRenderPassEncoderRelease(p);
    }
    wgpuBindGroupRelease(g);
}
// A picture at rest: every step is another sample of it. They gather in F.sum, and take the place of the first one little by little.
static void share(WGPUCommandEncoder e, WGPUBindGroup eye, WGPUTextureView from, WGPUTextureView to, double much) { // much of `from`, the rest stays
    WGPURenderPassColorAttachment ca = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT; ca.view = to; ca.loadOp = much < 1 ? WGPULoadOp_Load : WGPULoadOp_Clear; ca.storeOp = WGPUStoreOp_Store; WGPURenderPassDescriptor d = WGPU_RENDER_PASS_DESCRIPTOR_INIT; d.colorAttachmentCount = 1; d.colorAttachments = &ca;
    WGPURenderPassEncoder p = wgpuCommandEncoderBeginRenderPass(e, &d); WGPUBindGroup g = group(F.l_one, (Thing[]){{.t = from}}, 1, 0); wgpuRenderPassEncoderSetPipeline(p, F.share); wgpuRenderPassEncoderSetBlendConstant(p, &(WGPUColor){much, much, much, much});
    wgpuRenderPassEncoderSetBindGroup(p, 0, eye, 0, NULL); wgpuRenderPassEncoderSetBindGroup(p, 1, g, 0, NULL); wgpuRenderPassEncoderDraw(p, 3, 1, 0, 0); wgpuRenderPassEncoderEnd(p); wgpuRenderPassEncoderRelease(p); wgpuBindGroupRelease(g);
}
static int rest(int step) { // before a step is drawn
    const WGPUTextureUsage u = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding | WGPUTextureUsage_StorageBinding;
    if (!F.share) F.share = pipeline((Shape){"smear_vs", "lay_fs", WGPUTextureFormat_RGBA16Float, 1, .blend = 5, .l = {S.l_view, F.l_one}}); if (!F.share) return 0;
    make(&F.sum_t, &F.sum, F.w, F.h, WGPUTextureFormat_RGBA16Float, u, 1); make(&F.first_t, &F.first, F.w, F.h, WGPUTextureFormat_RGBA16Float, u, 1);
    if (step == 1) { WGPUTexture t = F.first_t; WGPUTextureView v = F.first; F.first_t = F.light_t; F.first = F.light; F.light_t = t; F.light = v; }
    return 1;
}
static void settle(WGPUCommandEncoder e, WGPUBindGroup eye, int step) {
    share(e, eye, F.light, F.sum, 1.0 / step); share(e, eye, F.first, F.light, 1); share(e, eye, F.sum, F.light, fmin(step / 12.0, 1));
}
// F.light to S.color. over: the handles, or F.none.
static void finish(WGPUCommandEncoder e, WGPUBindGroup eye, const float *view, WGPUTextureView over) {
    const int glows = view[124] > 0;
    for (int i = 0; glows && i <= GLOWS * 2; i++) {
        const int half = i ? (i - 1) / 2 + 1 : 1; make(&F.glow_t[i], &F.glow[i], F.w >> half, F.h >> half, WGPUTextureFormat_RGBA16Float, WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding, 1);
        page(e, i ? F.smear : F.bright, eye, group(F.l_one, (Thing[]){{.t = !i ? F.light : F.glow[i < 2 ? 0 : i - 1]}}, 1, 0), F.glow[i], i ? (uint32_t)i - 1 : 0);
    }
    Thing t[7] = {{.t = F.light}, {0}, {0}, {0}, {0}, {0}, {.t = over}}; for (int i = 0; i < GLOWS; i++) t[1 + i].t = glows ? F.glow[2 + i * 2] : F.none;
    page(e, F.finish, eye, group(F.l_all, t, 7, 0), S.color, 0);
}
// Where to look around from: the metal part nearest to the middle of all metal. Gives back its item, which then stays out
// of the mirror, n when that item is most of the scene and stays in, -1 without metal.
static int metal(const Mesh *m, uint32_t k, const float *a, float *q) { // its middle in q
    const Part *t = &m->part[k]; for (int g = 0; g < 3; g++) q[g] = a[g] * t->mid[0] + a[4 + g] * t->mid[1] + a[8 + g] * t->mid[2] + a[12 + g];
    return (t->flags & 256) != 0;
}
static float grown(const float *a) { return sqrtf(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]); }
static float apart(const float *a, const float *b) { return sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2])); }
static int spot(const float *view, const float *items, const uint32_t *which, size_t n, float *near) {
    float mid[3] = {0}, all = 0, best = 1e30f, q[3]; int found = -1; F.at[3] = 0;
    for (int turn = 0; turn < 2; turn++) {
        for (size_t i = 0; i < n; i++) {
            const Mesh *m = which[i] < MESHES ? S.mesh[which[i]] : NULL; const float *a = items + i * (ITEM / 4);
            for (uint32_t k = 0; m && k < m->parts; k++) if (metal(m, k, a, q)) {
                const float wide = m->part[k].wide * grown(a);
                if (!turn) { for (int g = 0; g < 3; g++) mid[g] += q[g] * wide * wide; all += wide * wide; }
                else if (apart(q, mid) < best) { best = apart(q, mid); found = (int)i; memcpy(F.at, q, 12); *near = wide; }
            }
        }
        if (!(all > 0)) return -1; if (!turn) for (int g = 0; g < 3; g++) mid[g] /= all;
    }
    const Mesh *m = S.mesh[which[found]]; const float *a = items + (size_t)found * (ITEM / 4); float far = 0;
    for (uint32_t k = 0; k < m->parts; k++) { metal(m, k, a, q); far = fmaxf(far, apart(q, F.at) + m->part[k].wide * grown(a)); }
    const int out = far < view[86] * 0.4f; F.at[3] = 1; *near = fmaxf(out ? *near * 0.05f : *near, view[86] * 0.0005f); return out ? found : (int)n;
}
static WGPUTextureView filled(const float *view) { return view[143] > 0 && view[158] > 0 ? F.fill : S.nothing; }
static WGPUTextureView one_side(WGPUTexture t, uint32_t level, uint32_t side) { WGPUTextureViewDescriptor d = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT; d.dimension = WGPUTextureViewDimension_2D; d.baseMipLevel = level; d.mipLevelCount = 1; d.baseArrayLayer = side; d.arrayLayerCount = 1; return wgpuTextureCreateView(t, &d); }
static WGPUTextureView around(const float *view) { return view[PROBE + 3] > 0 ? F.cube : S.no_cube; }
