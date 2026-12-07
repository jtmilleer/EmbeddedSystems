#include <avr/io.h>
#include <stdint.h>
#include "audio.h"

/* Audio trigger pins */
#define AUDIO_START     PD5
#define AUDIO_FOOD      PD6
#define AUDIO_GAME_OVER PD7
#define AUDIO_MENU      PD3

#define AUDIO_MASK ((1 << AUDIO_START) | (1 << AUDIO_FOOD) | (1 << AUDIO_GAME_OVER) | (1 << AUDIO_MENU))


/* 16 ticks x 9.984 ms = approximately 160 ms 
   Audio FX board need pins to be held low for approximately
   125 ms. 160ms give plenty of time to account for this */
#define TRIGGER_TICKS 16

/* Software countdowns */
static uint8_t start_timer = 0;
static uint8_t food_timer = 0;
static uint8_t game_over_timer = 0;


/*Pull trigger LOW*/
static void trigger_on(uint8_t pin)
{
    PORTD &= ~(1 << pin);
    DDRD |= (1 << pin);
}

/*Release trigger (high impedance)*/
static void trigger_off(uint8_t pin)
{
    DDRD &= ~(1 << pin);
}

void audio_init(void)
{
    DDRD &= ~AUDIO_MASK; /* Set trigger pins as input (high impedance) */
    PORTD &= ~AUDIO_MASK; /* Disable pull-ups */

    start_timer = 0;
    food_timer = 0;
    game_over_timer = 0;
}

/*Game start sound*/
void audio_play_start(void)
{
    trigger_on(AUDIO_START);
    start_timer = TRIGGER_TICKS;
}

void audio_play_food(void)
{
    trigger_on(AUDIO_FOOD);
    food_timer = TRIGGER_TICKS;
}

void audio_play_game_over(void)
{
    trigger_on(AUDIO_GAME_OVER);
    game_over_timer = TRIGGER_TICKS;
}

void audio_start_menu(void)
{
    trigger_on(AUDIO_MENU);
}

void audio_stop_menu(void)
{
    trigger_off(AUDIO_MENU);
}

void audio_update(void)
{
    if (start_timer > 0)
    {
        start_timer--; //each tick is 9.984 ms, so decrement the timer. Lasts for 16 ticks, which is approximately 160 ms
        if (start_timer == 0)
        {
            trigger_off(AUDIO_START); // Release the trigger after the timer expires
        }
    }

    if (food_timer > 0)
    {
        food_timer--;
        if (food_timer == 0)
        {
            trigger_off(AUDIO_FOOD);
        }
    }

    if (game_over_timer > 0)
    {
        game_over_timer--;
        if (game_over_timer == 0)
        {
            trigger_off(AUDIO_GAME_OVER);
        }
    }
}