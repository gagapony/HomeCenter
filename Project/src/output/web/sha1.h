/* Tiny SHA-1 + base64, only needed for the WebSocket opening handshake. */
#ifndef SHA1_H
#define SHA1_H

#include <stddef.h>
#include <stdint.h>

void sha1(const void *data, size_t len, uint8_t out[20]);
/* out must have room for 4*ceil(n/3)+1 bytes */
void base64_encode(const uint8_t *in, size_t n, char *out);

#endif
