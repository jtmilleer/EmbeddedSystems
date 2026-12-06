/*
 * main.c
 *
 * Shows an X/Y coordinate on a 1.8" ST7735 TFT (160x128, landscape) and
 * moves it one pixel per button press. Text is drawn with Matiasus'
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

/* Coordinate range is the visible screen in landscape */
#define SCREEN_W    160
#define SCREEN_H    128
#define START_X     (SCREEN_W / 2)
#define START_Y     (SCREEN_H / 2)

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

static void draw_labels(void)
{
    ST7735_SetPosition(LABEL_X, ROW_X_Y);
    ST7735_DrawString(&lcd, "X:", WHITE, X3);
    ST7735_SetPosition(LABEL_X, ROW_Y_Y);
    ST7735_DrawString(&lcd, "Y:", WHITE, X3);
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

    /* Buttons in with pull-ups */
    DDRC &= ~BTN_MASK;
    PORTC |= BTN_MASK;

    TCCR0A = (1 << WGM01);                  /* CTC, top = OCR0A */
    TCCR0B = (1 << CS02) | (1 << CS00);     /* clk / 1024 */
    OCR0A = TICK_OCR;

    /* Pins, SPI at 8 MHz, reset and init list. MADCTL 0xA0 = landscape, (0, 0) top left */
    ST7735_Init(&lcd);
    ST7735_ClearScreen(&lcd, BLACK);
    draw_labels();
    draw_value(ROW_X_Y, x);
    draw_value(ROW_Y_Y, y);

    for (;;) {
        uint8_t pressed;
        uint8_t old_x = x;
        uint8_t old_y = y;

        while (!(TIFR0 & (1 << OCF0A)))
            ;
        TIFR0 = (1 << OCF0A);               /* writing 1 clears the flag */

        pressed = read_presses();
        if ((pressed & (1 << BTN_UP)) && y > 0)
            y--;
        if ((pressed & (1 << BTN_DOWN)) && y < SCREEN_H - 1)
            y++;
        if ((pressed & (1 << BTN_LEFT)) && x > 0)
            x--;
        if ((pressed & (1 << BTN_RIGHT)) && x < SCREEN_W - 1)
            x++;
        if (pressed & (1 << BTN_CENTER)) {
            x = START_X;
            y = START_Y;
        }

        /* Only redraw what changed, redrawing text takes a few ms */
        if (x != old_x)
            draw_value(ROW_X_Y, x);
        if (y != old_y)
            draw_value(ROW_Y_Y, y);
    }
}
