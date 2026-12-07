#pragma once

#include <stdint.h>

#include "board_config.h"

#if defined(BOARD_LCD35B) || defined(BOARD_LCD14H)
#include "gesture.h"
#endif

enum : uint8_t { BTN_A = 0, BTN_B = 1, BTN_C = 2 };

void buttonsBegin();
void buttonsUpdate();
bool btnPressedFor(uint8_t index, uint32_t ms);
bool btnWasReleased(uint8_t index);
bool buttonsAreTouch();

// Raw touch contacts for the gesture engine (3.5B / 14H). Returns the
// last sampled points and their count; nullptr / 0 on boards without it.
#if defined(BOARD_LCD35B) || defined(BOARD_LCD14H)
gesture::Point* buttonsRawPoints(int* count);

// Calibration probe (3.5B / 14H). buttonsProbeLast reports the contacts from
// the most recent sample; buttonsProbeLatch reports the last sample that
// actually had a finger down, so a host can still read it after the lift.
void buttonsProbeLast(int* rawCount, int* rawX, int* rawY,
                      int* mapCount, float* mapX, float* mapY);
void buttonsProbeLatch(int* count, int* rawX, int* rawY);
#endif

#define TOUCH_HIT_Y board::TOUCH_HIT_Y