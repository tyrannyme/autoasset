// What Autoasset needs from ufbx, as a few plain calls, so Blood doesn't have to know ufbx's large structs.
#include "ufbx.h"
#include <string.h>

ufbx_scene *aa_fbx_load(const void *data, size_t size) {
    ufbx_load_opts o = {0};
    o.temp_allocator.memory_limit = (size_t)2 << 30;
    o.result_allocator.memory_limit = (size_t)2 << 30;
    o.target_axes = ufbx_axes_right_handed_y_up;
    o.space_conversion = UFBX_SPACE_CONVERSION_ADJUST_TRANSFORMS;
    o.generate_missing_normals = true;
    o.ignore_animation = true;
    o.file_format = UFBX_FILE_FORMAT_FBX;
    ufbx_error e;
    return ufbx_load_memory(data, size, &o, &e);
}
void aa_fbx_counts(const ufbx_scene *s, uint64_t *out) {
    out[0] = out[1] = 0;
    bool any = false;
    for (size_t i = 0; i < s->nodes.count; i++) any |= s->nodes.data[i]->mesh && s->nodes.data[i]->visible;
    for (size_t i = 0; i < s->nodes.count; i++) {
        ufbx_node *n = s->nodes.data[i];
        if (!n->mesh || (any && !n->visible)) continue;
        out[0] += n->mesh->num_triangles;
        out[1] += n->mesh->num_vertices;
    }
    out[2] = s->meshes.count; out[3] = s->materials.count; out[4] = s->anim_stacks.count; out[5] = s->bones.count;
}
void aa_fbx_free(ufbx_scene *s) { ufbx_free_scene(s); }
