#pragma once
#include <stdint.h>

void     pit_init(uint32_t hz);            /* program PIT and unmask IRQ0   */
void     pit_set_hook(void (*fn)(void));   /* register a 100 Hz tick hook   */
void     pit_set_hook2(void (*fn)(void));  /* secondary 100 Hz tick hook    */
uint64_t pit_ticks(void);                  /* monotonic tick counter         */
void     pit_sleep_ms(uint64_t ms);
