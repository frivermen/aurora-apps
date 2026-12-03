#include "ui.h"

#include <dirent.h>
#include <linux/input.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>

static long now_mono_ms() {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

static void wait_finger_up(int keys_fd, int touch_fd) {
  struct input_event ev;
  if (touch_fd >= 0) {
    while (true) {
      fd_set fds;
      FD_ZERO(&fds);
      FD_SET(touch_fd, &fds);
      struct timeval tv;
      tv.tv_sec = 0;
      tv.tv_usec = 120000;
      int r = select(touch_fd + 1, &fds, NULL, NULL, &tv);
      if (r > 0 && FD_ISSET(touch_fd, &fds)) {
        while (read(touch_fd, &ev, sizeof(ev)) == sizeof(ev)) {
        }
      } else {
        break;
      }
    }
  }
  if (keys_fd >= 0) {
    while (read(keys_fd, &ev, sizeof(ev)) == sizeof(ev)) {
    }
  }
}

static void drain_input(int keys_fd, int touch_fd) {
  wait_finger_up(keys_fd, touch_fd);
}

static const int KEY_NEXT_PAGE = 109;
static const int KEY_PREV_PAGE = 104;
static const int KEY_BACK_EXIT = 1;

static std::string basename_of(const std::string& path) {
  if (path.empty()) return "(не выбрано)";
  size_t pos = path.find_last_of('/');
  return (pos != std::string::npos) ? path.substr(pos + 1) : path;
}

static std::string dirname_of(const std::string& path) {
  size_t pos = path.find_last_of('/');
  if (pos == std::string::npos || pos == 0) return "/media";
  std::string d = path.substr(0, pos);
  if (d.size() < 6) return "/media";
  return d;
}

// === Цифровой нампад 3 в ширину, 4 в высоту ===
static int run_numpad(EpdScreen& epd, FontRenderer& font, const std::string& title, int initial_val, int min_val, int max_val, int keys_fd, int touch_fd) {
  std::ostringstream oss;
  oss << initial_val;
  std::string val_str = oss.str();

  std::vector<std::string> labels;
  labels.push_back("1");
  labels.push_back("2");
  labels.push_back("3");
  labels.push_back("4");
  labels.push_back("5");
  labels.push_back("6");
  labels.push_back("7");
  labels.push_back("8");
  labels.push_back("9");
  labels.push_back("Удалить");
  labels.push_back("0");
  labels.push_back("Применить");

  int raw_x = -1, raw_y = -1;
  static long last_tap_ms = 0;
  drain_input(keys_fd, touch_fd);
  bool need_draw = true;
  bool partial_draw = false;

  while (true) {
    int W = epd.width();
    int H = epd.height();
    int GRID_W = (W - 80 > 660) ? 660 : (W - 60);
    int GRID_X = (W - GRID_W) / 2;
    int GRID_Y = (H > 800) ? 240 : 190;
    int CELL_W = GRID_W / 3;
    int CELL_H = (H - GRID_Y - 30) / 4;

    if (need_draw) {
      epd.clear(COLOR_WHITE);
      font.draw_utf8(&(*epd.back_buf.begin()), GRID_X, 55, title, W - GRID_X);

      epd.draw_rect(GRID_X, 85, CELL_W * 3, 85, 3, COLOR_BLACK);
      std::string disp = val_str.empty() ? "0" : val_str;
      std::string rh_s(128, 0);
      char* range_hint = &(*rh_s.begin());
      snprintf(range_hint, 128, "%s   (%d..%d)", disp.c_str(), min_val, max_val);
      font.draw_utf8(&(*epd.back_buf.begin()), GRID_X + 20, 140, range_hint, GRID_X + CELL_W * 3 - 10);

      for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 3; c++) {
          int bx = GRID_X + c * CELL_W;
          int by = GRID_Y + r * CELL_H;
          epd.draw_rect(bx + 4, by + 4, CELL_W - 8, CELL_H - 8, 2, COLOR_BLACK);
          font.draw_utf8_centered(&(*epd.back_buf.begin()), bx + 4, by + CELL_H / 2 + 8, CELL_W - 8, labels[r * 3 + c]);
        }
      }

      epd.flush(false);
      drain_input(keys_fd, touch_fd);
      last_tap_ms = now_mono_ms();
      raw_x = -1;
      raw_y = -1;
      need_draw = false;
    }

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

    if (select(max_fd + 1, &fds, NULL, NULL, NULL) > 0) {
      if (keys_fd >= 0 && FD_ISSET(keys_fd, &fds)) {
        struct input_event ev;
        while (read(keys_fd, &ev, sizeof(ev)) == sizeof(ev)) {
          if (ev.type == EV_KEY && ev.value == 1 && ev.code == KEY_BACK_EXIT) {
            return initial_val;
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
            int tx = -1, ty = -1;
            epd.map_touch(raw_x, raw_y, tx, ty);
            long now_ms = now_mono_ms();
            if (now_ms - last_tap_ms > 200 && tx >= GRID_X && tx < GRID_X + CELL_W * 3 && ty >= GRID_Y && ty < GRID_Y + CELL_H * 4) {
              int c = (tx - GRID_X) / CELL_W;
              int r = (ty - GRID_Y) / CELL_H;
              int idx = r * 3 + c;
              if (idx >= 0 && idx <= 8) {
                if (val_str == "0") val_str.clear();
                if (val_str.size() < 4) val_str.push_back((char)('1' + idx));
                need_draw = true;
              } else if (idx == 9) {
                if (!val_str.empty()) val_str.erase(val_str.size() - 1);
                need_draw = true;
              } else if (idx == 10) {
                if (val_str != "0" && val_str.size() < 4) val_str.push_back('0');
                need_draw = true;
              } else if (idx == 11) {
                int res = val_str.empty() ? initial_val : atoi(val_str.c_str());
                if (res < min_val) res = min_val;
                if (res > max_val) res = max_val;
                return res;
              }
            }
            last_tap_ms = now_ms;
            raw_x = -1;
            raw_y = -1;
          }
        }
      }
    }
  }
}

// === Файловый браузер ===
struct DirEntry {
  std::string name;
  std::string full_path;
  bool is_dir;
};

static bool entry_less(const DirEntry& a, const DirEntry& b) {
  if (a.name == "..") return true;
  if (b.name == "..") return false;
  if (a.is_dir != b.is_dir) return a.is_dir;
  return a.name < b.name;
}

static bool has_ext(const std::string& name, const char* ext) {
  size_t elen = strlen(ext);
  return name.size() > elen && strcasecmp(name.c_str() + name.size() - elen, ext) == 0;
}

static std::string run_file_browser(EpdScreen& epd, FontRenderer& font, const std::string& title, const std::string& start_dir, bool is_font_mode, int keys_fd, int touch_fd) {
  std::string cur_dir = start_dir;
  if (cur_dir.find("/media") != 0) cur_dir = "/media";

  int selected = 0;
  int raw_x = -1, raw_y = -1;
  static long last_tap_ms = 0;
  drain_input(keys_fd, touch_fd);
  bool reload_dir = true;
  bool need_draw = true;
  bool partial_draw = false;
  std::vector<DirEntry> items;

  while (true) {
    int W = epd.width();
    int H = epd.height();
    const int TOP_Y = 92;
    const int ROW_H = 50;
    const int PER_PAGE = (H - TOP_Y - 40) / ROW_H;

    if (reload_dir) {
      items.clear();
      DirEntry up;
      up.name = "..";
      up.is_dir = true;
      if (cur_dir == "/media" || cur_dir == "/media/") {
        up.full_path = "/media";
      } else {
        size_t sl = cur_dir.find_last_of('/');
        up.full_path = (sl != std::string::npos && sl > 0) ? cur_dir.substr(0, sl) : "/media";
        if (up.full_path.find("/media") != 0) up.full_path = "/media";
      }
      items.push_back(up);

      DIR* d = opendir(cur_dir.c_str());
      if (d) {
        struct dirent* ent;
        while ((ent = readdir(d)) != NULL) {
          if (*(ent->d_name) == '.') continue;
          std::string full = cur_dir + "/" + ent->d_name;
          struct stat st;
          if (stat(full.c_str(), &st) == 0) {
            if (S_ISDIR(st.st_mode)) {
              DirEntry de;
              de.name = ent->d_name;
              de.full_path = full;
              de.is_dir = true;
              items.push_back(de);
            } else {
              bool ok = is_font_mode
                            ? (has_ext(ent->d_name, ".ttf") || has_ext(ent->d_name, ".otf"))
                            : (has_ext(ent->d_name, ".fb2") || has_ext(ent->d_name, ".zip"));
              if (ok) {
                DirEntry de;
                de.name = ent->d_name;
                de.full_path = full;
                de.is_dir = false;
                items.push_back(de);
              }
            }
          }
        }
        closedir(d);
      }
      std::sort(items.begin() + 1, items.end(), entry_less);

      selected = 0;
      reload_dir = false;
      need_draw = true;
    }
    if (need_draw) {
      epd.clear(COLOR_WHITE);
      font.draw_utf8(&(*epd.back_buf.begin()), 28, 44, title + " [" + cur_dir + "]", W - 28);
      epd.fill_rect(20, 62, W - 40, 2, COLOR_BLACK);
      int page_idx = selected / PER_PAGE;
      int start_i = page_idx * PER_PAGE;
      int total_pages = ((int)items.size() + PER_PAGE - 1) / PER_PAGE;
      for (int i = 0; i < PER_PAGE && start_i + i < (int)items.size(); i++) {
        int idx = start_i + i;
        int y = TOP_Y + i * ROW_H;
        const DirEntry& de = items[idx];
        if (idx == selected) {
          epd.fill_rect(20, y - 34, W - 40, ROW_H - 4, COLOR_LIGHT);
        }
        std::string label = de.is_dir ? ("[" + de.name + "]") : de.name;
        font.draw_utf8(&(*epd.back_buf.begin()), 34, y, label, W - 34);
      }
      std::string pi_s(128, 0);
      char* pinfo = &(*pi_s.begin());
      snprintf(pinfo, 128, "Стр. %d/%d | Кнопки: лист, Esc: отмена", page_idx + 1, total_pages > 0 ? total_pages : 1);
      font.draw_utf8(&(*epd.back_buf.begin()), 28, H - 16, pinfo, W - 28);
      epd.flush(false);
      drain_input(keys_fd, touch_fd);
      last_tap_ms = now_mono_ms();
      raw_x = -1;
      raw_y = -1;
      need_draw = false;
    }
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
    if (select(max_fd + 1, &fds, NULL, NULL, NULL) > 0) {
      if (keys_fd >= 0 && FD_ISSET(keys_fd, &fds)) {
        struct input_event ev;
        while (read(keys_fd, &ev, sizeof(ev)) == sizeof(ev)) {
          if (ev.type == EV_KEY && ev.value == 1) {
            if (ev.code == KEY_BACK_EXIT) {
              return "";
            } else if (ev.code == KEY_NEXT_PAGE) {
              int next = selected + PER_PAGE;
              selected = (next < (int)items.size()) ? next : ((int)items.size() - 1);
              need_draw = true;
            } else if (ev.code == KEY_PREV_PAGE) {
              int prev = selected - PER_PAGE;
              selected = (prev >= 0) ? prev : 0;
              need_draw = true;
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
            int tx = -1, ty = -1;
            epd.map_touch(raw_x, raw_y, tx, ty);
            long now_ms = now_mono_ms();
            if (now_ms - last_tap_ms > 220 && ty >= TOP_Y - 36) {
              int row = (ty - (TOP_Y - 36)) / ROW_H;
              int page_idx = selected / PER_PAGE;
              int idx = page_idx * PER_PAGE + row;
              if (row >= 0 && row < PER_PAGE && idx < (int)items.size()) {
                selected = idx;
                const DirEntry& chosen = items[idx];
                if (chosen.is_dir) {
                  cur_dir = chosen.full_path;
                  reload_dir = true;
                } else {
                  return chosen.full_path;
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
  }
}
// === Подменю 4 полей ===
static bool run_margins_menu(EpdScreen& epd, FontRenderer& ui_font, ReaderConfig& cfg, int keys_fd, int touch_fd) {
  bool changed = false;
  int selected = 0;
  const int TOTAL_ITEMS = 5;
  int raw_x = -1, raw_y = -1;
  static long last_tap_ms = 0;
  drain_input(keys_fd, touch_fd);
  bool need_draw = true;
  bool partial_draw = false;
  while (true) {
    int W = epd.width();
    int H = epd.height();
    int TOP_Y = 125;
    int ROW_H = (H - TOP_Y - 30) / TOTAL_ITEMS;
    if (ROW_H > 100) ROW_H = 100;
    if (need_draw) {
      epd.clear(COLOR_WHITE);
      ui_font.draw_utf8(&(*epd.back_buf.begin()), 32, 52, "Настройка полей страницы", W - 32);
      epd.fill_rect(24, 72, W - 48, 2, COLOR_BLACK);
      std::string buf_s(256, 0);
      char* buf = &(*buf_s.begin());
      std::vector<std::string> labels;
      snprintf(buf, 256, "1. Левое поле: %d px", cfg.margin_left);
      labels.push_back(buf);
      snprintf(buf, 256, "2. Правое поле: %d px", cfg.margin_right);
      labels.push_back(buf);
      snprintf(buf, 256, "3. Верхнее поле: %d px", cfg.margin_top);
      labels.push_back(buf);
      snprintf(buf, 256, "4. Нижнее поле: %d px", cfg.margin_bottom);
      labels.push_back(buf);
      labels.push_back("5. Назад в меню настроек");
      for (int i = 0; i < TOTAL_ITEMS; i++) {
        int y = TOP_Y + i * ROW_H;
        if (i == selected) {
          epd.fill_rect(24, y - 38, W - 48, ROW_H - 12, COLOR_LIGHT);
        }
        epd.draw_rect(24, y - 38, W - 48, ROW_H - 12, 1, COLOR_GRAY);
        ui_font.draw_utf8(&(*epd.back_buf.begin()), 40, y + 6, labels[i], W - 40);
      }
      epd.flush(false);
      drain_input(keys_fd, touch_fd);
      last_tap_ms = now_mono_ms();
      raw_x = -1;
      raw_y = -1;
      need_draw = false;
    }
    int activated = -1;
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
    if (select(max_fd + 1, &fds, NULL, NULL, NULL) > 0) {
      if (keys_fd >= 0 && FD_ISSET(keys_fd, &fds)) {
        struct input_event ev;
        while (read(keys_fd, &ev, sizeof(ev)) == sizeof(ev)) {
          if (ev.type == EV_KEY && ev.value == 1) {
            if (ev.code == KEY_BACK_EXIT) return changed;
            if (ev.code == KEY_NEXT_PAGE) {
              selected = (selected + 1) % TOTAL_ITEMS;
              need_draw = true;
            } else if (ev.code == KEY_PREV_PAGE) {
              selected = (selected - 1 + TOTAL_ITEMS) % TOTAL_ITEMS;
              need_draw = true;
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
            int tx = -1, ty = -1;
            epd.map_touch(raw_x, raw_y, tx, ty);
            long now_ms = now_mono_ms();
            if (now_ms - last_tap_ms > 220 && ty >= TOP_Y - 38) {
              int row = (ty - (TOP_Y - 38)) / ROW_H;
              if (row >= 0 && row < TOTAL_ITEMS) {
                selected = row;
                activated = row;
              }
            }
            last_tap_ms = now_ms;
            raw_x = -1;
            raw_y = -1;
          }
        }
      }
    }
    if (activated < 0) continue;
    if (activated == 0) {
      int v = run_numpad(epd, ui_font, "Левое поле (px)", cfg.margin_left, 0, 200, keys_fd, touch_fd);
      if (v != cfg.margin_left) {
        cfg.margin_left = v;
        changed = true;
      }
      drain_input(keys_fd, touch_fd);
      raw_x = -1;
      raw_y = -1;
      need_draw = true;
    } else if (activated == 1) {
      int v = run_numpad(epd, ui_font, "Правое поле (px)", cfg.margin_right, 0, 200, keys_fd, touch_fd);
      if (v != cfg.margin_right) {
        cfg.margin_right = v;
        changed = true;
      }
      drain_input(keys_fd, touch_fd);
      raw_x = -1;
      raw_y = -1;
      need_draw = true;
    } else if (activated == 2) {
      int v = run_numpad(epd, ui_font, "Верхнее поле (px)", cfg.margin_top, 0, 250, keys_fd, touch_fd);
      if (v != cfg.margin_top) {
        cfg.margin_top = v;
        changed = true;
      }
      drain_input(keys_fd, touch_fd);
      raw_x = -1;
      raw_y = -1;
      need_draw = true;
    } else if (activated == 3) {
      int v = run_numpad(epd, ui_font, "Нижнее поле (px)", cfg.margin_bottom, 0, 250, keys_fd, touch_fd);
      if (v != cfg.margin_bottom) {
        cfg.margin_bottom = v;
        changed = true;
      }
      drain_input(keys_fd, touch_fd);
      raw_x = -1;
      raw_y = -1;
      need_draw = true;
    } else if (activated == 4) {
      return changed;
    }
  }
}
// === Главное меню настроек (10 пунктов, 9-й — 4 кнопки поворота в один ряд) ===
// === Экран оглавления книги ===
static int run_toc_menu(EpdScreen& epd, FontRenderer& ui_font, const std::vector<TocItem>& toc, int cur_page, int keys_fd, int touch_fd) {
  if (toc.empty()) return -1;

  // Находим текущую главу по cur_page
  int active_idx = 0;
  for (int i = 0; i < (int)toc.size(); i++) {
    if (toc[i].page <= cur_page)
      active_idx = i;
    else
      break;
  }

  const int PER_PAGE = 10;
  int list_page = active_idx / PER_PAGE;
  int total_list_pages = ((int)toc.size() + PER_PAGE - 1) / PER_PAGE;

  int raw_x = -1, raw_y = -1;
  static long last_tap_ms = 0;
  drain_input(keys_fd, touch_fd);
  bool need_draw = true;
  bool partial_draw = false;

  while (true) {
    int W = epd.width();
    int H = epd.height();
    int TOP_Y = 100;
    int FOOTER_H = 92;
    int ROW_H = (H - TOP_Y - FOOTER_H - 16) / PER_PAGE;
    int BOX_OFF_Y = ROW_H / 2 - 4;
    int BOX_H = ROW_H - 8;

    if (need_draw) {
      epd.clear(COLOR_WHITE);
      char hdr[128];
      snprintf(hdr, sizeof(hdr), "Оглавление (стр. %d из %d)", list_page + 1, total_list_pages);
      ui_font.draw_utf8(&(*epd.back_buf.begin()), 28, 46, hdr, W - 28);
      epd.fill_rect(24, 62, W - 48, 2, COLOR_BLACK);

      int start_i = list_page * PER_PAGE;
      for (int i = 0; i < PER_PAGE && start_i + i < (int)toc.size(); i++) {
        int idx = start_i + i;
        int y = TOP_Y + i * ROW_H;
        int box_y = y - BOX_OFF_Y;

        if (idx == active_idx) {
          epd.fill_rect(24, box_y, W - 48, BOX_H, COLOR_LIGHT);
        }
        epd.draw_rect(24, box_y, W - 48, BOX_H, 1, COLOR_GRAY);

        char pbuf[32];
        snprintf(pbuf, sizeof(pbuf), "%d", toc[idx].page + 1);
        int pw = ui_font.measure_utf8(pbuf);
        ui_font.draw_utf8(&(*epd.back_buf.begin()), W - 38 - pw, y + 6, pbuf, W - 28);
        ui_font.draw_utf8(&(*epd.back_buf.begin()), 36, y + 6, toc[idx].title, W - 54 - pw);
      }

      int btn_y = H - FOOTER_H + 6;
      int btn_h = 72;
      int gap = 14;
      int btn_w = (W - 48 - gap * 2) / 3;

      epd.draw_rect(24, btn_y, btn_w, btn_h, 2, COLOR_BLACK);
      ui_font.draw_utf8_centered(&(*epd.back_buf.begin()), 24, btn_y + 45, btn_w, "< Пред.");

      epd.draw_rect(24 + btn_w + gap, btn_y, btn_w, btn_h, 2, COLOR_BLACK);
      ui_font.draw_utf8_centered(&(*epd.back_buf.begin()), 24 + btn_w + gap, btn_y + 45, btn_w, "Назад");

      epd.draw_rect(24 + (btn_w + gap) * 2, btn_y, btn_w, btn_h, 2, COLOR_BLACK);
      ui_font.draw_utf8_centered(&(*epd.back_buf.begin()), 24 + (btn_w + gap) * 2, btn_y + 45, btn_w, "След. >");

      epd.flush(!partial_draw);
      partial_draw = false;
      drain_input(keys_fd, touch_fd);
      last_tap_ms = now_mono_ms();
      raw_x = -1;
      raw_y = -1;
      need_draw = false;
    }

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

    if (select(max_fd + 1, &fds, NULL, NULL, NULL) > 0) {
      if (keys_fd >= 0 && FD_ISSET(keys_fd, &fds)) {
        struct input_event ev;
        while (read(keys_fd, &ev, sizeof(ev)) == sizeof(ev)) {
          if (ev.type == EV_KEY && ev.value == 1) {
            if (ev.code == KEY_BACK_EXIT)
              return -1;
            else if (ev.code == KEY_NEXT_PAGE && list_page + 1 < total_list_pages) {
              list_page++;
              need_draw = true;
            } else if (ev.code == KEY_PREV_PAGE && list_page > 0) {
              list_page--;
              need_draw = true;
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
            int tx = -1, ty = -1;
            epd.map_touch(raw_x, raw_y, tx, ty);
            long now_ms = now_mono_ms();
            if (now_ms - last_tap_ms > 220 && tx >= 0 && ty >= 0) {
              int btn_y = H - FOOTER_H + 6;
              int first_box_y = TOP_Y - BOX_OFF_Y;
              if (ty >= btn_y) {
                int gap = 14;
                int btn_w = (W - 48 - gap * 2) / 3;
                if (tx < 24 + btn_w) {
                  if (list_page > 0) {
                    list_page--;
                    need_draw = true;
                  }
                } else if (tx < 24 + btn_w * 2 + gap) {
                  return -1;
                } else {
                  if (list_page + 1 < total_list_pages) {
                    list_page++;
                    need_draw = true;
                  }
                }
              } else if (ty >= first_box_y) {
                int row = (ty - first_box_y) / ROW_H;
                int idx = list_page * PER_PAGE + row;
                if (row >= 0 && row < PER_PAGE && idx < (int)toc.size()) {
                  return toc[idx].page;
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
  }
}

static int ui_get_backlight() {
  FILE* f = fopen("/sys/class/backlight/pwm-backlight.0/brightness", "r");
  if (!f) return 0;
  int v = 0;
  if (fscanf(f, "%d", &v) != 1) v = 0;
  fclose(f);
  return v;
}

static void ui_set_backlight(int v) {
  if (v < 0) v = 0;
  if (v > 255) v = 255;
  FILE* f = fopen("/sys/class/backlight/pwm-backlight.0/brightness", "w");
  if (f) {
    fprintf(f, "%d\n", v);
    fclose(f);
  }
}

bool run_settings_menu(EpdScreen& epd, FontRenderer& ui_font, ReaderConfig& cfg, const std::vector<TocItem>& toc, int cur_page, int keys_fd, int touch_fd, MenuAction& out_action, int& out_target_page) {
  out_action = ACT_NONE;
  int selected = 0;
  const int TOTAL_ITEMS = 14;
  int raw_x = -1, raw_y = -1;
  static long last_tap_ms = 0;
  drain_input(keys_fd, touch_fd);
  bool need_draw = true;
  bool partial_draw = false;
  std::vector<int> rots;
  rots.push_back(0);
  rots.push_back(90);
  rots.push_back(180);
  rots.push_back(270);
  std::vector<std::string> rot_names;
  rot_names.push_back("0");
  rot_names.push_back("90");
  rot_names.push_back("180");
  rot_names.push_back("270");
  while (true) {
    int W = epd.width();
    int H = epd.height();
    int TOP_Y = 105;
    int ROW_H = (H - TOP_Y - 16) / TOTAL_ITEMS;
    if (ROW_H > 88) ROW_H = 88;
    int BOX_OFF_Y = ROW_H / 2 - 4;
    int BOX_H = ROW_H - 10;
    if (need_draw) {
      epd.clear(COLOR_WHITE);
      ui_font.draw_utf8(&(*epd.back_buf.begin()), 28, 46, "Настройки FastReader", W - 28);
      epd.fill_rect(24, 62, W - 48, 2, COLOR_BLACK);
      std::string buf_s(256, 0);
      char* buf = &(*buf_s.begin());
      std::vector<std::string> labels;
      snprintf(buf, 256, "1. Оглавление (%d глав)", (int)toc.size());
      labels.push_back(buf);
      labels.push_back("2. Подсветка:");
      labels.push_back("3. Книга: " + basename_of(cfg.book_path));
      labels.push_back("4. Обычный шрифт: " + basename_of(cfg.font_regular));
      labels.push_back("5. Курсив (Italic): " + basename_of(cfg.font_italic));
      labels.push_back("6. Жирный (Bold): " + basename_of(cfg.font_bold));
      snprintf(buf, 256, "7. Размер шрифта: %d px", cfg.font_size);
      labels.push_back(buf);
      snprintf(buf, 256, "8. Межстрочный интервал: %d%%", cfg.line_spacing_pct);
      labels.push_back(buf);
      snprintf(buf, 256, "9. Обновление экрана: каждые %d стр.", cfg.refresh_every);
      labels.push_back(buf);
      snprintf(buf, 256, "10. Поля (Л/П/В/Н): %d / %d / %d / %d", cfg.margin_left, cfg.margin_right, cfg.margin_top, cfg.margin_bottom);
      labels.push_back(buf);
      labels.push_back("11. Статус-бар:");
      labels.push_back("12. Поворот:");
      labels.push_back(std::string("13. Переносы слов: ") + (cfg.hyphenation ? "Вкл" : "Выкл"));
      labels.push_back("14. Вернуться к чтению");
      for (int i = 0; i < TOTAL_ITEMS; i++) {
        int y = TOP_Y + i * ROW_H;
        int box_y = y - BOX_OFF_Y;
        if (i == 1) {
          // Строка 2: слева подпись, справа [ - ] [ слайдер ] [ + ]
          ui_font.draw_utf8(&(*epd.back_buf.begin()), 36, y + 6, labels[i], 215);
          int cur_bl = ui_get_backlight();
          int area_x = 220;
          int area_r = W - 24;
          int pm_w = 64;
          int gap = 8;
          int track_x = area_x + pm_w + gap;
          int track_w = area_r - track_x - pm_w - gap;
          int plus_x = track_x + track_w + gap;

          epd.draw_rect(area_x, box_y, pm_w, BOX_H, 2, COLOR_BLACK);
          ui_font.draw_utf8_centered(&(*epd.back_buf.begin()), area_x, y + 6, pm_w, "-");

          epd.draw_rect(track_x, box_y, track_w, BOX_H, 2, COLOR_BLACK);
          int fill_w = ((track_w - 6) * cur_bl) / 255;
          if (fill_w > 0) {
            epd.fill_rect(track_x + 3, box_y + 3, fill_w, BOX_H - 6, COLOR_GRAY);
          }
          std::string bl_pct_s(32, 0);
          char* bl_pct = &(*bl_pct_s.begin());
          snprintf(bl_pct, 32, "%d%%", (cur_bl * 100 + 127) / 255);
          ui_font.draw_utf8_centered(&(*epd.back_buf.begin()), track_x, y + 6, track_w, bl_pct);

          epd.draw_rect(plus_x, box_y, pm_w, BOX_H, 2, COLOR_BLACK);
          ui_font.draw_utf8_centered(&(*epd.back_buf.begin()), plus_x, y + 6, pm_w, "+");
        } else if (i == 10) {
          // Строка 11: слева подпись, справа 2 кнопки [Шрифт: N] [Отступ: N]
          ui_font.draw_utf8(&(*epd.back_buf.begin()), 36, y + 6, labels[i], 215);
          int area_x = 220;
          int area_r = W - 24;
          int gap = 10;
          int bw = (area_r - area_x - gap) / 2;
          std::string b1_s(48, 0), b2_s(48, 0);
          char* b1 = &(*b1_s.begin());
          char* b2 = &(*b2_s.begin());
          snprintf(b1, 48, "Шрифт: %d", cfg.status_font_size);
          snprintf(b2, 48, "Отступ: %d", cfg.status_margin);

          epd.draw_rect(area_x, box_y, bw, BOX_H, 2, COLOR_BLACK);
          ui_font.draw_utf8_centered(&(*epd.back_buf.begin()), area_x, y + 6, bw, b1);

          epd.draw_rect(area_x + bw + gap, box_y, bw, BOX_H, 2, COLOR_BLACK);
          ui_font.draw_utf8_centered(&(*epd.back_buf.begin()), area_x + bw + gap, y + 6, bw, b2);
        } else if (i == 11) {
          // Строка 9: слева подпись, справа 4 кнопки поворота в один ряд [0] [90] [180] [270]
          ui_font.draw_utf8(&(*epd.back_buf.begin()), 36, y + 6, labels[i], 210);
          int btn_area_x = 215;
          int btn_w = (W - 24 - btn_area_x - 18) / 4;
          for (int b = 0; b < 4; b++) {
            int bx = btn_area_x + b * (btn_w + 6);
            bool active = (cfg.rotation == rots[b]);
            if (active) {
              epd.fill_rect(bx, box_y, btn_w, BOX_H, COLOR_LIGHT);
              epd.draw_rect(bx, box_y, btn_w, BOX_H, 3, COLOR_BLACK);
            } else {
              epd.draw_rect(bx, box_y, btn_w, BOX_H, 1, COLOR_GRAY);
            }
            ui_font.draw_utf8_centered(&(*epd.back_buf.begin()), bx, y + 6, btn_w, rot_names[b]);
          }
        } else {
          if (i == selected) {
            epd.fill_rect(24, box_y, W - 48, BOX_H, COLOR_LIGHT);
          }
          epd.draw_rect(24, box_y, W - 48, BOX_H, 1, COLOR_GRAY);
          ui_font.draw_utf8(&(*epd.back_buf.begin()), 36, y + 6, labels[i], W - 36);
        }
      }
      epd.flush(!partial_draw);
      partial_draw = false;
      drain_input(keys_fd, touch_fd);
      last_tap_ms = now_mono_ms();
      raw_x = -1;
      raw_y = -1;
      need_draw = false;
    }
    int activated_idx = -1;
    int tapped_x = -1;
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
    if (select(max_fd + 1, &fds, NULL, NULL, NULL) > 0) {
      if (keys_fd >= 0 && FD_ISSET(keys_fd, &fds)) {
        struct input_event ev;
        while (read(keys_fd, &ev, sizeof(ev)) == sizeof(ev)) {
          if (ev.type == EV_KEY && ev.value == 1) {
            if (ev.code == KEY_BACK_EXIT) {
              return true;
            } else if (ev.code == KEY_NEXT_PAGE) {
              selected = (selected + 1) % TOTAL_ITEMS;
              need_draw = true;
            } else if (ev.code == KEY_PREV_PAGE) {
              selected = (selected - 1 + TOTAL_ITEMS) % TOTAL_ITEMS;
              need_draw = true;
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
            int tx = -1, ty = -1;
            epd.map_touch(raw_x, raw_y, tx, ty);
            long now_ms = now_mono_ms();
            int first_box_y = TOP_Y - BOX_OFF_Y;
            if (now_ms - last_tap_ms > 220 && ty >= first_box_y) {
              int row = (ty - first_box_y) / ROW_H;
              if (row >= 0 && row < TOTAL_ITEMS) {
                selected = row;
                activated_idx = row;
                tapped_x = tx;
              }
            }
            last_tap_ms = now_ms;
            raw_x = -1;
            raw_y = -1;
          }
        }
      }
    }
    if (activated_idx < 0) continue;
    if (activated_idx == 0) {
      int tp = run_toc_menu(epd, ui_font, toc, cur_page, keys_fd, touch_fd);
      if (tp >= 0) {
        out_target_page = tp;
        out_action = ACT_GOTO_PAGE;
        return true;
      }
      drain_input(keys_fd, touch_fd);
      raw_x = -1;
      raw_y = -1;
      need_draw = true;
    } else if (activated_idx == 1) {
      int cur_bl = ui_get_backlight();
      int area_x = 220;
      int area_r = W - 24;
      int pm_w = 64;
      int gap = 8;
      int track_x = area_x + pm_w + gap;
      int track_w = area_r - track_x - pm_w - gap;
      int plus_x = track_x + track_w + gap;
      int cur_pct = (cur_bl * 100 + 127) / 255;
      if (tapped_x >= area_x && tapped_x <= area_x + pm_w) {
        int np = (cur_pct > 1) ? (cur_pct - 1) : 1;
        ui_set_backlight((np * 255 + 50) / 100);
      } else if (tapped_x >= plus_x && tapped_x <= plus_x + pm_w) {
        int np = (cur_pct < 100) ? (cur_pct + 1) : 100;
        ui_set_backlight((np * 255 + 50) / 100);
      } else if (tapped_x >= track_x && tapped_x <= track_x + track_w) {
        int new_bl = ((tapped_x - track_x) * 255) / track_w;
        if (new_bl < 3) new_bl = 3;
        if (new_bl > 247) new_bl = 255;
        ui_set_backlight(new_bl);
      }
      need_draw = true;
      partial_draw = true;
    } else if (activated_idx == 2) {
      std::string chosen = run_file_browser(epd, ui_font, "Выбор книги (.fb2 / .zip)", dirname_of(cfg.book_path), false, keys_fd, touch_fd);
      if (!chosen.empty() && chosen != cfg.book_path) {
        cfg.book_path = chosen;
        out_action = ACT_RELOAD_BOOK;
      }
      drain_input(keys_fd, touch_fd);
      raw_x = -1;
      raw_y = -1;
      need_draw = true;
    } else if (activated_idx == 3) {
      std::string chosen = run_file_browser(epd, ui_font, "Обычный шрифт", dirname_of(cfg.font_regular), true, keys_fd, touch_fd);
      if (!chosen.empty()) {
        cfg.font_regular = chosen;
        FontRenderer::auto_detect_variants(chosen, cfg.font_italic, cfg.font_bold);
        out_action = ACT_RELOAD_FONT_AND_BOOK;
      }
      drain_input(keys_fd, touch_fd);
      raw_x = -1;
      raw_y = -1;
      need_draw = true;
    } else if (activated_idx == 4) {
      std::string chosen = run_file_browser(epd, ui_font, "Курсив (Italic)", dirname_of(cfg.font_italic), true, keys_fd, touch_fd);
      if (!chosen.empty()) {
        cfg.font_italic = chosen;
        out_action = ACT_RELOAD_FONT_AND_BOOK;
      }
      drain_input(keys_fd, touch_fd);
      raw_x = -1;
      raw_y = -1;
      need_draw = true;
    } else if (activated_idx == 5) {
      std::string chosen = run_file_browser(epd, ui_font, "Жирный (Bold)", dirname_of(cfg.font_bold), true, keys_fd, touch_fd);
      if (!chosen.empty()) {
        cfg.font_bold = chosen;
        out_action = ACT_RELOAD_FONT_AND_BOOK;
      }
      drain_input(keys_fd, touch_fd);
      raw_x = -1;
      raw_y = -1;
      need_draw = true;
    } else if (activated_idx == 6) {
      int val = run_numpad(epd, ui_font, "Размер шрифта (px)", cfg.font_size, 14, 64, keys_fd, touch_fd);
      if (val != cfg.font_size) {
        cfg.font_size = val;
        out_action = ACT_RELOAD_FONT_AND_BOOK;
      }
      drain_input(keys_fd, touch_fd);
      raw_x = -1;
      raw_y = -1;
      need_draw = true;
    } else if (activated_idx == 7) {
      int val = run_numpad(epd, ui_font, "Межстрочный интервал (%)", cfg.line_spacing_pct, 80, 250, keys_fd, touch_fd);
      if (val != cfg.line_spacing_pct) {
        cfg.line_spacing_pct = val;
        out_action = ACT_REPAGINATE_ONLY;
      }
      drain_input(keys_fd, touch_fd);
      raw_x = -1;
      raw_y = -1;
      need_draw = true;
    } else if (activated_idx == 8) {
      int val = run_numpad(epd, ui_font, "Обновление экрана (через N стр.)", cfg.refresh_every, 1, 200, keys_fd, touch_fd);
      if (val != cfg.refresh_every) {
        cfg.refresh_every = val;
        if (out_action == ACT_NONE) out_action = ACT_SAVED_ONLY;
      }
      drain_input(keys_fd, touch_fd);
      raw_x = -1;
      raw_y = -1;
      need_draw = true;
    } else if (activated_idx == 10) {
      int area_x = 220;
      int area_r = W - 24;
      int gap = 10;
      int bw = (area_r - area_x - gap) / 2;
      if (tapped_x >= area_x && tapped_x <= area_x + bw) {
        int val = run_numpad(epd, ui_font, "Шрифт статус-бара (px)", cfg.status_font_size, 12, 36, keys_fd, touch_fd);
        if (val != cfg.status_font_size) {
          cfg.status_font_size = val;
          out_action = ACT_RELOAD_STATUS_AND_BOOK;
        }
        drain_input(keys_fd, touch_fd);
        raw_x = -1;
        raw_y = -1;
      } else if (tapped_x >= area_x + bw + gap && tapped_x <= area_r) {
        int val = run_numpad(epd, ui_font, "Отступ статус-бара (px)", cfg.status_margin, 2, 40, keys_fd, touch_fd);
        if (val != cfg.status_margin) {
          cfg.status_margin = val;
          out_action = ACT_RELOAD_STATUS_AND_BOOK;
        }
        drain_input(keys_fd, touch_fd);
        raw_x = -1;
        raw_y = -1;
      }
      need_draw = true;
    } else if (activated_idx == 9) {
      if (run_margins_menu(epd, ui_font, cfg, keys_fd, touch_fd)) {
        out_action = ACT_REPAGINATE_ONLY;
      }
      drain_input(keys_fd, touch_fd);
      raw_x = -1;
      raw_y = -1;
      need_draw = true;
    } else if (activated_idx == 11) {
      // 4 кнопки поворота в ряд: [0] [90] [180] [270]
      int btn_area_x = 215;
      int btn_w = (W - 24 - btn_area_x - 18) / 4;
      if (tapped_x >= btn_area_x) {
        int b = (tapped_x - btn_area_x) / (btn_w + 6);
        if (b >= 0 && b < 4 && cfg.rotation != rots[b]) {
          cfg.rotation = rots[b];
          epd.set_rotation(cfg.rotation);
          out_action = ACT_REPAGINATE_ONLY;
        }
      }
      need_draw = true;
    } else if (activated_idx == 12) {
      cfg.hyphenation = !cfg.hyphenation;
      out_action = ACT_REPAGINATE_ONLY;
      need_draw = true;
    } else if (activated_idx == 13) {
      return true;
    }
  }
}
