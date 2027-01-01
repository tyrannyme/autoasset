// Sampling changes only the nodes targeted by this clip. Keep their original
// transforms and weight pointers so switching clips always starts at rest.
static size_t components_of(const cgltf_animation_channel *ch) {
  const cgltf_node *node = ch->target_node;
  if (!node || !ch->sampler) return 0;
  if (ch->target_path == cgltf_animation_path_type_weights)
    return node->mesh && node->mesh->primitives_count
        ? node->mesh->primitives[0].targets_count : 0;
  if (node->has_matrix) return 0;
  if (ch->target_path == cgltf_animation_path_type_rotation) return 4;
  return ch->target_path == cgltf_animation_path_type_translation ||
         ch->target_path == cgltf_animation_path_type_scale ? 3 : 0;
}

static int key_time(const cgltf_accessor *times, size_t i, float *t) {
  return i < times->count && cgltf_accessor_read_float(times,i,t,1) && isfinite(*t);
}

int studio_clip(uint64_t key, size_t index, double *span, size_t n) {
  preview *p = (preview *)(uintptr_t)key;
  if (n != 2) return 0;
  if (p->u) {
    if (index >= p->u->anim_stacks.count) return 0;
    const ufbx_anim_stack *s = p->u->anim_stacks.data[index];
    span[0] = s->time_begin; span[1] = s->time_end;
    return s->anim && isfinite(span[1]-span[0]) && span[1] >= span[0];
  }
  if (index >= p->g->animations_count) return 0;
  const cgltf_animation *a = p->g->animations+index;
  for (size_t i = 0; i < a->channels_count; ++i) {
    const cgltf_animation_channel *ch = a->channels+i;
    const cgltf_animation_sampler *s = ch->sampler;
    size_t width = components_of(ch);
    if (!width || !s->input || !s->output || !s->input->count ||
        s->input->type != cgltf_type_scalar || s->input->component_type != cgltf_component_type_r_32f ||
        s->interpolation >= cgltf_interpolation_type_max_enum) return 0;
    int weights = ch->target_path == cgltf_animation_path_type_weights;
    size_t stride = weights ? width : 1;
    size_t rows = s->interpolation == cgltf_interpolation_type_cubic_spline ? 3 : 1;
    if (s->output->type != (weights ? cgltf_type_scalar : width == 4 ? cgltf_type_vec4 : cgltf_type_vec3) ||
        stride > SIZE_MAX/rows || s->input->count > SIZE_MAX/(stride*rows) ||
        s->input->count*stride*rows != s->output->count) return 0;
    float first, last;
    if (!key_time(s->input,0,&first)) return 0;
    last = first;
    for (size_t j = 1; j < s->input->count; ++j) {
      float t;
      if (!key_time(s->input,j,&t) || t <= last) return 0;
      last = t;
    }
    if (!i || first < span[0]) span[0] = first;
    if (!i || last > span[1]) span[1] = last;
  }
  return a->channels_count != 0;
}

static int sample_channel(cgltf_animation_channel *ch, double t, float **owned) {
  cgltf_node *node = ch->target_node;
  size_t width = components_of(ch);
  if (!width) return 0;
  const cgltf_animation_sampler *s = ch->sampler;
  const cgltf_accessor *values = s->output;
  int rotation = ch->target_path == cgltf_animation_path_type_rotation;
  int weights = ch->target_path == cgltf_animation_path_type_weights;
  int cubic = s->interpolation == cgltf_interpolation_type_cubic_spline;
  float *dst = rotation ? node->rotation :
      ch->target_path == cgltf_animation_path_type_scale ? node->scale : node->translation;
  if (weights) {
    dst = *owned = calloc(width,sizeof(float));
    if (!dst) return 0;
    node->weights = dst; node->weights_count = width;
  }
  // Upper bound: STEP takes the new value exactly on the key.
  size_t lo = 0, hi = s->input->count;
  while (lo < hi) {
    size_t mid = lo+(hi-lo)/2;
    float now;
    if (!key_time(s->input,mid,&now)) return 0;
    if (now <= t) lo = mid+1; else hi = mid;
  }
  size_t left = lo ? lo-1 : 0, right = lo == s->input->count ? left : lo;
  float start, end;
  if (!key_time(s->input,left,&start) || !key_time(s->input,right,&end)) return 0;
  float dt = end-start, u = dt > 0 ? (float)((t-start)/dt) : 0;
  if (s->interpolation == cgltf_interpolation_type_step) u = 0;
  size_t stride = weights ? width : 1, count = weights ? 1 : width;
  for (size_t j = 0; j < stride; ++j) {
    size_t l = (cubic ? left*3+1 : left)*stride+j;
    size_t r = (cubic ? right*3+1 : right)*stride+j;
    float x[4], y[4], out[4], in[4];
    if (!cgltf_accessor_read_float(values,l,x,count) ||
        !cgltf_accessor_read_float(values,r,y,count)) return 0;
    float a = 1-u, b = u, c = 0, d = 0;
    if (cubic) {
      if (!cgltf_accessor_read_float(values,l+stride,out,count) ||
          !cgltf_accessor_read_float(values,r-stride,in,count)) return 0;
      // glTF tangents are derivatives per second, not per interval.
      b = u*u*(3-2*u); a = 1-b;
      c = dt*u*(1-u)*(1-u); d = -dt*u*u*(1-u);
    } else if (rotation) {
      float dot = x[0]*y[0]+x[1]*y[1]+x[2]*y[2]+x[3]*y[3];
      if (fabsf(dot) < 0.9995f) {
        float angle = acosf(fabsf(dot));
        a = sinf(a*angle)/sinf(angle); b = sinf(b*angle)/sinf(angle);
      }
      if (dot < 0) b = -b;
    }
    for (size_t k = 0; k < count; ++k) {
      float value = a*x[k]+b*y[k]+(cubic ? c*out[k]+d*in[k] : 0);
      if (!isfinite(value)) return 0;
      dst[j+k] = value;
    }
  }
  if (rotation) {
    float length = sqrtf(dst[0]*dst[0]+dst[1]*dst[1]+dst[2]*dst[2]+dst[3]*dst[3]);
    if (!(length > 0) || !isfinite(length)) return 0;
    for (int i = 0; i < 4; ++i) dst[i] /= length;
  }
  return 1;
}

static int pose_gltf(preview *p, size_t index, double t, float *xyz) {
  if (index >= p->g->animations_count) return 0;
  cgltf_animation *a = p->g->animations+index;
  struct saved { cgltf_node original; float *weights; };
  struct saved *save = calloc(a->channels_count,sizeof(*save));
  if (!save) return 0;
  size_t used = 0;
  int ok = 1;
  for (size_t i = 0; i < a->channels_count; ++i) {
    cgltf_animation_channel *ch = a->channels+i;
    if (!ch->target_node) { ok = 0; break; }
    save[used++].original = *ch->target_node;
    if (!sample_channel(ch,t,&save[i].weights)) { ok = 0; break; }
  }
  if (ok) ok = draw_gltf(p,xyz,NULL);
  while (used) {
    --used;
    *a->channels[used].target_node = save[used].original;
    free(save[used].weights);
  }
  free(save);
  return ok;
}

int studio_pose(uint64_t key, size_t index, double t, float *xyz, size_t n,
                float *normals, size_t nn) {
  preview *p = (preview *)(uintptr_t)key;
  if (!isfinite(t) || !n || n != nn || n != 9*p->triangles) return 0;
  memset(normals,0,n*sizeof(float));
  p->normals = normals;
  int ok = 0;
  if (p->g) ok = pose_gltf(p,index,t,xyz);
  else if (index < p->u->anim_stacks.count) {
    ufbx_evaluate_opts opts = {0};
    opts.evaluate_skinning = true;
    opts.temp_allocator.memory_limit = 256u << 20;
    opts.result_allocator.memory_limit = 512u << 20;
    const ufbx_anim_stack *stack = p->u->anim_stacks.data[index];
    ufbx_scene *frame = ufbx_evaluate_scene(p->u,stack->anim,t,&opts,NULL);
    if (frame) {
      preview sample = *p;
      sample.u = frame;
      ok = draw_ufbx(&sample,xyz,NULL);
      ufbx_free_scene(frame);
    }
  }
  p->normals = NULL;
  if (!ok) return 0;
  for (size_t i = 0; i < n; ++i) if (!isfinite(xyz[i]) || !isfinite(normals[i])) return 0;
  return 1;
}
