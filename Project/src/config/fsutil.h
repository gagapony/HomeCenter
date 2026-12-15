#ifndef CONFIG_FSUTIL_H
#define CONFIG_FSUTIL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Small string/file helpers shared by the config and plugin modules. */

typedef struct {
    char *buf;
    size_t len, cap;
} sbuf_t;

void sb_add(sbuf_t *b, const char *s);
void sb_addf(sbuf_t *b, const char *fmt, ...);
void sb_add_json_str(sbuf_t *b, const char *s); /* quoted + escaped */

char *read_file(const char *path, size_t *out_len); /* malloc'd, NUL terminated */
bool write_file_atomic(const char *path, const void *data, size_t len);
bool mkdir_p(const char *path);
void rm_rf(const char *path);
bool valid_file_name(const char *n); /* flat, safe file name */
uint8_t *b64_decode(const char *in, size_t *out_len);

#endif
