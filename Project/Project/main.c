/*
 * main.c
 *
 * A snake on a 1.8" ST7735 TFT (160x128, landscape). The screen is treated
 * as a grid of big pixels (CELL x CELL screen pixels each). The game starts
 * on a menu. Once it's going, the snake moves one cell at a time on its own,
 * in the direction it's pointing, and the buttons turn it. Eating the green
 * food makes the snake one cell longer and puts new food somewhere else.
 * Running into a wall or into its own body ends the game, and the game over
 * screen shows how much food it ate. The snake itself lives in snake.c and
 * the sounds in audio.c. Drawing uses Matiasus' ST7735 library in st7735/
 * (MIT, see st7735/LICENSE).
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
 *   START  PC4 (Arduino pin A4), starts a game from the menu, anywhere else goes back to it
 *
 * Most of these screens run their logic at 3.3 V. Check yours: if it has
 * no level shifter, the Uno's 5 V outputs need one or resistor dividers.
 */

#include <avr/io.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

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

/* One bit set per button pin (0001 1111) */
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

/* X3 text is 16 pixels tall, and each character is 10 pixels wide plus a 1-pixel gap */
#define CHAR_W_X3   11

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
    STATE_PLAYING,
    STATE_GAME_OVER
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

/* Draws str in X3 text, centered across the screen, with its top at row y. */
static void draw_centered(char *str, uint8_t y, uint16_t color)
{
    ST7735_SetPosition((SCREEN_W - strlen(str) * CHAR_W_X3) / 2, y);
    ST7735_DrawString(&lcd, str, color, X3);
}

/* Draws the game over screen with the score (food eaten). */
static void draw_game_over(uint8_t score)
{
    char line[12] = "SCORE ";

    utoa(score, line + strlen(line), 10);

    ST7735_ClearScreen(&lcd, BLACK);
    draw_centered("GAME OVER", 20, SNAKE_COLOR);
    draw_centered(line, 52, FOOD_COLOR);
    draw_centered("PRESS START", 84, WHITE);
}

/* Ends the game: game over sound and screen. Start then goes back to the menu. */
static void enter_game_over_state(uint8_t score)
{
    game_state = STATE_GAME_OVER;
    audio_play_game_over();
    draw_game_over(score);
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

/* True if moving the head to next ends the game: off the grid or into the body. */
static uint8_t crashes(const struct snake *s, struct cell next, uint8_t eating)
{
    return !on_grid(next) || snake_hits_self(s, next, eating);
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
    uint8_t sample = ~PINC & BTN_MASK;      /* pressed reads low: flip, keep button bits */
    uint8_t prev = stable;

    if (sample == last_sample)
        stable = sample;
    last_sample = sample;
    return stable & ~prev;                  /* pressed now and not before */
}

/* True if btn is one of the buttons in pressed (from read_presses). */
static uint8_t was_pressed(uint8_t pressed, uint8_t btn)
{
    return (pressed & (1 << btn)) != 0;
}

static void buttons_init(void)
{
    DDRC &= ~BTN_MASK;                      /* clear button bits: inputs */
    PORTC |= BTN_MASK;                      /* set button bits: pull-ups on */
}

static void tick_init(void)
{
    OCR0A = TICK_OCR;
    TCCR0A = (1 << WGM01);                  /* only WGM01 set: CTC */
    TCCR0B = (1 << CS02) | (1 << CS00);     /* CS0 bits = 101: set prescaler to be clk / 1024 */
}

/* Waits for the next tick. */
static void wait_for_tick(void)
{
    while (!(TIFR0 & (1 << OCF0A)))         /* wait until the OCF0A bit is set, OCF0A being set means timer has reached OCR0A */
        ;
    TIFR0 = (1 << OCF0A);                   /* writing a 1 to OCF0A clears it */
}

int main(void)
{
    struct cell food;
    uint16_t ticks = 0;
    uint8_t step_wait = 0;                  /* ticks since the last step */

    buttons_init();
    tick_init();

    /* Initialize audio */
    audio_init();

    /* Pins, SPI at 8 MHz, reset and init list. MADCTL 0x60 = landscape, (0, 0) top left */
    ST7735_Init(&lcd);
    enter_menu_state();

    for (;;) {
        uint8_t pressed;
        uint8_t eating;
        struct cell next;
        struct cell freed;

        wait_for_tick();
        ticks++;

        /* Update audio trigger countdowns */
        audio_update();

        pressed = read_presses();
        /* Handling pressing the start button when on Main Menu */
        if(game_state == STATE_MENU) {
            if (was_pressed(pressed, BTN_START)) {
                audio_stop_menu();
                srand(ticks);               /* time spent on the menu makes even the first food random */
                new_game(&snake, &food);
                audio_play_start();
                step_wait = 0;
                game_state = STATE_PLAYING;
            }
            continue;
        }

        /* Game over screen stays up until Start goes back to the menu */
        if (game_state == STATE_GAME_OVER) {
            if (was_pressed(pressed, BTN_START))
                enter_menu_state();
            continue;
        }

        /* Handling pressing the start button when playing */
        if(game_state == STATE_PLAYING) {
            if (was_pressed(pressed, BTN_START)) {
                enter_menu_state();
                continue;
            }
        }

        /* The buttons only queue turns. The snake takes one per move below */
        if (was_pressed(pressed, BTN_UP))
            snake_queue_turn(&snake, DIR_UP);
        else if (was_pressed(pressed, BTN_DOWN))
            snake_queue_turn(&snake, DIR_DOWN);
        else if (was_pressed(pressed, BTN_LEFT))
            snake_queue_turn(&snake, DIR_LEFT);
        else if (was_pressed(pressed, BTN_RIGHT))
            snake_queue_turn(&snake, DIR_RIGHT);

        if (++step_wait < STEP_TICKS) // wait until the snake's next move
            continue;
        step_wait = 0;

        snake_take_turn(&snake);
        next = snake_ahead(&snake);
        eating = head_on_food(next, food);

        /* Hitting a wall or the body ends the game */
        if (crashes(&snake, next, eating)) {
            enter_game_over_state(snake.len - 1);
            continue;
        }

        /*
         * Eating keeps the tail where it is, so the snake grows out the back
         * on this same move. The head can follow right into the cell the tail
         * just left, so only blank the freed cell if the snake isn't on it.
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
