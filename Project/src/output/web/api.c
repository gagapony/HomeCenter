#include "output/web/api.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>

#include "config/config.h"
#include "config/json.h"
#include "plugin/plugin_host.h"
#include "hal/fs.h"
#include "output/web/http.h"

static uint8_t *read_body(int fd, const char *req, size_t max, size_t *out_len)
{
    size_t len = http_content_length(req);
    if (len == 0 || len > max) return NULL;
    uint8_t *buf = malloc(len + 1);
    if (!buf) return NULL;
    size_t got = 0;
    while (got < len) {
        ssize_t n = recv(fd, buf + got, len - got, 0);
        if (n <= 0) break;
        got += (size_t)n;
    }
    buf[got] = '\0';
    *out_len = got;
    return got == len ? buf : (free(buf), NULL);
}

static void send_json(int fd, int code, const char *body)
{
    const char *reason = code == 200 ? "OK" : code == 400 ? "Bad Request" : code == 404 ? "Not Found"
                       : code == 413 ? "Payload Too Large" : "Error";
    char hdr[256];
    int m = snprintf(hdr, sizeof(hdr),
                     "HTTP/1.1 %d %s\r\nContent-Type: application/json; charset=utf-8\r\n"
                     "Content-Length: %zu\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n",
                     code, reason, strlen(body));
    send(fd, hdr, (size_t)m, MSG_NOSIGNAL);
    send(fd, body, strlen(body), MSG_NOSIGNAL);
}

static void send_ok(int fd) { send_json(fd, 200, "{\"ok\":true}"); }
static void send_err(int fd, int code, const char *msg)
{
    char b[256];
    snprintf(b, sizeof(b), "{\"ok\":false,\"error\":\"%s\"}", msg);
    send_json(fd, code, b);
}

static void url_decode(const char *in, char *out, size_t cap)
{
    size_t o = 0;
    while (*in && o + 1 < cap) {
        if (*in == '%' && in[1] && in[2]) {
            char hex[3] = {in[1], in[2], 0};
            out[o++] = (char)strtol(hex, NULL, 16);
            in += 3;
        } else {
            out[o++] = *in++;
        }
    }
    out[o] = '\0';
}

/* ------------------------------------------------------------------ wallpaper */

static void wallpaper_get(int fd)
{
    config_host_t h;
    config_host(&h);
    if (!h.wallpaper[0] || !fs_exists(h.wallpaper)) {
        http_send_error(fd, 404, "No Wallpaper");
        return;
    }
    http_serve_path(fd, h.wallpaper);
}

static void wallpaper_post(int fd, const char *req, int upload_max)
{
    size_t max = upload_max > 0 ? (size_t)upload_max : 8 * 1024 * 1024;
    size_t len = 0;
    uint8_t *buf = read_body(fd, req, max, &len);
    if (!buf) {
        send_err(fd, 413, "bad or too large body");
        return;
    }
    const char *ext = NULL;
    if (len > 3 && buf[0] == 0xFF && buf[1] == 0xD8 && buf[2] == 0xFF) ext = "jpg";
    else if (len > 8 && !memcmp(buf, "\x89PNG\r\n\x1a\n", 8)) ext = "png";
    if (!ext) {
        free(buf);
        send_err(fd, 400, "expected JPEG or PNG");
        return;
    }
    char name[64], rel[300];
    snprintf(name, sizeof(name), "wallpaper-upload.%s", ext);
    bool ok = fs_asset_write(name, buf, len);
    free(buf);
    if (!ok) {
        send_err(fd, 400, "write failed");
        return;
    }
    /* remove the other extension so the old file does not linger */
    char stale[64];
    snprintf(stale, sizeof(stale), "wallpaper-upload.%s", strcmp(ext, "jpg") ? "jpg" : "png");
    char spath[350];
    snprintf(spath, sizeof(spath), "%s/%s", fs_assets_root(), stale);
    unlink(spath);
    snprintf(rel, sizeof(rel), "%s/%s", fs_assets_root(), name);
    config_set_wallpaper(rel);
    char out[512];
    snprintf(out, sizeof(out), "{\"ok\":true,\"path\":\"%s\",\"bytes\":%zu}", rel, len);
    send_json(fd, 200, out);
}

/* ---------------------------------------------------------------------- api */

bool api_handle(int fd, const char *method, const char *path, const char *req, int upload_max)
{
    bool get = !strcmp(method, "GET"), post = !strcmp(method, "POST");
    size_t max = upload_max > 0 ? (size_t)upload_max : 8 * 1024 * 1024;

    if (!strcmp(path, "/api/wallpaper")) {
        if (get) wallpaper_get(fd);
        else if (post) wallpaper_post(fd, req, upload_max);
        else send_err(fd, 400, "method");
        return true;
    }
    if (!strcmp(path, "/api/config")) {
        if (get) {
            char *json = config_host_json();
            if (json) {
                send_json(fd, 200, json);
                free(json);
            } else {
                send_err(fd, 400, "config unavailable");
            }
        } else if (post) {
            size_t len = 0;
            uint8_t *buf = read_body(fd, req, max, &len);
            if (!buf) {
                send_err(fd, 413, "bad body");
            } else {
                if (config_apply_json((const char *)buf)) send_ok(fd);
                else send_err(fd, 400, "invalid json");
                free(buf);
            }
        } else {
            send_err(fd, 400, "method");
        }
        return true;
    }
    if (!strcmp(path, "/api/plugins")) {
        if (get) {
            char *json = plugin_list_json();
            send_json(fd, 200, json ? json : "[]");
            free(json);
        } else {
            send_err(fd, 400, "method");
        }
        return true;
    }
    if (!strncmp(path, "/api/plugins/save/", 18)) {
        if (!post) {
            send_err(fd, 400, "method");
            return true;
        }
        char id[CONFIG_ID_MAX];
        url_decode(path + 18, id, sizeof(id));
        size_t len = 0;
        uint8_t *buf = read_body(fd, req, max, &len);
        bool ok = buf && plugin_save(id, (const char *)buf);
        free(buf);
        if (ok) send_ok(fd);
        else send_err(fd, 400, "save failed");
        return true;
    }
    if (!strcmp(path, "/api/ai")) {
        if (get) {
            char *json = config_ai_admin_json();
            if (json) {
                send_json(fd, 200, json);
                free(json);
            } else {
                send_err(fd, 400, "ai config unavailable");
            }
        } else if (post) {
            size_t len = 0;
            uint8_t *buf = read_body(fd, req, max, &len);
            bool ok = buf && config_ai_admin_save((const char *)buf);
            free(buf);
            if (ok) send_ok(fd);
            else send_err(fd, 400, "invalid ai config");
        } else {
            send_err(fd, 400, "method");
        }
        return true;
    }
    if (!strncmp(path, "/api/plugins/asset/", 19)) {
        if (!post) {
            send_err(fd, 400, "method");
            return true;
        }
        char id[CONFIG_ID_MAX];
        url_decode(path + 19, id, sizeof(id));
        size_t len = 0;
        uint8_t *buf = read_body(fd, req, max, &len);
        bool ok = false;
        if (buf) {
            json_value_t *root = json_parse((const char *)buf);
            const char *name = root ? json_get_str(root, "name", NULL) : NULL;
            const char *b64 = root ? json_get_str(root, "base64", NULL) : NULL;
            ok = name && b64 && plugin_asset_save(id, name, b64);
            json_free(root);
        }
        free(buf);
        if (ok) send_ok(fd);
        else send_err(fd, 400, "asset save failed");
        return true;
    }
    if (!strcmp(path, "/api/plugins/install")) {
        if (!post) {
            send_err(fd, 400, "method");
            return true;
        }
        size_t len = 0;
        uint8_t *buf = read_body(fd, req, max, &len);
        bool ok = buf && plugin_install((const char *)buf);
        free(buf);
        if (ok) send_ok(fd);
        else send_err(fd, 400, "install failed");
        return true;
    }
    if (!strncmp(path, "/api/plugins/remove/", 20)) {
        if (!post) {
            send_err(fd, 400, "method");
            return true;
        }
        char id[CONFIG_ID_MAX];
        url_decode(path + 20, id, sizeof(id));
        if (plugin_remove(id)) send_ok(fd);
        else send_err(fd, 400, "remove failed");
        return true;
    }
    return false;
}
