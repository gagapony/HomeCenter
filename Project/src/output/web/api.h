#ifndef OUTPUT_WEB_API_H
#define OUTPUT_WEB_API_H

#include <stdbool.h>

/* JSON admin api served under /api/ :
 *   GET  /api/config                 host config
 *   POST /api/config                 {"pages":[...],"server":{"allow":[...],"port":N}}
 *   GET  /api/plugins                plugins + per-plugin title/subtitle/status
 *   POST /api/plugins/save/ID        {"config":{..},"style":{..}} -> config/style json
 *   POST /api/plugins/install        {"id":"@owner/name","files":[{name,text|base64}]} (text or base64)
 *   POST /api/plugins/remove/ID      delete plugin folder
 *   GET  /api/wallpaper              current wallpaper file
 *   POST /api/wallpaper              raw jpg/png body -> assets/wallpaper-upload.*
 * Returns true when the path belonged to the api (the response was sent). */
bool api_handle(int fd, const char *method, const char *path, const char *req, int upload_max);

#endif
