#ifndef READER_CONFIG_H
#define READER_CONFIG_H

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

struct ReaderConfig {
  std::string book_path;
  std::string font_regular;
  std::string font_italic;
  std::string font_bold;
  int font_size;
  int line_spacing_pct;
  int refresh_every;
  int margin_left;
  int margin_right;
  int margin_top;
  int margin_bottom;
  int rotation;
  int status_font_size;
  int status_margin;
  int footnote_font_size;
  bool hyphenation;

  ReaderConfig()
      : book_path("/media/sd/Дама-с-собачкой.fb2"),
        font_regular("/media/sd/fonts/Bitter-Medium.ttf"),
        font_italic("/media/sd/fonts/Bitter-MediumItalic.ttf"),
        font_bold("/media/sd/fonts/Bitter-Bold.ttf"),
        font_size(28),
        line_spacing_pct(130),
        refresh_every(10),
        margin_left(34),
        margin_right(34),
        margin_top(14),
        margin_bottom(12),
        rotation(0),
        status_font_size(18),
        status_margin(8),
        footnote_font_size(20),
        hyphenation(true) {}

  void load(const char* cfg_path) {
    FILE* f = fopen(cfg_path, "r");
    if (!f) return;
    std::string line_buf(1024, 0);
    char* line = &(*line_buf.begin());
    while (fgets(line, 1024, f)) {
      size_t len = strlen(line);
      while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = '\0';
      char* eq = strchr(line, '=');
      if (!eq) continue;
      *eq = '\0';
      const char* k = line;
      const char* v = eq + 1;
      if (strcmp(k, "book_path") == 0)
        book_path = v;
      else if (strcmp(k, "font_regular") == 0)
        font_regular = v;
      else if (strcmp(k, "font_italic") == 0)
        font_italic = v;
      else if (strcmp(k, "font_bold") == 0)
        font_bold = v;
      else if (strcmp(k, "font_size") == 0) {
        int x = atoi(v);
        if (x >= 12 && x <= 72) font_size = x;
      } else if (strcmp(k, "line_spacing_pct") == 0) {
        int x = atoi(v);
        if (x >= 80 && x <= 300) line_spacing_pct = x;
      } else if (strcmp(k, "line_spacing") == 0) {
        int x = atoi(v);
        if (x >= 14 && x <= 120 && font_size > 0) line_spacing_pct = (x * 100 + font_size / 2) / font_size;
      } else if (strcmp(k, "refresh_every") == 0) {
        int x = atoi(v);
        if (x >= 1 && x <= 500) refresh_every = x;
      } else if (strcmp(k, "margin_left") == 0) {
        int x = atoi(v);
        if (x >= 0 && x <= 200) margin_left = x;
      } else if (strcmp(k, "margin_right") == 0) {
        int x = atoi(v);
        if (x >= 0 && x <= 200) margin_right = x;
      } else if (strcmp(k, "margin_top") == 0) {
        int x = atoi(v);
        if (x >= 0 && x <= 250) margin_top = x;
      } else if (strcmp(k, "margin_bottom") == 0) {
        int x = atoi(v);
        if (x >= 0 && x <= 250) margin_bottom = x;
      } else if (strcmp(k, "rotation") == 0) {
        int x = atoi(v);
        if (x == 0 || x == 90 || x == 180 || x == 270) rotation = x;
      } else if (strcmp(k, "status_font_size") == 0) {
        int x = atoi(v);
        if (x >= 12 && x <= 36) status_font_size = x;
      } else if (strcmp(k, "status_margin") == 0) {
        int x = atoi(v);
        if (x >= 2 && x <= 40) status_margin = x;
      } else if (strcmp(k, "footnote_font_size") == 0) {
        int x = atoi(v);
        if (x >= 12 && x <= 48) footnote_font_size = x;
      } else if (strcmp(k, "hyphenation") == 0) {
        hyphenation = (atoi(v) != 0);
      }
    }
    fclose(f);
  }

  void save(const char* cfg_path) const {
    FILE* f = fopen(cfg_path, "w");
    if (!f) return;
    fprintf(f, "book_path=%s\n", book_path.c_str());
    fprintf(f, "font_regular=%s\n", font_regular.c_str());
    fprintf(f, "font_italic=%s\n", font_italic.c_str());
    fprintf(f, "font_bold=%s\n", font_bold.c_str());
    fprintf(f, "font_size=%d\n", font_size);
    fprintf(f, "line_spacing_pct=%d\n", line_spacing_pct);
    fprintf(f, "refresh_every=%d\n", refresh_every);
    fprintf(f, "margin_left=%d\n", margin_left);
    fprintf(f, "margin_right=%d\n", margin_right);
    fprintf(f, "margin_top=%d\n", margin_top);
    fprintf(f, "margin_bottom=%d\n", margin_bottom);
    fprintf(f, "rotation=%d\n", rotation);
    fprintf(f, "status_font_size=%d\n", status_font_size);
    fprintf(f, "status_margin=%d\n", status_margin);
    fprintf(f, "footnote_font_size=%d\n", footnote_font_size);
    fprintf(f, "hyphenation=%d\n", hyphenation ? 1 : 0);
    fclose(f);
  }
};

#endif
