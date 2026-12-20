/* Linux framebuffer output for a real panel.
 *
 * The UI keeps rendering a logical WxH RGB565 frame (hal/screen.c). This
 * output copies damaged rectangles into a Linux framebuffer, which on the
 * RK3566 panel is a 32-bpp XRGB8888 device in portrait orientation. When the
 * logical frame has the opposite orientation, the copy rotates the pixels in
 * software.
 *
 * Rotation is clockwise:
 *   90  = the logical top edge lands on the right edge of the panel
 *   270 = the logical top edge lands on the left edge of the panel
 *
 * Without --fb-rotate the rotation is inferred from the two resolutions, and
 * a swapped (e.g. 1280x800 UI on 800x1280 fb) pair defaults to 90.
 *
 * This driver deliberately uses lseek+write instead of mmap: the vendor 4.19
 * DRM fbdev mmap path on this board null-dereferences in drm_gem_mmap_obj,
 * while the file write path is stable and already used by the boot scripts. */
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "hal/screen.h"
#include "output/output.h"

static struct {
    int fd;
    uint32_t *stage;
    size_t stage_bytes;
    size_t stride_bytes;
    size_t fb_off;
    int fb_w, fb_h;
    int w, h;
    int rot;
    lv_area_t dirty;
    bool dirty_any;
    bool write_failed;
} F = {.fd = -1};

static inline uint32_t rgb565_to_xrgb8888(uint16_t c)
{
    uint32_t r = (c >> 11) & 0x1f;
    uint32_t g = (c >> 5) & 0x3f;
    uint32_t b = c & 0x1f;
    r = (r << 3) | (r >> 2);
    g = (g << 2) | (g >> 4);
    b = (b << 3) | (b >> 2);
    return (r << 16) | (g << 8) | b;
}

static bool fb_write_at(const void *buf, size_t len, off_t off)
{
    const uint8_t *p = buf;
    if (lseek(F.fd, off, SEEK_SET) < 0) return false;
    while (len) {
        ssize_t n = write(F.fd, p, len);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) {
            errno = EIO;
            return false;
        }
        p += n;
        len -= (size_t)n;
    }
    return true;
}

static void fb_area_union(lv_area_t *dst, const lv_area_t *area)
{
    if (area->x1 < dst->x1) dst->x1 = area->x1;
    if (area->y1 < dst->y1) dst->y1 = area->y1;
    if (area->x2 > dst->x2) dst->x2 = area->x2;
    if (area->y2 > dst->y2) dst->y2 = area->y2;
}

/* Rotate one dirty rectangle into a packed staging buffer, then write it to
 * the physical framebuffer. */
static void fb_flush_area(const lv_area_t *area)
{
    int x1 = area->x1, y1 = area->y1, x2 = area->x2, y2 = area->y2;
    if (x1 < 0) x1 = 0;
    if (y1 < 0) y1 = 0;
    if (x2 >= F.w) x2 = F.w - 1;
    if (y2 >= F.h) y2 = F.h - 1;
    if (x1 > x2 || y1 > y2) return;

    const int W = F.w, H = F.h;
    const uint16_t *src = screen_fb();

    int dx1, dy1, dw, dh;
    switch (F.rot) {
    case 0:
        dx1 = x1;
        dy1 = y1;
        dw = x2 - x1 + 1;
        dh = y2 - y1 + 1;
        for (int y = y1; y <= y2; y++) {
            const uint16_t *s = src + (size_t)y * W + x1;
            uint32_t *d = F.stage + (size_t)(y - y1) * dw;
            for (int x = x1; x <= x2; x++) *d++ = rgb565_to_xrgb8888(*s++);
        }
        break;
    case 180:
        dx1 = W - 1 - x2;
        dy1 = H - 1 - y2;
        dw = x2 - x1 + 1;
        dh = y2 - y1 + 1;
        for (int y = y2; y >= y1; y--) {
            const uint16_t *s = src + (size_t)y * W + x2;
            uint32_t *d = F.stage + (size_t)(y2 - y) * dw;
            for (int x = x2; x >= x1; x--) *d++ = rgb565_to_xrgb8888(*s--);
        }
        break;
    case 90:
        /* (px, py) = (H-1-y, x): each logical column becomes a destination row. */
        dx1 = H - 1 - y2;
        dy1 = x1;
        dw = y2 - y1 + 1;
        dh = x2 - x1 + 1;
        for (int x = x1; x <= x2; x++) {
            uint32_t *d = F.stage + (size_t)(x - x1) * dw;
            for (int y = y2; y >= y1; y--)
                *d++ = rgb565_to_xrgb8888(src[(size_t)y * W + x]);
        }
        break;
    case 270:
        /* (px, py) = (y, W-1-x). */
        dx1 = y1;
        dy1 = W - 1 - x2;
        dw = y2 - y1 + 1;
        dh = x2 - x1 + 1;
        for (int x = x2; x >= x1; x--) {
            uint32_t *d = F.stage + (size_t)(x2 - x) * dw;
            const uint16_t *s = src + (size_t)y1 * W + x;
            for (int y = y1; y <= y2; y++) {
                *d++ = rgb565_to_xrgb8888(*s);
                s += W;
            }
        }
        break;
    default:
        return;
    }

    if ((size_t)dw * dh * 4 > F.stage_bytes) return; /* cannot happen: fb-bounded */
    const size_t row_bytes = (size_t)dw * 4;
    bool ok = true;
    if (F.stride_bytes == row_bytes && dx1 == 0) {
        ok = fb_write_at(F.stage, row_bytes * (size_t)dh,
                         (off_t)(F.fb_off + (size_t)dy1 * F.stride_bytes));
    } else {
        for (int r = 0; r < dh && ok; r++)
            ok = fb_write_at(F.stage + (size_t)r * dw, row_bytes,
                             (off_t)(F.fb_off + (size_t)(dy1 + r) * F.stride_bytes +
                                     (size_t)dx1 * 4));
    }
    if (!ok) {
        if (!F.write_failed)
            fprintf(stderr, "[fb] write failed: %s\n", strerror(errno));
        F.write_failed = true;
    } else {
        F.write_failed = false;
    }
}

/* --- screen_output hooks (lvgl thread) --- */

static void fb_damage(const lv_area_t *area)
{
    if (!F.stage) return;
    if (F.dirty_any) fb_area_union(&F.dirty, area);
    else {
        F.dirty = *area;
        F.dirty_any = true;
    }
}

static void fb_tick(void)
{
    if (!F.dirty_any) return;
    lv_area_t a = F.dirty;
    F.dirty_any = false;
    fb_flush_area(&a);
}

static void fb_shutdown(void)
{
    free(F.stage);
    if (F.fd >= 0) close(F.fd);
    F.fd = -1;
    F.stage = NULL;
    F.stage_bytes = 0;
}

static const screen_output_t fb_output = {
    .name = "fb",
    .damage = fb_damage,
    .tick = fb_tick,
    .shutdown = fb_shutdown,
};

const screen_output_t *output_fb_create(const output_cfg_t *cfg)
{
    /* The GPU/DRM backend has already taken over the physical panel; "fb" in
     * --display still means "show the instrument", not "also write /dev/fb0". */
    if (screen_uses_gpu()) {
        printf("[fb] physical panel is driven by the GPU/DRM display\n");
        fflush(stdout);
        return output_none_create(cfg);
    }

    const char *path = cfg->fb_device && *cfg->fb_device ? cfg->fb_device : "/dev/fb0";
    int fd = open(path, O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        fprintf(stderr, "[fb] open %s: %s\n", path, strerror(errno));
        return NULL;
    }

    struct fb_var_screeninfo v;
    struct fb_fix_screeninfo f;
    if (ioctl(fd, FBIOGET_VSCREENINFO, &v) < 0 || ioctl(fd, FBIOGET_FSCREENINFO, &f) < 0) {
        fprintf(stderr, "[fb] %s: %s\n", path, strerror(errno));
        close(fd);
        return NULL;
    }
    if (v.bits_per_pixel != 32 || v.red.offset != 16 || v.green.offset != 8 || v.blue.offset != 0) {
        fprintf(stderr, "[fb] %s: unsupported format %ubpp r%d g%d b%d (need 32bpp XRGB8888)\n",
                path, (unsigned)v.bits_per_pixel, (int)v.red.offset, (int)v.green.offset,
                (int)v.blue.offset);
        close(fd);
        return NULL;
    }

    int rot = cfg->fb_rotate;
    if (rot < 0) {
        if (cfg->w == (int)v.xres && cfg->h == (int)v.yres) rot = 0;
        else if (cfg->w == (int)v.yres && cfg->h == (int)v.xres) rot = 90;
        else {
            fprintf(stderr, "[fb] logical %dx%d does not fit fb %ux%u; use --fb-rotate\n",
                    cfg->w, cfg->h, (unsigned)v.xres, (unsigned)v.yres);
            close(fd);
            return NULL;
        }
    }
    if (rot == 0 || rot == 180) {
        if (cfg->w != (int)v.xres || cfg->h != (int)v.yres) {
            fprintf(stderr, "[fb] %d deg needs logical == fb (%ux%u), got %dx%d\n",
                    rot, (unsigned)v.xres, (unsigned)v.yres, cfg->w, cfg->h);
            close(fd);
            return NULL;
        }
    } else if (cfg->w != (int)v.yres || cfg->h != (int)v.xres) {
        fprintf(stderr, "[fb] %d deg needs logical == fb swapped (%ux%u), got %dx%d\n",
                rot, (unsigned)v.yres, (unsigned)v.xres, cfg->w, cfg->h);
        close(fd);
        return NULL;
    }

    const size_t stride = f.line_length;
    const size_t off = (size_t)v.yoffset * stride + (size_t)v.xoffset * 4;
    const size_t need = stride * v.yres;
    if (stride < (size_t)v.xres * 4 || f.smem_len < off + need) {
        fprintf(stderr, "[fb] %s: framebuffer memory too small\n", path);
        close(fd);
        return NULL;
    }

    uint32_t *stage = malloc(need);
    if (!stage) {
        fprintf(stderr, "[fb] %s: out of memory\n", path);
        close(fd);
        return NULL;
    }
    memset(stage, 0, need);
    F.fd = fd;
    F.stage = stage;
    F.stage_bytes = need;
    F.stride_bytes = stride;
    F.fb_off = off;
    F.fb_w = (int)v.xres;
    F.fb_h = (int)v.yres;
    F.w = cfg->w;
    F.h = cfg->h;
    F.rot = rot;
    F.dirty_any = false;
    F.write_failed = false;

    /* Start black so stale content is not visible before the first paint. */
    if (!fb_write_at(stage, need, (off_t)off) && !F.write_failed) {
        fprintf(stderr, "[fb] clear %s: %s\n", path, strerror(errno));
        F.write_failed = true;
    }

    printf("[fb] %s %dx%d 32bpp, logical %dx%d, rotate %d deg clockwise\n",
           path, F.fb_w, F.fb_h, F.w, F.h, F.rot);
    fflush(stdout);
    return &fb_output;
}
