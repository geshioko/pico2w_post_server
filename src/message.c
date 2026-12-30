// Append-only message logs, one per direction (main-loop context only, no locking needed)
#include <stdio.h>
#include <string.h>

#include "lwip/sys.h"
#include "pico/rand.h"

#include "message.h"

typedef struct {
    uint32_t id;
    uint32_t time_ms;
    uint32_t off; // offset into pool
    uint32_t len;
} entry_t;

typedef struct {
    entry_t entries[MESSAGE_LOG_ENTRIES];
    size_t count;
    char pool[MESSAGE_LOG_BYTES];
    size_t pool_used;
    uint32_t last_id;
    uint32_t generation;
    bool trimmed;
} log_t;

static log_t logs[MESSAGE_BOXES];
static const char *const box_name[MESSAGE_BOXES] = {"to PC", "to Wi-Fi"};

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

static void drop_oldest(log_t *l) {
    if (l->count == 0) {
        return;
    }
    uint32_t n = l->entries[0].len;
    memmove(l->pool, l->pool + n, l->pool_used - n);
    l->pool_used -= n;
    memmove(&l->entries[0], &l->entries[1], (l->count - 1) * sizeof(entry_t));
    l->count--;
    for (size_t i = 0; i < l->count; i++) {
        l->entries[i].off -= n;
    }
    l->trimmed = true;
}

void message_init(void) {
    // Ids start over after a reset. A random generation makes pages that stayed open
    // across it (e.g. on a sleeping phone) reload the log instead of missing texts.
    for (int i = 0; i < MESSAGE_BOXES; i++) {
        logs[i].generation = get_rand_32();
    }
}

bool message_add(message_box_t box, const uint8_t *data, size_t len) {
    log_t *l = &logs[box];
    // the length check also guarantees the loop below terminates
    if (len > MESSAGE_MAX_BYTES || !utf8_valid(data, len)) {
        printf("message rejected (%u bytes, too long or invalid UTF-8)\n", (unsigned)len);
        return false;
    }
    while (l->count == MESSAGE_LOG_ENTRIES || l->pool_used + len > sizeof(l->pool)) {
        drop_oldest(l);
    }
    entry_t *e = &l->entries[l->count++];
    e->id = ++l->last_id;
    e->time_ms = sys_now();
    e->off = l->pool_used;
    e->len = len;
    memcpy(l->pool + l->pool_used, data, len);
    l->pool_used += len;
    // Log only the start: printing 32 KB at 115200 bps would stall the main loop for ~2.8 s
    const size_t preview = 96;
    printf("message %s #%lu (%u bytes, %u kept): %.*s%s\n", box_name[box], (unsigned long)e->id, (unsigned)len,
           (unsigned)l->count, (int)(len < preview ? len : preview), (const char *)data, len > preview ? "..." : "");
    return true;
}

void message_clear(message_box_t box) {
    log_t *l = &logs[box];
    l->count = 0;
    l->pool_used = 0;
    l->trimmed = false;
    l->generation++;
    printf("messages %s cleared (generation %lu)\n", box_name[box], (unsigned long)l->generation);
}

size_t message_count(message_box_t box) {
    return logs[box].count;
}

bool message_get(message_box_t box, size_t index, message_entry_t *out) {
    const log_t *l = &logs[box];
    if (index >= l->count) {
        return false;
    }
    const entry_t *e = &l->entries[index];
    out->id = e->id;
    out->time_ms = e->time_ms;
    out->text = l->pool + e->off;
    out->len = e->len;
    return true;
}

uint32_t message_generation(message_box_t box) {
    return logs[box].generation;
}

uint32_t message_last_id(message_box_t box) {
    return logs[box].last_id;
}

bool message_trimmed(message_box_t box) {
    return logs[box].trimmed;
}
