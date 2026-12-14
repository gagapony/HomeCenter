#include "output/web/sha1.h"

#include <string.h>

typedef struct {
    uint32_t h[5];
    uint8_t buf[64];
    size_t fill;
} sha1_ctx;

static uint32_t rol(uint32_t v, int n) { return (v << n) | (v >> (32 - n)); }

static void block(sha1_ctx *c, const uint8_t *p)
{
    uint32_t w[80];
    for (int i = 0; i < 16; i++)
        w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 |
               (uint32_t)p[4 * i + 2] << 8 | (uint32_t)p[4 * i + 3];
    for (int i = 16; i < 80; i++) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);

    uint32_t a = c->h[0], b = c->h[1], d = c->h[2], e = c->h[3], f = c->h[4];
    for (int i = 0; i < 80; i++) {
        uint32_t k, g;
        if (i < 20) { g = (b & d) | (~b & e); k = 0x5A827999; }
        else if (i < 40) { g = b ^ d ^ e; k = 0x6ED9EBA1; }
        else if (i < 60) { g = (b & d) | (b & e) | (d & e); k = 0x8F1BBCDC; }
        else { g = b ^ d ^ e; k = 0xCA62C1D6; }
        uint32_t t = rol(a, 5) + g + f + k + w[i];
        f = e; e = d; d = rol(b, 30); b = a; a = t;
    }
    c->h[0] += a; c->h[1] += b; c->h[2] += d; c->h[3] += e; c->h[4] += f;
}

static void update(sha1_ctx *c, const uint8_t *p, size_t len)
{
    while (len) {
        size_t n = 64 - c->fill;
        if (n > len) n = len;
        memcpy(c->buf + c->fill, p, n);
        c->fill += n; p += n; len -= n;
        if (c->fill == 64) { block(c, c->buf); c->fill = 0; }
    }
}

void sha1(const void *data, size_t len, uint8_t out[20])
{
    sha1_ctx c = {{0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0}, {0}, 0};
    update(&c, data, len);

    uint64_t bits = (uint64_t)len * 8;
    const uint8_t pad = 0x80;
    update(&c, &pad, 1);
    const uint8_t zero = 0;
    while (c.fill != 56) update(&c, &zero, 1);
    uint8_t lb[8];
    for (int i = 0; i < 8; i++) lb[i] = (uint8_t)(bits >> (56 - 8 * i));
    update(&c, lb, 8);

    for (int i = 0; i < 5; i++) {
        out[4 * i] = (uint8_t)(c.h[i] >> 24);
        out[4 * i + 1] = (uint8_t)(c.h[i] >> 16);
        out[4 * i + 2] = (uint8_t)(c.h[i] >> 8);
        out[4 * i + 3] = (uint8_t)c.h[i];
    }
}

static const char b64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

void base64_encode(const uint8_t *in, size_t n, char *out)
{
    size_t o = 0;
    for (size_t i = 0; i < n; i += 3) {
        uint32_t v = (uint32_t)in[i] << 16;
        if (i + 1 < n) v |= (uint32_t)in[i + 1] << 8;
        if (i + 2 < n) v |= in[i + 2];
        out[o++] = b64[(v >> 18) & 63];
        out[o++] = b64[(v >> 12) & 63];
        out[o++] = (i + 1 < n) ? b64[(v >> 6) & 63] : '=';
        out[o++] = (i + 2 < n) ? b64[v & 63] : '=';
    }
    out[o] = '\0';
}
