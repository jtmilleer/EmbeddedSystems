/*
 * main.c
 *
 * Shows a red dot on a 1.8" ST7735 TFT (160x128, landscape). The screen is
 * treated as a grid of big pixels (CELL x CELL screen pixels each) and each
 * button press moves the dot one cell. A green food cell sits somewhere on
 * screen, and when the dot lands on it, it's eaten and a new one shows up
 * elsewhere. Drawing uses Matiasus' ST7735 library in st7735/ (MIT, see
 * st7735/LICENSE).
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
 *   CENTER PC4 (Arduino pin A4), jumps back to the middle of the screen
 *
 * Most of these screens run their logic at 3.3 V. Check yours: if it has
 * no level shifter, the Uno's 5 V outputs need one or resistor dividers.
 */

#include <avr/io.h>
#include <stdint.h>
#include <stdlib.h>

#include "st7735/st7735.h"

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
#define BTN_CENTER  PC4
#define BTN_MASK    ((1 << BTN_UP) | (1 << BTN_DOWN) | (1 << BTN_LEFT) | \
                     (1 << BTN_RIGHT) | (1 << BTN_CENTER))

/* Visible screen in landscape */
#define SCREEN_W    160
#define SCREEN_H    128

/*
 * Size of one big pixel in screen pixels. Positions count cells, so a press
 * moves the dot CELL screen pixels. Values that divide both 160 and 128
 * (4, 8, 16) fill the screen exactly.
 */
#define CELL        8
#define GRID_W      (SCREEN_W / CELL)
#define GRID_H      (SCREEN_H / CELL)
#define START_X     (GRID_W / 2)
#define START_Y     (GRID_H / 2)

#define DOT_COLOR   RED
#define FOOD_COLOR  0x07E0                  /* green in RGB565 */

/*
 * Button sample tick: Timer0 in CTC mode, 16 MHz / 1024 = 15625 Hz, and
 * 156 counts (OCR0A = 155) is 9.98 ms. A button has to read the same on two
 * ticks in a row to count, which debounces it.
 */
#define TICK_OCR    155

static struct signal cs = { .ddr = &DDRB, .port = &PORTB, .pin = TFT_CS };
static struct signal dc = { .ddr = &DDRB, .port = &PORTB, .pin = TFT_DC };
static struct signal rs = { .ddr = &DDRB, .port = &PORTB, .pin = TFT_RST };
static struct signal bl = { .ddr = &DDRD, .port = &PORTD, .pin = TFT_BL };

static struct st7735 lcd = { .cs = &cs, .bl = &bl, .dc = &dc, .rs = &rs };


/* Fills grid cell (x, y) with color. */
static void fill_cell(uint8_t x, uint8_t y, uint16_t color)
{
    ST7735_DrawRectangle(&lcd, x * CELL, x * CELL + CELL - 1, y * CELL, y * CELL + CELL - 1, color);
}

/* True if the dot at (x, y) is in a different cell than (old_x, old_y). */
static uint8_t dot_moved(uint8_t x, uint8_t y, uint8_t old_x, uint8_t old_y)
{
    return x != old_x || y != old_y;
}

/* True if the dot at (x, y) is on the food's cell (food_x, food_y). */
static uint8_t dot_on_food(uint8_t x, uint8_t y, uint8_t food_x, uint8_t food_y)
{
    return x == food_x && y == food_y;
}

/* Picks a random cell for the food that isn't the dot's cell at (x, y). */
static void place_food(uint8_t *fx, uint8_t *fy, uint8_t x, uint8_t y)
{
    do {
        *fx = rand() % GRID_W;
        *fy = rand() % GRID_H;
    } while (dot_on_food(x, y, *fx, *fy));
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

/* True if the dot isn't already on the top row. */
static uint8_t can_move_up(uint8_t y)
{
    return y > 0;
}

/* True if the dot isn't already on the bottom row. */
static uint8_t can_move_down(uint8_t y)
{
    return y < GRID_H - 1;
}

/* True if the dot isn't already in the leftmost column. */
static uint8_t can_move_left(uint8_t x)
{
    return x > 0;
}

/* True if the dot isn't already in the rightmost column. */
static uint8_t can_move_right(uint8_t x)
{
    return x < GRID_W - 1;
}

int main(void)
{
    uint8_t x = START_X;
    uint8_t y = START_Y;
    uint8_t food_x;
    uint8_t food_y;
    uint16_t ticks = 0;

    /* Buttons in with pull-ups */
    DDRC &= ~BTN_MASK;
    PORTC |= BTN_MASK;

    TCCR0A = (1 << WGM01);                  /* CTC, top = OCR0A */
    TCCR0B = (1 << CS02) | (1 << CS00);     /* clk / 1024 */
    OCR0A = TICK_OCR;

    /* Pins, SPI at 8 MHz, reset and init list. MADCTL 0xA0 = landscape, (0, 0) top left */
    ST7735_Init(&lcd);
    ST7735_ClearScreen(&lcd, BLACK);
    place_food(&food_x, &food_y, x, y);
    fill_cell(food_x, food_y, FOOD_COLOR);
    fill_cell(x, y, DOT_COLOR);

    for (;;) {
        uint8_t pressed;
        uint8_t old_x = x;
        uint8_t old_y = y;

        while (!(TIFR0 & (1 << OCF0A)))
            ;
        TIFR0 = (1 << OCF0A);               /* writing 1 clears the flag */
        ticks++;

        pressed = read_presses();
        if (was_pressed(pressed, BTN_UP) && can_move_up(y))
            y--;
        if (was_pressed(pressed, BTN_DOWN) && can_move_down(y))
            y++;
        if (was_pressed(pressed, BTN_LEFT) && can_move_left(x))
            x--;
        if (was_pressed(pressed, BTN_RIGHT) && can_move_right(x))
            x++;
        if (was_pressed(pressed, BTN_CENTER)) {
            x = START_X;
            y = START_Y;
        }

        if (!dot_moved(x, y, old_x, old_y))
            continue;

        fill_cell(old_x, old_y, BLACK);

        /* The dot covers the eaten food, so there's nothing to erase */
        if (dot_on_food(x, y, food_x, food_y)) {
            srand(ticks);                   /* how long the player took makes the next spot random */
            place_food(&food_x, &food_y, x, y);
            fill_cell(food_x, food_y, FOOD_COLOR);
        }
        fill_cell(x, y, DOT_COLOR);
    }
}
