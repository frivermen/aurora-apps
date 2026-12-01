#ifndef WIFI_FONT_H
#define WIFI_FONT_H

#include <ft2build.h>
#include FT_FREETYPE_H
#include <string>
#include <vector>

struct GlyphInfo {
  int width, rows, left, top, advance;
  std::vector<unsigned char> bitmap;
};

class FontRenderer {
public:
  FT_Library ft;
  FT_Face face;
  std::vector<GlyphInfo*> cache;

  FontRenderer();
  ~FontRenderer();

  bool init(int pixel_size);
  const GlyphInfo* get_glyph(unsigned int code);
  void draw_glyph(unsigned short* back_buf, int x, int y, const GlyphInfo* g);
  int measure_utf8(const std::string& text);
  void draw_utf8(unsigned short* back_buf, int x, int y, const std::string& text, int max_x = 740);
  void draw_utf8_centered(unsigned short* back_buf, int x0, int y_base, int box_w, const std::string& text);
};

#endif
