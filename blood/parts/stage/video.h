// The card has one owner. Switch formats only between batches, with an empty ring.
static struct {
    WGPUComputePipeline pipeline;
    WGPUBuffer packed;
    WGPUBindGroup group;
    uint32_t w, h;
    size_t bytes;
} video;

int32_t stage_begin_video(uint32_t w, uint32_t h) {
    if (S.next != S.taken || video.bytes || !S.dev || atomic_load(&S.broken) ||
        !w || !h || w%4 || h%2 || w>8192 || h>8192 || !target(w,h,0)) return 0;
    if (!video.pipeline) {
        static const char source[] = {
#embed "nv12.wgsl" suffix(,)
            0};
        WGPUShaderModule m = module(source,0);
        if (!m) return 0;
        WGPUComputePipelineDescriptor d = WGPU_COMPUTE_PIPELINE_DESCRIPTOR_INIT;
        d.compute.module = m; d.compute.entryPoint = sv("convert");
        video.pipeline = wgpuDeviceCreateComputePipeline(S.dev,&d);
        wgpuShaderModuleRelease(m);
        if (!video.pipeline || atomic_load(&S.broken)) return 0;
    }
    size_t bytes = (size_t)w*h*3/2;
    WGPUBuffer packed = buffer(bytes,WGPUBufferUsage_Storage|WGPUBufferUsage_CopySrc,NULL);
    if (!packed) return 0;
    WGPUBindGroupLayout layout = wgpuComputePipelineGetBindGroupLayout(video.pipeline,0);
    WGPUBindGroup bind = group(layout,(Thing[]){{.t=S.color},{.b=packed}},2,0);
    wgpuBindGroupLayoutRelease(layout);
    if (!bind || atomic_load(&S.broken)) {
        if (bind) wgpuBindGroupRelease(bind);
        wgpuBufferRelease(packed);
        return 0;
    }
    video.packed = packed; video.group = bind; video.w = w; video.h = h; video.bytes = bytes;
    return 1;
}

static void convert_video(WGPUCommandEncoder e, WGPUBuffer dest) {
    WGPUComputePassEncoder p = wgpuCommandEncoderBeginComputePass(e,NULL);
    wgpuComputePassEncoderSetPipeline(p,video.pipeline);
    wgpuComputePassEncoderSetBindGroup(p,0,video.group,0,NULL);
    wgpuComputePassEncoderDispatchWorkgroups(p,(video.w+31)/32,(video.h+15)/16,1);
    wgpuComputePassEncoderEnd(p); wgpuComputePassEncoderRelease(p);
    wgpuCommandEncoderCopyBufferToBuffer(e,video.packed,0,dest,0,video.bytes);
}
