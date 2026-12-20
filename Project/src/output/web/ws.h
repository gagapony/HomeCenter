#ifndef OUTPUT_WEB_WS_H
#define OUTPUT_WEB_WS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Minimal RFC6455 server side: just enough for one viewer and small input
 * frames. No extensions, no fragmentation. */

/* Answers the upgrade request. 0 = fd is now a websocket. */
int ws_accept(int fd, const char *http_request);

int ws_send_text(int fd, const char *text);
int ws_send_binary(int fd, const void *data, size_t len);

typedef void (*ws_data_fn)(void *ctx, const uint8_t *data, size_t len, bool ping);
int ws_send_pong(int fd, const uint8_t *data, size_t len);

/* Consumes complete client frames from buf. Returns the bytes used; *closed is
 * set when the client sent a close frame. */
size_t ws_consume(const uint8_t *buf, size_t len, void *ctx, ws_data_fn on_data, bool *closed);

#endif
