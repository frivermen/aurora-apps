#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <time.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "config.h"
#include "epd.h"
#include "fb2.h"
#include "font.h"
#include "power.h"
#include "ui.h"

static const int KEY_NEXT_PAGE = 109;
static const int KEY_PREV_PAGE = 104;
static const int KEY_BACK_EXIT = 1;
static const int KEY_POWER_BTN = 116;

static const char* CFG_PATH = "/media/sd/progs/reader/.reader.cfg";

static long mono_ms() {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

static int load_book_pos(const std::string& book_path, int total_pages) {
  if (total_pages <= 1) return 0;
  std::string pos_path = book_path + ".pos";
  FILE* f = fopen(pos_path.c_str(), "rb");
  if (!f) return 0;
  int saved_page = 0;
  size_t rd = fread(&saved_page, sizeof(int), 1, f);
  (void)rd;
  fclose(f);
  if (saved_page < 0) saved_page = 0;
  if (saved_page >= total_pages) saved_page = total_pages - 1;
  return saved_page;
}

static void save_book_pos(const std::string& book_path, int cur_page) {
  std::string pos_path = book_path + ".pos";
  FILE* f = fopen(pos_path.c_str(), "wb");
  if (!f) return;
  size_t wr = fwrite(&cur_page, sizeof(int), 1, f);
  (void)wr;
  fclose(f);
}

static int get_backlight() {
  FILE* f = fopen("/sys/class/backlight/pwm-backlight.0/brightness", "r");
  if (!f) return 0;
  int v = 0;
  if (fscanf(f, "%d", &v) != 1) v = 0;
  fclose(f);
  return v;
}

static void set_backlight(int v) {
  if (v < 0) v = 0;
  if (v > 255) v = 255;
  FILE* f = fopen("/sys/class/backlight/pwm-backlight.0/brightness", "w");
  if (f) {
    fprintf(f, "%d\n", v);
    fclose(f);
  }
}

static void toggle_backlight(int& saved_brightness) {
  int cur = get_backlight();
  if (cur > 0) {
    saved_brightness = cur;
    set_backlight(0);
  } else {
    set_backlight(saved_brightness > 0 ? saved_brightness : 128);
  }
}

static int read_battery_percent() {
  FILE* f = fopen("/sys/class/power_supply/mc13892_bat/capacity", "r");
  if (f) {
    int cap = 0;
    if (fscanf(f, "%d", &cap) == 1 && cap > 0 && cap <= 100) {
      fclose(f);
      return cap;
    }
    fclose(f);
  }
  FILE* fv = fopen("/sys/class/power_supply/mc13892_bat/voltage_now", "r");
  if (!fv) return -1;
  long uv = 0;
  if (fscanf(fv, "%ld", &uv) != 1 || uv <= 0) {
    fclose(fv);
    return -1;
  }
  fclose(fv);

  // Кусочно-линейная кривая разряда Li-Ion для Onyx Boox (MC13892)
  long mv = uv / 1000;
  if (mv <= 3500) return 0;
  if (mv >= 4150) return 100;
  if (mv < 3650) return (int)((mv - 3500) * 20 / 150);
  if (mv < 3750) return 20 + (int)((mv - 3650) * 25 / 100);
  if (mv < 3850) return 45 + (int)((mv - 3750) * 20 / 100);
  if (mv < 3980) return 65 + (int)((mv - 3850) * 20 / 130);
  return 85 + (int)((mv - 3980) * 15 / 170);
}

static bool is_battery_charging() {
  FILE* f = fopen("/sys/class/power_supply/mc13892_charger/online", "r");
  if (!f) return false;
  int on = 0;
  if (fscanf(f, "%d", &on) != 1) on = 0;
  fclose(f);
  return on == 1;
}

static int pages_left_in_chapter(const std::vector<TocItem>& toc, int cur_page, int total_pages) {
  int next_chap_page = total_pages;
  for (size_t i = 0; i < toc.size(); i++) {
    if (toc[i].page > cur_page) {
      next_chap_page = toc[i].page;
      break;
    }
  }
  int rem = (next_chap_page - 1) - cur_page;
  return (rem > 0) ? rem : 0;
}

static void draw_dithered_image(std::vector<unsigned short>& back_buf, int scr_w, int scr_h, const PositionedImage& img) {
  if (img.w <= 0 || img.h <= 0 || img.gray.empty()) return;
  std::vector<int> err_cur(img.w + 2, 0);
  std::vector<int> err_nxt(img.w + 2, 0);
  for (int y = 0; y < img.h; y++) {
    int py = img.y + y;
    for (int x = 0; x < img.w; x++) {
      int px = img.x + x;
      int val = (int)img.gray[y * img.w + x] + err_cur[x + 1];
      if (val < 0) val = 0;
      if (val > 255) val = 255;
      int q = ((val + 8) / 17) * 17;
      if (q > 255) q = 255;
      int err = val - q;
      err_cur[x + 2] += (err * 7) / 16;
      err_nxt[x]     += (err * 3) / 16;
      err_nxt[x + 1] += (err * 5) / 16;
      err_nxt[x + 2] += (err * 1) / 16;

      if (px >= 0 && px < scr_w && py >= 0 && py < scr_h) {
        unsigned short r5 = (unsigned short)(q >> 3);
        unsigned short g6 = (unsigned short)(q >> 2);
        unsigned short b5 = (unsigned short)(q >> 3);
        back_buf[py * LOGICAL_STRIDE + px] = (r5 << 11) | (g6 << 5) | b5;
      }
    }
    err_cur.swap(err_nxt);
    std::fill(err_nxt.begin(), err_nxt.end(), 0);
  }
}

int main() {
  EpdScreen epd;
  if (!epd.init()) return 1;

  ReaderConfig cfg;
  cfg.load(CFG_PATH);
  epd.set_rotation(cfg.rotation);

  SystemPowerConfig pm_cfg;
  load_system_power_config(pm_cfg);

  FontRenderer ui_font;
  ui_font.load("/media/sd/fonts/Bitter-Medium.ttf", "/media/sd/fonts/Bitter-MediumItalic.ttf", "/media/sd/fonts/Bitter-Bold.ttf", 22);

  FontRenderer status_font;
  status_font.load(cfg.font_regular, cfg.font_italic, cfg.font_bold, cfg.status_font_size);

  FontRenderer footnote_font;
  footnote_font.load(cfg.font_regular, cfg.font_italic, cfg.font_bold, cfg.footnote_font_size);

  FontRenderer book_font;
  book_font.load(cfg.font_regular, cfg.font_italic, cfg.font_bold, cfg.font_size);

  int keys_fd = open("/dev/input/event0", O_RDONLY | O_NONBLOCK);
  int touch_fd = open("/dev/input/event1", O_RDONLY | O_NONBLOCK);
  if (keys_fd >= 0) ioctl(keys_fd, EVIOCGRAB, 1);
  if (touch_fd >= 0) ioctl(touch_fd, EVIOCGRAB, 1);

  std::vector<TocItem> toc;
  std::vector<PageData> pages = paginate_fb2(cfg.book_path, book_font, footnote_font, cfg, epd.width(), epd.height(), toc);
  int total_pages = (int)pages.size();
  int cur_page = load_book_pos(cfg.book_path, total_pages);

  bool need_draw = true;
  bool clock_tick_only = false;
  bool running = true;
  int flip_count = 0;

  int raw_x = -1, raw_y = -1;
  long last_tap_ms = 0;
  long last_activity_ms = mono_ms();
  long back_press_ms = 0;
  bool back_held_handled = false;
  int saved_brightness = get_backlight();
  if (saved_brightness <= 0) saved_brightness = 128;
  int last_drawn_min = -1;

  while (running) {
    int W = epd.width();
    int H = epd.height();

    if (need_draw) {
      epd.clear(COLOR_WHITE);

      if (total_pages == 0) {
        ui_font.draw_utf8(&(*epd.back_buf.begin()), 40, H / 2 - 20, "Файл не найден или пуст: " + cfg.book_path, W - 40);
        ui_font.draw_utf8(&(*epd.back_buf.begin()), 40, H / 2 + 25, "Нажмите правый верхний угол (квадрат 2) для настроек.", W - 40);
      } else {
        const PageData& pd = pages[cur_page];
        for (size_t i = 0; i < pd.images.size(); i++) {
          draw_dithered_image(epd.back_buf, W, H, pd.images[i]);
        }
        for (size_t i = 0; i < pd.words.size(); i++) {
          const PositionedWord& pw = pd.words[i];
          int x = pw.x;
          for (size_t j = 0; j < pw.glyphs.size(); j++) {
            const GlyphInfo* g = book_font.get_glyph(pw.glyphs[j], pw.style);
            if (g) {
              book_font.draw_glyph(&(*epd.back_buf.begin()), x, pw.y, g);
              x += g->advance;
            }
          }
        }

        if (pd.footnote_sep_y > 0) {
          epd.fill_rect(cfg.margin_left, pd.footnote_sep_y, (W - cfg.margin_left - cfg.margin_right) / 3, 1, COLOR_GRAY);
          for (size_t i = 0; i < pd.footnote_words.size(); i++) {
            const PositionedWord& pw = pd.footnote_words[i];
            int x = pw.x;
            for (size_t j = 0; j < pw.glyphs.size(); j++) {
              const GlyphInfo* g = footnote_font.get_glyph(pw.glyphs[j], pw.style);
              if (g) {
                footnote_font.draw_glyph(&(*epd.back_buf.begin()), x, pw.y, g);
                x += g->advance;
              }
            }
          }
        }

        int status_asc = (cfg.status_font_size * 85) / 100;
        int status_y = cfg.status_margin + status_asc;
        int status_bar_h = cfg.status_margin * 2 + cfg.status_font_size + 2;

        int rem_chap = pages_left_in_chapter(toc, cur_page, total_pages);
        std::string left_s(96, 0);
        char* left_buf = &(*left_s.begin());
        if (rem_chap > 0)
          snprintf(left_buf, 96, "до конца главы: %d стр.", rem_chap);
        else
          snprintf(left_buf, 96, "конец главы");

        std::string mid_s(64, 0);
        char* mid_buf = &(*mid_s.begin());
        snprintf(mid_buf, 64, "%d / %d", cur_page + 1, total_pages);

        time_t now_t = time(NULL);
        struct tm* ltm = localtime(&now_t);
        int hh = ltm ? ltm->tm_hour : 0;
        int mm = ltm ? ltm->tm_min : 0;
        last_drawn_min = mm;

        int bat = read_battery_percent();
        bool chg = is_battery_charging();
        std::string right_s(64, 0);
        char* right_buf = &(*right_s.begin());
        if (bat >= 0)
          snprintf(right_buf, 64, "%02d:%02d  %d%%%s", hh, mm, bat, chg ? "+" : "");
        else
          snprintf(right_buf, 64, "%02d:%02d", hh, mm);

        int right_w = status_font.measure_utf8(right_buf);
        int mid_w = status_font.measure_utf8(mid_buf);
        int left_x = cfg.margin_left;
        int right_x = W - cfg.margin_right - right_w;
        int mid_x = (W - mid_w) / 2;

        status_font.draw_utf8(&(*epd.back_buf.begin()), left_x, status_y, left_buf, mid_x - 10);
        status_font.draw_utf8(&(*epd.back_buf.begin()), mid_x, status_y, mid_buf, right_x - 10);
        status_font.draw_utf8(&(*epd.back_buf.begin()), right_x, status_y, right_buf, W - cfg.margin_right);

        epd.fill_rect(cfg.margin_left, status_bar_h - 1, W - cfg.margin_left - cfg.margin_right, 1, COLOR_GRAY);
      }

      bool has_img = (total_pages > 0 && !pages[cur_page].images.empty());
      bool full_clean = !clock_tick_only && (has_img || (cfg.refresh_every <= 1) || (flip_count % cfg.refresh_every == 0));
      epd.flush(full_clean);
      if (!clock_tick_only) flip_count++;
      clock_tick_only = false;
      need_draw = false;
    }

    bool open_menu = false;
    bool go_sleep = false;

    fd_set fds;
    FD_ZERO(&fds);
    int max_fd = 0;
    if (keys_fd >= 0) {
      FD_SET(keys_fd, &fds);
      if (keys_fd > max_fd) max_fd = keys_fd;
    }
    if (touch_fd >= 0) {
      FD_SET(touch_fd, &fds);
      if (touch_fd > max_fd) max_fd = touch_fd;
    }

    struct timeval tv;
    if (back_press_ms > 0 && !back_held_handled) {
      tv.tv_sec = 0;
      tv.tv_usec = 100000;
    } else {
      tv.tv_sec = 1;
      tv.tv_usec = 0;
    }

    int sel_ret = select(max_fd + 1, &fds, NULL, NULL, &tv);
    long now_ms = mono_ms();
    if (back_press_ms > 0 && !back_held_handled && (now_ms - back_press_ms >= 650)) {
      back_held_handled = true;
      toggle_backlight(saved_brightness);
    }

    if (sel_ret > 0) {
      if (keys_fd >= 0 && FD_ISSET(keys_fd, &fds)) {
        struct input_event ev;
        while (read(keys_fd, &ev, sizeof(ev)) == sizeof(ev)) {
          if (ev.type == EV_KEY) {
            last_activity_ms = now_ms;
            if (ev.code == KEY_BACK_EXIT) {
              if (ev.value == 1) {
                back_press_ms = now_ms;
                back_held_handled = false;
              } else if (ev.value == 0) {
                if (back_press_ms > 0 && !back_held_handled) {
                  running = false;
                }
                back_press_ms = 0;
                back_held_handled = false;
              }
            } else if (ev.value == 1) {
              if (ev.code == KEY_POWER_BTN) {
                go_sleep = true;
              } else if (ev.code == KEY_NEXT_PAGE && cur_page + 1 < total_pages) {
                cur_page++;
                need_draw = true;
              } else if (ev.code == KEY_PREV_PAGE && cur_page > 0) {
                cur_page--;
                need_draw = true;
              }
            }
          }
        }
      }

      if (touch_fd >= 0 && FD_ISSET(touch_fd, &fds)) {
        struct input_event ev;
        while (read(touch_fd, &ev, sizeof(ev)) == sizeof(ev)) {
          if (ev.type == EV_ABS) {
            if (ev.code == ABS_X)
              raw_x = ev.value;
            else if (ev.code == ABS_Y)
              raw_y = ev.value;
          } else if (ev.type == EV_SYN && ev.code == SYN_REPORT) {
            last_activity_ms = now_ms;
            int tx = -1, ty = -1;
            epd.map_touch(raw_x, raw_y, tx, ty);
            if (now_ms - last_tap_ms > 200 && tx >= 0 && ty >= 0) {
              int col = (tx * 2) / W;
              int row = (ty * 3) / H;
              if (col < 0) col = 0;
              if (col > 1) col = 1;
              if (row < 0) row = 0;
              if (row > 2) row = 2;

              int zone = row * 2 + col + 1;  // 1..6
              if (zone == 1) {
                running = false;
              } else if (zone == 2) {
                open_menu = true;
              } else if (zone == 3 || zone == 6) {
                if (cur_page + 1 < total_pages) {
                  cur_page++;
                  need_draw = true;
                }
              } else if (zone == 4 || zone == 5) {
                if (cur_page > 0) {
                  cur_page--;
                  need_draw = true;
                }
              }
            }
            last_tap_ms = now_ms;
            raw_x = -1;
            raw_y = -1;
          }
        }
      }
    }

    // Проверяем системные таймауты автовыключения и автосна из /root/system_config.db
    time_t cur_t = time(NULL);
    struct tm* cur_tm = localtime(&cur_t);
    if (cur_tm && cur_tm->tm_min != last_drawn_min) {
      need_draw = true;
    }
    long idle_ms = now_ms - last_activity_ms;
    if (pm_cfg.shutdown_interval_ms > 0 && idle_ms >= pm_cfg.shutdown_interval_ms) {
      save_book_pos(cfg.book_path, cur_page);
      cfg.save(CFG_PATH);
      int r = system("poweroff");
      (void)r;
      running = false;
    } else if (go_sleep || (pm_cfg.suspend_interval_ms > 0 && idle_ms >= pm_cfg.suspend_interval_ms)) {
      save_book_pos(cfg.book_path, cur_page);

      cfg.save(CFG_PATH);
      perform_native_sleep(epd, ui_font, keys_fd, touch_fd);
      last_activity_ms = mono_ms();
      last_tap_ms = last_activity_ms;
      raw_x = -1;
      raw_y = -1;
      flip_count = 0;
      need_draw = true;
    }
    if (open_menu && running) {
      save_book_pos(cfg.book_path, cur_page);
      double progress = (total_pages > 1) ? ((double)cur_page / (double)(total_pages - 1)) : 0.0;
      MenuAction act = ACT_NONE;
      int target_page = cur_page;
      if (!run_settings_menu(epd, ui_font, cfg, toc, cur_page, keys_fd, touch_fd, act, target_page)) {
        running = false;
        break;
      }
      if (act != ACT_NONE) {
        cfg.save(CFG_PATH);
        if (act == ACT_RELOAD_FONT_AND_BOOK) {
          book_font.load(cfg.font_regular, cfg.font_italic, cfg.font_bold, cfg.font_size);
          status_font.load(cfg.font_regular, cfg.font_italic, cfg.font_bold, cfg.status_font_size);
          footnote_font.load(cfg.font_regular, cfg.font_italic, cfg.font_bold, cfg.footnote_font_size);
        } else if (act == ACT_RELOAD_STATUS_AND_BOOK) {
          status_font.load(cfg.font_regular, cfg.font_italic, cfg.font_bold, cfg.status_font_size);
        }
        if (act == ACT_GOTO_PAGE) {
          if (target_page >= 0 && target_page < total_pages) cur_page = target_page;
        } else if (act == ACT_RELOAD_BOOK || act == ACT_RELOAD_FONT_AND_BOOK || act == ACT_REPAGINATE_ONLY || act == ACT_RELOAD_STATUS_AND_BOOK) {
          pages = paginate_fb2(cfg.book_path, book_font, footnote_font, cfg, epd.width(), epd.height(), toc);
          total_pages = (int)pages.size();
          if (act == ACT_RELOAD_BOOK) {
            cur_page = load_book_pos(cfg.book_path, total_pages);
          } else {
            cur_page = (total_pages > 1) ? (int)(progress * (total_pages - 1) + 0.5) : 0;
            if (cur_page < 0) cur_page = 0;
            if (cur_page >= total_pages) cur_page = total_pages - 1;
          }
        }
      }
      last_activity_ms = mono_ms();
      flip_count = 0;
      need_draw = true;
    }
  }
  save_book_pos(cfg.book_path, cur_page);
  cfg.save(CFG_PATH);
  if (keys_fd >= 0) {
    ioctl(keys_fd, EVIOCGRAB, 0);
    close(keys_fd);
  }
  if (touch_fd >= 0) {
    ioctl(touch_fd, EVIOCGRAB, 0);
    close(touch_fd);
  }
  return 0;
}
