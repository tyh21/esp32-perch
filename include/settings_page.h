// On-screen schedule editor.
//
// The device has no keypad, so the schedule used to be set from the USB serial
// console. That is fine on a bench and useless on a bedside table, so this page
// puts the same settings on the panel: a long press opens it, the +/- buttons
// are big enough for a fingertip, and every change is written to NVS at once -
// there is no save button to forget.
//
// Only the 3.5B has a touch panel and a gesture engine to borrow contacts from;
// the other boards compile the stubs below and keep using the serial console.
#pragma once

#include <stdint.h>

#if defined(BOARD_LCD35B)
#include "gesture.h"
#endif

bool settingsActive();

// Draws the page and takes over touch input. Ignored while already open.
void settingsOpen();

// Leaves the page. The caller owns the redraw of whatever was underneath.
void settingsClose();

#if defined(BOARD_LCD35B)
// Feed the raw contacts sampled this iteration (buttonsRawPoints()).
// Returns settingsActive(), so the caller can detect the page closing itself.
bool settingsTick(const gesture::Point* points, int count);
#endif
