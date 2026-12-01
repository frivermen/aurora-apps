#include "epd.h"

#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <cstring>

#define WAVEFORM_MODE_GC16 2
#define WAVEFORM_MODE_GL16 3
#define UPDATE_MODE_PARTIAL 0x0
#define UPDATE_MODE_FULL 0x1
#define TEMP_USE_AMBIENT 0x1000

struct mxcfb_rect {
  __u32 top;
  __u32 left;
  __u32 width;
  __u32 height;
};

struct mxcfb_alt_buffer_data {
  __u32 phys_addr;
  __u32 width;
  __u32 height;
  struct mxcfb_rect alt_update_region;
};

struct mxcfb_update_data {
  struct mxcfb_rect update_region;
  __u32 waveform_mode;
  __u32 update_mode;
  __u32 update_marker;
  int temp;
  struct mxcfb_alt_buffer_data alt_buffer;
};

#define MXCFB_SEND_UPDATE 0x4040462e

EpdScreen::EpdScreen()
    : fb_fd(-1), fbp(0), fb_screensize(PHYS_STRIDE * 2 * PHYS_H), rotation(0), back_buf(LOGICAL_STRIDE * LOGICAL_STRIDE, COLOR_WHITE) {}

EpdScreen::~EpdScreen() {
  if (fbp && fbp != MAP_FAILED) munmap(fbp, fb_screensize);
  if (fb_fd >= 0) close(fb_fd);
}

bool EpdScreen::init() {
  fb_fd = open("/dev/fb0", O_RDWR);
  if (fb_fd < 0) return false;
  fbp = (unsigned short*)mmap(0, fb_screensize, PROT_READ | PROT_WRITE, MAP_SHARED, fb_fd, 0);
  if (fbp == MAP_FAILED) {
    close(fb_fd);
    fb_fd = -1;
    return false;
  }
  return true;
}

void EpdScreen::set_rotation(int rot) {
  if (rot == 0 || rot == 90 || rot == 180 || rot == 270) {
    rotation = rot;
  }
}

int EpdScreen::width() const {
  return (rotation == 90 || rotation == 270) ? PHYS_H : PHYS_W;
}

int EpdScreen::height() const {
  return (rotation == 90 || rotation == 270) ? PHYS_W : PHYS_H;
}

void EpdScreen::map_touch(int raw_x, int raw_y, int& out_x, int& out_y) const {
  if (raw_x < 0 || raw_y < 0) {
    out_x = -1;
    out_y = -1;
    return;
  }
  if (rotation == 0) {
    out_x = raw_x;
    out_y = raw_y;
  } else if (rotation == 90) {
    out_x = raw_y;
    out_y = PHYS_W - 1 - raw_x;
  } else if (rotation == 180) {
    out_x = PHYS_W - 1 - raw_x;
    out_y = PHYS_H - 1 - raw_y;
  } else {  // 270
    out_x = PHYS_H - 1 - raw_y;
    out_y = raw_x;
  }
}

void EpdScreen::clear(unsigned short color) {
  if (color == COLOR_WHITE) {
    memset(&(*back_buf.begin()), 0xFF, back_buf.size() * sizeof(unsigned short));
  } else {
    fill_rect(0, 0, width(), height(), color);
  }
}

void EpdScreen::fill_rect(int x0, int y0, int w, int h, unsigned short color) {
  int W = width();
  int H = height();
  for (int y = y0; y < y0 + h; y++) {
    if (y < 0 || y >= H) continue;
    unsigned short* row = &(*back_buf.begin()) + y * LOGICAL_STRIDE;
    for (int x = x0; x < x0 + w; x++) {
      if (x < 0 || x >= W) continue;
      row[x] = color;
    }
  }
}

void EpdScreen::draw_rect(int x0, int y0, int w, int h, int t, unsigned short color) {
  fill_rect(x0, y0, w, t, color);
  fill_rect(x0, y0 + h - t, w, t, color);
  fill_rect(x0, y0, t, h, color);
  fill_rect(x0 + w - t, y0, t, h, color);
}

void EpdScreen::flush(bool full_gc16) {
  const unsigned short* src = &(*back_buf.begin());
  int W = width();
  int H = height();

  // Физический фреймбуфер перевернут на 180° относительно нормальной ориентации (rotation == 0)
  if (rotation == 0) {
    for (int y = 0; y < H; y++) {
      const unsigned short* src_row = src + y * LOGICAL_STRIDE;
      unsigned short* dst_row = fbp + (PHYS_H - 1 - y) * PHYS_STRIDE;
      for (int x = 0; x < W; x++) {
        dst_row[PHYS_W - 1 - x] = src_row[x];
      }
    }
  } else if (rotation == 180) {
    for (int y = 0; y < H; y++) {
      const unsigned short* src_row = src + y * LOGICAL_STRIDE;
      unsigned short* dst_row = fbp + y * PHYS_STRIDE;
      for (int x = 0; x < W; x++) {
        dst_row[x] = src_row[x];
      }
    }
  } else if (rotation == 90) {
    for (int y = 0; y < H; y++) {
      const unsigned short* src_row = src + y * LOGICAL_STRIDE;
      int px = PHYS_W - 1 - y;
      for (int x = 0; x < W; x++) {
        int py = x;
        fbp[(PHYS_H - 1 - py) * PHYS_STRIDE + (PHYS_W - 1 - px)] = src_row[x];
      }
    }
  } else {  // 270
    for (int y = 0; y < H; y++) {
      const unsigned short* src_row = src + y * LOGICAL_STRIDE;
      int px = y;
      for (int x = 0; x < W; x++) {
        int py = PHYS_H - 1 - x;
        fbp[(PHYS_H - 1 - py) * PHYS_STRIDE + (PHYS_W - 1 - px)] = src_row[x];
      }
    }
  }

  struct mxcfb_update_data upd;
  memset(&upd, 0, sizeof(upd));
  upd.update_region.left = 0;
  upd.update_region.top = 0;
  upd.update_region.width = PHYS_W;
  upd.update_region.height = PHYS_H;
  upd.waveform_mode = full_gc16 ? WAVEFORM_MODE_GC16 : WAVEFORM_MODE_GL16;
  upd.update_mode = full_gc16 ? UPDATE_MODE_FULL : UPDATE_MODE_PARTIAL;
  upd.update_marker = 0;
  upd.temp = TEMP_USE_AMBIENT;
  ioctl(fb_fd, MXCFB_SEND_UPDATE, &upd);
}
