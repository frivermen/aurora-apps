#ifndef READER_POWER_H
#define READER_POWER_H

#include "epd.h"
#include "font.h"

struct SystemPowerConfig {
  long suspend_interval_ms;
  long shutdown_interval_ms;

  SystemPowerConfig() : suspend_interval_ms(0), shutdown_interval_ms(0) {}
};

void load_system_power_config(SystemPowerConfig& out_cfg);
void perform_native_sleep(EpdScreen& epd, FontRenderer& ui_font, int& keys_fd, int& touch_fd);

#endif
