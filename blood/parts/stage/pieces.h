// One index buffer for the outline. Keep the mesh's vertex buffer alive independently.
static uint32_t root(uint32_t *parent, uint32_t n) {
    while (parent[n] != n) { parent[n] = parent[parent[n]]; n = parent[n]; }
    return n;
}
// Exact positions join triangles across UV and normal seams, including signed zero.
int32_t stage_pieces(uint32_t id, const uint32_t *triangles, size_t n, uint32_t *out, size_t count) {
    Mesh *m = id < MESHES ? S.mesh[id] : NULL;
    if (!m || !m->named || !count || count != (n ? n : m->count/3) || count > UINT32_MAX/3) return 0;
    for (size_t i=0; i<n; ++i) if (triangles[i] >= m->count/3) return 0;
    size_t cap = 1;
    while (cap < 6ull*count) cap *= 2;
    uint32_t *seen = calloc(cap, sizeof *seen), *names = calloc(count, sizeof *names);
    if (!seen || !names) { free(seen); free(names); return 0; }
    for (uint32_t i=0; i<count; ++i) out[i]=i;
    for (uint32_t i=0; i<count*3; ++i) {
        uint32_t corner = n ? 3*triangles[i/3]+i%3 : i;
        float *p = m->at + 3ull*m->named[corner];
        uint32_t hash = 2166136261u;
        for (int j=0; j<3; ++j) {
            uint32_t bits = 0;
            if (p[j] != 0) memcpy(&bits, p+j, 4);
            hash = (hash ^ bits) * 16777619u;
        }
        size_t k = (hash ^ (hash>>16)) & (cap-1);
        while (seen[k]) {
            uint32_t old = seen[k]-1;
            uint32_t other = n ? 3*triangles[old/3]+old%3 : old;
            float *q = m->at + 3ull*m->named[other];
            if (p[0]==q[0] && p[1]==q[1] && p[2]==q[2]) {
                out[root(out, i/3)] = root(out, old/3);
                break;
            }
            k = (k+1)&(cap-1);
        }
        if (!seen[k]) seen[k]=i+1;
    }
    uint32_t total = 0;
    for (uint32_t i=0; i<count; ++i) {
        uint32_t r=root(out,i);
        if (!names[r]) names[r]=++total;
    }
    for (uint32_t i=0; i<count; ++i) out[i]=root(out,i);
    for (uint32_t i=0; i<count; ++i) out[i]=names[out[i]];
    free(seen); free(names);
    return 1;
}

int32_t stage_subset(uint32_t id, const uint32_t *triangles, size_t n) {
    Mesh *m = id < MESHES ? S.mesh[id] : NULL;
    if (!m || !m->named || !n || n>m->count/3) return -1;
    uint32_t k=0; while (k<MESHES && S.mesh[k]) ++k;
    if (k==MESHES) return -1;
    uint32_t *indices=malloc(n*12);
    if (!indices) return -1;
    for (size_t i=0; i<n; ++i) {
        if (triangles[i]>=m->count/3) { free(indices); return -1; }
        memcpy(indices+i*3, m->named+triangles[i]*3, 12);
    }
    Mesh *part=calloc(1,sizeof *part);
    if (part) part->order=buffer(n*12,WGPUBufferUsage_Index,indices);
    free(indices);
    if (!part || !part->order) { free(part); return -1; }
    part->count=n*3; part->corners=m->corners; wgpuBufferAddRef(part->corners);
    S.mesh[k]=part;
    return (int32_t)k;
}
