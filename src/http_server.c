// Tiny HTTP/1.0-style server on lwIP raw TCP API (NO_SYS, main-loop context).
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "lwip/ip.h"
#include "lwip/tcp.h"
#include "lwip/sys.h"

#include "body_parse.h"
#include "config.h"
#include "http_server.h"
#include "message.h"

#define REQ_MAX          (MESSAGE_MAX_BYTES * 3 + 2048) // url-encoded / \u-escaped body + headers
#define REQ_INITIAL      1024                           // the request buffer grows from here on demand
#define HDR_RESERVE      256                            // room for response headers in front of a body
#define POLL_INTERVAL    2                              // x 0.5 s
#define IDLE_POLLS       (10 * 2 / POLL_INTERVAL)       // close after 10 s without progress

#define CT_TEXT "text/plain; charset=utf-8"
#define CT_JSON "application/json; charset=utf-8"
#define CT_HTML "text/html; charset=utf-8"

//--------------------------------------------------------------------+
// Web pages (web/*.html, embedded at build time)
//--------------------------------------------------------------------+
#include "viewer_html.h"
#include "sender_html.h"

static const struct netif *pc_netif; // connections from here are the PC, all others are Wi-Fi devices
static char info_json[192];

//--------------------------------------------------------------------+
// Connection handling
//--------------------------------------------------------------------+
typedef struct {
    struct tcp_pcb *pcb;
    size_t len;
    bool from_pc;    // came in over USB
    bool responding;
    bool continued; // "100 Continue" already sent
    uint8_t idle;
    uint8_t *tx_buf; // owned response buffer
    size_t tx_len;
    size_t tx_off;
    char *buf;       // request, grown on demand up to REQ_MAX (+1 for a NUL)
    size_t cap;
} http_conn_t;

// Each side reads (and clears) the texts sent by the other one.
static message_box_t conn_inbox(const http_conn_t *c) {
    return c->from_pc ? MESSAGE_TO_PC : MESSAGE_TO_WIFI;
}

static message_box_t conn_outbox(const http_conn_t *c) {
    return c->from_pc ? MESSAGE_TO_WIFI : MESSAGE_TO_PC;
}

static void conn_free(http_conn_t *c) {
    free(c->tx_buf);
    free(c->buf);
    free(c);
}

// Make room for `need` bytes in the request buffer. Returns false if out of memory.
static bool conn_reserve(http_conn_t *c, size_t need) {
    if (need <= c->cap) {
        return true;
    }
    size_t cap = c->cap ? c->cap : REQ_INITIAL;
    while (cap < need) {
        cap *= 2;
    }
    if (cap > REQ_MAX + 1) {
        cap = REQ_MAX + 1;
    }
    char *b = realloc(c->buf, cap);
    if (!b) {
        return false;
    }
    c->buf = b;
    c->cap = cap;
    return true;
}

static err_t conn_close(http_conn_t *c) {
    struct tcp_pcb *pcb = c->pcb;
    tcp_arg(pcb, NULL);
    tcp_recv(pcb, NULL);
    tcp_sent(pcb, NULL);
    tcp_poll(pcb, NULL, 0);
    tcp_err(pcb, NULL);
    conn_free(c);
    if (tcp_close(pcb) != ERR_OK) {
        tcp_abort(pcb);
        return ERR_ABRT;
    }
    return ERR_OK;
}

static void conn_push(http_conn_t *c) {
    while (c->tx_off < c->tx_len) {
        size_t n = c->tx_len - c->tx_off;
        size_t room = tcp_sndbuf(c->pcb);
        if (room == 0) {
            break;
        }
        if (n > room) {
            n = room;
        }
        if (tcp_write(c->pcb, c->tx_buf + c->tx_off, (u16_t)n, TCP_WRITE_FLAG_COPY) != ERR_OK) {
            break; // retry from sent/poll callback
        }
        c->tx_off += n;
    }
    tcp_output(c->pcb);
}

// Push pending output; close once the response is written and acknowledged.
// Returns ERR_ABRT if the pcb was aborted (lwIP callbacks must pass that on).
static err_t conn_flush(http_conn_t *c) {
    if (!c->responding) {
        return ERR_OK;
    }
    conn_push(c);
    if (c->tx_off >= c->tx_len && tcp_sndqueuelen(c->pcb) == 0) {
        return conn_close(c);
    }
    return ERR_OK;
}

static const char *status_text(int code) {
    switch (code) {
    case 200: return "OK";
    case 204: return "No Content";
    case 400: return "Bad Request";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 413: return "Payload Too Large";
    case 503: return "Service Unavailable";
    default:  return "Error";
    }
}

static int format_header(char *hdr, size_t cap, int code, const char *ctype, size_t body_len) {
    return snprintf(hdr, cap,
                    "HTTP/1.1 %d %s\r\n"
                    "Content-Type: %s\r\n"
                    "Content-Length: %u\r\n"
                    "Cache-Control: no-store\r\n"
                    "X-Content-Type-Options: nosniff\r\n"
                    "Connection: close\r\n\r\n",
                    code, status_text(code), ctype, (unsigned)body_len);
}

// Send a body that was built at buf + HDR_RESERVE; takes ownership of buf (no copy,
// so large responses need the memory only once). The header goes right in front of it.
static void send_owned(http_conn_t *c, int code, const char *ctype, char *buf, size_t body_len) {
    char hdr[HDR_RESERVE];
    int hlen = format_header(hdr, sizeof(hdr), code, ctype, body_len);
    memcpy(buf + HDR_RESERVE - hlen, hdr, hlen);
    c->responding = true;
    c->tx_buf = (uint8_t *)buf;
    c->tx_off = HDR_RESERVE - hlen;
    c->tx_len = HDR_RESERVE + body_len;
    conn_push(c);
}

static void send_response(http_conn_t *c, int code, const char *ctype, const void *body, size_t body_len) {
    char *buf = malloc(HDR_RESERVE + body_len);
    if (!buf) {
        c->responding = true; // nothing to send: the connection is just closed
        return;
    }
    memcpy(buf + HDR_RESERVE, body, body_len);
    send_owned(c, code, ctype, buf, body_len);
}

static void send_text(http_conn_t *c, int code, const char *text) {
    send_response(c, code, CT_TEXT, text, strlen(text));
}

static void send_oom(http_conn_t *c) {
    send_text(c, 503, "out of memory\n");
}

// {"ok":true,"<key>":<value>}
static void send_ok(http_conn_t *c, const char *key, uint32_t value) {
    char resp[48];
    int n = snprintf(resp, sizeof(resp), "{\"ok\":true,\"%s\":%lu}", key, (unsigned long)value);
    send_response(c, 200, CT_JSON, resp, n);
}

// Escape src as a JSON string body (without quotes) into out (may be NULL to just measure).
static size_t json_escape(const char *src, size_t n, char *out) {
    size_t o = 0;
    for (size_t i = 0; i < n; i++) {
        uint8_t ch = (uint8_t)src[i];
        const char *esc = NULL;
        char ubuf[7];
        switch (ch) {
        case '"':  esc = "\\\""; break;
        case '\\': esc = "\\\\"; break;
        case '\n': esc = "\\n"; break;
        case '\r': esc = "\\r"; break;
        case '\t': esc = "\\t"; break;
        default:
            if (ch < 0x20) {
                snprintf(ubuf, sizeof(ubuf), "\\u%04x", ch);
                esc = ubuf;
            }
        }
        if (esc) {
            size_t l = strlen(esc);
            if (out) {
                memcpy(out + o, esc, l);
            }
            o += l;
        } else {
            if (out) {
                out[o] = (char)ch; // UTF-8 bytes pass through unchanged
            }
            o++;
        }
    }
    return o;
}

// Read an unsigned integer parameter from a query string ("a=1&b=2"). Returns false if absent.
static bool query_u32(const char *query, const char *key, uint32_t *out) {
    size_t klen = strlen(key);
    const char *p = query;
    while (p && *p) {
        if (strncmp(p, key, klen) == 0 && p[klen] == '=') {
            *out = strtoul(p + klen + 1, NULL, 10);
            return true;
        }
        p = strchr(p, '&');
        if (p) {
            p++;
        }
    }
    return false;
}

// GET /api/messages.json[?gen=G&since=ID]
// With a matching gen, only entries with id > since are returned ("full":false);
// otherwise the whole log is returned ("full":true) and the client should start over.
static void send_messages_json(http_conn_t *c, const char *query) {
    message_box_t box = conn_inbox(c);
    uint32_t gen = message_generation(box), q_gen, since = 0;
    bool full = !(query_u32(query, "gen", &q_gen) && q_gen == gen && query_u32(query, "since", &since));
    if (full) {
        since = 0;
    }
    uint32_t now = sys_now();
    size_t n = message_count(box);

    // pass 1: measure
    size_t cap = 160;
    message_entry_t e;
    for (size_t i = 0; i < n; i++) {
        if (message_get(box, i, &e) && e.id > since) {
            cap += 64 + json_escape(e.text, e.len, NULL);
        }
    }
    char *buf = malloc(HDR_RESERVE + cap);
    if (!buf) {
        send_oom(c);
        return;
    }
    char *out = buf + HDR_RESERVE;
    // pass 2: write
    size_t o = snprintf(out, cap, "{\"gen\":%lu,\"last_id\":%lu,\"count\":%u,\"trimmed\":%s,\"full\":%s,\"items\":[",
                        (unsigned long)gen, (unsigned long)message_last_id(box), (unsigned)n,
                        message_trimmed(box) ? "true" : "false", full ? "true" : "false");
    bool first = true;
    for (size_t i = 0; i < n; i++) {
        if (!message_get(box, i, &e) || e.id <= since) {
            continue;
        }
        o += snprintf(out + o, cap - o, "%s{\"id\":%lu,\"age_ms\":%lu,\"text\":\"", first ? "" : ",",
                      (unsigned long)e.id, (unsigned long)(now - e.time_ms));
        o += json_escape(e.text, e.len, out + o);
        out[o++] = '"';
        out[o++] = '}';
        first = false;
    }
    out[o++] = ']';
    out[o++] = '}';
    send_owned(c, 200, CT_JSON, buf, o);
}

// GET /api/message: all texts for this side as plain text, separated by a newline
static void send_messages_text(http_conn_t *c) {
    message_box_t box = conn_inbox(c);
    size_t n = message_count(box), total = 0;
    message_entry_t e;
    for (size_t i = 0; i < n; i++) {
        message_get(box, i, &e);
        total += e.len + 1;
    }
    char *buf = malloc(HDR_RESERVE + total);
    if (!buf) {
        send_oom(c);
        return;
    }
    char *out = buf + HDR_RESERVE;
    size_t o = 0;
    for (size_t i = 0; i < n; i++) {
        message_get(box, i, &e);
        memcpy(out + o, e.text, e.len);
        o += e.len;
        out[o++] = '\n';
    }
    send_owned(c, 200, CT_TEXT, buf, o);
}

// POST /api/message: store a text for the other side. The body is raw UTF-8, a form (msg=) or JSON ({"msg":..})
static void handle_post_message(http_conn_t *c, const char *ctype, const char *body, size_t body_len) {
    bool json = ctype && strncasecmp(ctype, "application/json", 16) == 0;
    bool form = ctype && strncasecmp(ctype, "application/x-www-form-urlencoded", 33) == 0;
    const uint8_t *text = (const uint8_t *)body;
    uint8_t *decoded = NULL;
    int r = body_len > MESSAGE_MAX_BYTES ? FIELD_TOO_LONG : (int)body_len;

    if (json || form) {
        // The decoded text is never longer than the encoded body (+1: never malloc(0))
        size_t cap = body_len < MESSAGE_MAX_BYTES ? body_len : MESSAGE_MAX_BYTES;
        decoded = malloc(cap + 1);
        if (!decoded) {
            send_oom(c);
            return;
        }
        r = json ? json_text_field(body, body_len, decoded, cap) : form_text_field(body, body_len, decoded, cap);
        text = decoded;
    }

    if (r == FIELD_TOO_LONG) {
        char msg[64];
        snprintf(msg, sizeof(msg), "message too long (max %d bytes)\n", MESSAGE_MAX_BYTES);
        send_text(c, 413, msg);
    } else if (r == FIELD_MISSING) {
        send_text(c, 400, "the body needs a field \"msg\", \"text\" or \"message\"\n");
    } else if (r == FIELD_MALFORMED) {
        send_text(c, 400, "malformed JSON\n");
    } else if (r == 0) { // never store empty messages
        send_text(c, 400, "message is empty\n");
    } else if (!message_add(conn_outbox(c), text, (size_t)r)) {
        send_text(c, 400, "message must be valid UTF-8\n");
    } else {
        send_ok(c, "id", message_last_id(conn_outbox(c)));
    }
    free(decoded);
}

// Find header value (case-insensitive name) inside the header block; returns pointer or NULL.
static const char *header_value(const char *hdrs, const char *name) {
    size_t nlen = strlen(name);
    const char *line = strstr(hdrs, "\r\n");
    while (line && line[2] != '\r' && line[2] != '\0') {
        line += 2;
        if (strncasecmp(line, name, nlen) == 0 && line[nlen] == ':') {
            const char *v = line + nlen + 1;
            while (*v == ' ' || *v == '\t') {
                v++;
            }
            return v;
        }
        line = strstr(line, "\r\n");
    }
    return NULL;
}

// Keep other web sites, open in a browser that can reach the Pico, away from the texts.
// - Host must be the Pico's address: a foreign name pointed at it (DNS rebinding) is refused
// - Origin, which browsers add to cross-site requests, must be the Pico itself
// Clients that send neither header (scripts, automation apps) are not affected.
static bool request_allowed(const http_conn_t *c) {
    const char *host = header_value(c->buf, "Host");
    const char *origin = header_value(c->buf, "Origin");
    if (!host) {
        return !origin;
    }
    char ip[16];
    ip4addr_ntoa_r(ip_2_ip4(&c->pcb->local_ip), ip, sizeof(ip));
    size_t ip_len = strlen(ip), host_len = strcspn(host, " \t\r\n");
    if (strncmp(host, ip, ip_len) != 0 || (host_len != ip_len && host[ip_len] != ':')) {
        return false;
    }
    return !origin || (strncmp(origin, "http://", 7) == 0 && strncmp(origin + 7, host, host_len) == 0 &&
                       strcspn(origin + 7, " \t\r\n") == host_len);
}

// Handle the request once headers and body are complete (sets c->responding).
static void try_handle_request(http_conn_t *c) {
    c->buf[c->len] = '\0';
    const char *hend = strstr(c->buf, "\r\n\r\n");
    if (!hend) {
        if (c->len >= REQ_MAX) {
            send_text(c, 413, "request too large\n");
        }
        return;
    }
    size_t header_len = (size_t)(hend - c->buf) + 4;

    const char *cl = header_value(c->buf, "Content-Length");
    size_t content_len = cl ? strtoul(cl, NULL, 10) : 0;
    if (header_len + content_len > REQ_MAX) {
        send_text(c, 413, "request too large\n");
        return;
    }
    if (c->len < header_len + content_len) {
        // curl and others wait (~1 s) for this before sending a larger body
        const char *expect = header_value(c->buf, "Expect");
        if (!c->continued && expect && strncasecmp(expect, "100-continue", 12) == 0) {
            static const char cont[] = "HTTP/1.1 100 Continue\r\n\r\n";
            if (tcp_write(c->pcb, cont, sizeof(cont) - 1, 0) == ERR_OK) {
                tcp_output(c->pcb);
                c->continued = true;
            }
        }
        return; // wait for the rest of the body
    }

    if (!request_allowed(c)) {
        send_text(c, 403, "requests from other sites are not allowed\n");
        return;
    }

    // Request line: METHOD SP PATH SP VERSION
    char method[8] = {0}, path[64] = {0};
    if (sscanf(c->buf, "%7s %63s", method, path) != 2) {
        send_text(c, 400, "bad request\n");
        return;
    }
    const char *query = "";
    char *q = strchr(path, '?');
    if (q) {
        *q = '\0';
        query = q + 1;
    }

    const char *body = c->buf + header_len;

    bool is_get = strcmp(method, "GET") == 0;

    if (strcmp(path, "/") == 0 || strcmp(path, "/view") == 0 || strcmp(path, "/send") == 0) {
        if (!is_get) {
            send_text(c, 405, "method not allowed\n");
            return;
        }
        // "/" -> PC page on the USB side, phone page on the Wi-Fi side
        bool viewer = strcmp(path, "/view") == 0 || (strcmp(path, "/") == 0 && c->from_pc);
        if (viewer) {
            send_response(c, 200, CT_HTML, viewer_html, viewer_html_len);
        } else {
            send_response(c, 200, CT_HTML, sender_html, sender_html_len);
        }
    } else if (strcmp(path, "/api/message") == 0) {
        if (is_get) {
            send_messages_text(c);
        } else if (strcmp(method, "POST") == 0 || strcmp(method, "PUT") == 0) {
            handle_post_message(c, header_value(c->buf, "Content-Type"), body, content_len);
        } else if (strcmp(method, "DELETE") == 0) {
            message_clear(conn_inbox(c));
            send_ok(c, "gen", message_generation(conn_inbox(c)));
        } else if (strcmp(method, "OPTIONS") == 0) {
            send_response(c, 204, CT_TEXT, "", 0);
        } else {
            send_text(c, 405, "method not allowed\n");
        }
    } else if (strcmp(path, "/api/messages.json") == 0) {
        send_messages_json(c, query);
    } else if (strcmp(path, "/api/info") == 0) {
        send_response(c, 200, CT_JSON, info_json, strlen(info_json));
    } else {
        send_text(c, 404, "not found\n");
    }
}

static err_t on_recv(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t err) {
    http_conn_t *c = (http_conn_t *)arg;
    if (!p || err != ERR_OK) {
        if (p) {
            pbuf_free(p);
        }
        return conn_close(c); // peer closed
    }

    tcp_recved(pcb, p->tot_len);
    c->idle = 0;
    if (!c->responding) {
        size_t room = REQ_MAX - c->len;
        size_t n = p->tot_len < room ? p->tot_len : room;
        if (conn_reserve(c, c->len + n + 1)) {
            pbuf_copy_partial(p, c->buf + c->len, (u16_t)n, 0);
            c->len += n;
            try_handle_request(c);
        } else {
            send_oom(c);
        }
    }
    pbuf_free(p);
    return conn_flush(c);
}

static err_t on_sent(void *arg, struct tcp_pcb *pcb, u16_t len) {
    (void)pcb;
    (void)len;
    http_conn_t *c = (http_conn_t *)arg;
    c->idle = 0;
    return conn_flush(c);
}

static err_t on_poll(void *arg, struct tcp_pcb *pcb) {
    (void)pcb;
    http_conn_t *c = (http_conn_t *)arg;
    if (++c->idle >= IDLE_POLLS) {
        return conn_close(c);
    }
    return conn_flush(c);
}

static void on_err(void *arg, err_t err) {
    (void)err;
    conn_free((http_conn_t *)arg); // the pcb is already freed by lwIP
}

static err_t on_accept(void *arg, struct tcp_pcb *pcb, err_t err) {
    (void)arg;
    if (err != ERR_OK || !pcb) {
        return ERR_VAL;
    }
    http_conn_t *c = calloc(1, sizeof(http_conn_t));
    if (!c) {
        tcp_abort(pcb);
        return ERR_ABRT;
    }
    c->pcb = pcb;
    // Told apart by interface, not by address: a Wi-Fi device can reach the USB-side
    // address too (the Pico is its gateway). Valid here: lwIP accepts from tcp_input().
    c->from_pc = ip_current_input_netif() == pc_netif;
    tcp_arg(pcb, c);
    tcp_recv(pcb, on_recv);
    tcp_sent(pcb, on_sent);
    tcp_poll(pcb, on_poll, POLL_INTERVAL);
    tcp_err(pcb, on_err);
    return ERR_OK;
}

bool http_server_init(const struct netif *usb_netif, const ip4_addr_t *wifi_addr) {
    pc_netif = usb_netif;
    char ip[16];
    ip4addr_ntoa_r(wifi_addr, ip, sizeof(ip));
    char host[24]; // ip[:port]
    if (HTTP_PORT == 80) {
        snprintf(host, sizeof(host), "%s", ip);
    } else {
        snprintf(host, sizeof(host), "%s:%d", ip, HTTP_PORT);
    }
    snprintf(info_json, sizeof(info_json),
             "{\"ssid\":\"%s\",\"wifi_ip\":\"%s\",\"send_url\":\"http://%s/\",\"max_bytes\":%d}",
             WIFI_SSID, ip, host, MESSAGE_MAX_BYTES);
    struct tcp_pcb *pcb = tcp_new_ip_type(IPADDR_TYPE_ANY);
    if (!pcb || tcp_bind(pcb, IP_ANY_TYPE, HTTP_PORT) != ERR_OK) {
        printf("http: bind failed\n");
        if (pcb) {
            tcp_close(pcb);
        }
        return false;
    }
    struct tcp_pcb *lpcb = tcp_listen_with_backlog(pcb, 4);
    if (!lpcb) {
        printf("http: listen failed\n");
        tcp_close(pcb);
        return false;
    }
    tcp_accept(lpcb, on_accept);
    return true;
}
