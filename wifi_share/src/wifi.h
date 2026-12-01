#ifndef WIFI_CTRL_H
#define WIFI_CTRL_H

#include <string>
#include <vector>

struct WifiNetwork {
  std::string ssid;
  std::string signal;
  bool encrypted;
};

void wifi_power_on();
void wifi_power_off();
std::vector<WifiNetwork> wifi_scan_networks();
bool wifi_connect(const std::string& ssid, const std::string& password, bool encrypted, std::string& out_ip);
std::string wifi_get_current_ip();

std::string wifi_load_saved_password(const std::string& ssid);
void wifi_save_password(const std::string& ssid, const std::string& password);

#endif
