// A 4x6 font for numbers ($, %, +, -, ',', '.', the digits and space, colon): between the tiny font
// (TomThumb, 3x5) and the built-in one (5x7). Positioned from the baseline, like TomThumb;
// a comma dips a pixel below it. Generated from a hand-drawn table.
#pragma once
#include <Adafruit_GFX.h>

static const uint8_t MidFontBitmaps[] PROGMEM = {
  0x27, 0x86, 0x1E, 0x91, 0x24, 0x89, 0x5D, 0x00, 0xC0, 0xE0, 0x80, 0x69, 0x99, 0x96, 0x59, 0x25, 0xC0, 0x69, 0x12, 0x4F, 0xE1, 0x61, 0x1E, 0x26, 0xAF, 0x22, 0xF8, 0xE1, 0x1E, 0x68, 0xE9, 0x96, 0xF1, 0x22, 0x44, 0x69, 0x69, 0x96, 0x69, 0x97, 0x16, 0x90};

static const GFXglyph MidFontGlyphs[] PROGMEM = {
  {0, 0, 0, 3, 0, 0},  // ' '
  {0, 0, 0, 5, 0, 0},  // '!'
  {0, 0, 0, 5, 0, 0},  // '"'
  {0, 0, 0, 5, 0, 0},  // '#'
  {0, 4, 6, 5, 0, -6},  // '$'
  {3, 4, 6, 5, 0, -6},  // '%'
  {6, 0, 0, 5, 0, 0},  // '&'
  {6, 0, 0, 5, 0, 0},  // "'"
  {6, 0, 0, 5, 0, 0},  // '('
  {6, 0, 0, 5, 0, 0},  // ')'
  {6, 0, 0, 5, 0, 0},  // '*'
  {6, 3, 3, 4, 0, -5},  // '+'
  {8, 1, 2, 2, 0, -1},  // ','
  {9, 3, 1, 4, 0, -4},  // '-'
  {10, 1, 1, 2, 0, -1},  // '.'
  {11, 0, 0, 5, 0, 0},  // '/'
  {11, 4, 6, 5, 0, -6},  // '0'
  {14, 3, 6, 4, 0, -6},  // '1'
  {17, 4, 6, 5, 0, -6},  // '2'
  {20, 4, 6, 5, 0, -6},  // '3'
  {23, 4, 6, 5, 0, -6},  // '4'
  {26, 4, 6, 5, 0, -6},  // '5'
  {29, 4, 6, 5, 0, -6},  // '6'
  {32, 4, 6, 5, 0, -6},  // '7'
  {35, 4, 6, 5, 0, -6},  // '8'
  {38, 4, 6, 5, 0, -6},  // '9'
  {41, 1, 4, 2, 0, -5},  // ':'
};

static const GFXfont MidFont PROGMEM = {(uint8_t*)MidFontBitmaps, (GFXglyph*)MidFontGlyphs, 0x20, 0x3A, 7};
