#ifndef READER_FB2_H
#define READER_FB2_H

#include <string>
#include <vector>

#include "config.h"
#include "font.h"

struct PositionedWord {
  int x, y;
  FontStyle style;
  std::vector<unsigned int> glyphs;
};

struct PositionedImage {
  int x, y, w, h;
  std::vector<unsigned char> gray;
};

struct PageData {
  std::vector<PositionedWord> words;
  std::vector<PositionedWord> footnote_words;
  std::vector<PositionedImage> images;
  int footnote_sep_y;
  PageData() : footnote_sep_y(0) {}
};

struct TocItem {
  std::string title;
  int page;
};

std::vector<PageData> paginate_fb2(const std::string& path, FontRenderer& font, FontRenderer& footnote_font, const ReaderConfig& cfg, int scr_w, int scr_h, std::vector<TocItem>& out_toc);

#endif
