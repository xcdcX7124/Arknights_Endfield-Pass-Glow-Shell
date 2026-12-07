#ifndef __LED_H
#define __LED_H

#include "stdint.h"

extern uint8_t Brightness;

void LED_Init(void);
void PWM_SetCompare(uint16_t Compare);
void LED_PC13Init(void);

#endif
