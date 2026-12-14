#pragma once
// Draws an Adafruit GFXfont string pixel by pixel so each pixel can take its own colour,
// e.g. text that is light over a filled bar and dark over the empty part.
#include <Adafruit_GFX.h>
#ifndef pgm_read_ptr
  #define pgm_read_ptr(addr) (*(void* const*)(addr))
#endif

// pix(x, y) is called for every set pixel; baseline is the font baseline (GFX cursor y)
template <class PIX>
inline void gfxTextPixels(const GFXfont* f, int x, int baseline, const char* s, PIX pix) {
  if (!f) return;
  uint8_t first = pgm_read_byte(&f->first), last = pgm_read_byte(&f->last);
  const uint8_t* bmp = (const uint8_t*)pgm_read_ptr(&f->bitmap);
  const GFXglyph* glyphs = (const GFXglyph*)pgm_read_ptr(&f->glyph);
  for (; *s; s++) {
    uint8_t c = (uint8_t)*s;
    if (c < first || c > last) continue;
    const GFXglyph* g = &glyphs[c - first];
    uint16_t bo = pgm_read_word(&g->bitmapOffset);
    uint8_t w = pgm_read_byte(&g->width), h = pgm_read_byte(&g->height);
    int8_t xo = (int8_t)pgm_read_byte(&g->xOffset), yo = (int8_t)pgm_read_byte(&g->yOffset);
    uint8_t bits = 0, bit = 0;
    for (uint8_t yy = 0; yy < h; yy++)
      for (uint8_t xx = 0; xx < w; xx++) {
        if (!(bit++ & 7)) bits = pgm_read_byte(&bmp[bo++]);
        if (bits & 0x80) pix(x + xo + xx, baseline + yo + yy);
        bits <<= 1;
      }
    x += (uint8_t)pgm_read_byte(&g->xAdvance);
  }
}
