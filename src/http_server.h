#ifndef HTTP_SERVER_H
#define HTTP_SERVER_H

#include <stdbool.h>

#include "lwip/ip4_addr.h"
#include "lwip/netif.h"

// Start the HTTP server on HTTP_PORT (all interfaces).
// There are two sides: the PC (connections over USB) and the Wi-Fi devices. Texts posted
// by one side are read and cleared by the other; the paths are the same for both.
//   GET    /                  -> PC page (viewer.html) over USB, phone page (sender.html) over Wi-Fi
//   GET    /view, /send       -> force the PC / phone page
//   GET    /api/message       -> all texts for this side, newline separated, text/plain; charset=utf-8
//   GET    /api/messages.json[?gen=G&since=ID]
//                             -> {"gen","last_id","count","trimmed","full","items":[{"id","age_ms","text"}]}
//                                (only entries newer than ID when gen matches)
//   POST   /api/message       -> send a text to the other side
//                                (raw UTF-8 body, form field msg= or JSON {"msg":..})
//   DELETE /api/message       -> clear all texts for this side
//   GET    /api/info          -> {"ssid":..,"wifi_ip":..,"send_url":..,"max_bytes":N}
// Requests made by other web sites (foreign Origin or Host header) get 403.
// usb_netif: the interface the PC is on, wifi_addr: shown in /api/info
// Returns false if the listening socket could not be opened.
bool http_server_init(const struct netif *usb_netif, const ip4_addr_t *wifi_addr);

#endif
