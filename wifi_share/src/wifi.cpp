#include "wifi.h"

#include <arpa/inet.h>
#include <net/if.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

static const char* SAVED_WIFI_PATH = "/media/sd/progs/wifi_share/.wifi_saved.cfg";

static void write_sysfs(const char* path, const char* val) {
  FILE* f = fopen(path, "w");
  if (f) {
    fputs(val, f);
    fclose(f);
  }
}

std::string wifi_load_saved_password(const std::string& ssid) {
  FILE* f = fopen(SAVED_WIFI_PATH, "r");
  if (!f) return "";
  std::string line_s(512, 0);
  char* line = &(*line_s.begin());
  std::string res;
  while (fgets(line, 512, f)) {
    size_t l = strlen(line);
    while (l > 0 && (line[l - 1] == '\n' || line[l - 1] == '\r')) line[--l] = 0;
    std::string s = line;
    size_t eq = s.find('=');
    if (eq != std::string::npos && s.substr(0, eq) == ssid) {
      res = s.substr(eq + 1);
    }
  }
  fclose(f);
  return res;
}

void wifi_save_password(const std::string& ssid, const std::string& password) {
  if (ssid.empty()) return;
  std::vector<std::string> lines;
  FILE* f = fopen(SAVED_WIFI_PATH, "r");
  if (f) {
    std::string line_s(512, 0);
    char* line = &(*line_s.begin());
    while (fgets(line, 512, f)) {
      size_t l = strlen(line);
      while (l > 0 && (line[l - 1] == '\n' || line[l - 1] == '\r')) line[--l] = 0;
      std::string s = line;
      size_t eq = s.find('=');
      if (eq != std::string::npos && s.substr(0, eq) != ssid) {
        lines.push_back(s);
      }
    }
    fclose(f);
  }
  lines.push_back(ssid + "=" + password);

  FILE* wf = fopen(SAVED_WIFI_PATH, "w");
  if (wf) {
    for (size_t i = 0; i < lines.size(); i++) {
      fprintf(wf, "%s\n", lines[i].c_str());
    }
    fclose(wf);
  }
}

void wifi_power_on() {
  setenv("PATH", "/opt/onyx/arm/bin:/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin", 1);

  write_sysfs("/sys/class/regulator/regulator.8/ctl", "1");
  write_sysfs("/sys/class/regulator/regulator.15/ctl", "1");
  usleep(150000);

  write_sysfs("/sys/class/gpio/export", "24");
  write_sysfs("/sys/class/gpio/gpio24/direction", "out");
  write_sysfs("/sys/class/gpio/gpio24/value", "1");
  usleep(200000);

  int r1 = system("rescan_wifi_sdio_add.sh >/dev/null 2>&1");
  (void)r1;
  usleep(300000);

  int r2 = system("load_wifi_modules.sh >/dev/null 2>&1");
  int r3 = system("ifconfig wlan0 up >/dev/null 2>&1");
  (void)r2;
  (void)r3;

  for (int i = 0; i < 10; i++) {
    usleep(500000);
    if (system("iwlist wlan0 scanning >/dev/null 2>&1") == 0) {
      break;
    }
  }
}

void wifi_power_off() {
  setenv("PATH", "/opt/onyx/arm/bin:/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin", 1);

  int r1 = system("killall -9 udhcpc wpa_supplicant >/dev/null 2>&1");
  int r2 = system("ifconfig wlan0 down >/dev/null 2>&1");
  (void)r1;
  (void)r2;
  usleep(150000);

  int r3 = system("rescan_wifi_sdio_remove.sh >/dev/null 2>&1");
  (void)r3;
  usleep(200000);

  int r4 = system("unload_wifi_modules.sh >/dev/null 2>&1");
  (void)r4;

  write_sysfs("/sys/class/gpio/gpio24/value", "0");
  usleep(100000);
  write_sysfs("/sys/class/regulator/regulator.15/ctl", "0");
  write_sysfs("/sys/class/regulator/regulator.8/ctl", "0");
}

std::string wifi_get_current_ip() {
  int fd = socket(AF_INET, SOCK_DGRAM, 0);
  if (fd < 0) return "";
  struct ifreq ifr;
  memset(&ifr, 0, sizeof(ifr));
  strncpy(ifr.ifr_name, "wlan0", IFNAMSIZ - 1);
  std::string ip;
  if (ioctl(fd, SIOCGIFADDR, &ifr) == 0) {
    struct sockaddr_in sin;
    memcpy(&sin, &ifr.ifr_addr, sizeof(sin));
    ip = inet_ntoa(sin.sin_addr);
  }
  close(fd);
  return ip;
}

std::vector<WifiNetwork> wifi_scan_networks() {
  std::vector<WifiNetwork> list;

  int ru = system("ifconfig wlan0 up >/dev/null 2>&1");
  (void)ru;

  for (int attempt = 0; attempt < 3 && list.empty(); attempt++) {
    if (attempt > 0) sleep(1);
    FILE* fp = popen("iwlist wlan0 scanning 2>/dev/null", "r");
    if (!fp) continue;

    std::string line_buf(512, 0);
    char* line = &(*line_buf.begin());

    WifiNetwork cur;
    cur.encrypted = false;
    bool in_cell = false;

    while (fgets(line, 512, fp)) {
      std::string s = line;
      if (s.find("Cell ") != std::string::npos) {
        if (in_cell && !cur.ssid.empty()) {
          bool dup = false;
          for (size_t i = 0; i < list.size(); i++) {
            if (list[i].ssid == cur.ssid) {
              dup = true;
              break;
            }
          }
          if (!dup) list.push_back(cur);
        }
        cur = WifiNetwork();
        cur.encrypted = false;
        in_cell = true;
      } else if (in_cell) {
        size_t ep = s.find("ESSID:\"");
        if (ep != std::string::npos) {
          size_t start = ep + 7;
          size_t end = s.find('"', start);
          if (end != std::string::npos && end > start) {
            cur.ssid = s.substr(start, end - start);
          }
        }
        size_t qp = s.find("Quality=");
        if (qp != std::string::npos) {
          size_t end = s.find(' ', qp + 8);
          cur.signal = s.substr(qp + 8, (end != std::string::npos) ? (end - (qp + 8)) : 5);
        }
        if (s.find("Encryption key:on") != std::string::npos) {
          cur.encrypted = true;
        }
      }
    }
    if (in_cell && !cur.ssid.empty()) {
      bool dup = false;
      for (size_t i = 0; i < list.size(); i++) {
        if (list[i].ssid == cur.ssid) {
          dup = true;
          break;
        }
      }
      if (!dup) list.push_back(cur);
    }
    pclose(fp);
  }
  return list;
}

bool wifi_connect(const std::string& ssid, const std::string& password, bool encrypted, std::string& out_ip) {
  setenv("PATH", "/opt/onyx/arm/bin:/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin", 1);

  int r0 = system("killall -9 udhcpc wpa_supplicant >/dev/null 2>&1; rm -rf /var/run/wpa_supplicant");
  (void)r0;
  usleep(300000);

  FILE* f = fopen("/tmp/wifi_share_wpa.conf", "w");
  if (!f) return false;
  fprintf(f, "ctrl_interface=/var/run/wpa_supplicant\n");
  fprintf(f, "ap_scan=1\n");
  fprintf(f, "network={\n");
  fprintf(f, "    ssid=\"%s\"\n", ssid.c_str());
  fprintf(f, "    scan_ssid=1\n");
  if (encrypted && !password.empty()) {
    fprintf(f, "    psk=\"%s\"\n", password.c_str());
  } else {
    fprintf(f, "    key_mgmt=NONE\n");
  }
  fprintf(f, "}\n");
  fclose(f);

  int r1 = system("/usr/bin/wpa_supplicant -i wlan0 -D wext -c /tmp/wifi_share_wpa.conf >/tmp/wifi_conn.log 2>&1 &");
  (void)r1;

  bool associated = false;
  for (int i = 0; i < 24; i++) {
    usleep(500000);
    FILE* fp = popen("iwconfig wlan0 2>/dev/null", "r");
    if (fp) {
      std::string buf(512, 0);
      size_t rd = fread(&(*buf.begin()), 1, 511, fp);
      (void)rd;
      pclose(fp);
      if (buf.find("Access Point:") != std::string::npos &&
          buf.find("Not-Associated") == std::string::npos &&
          buf.find("00:00:00:00:00:00") == std::string::npos) {
        associated = true;
        break;
      }
    }
  }

  if (!associated) return false;

  int r2 = system("acquire_address.sh acquire >>/tmp/wifi_conn.log 2>&1 || udhcpc -R -n -q -t 8 -T 2 -p /var/run/udhcpc.wlan0.pid -i wlan0 >>/tmp/wifi_conn.log 2>&1");
  (void)r2;

  out_ip = wifi_get_current_ip();
  if (!out_ip.empty() && encrypted) {
    wifi_save_password(ssid, password);
  }
  return !out_ip.empty();
}
