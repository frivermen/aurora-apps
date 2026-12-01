#ifndef READER_UI_H
#define READER_UI_H

#include <string>
#include <vector>

#include "config.h"
#include "epd.h"
#include "fb2.h"
#include "font.h"

enum MenuAction {
  ACT_NONE = 0,
  ACT_RELOAD_BOOK,
  ACT_RELOAD_FONT_AND_BOOK,
  ACT_REPAGINATE_ONLY,
  ACT_SAVED_ONLY,
  ACT_GOTO_PAGE,
  ACT_RELOAD_STATUS_AND_BOOK
};

bool run_settings_menu(EpdScreen& epd, FontRenderer& ui_font, ReaderConfig& cfg, const std::vector<TocItem>& toc, int cur_page, int keys_fd, int touch_fd, MenuAction& out_action, int& out_target_page);

#endif
