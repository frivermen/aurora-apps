#ifndef WIFI_EPD_H
#define WIFI_EPD_H

#include <linux/types.h>

#include <vector>

static const int SCR_W = 758;
static const int SCR_H = 1024;
static const int STRIDE = 768;

static const unsigned short COLOR_WHITE = 0xFFFF;
static const unsigned short COLOR_LIGHT = 0xE71C;
static const unsigned short COLOR_GRAY = 0xBDF7;
static const unsigned short COLOR_BLACK = 0x0000;

class EpdScreen {
public:
  int fb_fd;
  unsigned short* fbp;
  size_t screensize;
  std::vector<unsigned short> back_buf;

  EpdScreen();
  ~EpdScreen();

  bool init();
  void clear(unsigned short color = COLOR_WHITE);
  void fill_rect(int x0, int y0, int w, int h, unsigned short color);
  void draw_rect(int x0, int y0, int w, int h, int thickness, unsigned short color);
  void flush(bool full_gc16);
};

#endif
