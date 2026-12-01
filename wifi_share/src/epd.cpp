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
  __u32 top, left, width, height;
};
struct mxcfb_alt_buffer_data {
  __u32 phys_addr, width, height;
  struct mxcfb_rect alt_update_region;
};
struct mxcfb_update_data {
  struct mxcfb_rect update_region;
  __u32 waveform_mode, update_mode, update_marker;
  int temp;
  struct mxcfb_alt_buffer_data alt_buffer;
};
#define MXCFB_SEND_UPDATE 0x4040462e

EpdScreen::EpdScreen() : fb_fd(-1), fbp(0), screensize(STRIDE * 2 * SCR_H), back_buf(STRIDE * SCR_H, COLOR_WHITE) {}

EpdScreen::~EpdScreen() {
  if (fbp && fbp != MAP_FAILED) munmap(fbp, screensize);
  if (fb_fd >= 0) close(fb_fd);
}

bool EpdScreen::init() {
  fb_fd = open("/dev/fb0", O_RDWR);
  if (fb_fd < 0) return false;
  fbp = (unsigned short*)mmap(0, screensize, PROT_READ | PROT_WRITE, MAP_SHARED, fb_fd, 0);
  if (fbp == MAP_FAILED) {
    close(fb_fd);
    fb_fd = -1;
    return false;
  }
  return true;
}

void EpdScreen::clear(unsigned short color) {
  if (color == COLOR_WHITE)
    memset(&(*back_buf.begin()), 0xFF, screensize);
  else
    fill_rect(0, 0, SCR_W, SCR_H, color);
}

void EpdScreen::fill_rect(int x0, int y0, int w, int h, unsigned short color) {
  for (int y = y0; y < y0 + h; y++) {
    if (y < 0 || y >= SCR_H) continue;
    unsigned short* row = &(*back_buf.begin()) + y * STRIDE;
    for (int x = x0; x < x0 + w; x++) {
      if (x < 0 || x >= SCR_W) continue;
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
  for (int y = 0; y < SCR_H; y++) {
    const unsigned short* src_row = src + y * STRIDE;
    unsigned short* dst_row = fbp + (SCR_H - 1 - y) * STRIDE;
    for (int x = 0; x < SCR_W; x++) {
      dst_row[SCR_W - 1 - x] = src_row[x];
    }
  }
  struct mxcfb_update_data upd;
  memset(&upd, 0, sizeof(upd));
  upd.update_region.width = SCR_W;
  upd.update_region.height = SCR_H;
  upd.waveform_mode = full_gc16 ? WAVEFORM_MODE_GC16 : WAVEFORM_MODE_GL16;
  upd.update_mode = full_gc16 ? UPDATE_MODE_FULL : UPDATE_MODE_PARTIAL;
  upd.temp = TEMP_USE_AMBIENT;
  ioctl(fb_fd, MXCFB_SEND_UPDATE, &upd);
}
