#ifndef HTTP_SERVER_H
#define HTTP_SERVER_H

#include <stdbool.h>

#include "lwip/ip4_addr.h"

// Start the HTTP server on HTTP_PORT (all interfaces).
//   GET    /                  -> viewer page when reached via viewer_addr (USB),
//                                otherwise the sender page (Wi-Fi)
//   GET    /view, /send       -> force a page
//   GET    /api/message       -> all kept messages, newline separated, text/plain; charset=utf-8
//   GET    /api/messages.json[?gen=G&since=ID]
//                             -> {"gen","last_id","count","trimmed","full","items":[{"id","age_ms","text"}]}
//                                (only entries newer than ID when gen matches)
//   POST   /api/message       -> append a message (raw UTF-8 body, form field msg= or JSON {"msg":..})
//   DELETE /api/message       -> clear all messages
//   GET    /api/info          -> {"ssid":..,"wifi_ip":..,"send_url":..,"max_bytes":N}
// viewer_addr: the USB-side address, wifi_addr: shown in /api/info
// Returns false if the listening socket could not be opened.
bool http_server_init(const ip4_addr_t *viewer_addr, const ip4_addr_t *wifi_addr);

#endif
