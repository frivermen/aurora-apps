#ifndef WIFI_QR_H
#define WIFI_QR_H

#include <string>

#include "epd.h"

// Рисует QR-код версии 3 (29x29 модулей) с белой тихой зоной по центру в заданной позиции
void draw_qr_code(EpdScreen& epd, const std::string& url, int center_x, int top_y, int module_px);

#endif
