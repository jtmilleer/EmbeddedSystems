/*
 * main.c
 *
 * A snake on a 1.8" ST7735 TFT (160x128, landscape). The screen is treated
 * as a grid of big pixels (CELL x CELL screen pixels each). The snake moves
 * one cell at a time on its own, in the direction it's pointing, and the
 * buttons turn it. Eating the green food makes the snake one cell longer
 * and puts new food somewhere else. Walls hold the snake in place until it
 * turns, and it can cross its own body, so the game never ends. The snake
 * itself lives in snake.c. Drawing uses Matiasus' ST7735 library in
 * st7735/ (MIT, see st7735/LICENSE).
 *
 * Screen wiring:
 *   CS    PB2 (Arduino pin 10)
 *   DC    PB1 (Arduino pin 9), low = command, high = data. Labeled A0 or RS on some boards
 *   RST   PB0 (Arduino pin 8), active low
 *   SDA   PB3 (Arduino pin 11), MOSI
 *   SCK   PB5 (Arduino pin 13)
 *   LED   PD4 (Arduino pin 4), backlight, driven high. Can go straight to 3.3 V instead
 *
 * Buttons, each from the pin to ground (internal pull-ups):
 *   UP     PC0 (Arduino pin A0)
 *   DOWN   PC1 (Arduino pin A1)
 *   LEFT   PC2 (Arduino pin A2)
 *   RIGHT  PC3 (Arduino pin A3)
 *   CENTER PC4 (Arduino pin A4), starts a new game
 *
 * Most of these screens run their logic at 3.3 V. Check yours: if it has
 * no level shifter, the Uno's 5 V outputs need one or resistor dividers.
 */

#include <avr/io.h>
#include <stdint.h>
#include <stdlib.h>

#include "snake.h"
#include "st7735/st7735.h"

#include "audio.h"

/* Screen pins */
#define TFT_RST     PB0
#define TFT_DC      PB1
#define TFT_CS      PB2
#define TFT_BL      PD4

/* Button pins, all on port C */
#define BTN_UP      PC0
#define BTN_DOWN    PC1
#define BTN_LEFT    PC2
#define BTN_RIGHT   PC3
#define BTN_START   PC4
#define BTN_MASK    ((1 << BTN_UP) | (1 << BTN_DOWN) | (1 << BTN_LEFT) | \
                     (1 << BTN_RIGHT) | (1 << BTN_START))

/* Visible screen in landscape */
#define SCREEN_W    160
#define SCREEN_H    128

/*
 * Size of one big pixel in screen pixels. Positions count cells, so a step
 * moves the snake CELL screen pixels. Values that divide both 160 and 128
 * (4, 8, 16) fill the screen exactly.
 */
#define CELL        8
#define GRID_W      (SCREEN_W / CELL)
#define GRID_H      (SCREEN_H / CELL)
#define START_X     (GRID_W / 2)
#define START_Y     (GRID_H / 2)

/* place_food() needs a free cell, and a snake shorter than the grid always leaves one */
#if SNAKE_MAX >= GRID_W * GRID_H
#error "SNAKE_MAX in snake.h has to be less than the number of cells"
#endif

#define SNAKE_COLOR RED
#define FOOD_COLOR  0x07E0                  /* green in RGB565 */

/*
 * Button sample tick: Timer0 in CTC mode, 16 MHz / 1024 = 15625 Hz, and
 * 156 counts (OCR0A = 155) is 9.98 ms. A button has to read the same on two
 * ticks in a row to count, which debounces it.
 */
#define TICK_OCR    155

/* The snake takes a step every STEP_TICKS ticks: 20 x 10 ms = one cell every 200 ms */
#define STEP_TICKS  20

/* Creating finite state machine for game states */
typedef enum {
    STATE_MENU,
    STATE_PLAYING
} GameState;

static struct signal cs = { .ddr = &DDRB, .port = &PORTB, .pin = TFT_CS };
static struct signal dc = { .ddr = &DDRB, .port = &PORTB, .pin = TFT_DC };
static struct signal rs = { .ddr = &DDRB, .port = &PORTB, .pin = TFT_RST };
static struct signal bl = { .ddr = &DDRD, .port = &PORTD, .pin = TFT_BL };

static struct st7735 lcd = { .cs = &cs, .bl = &bl, .dc = &dc, .rs = &rs };

static struct snake snake;

static GameState game_state = STATE_MENU;


/* Fills grid cell c with color. */
static void fill_cell(struct cell c, uint16_t color)
{
    ST7735_DrawRectangle(&lcd, c.x * CELL, c.x * CELL + CELL - 1, c.y * CELL, c.y * CELL + CELL - 1, color);
}

/**
 * Draws the main menu screen.
 */
static void draw_menu(void)
{
    ST7735_ClearScreen(&lcd, BLACK);

    /* Draw the title "SNAKE" at the top of the screen */
    ST7735_SetPosition(53,15);
    ST7735_DrawString(&lcd, "SNAKE", FOOD_COLOR, X3);

    /*Drawing snake on menu screen*/
    ST7735_DrawRectangle(&lcd, 32, 63, 40, 47, SNAKE_COLOR);

    ST7735_DrawRectangle(&lcd, 56, 63, 48, 63, SNAKE_COLOR);

    ST7735_DrawRectangle(&lcd, 64, 103, 56, 63, SNAKE_COLOR);

    /* Decorative food */
    ST7735_DrawRectangle(&lcd, 120, 127, 56, 63, FOOD_COLOR);

     /* Start instruction */
    ST7735_SetPosition(20, 84);
    ST7735_DrawString(&lcd, "PRESS START", WHITE, X3);
}

/* Enter the menu state*/
static void enter_menu_state(void)
{
    game_state = STATE_MENU;
    draw_menu();
    audio_start_menu();
}

/*
 * True if cell c is on the grid. Stepping off the top or left edge wraps the
 * uint8_t coordinate around to 255, so this one check covers all four walls.
 */
static uint8_t on_grid(struct cell c)
{
    return c.x < GRID_W && c.y < GRID_H;
}

/* True if the head is on the food's cell. */
static uint8_t head_on_food(struct cell head, struct cell food)
{
    return head.x == food.x && head.y == food.y;
}

/* Picks a random cell for the food that the snake isn't on. */
static struct cell place_food(const struct snake *s)
{
    struct cell food;

    do {
        food.x = rand() % GRID_W;
        food.y = rand() % GRID_H;
    } while (snake_covers(s, food));
    return food;
}

/* Clears the screen and starts over with a one-cell snake in the middle, heading right. */
static void new_game(struct snake *s, struct cell *food)
{
    struct cell start = { START_X, START_Y };

    ST7735_ClearScreen(&lcd, BLACK);
    snake_init(s, start, DIR_RIGHT);
    *food = place_food(s);
    fill_cell(*food, FOOD_COLOR);
    fill_cell(start, SNAKE_COLOR);
}

/* Returns the BTN_* bits that went from released to pressed since the last call. */
static uint8_t read_presses(void)
{
    static uint8_t last_sample;
    static uint8_t stable;
    uint8_t sample = ~PINC & BTN_MASK;      /* pressed reads low */
    uint8_t prev = stable;

    if (sample == last_sample)
        stable = sample;
    last_sample = sample;
    return stable & ~prev;
}

/* True if btn is one of the buttons in pressed (from read_presses). */
static uint8_t was_pressed(uint8_t pressed, uint8_t btn)
{
    return (pressed & (1 << btn)) != 0;
}

int main(void)
{
    struct cell food;
    uint16_t ticks = 0;
    uint8_t step_wait = 0;                  /* ticks since the last step */

    /* Buttons in with pull-ups */
    DDRC &= ~BTN_MASK;
    PORTC |= BTN_MASK;

    TCCR0A = (1 << WGM01);                  /* CTC, top = OCR0A */
    TCCR0B = (1 << CS02) | (1 << CS00);     /* clk / 1024 */
    OCR0A = TICK_OCR;

    /* Initialize audio */
    audio_init();

    /* Pins, SPI at 8 MHz, reset and init list. MADCTL 0xA0 = landscape, (0, 0) top left */
    ST7735_Init(&lcd);
    enter_menu_state();

    for (;;) {
        uint8_t pressed;
        uint8_t eating;
        struct cell next;
        struct cell freed;

        while (!(TIFR0 & (1 << OCF0A)))
            ;
        TIFR0 = (1 << OCF0A);               /* writing 1 clears the flag */
        ticks++;

        /* Update audio trigger countdowns */
        audio_update();

        pressed = read_presses();
        /* Handling pressing the start button when on Main Menu */
        if(game_state == STATE_MENU) {
            if (was_pressed(pressed, BTN_START)) {
                audio_stop_menu();
                new_game(&snake, &food);
                audio_play_start();
                step_wait = 0;
                game_state = STATE_PLAYING;
            }
            continue;
        }

        /* Handling pressing the start button when playing */
        if(game_state == STATE_PLAYING) {
            if (was_pressed(pressed, BTN_START)) {
                enter_menu_state();
                game_state = STATE_MENU;
                continue;
            }
        }

        /* The buttons only turn the snake. It moves on its own below */
        if (was_pressed(pressed, BTN_UP))
            snake_turn(&snake, DIR_UP);
        else if (was_pressed(pressed, BTN_DOWN))
            snake_turn(&snake, DIR_DOWN);
        else if (was_pressed(pressed, BTN_LEFT))
            snake_turn(&snake, DIR_LEFT);
        else if (was_pressed(pressed, BTN_RIGHT))
            snake_turn(&snake, DIR_RIGHT);

        if (++step_wait < STEP_TICKS)
            continue;
        step_wait = 0;

        /* A wall holds the snake in place until it's turned away */
        next = snake_ahead(&snake);
        if (!on_grid(next))
            continue;

        eating = head_on_food(next, food);

        /*
         * Eating keeps the tail where it is, so the snake grows out the back
         * on this same move. The body can cross itself, so only blank a freed
         * tail cell if no other segment is still on it.
         */
        if (snake_move(&snake, next, eating, &freed) && !snake_covers(&snake, freed))
            fill_cell(freed, BLACK);

        /* The head covers the eaten food, so there's nothing to erase */
        if (eating) {
            audio_play_food();
            srand(ticks);                   /* how long the player took makes the next spot random */
            food = place_food(&snake);
            fill_cell(food, FOOD_COLOR);
        }
        fill_cell(next, SNAKE_COLOR);
    }
}
