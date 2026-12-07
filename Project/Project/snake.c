/*
 * snake.c
 *
 * The body is a ring buffer. body[head] is the head, and the len - 1 slots
 * before it (wrapping around at SNAKE_MAX) are the rest of the body back to
 * the tail. A move writes one new head and forgets the tail, so nothing ever
 * has to be shifted along the array.
 */

#include "snake.h"


/* Index of the segment i places behind the head, wrapping around the ring. */
static uint8_t behind(const struct snake *s, uint8_t i)
{
    return (s->head + SNAKE_MAX - i) % SNAKE_MAX;
}


/* Starts a one-segment snake at start. */
void snake_init(struct snake *s, struct cell start)
{
    s->head = 0;
    s->len = 1;
    s->grow = 0;
    s->body[0] = start;
}


struct cell snake_head(const struct snake *s)
{
    return s->body[s->head];
}


/* True if any segment of the snake is on cell c. */
uint8_t snake_covers(const struct snake *s, struct cell c)
{
    uint8_t i;

    for (i = 0; i < s->len; i++) {
        struct cell seg = s->body[behind(s, i)];

        if (seg.x == c.x && seg.y == c.y)
            return 1;
    }
    return 0;
}


/* Makes the snake one segment longer on its next move. */
void snake_grow(struct snake *s)
{
    s->grow++;
}


/*
 * Moves the head to cell to. If a grow is pending (and there's room) the
 * tail stays put and the snake gets longer. Otherwise the tail cell is let
 * go: it's copied to *freed and the function returns 1, so the caller can
 * erase it.
 */
uint8_t snake_move(struct snake *s, struct cell to, struct cell *freed)
{
    uint8_t keep_tail = s->grow > 0 && s->len < SNAKE_MAX;

    if (s->grow > 0)
        s->grow--;

    if (keep_tail)
        s->len++;
    else
        *freed = s->body[behind(s, s->len - 1)];    /* read before a full ring overwrites it */

    s->head = (s->head + 1) % SNAKE_MAX;
    s->body[s->head] = to;
    return !keep_tail;
}
