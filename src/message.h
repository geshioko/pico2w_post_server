#ifndef MESSAGE_H
#define MESSAGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "config.h" // MESSAGE_MAX_BYTES, MESSAGE_LOG_BYTES, MESSAGE_LOG_ENTRIES

// Texts are appended to a log and kept until message_clear(). There is one log per
// direction; they are fully independent (own ids, generation and space).
typedef enum {
    MESSAGE_TO_PC,   // sent from Wi-Fi, read on the USB side
    MESSAGE_TO_WIFI, // sent from the PC, read by every device on the Wi-Fi
    MESSAGE_BOXES
} message_box_t;

typedef struct {
    uint32_t id;      // unique within its log, increasing (never reused, also across clears)
    uint32_t time_ms; // sys_now() at reception
    const char *text; // NOT NUL-terminated
    size_t len;
} message_entry_t;

// Call once before anything else.
void message_init(void);

// Validate (strict UTF-8, <= MESSAGE_MAX_BYTES) and append. Returns false if rejected.
bool message_add(message_box_t box, const uint8_t *data, size_t len);
void message_clear(message_box_t box);

size_t message_count(message_box_t box);
bool message_get(message_box_t box, size_t index, message_entry_t *out); // 0 = oldest
uint32_t message_generation(message_box_t box); // random at boot, incremented by message_clear()
uint32_t message_last_id(message_box_t box);    // id of the newest entry ever added (0 = none); +1 per message
bool message_trimmed(message_box_t box);        // old entries were dropped for space since the last clear

#endif
