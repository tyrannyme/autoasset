#ifndef AUTO_STAGE_PAINT_H
#define AUTO_STAGE_PAINT_H
#include <webgpu/webgpu.h>
// On the card owner, encode into an RGBA8Unorm view. All handles are borrowed.
// End passes, leave the encoder open and return nonzero to queue readback.
typedef int (*StagePaint)(WGPUDevice, WGPUQueue, WGPUCommandEncoder,
                          WGPUTextureView, uint32_t, uint32_t, void *);
int32_t stage_paint(uint32_t width, uint32_t height, StagePaint paint, void *context);
#endif
