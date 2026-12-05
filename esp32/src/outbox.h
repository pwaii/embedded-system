// outbox.h — ordered queue of pending Firebase writes (docs/cloud.md §2)
//
// Every DB write except STATE goes through here, so turns played while WiFi is down are kept and
// uploaded later in the same order. Pure C++ (no Arduino, no locking) so it can be unit-tested on a
// PC; main.cpp wraps every call in a FreeRTOS mutex because two tasks share it.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "config.h"

enum OutboxOp : uint8_t {
    OP_PUT   = 0,   // replace the node        (HTTP PUT)
    OP_PATCH = 1,   // merge fields into node  (HTTP PATCH)
};

struct OutboxEntry {
    uint32_t seq;                     // assigned by outbox_push; used by outbox_pop_if
    uint8_t  op;                      // OutboxOp
    char     path[OUTBOX_PATH_LEN];   // e.g. "/games/9f03c2aa/turns/t007" (no ".json")
    char     body[OUTBOX_BODY_LEN];   // JSON
};

struct Outbox {
    OutboxEntry items[OUTBOX_CAPACITY];
    uint16_t    head;      // index of the oldest entry
    uint16_t    count;
    uint32_t    next_seq;
    uint32_t    dropped;   // entries lost because the queue was full (oldest dropped first)
};

void outbox_init(Outbox *q);

// Append a copy of *e. When full, the oldest entry is dropped (q->dropped++) to make room.
void outbox_push(Outbox *q, const OutboxEntry *e);

// Copy the oldest entry to *out without removing it. Returns false if empty.
bool outbox_peek(const Outbox *q, OutboxEntry *out);

// Remove the oldest entry only if it is still the one with this seq (it may have been dropped
// by a push while the upload was in flight). Returns true if something was removed.
bool outbox_pop_if(Outbox *q, uint32_t seq);

static inline uint16_t outbox_count(const Outbox *q) { return q->count; }
