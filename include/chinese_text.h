#pragma once

#include <stdint.h>

void chineseTextBegin();
// Retry SD mount / font load every few seconds until ready (no-op if already ready).
void chineseTextMaintain();
bool chineseTextReady();
int chineseTextWidth(const char* text, uint8_t size);
void chineseTextDrawBuffer(uint16_t* pixels, int bufferWidth, int bufferHeight,
                           int16_t x, int16_t y, uint8_t size, uint16_t fg, uint16_t bg,
                           const char* text);
void chineseTextDraw(int16_t x, int16_t y, uint8_t size, uint16_t fg, uint16_t bg,
                     const char* text);