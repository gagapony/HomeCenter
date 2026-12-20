#ifndef HOMECTL_OUTPUT_WEB_GPU_MIRROR_H
#define HOMECTL_OUTPUT_WEB_GPU_MIRROR_H

#include <stdbool.h>
#include <stdint.h>

typedef struct gpu_mirror gpu_mirror_t;

/* Capture the current DRM scanout into a logical landscape RGB565 frame.
 * content_rot is the clockwise rotation the GPU applied from the logical UI
 * into the panel's native mode (0/90/180/270). */
gpu_mirror_t *gpu_mirror_open(int logical_w, int logical_h, int content_rot);
bool gpu_mirror_capture(gpu_mirror_t *m, uint16_t *dst, int stream_w, int stream_h);
void gpu_mirror_close(gpu_mirror_t *m);

#endif
