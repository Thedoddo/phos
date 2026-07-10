#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Initialise the PS/2 auxiliary (mouse) device.
 * Call after kb_init() — both share the 8042 controller.
 * Registers IRQ12; requires interrupts to be enabled. */
void    mouse_init(void);

int32_t mouse_x(void);           /* current X position [0, screen_w-1] */
int32_t mouse_y(void);           /* current Y position [0, screen_h-1] */
uint8_t mouse_btn(void);         /* bit 0=left, bit 1=right, bit 2=middle */

void    mouse_set_sens(int sens);
int     mouse_get_sens(void);

#ifdef __cplusplus
}
#endif
