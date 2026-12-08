/*
 * snake.h
 *
 * A snake on a grid of cells. It only keeps track of where the snake is.
 * Drawing is up to the caller: draw the new head after snake_move(), and
 * erase the cell it reports as freed.
 */

#ifndef SNAKE_H
#define SNAKE_H

#include <stdint.h>

/*
 * Longest the snake can get. Each segment takes 2 bytes of SRAM and the
 * ATmega328P only has 2 KB, so this can't always be the whole grid. It also
 * has to fit in a uint8_t.
 */
#define SNAKE_MAX   200

#if SNAKE_MAX > 255
#error "SNAKE_MAX has to fit in a uint8_t"
#endif

struct cell {
    uint8_t x;
    uint8_t y;
};

/* Ways the snake can point */
enum dir { DIR_UP, DIR_DOWN, DIR_LEFT, DIR_RIGHT };

/* Turns the snake remembers between moves, so quick presses aren't lost */
#define TURN_QUEUE  2

struct snake {
    struct cell body[SNAKE_MAX];    /* ring buffer, body[head] is the head */
    uint8_t head;                   /* index of the head in body[] */
    uint8_t len;                    /* segments in use, 1 to SNAKE_MAX */
    uint8_t dir;                    /* enum dir, where the head goes next */
    uint8_t turns[TURN_QUEUE];      /* queued enum dir turns, oldest first */
    uint8_t nturns;                 /* how many turns are queued */
};

void snake_init(struct snake *s, struct cell start, uint8_t dir);
struct cell snake_head(const struct snake *s);
uint8_t snake_covers(const struct snake *s, struct cell c);
void snake_queue_turn(struct snake *s, uint8_t dir);
void snake_take_turn(struct snake *s);
struct cell snake_ahead(const struct snake *s);
uint8_t snake_hits_self(const struct snake *s, struct cell to, uint8_t grow);
uint8_t snake_move(struct snake *s, struct cell to, uint8_t grow, struct cell *freed);

#endif
