#include <fcntl.h>
#include <linux/input.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <time.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "epd.h"
#include "font.h"
#include "httpd.h"
#include "qr.h"
#include "wifi.h"

static const int KEY_NEXT_PAGE = 109;
static const int KEY_PREV_PAGE = 104;
static const int KEY_BACK_EXIT = 1;

static long now_mono_ms() {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

static void drain_input(int keys_fd, int touch_fd) {
  struct input_event ev;
  if (touch_fd >= 0) {
    while (true) {
      fd_set fds;
      FD_ZERO(&fds);
      FD_SET(touch_fd, &fds);
      struct timeval tv;
      tv.tv_sec = 0;
      tv.tv_usec = 120000;
      if (select(touch_fd + 1, &fds, NULL, NULL, &tv) > 0 && FD_ISSET(touch_fd, &fds)) {
        while (read(touch_fd, &ev, sizeof(ev)) == sizeof(ev)) {
        }
      } else
        break;
    }
  }
  if (keys_fd >= 0)
    while (read(keys_fd, &ev, sizeof(ev)) == sizeof(ev)) {
    }
}

static bool run_password_keyboard(EpdScreen& epd, FontRenderer& font, const std::string& ssid, const std::string& init_pass, std::string& out_pass, int keys_fd, int touch_fd) {
  std::string pass = init_pass;
  size_t cursor = pass.size();
  bool shift = false;
  bool symbols = false;

  std::vector<const char*> rows_low;
  rows_low.push_back("qwertyuiop");
  rows_low.push_back("asdfghjkl");
  rows_low.push_back("zxcvbnm");

  std::vector<const char*> rows_up;
  rows_up.push_back("QWERTYUIOP");
  rows_up.push_back("ASDFGHJKL");
  rows_up.push_back("ZXCVBNM");

  std::vector<const char*> rows_sym;
  rows_sym.push_back("1234567890");
  rows_sym.push_back("-/:;()$&@\"");
  rows_sym.push_back(".,?!'[]{}#");

  int raw_x = -1, raw_y = -1;
  static long last_tap_ms = 0;
  drain_input(keys_fd, touch_fd);
  bool need_draw = true;

  while (true) {
    if (need_draw) {
      epd.clear(COLOR_WHITE);
      font.draw_utf8(&(*epd.back_buf.begin()), 28, 48, "Сеть: " + ssid, SCR_W - 28);
      font.draw_utf8(&(*epd.back_buf.begin()), 28, 92, "Введите пароль:", SCR_W - 28);

      epd.draw_rect(28, 115, SCR_W - 56, 76, 3, COLOR_BLACK);
      if (cursor > pass.size()) cursor = pass.size();
      std::string disp = pass.substr(0, cursor) + "|" + pass.substr(cursor);
      font.draw_utf8(&(*epd.back_buf.begin()), 44, 162, disp, SCR_W - 44);

      const std::vector<const char*>& cur_rows = symbols ? rows_sym : (shift ? rows_up : rows_low);
      int key_h = 74;
      int start_y = 430;

      for (int r = 0; r < 3; r++) {
        const char* row_str = cur_rows[r];
        int len = (int)strlen(row_str);
        int kw = (SCR_W - 24) / len;
        int x_off = (SCR_W - kw * len) / 2;
        int y = start_y + r * (key_h + 8);

        for (int c = 0; c < len; c++) {
          int kx = x_off + c * kw;
          epd.draw_rect(kx + 2, y, kw - 4, key_h, 2, COLOR_BLACK);
          std::string ch_s(1, row_str[c]);
          font.draw_utf8_centered(&(*epd.back_buf.begin()), kx + 2, y + 46, kw - 4, ch_s);
        }
      }
      int y4 = start_y + 3 * (key_h + 8);
      epd.draw_rect(14, y4, 150, key_h, 2, COLOR_BLACK);
      font.draw_utf8_centered(&(*epd.back_buf.begin()), 14, y4 + 46, 150, symbols ? "ABC" : (shift ? "SHIFT*" : "Shift"));

      epd.draw_rect(172, y4, 130, key_h, 2, COLOR_BLACK);
      font.draw_utf8_centered(&(*epd.back_buf.begin()), 172, y4 + 46, 130, symbols ? "abc" : "123#");

      epd.draw_rect(310, y4, 240, key_h, 2, COLOR_BLACK);
      font.draw_utf8_centered(&(*epd.back_buf.begin()), 310, y4 + 46, 240, "Пробел");

      epd.draw_rect(558, y4, 186, key_h, 2, COLOR_BLACK);
      font.draw_utf8_centered(&(*epd.back_buf.begin()), 558, y4 + 46, 186, "Удалить");

      int y5 = y4 + key_h + 24;
      epd.draw_rect(28, y5, 330, 86, 2, COLOR_BLACK);
      font.draw_utf8_centered(&(*epd.back_buf.begin()), 28, y5 + 52, 330, "Отмена");

      epd.fill_rect(400, y5, 330, 86, COLOR_LIGHT);
      epd.draw_rect(400, y5, 330, 86, 3, COLOR_BLACK);
      font.draw_utf8_centered(&(*epd.back_buf.begin()), 400, y5 + 52, 330, "ОК");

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
            if (ev.code == KEY_BACK_EXIT)
              return false;
            else if (ev.code == KEY_PREV_PAGE && cursor > 0) {
              cursor--;
              need_draw = true;
            } else if (ev.code == KEY_NEXT_PAGE && cursor < pass.size()) {
              cursor++;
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
            long now_ms = now_mono_ms();
            if (now_ms - last_tap_ms > 180 && raw_x >= 0 && raw_y >= 0) {
              const std::vector<const char*>& cur_rows = symbols ? rows_sym : (shift ? rows_up : rows_low);
              int key_h = 74;
              int start_y = 430;
              int y4 = start_y + 3 * (key_h + 8);
              int y5 = y4 + key_h + 24;

              if (raw_y >= start_y && raw_y < y4) {
                int r = (raw_y - start_y) / (key_h + 8);
                if (r >= 0 && r < 3) {
                  const char* row_str = cur_rows[r];
                  int len = (int)strlen(row_str);
                  int kw = (SCR_W - 24) / len;
                  int x_off = (SCR_W - kw * len) / 2;
                  int c = (raw_x - x_off) / kw;
                  if (c >= 0 && c < len && pass.size() < 63) {
                    pass.insert(cursor, 1, row_str[c]);
                    cursor++;
                    if (shift && !symbols) shift = false;
                    need_draw = true;
                  }
                }
              } else if (raw_y >= y4 && raw_y < y4 + key_h) {
                if (raw_x < 168) {
                  if (!symbols) shift = !shift;
                  need_draw = true;
                } else if (raw_x < 306) {
                  symbols = !symbols;
                  need_draw = true;
                } else if (raw_x < 554) {
                  if (pass.size() < 63) {
                    pass.insert(cursor, 1, ' ');
                    cursor++;
                    need_draw = true;
                  }
                } else {
                  if (cursor > 0 && !pass.empty()) {
                    pass.erase(cursor - 1, 1);
                    cursor--;
                    need_draw = true;
                  }
                }
              } else if (raw_y >= y5 && raw_y <= y5 + 86) {
                if (raw_x >= 28 && raw_x <= 358) return false;
                if (raw_x >= 400 && raw_x <= 730) {
                  out_pass = pass;
                  return true;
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

// Возвращает: 1 = полный выход (выключить Wi-Fi), 2 = свернуть в фон (выключить Wi-Fi после сна книги)
static int run_active_server_screen(EpdScreen& epd, FontRenderer& font, const std::string& ssid, const std::string& ip, int keys_fd, int touch_fd) {
  std::string url = "http://" + ip + ":8080";

  epd.clear(COLOR_WHITE);
  font.draw_utf8_centered(&(*epd.back_buf.begin()), 20, 60, SCR_W - 40, "Wi-Fi подключен: " + ssid);
  font.draw_utf8_centered(&(*epd.back_buf.begin()), 20, 115, SCR_W - 40, "Откройте в браузере:");

  epd.draw_rect(60, 145, SCR_W - 120, 74, 2, COLOR_BLACK);
  font.draw_utf8_centered(&(*epd.back_buf.begin()), 60, 192, SCR_W - 120, url);

  draw_qr_code(epd, url, SCR_W / 2, 260, 12);

  font.draw_utf8_centered(&(*epd.back_buf.begin()), 20, 735, SCR_W - 40, "Порты 2323 (shell) и 2324 (push) активны");

  // Две кнопки внизу: [Свернуть (фон)] и [Выход (выкл. Wi-Fi)]
  epd.draw_rect(28, 820, 330, 100, 2, COLOR_BLACK);
  font.draw_utf8_centered(&(*epd.back_buf.begin()), 28, 880, 330, "Свернуть (фон)");

  epd.fill_rect(400, 820, 330, 100, COLOR_LIGHT);
  epd.draw_rect(400, 820, 330, 100, 3, COLOR_BLACK);
  font.draw_utf8_centered(&(*epd.back_buf.begin()), 400, 880, 330, "Выйти и выкл.");

  epd.flush(true);
  drain_input(keys_fd, touch_fd);

  int raw_x = -1, raw_y = -1;
  long last_tap_ms = now_mono_ms();

  while (true) {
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
    tv.tv_sec = 2;
    tv.tv_usec = 0;

    if (select(max_fd + 1, &fds, NULL, NULL, &tv) > 0) {
      if (keys_fd >= 0 && FD_ISSET(keys_fd, &fds)) {
        struct input_event ev;
        while (read(keys_fd, &ev, sizeof(ev)) == sizeof(ev)) {
          if (ev.type == EV_KEY && ev.value == 1 && ev.code == KEY_BACK_EXIT) return 1;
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
            long now_ms = now_mono_ms();
            if (now_ms - last_tap_ms > 250 && raw_x >= 0 && raw_y >= 0 && raw_y >= 820 && raw_y <= 920) {
              if (raw_x >= 28 && raw_x <= 358) return 2;
              if (raw_x >= 400 && raw_x <= 730) return 1;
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

static long now_wall_ms() {
  struct timespec ts;
  clock_gettime(CLOCK_REALTIME, &ts);
  return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

static void run_background_until_sleep(int bg_pid) {
  // Отпускаем экран и будим оболочку книги
  int r = system("killall -CONT system_manager gui_shell 2>/dev/null");
  (void)r;

  if (daemon(0, 0) != 0) {
    stop_network_services(bg_pid);
    wifi_power_off();
    return;
  }

  // Детектор ухода книги в сон: сравниваем приращение CLOCK_REALTIME и CLOCK_MONOTONIC
  // Во время глубокого сна i.MX508 CLOCK_MONOTONIC останавливается, а RTC (REALTIME) продолжает идти
  long prev_mono = now_mono_ms();
  long prev_wall = now_wall_ms();

  while (true) {
    sleep(3);
    long cur_mono = now_mono_ms();
    long cur_wall = now_wall_ms();
    long d_mono = cur_mono - prev_mono;
    long d_wall = cur_wall - prev_wall;

    // Если настенное время ушло вперед более чем на 8 секунд относительно монотонного — книга спала!
    if (d_wall - d_mono > 8000) {
      break;
    }
    // Также если Wi-Fi интерфейс потерял IP (например, выключен пользователем в настройках)
    if (wifi_get_current_ip().empty()) {
      break;
    }
    prev_mono = cur_mono;
    prev_wall = cur_wall;
  }

  stop_network_services(bg_pid);
  wifi_power_off();
  _exit(0);
}

static bool try_auto_connect_saved(EpdScreen& epd, FontRenderer& font, const std::vector<WifiNetwork>& nets, std::string& out_ssid, std::string& out_ip) {
  for (size_t i = 0; i < nets.size(); i++) {
    std::string saved_pass = wifi_load_saved_password(nets[i].ssid);
    if (!saved_pass.empty()) {
      epd.clear(COLOR_WHITE);
      font.draw_utf8_centered(&(*epd.back_buf.begin()), 20, SCR_H / 2, SCR_W - 40, "Автоподключение к " + nets[i].ssid + "...");
      epd.flush(false);

      std::string ip;
      if (wifi_connect(nets[i].ssid, saved_pass, nets[i].encrypted, ip)) {
        out_ssid = nets[i].ssid;
        out_ip = ip;
        return true;
      }
    }
  }
  return false;
}

int main() {
  // Если в фоне уже висел прошлый экземпляр .wifi_share — останавливаем его перед новым запуском
  FILE* pf = fopen("/tmp/wifi_share_bg.pid", "r");
  if (pf) {
    int old_pid = 0;
    if (fscanf(pf, "%d", &old_pid) == 1 && old_pid > 1) {
      kill(old_pid, SIGTERM);
      usleep(200000);
    }
    fclose(pf);
    unlink("/tmp/wifi_share_bg.pid");
  }

  EpdScreen epd;
  if (!epd.init()) return 1;

  FontRenderer font;
  if (!font.init(24)) return 1;

  int keys_fd = open("/dev/input/event0", O_RDONLY | O_NONBLOCK);
  int touch_fd = open("/dev/input/event1", O_RDONLY | O_NONBLOCK);
  if (keys_fd >= 0) ioctl(keys_fd, EVIOCGRAB, 1);
  if (touch_fd >= 0) ioctl(touch_fd, EVIOCGRAB, 1);

  epd.clear(COLOR_WHITE);
  font.draw_utf8_centered(&(*epd.back_buf.begin()), 20, SCR_H / 2, SCR_W - 40, "Включение Wi-Fi и поиск сетей...");
  epd.flush(true);

  wifi_power_on();
  std::vector<WifiNetwork> nets = wifi_scan_networks();

  std::string auto_ssid, auto_ip;
  if (try_auto_connect_saved(epd, font, nets, auto_ssid, auto_ip)) {
    int bg_pid = start_network_services();
    int mode = run_active_server_screen(epd, font, auto_ssid, auto_ip, keys_fd, touch_fd);
    if (keys_fd >= 0) {
      ioctl(keys_fd, EVIOCGRAB, 0);
      close(keys_fd);
    }
    if (touch_fd >= 0) {
      ioctl(touch_fd, EVIOCGRAB, 0);
      close(touch_fd);
    }
    if (mode == 2) {
      FILE* wf = fopen("/tmp/wifi_share_bg.pid", "w");
      if (wf) {
        fprintf(wf, "%d\n", (int)getpid());
        fclose(wf);
      }
      run_background_until_sleep(bg_pid);
      return 0;
    }
    stop_network_services(bg_pid);
    wifi_power_off();
    return 0;
  }

  const int TOP_Y = 110;
  const int ROW_H = 68;
  const int PER_PAGE = 11;
  int selected = 0;
  bool need_draw = true;
  int raw_x = -1, raw_y = -1;
  long last_tap_ms = 0;

  while (true) {
    if (need_draw) {
      epd.clear(COLOR_WHITE);
      font.draw_utf8(&(*epd.back_buf.begin()), 28, 48, "Доступные сети Wi-Fi");
      epd.fill_rect(20, 68, SCR_W - 40, 2, COLOR_BLACK);

      if (nets.empty()) {
        font.draw_utf8_centered(&(*epd.back_buf.begin()), 20, 420, SCR_W - 40, "Сети не найдены. Нажмите «Обновить».");
      } else {
        int page_idx = selected / PER_PAGE;
        int start_i = page_idx * PER_PAGE;
        for (int i = 0; i < PER_PAGE && start_i + i < (int)nets.size(); i++) {
          int idx = start_i + i;
          int y = TOP_Y + i * ROW_H;
          epd.draw_rect(24, y - 38, SCR_W - 48, ROW_H - 10, 1, COLOR_GRAY);
          bool has_saved = !wifi_load_saved_password(nets[idx].ssid).empty();
          std::string tag = !nets[idx].encrypted ? "[OPEN] " : (has_saved ? "[SAVED] " : "[WPA] ");
          std::string line = tag + nets[idx].ssid + "  (" + nets[idx].signal + ")";
          font.draw_utf8(&(*epd.back_buf.begin()), 38, y + 4, line, SCR_W - 38);
        }
      }

      epd.draw_rect(28, 895, 330, 86, 2, COLOR_BLACK);
      font.draw_utf8_centered(&(*epd.back_buf.begin()), 28, 947, 330, "Обновить список");

      epd.draw_rect(400, 895, 330, 86, 2, COLOR_BLACK);
      font.draw_utf8_centered(&(*epd.back_buf.begin()), 400, 947, 330, "Выход");

      epd.flush(true);
      drain_input(keys_fd, touch_fd);
      last_tap_ms = now_mono_ms();
      raw_x = -1;
      raw_y = -1;
      need_draw = false;
    }

    int chosen_idx = -1;
    bool do_rescan = false;
    bool do_exit = false;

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
              do_exit = true;
            else if (ev.code == KEY_NEXT_PAGE && !nets.empty()) {
              selected = (selected + PER_PAGE < (int)nets.size()) ? (selected + PER_PAGE) : 0;
              need_draw = true;
            } else if (ev.code == KEY_PREV_PAGE && !nets.empty()) {
              selected = (selected - PER_PAGE >= 0) ? (selected - PER_PAGE) : 0;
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
            long now_ms = now_mono_ms();
            if (now_ms - last_tap_ms > 220 && raw_x >= 0 && raw_y >= 0) {
              if (raw_y >= 895 && raw_y <= 981) {
                if (raw_x >= 28 && raw_x <= 358)
                  do_rescan = true;
                else if (raw_x >= 400 && raw_x <= 730)
                  do_exit = true;
              } else if (raw_y >= TOP_Y - 38 && raw_y < TOP_Y - 38 + PER_PAGE * ROW_H) {
                int row = (raw_y - (TOP_Y - 38)) / ROW_H;
                int page_idx = selected / PER_PAGE;
                int idx = page_idx * PER_PAGE + row;
                if (row >= 0 && row < PER_PAGE && idx < (int)nets.size()) {
                  chosen_idx = idx;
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

    if (do_exit) break;

    if (do_rescan) {
      epd.clear(COLOR_WHITE);
      font.draw_utf8_centered(&(*epd.back_buf.begin()), 20, SCR_H / 2, SCR_W - 40, "Поиск сетей Wi-Fi...");
      epd.flush(false);
      nets = wifi_scan_networks();
      if (try_auto_connect_saved(epd, font, nets, auto_ssid, auto_ip)) {
        int bg_pid = start_network_services();
        int mode = run_active_server_screen(epd, font, auto_ssid, auto_ip, keys_fd, touch_fd);
        if (keys_fd >= 0) {
          ioctl(keys_fd, EVIOCGRAB, 0);
          close(keys_fd);
        }
        if (touch_fd >= 0) {
          ioctl(touch_fd, EVIOCGRAB, 0);
          close(touch_fd);
        }
        if (mode == 2) {
          FILE* wf = fopen("/tmp/wifi_share_bg.pid", "w");
          if (wf) {
            fprintf(wf, "%d\n", (int)getpid());
            fclose(wf);
          }
          run_background_until_sleep(bg_pid);
          return 0;
        }
        stop_network_services(bg_pid);
        wifi_power_off();
        return 0;
      }
      selected = 0;
      need_draw = true;
      continue;
    }

    if (chosen_idx >= 0) {
      const WifiNetwork& net = nets[chosen_idx];
      std::string saved_pass = wifi_load_saved_password(net.ssid);
      std::string password = saved_pass;
      bool ok = true;
      bool tried_auto = false;

      if (net.encrypted && saved_pass.empty()) {
        ok = run_password_keyboard(epd, font, net.ssid, "", password, keys_fd, touch_fd);
      } else if (net.encrypted) {
        tried_auto = true;
      }

      if (ok) {
        epd.clear(COLOR_WHITE);
        font.draw_utf8_centered(&(*epd.back_buf.begin()), 20, SCR_H / 2, SCR_W - 40, "Подключение к " + net.ssid + "...");
        epd.flush(false);

        std::string ip;
        bool conn_ok = wifi_connect(net.ssid, password, net.encrypted, ip);
        if (!conn_ok && tried_auto) {
          if (run_password_keyboard(epd, font, net.ssid, saved_pass, password, keys_fd, touch_fd)) {
            epd.clear(COLOR_WHITE);
            font.draw_utf8_centered(&(*epd.back_buf.begin()), 20, SCR_H / 2, SCR_W - 40, "Подключение к " + net.ssid + "...");
            epd.flush(false);
            conn_ok = wifi_connect(net.ssid, password, net.encrypted, ip);
          }
        }
        if (conn_ok) {
          int bg_pid = start_network_services();
          int mode = run_active_server_screen(epd, font, net.ssid, ip, keys_fd, touch_fd);
          if (keys_fd >= 0) {
            ioctl(keys_fd, EVIOCGRAB, 0);
            close(keys_fd);
          }
          if (touch_fd >= 0) {
            ioctl(touch_fd, EVIOCGRAB, 0);
            close(touch_fd);
          }
          if (mode == 2) {
            FILE* wf = fopen("/tmp/wifi_share_bg.pid", "w");
            if (wf) {
              fprintf(wf, "%d\n", (int)getpid());
              fclose(wf);
            }
            run_background_until_sleep(bg_pid);
            return 0;
          }
          stop_network_services(bg_pid);
          wifi_power_off();
          return 0;
        } else {
          epd.clear(COLOR_WHITE);
          font.draw_utf8_centered(&(*epd.back_buf.begin()), 20, SCR_H / 2, SCR_W - 40, "Не удалось подключиться");
          epd.flush(false);
          sleep(2);
        }
      }
      need_draw = true;
    }
  }
  wifi_power_off();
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
