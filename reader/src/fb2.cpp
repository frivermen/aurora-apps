#include "fb2.h"

#include <expat.h>
#include <zlib.h>

#include <cstdio>
#include <cstring>
#include <map>
#include <set>

#include <csetjmp>
extern "C" {
#include <jpeglib.h>
#define PNG_SKIP_SETJMP_CHECK
#include <png.h>
}
#include "epd.h"

struct RawImage {
  int w, h;
  std::vector<unsigned char> gray;
  RawImage() : w(0), h(0) {}
};

static std::vector<unsigned char> base64_decode(const std::string& b64) {
  static int lut[256];
  static bool init = false;
  if (!init) {
    for (int i = 0; i < 256; i++) lut[i] = -1;
    const char* chars = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    for (int i = 0; i < 64; i++) lut[(unsigned char)chars[i]] = i;
    init = true;
  }
  std::vector<unsigned char> out;
  out.reserve((b64.size() * 3) / 4);
  int val = 0, valb = -8;
  for (size_t i = 0; i < b64.size(); i++) {
    int d = lut[(unsigned char)b64[i]];
    if (d == -1) continue;
    val = (val << 6) + d;
    valb += 6;
    if (valb >= 0) {
      out.push_back((unsigned char)((val >> valb) & 0xFF));
      valb -= 8;
    }
  }
  return out;
}

static RawImage resize_gray_area(const unsigned char* src, int sw, int sh, int dw, int dh) {
  RawImage res;
  if (sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0) return res;
  res.w = dw; res.h = dh; res.gray.resize(dw * dh);
  if (sw == dw && sh == dh) { memcpy(&res.gray[0], src, dw * dh); return res; }
  for (int y = 0; y < dh; y++) {
    int sy0 = (y * sh) / dh, sy1 = ((y + 1) * sh) / dh;
    if (sy1 <= sy0) sy1 = sy0 + 1;
    if (sy1 > sh) sy1 = sh;
    for (int x = 0; x < dw; x++) {
      int sx0 = (x * sw) / dw, sx1 = ((x + 1) * sw) / dw;
      if (sx1 <= sx0) sx1 = sx0 + 1;
      if (sx1 > sw) sx1 = sw;
      int sum = 0, cnt = 0;
      for (int sy = sy0; sy < sy1; sy++) {
        const unsigned char* row = src + sy * sw;
        for (int sx = sx0; sx < sx1; sx++) { sum += row[sx]; cnt++; }
      }
      res.gray[y * dw + x] = (unsigned char)(cnt > 0 ? (sum / cnt) : 255);
    }
  }
  return res;
}

struct JpegErrMgr { struct jpeg_error_mgr pub; jmp_buf setjmp_buffer; };
static void jpeg_err_exit(j_common_ptr cinfo) { longjmp(((JpegErrMgr*)cinfo->err)->setjmp_buffer, 1); }

static bool decode_jpeg_gray(const std::vector<unsigned char>& buf, RawImage& out, int max_dim) {
  if (buf.size() < 4 || buf[0] != 0xFF || buf[1] != 0xD8) return false;
  struct jpeg_decompress_struct cinfo;
  JpegErrMgr jerr;
  cinfo.err = jpeg_std_error(&jerr.pub);
  jerr.pub.error_exit = jpeg_err_exit;
  if (setjmp(jerr.setjmp_buffer)) { jpeg_destroy_decompress(&cinfo); return false; }
  jpeg_create_decompress(&cinfo);
  jpeg_mem_src(&cinfo, (unsigned char*)&buf[0], (unsigned long)buf.size());
  if (jpeg_read_header(&cinfo, TRUE) != JPEG_HEADER_OK) { jpeg_destroy_decompress(&cinfo); return false; }
  if (cinfo.jpeg_color_space == JCS_CMYK || cinfo.jpeg_color_space == JCS_YCCK) {
    cinfo.out_color_space = JCS_CMYK;
  } else {
    cinfo.out_color_space = JCS_RGB;
  }
  jpeg_start_decompress(&cinfo);
  int w = (int)cinfo.output_width, h = (int)cinfo.output_height;
  int comps = cinfo.output_components;
  if (w <= 0 || h <= 0 || w > 8192 || h > 8192) { jpeg_destroy_decompress(&cinfo); return false; }
  std::vector<unsigned char> raw(w * h);
  std::vector<unsigned char> row_buf(w * comps);
  while ((int)cinfo.output_scanline < h) {
    int y = (int)cinfo.output_scanline;
    unsigned char* rp = &row_buf[0];
    jpeg_read_scanlines(&cinfo, &rp, 1);
    unsigned char* dst = &raw[y * w];
    if (comps == 3) {
      for (int x = 0; x < w; x++) {
        int r = rp[x * 3], g = rp[x * 3 + 1], b = rp[x * 3 + 2];
        dst[x] = (unsigned char)((77 * r + 150 * g + 29 * b) >> 8);
      }
    } else if (comps == 4) {
      for (int x = 0; x < w; x++) {
        // В Adobe CMYK JPEG каналы инвертированы (255 = 0% краски)
        int c = rp[x * 4], m = rp[x * 4 + 1], yk = rp[x * 4 + 2], k = rp[x * 4 + 3];
        int r = (c * k) / 255, g = (m * k) / 255, b = (yk * k) / 255;
        dst[x] = (unsigned char)((77 * r + 150 * g + 29 * b) >> 8);
      }
    } else {
      for (int x = 0; x < w; x++) dst[x] = rp[x * comps];
    }
  }
  jpeg_finish_decompress(&cinfo);
  jpeg_destroy_decompress(&cinfo);
  if (w > max_dim || h > max_dim) {
    int nw = w, nh = h;
    if (nw > max_dim) { nh = (nh * max_dim) / nw; nw = max_dim; }
    if (nh > max_dim) { nw = (nw * max_dim) / nh; nh = max_dim; }
    out = resize_gray_area(&raw[0], w, h, nw, nh);
  } else { out.w = w; out.h = h; out.gray.swap(raw); }
  return true;
}
struct PngMemReader { const unsigned char* data; size_t size; size_t offset; };
static void png_read_mem_cb(png_structp png_ptr, png_bytep out_bytes, png_size_t count) {
  PngMemReader* r = (PngMemReader*)png_get_io_ptr(png_ptr);
  if (r->offset + count <= r->size) { memcpy(out_bytes, r->data + r->offset, count); r->offset += count; }
}

static bool decode_png_gray(const std::vector<unsigned char>& buf, RawImage& out, int max_dim) {
  if (buf.size() < 8 || png_sig_cmp((png_bytep)&buf[0], 0, 8) != 0) return false;
  png_structp png_ptr = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
  if (!png_ptr) return false;
  png_infop info_ptr = png_create_info_struct(png_ptr);
  if (!info_ptr) { png_destroy_read_struct(&png_ptr, NULL, NULL); return false; }
  if (setjmp(png_jmpbuf(png_ptr))) { png_destroy_read_struct(&png_ptr, &info_ptr, NULL); return false; }
  PngMemReader reader = { &buf[0], buf.size(), 0 };
  png_set_read_fn(png_ptr, &reader, png_read_mem_cb);
  png_read_info(png_ptr, info_ptr);
  png_uint_32 w = 0, h = 0; int bit_depth = 0, color_type = 0;
  png_get_IHDR(png_ptr, info_ptr, &w, &h, &bit_depth, &color_type, NULL, NULL, NULL);
  if (w == 0 || h == 0 || w > 8192 || h > 8192) { png_destroy_read_struct(&png_ptr, &info_ptr, NULL); return false; }
  if (bit_depth == 16) png_set_strip_16(png_ptr);
  if (color_type == PNG_COLOR_TYPE_PALETTE) png_set_palette_to_rgb(png_ptr);
  if (color_type == PNG_COLOR_TYPE_GRAY && bit_depth < 8) png_set_expand_gray_1_2_4_to_8(png_ptr);
  if (png_get_valid(png_ptr, info_ptr, PNG_INFO_tRNS)) png_set_tRNS_to_alpha(png_ptr);
  png_color_16 white_bg = { 0, 255, 255, 255, 255 };
  png_set_background(png_ptr, &white_bg, PNG_BACKGROUND_GAMMA_SCREEN, 0, 1.0);
  if (color_type == PNG_COLOR_TYPE_RGB || color_type == PNG_COLOR_TYPE_RGB_ALPHA || color_type == PNG_COLOR_TYPE_PALETTE) {
    png_set_rgb_to_gray(png_ptr, 1, -1, -1);
  }
  png_read_update_info(png_ptr, info_ptr);
  std::vector<unsigned char> raw(w * h);
  std::vector<png_bytep> rows(h);
  for (png_uint_32 y = 0; y < h; y++) rows[y] = &raw[y * w];
  png_read_image(png_ptr, &rows[0]);
  png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
  int iw = (int)w, ih = (int)h;
  if (iw > max_dim || ih > max_dim) {
    int nw = iw, nh = ih;
    if (nw > max_dim) { nh = (nh * max_dim) / nw; nw = max_dim; }
    if (nh > max_dim) { nw = (nw * max_dim) / nh; nh = max_dim; }
    out = resize_gray_area(&raw[0], iw, ih, nw, nh);
  } else { out.w = iw; out.h = ih; out.gray.swap(raw); }
  return true;
}
typedef std::vector<unsigned char> ByteVec;
typedef std::vector<PositionedWord> WordPosVec;

struct StyledSpan {
  std::string text;
  FontStyle style;
  std::string note_ref;
};

struct ParagraphItem {
  bool is_empty;
  bool is_title;
  int toc_index;
  std::string image_id;
  std::vector<StyledSpan> spans;
  ParagraphItem() : is_empty(false), is_title(false), toc_index(-1) {}
};

struct FB2ParseContext {
  bool in_body;
  bool in_notes_body;
  bool in_p;
  bool in_title;
  bool skip_binary;
  bool in_coverpage;
  std::string cur_bin_id;
  std::string cur_bin_b64;
  std::map<std::string, RawImage> images;
  int italic_depth;
  int bold_depth;
  std::string cur_a_href;
  std::string cur_note_id;
  std::string cur_note_text;
  ParagraphItem cur_para;
  std::vector<ParagraphItem> paragraphs;
  std::vector<TocItem> toc_titles;
  std::vector<TocItem> toc_subtitles;
  std::map<std::string, std::string> notes;

  FB2ParseContext()
      : in_body(false), in_notes_body(false), in_p(false), in_title(false), skip_binary(false), in_coverpage(false), italic_depth(0), bold_depth(0) {}
};

static FontStyle current_style(const FB2ParseContext* ctx) {
  if (ctx->in_title || ctx->bold_depth > 0) return STYLE_BOLD;
  if (ctx->italic_depth > 0) return STYLE_ITALIC;
  return STYLE_REGULAR;
}

static const char* find_attr(const char** atts, const char* key_suffix) {
  if (!atts) return NULL;
  size_t slen = strlen(key_suffix);
  for (int i = 0; atts[i] && atts[i + 1]; i += 2) {
    const char* k = atts[i];
    size_t klen = strlen(k);
    if (strcmp(k, key_suffix) == 0) return atts[i + 1];
    if (klen > slen && k[klen - slen - 1] == ':' && strcmp(k + klen - slen, key_suffix) == 0) {
      return atts[i + 1];
    }
  }
  return NULL;
}

static void XMLCALL on_start(void* data, const char* name, const char** atts) {
  FB2ParseContext* ctx = (FB2ParseContext*)data;
  if (strcmp(name, "binary") == 0) {
    ctx->skip_binary = true;
    const char* id = find_attr(atts, "id");
    ctx->cur_bin_id = id ? id : "";
    ctx->cur_bin_b64.clear();
  } else if (strcmp(name, "coverpage") == 0) {
    ctx->in_coverpage = true;
  } else if ((ctx->in_body || ctx->in_coverpage) && !ctx->skip_binary && strcmp(name, "image") == 0) {
    const char* href = find_attr(atts, "href");
    if (href && href[0] == '#' && href[1] != '\0') {
      if (ctx->in_p && !ctx->cur_para.spans.empty()) { ctx->paragraphs.push_back(ctx->cur_para); ctx->cur_para.spans.clear(); }
      ParagraphItem img_p; img_p.image_id = href + 1; ctx->paragraphs.push_back(img_p);
    }
  } else if (strcmp(name, "body") == 0) {
    const char* bname = find_attr(atts, "name");
    if (bname && (strcmp(bname, "notes") == 0 || strcmp(bname, "footnotes") == 0)) {
      ctx->in_notes_body = true;
      ctx->in_body = false;
    } else {
      ctx->in_body = true;
      ctx->in_notes_body = false;
    }
  } else if (ctx->in_notes_body && !ctx->skip_binary) {
    if (strcmp(name, "section") == 0) {
      const char* id = find_attr(atts, "id");
      if (id && *id) {
        ctx->cur_note_id = id;
        ctx->cur_note_text.clear();
      }
    } else if (strcmp(name, "p") == 0 || strcmp(name, "v") == 0 || strcmp(name, "subtitle") == 0 || strcmp(name, "title") == 0) {
      ctx->in_p = true;
      if (!ctx->cur_note_text.empty() && ctx->cur_note_text[ctx->cur_note_text.size() - 1] != ' ') {
        ctx->cur_note_text.push_back(' ');
      }
    }
  } else if (ctx->in_body && !ctx->skip_binary) {
    if (strcmp(name, "p") == 0 || strcmp(name, "v") == 0 || strcmp(name, "subtitle") == 0) {
      ctx->in_p = true;
      ctx->cur_para.is_empty = false;
      ctx->cur_para.is_title = (strcmp(name, "subtitle") == 0);
      ctx->cur_para.spans.clear();
    } else if (strcmp(name, "title") == 0) {
      ctx->in_title = true;
      ctx->cur_para.is_empty = false;
      ctx->cur_para.is_title = true;
      ctx->cur_para.spans.clear();
    } else if (strcmp(name, "a") == 0) {
      const char* href = find_attr(atts, "href");
      if (href && href[0] == '#' && href[1] != '\0') {
        ctx->cur_a_href = href + 1;
      }
    } else if (strcmp(name, "emphasis") == 0 || strcmp(name, "i") == 0) {
      ctx->italic_depth++;
    } else if (strcmp(name, "strong") == 0 || strcmp(name, "b") == 0) {
      ctx->bold_depth++;
    } else if (strcmp(name, "empty-line") == 0) {
      ParagraphItem emp;
      emp.is_empty = true;
      emp.is_title = false;
      ctx->paragraphs.push_back(emp);
    }
  }
}

static std::string extract_para_text(const ParagraphItem& p) {
  std::string full_t;
  for (size_t i = 0; i < p.spans.size(); i++) {
    if (!full_t.empty() && !p.spans[i].text.empty() && full_t[full_t.size() - 1] != ' ' && p.spans[i].text.at(0) != ' ') {
      full_t.push_back(' ');
    }
    full_t += p.spans[i].text;
  }
  while (!full_t.empty() && full_t.at(0) == ' ') full_t.erase(0, 1);
  while (!full_t.empty() && full_t.at(full_t.size() - 1) == ' ') full_t.erase(full_t.size() - 1, 1);
  return full_t;
}

static void XMLCALL on_end(void* data, const char* name) {
  FB2ParseContext* ctx = (FB2ParseContext*)data;
  if (strcmp(name, "binary") == 0) {
    if (!ctx->cur_bin_id.empty() && !ctx->cur_bin_b64.empty()) {
      std::vector<unsigned char> raw_bytes = base64_decode(ctx->cur_bin_b64);
      RawImage img;
      bool ok = decode_jpeg_gray(raw_bytes, img, 1024) || decode_png_gray(raw_bytes, img, 1024); if (ok) ctx->images[ctx->cur_bin_id] = img;
    }
    ctx->cur_bin_id.clear(); ctx->cur_bin_b64.clear(); ctx->skip_binary = false;
  } else if (strcmp(name, "coverpage") == 0) {
    ctx->in_coverpage = false;
  } else if (strcmp(name, "body") == 0) {
    ctx->in_body = false;
    ctx->in_notes_body = false;
  } else if (ctx->in_notes_body && !ctx->skip_binary) {
    if (strcmp(name, "section") == 0) {
      if (!ctx->cur_note_id.empty()) {
        while (!ctx->cur_note_text.empty() && ctx->cur_note_text.at(0) == ' ') ctx->cur_note_text.erase(0, 1);
        while (!ctx->cur_note_text.empty() && ctx->cur_note_text.at(ctx->cur_note_text.size() - 1) == ' ') ctx->cur_note_text.erase(ctx->cur_note_text.size() - 1, 1);
        if (!ctx->cur_note_text.empty()) {
          ctx->notes[ctx->cur_note_id] = ctx->cur_note_text;
        }
        ctx->cur_note_id.clear();
        ctx->cur_note_text.clear();
      }
    } else if (strcmp(name, "p") == 0 || strcmp(name, "v") == 0 || strcmp(name, "subtitle") == 0 || strcmp(name, "title") == 0) {
      ctx->in_p = false;
    }
  } else if (ctx->in_body && !ctx->skip_binary) {
    if (strcmp(name, "a") == 0) {
      ctx->cur_a_href.clear();
    } else if (strcmp(name, "p") == 0 || strcmp(name, "v") == 0 || strcmp(name, "subtitle") == 0) {
      if (!ctx->cur_para.spans.empty()) {
        if (strcmp(name, "subtitle") == 0) {
          std::string st = extract_para_text(ctx->cur_para);
          if (!st.empty()) {
            TocItem ti;
            ti.title = st;
            ti.page = 0;
            ctx->toc_subtitles.push_back(ti);
            ctx->cur_para.toc_index = -2 - ((int)ctx->toc_subtitles.size() - 1);
          }
        }
        ctx->paragraphs.push_back(ctx->cur_para);
      }
      ctx->in_p = false;
      ctx->cur_para.toc_index = -1;
      ctx->cur_para.spans.clear();
    } else if (strcmp(name, "title") == 0) {
      if (!ctx->cur_para.spans.empty()) {
        std::string full_t = extract_para_text(ctx->cur_para);
        if (!full_t.empty()) {
          TocItem ti;
          ti.title = full_t;
          ti.page = 0;
          ctx->toc_titles.push_back(ti);
          ctx->cur_para.toc_index = (int)ctx->toc_titles.size() - 1;
        }
        ParagraphItem emp;
        emp.is_empty = true;
        emp.is_title = false;
        ctx->paragraphs.push_back(ctx->cur_para);
        ctx->paragraphs.push_back(emp);
      }
      ctx->in_title = false;
      ctx->cur_para.toc_index = -1;
      ctx->cur_para.spans.clear();
    } else if (strcmp(name, "emphasis") == 0 || strcmp(name, "i") == 0) {
      if (ctx->italic_depth > 0) ctx->italic_depth--;
    } else if (strcmp(name, "strong") == 0 || strcmp(name, "b") == 0) {
      if (ctx->bold_depth > 0) ctx->bold_depth--;
    }
  }
}

static void XMLCALL on_text(void* data, const XML_Char* s, int len) {
  FB2ParseContext* ctx = (FB2ParseContext*)data;
  if (ctx->skip_binary) {
    if (len > 0 && !ctx->cur_bin_id.empty()) ctx->cur_bin_b64.append(s, len);
    return;
  }
  if (ctx->in_notes_body && !ctx->skip_binary && ctx->in_p && !ctx->cur_note_id.empty()) {
    for (int i = 0; i < len; i++) {
      char c = s[i];
      if (c == '\r' || c == '\n' || c == '\t') c = ' ';
      if (c == ' ' && !ctx->cur_note_text.empty() && ctx->cur_note_text[ctx->cur_note_text.size() - 1] == ' ') continue;
      ctx->cur_note_text.push_back(c);
    }
    return;
  }
  if (ctx->in_body && !ctx->skip_binary && (ctx->in_p || ctx->in_title)) {
    FontStyle st = current_style(ctx);
    if (ctx->cur_para.spans.empty() ||
        ctx->cur_para.spans.back().style != st ||
        ctx->cur_para.spans.back().note_ref != ctx->cur_a_href) {
      StyledSpan sp;
      sp.style = st;
      sp.note_ref = ctx->cur_a_href;
      ctx->cur_para.spans.push_back(sp);
    }
    std::string& dst = ctx->cur_para.spans.back().text;
    for (int i = 0; i < len; i++) {
      char c = s[i];
      if (c == '\r' || c == '\n' || c == '\t') c = ' ';
      if (c == ' ' && !dst.empty() && dst[dst.size() - 1] == ' ') continue;
      dst.push_back(c);
    }
  }
}

static std::vector<unsigned int> utf8_to_cp(const std::string& s) {
  std::vector<unsigned int> out;
  out.reserve(s.size());
  const char* p = s.c_str();
  while (*p) {
    unsigned char c = (unsigned char)*p++;
    unsigned int cp = 0;
    if (c < 0x80)
      cp = c;
    else if ((c & 0xE0) == 0xC0 && *p) {
      cp = ((c & 0x1F) << 6) | ((unsigned char)(*p++) & 0x3F);
    } else if ((c & 0xF0) == 0xE0 && p[0] && p[1]) {
      cp = ((c & 0x0F) << 12) | (((unsigned char)p[0] & 0x3F) << 6) | ((unsigned char)p[1] & 0x3F);
      p += 2;
    } else if ((c & 0xF8) == 0xF0 && p[0] && p[1] && p[2]) {
      cp = ((c & 0x07) << 18) | (((unsigned char)p[0] & 0x3F) << 12) | (((unsigned char)p[1] & 0x3F) << 6) | ((unsigned char)p[2] & 0x3F);
      p += 3;
    }
    if (cp > 0) out.push_back(cp);
  }
  return out;
}
// === Переносы слов по слогам (русский и английский) ===
static bool is_vowel_cp(unsigned int c) {
  // Русские гласные
  if (c == 0x0430 || c == 0x0410 ||             // а А
      c == 0x0435 || c == 0x0415 ||             // е Е
      c == 0x0451 || c == 0x0401 ||             // ё Ё
      c == 0x0438 || c == 0x0418 ||             // и И
      c == 0x043E || c == 0x041E ||             // о О
      c == 0x0443 || c == 0x0423 ||             // у У
      c == 0x044B || c == 0x042B ||             // ы Ы
      c == 0x044D || c == 0x042D ||             // э Э
      c == 0x044E || c == 0x042E ||             // ю Ю
      c == 0x044F || c == 0x042F) return true;  // я Я
  // Латинские гласные
  if (c == 'a' || c == 'A' || c == 'e' || c == 'E' || c == 'i' || c == 'I' ||
      c == 'o' || c == 'O' || c == 'u' || c == 'U' || c == 'y' || c == 'Y') return true;
  return false;
}
static bool is_letter_cp(unsigned int c) {
  if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) return true;
  if ((c >= 0x0410 && c <= 0x044F) || c == 0x0401 || c == 0x0451) return true;
  return false;
}
static bool is_sign_or_j_cp(unsigned int c) {
  // ь Ь ъ Ъ й Й
  return (c == 0x044C || c == 0x042C || c == 0x044A || c == 0x042A || c == 0x0439 || c == 0x0419);
}
static std::vector<size_t> find_hyphen_breaks(const std::vector<unsigned int>& cps) {
  std::vector<size_t> breaks;
  // Находим границы буквенной части слова (игнорируя кавычки/знаки препинания по краям)
  size_t start = 0;
  while (start < cps.size() && !is_letter_cp(cps[start])) start++;
  size_t end = cps.size();
  while (end > start && !is_letter_cp(cps[end - 1])) end--;
  if (end - start < 4) return breaks;
  // Проверяем, есть ли гласная до i и гласная после i
  for (size_t i = start + 2; i + 2 <= end; i++) {
    // Не отрываем ь, ъ, й от предыдущей буквы
    if (is_sign_or_j_cp(cps[i])) continue;
    // Если перед i стоит дефис, не дублируем
    if (cps[i - 1] == '-') continue;
    bool has_vowel_left = false;
    for (size_t l = start; l < i; l++) {
      if (is_vowel_cp(cps[l])) {
        has_vowel_left = true;
        break;
      }
    }
    bool has_vowel_right = false;
    for (size_t r = i; r < end; r++) {
      if (is_vowel_cp(cps[r])) {
        has_vowel_right = true;
        break;
      }
    }
    if (!has_vowel_left || !has_vowel_right) continue;
    // Между двумя гласными подряд обычно не переносим, если это не префикс, но разрешаем перенос после гласной перед согласной или между двумя согласными
    bool prev_v = is_vowel_cp(cps[i - 1]);
    bool cur_v = is_vowel_cp(cps[i]);
    if (prev_v && cur_v) continue;
    // Если перед i две согласные подряд, а перед ними гласная (например "сест-ра"), можно переносить между согласными
    if (!prev_v && !cur_v) {
      breaks.push_back(i);
    } else if (prev_v && !cur_v) {
      // Перенос после гласной перед одиночной согласной (например "мо-ло-ко")
      if (i + 1 < end && (is_vowel_cp(cps[i + 1]) || is_sign_or_j_cp(cps[i + 1]))) {
        breaks.push_back(i);
      }
    }
  }
  return breaks;
}
static unsigned short rd_u16(const unsigned char* b) {
  return (unsigned short)((unsigned int)b[0] | ((unsigned int)b[1] << 8));
}
static unsigned int rd_u32(const unsigned char* b) {
  return (unsigned int)b[0] | ((unsigned int)b[1] << 8) | ((unsigned int)b[2] << 16) | ((unsigned int)b[3] << 24);
}

static bool feed_zip_to_expat(FILE* f, XML_Parser parser) {
  fseek(f, 0, SEEK_END);
  long file_sz = ftell(f);
  if (file_sz < 22) return false;

  long scan_len = (file_sz < 66000) ? file_sz : 66000;
  fseek(f, file_sz - scan_len, SEEK_SET);
  ByteVec tail((size_t)scan_len);
  if (fread(&tail[0], 1, tail.size(), f) != tail.size()) return false;

  long eocd_pos = -1;
  for (long i = scan_len - 22; i >= 0; i--) {
    if (tail[(size_t)i] == 0x50 && tail[(size_t)i + 1] == 0x4b &&
        tail[(size_t)i + 2] == 0x05 && tail[(size_t)i + 3] == 0x06) {
      eocd_pos = i;
      break;
    }
  }
  if (eocd_pos < 0) return false;

  unsigned short total_entries = rd_u16(&tail[(size_t)eocd_pos + 10]);
  unsigned int cd_offset = rd_u32(&tail[(size_t)eocd_pos + 16]);

  fseek(f, (long)cd_offset, SEEK_SET);
  long chosen_lfh_off = -1;
  unsigned short chosen_method = 0;
  unsigned int chosen_comp_sz = 0;

  unsigned char cdh[46];
  for (unsigned short idx = 0; idx < total_entries; idx++) {
    if (fread(cdh, 1, 46, f) != 46) break;
    if (rd_u32(cdh) != 0x02014b50) break;

    unsigned short method = rd_u16(cdh + 10);
    unsigned int comp_sz = rd_u32(cdh + 20);
    unsigned int uncomp_sz = rd_u32(cdh + 24);
    unsigned short fn_len = rd_u16(cdh + 28);
    unsigned short ex_len = rd_u16(cdh + 30);
    unsigned short cm_len = rd_u16(cdh + 32);
    unsigned int lfh_off = rd_u32(cdh + 42);

    std::string fname(fn_len, 0);
    if (fn_len > 0 && fread(&fname[0], 1, fn_len, f) != fn_len) break;
    fseek(f, ex_len + cm_len, SEEK_CUR);

    if (uncomp_sz == 0 && comp_sz == 0) continue;
    bool is_fb2 = (fname.size() >= 4 &&
                   (fname.substr(fname.size() - 4) == ".fb2" || fname.substr(fname.size() - 4) == ".FB2"));

    if (chosen_lfh_off < 0 || is_fb2) {
      chosen_lfh_off = (long)lfh_off;
      chosen_method = method;
      chosen_comp_sz = comp_sz;
      if (is_fb2) break;
    }
  }

  if (chosen_lfh_off < 0) return false;

  fseek(f, chosen_lfh_off, SEEK_SET);
  unsigned char lfh[30];
  if (fread(lfh, 1, 30, f) != 30) return false;
  if (rd_u32(lfh) != 0x04034b50) return false;
  unsigned short lfn_len = rd_u16(lfh + 26);
  unsigned short lex_len = rd_u16(lfh + 28);
  fseek(f, lfn_len + lex_len, SEEK_CUR);

  ByteVec in_buf(32768);
  if (chosen_method == 0) {
    unsigned int rem = chosen_comp_sz;
    while (rem > 0) {
      size_t to_rd = (rem < in_buf.size()) ? (size_t)rem : in_buf.size();
      size_t n = fread(&in_buf[0], 1, to_rd, f);
      if (n == 0) return false;
      rem -= (unsigned int)n;
      bool done = (rem == 0);
      if (XML_Parse(parser, reinterpret_cast<const char*>(&in_buf[0]), (int)n, done ? 1 : 0) == XML_STATUS_ERROR) {
        return false;
      }
    }
    return true;
  } else if (chosen_method == 8) {
    z_stream strm;
    memset(&strm, 0, sizeof(strm));
    if (inflateInit2(&strm, -MAX_WBITS) != Z_OK) return false;

    std::string out_buf(65536, 0);
    unsigned int rem = chosen_comp_sz;
    bool stream_end = false;

    while (!stream_end) {
      if (strm.avail_in == 0 && rem > 0) {
        size_t to_rd = (rem < in_buf.size()) ? (size_t)rem : in_buf.size();
        size_t n = fread(&in_buf[0], 1, to_rd, f);
        if (n == 0) {
          inflateEnd(&strm);
          return false;
        }
        rem -= (unsigned int)n;
        strm.next_in = &in_buf[0];
        strm.avail_in = (uInt)n;
      }

      strm.next_out = reinterpret_cast<Bytef*>(&out_buf[0]);
      strm.avail_out = (uInt)out_buf.size();

      int ret = inflate(&strm, Z_NO_FLUSH);
      if (ret != Z_OK && ret != Z_STREAM_END) {
        inflateEnd(&strm);
        return false;
      }
      stream_end = (ret == Z_STREAM_END) || (rem == 0 && strm.avail_in == 0 && strm.avail_out > 0);
      int have = (int)(out_buf.size() - strm.avail_out);
      if (have > 0 || stream_end) {
        if (XML_Parse(parser, &out_buf[0], have, stream_end ? 1 : 0) == XML_STATUS_ERROR) {
          inflateEnd(&strm);
          return false;
        }
      }
    }
    inflateEnd(&strm);
    return true;
  }
  return false;
}

struct WordToken {
  std::vector<unsigned int> cps;
  int w;
  FontStyle style;
  std::string note_ref;
  WordToken() : w(0), style(STYLE_REGULAR) {}
};

static int measure_cps(FontRenderer& font, const std::vector<unsigned int>& cps, FontStyle st) {
  int w = 0;
  for (size_t i = 0; i < cps.size(); i++) {
    const GlyphInfo* g = font.get_glyph(cps[i], st);
    w += g ? g->advance : 10;
  }
  return w;
}

// Верстает сноски текущей страницы и возвращает общую высоту блока сносок (включая отступ и линию)
static int build_footnotes_block(
    const std::vector<std::string>& note_texts,
    FontRenderer& fn_font,
    int fn_font_size,
    int margin_l,
    int max_w,
    int bottom_y,
    std::vector<PositionedWord>& out_fn_words,
    int& out_sep_y) {
  out_fn_words.clear();
  out_sep_y = 0;
  if (note_texts.empty()) return 0;

  int fn_line_h = fn_font_size + 5;
  int fn_asc = (fn_font_size * 85) / 100;
  const GlyphInfo* sp = fn_font.get_glyph(' ', STYLE_REGULAR);
  int space_w = sp ? sp->advance : 6;

  std::vector<std::vector<WordToken> > lines;

  for (size_t ni = 0; ni < note_texts.size(); ni++) {
    std::vector<unsigned int> cps = utf8_to_cp(note_texts[ni]);
    std::vector<WordToken> tokens;
    WordToken cur;
    for (size_t j = 0; j < cps.size(); j++) {
      if (cps[j] == ' ') {
        if (!cur.cps.empty()) {
          tokens.push_back(cur);
          cur = WordToken();
        }
      } else {
        const GlyphInfo* g = fn_font.get_glyph(cps[j], STYLE_REGULAR);
        cur.cps.push_back(cps[j]);
        cur.w += g ? g->advance : 8;
      }
    }
    if (!cur.cps.empty()) tokens.push_back(cur);

    size_t wi = 0;
    while (wi < tokens.size()) {
      int line_w = 0;
      size_t end_wi = wi;
      while (end_wi < tokens.size()) {
        int add = tokens[end_wi].w + (end_wi > wi ? space_w : 0);
        if (line_w + add > max_w && end_wi > wi) break;
        line_w += add;
        end_wi++;
      }
      std::vector<WordToken> line_toks;
      for (size_t k = wi; k < end_wi; k++) line_toks.push_back(tokens[k]);
      lines.push_back(line_toks);
      wi = end_wi;
    }
  }

  if (lines.empty()) return 0;

  int pad_top = 12;
  int total_h = pad_top + (int)lines.size() * fn_line_h;
  out_sep_y = bottom_y - total_h + 4;
  int start_y = out_sep_y + 8 + fn_asc;

  for (size_t li = 0; li < lines.size(); li++) {
    int cur_x = margin_l;
    int cur_y = start_y + (int)li * fn_line_h;
    for (size_t k = 0; k < lines[li].size(); k++) {
      PositionedWord pw;
      pw.x = cur_x;
      pw.y = cur_y;
      pw.style = STYLE_REGULAR;
      pw.glyphs = lines[li][k].cps;
      out_fn_words.push_back(pw);
      cur_x += lines[li][k].w + space_w;
    }
  }
  return total_h;
}

std::vector<PageData> paginate_fb2(const std::string& path, FontRenderer& font, FontRenderer& footnote_font, const ReaderConfig& cfg, int scr_w, int scr_h, std::vector<TocItem>& out_toc) {
  out_toc.clear();
  std::vector<PageData> pages;
  FILE* f = fopen(path.c_str(), "rb");
  if (!f) return pages;

  FB2ParseContext ctx;
  XML_Parser parser = XML_ParserCreate(NULL);
  XML_SetUserData(parser, &ctx);
  XML_SetElementHandler(parser, on_start, on_end);
  XML_SetCharacterDataHandler(parser, on_text);

  std::vector<unsigned char> magic_v(4, 0);
  unsigned char* magic = &(*magic_v.begin());
  size_t mread = fread(magic, 1, 4, f);
  fseek(f, 0, SEEK_SET);

  if (mread == 4 && (*magic) == 0x50 && (*(magic + 1)) == 0x4b && (*(magic + 2)) == 0x03 && (*(magic + 3)) == 0x04) {
    if (!feed_zip_to_expat(f, parser)) {
      XML_ParserFree(parser);
      fclose(f);
      return pages;
    }
  } else {
    std::vector<char> buf(32768);
    bool done = false;
    while (!done) {
      size_t n = fread(&(*buf.begin()), 1, buf.size(), f);
      done = (n < buf.size());
      if (XML_Parse(parser, &(*buf.begin()), (int)n, done) == XML_STATUS_ERROR) {
        XML_ParserFree(parser);
        fclose(f);
        return pages;
      }
    }
  }
  XML_ParserFree(parser);
  fclose(f);

  const int ASCENDER = (cfg.font_size * 85) / 100;
  const int STATUS_H = cfg.status_margin * 2 + cfg.status_font_size + 2;
  const int MARGIN_L = cfg.margin_left;
  const int MARGIN_R = cfg.margin_right;
  const int MARGIN_T = STATUS_H + cfg.margin_top + ASCENDER;
  const int MARGIN_B = cfg.margin_bottom;
  const int LINE_H = (cfg.font_size * cfg.line_spacing_pct + 50) / 100;
  const int INDENT = cfg.font_size;
  const int MAX_W = scr_w - MARGIN_L - MARGIN_R;
  if (MAX_W < 100) return pages;

  const GlyphInfo* sp = font.get_glyph(' ', STYLE_REGULAR);
  int space_w = sp ? sp->advance : 8;

  PageData cur_page;
  int cur_y = MARGIN_T;
  std::vector<std::string> page_notes;
  std::set<std::string> page_note_ids;
  int cur_fn_height = 0;

  for (size_t pi = 0; pi < ctx.paragraphs.size(); pi++) {
    const ParagraphItem& para = ctx.paragraphs[pi];
    if (para.is_empty) {
      cur_y += LINE_H / 2;
      if (cur_y > scr_h - MARGIN_B - cur_fn_height) {
        build_footnotes_block(page_notes, footnote_font, cfg.footnote_font_size, MARGIN_L, MAX_W, scr_h - MARGIN_B, cur_page.footnote_words, cur_page.footnote_sep_y);
        pages.push_back(cur_page);
        cur_page = PageData();
        page_notes.clear();
        page_note_ids.clear();
        cur_fn_height = 0;
        cur_y = MARGIN_T;
      }
      continue;
    }
    if (!para.image_id.empty()) {
      std::map<std::string, RawImage>::const_iterator it = ctx.images.find(para.image_id);
      if (it != ctx.images.end() && it->second.w > 0 && it->second.h > 0) {
        const RawImage& src_img = it->second;
        int max_img_w = MAX_W;
        int max_img_h = (scr_h - MARGIN_T - MARGIN_B) - 16;
        if (max_img_h < 60) max_img_h = 60;
        int dw = src_img.w, dh = src_img.h;
        if (dw > max_img_w) { dh = (dh * max_img_w) / dw; dw = max_img_w; }
        if (dh > max_img_h) { dw = (dw * max_img_h) / dh; dh = max_img_h; }
        if (dw < 8) dw = 8;
        if (dh < 8) dh = 8;

        int top_y = cur_y - ((cfg.font_size * 85) / 100);
        if (top_y < MARGIN_T) top_y = MARGIN_T;
        int avail_h = (scr_h - MARGIN_B - cur_fn_height) - top_y;
        if (dh > avail_h && (!cur_page.words.empty() || !cur_page.images.empty())) {
          build_footnotes_block(page_notes, footnote_font, cfg.footnote_font_size, MARGIN_L, MAX_W, scr_h - MARGIN_B, cur_page.footnote_words, cur_page.footnote_sep_y);
          pages.push_back(cur_page);
          cur_page = PageData();
          page_notes.clear(); page_note_ids.clear(); cur_fn_height = 0;
          cur_y = MARGIN_T; top_y = MARGIN_T;
        }
        RawImage scaled = resize_gray_area(&src_img.gray[0], src_img.w, src_img.h, dw, dh);
        PositionedImage pimg;
        pimg.x = MARGIN_L + (MAX_W - dw) / 2;
        pimg.y = top_y; pimg.w = dw; pimg.h = dh;
        pimg.gray.swap(scaled.gray);
        cur_page.images.push_back(pimg);
        cur_y = top_y + dh + LINE_H;
        if (cur_y > scr_h - MARGIN_B - cur_fn_height) {
          build_footnotes_block(page_notes, footnote_font, cfg.footnote_font_size, MARGIN_L, MAX_W, scr_h - MARGIN_B, cur_page.footnote_words, cur_page.footnote_sep_y);
          pages.push_back(cur_page);
          cur_page = PageData();
          page_notes.clear(); page_note_ids.clear(); cur_fn_height = 0;
          cur_y = MARGIN_T;
        }
      }
      continue;
    }

    if (para.toc_index >= 0 || para.toc_index <= -2) {
      if (!cur_page.words.empty()) {
        build_footnotes_block(page_notes, footnote_font, cfg.footnote_font_size, MARGIN_L, MAX_W, scr_h - MARGIN_B, cur_page.footnote_words, cur_page.footnote_sep_y);
        pages.push_back(cur_page);
        cur_page = PageData();
        page_notes.clear();
        page_note_ids.clear();
        cur_fn_height = 0;
        cur_y = MARGIN_T;
      }
      if (para.toc_index >= 0 && para.toc_index < (int)ctx.toc_titles.size()) {
        ctx.toc_titles[para.toc_index].page = (int)pages.size();
      } else if (para.toc_index <= -2) {
        int sidx = -para.toc_index - 2;
        if (sidx >= 0 && sidx < (int)ctx.toc_subtitles.size()) {
          ctx.toc_subtitles[sidx].page = (int)pages.size();
        }
      }
    }

    std::vector<WordToken> words;
    for (size_t si = 0; si < para.spans.size(); si++) {
      const StyledSpan& span = para.spans[si];
      std::vector<unsigned int> cps = utf8_to_cp(span.text);
      WordToken wt;
      wt.style = span.style;
      wt.note_ref = span.note_ref;
      for (size_t ci = 0; ci < cps.size(); ci++) {
        unsigned int ch = cps[ci];
        if (ch == ' ') {
          if (!wt.cps.empty()) {
            words.push_back(wt);
            wt = WordToken();
            wt.style = span.style;
            wt.note_ref = span.note_ref;
          }
        } else {
          const GlyphInfo* g = font.get_glyph(ch, span.style);
          wt.cps.push_back(ch);
          wt.w += g ? g->advance : 10;
        }
      }
      if (!wt.cps.empty()) words.push_back(wt);
    }

    size_t wi = 0;
    bool first_line = !para.is_title;
    while (wi < words.size()) {
      int indent = first_line ? INDENT : 0;
      int avail_w = MAX_W - indent;
      int line_w = 0;
      size_t end_wi = wi;
      bool was_hyphenated = false;

      while (end_wi < words.size()) {
        int add = words[end_wi].w + (end_wi > wi ? space_w : 0);
        if (line_w + add > avail_w) {
          // Пробуем перенос по слогам, если опция включена
          if (cfg.hyphenation && !para.is_title && words[end_wi].note_ref.empty()) {
            int rem_w = avail_w - line_w - (end_wi > wi ? space_w : 0);
            const GlyphInfo* hg = font.get_glyph('-', words[end_wi].style);
            int hyph_w = hg ? hg->advance : 8;
            if (rem_w > hyph_w + 16) {
              std::vector<size_t> brks = find_hyphen_breaks(words[end_wi].cps);
              for (int bi = (int)brks.size() - 1; bi >= 0; bi--) {
                size_t bpos = brks[(size_t)bi];
                std::vector<unsigned int> left_part(words[end_wi].cps.begin(), words[end_wi].cps.begin() + bpos);
                int lw = measure_cps(font, left_part, words[end_wi].style) + hyph_w;
                if (lw <= rem_w) {
                  // Разделяем слово на две части
                  std::vector<unsigned int> right_part(words[end_wi].cps.begin() + bpos, words[end_wi].cps.end());
                  left_part.push_back('-');
                  words[end_wi].cps = left_part;
                  words[end_wi].w = lw;

                  WordToken rem_tok;
                  rem_tok.cps = right_part;
                  rem_tok.style = words[end_wi].style;
                  rem_tok.note_ref = words[end_wi].note_ref;
                  rem_tok.w = measure_cps(font, right_part, rem_tok.style);
                  words.insert(words.begin() + end_wi + 1, rem_tok);

                  line_w += (end_wi > wi ? space_w : 0) + lw;
                  end_wi++;
                  was_hyphenated = true;
                  break;
                }
              }
            }
          }

          if (end_wi > wi) break;
          // Если одно длинное слово вообще не влезает в строку даже с переносом — ставим его принудительно
          if (end_wi == wi) {
            line_w += words[end_wi].w;
            end_wi++;
            break;
          }
        }
        line_w += add;
        end_wi++;
      }
      // Проверяем, не встретились ли на этой строке ссылки на сноски
      for (size_t k = wi; k < end_wi; k++) {
        if (!words[k].note_ref.empty() && page_note_ids.find(words[k].note_ref) == page_note_ids.end()) {
          std::map<std::string, std::string>::const_iterator it = ctx.notes.find(words[k].note_ref);
          if (it != ctx.notes.end()) {
            std::vector<std::string> test_notes = page_notes;
            test_notes.push_back(it->second);
            WordPosVec tmp_w;
            int tmp_sep = 0;
            int new_fn_h = build_footnotes_block(test_notes, footnote_font, cfg.footnote_font_size, MARGIN_L, MAX_W, scr_h - MARGIN_B, tmp_w, tmp_sep);
            if (!cur_page.words.empty() && cur_y > scr_h - MARGIN_B - new_fn_h) {
              build_footnotes_block(page_notes, footnote_font, cfg.footnote_font_size, MARGIN_L, MAX_W, scr_h - MARGIN_B, cur_page.footnote_words, cur_page.footnote_sep_y);
              pages.push_back(cur_page);
              cur_page = PageData();
              page_notes.clear();
              page_note_ids.clear();
              cur_fn_height = 0;
              cur_y = MARGIN_T;
              test_notes.clear();
              test_notes.push_back(it->second);
              new_fn_h = build_footnotes_block(test_notes, footnote_font, cfg.footnote_font_size, MARGIN_L, MAX_W, scr_h - MARGIN_B, tmp_w, tmp_sep);
            }
            page_note_ids.insert(words[k].note_ref);
            page_notes.push_back(it->second);
            cur_fn_height = new_fn_h;
          }
        }
      }
      bool last_line = (end_wi == words.size()) && !was_hyphenated;
      int count = (int)(end_wi - wi);
      int extra = (!last_line && !para.is_title && count > 1) ? (avail_w - line_w) : 0;
      int gap = space_w + (count > 1 ? (extra / (count - 1)) : 0);
      int rem = (count > 1) ? (extra % (count - 1)) : 0;
      int cur_x = MARGIN_L + indent;
      if (para.is_title && avail_w > line_w) {
        cur_x = MARGIN_L + (avail_w - line_w) / 2;
      }
      for (size_t k = wi; k < end_wi; k++) {
        PositionedWord pw;
        pw.x = cur_x;
        pw.y = cur_y;
        pw.style = words[k].style;
        pw.glyphs = words[k].cps;
        cur_page.words.push_back(pw);
        cur_x += words[k].w;
        if (k + 1 < end_wi) {
          cur_x += gap + ((int)(k - wi) < rem ? 1 : 0);
        }
      }
      cur_y += LINE_H;
      first_line = false;
      wi = end_wi;
      if (cur_y > scr_h - MARGIN_B - cur_fn_height) {
        build_footnotes_block(page_notes, footnote_font, cfg.footnote_font_size, MARGIN_L, MAX_W, scr_h - MARGIN_B, cur_page.footnote_words, cur_page.footnote_sep_y);
        pages.push_back(cur_page);
        cur_page = PageData();
        page_notes.clear();
        page_note_ids.clear();
        cur_fn_height = 0;
        cur_y = MARGIN_T;
      }
    }
  }
  if (!cur_page.words.empty() || !cur_page.images.empty() || pages.empty()) {
    build_footnotes_block(page_notes, footnote_font, cfg.footnote_font_size, MARGIN_L, MAX_W, scr_h - MARGIN_B, cur_page.footnote_words, cur_page.footnote_sep_y);
    pages.push_back(cur_page);
  }
  out_toc = (ctx.toc_titles.size() > 1) ? ctx.toc_titles : (!ctx.toc_subtitles.empty() ? ctx.toc_subtitles : ctx.toc_titles);
  return pages;
}
