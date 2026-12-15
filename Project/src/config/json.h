#ifndef CONFIG_JSON_H
#define CONFIG_JSON_H

#include <stdbool.h>
#include <stddef.h>

/* Minimal JSON DOM: enough for config files and admin api payloads.
 * Objects keep their key order; strings are UTF-8 (basic \uXXXX supported). */

typedef enum { JSON_NULL, JSON_BOOL, JSON_NUM, JSON_STR, JSON_ARR, JSON_OBJ } json_type_t;
typedef struct json_value json_value_t;

json_value_t *json_parse(const char *text); /* NULL on syntax error */
void json_free(json_value_t *v);

json_type_t json_type(const json_value_t *v);
const json_value_t *json_get(const json_value_t *obj, const char *key);
const char *json_get_str(const json_value_t *obj, const char *key, const char *def);
int json_get_int(const json_value_t *obj, const char *key, int def);
bool json_get_bool(const json_value_t *obj, const char *key, bool def);

int json_len(const json_value_t *v);
const json_value_t *json_at(const json_value_t *v, int idx);
const char *json_key_at(const json_value_t *obj, int idx); /* object key, NULL if not an object */
const json_value_t *json_val_at(const json_value_t *obj, int idx);
const char *json_str(const json_value_t *v, const char *def);

/* esc() writes the escaped content of a JSON string (no surrounding quotes). */
void json_escape(const char *in, char *out, size_t cap);

/* Pretty-prints a DOM back to JSON text (malloc'd, caller frees). */
char *json_serialize(const json_value_t *v);

#endif
