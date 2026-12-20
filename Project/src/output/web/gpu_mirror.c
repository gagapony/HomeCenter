/* RGA-backed browser mirror.
 *
 * The physical panel is rendered by the Mali GPU into the DRM scanout buffer.
 * Rather than reading that buffer back through the GPU (which would stall the
 * NanoVG renderer), the browser thread grabs the currently scanned-out
 * framebuffer as a dma-buf and lets the RK3566 RGA rotate it back to the
 * logical landscape orientation and convert/scale it to RGB565.
 *
 * The two RGA passes are intentional: this librga 1.3.1 build has a channel
 * ordering quirk when rotation and RGB565 conversion are combined in one job.
 * Rotating in the source's 32-bpp format first and converting/scaling second
 * gives the expected pixels.  On this build RK_FORMAT_RGBA_8888 is the enum
 * value that reads the DRM XRGB8888 byte order (B,G,R,X) correctly.
 */
#include "gpu_mirror.h"

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <xf86drm.h>
#include <xf86drmMode.h>

#include "RgaApi.h"

#define GPU_MIRROR_DRM_DEVICE "/dev/dri/card0"

typedef int (*rga_init_fn)(void);
typedef int (*rga_blit_fn)(rga_info_t *src, rga_info_t *dst, rga_info_t *src1);

struct gpu_mirror {
    int drm_fd;
    int logical_w, logical_h;
    int content_rot;
    uint32_t *mid;
    void *rga_handle;
    rga_init_fn rga_init;
    rga_blit_fn rga_blit;
    bool failed_open;
};

static int rga_rotation_for_inverse(int content_rot)
{
    int inv = (360 - content_rot) % 360;
    switch (inv) {
    case 90: return HAL_TRANSFORM_ROT_90;
    case 180: return HAL_TRANSFORM_ROT_180;
    case 270: return HAL_TRANSFORM_ROT_270;
    default: return 0;
    }
}

gpu_mirror_t *gpu_mirror_open(int logical_w, int logical_h, int content_rot)
{
    if (logical_w <= 0 || logical_h <= 0) return NULL;
    if (content_rot != 0 && content_rot != 90 && content_rot != 180 && content_rot != 270)
        return NULL;

    gpu_mirror_t *m = calloc(1, sizeof(*m));
    if (!m) return NULL;
    m->drm_fd = -1;
    m->logical_w = logical_w;
    m->logical_h = logical_h;
    m->content_rot = content_rot;
    m->mid = calloc((size_t)logical_w * logical_h, sizeof(uint32_t));
    if (!m->mid) goto fail;

    m->drm_fd = open(GPU_MIRROR_DRM_DEVICE, O_RDWR | O_CLOEXEC);
    if (m->drm_fd < 0) {
        fprintf(stderr, "[web-gpu] open %s: %s\n", GPU_MIRROR_DRM_DEVICE, strerror(errno));
        goto fail;
    }

    m->rga_handle = dlopen("librga.so.2", RTLD_NOW | RTLD_LOCAL);
    if (!m->rga_handle) m->rga_handle = dlopen("librga.so", RTLD_NOW | RTLD_LOCAL);
    if (!m->rga_handle) {
        fprintf(stderr, "[web-gpu] dlopen librga.so.2 failed: %s\n", dlerror());
        goto fail;
    }
    m->rga_init = (rga_init_fn)dlsym(m->rga_handle, "c_RkRgaInit");
    m->rga_blit = (rga_blit_fn)dlsym(m->rga_handle, "c_RkRgaBlit");
    if (!m->rga_blit) {
        fprintf(stderr, "[web-gpu] librga has no c_RkRgaBlit: %s\n", dlerror());
        goto fail;
    }
    if (m->rga_init && m->rga_init() < 0) {
        fprintf(stderr, "[web-gpu] RGA init failed\n");
        goto fail;
    }
    printf("[web-gpu] RGA mirror ready: %dx%d, content rotation %d deg\n",
           logical_w, logical_h, content_rot);
    fflush(stdout);
    return m;

fail:
    gpu_mirror_close(m);
    return NULL;
}

static drmModeFB * current_fb(gpu_mirror_t *m, uint32_t *crtc_out)
{
    drmModeRes *res = drmModeGetResources(m->drm_fd);
    if (!res) return NULL;
    uint32_t fb_id = 0;
    for (int i = 0; i < res->count_crtcs; i++) {
        drmModeCrtc *c = drmModeGetCrtc(m->drm_fd, res->crtcs[i]);
        if (!c) continue;
        if (c->buffer_id) {
            fb_id = c->buffer_id;
            if (crtc_out) *crtc_out = c->crtc_id;
        }
        drmModeFreeCrtc(c);
    }
    drmModeFreeResources(res);
    if (!fb_id) return NULL;
    return drmModeGetFB(m->drm_fd, fb_id);
}

/* GETFB returns a new GEM handle on each capture. Freeing the libdrm
 * descriptor alone doesn't release that reference to the scanout buffer. */
static void release_fb(gpu_mirror_t *m, drmModeFB *fb)
{
    if (fb->handle) drmCloseBufferHandle(m->drm_fd, fb->handle);
    drmModeFreeFB(fb);
}

bool gpu_mirror_capture(gpu_mirror_t *m, uint16_t *dst, int stream_w, int stream_h)
{
    if (!m || !dst || stream_w <= 0 || stream_h <= 0) return false;

    drmModeFB *fb = current_fb(m, NULL);
    if (!fb) return false;
    if (fb->bpp != 32 || fb->width == 0 || fb->height == 0) {
        release_fb(m, fb);
        return false;
    }

    /* The panel's native buffer is expected to be the logical frame rotated
     * by content_rot.  Check that before handing it to RGA. */
    bool swapped = (m->content_rot == 90 || m->content_rot == 270);
    int expect_w = swapped ? m->logical_h : m->logical_w;
    int expect_h = swapped ? m->logical_w : m->logical_h;
    if ((int)fb->width != expect_w || (int)fb->height != expect_h) {
        if (!m->failed_open) {
            fprintf(stderr, "[web-gpu] scanout %ux%u does not match logical %dx%d (rot %d)\n",
                    fb->width, fb->height, m->logical_w, m->logical_h, m->content_rot);
            m->failed_open = true;
        }
        release_fb(m, fb);
        return false;
    }

    int dmabuf = -1;
    if (drmPrimeHandleToFD(m->drm_fd, fb->handle, DRM_CLOEXEC, &dmabuf) != 0) {
        if (!m->failed_open) {
            fprintf(stderr, "[web-gpu] prime handle export: %s\n", strerror(errno));
            m->failed_open = true;
        }
        release_fb(m, fb);
        return false;
    }

    rga_info_t s = {0}, mid = {0}, out = {0};
    s.fd = dmabuf;
    s.format = RK_FORMAT_RGBA_8888;
    rga_set_rect(&s.rect, 0, 0, (int)fb->width, (int)fb->height,
                 (int)(fb->pitch / 4), (int)fb->height, s.format);
    s.rotation = rga_rotation_for_inverse(m->content_rot);

    mid.fd = -1;
    mid.virAddr = m->mid;
    mid.mmuFlag = 1;
    mid.format = RK_FORMAT_RGBA_8888;
    rga_set_rect(&mid.rect, 0, 0, m->logical_w, m->logical_h,
                 m->logical_w, m->logical_h, mid.format);

    int rc = m->rga_blit(&s, &mid, NULL);
    if (rc != 0) {
        if (!m->failed_open)
            fprintf(stderr, "[web-gpu] RGA rotate failed: %d\n", rc);
        m->failed_open = true;
        close(dmabuf);
        release_fb(m, fb);
        return false;
    }

    out.fd = -1;
    out.virAddr = dst;
    out.mmuFlag = 1;
    out.format = RK_FORMAT_RGB_565;
    rga_set_rect(&out.rect, 0, 0, stream_w, stream_h, stream_w, stream_h, out.format);

    rga_info_t src2 = {0};
    src2.fd = -1;
    src2.virAddr = m->mid;
    src2.mmuFlag = 1;
    src2.format = RK_FORMAT_RGBA_8888;
    rga_set_rect(&src2.rect, 0, 0, m->logical_w, m->logical_h,
                 m->logical_w, m->logical_h, src2.format);

    rc = m->rga_blit(&src2, &out, NULL);
    if (rc != 0) {
        if (!m->failed_open)
            fprintf(stderr, "[web-gpu] RGA convert failed: %d\n", rc);
        m->failed_open = true;
        close(dmabuf);
        release_fb(m, fb);
        return false;
    }

    m->failed_open = false;
    close(dmabuf);
    release_fb(m, fb);
    return true;
}

void gpu_mirror_close(gpu_mirror_t *m)
{
    if (!m) return;
    free(m->mid);
    if (m->drm_fd >= 0) close(m->drm_fd);
    if (m->rga_handle) dlclose(m->rga_handle);
    free(m);
}
