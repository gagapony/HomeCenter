#include "output/web/http.h"

#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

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

static const char *ctype_of(const char *path)
{
    const char *dot = strrchr(path, '.');
    if (!dot) return "application/octet-stream";
    if (!strcmp(dot, ".html")) return "text/html; charset=utf-8";
    if (!strcmp(dot, ".js")) return "text/javascript; charset=utf-8";
    if (!strcmp(dot, ".css")) return "text/css; charset=utf-8";
    if (!strcmp(dot, ".json")) return "application/json";
    if (!strcmp(dot, ".svg")) return "image/svg+xml";
    if (!strcmp(dot, ".png")) return "image/png";
    return "application/octet-stream";
}

bool http_read_request(int fd, char *buf, size_t cap)
{
    size_t n = 0;
    while (n < cap - 1) {
        ssize_t r = recv(fd, buf + n, 1, 0); /* 1 byte: body must stay in the socket */
        if (r <= 0) return false;
        n += (size_t)r;
        buf[n] = '\0';
        if (n >= 4 && !memcmp(buf + n - 4, "\r\n\r\n", 4)) return true;
    }
    return false;
}

size_t http_content_length(const char *req)
{
    const char *p = strstr(req, "Content-Length:");
    if (!p) p = strstr(req, "content-length:");
    return p ? (size_t)strtoul(p + 15, NULL, 10) : 0;
}

bool http_method_path(const char *req, char *method, size_t mcap, char *path, size_t pcap)
{
    char *line = strdup(req);
    if (!line) return false;
    char *end = strstr(line, "\r\n");
    if (end) *end = '\0';
    int n = sscanf(line, "%7s %511s", method, path);
    free(line);
    if (n != 2) return false;
    char *q = strchr(path, '?');
    if (q) *q = '\0';
    (void)mcap;
    (void)pcap;
    return true;
}

void http_send_error(int fd, int code, const char *msg)
{
    char body[128];
    int n = snprintf(body, sizeof(body), "%s\n", msg);
    char hdr[256];
    int m = snprintf(hdr, sizeof(hdr),
                     "HTTP/1.1 %d %s\r\nContent-Type: text/plain\r\nContent-Length: %d\r\n"
                     "Connection: close\r\n\r\n",
                     code, msg, n);
    if (write_all(fd, hdr, (size_t)m) == 0) write_all(fd, body, (size_t)n);
}

void http_serve_file(int fd, const char *root, const char *path)
{
    if (!path || path[0] != '/') path = "/index.html";
    if (!strcmp(path, "/")) path = "/index.html";
    if (!strcmp(path, "/admin")) path = "/admin.html";
    if (strstr(path, "..")) {
        http_send_error(fd, 403, "Forbidden");
        return;
    }
    char full[1024];
    snprintf(full, sizeof(full), "%s%s", root ? root : "web", path);
    http_serve_path(fd, full);
}

void http_serve_path(int fd, const char *full)
{
    int f = open(full, O_RDONLY);
    if (f < 0) {
        http_send_error(fd, 404, "Not Found");
        return;
    }
    struct stat st;
    if (fstat(f, &st) || !S_ISREG(st.st_mode)) {
        close(f);
        http_send_error(fd, 404, "Not Found");
        return;
    }
    char hdr[320];
    int m = snprintf(hdr, sizeof(hdr),
                     "HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: %lld\r\n"
                     "Cache-Control: no-store\r\nConnection: close\r\n\r\n",
                     ctype_of(full), (long long)st.st_size);
    if (write_all(fd, hdr, (size_t)m) == 0) {
        char buf[16384];
        ssize_t n;
        while ((n = read(f, buf, sizeof(buf))) > 0)
            if (write_all(fd, buf, (size_t)n)) break;
    }
    close(f);
}
