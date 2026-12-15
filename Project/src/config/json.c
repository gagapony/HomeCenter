#include "config/json.h"

#include "config/fsutil.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct json_value {
    json_type_t type;
    double num;
    char *str;
    struct json_value **items;
    char **keys;
    int n;
};

typedef struct {
    const char *p;
    int depth;
} parser_t;

static void skip_ws(parser_t *ps)
{
    while (*ps->p == ' ' || *ps->p == '\t' || *ps->p == '\n' || *ps->p == '\r') ps->p++;
}

static json_value_t *new_value(json_type_t t)
{
    json_value_t *v = calloc(1, sizeof(*v));
    if (v) v->type = t;
    return v;
}

static char *parse_string(parser_t *ps)
{
    if (*ps->p != '"') return NULL;
    ps->p++;
    size_t cap = 32, len = 0;
    char *out = malloc(cap);
    if (!out) return NULL;
    while (*ps->p && *ps->p != '"') {
        unsigned char c = (unsigned char)*ps->p++;
        if (c == '\\') {
            char e = *ps->p++;
            switch (e) {
            case 'n': c = '\n'; break;
            case 't': c = '\t'; break;
            case 'r': c = '\r'; break;
            case 'b': c = '\b'; break;
            case 'f': c = '\f'; break;
            case 'u': {
                unsigned cp = 0;
                for (int i = 0; i < 4; i++) {
                    char h = ps->p[i];
                    if (!isxdigit((unsigned char)h)) { free(out); return NULL; }
                    cp = cp * 16 + (unsigned)(isdigit((unsigned char)h) ? h - '0' : (tolower((unsigned char)h) - 'a' + 10));
                }
                ps->p += 4;
                if (len + 4 >= cap) { cap *= 2; out = realloc(out, cap); if (!out) return NULL; }
                if (cp < 0x80) out[len++] = (char)cp;
                else if (cp < 0x800) {
                    out[len++] = (char)(0xC0 | (cp >> 6));
                    out[len++] = (char)(0x80 | (cp & 0x3F));
                } else {
                    out[len++] = (char)(0xE0 | (cp >> 12));
                    out[len++] = (char)(0x80 | ((cp >> 6) & 0x3F));
                    out[len++] = (char)(0x80 | (cp & 0x3F));
                }
                continue;
            }
            default: c = (unsigned char)e; break;
            }
        }
        if (len + 2 >= cap) { cap *= 2; out = realloc(out, cap); if (!out) return NULL; }
        out[len++] = (char)c;
    }
    if (*ps->p != '"') { free(out); return NULL; }
    ps->p++;
    out[len] = '\0';
    return out;
}

static json_value_t *parse_value(parser_t *ps);

static void push_item(json_value_t *v, char *key, json_value_t *item)
{
    v->items = realloc(v->items, sizeof(*v->items) * (size_t)(v->n + 1));
    v->items[v->n] = item;
    if (v->type == JSON_OBJ) {
        v->keys = realloc(v->keys, sizeof(*v->keys) * (size_t)(v->n + 1));
        v->keys[v->n] = key;
    }
    v->n++;
}

static json_value_t *parse_value(parser_t *ps)
{
    if (++ps->depth > 24) return NULL;
    skip_ws(ps);
    json_value_t *v = NULL;
    char c = *ps->p;
    if (c == '{') {
        ps->p++;
        v = new_value(JSON_OBJ);
        skip_ws(ps);
        if (*ps->p == '}') { ps->p++; ps->depth--; return v; }
        while (v) {
            skip_ws(ps);
            char *key = parse_string(ps);
            if (!key) { json_free(v); v = NULL; break; }
            skip_ws(ps);
            if (*ps->p != ':') { free(key); json_free(v); v = NULL; break; }
            ps->p++;
            json_value_t *item = parse_value(ps);
            if (!item) { free(key); json_free(v); v = NULL; break; }
            push_item(v, key, item);
            skip_ws(ps);
            if (*ps->p == ',') { ps->p++; continue; }
            if (*ps->p == '}') { ps->p++; break; }
            json_free(v);
            v = NULL;
        }
    } else if (c == '[') {
        ps->p++;
        v = new_value(JSON_ARR);
        skip_ws(ps);
        if (*ps->p == ']') { ps->p++; ps->depth--; return v; }
        while (v) {
            json_value_t *item = parse_value(ps);
            if (!item) { json_free(v); v = NULL; break; }
            push_item(v, NULL, item);
            skip_ws(ps);
            if (*ps->p == ',') { ps->p++; continue; }
            if (*ps->p == ']') { ps->p++; break; }
            json_free(v);
            v = NULL;
        }
    } else if (c == '"') {
        char *s = parse_string(ps);
        if (s) {
            v = new_value(JSON_STR);
            if (v) v->str = s;
            else free(s);
        }
    } else if (!strncmp(ps->p, "true", 4)) {
        ps->p += 4;
        v = new_value(JSON_BOOL);
        if (v) v->num = 1;
    } else if (!strncmp(ps->p, "false", 5)) {
        ps->p += 5;
        v = new_value(JSON_BOOL);
    } else if (!strncmp(ps->p, "null", 4)) {
        ps->p += 4;
        v = new_value(JSON_NULL);
    } else if (c == '-' || isdigit((unsigned char)c)) {
        char *end = NULL;
        double d = strtod(ps->p, &end);
        if (end && end != ps->p) {
            ps->p = end;
            v = new_value(JSON_NUM);
            if (v) v->num = d;
        }
    }
    ps->depth--;
    return v;
}

json_value_t *json_parse(const char *text)
{
    if (!text) return NULL;
    parser_t ps = {.p = text, .depth = 0};
    json_value_t *v = parse_value(&ps);
    if (!v) return NULL;
    skip_ws(&ps);
    if (*ps.p != '\0') { json_free(v); return NULL; }
    return v;
}

void json_free(json_value_t *v)
{
    if (!v) return;
    for (int i = 0; i < v->n; i++) {
        json_free(v->items[i]);
        if (v->keys) free(v->keys[i]);
    }
    free(v->items);
    free(v->keys);
    free(v->str);
    free(v);
}

json_type_t json_type(const json_value_t *v) { return v ? v->type : JSON_NULL; }

const json_value_t *json_get(const json_value_t *obj, const char *key)
{
    if (!obj || obj->type != JSON_OBJ) return NULL;
    for (int i = 0; i < obj->n; i++)
        if (!strcmp(obj->keys[i], key)) return obj->items[i];
    return NULL;
}

const char *json_get_str(const json_value_t *obj, const char *key, const char *def)
{
    const json_value_t *v = json_get(obj, key);
    return (v && v->type == JSON_STR) ? v->str : def;
}

int json_get_int(const json_value_t *obj, const char *key, int def)
{
    const json_value_t *v = json_get(obj, key);
    return (v && v->type == JSON_NUM) ? (int)v->num : def;
}

bool json_get_bool(const json_value_t *obj, const char *key, bool def)
{
    const json_value_t *v = json_get(obj, key);
    return (v && v->type == JSON_BOOL) ? v->num != 0 : def;
}

int json_len(const json_value_t *v) { return (v && (v->type == JSON_ARR || v->type == JSON_OBJ)) ? v->n : 0; }

const json_value_t *json_at(const json_value_t *v, int idx)
{
    if (!v || idx < 0 || idx >= v->n) return NULL;
    return v->items[idx];
}

const char *json_key_at(const json_value_t *obj, int idx)
{
    if (!obj || obj->type != JSON_OBJ || idx < 0 || idx >= obj->n) return NULL;
    return obj->keys[idx];
}

const json_value_t *json_val_at(const json_value_t *obj, int idx)
{
    if (!obj || obj->type != JSON_OBJ || idx < 0 || idx >= obj->n) return NULL;
    return obj->items[idx];
}

const char *json_str(const json_value_t *v, const char *def)
{
    return (v && v->type == JSON_STR) ? v->str : def;
}

void json_escape(const char *in, char *out, size_t cap)
{
    size_t o = 0;
    for (const unsigned char *p = (const unsigned char *)in; p && *p && o + 7 < cap; p++) {
        switch (*p) {
        case '"': out[o++] = '\\'; out[o++] = '"'; break;
        case '\\': out[o++] = '\\'; out[o++] = '\\'; break;
        case '\n': out[o++] = '\\'; out[o++] = 'n'; break;
        case '\r': out[o++] = '\\'; out[o++] = 'r'; break;
        case '\t': out[o++] = '\\'; out[o++] = 't'; break;
        default:
            if (*p < 0x20) o += (size_t)snprintf(out + o, cap - o, "\\u%04x", *p);
            else out[o++] = (char)*p;
        }
    }
    out[o] = '\0';
}

/* ----------------------------------------------------------- serializer --- */

static void dump_value(sbuf_t *b, const json_value_t *v, int depth)
{
    char pad[64];
    int pn = depth * 2;
    if (pn > 40) pn = 40;
    memset(pad, ' ', (size_t)pn);
    pad[pn] = '\0';

    switch (v->type) {
    case JSON_NULL: sb_add(b, "null"); break;
    case JSON_BOOL: sb_add(b, v->num ? "true" : "false"); break;
    case JSON_NUM: sb_addf(b, "%g", v->num); break;
    case JSON_STR: sb_add_json_str(b, v->str ? v->str : ""); break;
    case JSON_ARR:
        if (v->n == 0) {
            sb_add(b, "[]");
            break;
        }
        sb_add(b, "[\n");
        for (int i = 0; i < v->n; i++) {
            char p2[64];
            memset(p2, ' ', (size_t)(pn + 2 < 60 ? pn + 2 : 60));
            p2[pn + 2 < 60 ? pn + 2 : 60] = '\0';
            sb_add(b, p2);
            dump_value(b, v->items[i], depth + 1);
            if (i + 1 < v->n) sb_add(b, ",");
            sb_add(b, "\n");
        }
        sb_add(b, pad);
        sb_add(b, "]");
        break;
    case JSON_OBJ:
        if (v->n == 0) {
            sb_add(b, "{}");
            break;
        }
        sb_add(b, "{\n");
        for (int i = 0; i < v->n; i++) {
            char p2[64];
            int n2 = pn + 2 < 60 ? pn + 2 : 60;
            memset(p2, ' ', (size_t)n2);
            p2[n2] = '\0';
            sb_add(b, p2);
            sb_add_json_str(b, v->keys[i]);
            sb_add(b, ": ");
            dump_value(b, v->items[i], depth + 1);
            if (i + 1 < v->n) sb_add(b, ",");
            sb_add(b, "\n");
        }
        sb_add(b, pad);
        sb_add(b, "}");
        break;
    }
}

char *json_serialize(const json_value_t *v)
{
    if (!v) return NULL;
    sbuf_t b = {0};
    dump_value(&b, v, 0);
    sb_add(&b, "\n");
    return b.buf;
}
