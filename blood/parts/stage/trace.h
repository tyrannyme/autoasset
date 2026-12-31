// The card side of a finished picture (trace.wgsl): a tree over the triangles of every mesh, one over all
// items, everything a line may meet in a few buffers, and the picture gathered sample by sample.
typedef struct Node { float lo[3]; uint32_t a; float hi[3]; uint32_t b; } Node; // as in trace.wgsl
typedef struct { float lo[3], hi[3]; } Box;
typedef struct { uint32_t turn, from, rows, tree, sheet, level, w, h; } Shot;
enum { NODE_LEAF = 0x80000000u, PAINT = 144, GLOWS = 5 };
enum { T_TRACE, T_NOISE, T_CLEAN, T_BRIGHT, T_WIDE, T_HIGH, T_FINISH, T_COUNT };
static struct {
    WGPUShaderModule mod; WGPUBindGroupLayout l_all, l_blur, l_finish; WGPUComputePipeline p[T_COUNT]; int tried;
    WGPUBuffer shot, view, nodes, tris, whose, corners, paints, dots, sum, done, items; uint32_t w, h, node_n, room; uint64_t key;
    WGPUTexture glow[GLOWS * 2 + 1]; WGPUTextureView glow_v[GLOWS * 2 + 1]; // bright, then each size across and down
} T;
static Box nothing(void) { return (Box){{1e30f, 1e30f, 1e30f}, {-1e30f, -1e30f, -1e30f}}; }
static void join(Box *b, const Box *o) { for (int k = 0; k < 3; k++) { b->lo[k] = fminf(b->lo[k], o->lo[k]); b->hi[k] = fmaxf(b->hi[k], o->hi[k]); } }
static float skin_of(const Box *b) { float x = b->hi[0] - b->lo[0], y = b->hi[1] - b->lo[1], z = b->hi[2] - b->lo[2]; return x < 0 ? 0 : x * y + y * z + z * x; }
// Splits where a line would have the least to look at. order comes back sorted by leaf. out has room for 2n nodes.
static uint32_t tree(const Box *box, uint32_t *order, uint32_t n, uint32_t leaf, Node *out) {
    enum { BINS = 12, LEVEL = 14 }; typedef struct { uint32_t node, first, n, deep; } Job; Job job[128]; int jobs = 0; uint32_t used = 1;
    job[jobs++] = (Job){0, 0, n, 0};
    while (jobs) {
        Job j = job[--jobs]; Box all = nothing(), mid = nothing();
        for (uint32_t i = j.first; i < j.first + j.n; i++) { const Box *b = &box[order[i]]; join(&all, b); Box c; for (int k = 0; k < 3; k++) c.lo[k] = c.hi[k] = (b->lo[k] + b->hi[k]) * 0.5f; join(&mid, &c); }
        Node *o = &out[j.node]; memcpy(o->lo, all.lo, 12); memcpy(o->hi, all.hi, 12); o->a = j.first; o->b = j.n;
        if (j.n <= 1) continue;
        int axis = -1, cut = 0; float best = j.n <= leaf ? skin_of(&all) * (float)j.n : 1e38f;
        for (int k = 0; k < 3 && j.deep < LEVEL; k++) {
            float wide = mid.hi[k] - mid.lo[k]; if (!(wide > 0)) continue; Box part[BINS]; uint32_t count[BINS] = {0}; for (int b = 0; b < BINS; b++) part[b] = nothing();
            for (uint32_t i = j.first; i < j.first + j.n; i++) { const Box *b = &box[order[i]]; int at = (int)(((b->lo[k] + b->hi[k]) * 0.5f - mid.lo[k]) / wide * BINS); at = at < 0 ? 0 : at >= BINS ? BINS - 1 : at; count[at]++; join(&part[at], b); }
            float right[BINS]; Box sum = nothing(); uint32_t c = 0; for (int b = BINS - 1; b > 0; b--) { join(&sum, &part[b]); c += count[b]; right[b] = skin_of(&sum) * (float)c; }
            sum = nothing(); c = 0; for (int b = 0; b < BINS - 1; b++) { join(&sum, &part[b]); c += count[b]; float cost = skin_of(&sum) * (float)c + right[b + 1] + skin_of(&all) * 0.5f; if (c && c < j.n && cost < best) { best = cost; axis = k; cut = b; } }
        }
        uint32_t m = 0;
        if (axis >= 0) {
            float wide = mid.hi[axis] - mid.lo[axis]; uint32_t a = j.first, z = j.first + j.n;
            while (a < z) { const Box *b = &box[order[a]]; int at = (int)(((b->lo[axis] + b->hi[axis]) * 0.5f - mid.lo[axis]) / wide * BINS); at = at >= BINS ? BINS - 1 : at; if (at <= cut) a++; else { uint32_t t = order[a]; order[a] = order[--z]; order[z] = t; } }
            m = a - j.first;
        } else if (j.n <= leaf) continue;
        if (!m || m == j.n) m = j.n / 2; // all in one place, or too deep: halves
        o->a = used; o->b = 0; used += 2; job[jobs++] = (Job){o->a, j.first, m, j.deep + 1}; job[jobs++] = (Job){o->a + 1, j.first + m, j.n - m, j.deep + 1};
    }
    return used;
}
static int plant(Mesh *m) { // the tree over one mesh, kept with it
    if (m->tree) return 1; uint32_t n = m->count / 3; Box *box = malloc(n * sizeof *box); m->leafs = malloc(n * 4); m->tree = malloc(2 * (size_t)n * sizeof *m->tree);
    if (!box || !m->leafs || !m->tree) { free(box); free(m->leafs); free(m->tree); m->leafs = NULL; m->tree = NULL; return 0; }
    for (uint32_t i = 0; i < n; i++) { box[i] = nothing(); m->leafs[i] = i; for (int k = 0; k < 3; k++) { const float *p = m->at + m->named[i * 3 + k] * 3; Box b = {{p[0], p[1], p[2]}, {p[0], p[1], p[2]}}; join(&box[i], &b); } }
    m->trees = tree(box, m->leafs, n, 4, m->tree); free(box); return 1;
}
static void drop(WGPUBuffer *b) { if (*b) wgpuBufferRelease(*b); *b = NULL; }
static void trace_free(void) { // what a finished picture needs is large: gone with the next ordinary one
    drop(&T.nodes); drop(&T.tris); drop(&T.whose); drop(&T.corners); drop(&T.paints); drop(&T.dots); drop(&T.sum); drop(&T.done); drop(&T.items); T.key = 0; T.w = T.h = T.room = 0;
    for (int i = 0; i <= GLOWS * 2; i++) if (T.glow[i]) { wgpuTextureViewRelease(T.glow_v[i]); wgpuTextureRelease(T.glow[i]); T.glow[i] = NULL; }
}
static WGPUBindGroupLayout reach(const char *kinds, uint32_t base) { // u uniform, r read, w read and write, t texture, f one that is only read dot by dot, d plain sampler, s sheet to write
    WGPUBindGroupLayoutEntry e[20]; uint32_t n = 0;
    for (uint32_t i = 0; kinds[i]; i++) {
        if (kinds[i] == '-') continue; e[n] = (WGPUBindGroupLayoutEntry)WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT; e[n].binding = base + i; e[n].visibility = WGPUShaderStage_Compute;
        switch (kinds[i]) {
            case 'u': e[n].buffer.type = WGPUBufferBindingType_Uniform; break;
            case 'r': e[n].buffer.type = WGPUBufferBindingType_ReadOnlyStorage; break;
            case 'w': e[n].buffer.type = WGPUBufferBindingType_Storage; break;
            case 'f': e[n].texture.sampleType = WGPUTextureSampleType_UnfilterableFloat; e[n].texture.viewDimension = WGPUTextureViewDimension_2D; break;
            case 't': e[n].texture.sampleType = WGPUTextureSampleType_Float; e[n].texture.viewDimension = WGPUTextureViewDimension_2D; break;
            case 'd': e[n].sampler.type = WGPUSamplerBindingType_Filtering; break;
            default: e[n].storageTexture.access = WGPUStorageTextureAccess_WriteOnly; e[n].storageTexture.format = WGPUTextureFormat_RGBA16Float; e[n].storageTexture.viewDimension = WGPUTextureViewDimension_2D;
        }
        n++;
    }
    WGPUBindGroupLayoutDescriptor d = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT; d.entryCount = n; d.entries = e; return wgpuDeviceCreateBindGroupLayout(S.dev, &d);
}
static int trace_ready(void) {
    if (T.tried) return T.p[T_COUNT - 1] != NULL;
    T.tried = 1; if (S.slow || !S.can_trace) return 0;
    static const char *name[T_COUNT] = {"trace_cs", "noise_cs", "clean_cs", "bright_cs", "wide_cs", "high_cs", "finish_cs"};
    static const char text[] = {
#embed "stage.wgsl" suffix(,)
#embed "trace.wgsl" suffix(,)
        0};
    WGPUShaderSourceWGSL src = WGPU_SHADER_SOURCE_WGSL_INIT; src.code = sv(text); WGPUShaderModuleDescriptor md = WGPU_SHADER_MODULE_DESCRIPTOR_INIT; md.nextInChain = &src.chain;
    T.mod = wgpuDeviceCreateShaderModule(S.dev, &md); if (!T.mod) return 0;
    T.l_all = reach("urttdurrrrrrwttdf", 0); T.l_blur = reach("ts", 0); T.l_finish = reach("tttttw", 2);
    for (int i = 0; i < T_COUNT; i++) {
        WGPUBindGroupLayout l[2] = {T.l_all, i == T_FINISH ? T.l_finish : T.l_blur}; WGPUPipelineLayoutDescriptor pd = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT; pd.bindGroupLayoutCount = i < T_BRIGHT ? 1 : 2; pd.bindGroupLayouts = l;
        WGPUPipelineLayout pl = wgpuDeviceCreatePipelineLayout(S.dev, &pd); WGPUComputePipelineDescriptor d = WGPU_COMPUTE_PIPELINE_DESCRIPTOR_INIT; d.layout = pl; d.compute.module = T.mod; d.compute.entryPoint = sv(name[i]);
        T.p[i] = wgpuDeviceCreateComputePipeline(S.dev, &d); wgpuPipelineLayoutRelease(pl);
    }
    T.shot = buffer(sizeof(Shot), WGPUBufferUsage_Uniform, NULL); T.view = buffer(VIEW, WGPUBufferUsage_Uniform, NULL);
    return T.p[T_COUNT - 1] != NULL && !atomic_load(&S.broken);
}
// Every mesh and picture the items use, end to end. Kept while the next picture uses the same.
static int gather(const uint32_t *which, size_t n, uint32_t *root) {
    uint64_t key = 1469598103934665603ull; uint32_t *mine = calloc(MESHES, 4), list = 0; uint32_t *id = malloc(MESHES * 4); uint8_t *used = calloc(TEXTURES, 1);
    uint64_t nodes = 0, tris = 0, corners = 0, paints = 0, dots = TEXTURES * 4; int ok = 0; void *a = NULL, *b = NULL, *c = NULL, *d = NULL; if (!mine || !id || !used) goto out;
    for (size_t i = 0; i < n; i++) {
        Mesh *m = which[i] < MESHES ? S.mesh[which[i]] : NULL; if (!m || !m->parts || mine[which[i]]) continue; if (!plant(m)) goto out;
        mine[which[i]] = 1; id[list++] = which[i]; key = (key ^ m->born) * 1099511628211ull; key = (key ^ m->parts) * 1099511628211ull;
    }
    for (uint32_t i = 0; i < list; i++) { Mesh *m = S.mesh[id[i]]; root[id[i]] = (uint32_t)nodes; nodes += m->trees; tris += m->count / 3; corners += m->points; paints += m->parts; }
    if (!list) { root[0] = 0; nodes = tris = corners = paints = 1; }
    T.node_n = (uint32_t)nodes; if (key == T.key) { ok = 1; goto out; }
    if (nodes > 0x7fffffff || corners * CORNER > S.most || tris * 48 > S.most || nodes * 32 > S.most || paints >= 1u << 24) goto out;
    drop(&T.nodes); drop(&T.tris); drop(&T.whose); drop(&T.corners); drop(&T.paints); drop(&T.dots); T.key = 0; T.room = 0;
    Node *no = a = malloc(nodes * sizeof *no); float *tr = b = calloc(tris, 48); uint32_t *wh = c = calloc(tris, 4); uint8_t *pa = d = calloc(paints, PAINT); if (!no || !tr || !wh || !pa) goto out;
    T.corners = buffer(corners * CORNER, WGPUBufferUsage_Storage, NULL); WGPUCommandEncoder e = wgpuDeviceCreateCommandEncoder(S.dev, NULL);
    uint64_t node_at = 0, tri_at = 0, corner_at = 0, paint_at = 0;
    for (uint32_t i = 0; i < list; i++) {
        Mesh *m = S.mesh[id[i]]; uint32_t t = m->count / 3; uint32_t *owner = malloc(t * 4); if (!owner) { wgpuCommandEncoderRelease(e); goto out; } memset(owner, 255, t * 4);
        for (uint32_t k = 0; k < m->parts; k++) {
            Part *p = &m->part[k]; memcpy(pa + (paint_at + k) * PAINT, p->look, SKIN); memcpy(pa + (paint_at + k) * PAINT + SKIN, p->maps, 20); const uint32_t how = (p->look[22] > 0 ? 1 : 0) | (p->flags >> 5 & 3) << 1; memcpy(pa + (paint_at + k) * PAINT + SKIN + 20, &how, 4); for (int j = 0; j < 5; j++) used[p->maps[j]] = 1;
            for (uint32_t j = p->first / 3; j < (p->first + p->count) / 3; j++) owner[j] = (uint32_t)(paint_at + k) | ((p->flags & 15) | (p->flags & 16 && p->look[23] > 0 ? 1 : 0)) << 24; // light leaves thick glass from inside
        }
        for (uint32_t k = 0; k < m->trees; k++) { Node q = m->tree[k]; q.a += (uint32_t)(q.b ? tri_at : node_at); no[node_at + k] = q; }
        for (uint32_t k = 0; k < t; k++) {
            uint32_t j = m->leafs[k]; const uint32_t *o = m->named + j * 3; const float *x = m->at + o[0] * 3, *y = m->at + o[1] * 3, *z = m->at + o[2] * 3; float *q = tr + (tri_at + k) * 12; const int bare = owner[j] == 0xffffffffu;
            for (int g = 0; g < 3; g++) { q[g] = x[g]; q[4 + g] = bare ? 0 : y[g] - x[g]; q[8 + g] = bare ? 0 : z[g] - x[g]; const uint32_t at = (uint32_t)corner_at + o[g]; memcpy(q + 3 + g * 4, &at, 4); } // in no part: never met
            wh[tri_at + k] = bare ? 0 : owner[j];
        }
        free(owner); wgpuCommandEncoderCopyBufferToBuffer(e, m->corners, 0, T.corners, corner_at * CORNER, (uint64_t)m->points * CORNER);
        node_at += m->trees; tri_at += t; corner_at += m->points; paint_at += m->parts;
    }
    uint32_t *table = calloc(TEXTURES, 16); uint32_t small = 0; if (!table) { wgpuCommandEncoderRelease(e); goto out; }
    for (;; small++) { // smaller copies of every picture until all fit
        dots = TEXTURES * 4;
        for (uint32_t i = 2; i < TEXTURES; i++) if (used[i]) { uint32_t w = wgpuTextureGetWidth(S.tex[i]) >> small, h = wgpuTextureGetHeight(S.tex[i]) >> small; w = w ? w : 1; h = h ? h : 1; uint32_t row = (w + 63) & ~63u, *q = table + i * 4; q[0] = (uint32_t)dots; q[1] = w; q[2] = h; q[3] = row; dots += (uint64_t)row * h; }
        if (dots * 4 <= S.most && dots <= 1u << 28) break;
    }
    T.dots = buffer(dots * 4, WGPUBufferUsage_Storage, NULL); wgpuQueueWriteBuffer(S.q, T.dots, 0, table, TEXTURES * 16);
    for (uint32_t i = 2; i < TEXTURES; i++) if (used[i]) {
        uint32_t *q = table + i * 4, last = wgpuTextureGetMipLevelCount(S.tex[i]) - 1; WGPUTexelCopyTextureInfo from = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT; from.texture = S.tex[i]; from.mipLevel = small < last ? small : last;
        WGPUTexelCopyBufferInfo to = WGPU_TEXEL_COPY_BUFFER_INFO_INIT; to.buffer = T.dots; to.layout.offset = (uint64_t)q[0] * 4; to.layout.bytesPerRow = q[3] * 4; to.layout.rowsPerImage = q[2]; WGPUExtent3D x = {q[1], q[2], 1}; wgpuCommandEncoderCopyTextureToBuffer(e, &from, &to, &x);
    }
    free(table); submit(e);
    T.nodes = buffer((nodes + 2 * (uint64_t)(n ? n : 1)) * 32, WGPUBufferUsage_Storage, NULL); T.room = (uint32_t)(n ? n : 1); wgpuQueueWriteBuffer(S.q, T.nodes, 0, no, nodes * 32);
    T.tris = buffer(tris * 48, WGPUBufferUsage_Storage, tr); T.whose = buffer(tris * 4, WGPUBufferUsage_Storage, wh); T.paints = buffer(paints * PAINT, WGPUBufferUsage_Storage, pa); T.key = key; ok = T.nodes && T.tris && T.whose && T.paints && T.dots && T.corners;
out:
    free(mine); free(id); free(used); free(a); free(b); free(c); free(d); return ok;
}
static double seconds(void) { struct timespec t; timespec_get(&t, TIME_UTC); return (double)t.tv_sec + (double)t.tv_nsec * 1e-9; }
static void run(int what, WGPUBindGroup all, WGPUBindGroup more, uint32_t x, uint32_t y, Shot shot) {
    wgpuQueueWriteBuffer(S.q, T.shot, 0, &shot, sizeof shot); WGPUCommandEncoder e = wgpuDeviceCreateCommandEncoder(S.dev, NULL); WGPUComputePassEncoder p = wgpuCommandEncoderBeginComputePass(e, NULL);
    wgpuComputePassEncoderSetPipeline(p, T.p[what]); wgpuComputePassEncoderSetBindGroup(p, 0, all, 0, NULL); if (more) wgpuComputePassEncoderSetBindGroup(p, 1, more, 0, NULL);
    wgpuComputePassEncoderDispatchWorkgroups(p, (x + 7) / 8, (y + 7) / 8, 1); wgpuComputePassEncoderEnd(p); wgpuComputePassEncoderRelease(p); submit(e);
}
// A finished picture of n items. turns: how many samples for each dot. 1 asked, take gives it; 0 trouble; -2 this card can't, or it is too much for it.
int32_t stage_trace(const float *view, size_t nv, const float *items, size_t ni, const uint32_t *which, size_t n, uint32_t w, uint32_t h, uint32_t turns) {
    if (!S.dev || atomic_load(&S.broken) || nv * 4 != VIEW || ni != n * (ITEM / 4) || !w || !h || w > 8192 || h > 8192 || turns > 65536) return 0;
    turns = turns < 2 ? 2 : turns; // two halves
    if (!trace_ready() || (uint64_t)w * h * 48 > S.most) return atomic_load(&S.broken) ? 0 : -2;
    Slot *s = &S.ring[S.next % RING]; if (atomic_load(&s->state) == 1) return -1;
    uint32_t *root = calloc(MESHES, 4), *order = malloc((n + 1) * 4); Box *box = malloc((n + 1) * sizeof *box); float *mine = malloc((n + 1) * ITEM); Node *top = malloc((2 * n + 2) * sizeof *top); int got = 0;
    if (!root || !order || !box || !mine || !top) goto out;
    if (T.room < n) T.key = 0;
    if (!gather(which, n, root)) { got = -2; goto out; }
    memcpy(mine, items, n * ITEM); uint32_t used = 0;
    for (size_t i = 0; i < n; i++) {
        Mesh *m = which[i] < MESHES ? S.mesh[which[i]] : NULL; if (!m || !m->parts) continue; const float *at = items + i * (ITEM / 4); const Node *q = m->tree; Box b = nothing(); memcpy(mine + i * (ITEM / 4) + 28, &root[which[i]], 4);
        for (int c = 0; c < 8; c++) { float p[3] = {c & 1 ? q->hi[0] : q->lo[0], c & 2 ? q->hi[1] : q->lo[1], c & 4 ? q->hi[2] : q->lo[2]}; Box o; for (int k = 0; k < 3; k++) o.lo[k] = o.hi[k] = at[k] * p[0] + at[4 + k] * p[1] + at[8 + k] * p[2] + at[12 + k]; join(&b, &o); }
        box[i] = b; order[used++] = (uint32_t)i;
    }
    uint32_t tops = 1; if (used) tops = tree(box, order, used, 1, top); else { Box b = nothing(); memcpy(top->lo, b.lo, 12); memcpy(top->hi, b.hi, 12); top->a = 0; top->b = 1; }
    for (uint32_t i = 0; i < tops && used; i++) if (top[i].b) { top[i].a = order[top[i].a]; top[i].b = NODE_LEAF; } else top[i].a += T.node_n;
    wgpuQueueWriteBuffer(S.q, T.nodes, (uint64_t)T.node_n * 32, top, tops * 32); wgpuQueueWriteBuffer(S.q, T.view, 0, view, VIEW);
    drop(&T.items); T.items = buffer((n + 1) * ITEM, WGPUBufferUsage_Storage, NULL); if (n) wgpuQueueWriteBuffer(S.q, T.items, 0, mine, n * ITEM);
    const uint32_t row = (w * 4 + 255) & ~255u; const int glows = view[124] > 0;
    if (T.w != w || T.h != h) {
        drop(&T.sum); drop(&T.done); T.sum = buffer((uint64_t)w * h * 48, WGPUBufferUsage_Storage, NULL); T.done = buffer((uint64_t)row * h, WGPUBufferUsage_Storage | WGPUBufferUsage_CopySrc, NULL); T.w = w; T.h = h;
        for (int i = 0; i <= GLOWS * 2; i++) if (T.glow[i]) { wgpuTextureViewRelease(T.glow_v[i]); wgpuTextureRelease(T.glow[i]); T.glow[i] = NULL; }
    }
    if (glows && !T.glow[0]) for (int i = 0; i <= GLOWS * 2; i++) { int half = i ? (i - 1) / 2 + 1 : 1; uint32_t x = w >> half, y = h >> half; T.glow[i] = texture(x ? x : 1, y ? y : 1, WGPUTextureFormat_RGBA16Float, WGPUTextureUsage_TextureBinding | WGPUTextureUsage_StorageBinding, 1, 1); T.glow_v[i] = wgpuTextureCreateView(T.glow[i], NULL); }
    const Sky *sky = sky_in(view); WGPUBindGroup all = group(T.l_all, (Thing[]){{.b = T.view}, {.b = T.items}, {.t = S.room}, {.t = S.fres}, {.s = S.linear}, {.b = T.shot}, {.b = T.nodes}, {.b = T.tris}, {.b = T.whose}, {.b = T.corners}, {.b = T.paints}, {.b = T.dots}, {.b = T.sum}, {.t = sky->v[0]}, {.t = sky->v[1]}, {.s = S.around}, {.t = sky->v[2]}}, 17, 0);
    Shot shot = {.tree = T.node_n, .w = w, .h = h}; uint32_t strip = (1u << 17) / w; strip = strip < 8 ? 8 : strip & ~7u; uint32_t sent = 0; double since = seconds(); const uint32_t half = (turns + 1) / 2;
    WGPUCommandEncoder wipe = wgpuDeviceCreateCommandEncoder(S.dev, NULL); wgpuCommandEncoderClearBuffer(wipe, T.sum, 0, WGPU_WHOLE_SIZE); submit(wipe);
    for (uint32_t t = 0; t < turns + 2 && !atomic_load(&S.broken); t++) for (shot.from = 0; shot.from < h; shot.from += shot.rows) {
        const int what = t < turns ? T_TRACE : t == turns ? T_NOISE : T_CLEAN; shot.turn = t < turns ? t : turns; shot.level = t < turns ? t >= half : half;
        shot.rows = h - shot.from < strip ? h - shot.from : strip; run(what, all, NULL, w, shot.rows, shot);
        if (++sent % 4 == 0) { // never far ahead of the card, and never long at a time, so that the screen keeps moving
            wgpuDevicePoll(S.dev, 1, NULL); const double now = seconds(), each = (now - since) / 4; since = now; if (each > 0.03 && strip > 8) strip = strip / 2 & ~7u; else if (each < 0.01 && strip < h) strip *= 2; if (strip < 8) strip = 8;
        }
    }
    shot.turn = turns;
    if (glows) for (int i = 0; i <= GLOWS * 2; i++) {
        uint32_t from = i < 2 ? 0 : (uint32_t)i - 1; WGPUBindGroup g = group(T.l_blur, (Thing[]){{.t = i ? T.glow_v[from] : S.fres}, {.t = T.glow_v[i]}}, 2, 0); shot.level = i ? (uint32_t)(i - 1) / 2 : 0;
        run(!i ? T_BRIGHT : i % 2 ? T_WIDE : T_HIGH, all, g, wgpuTextureGetWidth(T.glow[i]), wgpuTextureGetHeight(T.glow[i]), shot); wgpuBindGroupRelease(g);
    }
    WGPUTextureView no = S.fres; WGPUBindGroup g = group(T.l_finish, (Thing[]){{.t = glows ? T.glow_v[2] : no}, {.t = glows ? T.glow_v[4] : no}, {.t = glows ? T.glow_v[6] : no}, {.t = glows ? T.glow_v[8] : no}, {.t = glows ? T.glow_v[10] : no}, {.b = T.done}}, 6, 2);
    run(T_FINISH, all, g, w, h, shot); wgpuBindGroupRelease(g); wgpuBindGroupRelease(all);
    WGPUCommandEncoder e = wgpuDeviceCreateCommandEncoder(S.dev, NULL); WGPUBuffer to = slot_for(s, w, h); wgpuCommandEncoderCopyBufferToBuffer(e, T.done, 0, to, 0, (uint64_t)row * h); got = hand_over(s, e);
out:
    free(root); free(order); free(box); free(mine); free(top); return got;
}
