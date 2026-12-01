#include "font.h"

#include <cstring>

#include "epd.h"

static inline unsigned short gray_to_rgb565(unsigned char g) {
  unsigned short r = (g >> 3) & 0x1F;
  unsigned short gr = (g >> 2) & 0x3F;
  unsigned short b = (g >> 3) & 0x1F;
  return (r << 11) | (gr << 5) | b;
}

FontRenderer::FontRenderer() : ft(0), face(0), cache(65536, (GlyphInfo*)0) {}

FontRenderer::~FontRenderer() {
  for (size_t i = 0; i < cache.size(); i++)
    if (cache[i]) delete cache[i];
  if (face) FT_Done_Face(face);
  if (ft) FT_Done_FreeType(ft);
}

bool FontRenderer::init(int pixel_size) {
  if (FT_Init_FreeType(&ft)) return false;
  if (FT_New_Face(ft, "/media/sd/fonts/Bitter-Medium.ttf", 0, &face)) {
    if (FT_New_Face(ft, "/opt/onyx/arm/lib/fonts/DejaVuSans.ttf", 0, &face)) {
      if (FT_New_Face(ft, "/opt/onyx/arm/lib/fonts/MinionPro-Regular.otf", 0, &face)) return false;
    }
  }
  FT_Set_Pixel_Sizes(face, 0, pixel_size);
  return true;
}

const GlyphInfo* FontRenderer::get_glyph(unsigned int code) {
  if (code >= 65536) code = '?';
  if (cache[code]) return cache[code];
  if (FT_Load_Char(face, code, FT_LOAD_RENDER)) return 0;
  FT_GlyphSlot slot = face->glyph;
  GlyphInfo* g = new GlyphInfo();
  g->width = slot->bitmap.width;
  g->rows = slot->bitmap.rows;
  g->left = slot->bitmap_left;
  g->top = slot->bitmap_top;
  g->advance = slot->advance.x >> 6;
  if (g->rows > 0 && g->width > 0) {
    g->bitmap.resize(g->rows * g->width);
    for (int r = 0; r < g->rows; r++) {
      memcpy(&g->bitmap[r * g->width], slot->bitmap.buffer + r * slot->bitmap.pitch, g->width);
    }
  }
  cache[code] = g;
  return g;
}

void FontRenderer::draw_glyph(unsigned short* back_buf, int x, int y, const GlyphInfo* g) {
  if (!g || g->bitmap.empty()) return;
  for (int r = 0; r < g->rows; r++) {
    int dy = y - g->top + r;
    if (dy < 0 || dy >= SCR_H) continue;
    const unsigned char* src_row = &g->bitmap[r * g->width];
    unsigned short* dst_row = back_buf + dy * STRIDE;
    for (int c = 0; c < g->width; c++) {
      int dx = x + g->left + c;
      if (dx < 0 || dx >= SCR_W) continue;
      unsigned char alpha = src_row[c];
      if (alpha > 0) {
        unsigned short col = gray_to_rgb565(255 - alpha);
        if (col < dst_row[dx]) dst_row[dx] = col;
      }
    }
  }
}

static unsigned int next_utf8(const char*& p) {
  unsigned char c = (unsigned char)*p++;
  if (c < 0x80) return c;
  if ((c & 0xE0) == 0xC0 && *p) return ((c & 0x1F) << 6) | (*p++ & 0x3F);
  if ((c & 0xF0) == 0xE0 && *p && *(p + 1)) {
    unsigned int ch = ((c & 0x0F) << 12) | ((*p & 0x3F) << 6) | (*(p + 1) & 0x3F);
    p += 2;
    return ch;
  }
  return '?';
}

int FontRenderer::measure_utf8(const std::string& text) {
  const char* p = text.c_str();
  int w = 0;
  while (*p) {
    const GlyphInfo* g = get_glyph(next_utf8(p));
    if (g) w += g->advance;
  }
  return w;
}

void FontRenderer::draw_utf8(unsigned short* back_buf, int x, int y, const std::string& text, int max_x) {
  const char* p = text.c_str();
  while (*p) {
    const GlyphInfo* g = get_glyph(next_utf8(p));
    if (!g) continue;
    if (x + g->advance > max_x) break;
    draw_glyph(back_buf, x, y, g);
    x += g->advance;
  }
}

void FontRenderer::draw_utf8_centered(unsigned short* back_buf, int x0, int y_base, int box_w, const std::string& text) {
  int w = measure_utf8(text);
  int x = x0 + (box_w - w) / 2;
  if (x < x0 + 4) x = x0 + 4;
  draw_utf8(back_buf, x, y_base, text, x0 + box_w - 4);
}
