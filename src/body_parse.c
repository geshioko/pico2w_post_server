// Text extraction from POST bodies: a minimal JSON reader (just enough to pull one
// string field out of a flat object) and an x-www-form-urlencoded field decoder.
#include <stdbool.h>
#include <string.h>

#include "body_parse.h"

static bool is_text_key(const void *key, size_t n) {
    static const char *const keys[] = {"msg", "text", "message"};
    for (size_t k = 0; k < sizeof(keys) / sizeof(keys[0]); k++) {
        if (n == strlen(keys[k]) && memcmp(key, keys[k], n) == 0) {
            return true;
        }
    }
    return false;
}

static int hex_digit(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

//--------------------------------------------------------------------+
// JSON
//--------------------------------------------------------------------+
typedef struct {
    const char *p;
    const char *end;
} js_t;

static void js_ws(js_t *j) {
    while (j->p < j->end && (*j->p == ' ' || *j->p == '\t' || *j->p == '\n' || *j->p == '\r')) {
        j->p++;
    }
}

static bool js_peek(const js_t *j, char ch) {
    return j->p < j->end && *j->p == ch;
}

static bool hex4(const char *p, const char *end, uint32_t *out) {
    if (end - p < 4) {
        return false;
    }
    uint32_t v = 0;
    for (int i = 0; i < 4; i++) {
        int d = hex_digit(p[i]);
        if (d < 0) {
            return false;
        }
        v = v << 4 | (uint32_t)d;
    }
    *out = v;
    return true;
}

static int utf8_encode(uint32_t cp, uint8_t b[4]) {
    if (cp < 0x80) {
        b[0] = cp;
        return 1;
    }
    if (cp < 0x800) {
        b[0] = 0xC0 | (cp >> 6);
        b[1] = 0x80 | (cp & 0x3F);
        return 2;
    }
    if (cp < 0x10000) {
        b[0] = 0xE0 | (cp >> 12);
        b[1] = 0x80 | ((cp >> 6) & 0x3F);
        b[2] = 0x80 | (cp & 0x3F);
        return 3;
    }
    b[0] = 0xF0 | (cp >> 18);
    b[1] = 0x80 | ((cp >> 12) & 0x3F);
    b[2] = 0x80 | ((cp >> 6) & 0x3F);
    b[3] = 0x80 | (cp & 0x3F);
    return 4;
}

// Parse a JSON string at j->p. With dst == NULL the string is only validated/skipped.
static int js_string(js_t *j, uint8_t *dst, size_t cap) {
    if (!js_peek(j, '"')) {
        return FIELD_MALFORMED;
    }
    j->p++;
    size_t o = 0;
    bool over = false;
    while (j->p < j->end) {
        uint8_t c = (uint8_t)*j->p++;
        uint8_t b[4];
        int n;
        if (c == '"') {
            return over ? FIELD_TOO_LONG : (int)o;
        }
        if (c == '\\') {
            if (j->p >= j->end) {
                return FIELD_MALFORMED;
            }
            uint32_t cp;
            switch (*j->p++) {
            case '"':  cp = '"'; break;
            case '\\': cp = '\\'; break;
            case '/':  cp = '/'; break;
            case 'b':  cp = '\b'; break;
            case 'f':  cp = '\f'; break;
            case 'n':  cp = '\n'; break;
            case 'r':  cp = '\r'; break;
            case 't':  cp = '\t'; break;
            case 'u':
                if (!hex4(j->p, j->end, &cp)) {
                    return FIELD_MALFORMED;
                }
                j->p += 4;
                if (cp >= 0xD800 && cp <= 0xDBFF) { // high surrogate: needs a low one
                    uint32_t lo;
                    if (!(j->end - j->p >= 6 && j->p[0] == '\\' && j->p[1] == 'u' && hex4(j->p + 2, j->end, &lo) &&
                          lo >= 0xDC00 && lo <= 0xDFFF)) {
                        return FIELD_MALFORMED;
                    }
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    j->p += 6;
                } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                    return FIELD_MALFORMED;
                }
                break;
            default:
                return FIELD_MALFORMED;
            }
            n = utf8_encode(cp, b);
        } else if (c < 0x20) {
            return FIELD_MALFORMED; // raw control characters are not allowed in JSON strings
        } else {
            b[0] = c; // raw UTF-8 bytes are copied; validated later by message_add()
            n = 1;
        }
        if (dst) {
            if (o + n > cap) {
                over = true;
            } else {
                memcpy(dst + o, b, n);
            }
        }
        o += n;
    }
    return FIELD_MALFORMED;
}

// Skip any JSON value.
static int js_skip(js_t *j) {
    if (j->p >= j->end) {
        return FIELD_MALFORMED;
    }
    char c = *j->p;
    if (c == '"') {
        int r = js_string(j, NULL, 0);
        return r < 0 ? r : 0;
    }
    if (c == '{' || c == '[') {
        int depth = 0;
        while (j->p < j->end) {
            c = *j->p;
            if (c == '"') {
                int r = js_string(j, NULL, 0);
                if (r < 0) {
                    return r;
                }
                continue;
            }
            j->p++;
            if (c == '{' || c == '[') {
                depth++;
            } else if ((c == '}' || c == ']') && --depth == 0) {
                return 0;
            }
        }
        return FIELD_MALFORMED;
    }
    const char *start = j->p; // number / true / false / null
    while (j->p < j->end && !strchr(",}] \t\r\n", *j->p)) {
        j->p++;
    }
    return j->p > start ? 0 : FIELD_MALFORMED;
}

int json_text_field(const char *body, size_t n, uint8_t *dst, size_t cap) {
    js_t j = {body, body + n};

    js_ws(&j);
    if (js_peek(&j, '"')) {
        return js_string(&j, dst, cap);
    }
    if (!js_peek(&j, '{')) {
        return FIELD_MALFORMED;
    }
    j.p++;
    js_ws(&j);
    if (js_peek(&j, '}')) {
        return FIELD_MISSING;
    }
    for (;;) {
        uint8_t key[16];
        int klen = js_string(&j, key, sizeof(key)); // FIELD_TOO_LONG = some other, longer key
        if (klen == FIELD_MALFORMED) {
            return klen;
        }
        js_ws(&j);
        if (!js_peek(&j, ':')) {
            return FIELD_MALFORMED;
        }
        j.p++;
        js_ws(&j);
        if (klen >= 0 && is_text_key(key, (size_t)klen) && js_peek(&j, '"')) {
            return js_string(&j, dst, cap);
        }
        int r = js_skip(&j);
        if (r < 0) {
            return r;
        }
        js_ws(&j);
        if (js_peek(&j, '}')) {
            return FIELD_MISSING;
        }
        if (!js_peek(&j, ',')) {
            return FIELD_MALFORMED;
        }
        j.p++;
        js_ws(&j);
    }
}

//--------------------------------------------------------------------+
// x-www-form-urlencoded
//--------------------------------------------------------------------+

// URL-decode src[0..n) into dst (capacity cap). Returns the decoded length or FIELD_TOO_LONG.
static int url_decode(const char *src, size_t n, uint8_t *dst, size_t cap) {
    size_t o = 0;
    for (size_t i = 0; i < n; i++) {
        uint8_t ch = (uint8_t)src[i];
        if (ch == '+') {
            ch = ' ';
        } else if (ch == '%' && i + 2 < n && hex_digit(src[i + 1]) >= 0 && hex_digit(src[i + 2]) >= 0) {
            ch = (uint8_t)(hex_digit(src[i + 1]) << 4 | hex_digit(src[i + 2]));
            i += 2;
        }
        if (o >= cap) {
            return FIELD_TOO_LONG;
        }
        dst[o++] = ch;
    }
    return (int)o;
}

int form_text_field(const char *body, size_t n, uint8_t *dst, size_t cap) {
    const char *end = body + n;
    for (const char *p = body; p < end;) {
        const char *amp = memchr(p, '&', end - p);
        const char *next = amp ? amp : end;
        const char *eq = memchr(p, '=', next - p);
        if (eq && is_text_key(p, eq - p)) {
            return url_decode(eq + 1, next - (eq + 1), dst, cap);
        }
        p = next + 1;
    }
    return FIELD_MISSING;
}
