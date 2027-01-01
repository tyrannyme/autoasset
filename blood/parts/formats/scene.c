// The Blood wrapper owns each context until release. All paths
// are returned to the caller as data. Neither loader is given a filesystem
// path.
#include "vendor/cgltf.h"
#include "vendor/ufbx.h"
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
  cgltf_data *g;
  ufbx_scene *u;
  size_t triangles, vertices;
  int inspection;
  int still; // as the meshes were before they hung on their bones
  float *normals; // tightly packed when sampling a clip
  size_t *seen, room; // where an indexed point was first expanded in this primitive
  float *attributes; // normal xyz, uv, rgba per triangle corner during expansion
} preview;
static int external(const char *s) { return s && *s && strncmp(s, "data:", 5); }
void studio_release(uint64_t key) {
  preview *p = (preview *)(uintptr_t)key;
  if (p->g)
    cgltf_free(p->g);
  if (p->u)
    ufbx_free_scene(p->u);
  free(p->seen);
  free(p);
}
static int attach(cgltf_buffer *b, const uint8_t *data, size_t n) {
  if (b->data || !b->size || b->size > n || !data)
    return 0;
  b->data = malloc(b->size);
  if (!b->data)
    return 0;
  memcpy(b->data, data, b->size);
  b->data_free_method = cgltf_data_free_method_memory_free;
  return 1;
}
// cgltf rejects a second parent during parse. Check for cycles even in
// disconnected nodes before returning names or following any parent chain.
static int parse_gltf(const uint8_t *src, size_t n, cgltf_data **out) {
  cgltf_options opt = {0};
  opt.allow_overlapping_roots = 1;
  if (cgltf_parse(&opt, src, n, out) != cgltf_result_success)
    return 0;
  cgltf_data *d = *out;
  if (!d->nodes_count)
    return 1;
  unsigned char *state = calloc(d->nodes_count, 1);
  if (!state)
    return 0;
  for (size_t i = 0; i < d->nodes_count; ++i) {
    cgltf_node *node = d->nodes + i;
    while (node && !state[node - d->nodes]) {
      state[node - d->nodes] = 1;
      node = node->parent;
    }
    if (node && state[node - d->nodes] == 1) {
      free(state);
      return 0;
    }
    node = d->nodes + i;
    while (node && state[node - d->nodes] == 1) {
      state[node - d->nodes] = 2;
      node = node->parent;
    }
  }
  free(state);
  return 1;
}
uint64_t studio_open_scene(int kind, const uint8_t *data, size_t n,
                           const uint8_t *mtl, size_t m) {
  preview *p = calloc(1, sizeof(*p));
  if (!p || !n) {
    free(p);
    return 0;
  }
  if (kind == 0) {
    if (!parse_gltf(data, n, &p->g))
      goto error;
    cgltf_data *d = p->g;
    if (d->bin && d->buffers_count && !d->buffers[0].uri &&
        !attach(d->buffers, d->bin, d->bin_size))
      goto error;
    d->bin = NULL;
  } else {
    ufbx_load_opts o = {0};
    o.file_format = kind == 1 ? UFBX_FILE_FORMAT_OBJ : UFBX_FILE_FORMAT_FBX;
    if (kind == 3) { // FBX material and texture names only.
      o.ignore_geometry = true;
      o.ignore_animation = true;
      o.ignore_embedded = true;
    }
    o.temp_allocator.memory_limit = 256u << 20;
    o.result_allocator.memory_limit = 512u << 20;
    // Meshes hang on their bones as the file stands, like the rigid parts do.
    o.evaluate_skinning = kind == 2;
    if (kind == 1 && m) {
      o.obj_mtl_data.data = mtl;
      o.obj_mtl_data.size = m;
    }
    p->u = ufbx_load_memory(data, n, &o, NULL);
    if (!p->u)
      goto error;
  }
  return (uintptr_t)p;
error:
  studio_release((uintptr_t)p);
  return 0;
}
int studio_attach(uint64_t key, size_t i, const uint8_t *data, size_t n) {
  cgltf_data *d = ((preview *)(uintptr_t)key)->g;
  return d && i < d->buffers_count && external(d->buffers[i].uri) &&
         attach(&d->buffers[i], data, n);
}
static const char *texture_name(ufbx_string relative, ufbx_string file,
                                ufbx_string absolute) {
  return relative.length ? relative.data
         : file.length   ? file.data
                         : absolute.data;
}
static const char *scene_name(preview *p, int field, size_t i) {
  if (p->g) {
    cgltf_data *g = p->g;
    if (field == 0)
      return i < g->buffers_count ? g->buffers[i].uri : NULL;
    if (field == 1)
      return i < g->images_count ? g->images[i].uri : NULL;
    if (i >= g->materials_count)
      return NULL;
    cgltf_material *m = g->materials + i;
    if (field == 2)
      return m->name;
    cgltf_texture *t = m->pbr_metallic_roughness.base_color_texture.texture;
    if (!t)
      return NULL;
    cgltf_image *image = t->image        ? t->image
                         : t->webp_image ? t->webp_image
                                         : t->basisu_image;
    return image ? image->uri : NULL;
  }
  ufbx_scene *u = p->u;
  if (field == 1 && i < u->texture_files.count) {
    ufbx_texture_file *t = &u->texture_files.data[i];
    return t->content.size ? NULL
                           : texture_name(t->relative_filename, t->filename,
                                          t->absolute_filename);
  }
  if (i >= u->materials.count)
    return NULL;
  ufbx_material *m = u->materials.data[i];
  if (field == 2)
    return m->name.data;
  ufbx_texture *t = m->pbr.base_color.texture;
  if (!t)
    t = m->fbx.diffuse_color.texture;
  return t && !t->content.size ? texture_name(t->relative_filename, t->filename,
                                              t->absolute_filename)
                               : NULL;
}
size_t studio_resources(uint64_t key, int field) {
  preview *p = (preview *)(uintptr_t)key;
  if (field == 0)
    return p->g ? p->g->buffers_count : 0;
  if (field == 2)
    return p->g ? p->g->materials_count : p->u->materials.count;
  if (field == 4)
    return p->u ? p->u->textures.count : 0;
  return p->g ? p->g->images_count : p->u->texture_files.count;
}
size_t studio_name(uint64_t key, int field, size_t i, uint8_t *dst,
                   size_t cap) {
  preview *p = (preview *)(uintptr_t)key;
  if (field == 5) {
    if (p->g) {
      if (i >= p->g->animations_count || !p->g->animations[i].name) return 0;
      const char *name = p->g->animations[i].name;
      size_t n = strlen(name);
      if (n <= cap) memcpy(dst, name, n);
      return n;
    }
    if (i >= p->u->anim_stacks.count) return 0;
    ufbx_string name = p->u->anim_stacks.data[i]->name;
    if (name.length && name.length <= cap) memcpy(dst, name.data, name.length);
    return name.length;
  }
  if (field == 4) {
    // Keep each FBX texture object, including repeats and embedded files.
    if (!p->u || i >= p->u->textures.count)
      return 0;
    const ufbx_texture *t = p->u->textures.data[i];
    if (t->type != UFBX_TEXTURE_FILE)
      return 0;
    ufbx_string path = t->relative_filename.length ? t->relative_filename
                                                   : t->absolute_filename;
    if (path.length && path.length <= cap)
      memcpy(dst, path.data, path.length);
    return path.length;
  }
  const char *name = scene_name(p, field, i);
  if (!name || (field != 2 && !external(name)))
    return 0;
  size_t n = strlen(name);
  if (n <= cap)
    memcpy(dst, name, n);
  return n;
}
int studio_color(uint64_t key, size_t i, float *out, size_t n) {
  preview *p = (preview *)(uintptr_t)key;
  if (n < 4)
    return 0;
  for (int k = 0; k < 4; k++)
    out[k] = 1;
  if (p->g && i < p->g->materials_count) {
    cgltf_material *m = &p->g->materials[i];
    if (m->has_pbr_metallic_roughness)
      memcpy(out, m->pbr_metallic_roughness.base_color_factor,
             4 * sizeof(float));
    if (m->has_pbr_specular_glossiness)
      memcpy(out, m->pbr_specular_glossiness.diffuse_factor, 4 * sizeof(float));
    return 1;
  }
  if (p->u && i < p->u->materials.count) {
    ufbx_material *m = p->u->materials.data[i];
    ufbx_material_map *c = &m->pbr.base_color;
    if (!c->has_value)
      c = &m->fbx.diffuse_color;
    if (c->has_value) {
      out[0] = c->value_vec3.x;
      out[1] = c->value_vec3.y;
      out[2] = c->value_vec3.z;
    }
    if (m->pbr.opacity.has_value)
      out[3] = m->pbr.opacity.value_real;
    return 1;
  }
  return 0;
}

// Count first, then fill exact-size Blood vectors. Vertex totals count source
// vertices per mesh instance, independent of the number of index references.
static int count(preview *p, size_t triangles, size_t vertices,
                 size_t instances) {
  if (!instances || triangles > (SIZE_MAX - p->triangles) / instances ||
      vertices > (SIZE_MAX - p->vertices) / instances)
    return 0;
  p->triangles += triangles * instances;
  p->vertices += vertices * instances;
  return 1;
}
static int instance_transform(cgltf_node *node, size_t idx, float *mat) {
  // Reuse cgltf's parent chain for EXT_mesh_gpu_instancing's local TRS.
  cgltf_node x = {0};
  x.parent = node;
  x.rotation[3] = 1;
  x.scale[0] = x.scale[1] = x.scale[2] = 1;
  cgltf_mesh_gpu_instancing gpu = node->mesh_gpu_instancing;
  for (size_t i = 0; i < gpu.attributes_count; i++) {
    cgltf_attribute attr = gpu.attributes[i];
    if (!attr.name)
      return 0;
    float *dst = !strcmp(attr.name, "TRANSLATION") ? x.translation
                 : !strcmp(attr.name, "ROTATION")  ? x.rotation
                 : !strcmp(attr.name, "SCALE")     ? x.scale
                                                   : NULL;
    if (!dst)
      continue;
    size_t n = dst == x.rotation ? 4 : 3;
    if (cgltf_num_components(attr.data->type) != n ||
        !cgltf_accessor_read_float(attr.data, idx, dst, n))
      return 0;
  }
  cgltf_node_transform_world(&x, mat);
  return 1;
}
// Inverse transpose up to scale. The renderer normalizes after interpolation.
static void normal(float *out, const float *w, const float *n) {
  float det = w[0]*(w[5]*w[10]-w[6]*w[9]) +
              w[1]*(w[6]*w[8]-w[4]*w[10]) +
              w[2]*(w[4]*w[9]-w[5]*w[8]);
  for (int i = 0; i < 3; i++) {
    int j = (i + 1) % 3, k = (i + 2) % 3;
    out[i] = n[0]*(w[4+j]*w[8+k]-w[8+j]*w[4+k])
           + n[1]*(w[8+j]*w[k]-w[j]*w[8+k])
           + n[2]*(w[j]*w[4+k]-w[4+j]*w[k]);
    if (det < 0) out[i] = -out[i];
  }
}

// How a material's picture is to be drawn when it is shown larger than it is:
// 1 with its dots as squares, 2 smooth, 0 the file doesn't say.
int32_t studio_dots(uint64_t key, size_t i) {
  preview *p = (preview *)(uintptr_t)key;
  if (!p->g || i >= p->g->materials_count)
    return 0;
  cgltf_texture *t = p->g->materials[i].pbr_metallic_roughness.base_color_texture.texture;
  if (!t || !t->sampler)
    return 0;
  return t->sampler->mag_filter == cgltf_filter_type_nearest  ? 1
         : t->sampler->mag_filter == cgltf_filter_type_linear ? 2
                                                              : 0;
}

size_t studio_image(uint64_t key, size_t i, uint8_t *out, size_t cap) {
  preview *p = (preview *)(uintptr_t)key;
  const void *data = NULL;
  size_t size = 0;
  if (p->g && i < p->g->materials_count) {
    cgltf_texture *t = p->g->materials[i].pbr_metallic_roughness.base_color_texture.texture;
    if (!t) return 0;
    cgltf_image *image = t->image ? t->image : t->webp_image;
    if (!image) return 0;
    cgltf_buffer_view *v = image->buffer_view;
    if (v && v->buffer && v->buffer->data && v->offset <= v->buffer->size &&
        v->size <= v->buffer->size - v->offset) {
      data = (const uint8_t *)v->buffer->data + v->offset;
      size = v->size;
    } else if (image->uri && !strncmp(image->uri, "data:", 5)) {
      data = image->uri;
      size = strlen(image->uri);
    }
  } else if (p->u && i < p->u->materials.count) {
    ufbx_material *m = p->u->materials.data[i];
    ufbx_texture *t = m->pbr.base_color.texture;
    if (!t) t = m->fbx.diffuse_color.texture;
    if (!t) return 0;
    data = t->content.data;
    size = t->content.size;
  }
  if (!data) return 0;
  if (size && size <= cap) memcpy(out, data, size);
  return size;
}

// Where a skin's joints put one corner: the weighted sum of their matrices.
// 0 when the corner hangs on nothing, and then its mesh's own place counts.
static int hung(const cgltf_skin *s, const float *bones, const cgltf_accessor *joints,
                const cgltf_accessor *weights, size_t v, float *w) {
  cgltf_uint j[4];
  float share[4], sum = 0;
  if (v >= joints->count || v >= weights->count ||
      !cgltf_accessor_read_uint(joints, v, j, 4) ||
      !cgltf_accessor_read_float(weights, v, share, 4))
    return 0;
  for (int i = 0; i < 4; i++)
    if (share[i] > 0 && j[i] < s->joints_count) sum += share[i];
  if (!(sum > 0)) return 0;
  memset(w, 0, 16 * sizeof(*w));
  for (int i = 0; i < 4; i++)
    if (share[i] > 0 && j[i] < s->joints_count)
      for (int k = 0; k < 16; k++) w[k] += bones[16 * j[i] + k] * share[i] / sum;
  return 1;
}
// Each joint's place now, from where the mesh was when it was bound to it.
static float *bones_of(const cgltf_skin *s) {
  const cgltf_accessor *bind = s->inverse_bind_matrices;
  if (bind && (bind->type != cgltf_type_mat4 || bind->count < s->joints_count))
    return NULL;
  if (s->joints_count > SIZE_MAX / (16 * sizeof(float))) return NULL;
  float *out = malloc(s->joints_count * 16 * sizeof(*out));
  for (size_t i = 0; out && i < s->joints_count; i++) {
    float a[16], b[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    cgltf_node_transform_world(s->joints[i], a);
    if (bind && !cgltf_accessor_read_float(bind, i, b, 16)) {
      free(out);
      return NULL;
    }
    for (int c = 0; c < 4; c++)
      for (int r = 0; r < 4; r++)
        out[16 * i + 4 * c + r] = a[r] * b[4 * c] + a[4 + r] * b[4 * c + 1] +
                                  a[8 + r] * b[4 * c + 2] + a[12 + r] * b[4 * c + 3];
  }
  return out;
}

// Morph in mesh space, before skinning. Node weights override mesh defaults.
static void morph(const cgltf_node *node, const cgltf_primitive *prim, size_t v,
                  cgltf_attribute_type kind, float *value) {
  const float *weights = node->weights ? node->weights : node->mesh->weights;
  if (!weights) return;
  for (size_t i = 0; i < prim->targets_count; ++i) {
    if (!weights[i]) continue;
    const cgltf_morph_target *target = &prim->targets[i];
    for (size_t j = 0; j < target->attributes_count; ++j) {
      cgltf_attribute *a = target->attributes+j;
      float delta[3];
      if (a->type != kind || a->data->type != cgltf_type_vec3 ||
          !cgltf_accessor_read_float(a->data,v,delta,3)) continue;
      for (int k = 0; k < 3; ++k) value[k] += weights[i]*delta[k];
    }
  }
}

static int draw_parts(preview *p, cgltf_node *node, const float *bones, float *xyz,
                      uint32_t *ids, size_t *at) {
  if (node->has_mesh_gpu_instancing &&
      !node->mesh_gpu_instancing.attributes_count)
    return 0;
  size_t copies = node->has_mesh_gpu_instancing
                      ? node->mesh_gpu_instancing.attributes[0].data->count
                      : 1;
  cgltf_mesh *mesh = node->mesh;
  for (size_t q = 0; q < mesh->primitives_count; q++) {
    cgltf_primitive *prim = &mesh->primitives[q];
    const cgltf_accessor *a =
        cgltf_find_accessor(prim, cgltf_attribute_type_position, 0);
    cgltf_primitive_type mode = prim->type;
    if (mode != cgltf_primitive_type_triangles &&
        mode != cgltf_primitive_type_triangle_fan &&
        mode != cgltf_primitive_type_triangle_strip)
      continue;
    if (!a || (!p->inspection && (a->type != cgltf_type_vec3 ||
                                  prim->has_draco_mesh_compression)))
      return 0;
    size_t n = prim->indices ? prim->indices->count : a->count;
    if (!p->inspection &&
        (n < 3 || (mode == cgltf_primitive_type_triangles && n % 3)))
      return 0;
    size_t faces =
        mode == cgltf_primitive_type_triangles ? n / 3 : (n >= 3 ? n - 2 : 0);
    if (!xyz) {
      if (!count(p, faces, a->count, copies))
        return 0;
      continue;
    }
    const cgltf_accessor *normals = cgltf_find_accessor(prim, cgltf_attribute_type_normal, 0);
    int set = prim->material ? prim->material->pbr_metallic_roughness.base_color_texture.texcoord : 0;
    const cgltf_accessor *uv = cgltf_find_accessor(prim, cgltf_attribute_type_texcoord, set);
    const cgltf_accessor *color = cgltf_find_accessor(prim, cgltf_attribute_type_color, 0);
    const cgltf_accessor *joints = bones ? cgltf_find_accessor(prim, cgltf_attribute_type_joints, 0) : NULL;
    const cgltf_accessor *weights = bones ? cgltf_find_accessor(prim, cgltf_attribute_type_weights, 0) : NULL;
    int hangs = joints && weights && joints->type == cgltf_type_vec4 && weights->type == cgltf_type_vec4;
    for (size_t j = 0; j < copies; j++) {
      int reuse = p->normals && prim->indices && a->count <= n;
      if (reuse && a->count > p->room) {
        size_t *seen = realloc(p->seen, a->count*sizeof(size_t));
        if (!seen) return 0;
        p->seen = seen; p->room = a->count;
      }
      if (reuse) memset(p->seen,0,a->count*sizeof(size_t));
      float place[16], held[16];
      if (node->has_mesh_gpu_instancing) {
        if (!instance_transform(node, j, place))
          return 0;
      } else
        cgltf_node_transform_world(node, place);
      for (size_t f = 0; f < faces; f++) {
        if (ids) ids[*at] = prim->material ? (uint32_t)(prim->material - p->g->materials)
                                  : UINT32_MAX;
        for (size_t k = 0; k < 3; k++) {
          size_t t = 3 * f + k;
          if (mode == cgltf_primitive_type_triangle_fan)
            t = k ? f + k : 0;
          if (mode == cgltf_primitive_type_triangle_strip)
            t = f + ((f & 1) && k < 2 ? 1 - k : k);
          size_t v =
              prim->indices ? cgltf_accessor_read_index(prim->indices, t) : t;
          if (v >= a->count) return 0;
          size_t off = 9*(*at) + 3*k;
          if (reuse && p->seen[v]) {
            memcpy(xyz+off,xyz+p->seen[v]-1,12);
            memcpy(p->normals+off,p->normals+p->seen[v]-1,12);
            continue;
          }
          if (reuse) p->seen[v] = off+1;
          float a3[3];
          if (!cgltf_accessor_read_float(a, v, a3, 3)) return 0;
          if (prim->targets_count) morph(node,prim,v,cgltf_attribute_type_position,a3);
          const float *w = hangs && hung(node->skin, bones, joints, weights, v, held) ? held : place;
          if (p->attributes || p->normals) {
            float *dst = p->normals ? p->normals+off : p->attributes + 27*(*at) + 9*k;
            float n3[3];
            if (normals && normals->type == cgltf_type_vec3 && v < normals->count && cgltf_accessor_read_float(normals,v,n3,3)) {
              if (prim->targets_count) morph(node,prim,v,cgltf_attribute_type_normal,n3);
              normal(dst,w,n3);
            }
          }
          if (p->attributes) {
            float *dst = p->attributes + 27*(*at) + 9*k;
            if (uv && v < uv->count) cgltf_accessor_read_float(uv,v,dst+3,2);
            dst[5] = dst[6] = dst[7] = dst[8] = 1;
            if (color && v < color->count) {
              cgltf_accessor_read_float(color,v,dst+5,4);
              if (color->type == cgltf_type_vec3) dst[8] = 1;
            }
          }
          for (size_t r = 0; r < 3; r++)
            xyz[9 * (*at) + 3 * k + r] =
                w[r] * a3[0] + w[4 + r] * a3[1] + w[8 + r] * a3[2] + w[12 + r];
        }
        ++*at;
      }
    }
  }
  return 1;
}
static int draw_mesh(preview *p, cgltf_node *node, float *xyz, uint32_t *ids,
                     size_t *at) {
  float *bones = NULL;
  if (xyz && node->skin && node->skin->joints_count && !p->still) {
    bones = bones_of(node->skin);
    if (!bones) return 0;
  }
  int ok = draw_parts(p, node, bones, xyz, ids, at);
  free(bones);
  return ok;
}
// Walk each declared root independently. Some exporters put descendants
// in the root list as well, which creates an extra instance for each path.
static int walk_root(preview *p, cgltf_node *root, float *xyz, uint32_t *ids,
                     size_t *written, size_t *budget) {
  struct frame {
    cgltf_node *node;
    size_t next;
  } path[256];
  path[0] = (struct frame){root, 0};
  size_t depth = 1;
  while (depth) {
    struct frame *at = &path[depth - 1];
    cgltf_node *node = at->node;
    if (!at->next) {
      size_t instances = 1;
      if (node->has_mesh_gpu_instancing) {
        if (!node->mesh_gpu_instancing.attributes_count)
          return 0;
        instances = node->mesh_gpu_instancing.attributes[0].data->count;
      }
      if (!instances || instances > *budget)
        return 0;
      *budget -= instances;
      if (node->mesh && !draw_mesh(p, node, xyz, ids, written))
        return 0;
    }
    if (at->next == node->children_count) {
      depth--;
      continue;
    }
    if (depth == 256)
      return 0;
    path[depth++] = (struct frame){node->children[at->next++], 0};
  }
  return 1;
}
static int draw_gltf(preview *p, float *xyz, uint32_t *ids) {
  cgltf_data *d = p->g;
  cgltf_scene *active = d->scene          ? d->scene
                        : d->scenes_count ? d->scenes
                                          : NULL;
  size_t at = 0;
  if (active) {
    size_t budget = 1000000;
    for (size_t i = 0; i < active->nodes_count; ++i) {
      // The graph belongs to this call. Bound cgltf's world transform (also
      // used by GPU instances) at this root, then restore it for other paths.
      cgltf_node *root = active->nodes[i], *parent = root->parent;
      root->parent = NULL;
      int ok = walk_root(p, root, xyz, ids, &at, &budget);
      root->parent = parent;
      if (!ok)
        return 0;
    }
    return !xyz || at == p->triangles;
  }
  if (!d->nodes_count) {
    for (size_t i = 0; i < d->meshes_count; i++) {
      cgltf_node node = {0};
      node.mesh = d->meshes + i;
      node.scale[0] = node.scale[1] = node.scale[2] = node.rotation[3] = 1;
      if (!draw_mesh(p, &node, xyz, ids, &at))
        return 0;
    }
  }
  for (size_t i = 0; i < d->nodes_count; i++) {
    cgltf_node *node = &d->nodes[i];
    if (node->mesh && !draw_mesh(p, node, xyz, ids, &at))
      return 0;
  }
  return !xyz || at == p->triangles;
}

int studio_counts(uint64_t key, uint64_t *info, size_t fields) {
  if (fields < 6)
    return 0;
  preview *p = (preview *)(uintptr_t)key;
  p->triangles = p->vertices = 0;
  if (p->g) {
    cgltf_data *d = p->g;
    if (!p->inspection) {
      cgltf_options opt = {0};
      for (size_t i = 0; i < d->buffers_count; i++) {
        cgltf_buffer *b = d->buffers + i;
        if (!b->data && !b->uri)
          return 0;
        if (!b->data && external(b->uri))
          return -1;
        if (!b->data && b->size > strlen(b->uri))
          return 0;
      }
      if (cgltf_load_buffers(&opt, d, NULL) != cgltf_result_success) return 0;
      // Validate geometry and all buffer ranges once. A clip with mismatched
      // key counts is rejected independently in studio_clip().
      size_t clips = d->animations_count;
      d->animations_count = 0;
      cgltf_result valid = cgltf_validate(d);
      d->animations_count = clips;
      if (valid != cgltf_result_success) return 0;
      for (size_t i = 0; i < d->buffer_views_count; i++)
        if (d->buffer_views[i].has_meshopt_compression)
          return 0;
    }
    if (!draw_gltf(p, NULL, NULL))
      return 0;
    info[2] = d->meshes_count;
    info[3] = d->materials_count;
    info[4] = d->animations_count;
    info[5] = 0;
    if (d->skins_count) {
      unsigned char *seen = calloc(d->nodes_count, 1);
      if (!seen)
        return 0;
      for (size_t i = 0; i < d->skins_count; i++) {
        cgltf_skin *s = d->skins + i;
        for (size_t j = 0; j < s->joints_count; j++) {
          size_t index = s->joints[j] - d->nodes;
          if (!seen[index]) {
            info[5]++;
            seen[index] = 1;
          }
        }
      }
      free(seen);
    }
  } else {
    ufbx_scene *s = p->u;
    for (size_t i = 0; i < s->nodes.count; i++) {
      ufbx_mesh *m = s->nodes.data[i]->mesh;
      if (m && !count(p, m->num_triangles, m->num_vertices, 1))
        return 0;
    }
    info[2] = s->meshes.count;
    info[3] = s->materials.count;
    info[4] = s->anim_stacks.count;
    info[5] = s->bones.count;
  }
  info[0] = p->triangles;
  info[1] = p->vertices;
  for (size_t i = 2; i < 6; i++)
    if (info[i] > UINT32_MAX)
      return 0;
  return 1;
}

// Private, stack-scoped parse. No buffer loads, accessor reads or reusable
// handle. Geometry expansion always goes through the validated path above.
int studio_inspect(const uint8_t *src, size_t n, uint64_t *info,
                   size_t fields) {
  preview p = {.inspection = 1};
  int result = n && parse_gltf(src, n, &p.g) &&
               studio_counts((uintptr_t)&p, info, fields) == 1;
  if (p.g)
    cgltf_free(p.g);
  return result;
}

static int draw_ufbx(preview *p, float *xyz, uint32_t *ids) {
  ufbx_scene *s = p->u;
  size_t at = 0;
  for (size_t i = 0; i < s->nodes.count; i++) {
    ufbx_node *node = s->nodes.data[i];
    ufbx_mesh *m = node->mesh;
    if (!m || !m->num_triangles)
      continue;
    // Skinned corners are in the world already.
    int hangs = !p->still && m->skinned_position.exists;
    int local = !hangs || m->skinned_is_local;
    const ufbx_vertex_vec3 *corner = hangs ? &m->skinned_position : &m->vertex_position;
    const ufbx_vertex_vec3 *up = hangs && m->skinned_normal.exists ? &m->skinned_normal : &m->vertex_normal;
    ufbx_matrix nm = ufbx_matrix_for_normals(&node->geometry_to_world);
    size_t size = m->max_face_triangles * 3;
    uint32_t *indices = malloc(size * sizeof(*indices));
    if (!indices)
      return 0;
    for (size_t j = 0; j < m->faces.count; j++) {
      ufbx_face face = m->faces.data[j];
      if (face.num_indices < 3)
        continue;
      size_t n = ufbx_triangulate_face(indices, size, m, face);
      if (n > p->triangles - at || n > size / 3) {
        free(indices);
        return 0;
      }
      uint32_t slot = j < m->face_material.count ? m->face_material.data[j] : 0;
      ufbx_material *mat = slot < node->materials.count
                               ? node->materials.data[slot]
                           : slot < m->materials.count ? m->materials.data[slot]
                                                       : NULL;
      for (size_t k = 0; k < n; k++) {
        if (ids) ids[at] = mat ? mat->typed_id : UINT32_MAX;
        for (size_t v = 0; v < 3; v++) {
          ufbx_vec3 pos =
              ufbx_get_vertex_vec3(corner, indices[3 * k + v]);
          size_t ix = indices[3*k+v];
          if (p->attributes || p->normals) {
            float *dst = p->normals ? p->normals+9*at+3*v : p->attributes + 27*at + 9*v;
            if (up->exists && ix < up->indices.count) {
              ufbx_vec3 a = ufbx_get_vertex_vec3(up, ix);
              if (local) a = ufbx_transform_direction(&nm, a);
              dst[0] = a.x; dst[1] = a.y; dst[2] = a.z;
            }
          }
          if (p->attributes) {
            float *dst = p->attributes + 27*at + 9*v;
            if (m->vertex_uv.exists && ix < m->vertex_uv.indices.count) {
              ufbx_vec2 a = ufbx_get_vertex_vec2(&m->vertex_uv, ix);
              dst[3] = a.x; dst[4] = 1.0 - a.y;
            }
            dst[5] = dst[6] = dst[7] = dst[8] = 1;
            if (m->vertex_color.exists && ix < m->vertex_color.indices.count) {
              ufbx_vec4 a = ufbx_get_vertex_vec4(&m->vertex_color, ix);
              dst[5] = a.x; dst[6] = a.y; dst[7] = a.z; dst[8] = a.w;
            }
          }
          if (local) pos = ufbx_transform_position(&node->geometry_to_world, pos);
          xyz[9 * at + 3 * v] = pos.x;
          xyz[9 * at + 3 * v + 1] = pos.y;
          xyz[9 * at + 3 * v + 2] = pos.z;
        }
        at++;
      }
    }
    free(indices);
  }
  return at == p->triangles;
}

static int draw(preview *p, float *xyz, uint32_t *ids) {
  return p->g ? draw_gltf(p, xyz, ids) : draw_ufbx(p, xyz, ids);
}
// How far everything reaches, measured in its own triangles, so that the scale doesn't count.
static double spread(const float *xyz, size_t n) {
  double lo[3], hi[3], sides = 0, all = 0;
  for (int r = 0; r < 3; r++) lo[r] = hi[r] = xyz[r];
  for (size_t t = 0; t < n; t++) {
    const float *q = xyz + 9 * t;
    for (int k = 0; k < 3; k++) {
      double a = 0;
      for (int r = 0; r < 3; r++) {
        double v = q[3 * k + r], d = q[3 * ((k + 1) % 3) + r] - v;
        if (v < lo[r]) lo[r] = v;
        if (v > hi[r]) hi[r] = v;
        a += d * d;
      }
      sides += sqrt(a);
    }
  }
  for (int r = 0; r < 3; r++) all += (hi[r] - lo[r]) * (hi[r] - lo[r]);
  if (!isfinite(sides)) return NAN;
  return sides > 0 ? sqrt(all) * n / sides : 0;
}
static int hangs(const preview *p) {
  if (p->g) return p->g->skins_count > 0;
  return p->u->skin_deformers.count > 0;
}

int studio_expand(uint64_t key, float *xyz, size_t floats, uint32_t *ids,
                  size_t n) {
  preview *p = (preview *)(uintptr_t)key;
  if (n != p->triangles || floats / 9 != n || !n)
    return 0;
  if (hangs(p)) {
    // Some files put away what isn't needed, such as spare bullets, by moving it
    // far off. Such a pose would show a dot, so the shape stays as it was made.
    p->still = 1;
    float *attributes = p->attributes;
    p->attributes = NULL;
    int ok = draw(p, xyz, ids);
    p->attributes = attributes;
    double made = ok ? spread(xyz, n) : 0;
    p->still = 0;
    if (!ok || !draw(p, xyz, ids)) return 0;
    if (!(spread(xyz, n) <= 4 * made)) {
      p->still = 1;
      if (attributes) memset(attributes, 0, n * 27 * sizeof(float));
      ok = draw(p, xyz, ids);
      p->still = 0;
      if (!ok) return 0;
    }
  } else if (!draw(p, xyz, ids))
    return 0;
  for (size_t i = 0; i < floats; i++)
    if (!isfinite(xyz[i]))
      return 0;
  return 1;
}

int studio_expand_attributes(uint64_t key, float *xyz, size_t floats, uint32_t *ids,
                             size_t n, float *attributes, size_t len) {
  if (!attributes || n > SIZE_MAX/27 || len != n*27) return 0;
  preview *p = (preview *)(uintptr_t)key;
  p->attributes = attributes;
  int ok = studio_expand(key,xyz,floats,ids,n);
  p->attributes = NULL;
  for (size_t i = 0; i < len; i++)
    if (!isfinite(attributes[i])) return 0;
  return ok;
}

#include "animation.h"
