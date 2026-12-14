#ifndef OUTPUT_WEB_HTTP_H
#define OUTPUT_WEB_HTTP_H

#include <stdbool.h>
#include <stddef.h>

/* Tiny GET-only http server: static files plus the websocket upgrade. */

/* Reads one request including headers. False on error/EOF/oversized. */
bool http_read_request(int fd, char *buf, size_t cap);

/* Splits "GET /path HTTP/1.1" -> method + path (query string stripped). */
bool http_method_path(const char *req, char *method, size_t mcap, char *path, size_t pcap);

void http_send_error(int fd, int code, const char *msg);

/* Sends a file from `root`; "/" maps to /index.html. 404/403 on failure. */
void http_serve_file(int fd, const char *root, const char *path);

#endif
