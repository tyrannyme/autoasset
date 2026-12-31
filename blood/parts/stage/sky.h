// A photographed sky: as it is, then ever softer for ever rougher shine, then how much light comes from where.
enum { SKIES = 16, SHINE_W = 512, SHINES = 6 }; // the softest shines are small
typedef struct { WGPUTexture t[3]; WGPUTextureView v[3]; } Sky; // whole, shine, bright
static Sky *sky_at[SKIES];
static uint16_t half_of(float f) {
    f = f > 0 ? f < 65504 ? f : 65504 : 0; union { float f; uint32_t u; } x = {f}; const int e = (int)(x.u >> 23) - 112; // a light is never below nothing, and never more than fits
    if (e <= 0) return e < -10 ? 0 : (uint16_t)(((x.u & 0x7fffff) | 0x800000) >> (14 - e)); return (uint16_t)((uint32_t)e << 10 | (x.u & 0x7fffff) >> 13);
}
static void write_level(WGPUTexture t, uint32_t level, const void *px, uint32_t w, uint32_t h, uint32_t dot) {
    WGPUTexelCopyTextureInfo to = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT; to.texture = t; to.mipLevel = level; WGPUTexelCopyBufferLayout lay = {.offset = 0, .bytesPerRow = w * dot, .rowsPerImage = h}; WGPUExtent3D e = {w, h, 1};
    wgpuQueueWriteTexture(S.q, &to, px, (size_t)w * h * dot, &lay, &e);
}
static void write_half(WGPUTexture t, uint32_t level, const float *px, uint32_t w, uint32_t h, uint16_t *room) {
    for (size_t i = 0; i < (size_t)w * h; i++) { for (int k = 0; k < 3; k++) room[i * 4 + k] = half_of(px[i * 3 + k]); room[i * 4 + 3] = 0x3c00; } write_level(t, level, room, w, h, 8);
}
static void shrink(const float *from, uint32_t fw, uint32_t fh, float *to, uint32_t w, uint32_t h) { // every dot counts by how much of it is inside
    memset(to, 0, (size_t)w * h * 12);
    for (uint32_t y = 0; y < h; y++) { const float a = (float)y * fh / h, b = (float)(y + 1) * fh / h;
        for (uint32_t x = 0; x < w; x++) { const float l = (float)x * fw / w, r = (float)(x + 1) * fw / w; float all = 0, *o = to + (y * w + x) * 3;
            for (uint32_t j = (uint32_t)a; j < fh && j < b; j++) { const float hi = fminf(b, j + 1.0f) - fmaxf(a, j); for (uint32_t i = (uint32_t)l; i < fw && i < r; i++) { const float k = hi * (fminf(r, i + 1.0f) - fmaxf(l, i)); const float *q = from + ((size_t)j * fw + i) * 3; all += k; for (int c = 0; c < 3; c++) o[c] += q[c] * k; } }
            for (int c = 0; c < 3 && all > 0; c++) o[c] /= all;
        } }
}
static void aim(float u, float v, float *d) { const float t = (u - 0.5f) * 6.2831853f, p = v * 3.14159265f; d[0] = sinf(p) * cosf(t); d[1] = cosf(p); d[2] = sinf(p) * sinf(t); }
void stage_drop_sky(uint32_t id) { if (id >= SKIES || !sky_at[id]) return; for (int i = 0; i < 3; i++) { wgpuTextureViewRelease(sky_at[id]->v[i]); wgpuTextureRelease(sky_at[id]->t[i]); } free(sky_at[id]); sky_at[id] = NULL; if (S.g_view) { wgpuBindGroupRelease(S.g_view); S.g_view = NULL; } }
// px: three numbers for each dot, in linear light, the first row straight up. soft: 27 numbers that say how light falls on a dull surface, whichever way it faces.
int32_t stage_sky(const float *px, size_t n, uint32_t w, uint32_t h, float *soft, size_t ns) {
    if (!S.dev || w < 8 || h < 4 || w > 8192 || h > 4096 || n < (size_t)w * h * 3 || ns < 27) return -1;
    int32_t id = 0; while (id < SKIES && sky_at[id]) id++; if (id == SKIES) return -1;
    const uint32_t sw = SHINE_W, sh = SHINE_W / 2; Sky *s = calloc(1, sizeof *s); uint16_t *room = malloc((size_t)(w * h > sw * sh ? w * h : sw * sh) * 8); float *stack[10] = {0}; int ok = s && room; uint32_t levels = 0;
    for (uint32_t x = sw; x >= 2 && ok; x >>= 1) { stack[levels] = malloc((size_t)x * (x / 2) * 12); ok = stack[levels++] != NULL; }
    if (!ok) { free(s); free(room); for (int i = 0; i < 10; i++) free(stack[i]); return -1; }
    const WGPUTextureUsage in = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst; const WGPUTextureFormat RGBA = WGPUTextureFormat_RGBA16Float;
    s->t[0] = texture(w, h, RGBA, in, 1, 1); s->t[1] = texture(sw, sh, RGBA, in, SHINES, 1); s->t[2] = texture(sw, sh, WGPUTextureFormat_R32Float, in, levels + 1, 1); write_half(s->t[0], 0, px, w, h, room);
    shrink(px, w, h, stack[0], sw, sh); for (uint32_t i = 1; i < levels; i++) shrink(stack[i - 1], sw >> (i - 1), sh >> (i - 1), stack[i], sw >> i, sh >> i);
    // shine: what a surface of this roughness mirrors when you look straight along its normal
    write_half(s->t[1], 0, stack[0], sw, sh, room); enum { TAPS_SHINE = 96 };
    for (uint32_t m = 1; m < SHINES; m++) {
        const uint32_t mw = sw >> m, mh = sh >> m; float *o = malloc((size_t)mw * mh * 12), tap[TAPS_SHINE][4]; int taps = 0; if (!o) break; const float a = (float)m / (SHINES - 1) * ((float)m / (SHINES - 1)), a2 = a * a;
        for (int i = 0; i < TAPS_SHINE; i++) {
            const float r = (i + 0.5f) / TAPS_SHINE, c = sqrtf((1 - r) / (1 + (a2 - 1) * r)), q = sqrtf(fmaxf(0, 1 - c * c)), t = i * 2.3999632f, z = 2 * c * c - 1; if (z <= 0) continue;
            const float den = c * c * (a2 - 1) + 1, sure = a2 / (3.14159265f * den * den) / 4; // how likely this way is, so how wide the dots it stands for are
            tap[taps][0] = 2 * c * q * cosf(t); tap[taps][1] = 2 * c * q * sinf(t); tap[taps][2] = z; tap[taps++][3] = fmaxf(0, 0.5f * log2f(1 / (TAPS_SHINE * sure) / (4 * 3.14159265f / (sw * sh))) + 1);
        }
        for (uint32_t y = 0; y < mh; y++) for (uint32_t x = 0; x < mw; x++) {
            float d[3], u[3], f[3], *to = o + (y * mw + x) * 3, all = 0; aim((x + 0.5f) / mw, (y + 0.5f) / mh, d); to[0] = to[1] = to[2] = 0;
            const float up[3] = {fabsf(d[1]) < 0.99f ? 0 : 1, fabsf(d[1]) < 0.99f ? 1 : 0, 0}; u[0] = up[1] * d[2] - up[2] * d[1]; u[1] = up[2] * d[0] - up[0] * d[2]; u[2] = up[0] * d[1] - up[1] * d[0]; const float l = 1 / sqrtf(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]); for (int k = 0; k < 3; k++) u[k] *= l;
            f[0] = d[1] * u[2] - d[2] * u[1]; f[1] = d[2] * u[0] - d[0] * u[2]; f[2] = d[0] * u[1] - d[1] * u[0];
            for (int i = 0; i < taps; i++) {
                const float *t = tap[i]; float g[3]; for (int k = 0; k < 3; k++) g[k] = u[k] * t[0] + f[k] * t[1] + d[k] * t[2]; uint32_t lod = (uint32_t)(t[3] + 0.5f); if (lod >= levels) lod = levels - 1; const uint32_t lw = sw >> lod, lh = sh >> lod;
                const float px_ = (atan2f(g[2], g[0]) / 6.2831853f + 0.5f) * lw - 0.5f + lw, py = acosf(fmaxf(-1, fminf(1, g[1]))) / 3.14159265f * lh - 0.5f; const float ix = floorf(px_), iy = floorf(py), kx = px_ - ix, ky = py - iy;
                for (int j = 0; j < 2; j++) for (int e = 0; e < 2; e++) { const uint32_t cx = ((uint32_t)ix + (uint32_t)e) % lw; const int yy = (int)iy + j; const uint32_t cy = yy < 0 ? 0 : (uint32_t)yy >= lh ? lh - 1 : (uint32_t)yy; const float k = t[2] * (e ? kx : 1 - kx) * (j ? ky : 1 - ky); const float *q = stack[lod] + ((size_t)cy * lw + cx) * 3; for (int c = 0; c < 3; c++) to[c] += q[c] * k; }
                all += t[2];
            }
            for (int k = 0; k < 3; k++) to[k] /= all;
        }
        write_half(s->t[1], m, o, mw, mh, room); free(o);
    }
    // dull: nine soft shapes hold all that a dull surface sees of it
    memset(soft, 0, 27 * 4); const uint32_t qw = sw >> 2, qh = sh >> 2;
    for (uint32_t y = 0; y < qh; y++) for (uint32_t x = 0; x < qw; x++) {
        float d[3]; aim((x + 0.5f) / qw, (y + 0.5f) / qh, d); const float part = 6.2831853f / qw * (3.14159265f / qh) * sinf((y + 0.5f) / qh * 3.14159265f) / 3.14159265f; const float *q = stack[2] + (y * qw + x) * 3;
        const float b[9] = {0.282095f * 0.282095f * 3.14159265f, 0.488603f * 0.488603f * 2.0943951f * d[1], 0.488603f * 0.488603f * 2.0943951f * d[2], 0.488603f * 0.488603f * 2.0943951f * d[0], 1.092548f * 1.092548f * 0.785398f * d[0] * d[1], 1.092548f * 1.092548f * 0.785398f * d[1] * d[2], 0.315392f * 0.315392f * 0.785398f * (3 * d[2] * d[2] - 1), 1.092548f * 1.092548f * 0.785398f * d[0] * d[2], 0.546274f * 0.546274f * 0.785398f * (d[0] * d[0] - d[1] * d[1])};
        for (int i = 0; i < 9; i++) for (int k = 0; k < 3; k++) soft[i * 3 + k] += q[k] * b[i] * part;
    }
    // bright: how much light each dot sends, then the sums of four, down to one
    float *sum = stack[0]; for (uint32_t y = 0; y < sh; y++) { const float s_ = sinf((y + 0.5f) / sh * 3.14159265f); for (uint32_t x = 0; x < sw; x++) { const float *q = stack[0] + ((size_t)y * sw + x) * 3; sum[(size_t)y * sw + x] = (fmaxf(q[0], 0) * 0.2126f + fmaxf(q[1], 0) * 0.7152f + fmaxf(q[2], 0) * 0.0722f) * s_; } }
    for (uint32_t m = 0, x = sw, y = sh; m <= levels; m++) {
        write_level(s->t[2], m, sum, x, y, 4); const uint32_t nx = x > 1 ? x / 2 : 1, ny = y > 1 ? y / 2 : 1;
        for (uint32_t j = 0; j < ny && x > 1; j++) for (uint32_t i = 0; i < nx; i++) sum[j * nx + i] = y > 1 ? sum[j * 2 * x + i * 2] + sum[j * 2 * x + i * 2 + 1] + sum[(j * 2 + 1) * x + i * 2] + sum[(j * 2 + 1) * x + i * 2 + 1] : sum[i * 2] + sum[i * 2 + 1];
        x = nx; y = ny;
    }
    free(room); for (int i = 0; i < 10; i++) free(stack[i]); for (int i = 0; i < 3; i++) s->v[i] = wgpuTextureCreateView(s->t[i], NULL); sky_at[id] = s; return id;
}
static const Sky *sky_in(const float *view) { static Sky none; const int id = (int)view[339] - 1; if (id >= 0 && id < SKIES && sky_at[id]) return sky_at[id]; for (int i = 0; i < 3; i++) none.v[i] = S.fres; return &none; }
// What every picture starts with: the view, the items, the room, the shine table, a sampler, the sky, what metal mirrors, and what walls give back of the lamps.
static WGPUBindGroup seen(WGPUBuffer view, uint64_t at, const Sky *k, WGPUTextureView cube, WGPUTextureView fill) {
    return group(S.l_view, (Thing[]){{.b = view, .at = at, .size = VIEW}, {.b = S.items}, {.t = S.room}, {.t = S.fres}, {.s = S.linear}, {0}, {0}, {0}, {0}, {0}, {0}, {0}, {0}, {.t = k->v[0]}, {.t = k->v[1]}, {.s = S.around}, {.t = cube}, {.t = fill}}, 18, 0);
}
