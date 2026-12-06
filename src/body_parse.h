#ifndef BODY_PARSE_H
#define BODY_PARSE_H

#include <stddef.h>
#include <stdint.h>

// Pull the text to store out of a POST body. The field may be named
// "msg", "text" or "message" (the first matching one wins).
// Both functions decode into dst (capacity cap) and return the decoded length,
// or one of the FIELD_* error codes.

#define FIELD_TOO_LONG  (-1)
#define FIELD_MISSING   (-2)
#define FIELD_MALFORMED (-3) // JSON only

// {"msg": "..."} or a bare JSON string "..."; unescapes \uXXXX and surrogate pairs into UTF-8.
int json_text_field(const char *body, size_t n, uint8_t *dst, size_t cap);

// msg=... in an application/x-www-form-urlencoded body.
int form_text_field(const char *body, size_t n, uint8_t *dst, size_t cap);

#endif
