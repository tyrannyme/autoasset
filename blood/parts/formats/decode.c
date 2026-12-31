#include "vendor/ufbx.h"
#define CGLTF_IMPLEMENTATION
#include "vendor/cgltf.h"
// Avoid the lazy global CPU probe on x86 targets without baseline SSE2.
#if (defined(__i386__) || defined(_M_IX86)) && !defined(__SSE2__)
#define DR_MP3_NO_SIMD
#endif
#define DR_MP3_IMPLEMENTATION
#define DR_MP3_NO_STDIO
#include "vendor/dr_mp3.h"
// Compile the pinned decoder here so we can distinguish a clean final page from truncation.
#include "vendor/stb_vorbis.c"

// Decode a bounded mono preview into a Blood-owned buffer.
size_t studio_pcm(int kind, const unsigned char *src, size_t len, short *dst,
                  size_t cap) {
  if (kind == 0) {
    drmp3 m;
    if (!drmp3_init_memory(&m, src, len, NULL))
      return 0;
    size_t n = m.channels == 1 && m.sampleRate == 48000
                   ? drmp3_read_pcm_frames_s16(&m, cap, dst)
                   : 0;
    drmp3_uninit(&m);
    return n;
  }
  if (len > INT_MAX || cap > INT_MAX)
    return 0;
  stb_vorbis *v = stb_vorbis_open_memory(src, (int)len, NULL, NULL);
  if (!v)
    return 0;
  stb_vorbis_info info = stb_vorbis_get_info(v);
  int n = info.channels == 1 && info.sample_rate == 48000
              ? stb_vorbis_get_samples_short_interleaved(v, 1, dst, (int)cap)
              : 0;
  stb_vorbis_close(v);
  return n;
}
// Unpack the first primitive as a triangle list. No external asset paths.
size_t studio_positions(int kind, const unsigned char *src, size_t len,
                        float *out, size_t cap) {
  size_t n = 0;
  if (kind == 0) {
    cgltf_options opt = {0};
    cgltf_data *d = NULL;
    if (cgltf_parse(&opt, src, len, &d) != cgltf_result_success)
      return 0;
    for (size_t i = 0; i < d->buffers_count; i++)
      if (d->buffers[i].uri && strncmp(d->buffers[i].uri, "data:", 5))
        goto done;
    if (cgltf_load_buffers(&opt, d, NULL) != cgltf_result_success ||
        cgltf_validate(d) != cgltf_result_success || !d->meshes_count ||
        !d->meshes[0].primitives_count)
      goto done;
    cgltf_primitive *p = d->meshes[0].primitives;
    const cgltf_accessor *a =
        cgltf_find_accessor(p, cgltf_attribute_type_position, 0);
    if (!a || p->type != cgltf_primitive_type_triangles)
      goto done;
    size_t count = p->indices ? p->indices->count : a->count;
    if (count > cap / 3)
      goto done;
    for (size_t k = 0; k < count; k++) {
      size_t j = p->indices ? cgltf_accessor_read_index(p->indices, k) : k;
      if (j >= a->count || !cgltf_accessor_read_float(a, j, out + 3 * k, 3))
        goto done;
    }
    n = count * 3;
  done:
    cgltf_free(d);
  } else {
    ufbx_load_opts opt = {0};
    opt.file_format = kind == 1 ? UFBX_FILE_FORMAT_OBJ : UFBX_FILE_FORMAT_FBX;
    opt.temp_allocator.memory_limit = 64 << 20;
    opt.result_allocator.memory_limit = 64 << 20;
    ufbx_scene *s = ufbx_load_memory(src, len, &opt, NULL);
    if (!s)
      return 0;
    if (s->meshes.count) {
      ufbx_mesh *m = s->meshes.data[0];
      for (size_t i = 0; i < m->faces.count; i++) {
        ufbx_face f = m->faces.data[i];
        uint32_t indices[768];
        if (f.num_indices > 258) {
          n = 0;
          break;
        }
        size_t count = 3 * ufbx_triangulate_face(indices, 768, m, f);
        if (count > (cap - n) / 3) {
          n = 0;
          break;
        }
        for (size_t j = 0; j < count; j++) {
          ufbx_vec3 p = ufbx_get_vertex_vec3(&m->vertex_position, indices[j]);
          out[n++] = p.x;
          out[n++] = p.y;
          out[n++] = p.z;
        }
      }
    }
    ufbx_free_scene(s);
  }
  return n;
}

// Native-rate PCM. A zero-length destination requests only the stream facts.
// Bit 0 selects Vorbis over MP3. Bit 1 requests stereo instead of a mono average.
int studio_wave(int codec, const unsigned char *src, size_t len, uint64_t *info,
                size_t fields, float *dst, size_t cap) {
  if (!len || fields < 3 || len > INT_MAX || codec < 0 || codec > 3)
    return 0;
  const int stereo = codec & 2;
  codec &= 1;
  drmp3 mp;
  stb_vorbis *ogg = NULL;
  if (codec == 0) {
    if (!drmp3_init_memory(&mp, src, len, NULL))
      return 0;
    info[0] = mp.sampleRate;
    info[1] = mp.channels;
    info[2] = drmp3_get_pcm_frame_count(&mp);
  } else {
    ogg = stb_vorbis_open_memory(src, (int)len, NULL, NULL);
    if (!ogg)
      return 0;
    stb_vorbis_info v = stb_vorbis_get_info(ogg);
    info[0] = v.sample_rate;
    info[1] = v.channels;
    int64_t frames = stb_vorbis_stream_length_in_samples64(ogg);
    info[2] = frames > 0 ? (uint64_t)frames : 0;
  }
  size_t n = 0, channels = info[1];
  int valid = info[0] && channels && channels <= 8 && info[2];
  if (stereo && channels > 2)
    valid = 0;
  if (valid && cap && cap / (stereo ? 2 : 1) >= info[2]) {
    float pcm[4096];
    while (n < info[2]) {
      size_t count = 4096 / channels;
      if (count > info[2] - n)
        count = info[2] - n;
      int got = ogg ? stb_vorbis_get_samples_float_interleaved(
                          ogg, (int)channels, pcm, (int)(count * channels))
                    : (int)drmp3_read_pcm_frames_f32(&mp, count, pcm);
      if (got <= 0)
        break;
      for (int i = 0; i < got; ++i) {
        if (stereo) {
          dst[2 * n] = pcm[i * channels];
          dst[2 * n + 1] = pcm[i * channels + channels - 1];
          ++n;
          continue;
        }
        float sum = 0;
        for (size_t j = 0; j < channels; ++j)
          sum += pcm[i * channels + j];
        dst[n++] = sum / (float)channels;
      }
    }
  }
  if (ogg) {
    // A final granule may include encoder padding. Accept at most one
    // decoder block of shortfall, after a complete EOS page and clean EOF.
    if (cap && n && n < info[2] && ogg->eof && ogg->next_seg == -1 &&
        (ogg->page_flag & PAGEFLAG_last_page) && ogg->last_seg &&
        info[2] - n <= (uint64_t)stb_vorbis_get_info(ogg).max_frame_size &&
        stb_vorbis_get_error(ogg) == VORBIS__no_error)
      info[2] = n;
    stb_vorbis_close(ogg);
  } else
    drmp3_uninit(&mp);
  return valid && (!cap || n == info[2]);
}
