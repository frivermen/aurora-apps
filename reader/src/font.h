#ifndef READER_FONT_H
#define READER_FONT_H

#include <ft2build.h>
#include FT_FREETYPE_H
#include <string>
#include <vector>

enum FontStyle {
  STYLE_REGULAR = 0,
  STYLE_ITALIC = 1,
  STYLE_BOLD = 2
};

struct GlyphInfo {
  int width, rows, left, top, advance;
  std::vector<unsigned char> bitmap;
};

class FontRenderer {
public:
  FT_Library ft;
  FT_Face faces[3];
  std::vector<GlyphInfo*> caches[3];

  FontRenderer();
  ~FontRenderer();

  bool load(const std::string& reg_path, const std::string& ital_path, const std::string& bold_path, int pixel_size);
  void clear_caches();
  const GlyphInfo* get_glyph(unsigned int code, FontStyle style = STYLE_REGULAR);

  void draw_glyph(unsigned short* back_buf, int x, int y, const GlyphInfo* g);
  int measure_utf8(const std::string& text, FontStyle style = STYLE_REGULAR);
  void draw_utf8(unsigned short* back_buf, int x, int y, const std::string& text, int max_x = 738, FontStyle style = STYLE_REGULAR);
  void draw_utf8_centered(unsigned short* back_buf, int x0, int y_baseline, int box_w, const std::string& text, FontStyle style = STYLE_REGULAR);

  static void auto_detect_variants(const std::string& reg_path, std::string& out_italic, std::string& out_bold);
};

#endif
