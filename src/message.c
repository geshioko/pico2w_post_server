// Append-only message log (main-loop context only, no locking needed)
#include <stdio.h>
#include <string.h>

#include "lwip/sys.h"

#include "message.h"

typedef struct {
    uint32_t id;
    uint32_t time_ms;
    uint32_t off; // offset into pool
    uint32_t len;
} entry_t;

static entry_t entries[MESSAGE_LOG_ENTRIES];
static size_t count;
static char pool[MESSAGE_LOG_BYTES];
static size_t pool_used;

static uint32_t next_id = 1;
static uint32_t generation;
static bool trimmed;

// Strict UTF-8 check (no overlongs, no surrogates, <= U+10FFFF, no NUL)
static bool utf8_valid(const uint8_t *s, size_t n) {
    size_t i = 0;
    while (i < n) {
        uint8_t c = s[i];
        if (c == 0) {
            return false;
        }
        if (c < 0x80) {
            i++;
            continue;
        }
        size_t len;
        uint32_t cp;
        if ((c & 0xE0) == 0xC0) {
            len = 2;
            cp = c & 0x1F;
        } else if ((c & 0xF0) == 0xE0) {
            len = 3;
            cp = c & 0x0F;
        } else if ((c & 0xF8) == 0xF0) {
            len = 4;
            cp = c & 0x07;
        } else {
            return false;
        }
        if (i + len > n) {
            return false;
        }
        for (size_t k = 1; k < len; k++) {
            if ((s[i + k] & 0xC0) != 0x80) {
                return false;
            }
            cp = (cp << 6) | (s[i + k] & 0x3F);
        }
        if ((len == 2 && cp < 0x80) || (len == 3 && cp < 0x800) || (len == 4 && cp < 0x10000) ||
            cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
            return false;
        }
        i += len;
    }
    return true;
}

static void drop_oldest(void) {
    if (count == 0) {
        return;
    }
    uint32_t n = entries[0].len;
    memmove(pool, pool + n, pool_used - n);
    pool_used -= n;
    memmove(&entries[0], &entries[1], (count - 1) * sizeof(entry_t));
    count--;
    for (size_t i = 0; i < count; i++) {
        entries[i].off -= n;
    }
    trimmed = true;
}

bool message_add(const uint8_t *data, size_t len) {
    // the length check also guarantees the loop below terminates
    if (len > MESSAGE_MAX_BYTES || !utf8_valid(data, len)) {
        printf("message rejected (%u bytes, too long or invalid UTF-8)\n", (unsigned)len);
        return false;
    }
    while (count == MESSAGE_LOG_ENTRIES || pool_used + len > sizeof(pool)) {
        drop_oldest();
    }
    entry_t *e = &entries[count++];
    e->id = next_id++;
    e->time_ms = sys_now();
    e->off = pool_used;
    e->len = len;
    memcpy(pool + pool_used, data, len);
    pool_used += len;
    // Log only the start: printing 16 KB at 115200 bps would stall the main loop for ~1.4 s
    const size_t preview = 96;
    printf("message #%lu (%u bytes, %u kept): %.*s%s\n", (unsigned long)e->id, (unsigned)len,
           (unsigned)count, (int)(len < preview ? len : preview), (const char *)data, len > preview ? "..." : "");
    return true;
}

void message_clear(void) {
    count = 0;
    pool_used = 0;
    trimmed = false;
    generation++;
    printf("messages cleared (generation %lu)\n", (unsigned long)generation);
}

size_t message_count(void) {
    return count;
}

bool message_get(size_t index, message_entry_t *out) {
    if (index >= count) {
        return false;
    }
    const entry_t *e = &entries[index];
    out->id = e->id;
    out->time_ms = e->time_ms;
    out->text = pool + e->off;
    out->len = e->len;
    return true;
}

uint32_t message_generation(void) {
    return generation;
}

uint32_t message_last_id(void) {
    return next_id - 1;
}

bool message_trimmed(void) {
    return trimmed;
}
