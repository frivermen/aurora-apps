#include "power.h"

#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <time.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

static const int KEY_POWER_CODE = 116;

static int pwr_get_backlight() {
  FILE* f = fopen("/sys/class/backlight/pwm-backlight.0/brightness", "r");
  if (!f) return 0;
  int v = 0;
  if (fscanf(f, "%d", &v) != 1) v = 0;
  fclose(f);
  return v;
}

static void pwr_set_backlight(int v) {
  if (v < 0) v = 0;
  if (v > 255) v = 255;
  FILE* f = fopen("/sys/class/backlight/pwm-backlight.0/brightness", "w");
  if (f) {
    fprintf(f, "%d\n", v);
    fclose(f);
  }
}

static long extract_db_int_value(const std::vector<char>& buf, const char* key) {
  size_t klen = strlen(key);
  long found_val = 0;
  for (size_t i = 0; i + klen < buf.size(); i++) {
    if (memcmp(&buf[i], key, klen) == 0) {
      size_t pos = i + klen;
      while (pos < buf.size() && pos < i + klen + 8 && (buf[pos] < '0' || buf[pos] > '9')) {
        if ((unsigned char)buf[pos] >= 0x20 && (unsigned char)buf[pos] <= 0x7E) break;
        pos++;
      }
      if (pos < buf.size() && buf[pos] >= '0' && buf[pos] <= '9') {
        long v = 0;
        while (pos < buf.size() && buf[pos] >= '0' && buf[pos] <= '9') {
          v = v * 10 + (buf[pos] - '0');
          pos++;
        }
        found_val = v;
      }
    }
  }
  return found_val;
}

void load_system_power_config(SystemPowerConfig& out_cfg) {
  out_cfg.suspend_interval_ms = 0;
  out_cfg.shutdown_interval_ms = 0;

  FILE* f = fopen("/root/system_config.db", "rb");
  if (!f) return;

  fseek(f, 0, SEEK_END);
  long sz = ftell(f);
  fseek(f, 0, SEEK_SET);
  if (sz <= 0 || sz > 1024 * 1024) {
    fclose(f);
    return;
  }

  std::vector<char> buf((size_t)sz);
  size_t rd = fread(&(*buf.begin()), 1, buf.size(), f);
  fclose(f);
  if (rd != buf.size()) return;

  out_cfg.suspend_interval_ms = extract_db_int_value(buf, "suspend_interval");
  out_cfg.shutdown_interval_ms = extract_db_int_value(buf, "shutdown_interval");
}

void perform_native_sleep(EpdScreen& epd, FontRenderer& ui_font, int& keys_fd, int& touch_fd) {
  int saved_bl = pwr_get_backlight();
  pwr_set_backlight(0);

  int W = epd.width();
  int H = epd.height();
  int bw = 340;
  int bh = 90;
  int bx = (W - bw) / 2;
  int by = (H - bh) / 2;
  epd.fill_rect(bx, by, bw, bh, COLOR_WHITE);
  epd.draw_rect(bx, by, bw, bh, 3, COLOR_BLACK);
  ui_font.draw_utf8_centered(&(*epd.back_buf.begin()), bx, by + 54, bw, "Спящий режим");
  epd.flush(false);
  usleep(350000);

  // Закрываем touch_fd перед сном, чтобы драйвер zForce не запускал 15-сек рекалибровку при resume
  if (touch_fd >= 0) {
    ioctl(touch_fd, EVIOCGRAB, 0);
    close(touch_fd);
    touch_fd = -1;
  }

  sync();

  while (true) {
    if (keys_fd >= 0) {
      struct input_event ev;
      while (read(keys_fd, &ev, sizeof(ev)) == sizeof(ev)) {
      }
    }

    FILE* pf = fopen("/sys/power/state", "w");
    if (!pf) break;
    fputs("mem\n", pf);
    fclose(pf);

    bool valid_wake = false;
    if (keys_fd >= 0) {
      fd_set fds;
      FD_ZERO(&fds);
      FD_SET(keys_fd, &fds);
      struct timeval tv;
      tv.tv_sec = 0;
      tv.tv_usec = 350000;
      if (select(keys_fd + 1, &fds, NULL, NULL, &tv) > 0 && FD_ISSET(keys_fd, &fds)) {
        struct input_event ev;
        while (read(keys_fd, &ev, sizeof(ev)) == sizeof(ev)) {
          if ((ev.type == EV_KEY && ev.code == KEY_POWER_CODE) || ev.type == EV_SW) {
            valid_wake = true;
          }
        }
      }
    } else {
      valid_wake = true;
    }

    if (valid_wake) break;
  }

  // Очищаем остаточные события кнопок и заново открываем touch_fd
  if (keys_fd >= 0) {
    struct input_event ev;
    while (read(keys_fd, &ev, sizeof(ev)) == sizeof(ev)) {
    }
  }

  touch_fd = open("/dev/input/event1", O_RDONLY | O_NONBLOCK);
  if (touch_fd >= 0) {
    ioctl(touch_fd, EVIOCGRAB, 1);
    struct input_event ev;
    while (read(touch_fd, &ev, sizeof(ev)) == sizeof(ev)) {
    }
  }

  if (saved_bl > 0) {
    pwr_set_backlight(saved_bl);
  }
}
