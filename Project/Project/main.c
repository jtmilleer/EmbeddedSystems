/*
 * main.c
 *
 * Shows a red dot on a 1.8" ST7735 TFT (160x128, landscape) along with its
 * X/Y coordinate. The screen is treated as a grid of big pixels (CELL x CELL
 * screen pixels each) and each button press moves the dot one cell. A green
 * food cell sits somewhere on screen, and when the dot lands on it, it's
 * eaten and a new one shows up elsewhere. Text is drawn with Matiasus'
 * ST7735 library in st7735/ (MIT, see st7735/LICENSE).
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
 * Size of one big pixel in screen pixels. X and Y count cells, so a press
 * moves the dot CELL screen pixels. Values that divide both 160 and 128
 * (4, 8, 16) fill the screen exactly.
 */
#define CELL        8
#define GRID_W      (SCREEN_W / CELL)
#define GRID_H      (SCREEN_H / CELL)
#define START_X     (GRID_W / 2)
#define START_Y     (GRID_H / 2)

/*
 * Text layout. X3 characters are 10x16 px drawn on an 11 px pitch, so
 * "X: " takes 33 px and a 3-digit value another 33 px.
 */
#define CHAR_PITCH  11
#define CHAR_H      16
#define LABEL_X     20
#define VALUE_X     (LABEL_X + 3 * CHAR_PITCH)
#define VALUE_W     (3 * CHAR_PITCH)
#define ROW_X_Y     36
#define ROW_Y_Y     76
#define ROW_END_X   (VALUE_X + VALUE_W - 1)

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


/* Blanks the value area of one row and writes n there. */
static void draw_value(uint8_t row_y, uint8_t n)
{
    char buf[4];

    /* The library only draws the lit pixels, so clear the old number first */
    ST7735_SetWindow(&lcd, VALUE_X, VALUE_X + VALUE_W - 1, row_y, row_y + CHAR_H - 1);
    ST7735_SendColor565(&lcd, BLACK, VALUE_W * CHAR_H);

    utoa(n, buf, 10);
    ST7735_SetPosition(VALUE_X, row_y);
    ST7735_DrawString(&lcd, buf, WHITE, X3);
}

/* Writes the label and value of one row. */
static void draw_row(uint8_t row_y, char *label, uint8_t n)
{
    ST7735_SetPosition(LABEL_X, row_y);
    ST7735_DrawString(&lcd, label, WHITE, X3);
    draw_value(row_y, n);
}

/* Fills grid cell (x, y) with color. */
static void fill_cell(uint8_t x, uint8_t y, uint16_t color)
{
    ST7735_DrawRectangle(&lcd, x * CELL, x * CELL + CELL - 1, y * CELL, y * CELL + CELL - 1, color);
}

/* True if grid cell (x, y) overlaps the text row that starts at row_y. */
static uint8_t cell_hits_row(uint8_t x, uint8_t y, uint8_t row_y)
{
    return x * CELL + CELL - 1 >= LABEL_X && x * CELL <= ROW_END_X &&
           y * CELL + CELL - 1 >= row_y && y * CELL <= row_y + CHAR_H - 1;
}

/*
 * Picks a random cell for the food. It stays clear of the text, so row
 * redraws never wipe it, and off the dot's cell at (x, y).
 */
static void place_food(uint8_t *fx, uint8_t *fy, uint8_t x, uint8_t y)
{
    do {
        *fx = rand() % GRID_W;
        *fy = rand() % GRID_H;
    } while (cell_hits_row(*fx, *fy, ROW_X_Y) || cell_hits_row(*fx, *fy, ROW_Y_Y) ||
             (*fx == x && *fy == y));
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
    draw_row(ROW_X_Y, "X:", x);
    draw_row(ROW_Y_Y, "Y:", y);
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
        if ((pressed & (1 << BTN_UP)) && y > 0)
            y--;
        if ((pressed & (1 << BTN_DOWN)) && y < GRID_H - 1)
            y++;
        if ((pressed & (1 << BTN_LEFT)) && x > 0)
            x--;
        if ((pressed & (1 << BTN_RIGHT)) && x < GRID_W - 1)
            x++;
        if (pressed & (1 << BTN_CENTER)) {
            x = START_X;
            y = START_Y;
        }

        if (x == old_x && y == old_y)
            continue;

        /*
         * Only redraw what changed, redrawing text takes a few ms. Erasing
         * the old dot can bite into text, so a row it touched counts as
         * changed. The new dot goes last so nothing covers it.
         */
        fill_cell(old_x, old_y, BLACK);
        if (x != old_x || cell_hits_row(old_x, old_y, ROW_X_Y))
            draw_row(ROW_X_Y, "X:", x);
        if (y != old_y || cell_hits_row(old_x, old_y, ROW_Y_Y))
            draw_row(ROW_Y_Y, "Y:", y);

        /* The dot covers the eaten food, so there's nothing to erase */
        if (x == food_x && y == food_y) {
            srand(ticks);                   /* how long the player took makes the next spot random */
            place_food(&food_x, &food_y, x, y);
            fill_cell(food_x, food_y, FOOD_COLOR);
        }
        fill_cell(x, y, DOT_COLOR);
    }
}
