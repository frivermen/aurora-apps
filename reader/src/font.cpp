#include "font.h"

#include <sys/stat.h>

#include <cstring>

#include "epd.h"

static inline unsigned short gray_to_rgb565(unsigned char g) {
  unsigned short r = (g >> 3) & 0x1F;
  unsigned short gr = (g >> 2) & 0x3F;
  unsigned short b = (g >> 3) & 0x1F;
  return (r << 11) | (gr << 5) | b;
}

static bool file_exists(const std::string& p) {
  struct stat st;
  return !p.empty() && stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

void FontRenderer::auto_detect_variants(const std::string& reg_path, std::string& out_italic, std::string& out_bold) {
  out_italic = reg_path;
  out_bold = reg_path;

  size_t slash = reg_path.find_last_of('/');
  std::string dir = (slash != std::string::npos) ? reg_path.substr(0, slash + 1) : "";
  std::string file = (slash != std::string::npos) ? reg_path.substr(slash + 1) : reg_path;

  size_t dot = file.find_last_of('.');
  if (dot == std::string::npos) return;
  std::string stem = file.substr(0, dot);
  std::string ext = file.substr(dot);

  // Если имя вида Bitter-Medium.ttf -> пробуем Bitter-MediumItalic.ttf и Bitter-Bold.ttf
  std::string base = stem;
  const char* suffixes[] = {"-Regular", "-Medium", "_Regular", "Regular"};
  for (int i = 0; i < 4; i++) {
    size_t pos = stem.rfind(suffixes[i]);
    if (pos != std::string::npos && pos + strlen(suffixes[i]) == stem.size()) {
      base = stem.substr(0, pos);
      break;
    }
  }

  const char* ital_cands[] = {
      (stem + "Italic" + ext).c_str(),
      (base + "-Italic" + ext).c_str(),
      (base + "i" + ext).c_str(),
      (base + "_Italic" + ext).c_str()};
  for (int i = 0; i < 4; i++) {
    std::string cand = dir + ital_cands[i];
    if (file_exists(cand)) {
      out_italic = cand;
      break;
    }
  }

  const char* bold_cands[] = {
      (base + "-Bold" + ext).c_str(),
      (stem + "Bold" + ext).c_str(),
      (base + "b" + ext).c_str(),
      (base + "_Bold" + ext).c_str()};
  for (int i = 0; i < 4; i++) {
    std::string cand = dir + bold_cands[i];
    if (file_exists(cand)) {
      out_bold = cand;
      break;
    }
  }
}

FontRenderer::FontRenderer() : ft(0) {
  for (int s = 0; s < 3; s++) {
    faces[s] = 0;
    caches[s].resize(65536, (GlyphInfo*)0);
  }
}

FontRenderer::~FontRenderer() {
  clear_caches();
  if (ft) FT_Done_FreeType(ft);
}

void FontRenderer::clear_caches() {
  for (int s = 0; s < 3; s++) {
    for (size_t i = 0; i < caches[s].size(); i++) {
      if (caches[s][i]) {
        delete caches[s][i];
        caches[s][i] = 0;
      }
    }
    if (faces[s]) {
      FT_Done_Face(faces[s]);
      faces[s] = 0;
    }
  }
}

bool FontRenderer::load(const std::string& reg_path, const std::string& ital_path, const std::string& bold_path, int pixel_size) {
  if (!ft && FT_Init_FreeType(&ft)) return false;
  clear_caches();

  const char* fallback = "/opt/onyx/arm/lib/fonts/MinionPro-Regular.otf";
  if (FT_New_Face(ft, reg_path.c_str(), 0, &faces[STYLE_REGULAR])) {
    if (FT_New_Face(ft, fallback, 0, &faces[STYLE_REGULAR])) return false;
  }
  if (FT_New_Face(ft, ital_path.c_str(), 0, &faces[STYLE_ITALIC])) {
    FT_New_Face(ft, reg_path.c_str(), 0, &faces[STYLE_ITALIC]);
  }
  if (FT_New_Face(ft, bold_path.c_str(), 0, &faces[STYLE_BOLD])) {
    FT_New_Face(ft, reg_path.c_str(), 0, &faces[STYLE_BOLD]);
  }

  for (int s = 0; s < 3; s++) {
    if (faces[s]) FT_Set_Pixel_Sizes(faces[s], 0, pixel_size);
  }
  return true;
}

const GlyphInfo* FontRenderer::get_glyph(unsigned int code, FontStyle style) {
  if (code >= 65536) code = '?';
  int s = (int)style;
  if (s < 0 || s > 2 || !faces[s]) s = 0;

  GlyphInfo* g = caches[s][code];
  if (g) return g;

  if (FT_Load_Char(faces[s], code, FT_LOAD_RENDER)) return 0;
  FT_GlyphSlot slot = faces[s]->glyph;
  g = new GlyphInfo();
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
  caches[s][code] = g;
  return g;
}

void FontRenderer::draw_glyph(unsigned short* back_buf, int x, int y, const GlyphInfo* g) {
  if (!g || g->bitmap.empty()) return;
  for (int r = 0; r < g->rows; r++) {
    int dy = y - g->top + r;
    if (dy < 0 || dy >= LOGICAL_STRIDE) continue;
    const unsigned char* src_row = &g->bitmap[r * g->width];
    unsigned short* dst_row = back_buf + dy * LOGICAL_STRIDE;
    for (int c = 0; c < g->width; c++) {
      int dx = x + g->left + c;
      if (dx < 0 || dx >= LOGICAL_STRIDE) continue;
      unsigned char alpha = src_row[c];
      if (alpha > 0) {
        unsigned char gray = 255 - alpha;
        unsigned short col = gray_to_rgb565(gray);
        if (col < dst_row[dx]) dst_row[dx] = col;
      }
    }
  }
}

static unsigned int next_utf8_cp(const char*& p) {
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

int FontRenderer::measure_utf8(const std::string& text, FontStyle style) {
  const char* p = text.c_str();
  int w = 0;
  while (*p) {
    const GlyphInfo* g = get_glyph(next_utf8_cp(p), style);
    if (g) w += g->advance;
  }
  return w;
}

void FontRenderer::draw_utf8(unsigned short* back_buf, int x, int y, const std::string& text, int max_x, FontStyle style) {
  const char* p = text.c_str();
  while (*p) {
    const GlyphInfo* g = get_glyph(next_utf8_cp(p), style);
    if (!g) continue;
    if (x + g->advance > max_x) break;
    draw_glyph(back_buf, x, y, g);
    x += g->advance;
  }
}

void FontRenderer::draw_utf8_centered(unsigned short* back_buf, int x0, int y_baseline, int box_w, const std::string& text, FontStyle style) {
  int w = measure_utf8(text, style);
  int x = x0 + (box_w - w) / 2;
  if (x < x0 + 4) x = x0 + 4;
  draw_utf8(back_buf, x, y_baseline, text, x0 + box_w - 4, style);
}
