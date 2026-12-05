// outbox.cpp — see outbox.h
#include "outbox.h"

#include <string.h>

void outbox_init(Outbox *q)
{
    memset(q, 0, sizeof(*q));
    q->next_seq = 1;
}

void outbox_push(Outbox *q, const OutboxEntry *e)
{
    if (q->count == OUTBOX_CAPACITY) {          // full: drop the oldest
        q->head = (uint16_t)((q->head + 1) % OUTBOX_CAPACITY);
        q->count--;
        q->dropped++;
    }
    uint16_t tail = (uint16_t)((q->head + q->count) % OUTBOX_CAPACITY);
    q->items[tail] = *e;
    q->items[tail].seq = q->next_seq++;
    q->count++;
}

bool outbox_peek(const Outbox *q, OutboxEntry *out)
{
    if (q->count == 0) return false;
    *out = q->items[q->head];
    return true;
}

bool outbox_pop_if(Outbox *q, uint32_t seq)
{
    if (q->count == 0 || q->items[q->head].seq != seq) return false;
    q->head = (uint16_t)((q->head + 1) % OUTBOX_CAPACITY);
    q->count--;
    return true;
}
