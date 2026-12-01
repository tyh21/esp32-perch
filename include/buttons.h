#pragma once

#include <stdint.h>

#include "board_config.h"

#if defined(BOARD_LCD35B)
#include "gesture.h"
#endif

enum : uint8_t { BTN_A = 0, BTN_B = 1, BTN_C = 2 };

void buttonsBegin();
void buttonsUpdate();
bool btnPressedFor(uint8_t index, uint32_t ms);
bool btnWasReleased(uint8_t index);
bool buttonsAreTouch();

// Raw touch contacts for the gesture engine (BOARD_LCD35B only). Returns the
// last sampled points and their count; nullptr / 0 on boards without it.
#if defined(BOARD_LCD35B)
gesture::Point* buttonsRawPoints(int* count);
#endif

#define TOUCH_HIT_Y board::TOUCH_HIT_Y