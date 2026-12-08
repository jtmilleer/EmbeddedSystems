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


/* True if a move with this grow flag keeps the tail, so the snake gets longer. */
static uint8_t keeps_tail(const struct snake *s, uint8_t grow)
{
    return grow && s->len < SNAKE_MAX;
}


/* The cell next to c in direction dir. Going below 0 wraps around to 255. */
static struct cell step(struct cell c, uint8_t dir)
{
    if (dir == DIR_UP)
        c.y--;
    else if (dir == DIR_DOWN)
        c.y++;
    else if (dir == DIR_LEFT)
        c.x--;
    else
        c.x++;
    return c;
}


/* Starts a one-segment snake at start, pointing in direction dir. */
void snake_init(struct snake *s, struct cell start, uint8_t dir)
{
    s->head = 0;
    s->len = 1;
    s->dir = dir;
    s->nturns = 0;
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


/* True if heading in direction dir would put the head straight back onto the neck. */
static uint8_t into_neck(const struct snake *s, uint8_t dir)
{
    struct cell to, neck;

    if (s->len < 2)
        return 0;
    to = step(snake_head(s), dir);
    neck = s->body[behind(s, 1)];
    return to.x == neck.x && to.y == neck.y;
}


/*
 * Queues a turn for an upcoming move, so two quick presses between moves
 * (like Up then Left to double back) both count, one move each. A press the
 * same as the direction already planned adds nothing, and presses past
 * TURN_QUEUE are dropped.
 */
void snake_queue_turn(struct snake *s, uint8_t dir)
{
    uint8_t planned = s->nturns ? s->turns[s->nturns - 1] : s->dir;

    if (dir == planned || s->nturns == TURN_QUEUE)
        return;
    s->turns[s->nturns++] = dir;
}


/*
 * Points the snake for its next move. Call once per move, before
 * snake_ahead(). Queued turns are taken oldest first until one turns the
 * snake. One that goes nowhere new is skipped, and so is one straight back
 * onto the neck (the segment right behind the head), like in classic Snake.
 * Checking against the neck when the turn is taken, not when it was
 * pressed, means two queued turns can never add up to a U-turn.
 */
void snake_take_turn(struct snake *s)
{
    uint8_t used = 0;
    uint8_t i;

    while (used < s->nturns) {
        uint8_t dir = s->turns[used++];

        if (dir != s->dir && !into_neck(s, dir)) {
            s->dir = dir;
            break;
        }
    }

    /* Slide the turns still waiting to the front */
    for (i = used; i < s->nturns; i++)
        s->turns[i - used] = s->turns[i];
    s->nturns -= used;
}


/* The cell the head goes into next. It can be off the grid: that's up to the caller. */
struct cell snake_ahead(const struct snake *s)
{
    return step(snake_head(s), s->dir);
}


/*
 * True if moving the head to cell to with this grow flag would run into the
 * body. The tail only counts if it stays put: on a normal move it gets out
 * of the way in the same step, so following right behind it is fine.
 */
uint8_t snake_hits_self(const struct snake *s, struct cell to, uint8_t grow)
{
    uint8_t staying = keeps_tail(s, grow) ? s->len : s->len - 1;
    uint8_t i;

    for (i = 0; i < staying; i++) {
        struct cell seg = s->body[behind(s, i)];

        if (seg.x == to.x && seg.y == to.y)
            return 1;
    }
    return 0;
}


/*
 * Moves the head to cell to. With grow set (and room left) the tail stays
 * where it is, so the snake is one segment longer straight away, out the
 * back. Otherwise the tail cell is let go: it's copied to *freed and the
 * function returns 1, so the caller can erase it.
 */
uint8_t snake_move(struct snake *s, struct cell to, uint8_t grow, struct cell *freed)
{
    uint8_t keep_tail = keeps_tail(s, grow);

    if (keep_tail)
        s->len++;
    else
        *freed = s->body[behind(s, s->len - 1)];    /* read before a full ring overwrites it */

    s->head = (s->head + 1) % SNAKE_MAX;
    s->body[s->head] = to;
    return !keep_tail;
}
