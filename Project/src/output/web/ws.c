#include "output/web/ws.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>

#include "output/web/sha1.h"

#define WS_GUID "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"

static int write_all(int fd, const void *buf, size_t len)
{
    const uint8_t *p = buf;
    while (len) {
        ssize_t n = send(fd, p, len, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (n == 0) return -1;
        p += n;
        len -= (size_t)n;
    }
    return 0;
}

static int send_frame(int fd, int opcode, const void *payload, size_t len)
{
    uint8_t hdr[10];
    size_t n;
    hdr[0] = (uint8_t)(0x80 | opcode);
    if (len < 126) {
        hdr[1] = (uint8_t)len;
        n = 2;
    } else if (len < 65536) {
        hdr[1] = 126;
        hdr[2] = (uint8_t)(len >> 8);
        hdr[3] = (uint8_t)len;
        n = 4;
    } else {
        hdr[1] = 127;
        for (int i = 0; i < 8; i++) hdr[2 + i] = (uint8_t)((uint64_t)len >> (56 - 8 * i));
        n = 10;
    }
    if (write_all(fd, hdr, n)) return -1;
    if (len && write_all(fd, payload, len)) return -1;
    return 0;
}

int ws_send_text(int fd, const char *text) { return send_frame(fd, 1, text, strlen(text)); }
int ws_send_binary(int fd, const void *data, size_t len) { return send_frame(fd, 2, data, len); }

/* Header names are case-insensitive; Go's reverse proxy canonicalises
 * Sec-WebSocket-Key to Sec-Websocket-Key. */
static const char *find_header(const char *req, const char *name)
{
    size_t n = strlen(name);
    for (const char *p = req; p && *p; ) {
        if (strncasecmp(p, name, n) == 0 && p[n] == ':') return p + n + 1;
        p = strchr(p, '\n');
        if (p) p++;
    }
    return NULL;
}

int ws_accept(int fd, const char *req)
{
    const char *k = find_header(req, "Sec-WebSocket-Key");
    if (!k) return -1;
    while (*k == ' ') k++;

    char key[64];
    size_t kl = 0;
    while (k[kl] && k[kl] != '\r' && kl < sizeof(key) - 1) {
        key[kl] = k[kl];
        kl++;
    }
    key[kl] = '\0';

    char cat[128];
    snprintf(cat, sizeof(cat), "%s" WS_GUID, key);
    uint8_t digest[20];
    sha1(cat, strlen(cat), digest);
    char accept[64];
    base64_encode(digest, sizeof(digest), accept);

    char hdr[320];
    int m = snprintf(hdr, sizeof(hdr),
                     "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n"
                     "Connection: Upgrade\r\nSec-WebSocket-Accept: %s\r\n\r\n",
                     accept);
    return write_all(fd, hdr, (size_t)m);
}

int ws_send_pong(int fd, const uint8_t *data, size_t len)
{
    return send_frame(fd, 0xA, data, len);
}

size_t ws_consume(const uint8_t *b, size_t n, void *ctx, ws_data_fn on_data, bool *closed)
{
    size_t off = 0;
    while (n - off >= 2) {
        int opcode = b[off] & 0x0f;
        bool masked = (b[off + 1] & 0x80) != 0;
        uint64_t len = b[off + 1] & 0x7f;
        size_t hl = 2;
        if (len == 126) {
            if (n - off < 4) return off;
            len = (uint64_t)b[off + 2] << 8 | b[off + 3];
            hl = 4;
        } else if (len == 127) {
            if (n - off < 10) return off;
            len = 0;
            for (int i = 0; i < 8; i++) len = (len << 8) | b[off + 2 + i];
            hl = 10;
        }
        size_t mask_off = off + hl;
        if (masked) hl += 4;
        uint8_t tmp[125];
        if (len > sizeof(tmp)) {
            *closed = true;
            return n;
        }
        if (n - off < hl + len) return off;
        const uint8_t *payload = b + off + hl;
        if (masked) {
            for (uint64_t i = 0; i < len; i++) tmp[i] = payload[i] ^ b[mask_off + (i & 3)];
            payload = tmp;
        }
        if (opcode == 0x1 || opcode == 0x2 || opcode == 0x9) {
            if (on_data) on_data(ctx, payload, (size_t)len, opcode == 0x9);
        } else if (opcode == 0x8) {
            *closed = true;
            return n;
        }
        off += hl + (size_t)len;
    }
    return off;
}
