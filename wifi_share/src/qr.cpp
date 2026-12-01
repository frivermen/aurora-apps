#include "qr.h"

#include <cstring>
#include <vector>

static const int QR_SIZE = 29;
static const int DATA_CW = 55;
static const int EC_CW = 15;

static unsigned char gf_mul(unsigned char a, unsigned char b) {
  unsigned char r = 0;
  while (b) {
    if (b & 1) r ^= a;
    bool hi = (a & 0x80) != 0;
    a <<= 1;
    if (hi) a ^= 0x1D;
    b >>= 1;
  }
  return r;
}

static void rs_encode(const unsigned char* data, int dlen, unsigned char* ec, int eclen) {
  std::vector<unsigned char> gen(16, 0);
  gen[0] = 1;
  unsigned char alpha = 1;
  for (int i = 0; i < eclen; i++) {
    for (int j = i + 1; j > 0; j--) {
      gen[j] = gen[j - 1] ^ gf_mul(gen[j], alpha);
    }
    gen[0] = gf_mul(gen[0], alpha);
    alpha = gf_mul(alpha, 2);
  }

  memset(ec, 0, eclen);
  for (int i = 0; i < dlen; i++) {
    unsigned char factor = data[i] ^ ec[0];
    memmove(ec, ec + 1, eclen - 1);
    ec[eclen - 1] = 0;
    for (int j = 0; j < eclen; j++) {
      ec[j] ^= gf_mul(gen[eclen - 1 - j], factor);
    }
  }
}

static void set_finder(std::vector<int>& grid, std::vector<int>& func, int r0, int c0) {
  for (int r = -1; r <= 7; r++) {
    for (int c = -1; c <= 7; c++) {
      int rr = r0 + r, cc = c0 + c;
      if (rr < 0 || rr >= QR_SIZE || cc < 0 || cc >= QR_SIZE) continue;
      bool dark = (r >= 0 && r <= 6 && c >= 0 && c <= 6) &&
                  (r == 0 || r == 6 || c == 0 || c == 6 || (r >= 2 && r <= 4 && c >= 2 && c <= 4));
      grid[rr * QR_SIZE + cc] = dark ? 1 : 0;
      func[rr * QR_SIZE + cc] = 1;
    }
  }
}

static void set_align(std::vector<int>& grid, std::vector<int>& func, int r0, int c0) {
  for (int r = -2; r <= 2; r++) {
    for (int c = -2; c <= 2; c++) {
      int rr = r0 + r, cc = c0 + c;
      bool dark = (r == -2 || r == 2 || c == -2 || c == 2 || (r == 0 && c == 0));
      grid[rr * QR_SIZE + cc] = dark ? 1 : 0;
      func[rr * QR_SIZE + cc] = 1;
    }
  }
}

void draw_qr_code(EpdScreen& epd, const std::string& text, int center_x, int top_y, int module_px) {
  std::string payload = text;
  if (payload.size() > 53) payload = payload.substr(0, 53);

  std::vector<int> bits;
  bits.push_back(0);
  bits.push_back(1);
  bits.push_back(0);
  bits.push_back(0);
  unsigned char len = (unsigned char)payload.size();
  for (int b = 7; b >= 0; b--) bits.push_back((len >> b) & 1);
  for (size_t i = 0; i < payload.size(); i++) {
    unsigned char ch = (unsigned char)payload[i];
    for (int b = 7; b >= 0; b--) bits.push_back((ch >> b) & 1);
  }
  for (int i = 0; i < 4 && (int)bits.size() < DATA_CW * 8; i++) bits.push_back(0);
  while (bits.size() % 8 != 0) bits.push_back(0);

  std::vector<unsigned char> cw(DATA_CW + EC_CW, 0);
  for (int i = 0; i < (int)bits.size() / 8 && i < DATA_CW; i++) {
    unsigned char v = 0;
    for (int b = 0; b < 8; b++) v = (v << 1) | bits[i * 8 + b];
    cw[i] = v;
  }
  int pad_idx = (int)bits.size() / 8;
  bool toggle = true;
  while (pad_idx < DATA_CW) {
    cw[pad_idx++] = toggle ? 0xEC : 0x11;
    toggle = !toggle;
  }

  rs_encode(&(*cw.begin()), DATA_CW, &(*cw.begin()) + DATA_CW, EC_CW);

  std::vector<int> grid(QR_SIZE * QR_SIZE, 0);
  std::vector<int> func(QR_SIZE * QR_SIZE, 0);

  set_finder(grid, func, 0, 0);
  set_finder(grid, func, 0, QR_SIZE - 7);
  set_finder(grid, func, QR_SIZE - 7, 0);
  set_align(grid, func, 22, 22);

  for (int i = 8; i < QR_SIZE - 8; i++) {
    grid[6 * QR_SIZE + i] = (i % 2 == 0) ? 1 : 0;
    func[6 * QR_SIZE + i] = 1;
    grid[i * QR_SIZE + 6] = (i % 2 == 0) ? 1 : 0;
    func[i * QR_SIZE + 6] = 1;
  }

  grid[(QR_SIZE - 8) * QR_SIZE + 8] = 1;
  func[(QR_SIZE - 8) * QR_SIZE + 8] = 1;
  for (int i = 0; i < 9; i++) {
    func[8 * QR_SIZE + i] = 1;
    func[i * QR_SIZE + 8] = 1;
  }
  for (int i = 0; i < 8; i++) {
    func[8 * QR_SIZE + (QR_SIZE - 1 - i)] = 1;
    func[(QR_SIZE - 1 - i) * QR_SIZE + 8] = 1;
  }

  int bit_idx = 0;
  int total_bits = (DATA_CW + EC_CW) * 8;
  bool upward = true;
  for (int right = QR_SIZE - 1; right >= 1; right -= 2) {
    if (right == 6) right = 5;
    for (int step = 0; step < QR_SIZE; step++) {
      int r = upward ? (QR_SIZE - 1 - step) : step;
      for (int dx = 0; dx < 2; dx++) {
        int c = right - dx;
        if (!func[r * QR_SIZE + c]) {
          int bit = 0;
          if (bit_idx < total_bits) {
            bit = (cw[bit_idx / 8] >> (7 - (bit_idx % 8))) & 1;
            bit_idx++;
          }
          int mask = ((r + c) % 2 == 0) ? 1 : 0;
          grid[r * QR_SIZE + c] = bit ^ mask;
        }
      }
    }
    upward = !upward;
  }

  int fmt = 0x77C4;
  for (int i = 0; i < 6; i++) {
    grid[8 * QR_SIZE + i] = (fmt >> (14 - i)) & 1;
    grid[(QR_SIZE - 1 - i) * QR_SIZE + 8] = (fmt >> i) & 1;
  }
  grid[8 * QR_SIZE + 7] = (fmt >> 8) & 1;
  grid[8 * QR_SIZE + 8] = (fmt >> 7) & 1;
  grid[7 * QR_SIZE + 8] = (fmt >> 6) & 1;
  for (int i = 0; i < 6; i++) {
    grid[(5 - i) * QR_SIZE + 8] = (fmt >> (5 - i)) & 1;
  }
  grid[(QR_SIZE - 7) * QR_SIZE + 8] = (fmt >> 6) & 1;
  for (int i = 0; i < 8; i++) {
    grid[8 * QR_SIZE + (QR_SIZE - 8 + i)] = (fmt >> (7 - i)) & 1;
  }

  int quiet = 3;
  int full_px = (QR_SIZE + quiet * 2) * module_px;
  int x0 = center_x - full_px / 2;
  epd.fill_rect(x0, top_y, full_px, full_px, COLOR_WHITE);
  epd.draw_rect(x0 - 2, top_y - 2, full_px + 4, full_px + 4, 2, COLOR_BLACK);

  for (int r = 0; r < QR_SIZE; r++) {
    for (int c = 0; c < QR_SIZE; c++) {
      if (grid[r * QR_SIZE + c]) {
        epd.fill_rect(x0 + (c + quiet) * module_px, top_y + (r + quiet) * module_px, module_px, module_px, COLOR_BLACK);
      }
    }
  }
}
