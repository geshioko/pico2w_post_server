#ifndef MESSAGE_H
#define MESSAGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "config.h" // MESSAGE_MAX_BYTES, MESSAGE_LOG_BYTES, MESSAGE_LOG_ENTRIES

// Received texts are appended to a log and kept until message_clear().

typedef struct {
    uint32_t id;      // unique, increasing (never reused, also across clears)
    uint32_t time_ms; // sys_now() at reception
    const char *text; // NOT NUL-terminated
    size_t len;
} message_entry_t;

// Validate (strict UTF-8, <= MESSAGE_MAX_BYTES) and append. Returns false if rejected.
bool message_add(const uint8_t *data, size_t len);
void message_clear(void);

size_t message_count(void);
bool message_get(size_t index, message_entry_t *out); // 0 = oldest
uint32_t message_generation(void); // incremented by message_clear()
uint32_t message_last_id(void);    // id of the newest entry ever added (0 = none); +1 per message
bool message_trimmed(void);        // old entries were dropped for space since the last clear

#endif
