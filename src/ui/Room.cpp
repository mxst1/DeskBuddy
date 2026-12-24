#include "Room.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "RoomFont.h"

namespace
{
using Color = uint32_t; // 0xRRGGBB
constexpr int W = Room::Width;
constexpr int H = Room::Height;
constexpr float Pi = 3.14159265f;
constexpr uint16_t Clear = 0xF81F; // glass, where the weather shows through

uint16_t *out = nullptr;
uint16_t *bg = nullptr;
uint8_t *lightMap = nullptr;
uint16_t *buf = nullptr;
uint32_t tileHash[Room::TilesX * Room::TilesY];
bool tileChanged[Room::TilesX * Room::TilesY];

struct Clip { int x0, y0, x1, y1; };
constexpr Clip Everything = {0, 0, W, H};
constexpr Clip Glass = {26, 9, 94, 60};
Clip clip = Everything;

enum class Shade : uint8_t { None, Lit, Dim, Pet };
Shade shade = Shade::None;
float petLight = 0.3f;

// Set once per room redraw.
Color accent, warm, ambient;
float day = 1.0f;
bool stereoGlow = false; // at night the light map holds the stereo's glow instead of sunlight

// ---------- color ----------
inline int channel(float v) { return v <= 0 ? 0 : v >= 255 ? 255 : static_cast<int>(v); }
inline Color rgb(float r, float g, float b) { return channel(r) << 16 | channel(g) << 8 | channel(b); }
inline int red(Color c) { return c >> 16; }
inline int green(Color c) { return c >> 8 & 255; }
inline int blue(Color c) { return c & 255; }
inline Color mix(Color a, Color b, float t)
{
  return rgb(red(a) + (red(b) - red(a)) * t, green(a) + (green(b) - green(a)) * t, blue(a) + (blue(b) - blue(a)) * t);
}
inline uint16_t pack(Color c) { return (c >> 8 & 0xF800) | (c >> 5 & 0x07E0) | (c >> 3 & 0x001F); }
inline Color unpack(uint16_t c) { return (c & 0xF800) << 8 | (c & 0x07E0) << 5 | (c & 0x001F) << 3; }

// ---------- helpers ----------
constexpr uint8_t Bayer[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
inline float bayer(int x, int y) { return (Bayer[(y & 3) * 4 + (x & 3)] + 0.5f) / 16.0f; }
inline int roundI(float v) { return static_cast<int>(floorf(v + 0.5f)); }
inline int floorI(float v) { return static_cast<int>(floorf(v)); }
inline float dither(float v, int steps, int x, int y) { return floorf(v * steps + bayer(x, y)) / steps; }

// The same "random" number every time for the same input.
float noise(int a, int b = 0)
{
  uint32_t h = static_cast<uint32_t>(a) * 374761393u + static_cast<uint32_t>(b) * 668265263u;
  h = (h ^ (h >> 13)) * 1274126177u;
  return ((h ^ (h >> 16)) & 0xFFFF) / 65536.0f;
}

// Lamp, neon and sunlight for one pixel, packed into the light map.
Color lit(Color c, int x, int y)
{
  const uint8_t packed = lightMap[y * W + x];
  const float lamp = (packed & 7) / 7.0f;
  const float neon = (packed >> 3 & 7) / 7.0f * 0.75f;
  static constexpr float Sun[4] = {0, 0.15f, 0.34f, 0};
  const float sun = stereoGlow ? 0 : Sun[packed >> 6];
  const float glow = stereoGlow ? (packed >> 6) / 3.0f / 255.0f : 0;
  const float r = red(c), g = green(c), b = blue(c);
  return rgb(
      r * red(ambient) / 255.0f + r * lamp * 0.78f + red(accent) * neon + r * sun * 0.5f + r * glow * red(warm) * 0.95f,
      g * green(ambient) / 255.0f + g * lamp * 0.5f + green(accent) * neon + g * sun * 0.42f + g * glow * green(warm) * 0.85f,
      b * blue(ambient) / 255.0f + b * lamp * 0.22f + blue(accent) * neon + b * sun * 0.2f + b * glow * blue(warm) * 0.7f);
}

inline void px(int x, int y, Color c)
{
  if (x < clip.x0 || y < clip.y0 || x >= clip.x1 || y >= clip.y1) return;
  switch (shade)
  {
  case Shade::None: break;
  case Shade::Lit: c = lit(c, x, y); break;
  case Shade::Dim: c = mix(lit(c, x, y), c, 0.55f); break;
  case Shade::Pet: c = mix(c, lit(c, x, y), petLight); break;
  }
  uint16_t p = pack(c);
  if (buf == bg && p == Clear) p ^= 0x0020;
  buf[y * W + x] = p;
}

void box(int x, int y, int w, int h, Color c)
{
  for (int j = 0; j < h; j++)
    for (int i = 0; i < w; i++) px(x + i, y + j, c);
}

void oval(float cx, float cy, float a, float b, Color c)
{
  for (int y = -static_cast<int>(ceilf(b)); y <= b; y++)
    for (int x = -static_cast<int>(ceilf(a)); x <= a; x++)
      if ((x * x) / (a * a) + (y * y) / (b * b) <= 1) px(static_cast<int>(cx + x), static_cast<int>(cy + y), c);
}

void line(float x0, float y0, float x1, float y1, Color c)
{
  const float n = std::max({fabsf(x1 - x0), fabsf(y1 - y0), 1.0f});
  for (int i = 0; i <= n; i++) px(roundI(x0 + (x1 - x0) * i / n), roundI(y0 + (y1 - y0) * i / n), c);
}

const Glyph &glyph(char ch)
{
  const uint8_t code = static_cast<uint8_t>(ch);
  if (code == 0xB0) return RoomFont[95]; // degree sign
  return RoomFont[code >= 32 && code < 127 ? code - 32 : '?' - 32];
}

int textWidth(const std::string &s, int size = 1)
{
  int width = 0;
  for (char ch : s) width += glyph(ch).width * size;
  return width;
}

void text(const std::string &s, int x, int y, Color c, int size = 1)
{
  for (char ch : s)
  {
    const Glyph &g = glyph(ch);
    if (x < clip.x1 && x + g.width * size > clip.x0)
      for (int j = 0; j < 13; j++)
        for (int i = 0; i < g.width; i++)
          if (g.rows[j] >> (g.width - 1 - i) & 1) box(x + i * size, y + (j - 2) * size, size, size, c);
    x += g.width * size;
  }
}

// ---------- time and light ----------
struct SkyKey { float hour; Color top, bottom; };
constexpr SkyKey SkyKeys[] = {
    {0, 0x0b1030, 0x232a5e}, {5, 0x141a45, 0x4b3a72}, {6.3f, 0x4a5aa8, 0xff9f7c}, {8, 0x5aa9ea, 0xffe3bd},
    {10, 0x46a0ec, 0xbfe6fb}, {16.5f, 0x4a9fe6, 0xcfe9f5}, {18.3f, 0x5a4fa0, 0xff8f55}, {19.6f, 0x241f58, 0xa14e7c},
    {21, 0x0b1030, 0x232a5e}, {24, 0x0b1030, 0x232a5e}};
struct DayKey { float hour, light; };
constexpr DayKey DayKeys[] = {{0, 0}, {5.3f, 0}, {7.5f, 0.85f}, {9, 1}, {16.5f, 1}, {18.5f, 0.45f}, {20, 0}, {24, 0}};

template <typename T, size_t N>
float between(const T (&keys)[N], float hour, const T *&a, const T *&b)
{
  size_t i = 0;
  while (i < N - 2 && keys[i + 1].hour <= hour) i++;
  a = &keys[i];
  b = &keys[i + 1];
  return (hour - a->hour) / (b->hour - a->hour);
}

float daylight(float hour)
{
  const DayKey *a, *b;
  const float t = between(DayKeys, hour, a, b);
  return a->light + (b->light - a->light) * t;
}

float grayness(Room::Sky sky)
{
  static constexpr float Gray[] = {0, 0.3f, 0.75f, 0.65f, 0.85f, 0.95f};
  return Gray[static_cast<int>(sky)];
}

void skyColors(float hour, Room::Sky sky, Color &top, Color &bottom)
{
  const SkyKey *a, *b;
  const float t = between(SkyKeys, hour, a, b);
  const Color cloudy = sky == Room::Sky::Storm ? 0x5d6680 : sky == Room::Sky::Rain ? 0x8795aa : 0xc3ccd8;
  const Color gray = mix(0x20243f, cloudy, daylight(hour));
  const float k = grayness(sky);
  top = mix(mix(a->top, b->top, t), mix(gray, 0, 0.18f), k);
  bottom = mix(mix(a->bottom, b->bottom, t), gray, k);
}

void buildLightMap(const Room::State &s, bool lampOn)
{
  stereoGlow = day <= 0.5f;
  const float power = (s.music == Room::Music::None ? 0.55f : 1.0f) * std::min(1.0f, (1 - day) * 1.3f);
  const bool sunny = day > 0.5f && (s.sky == Room::Sky::Sun || s.sky == Room::Sky::Cloud);
  for (int y = 0; y < H; y++)
    for (int x = 0; x < W; x++)
    {
      float lamp = 0;
      if (lampOn) lamp = std::max(0.0f, 1 - hypotf((x - 8) * 0.8f, (y - 46) * (y < 46 ? 1.25f : 0.85f)) / 74) * (1 - day * 0.8f);
      const float neon = std::max(0.0f, 1 - hypotf((x - 149) * 0.62f, (y - 22) * 1.25f) / 34) * (1 - day) * 0.55f;
      int sun = 0;
      if (sunny && y > 89)
      {
        const float u = x - (y - 89) * 0.7f;
        if (u > 30 && u < 90 && fabsf(u - 60) > 2) sun = s.sky == Room::Sky::Sun ? 2 : 1;
      }
      if (stereoGlow && x > 84 && y > 40)
      {
        // a pool on the floor, light on the record, and a little on the cover
        const float pool = 1 - hypotf((x - 150) * 0.55f, (y - 113) * 2.4f) / 34;
        const float record = 0.95f - hypotf((x - 126) * 0.9f, (y - 76) * 1.2f) / 28;
        const float cover = 0.7f - hypotf((x - 172) * 0.7f, (y - 70) * 0.8f) / 46;
        sun = std::min(3, std::max(0, floorI(std::max({pool, record, cover}) * power * 3 + bayer(x, y))));
      }
      const int a = std::min(7, floorI(lamp * 7 + bayer(x, y)));
      const int b = std::min(7, floorI(neon * 7 + bayer(x, y)));
      lightMap[y * W + x] = a | b << 3 | sun << 6;
    }
}

// ---------- decorations ----------
void drawRug(Room::Rug rug)
{
  if (rug == Room::Rug::None) return;
  for (int y = -8; y <= 8; y++)
    for (int x = -46; x <= 46; x++)
    {
      if (rug == Room::Rug::Round)
      {
        const float q = (x * x) / (46.0f * 46.0f) + (y * y) / 64.0f;
        if (q <= 1) px(62 + x, 110 + y, q > 0.84f ? mix(warm, 0, 0.12f) : q > 0.62f ? 0xfff1e2 : q > 0.5f ? mix(accent, 0, 0.1f) : mix(accent, 0xffffff, 0.12f));
        continue;
      }
      const float half = 40 + y * 0.6f; // wider at the front
      if (fabsf(static_cast<float>(x)) > half) continue;
      const int across = floorI((x / half + 1) * 5.99f);
      const bool border = fabsf(static_cast<float>(x)) > half - 2 || abs(y) == 8;
      Color c;
      if (rug == Room::Rug::Striped)
      {
        const Color stripes[4] = {mix(accent, 0xffffff, 0.12f), 0xfff1e2, mix(warm, 0, 0.1f), mix(accent, 0, 0.15f)};
        c = stripes[(across + 4) % 4];
      }
      else c = (across + (y + 8) / 4) % 2 ? 0xfff1e2 : mix(accent, 0, 0.08f);
      px(62 + x, 110 + y, border ? mix(warm, 0, 0.2f) : c);
    }
}

void drawPlant(Room::Plant plant)
{
  using Room::Plant;
  if (plant == Plant::None) return;
  constexpr Color Leaf[2] = {0x3f8f5a, 0x5cb56a};
  if (plant == Plant::Leafy)
  {
    static constexpr int Leaves[5][3] = {{90, 84, 0}, {104, 82, 1}, {92, 76, 1}, {101, 75, 0}, {97, 71, 1}};
    for (const auto &l : Leaves)
    {
      line(97, 100, l[0], l[1], Leaf[l[2]]);
      oval(l[0], l[1], 3, 4.4f, Leaf[l[2]]);
      line(l[0], l[1] - 3, l[0], l[1] + 3, mix(Leaf[l[2]], 0, 0.22f));
    }
  }
  if (plant == Plant::Cactus)
  {
    for (int y = 78; y < 100; y++)
      for (int x = 94; x < 101; x++)
        if (y > 79 || (x > 95 && x < 99)) px(x, y, x % 3 == 0 ? 0x3f8f5a : 0x5cb56a);
    box(89, 85, 3, 7, Leaf[1]);
    box(89, 90, 6, 3, Leaf[0]);
    box(102, 82, 3, 7, Leaf[1]);
    box(100, 87, 5, 3, Leaf[0]);
    box(96, 75, 3, 3, 0xff7fa8);
    px(97, 74, 0xffd0de);
  }
  if (plant == Plant::Sunflower)
  {
    line(97, 100, 97, 80, Leaf[0]);
    line(98, 100, 98, 80, Leaf[1]);
    oval(92, 93, 4, 1.6f, Leaf[1]);
    oval(103, 90, 4, 1.6f, Leaf[0]);
    for (int i = 0; i < 10; i++) oval(97.5f + cosf(i * 0.628f) * 5.2f, 76.5f + sinf(i * 0.628f) * 5.2f, 2.3f, 2.3f, i % 2 ? 0xffd23f : 0xffb52e);
    oval(97.5f, 76.5f, 4, 4, 0x6b3f22);
    oval(97.5f, 76.5f, 2, 2, 0x8a5535);
  }
  box(92, 99, 11, 2, 0xf3e6dc);
  for (int y = 0; y < 11; y++) box(93 + y / 5, 101 + y, 9 - y / 5 * 2, 1, y < 2 ? 0xcbb6ac : 0xe9d8cd);
}

void drawPoster(Room::Poster poster)
{
  using Room::Poster;
  if (poster == Poster::None) return;
  constexpr int left = 1, top = 10, width = 12, height = 18;
  box(left - 1, top - 1, width + 2, height + 2, poster == Poster::Heartbeat ? 0x3a3444 : 0xf6ead9);
  for (int y = 0; y < height; y++)
    for (int x = 0; x < width; x++)
    {
      Color c = 0;
      if (poster == Poster::Mountains)
      {
        c = y < 6 ? 0xffb37a : 0xff8f70;
        if ((x - 8) * (x - 8) + (y - 5) * (y - 5) < 6) c = 0xfff0b8;
        if (y > 7 + abs(x - 4)) c = y < 10 + abs(x - 4) / 2 ? 0xffffff : 0x5b5a9e;
        if (y > 11 + abs(x - 9) / 2) c = 0x2f8f86;
      }
      if (poster == Poster::Planet)
      {
        c = noise(x, y) > 0.93f ? 0xffffff : 0x1d1b4a;
        if ((x - 6) * (x - 6) + (y - 8) * (y - 8) < 14) c = y < 8 ? 0xffb45c : 0xf0673a;
        if (abs((y - 8) * 3 + (x - 6)) < 2 && (x < 4 || x > 8 || y > 8)) c = 0xffe9b0;
      }
      if (poster == Poster::Heartbeat)
      {
        static constexpr int8_t Beat[width] = {10, 10, 10, 9, 10, 5, 2, 14, 11, 10, 10, 10};
        const int here = Beat[x], next = Beat[std::min(x + 1, width - 1)];
        c = y >= std::min(here, next) && y <= std::max(here, next) ? 0xe5352b : 0xfff6ee;
      }
      px(left + x, top + y, c);
    }
}

// Where the string of lights hangs.
int garland(int x) { return 1 + roundI(5 * sinf((x % 25) / 25.0f * Pi)); }

void drawHoliday(Room::Holiday holiday)
{
  using Room::Holiday;
  if (holiday == Holiday::None) return;
  for (int x = 0; x < W; x++) px(x, garland(x), 0x2f4a3a);

  if (holiday == Holiday::Winter)
  {
    box(24, 103, 4, 7, 0x6b4027);
    static constexpr int Tiers[3][3] = {{74, 86, 6}, {81, 95, 9}, {89, 105, 12}};
    for (int i = 2; i >= 0; i--)
      for (int y = Tiers[i][0]; y < Tiers[i][1]; y++)
      {
        const int half = roundI(static_cast<float>(Tiers[i][2]) * (y - Tiers[i][0] + 1) / (Tiers[i][1] - Tiers[i][0]));
        for (int x = -half; x <= half; x++)
          px(26 + x, y, y == Tiers[i][1] - 1 ? 0x1f5e40 : x > half / 3 ? 0x2b7a4e : (x + y) % 5 == 0 ? 0x58b97a : 0x3a9a62);
      }
    box(15, 105, 8, 7, 0xd94a55);
    box(18, 105, 2, 7, 0xffe08a);
    box(17, 104, 4, 1, 0xffe08a);
    box(31, 107, 7, 5, 0x5b74e0);
    box(34, 107, 1, 5, 0xffffff);
  }
  if (holiday == Holiday::Halloween)
  {
    for (int n = 0; n < 2; n++)
    {
      const int cx = n ? 36 : 23, cy = n ? 109 : 105, a = n ? 5 : 9, b = n ? 4 : 7;
      box(cx, cy - b - 2, 2, 3, 0x4c7a3a);
      for (int y = -b; y <= b; y++)
        for (int x = -a; x <= a; x++)
          if ((x * x) / (a * a + 1.0f) + (y * y) / (b * b + 1.0f) <= 1) px(cx + x, cy + y, abs(x) % 4 == 3 ? 0xc9561a : y < -b / 2 ? 0xffa049 : 0xf07f26);
    }
  }
  if (holiday == Holiday::Birthday)
  {
    static constexpr int Balloons[2][3] = {{18, 72, 0xff6b95}, {33, 66, 0x5bb8ff}};
    for (const auto &q : Balloons)
    {
      line(q[0], q[1] + 7, 26, 100, 0xf3e6dc);
      oval(q[0], q[1], 5, 6, q[2]);
      box(q[0] - 2, q[1] - 3, 2, 2, 0xffffff);
    }
    box(15, 99, 23, 2, 0xc98a5c);
    box(17, 101, 2, 11, 0x8a5535);
    box(34, 101, 2, 11, 0x8a5535);
    box(18, 91, 17, 8, 0xfff1e2);
    box(18, 94, 17, 2, 0xff9db0);
    for (int x = 18; x < 35; x++) box(x, 90, 1, 2 + (x % 4 == 1) + (x % 4 == 2), 0xff6b95);
    for (int x : {21, 26, 31}) box(x, 86, 1, 4, 0x5bb8ff);
  }
}

// The parts of the holidays that blink and flicker.
void drawHolidayLights(Room::Holiday holiday, uint32_t f)
{
  using Room::Holiday;
  if (holiday == Holiday::None) return;
  static constexpr Color Bulbs[4][4] = {
      {}, {0xff5a5a, 0xffd23f, 0x5fe08a, 0x6fb4ff}, {0xff8a2b, 0xa86bff, 0xff8a2b, 0x8be04e}, {0xff6b95, 0xffd23f, 0x5bb8ff, 0xb78bff}};
  const Color *bulbs = Bulbs[static_cast<int>(holiday)];
  const int beat = f / 8;
  for (int i = 0; i < 25; i++)
  {
    const int x = 4 + i * 8, y = garland(x) + 1;
    const bool on = (i + beat) % 3 != 0;
    box(x, y, 2, 3, on ? bulbs[i % 4] : mix(bulbs[i % 4], 0x1a1030, 0.55f));
    if (on) px(x, y, mix(bulbs[i % 4], 0xffffff, 0.65f));
  }
  if (holiday == Holiday::Winter)
  {
    static constexpr int Spots[10][2] = {{26, 80}, {23, 84}, {29, 86}, {21, 91}, {27, 90}, {32, 94}, {18, 100}, {24, 99}, {30, 101}, {35, 103}};
    for (int i = 0; i < 10; i++)
    {
      const bool on = (i + beat) % 4 != 0;
      box(Spots[i][0], Spots[i][1], 2, 2, on ? bulbs[i % 4] : mix(bulbs[i % 4], 0x123020, 0.6f));
    }
    const Color star = beat % 4 ? 0xffe98a : 0xffffff;
    box(25, 71, 3, 3, star);
    box(26, 69, 1, 7, star);
    box(23, 72, 7, 1, star);
  }
  if (holiday == Holiday::Halloween)
  {
    const Color fire = noise(f / 2, 5) > 0.35f ? 0xffe27a : 0xffb52e;
    for (int side : {-1, 1})
    {
      box(23 + side * 4 - 1, 102, 3, 2, fire);
      px(23 + side * 4, 101, fire);
      px(36 + side * 2, 108, fire);
    }
    box(18, 107, 11, 1, fire);
    box(19, 108, 9, 1, fire);
    box(21, 107, 1, 1, 0xf07f26);
    box(25, 108, 1, 1, 0xf07f26);
    box(34, 110, 5, 1, fire);
  }
  if (holiday == Holiday::Birthday)
    for (int x : {21, 26, 31})
    {
      const int sway = noise(x, f / 2) > 0.6f;
      px(x, 85, 0xff9f5a);
      px(x, 84, 0xffe27a);
      px(x + sway, 83, 0xffe27a);
    }
}

// ---------- rare visitors ----------
void drawSurprise(const Room::State &s, uint32_t f)
{
  using Room::Surprise;
  const int t = s.surpriseTime;
  if (s.surprise == Surprise::ShootingStar)
    for (int i = 0; i < 9; i++) px(86 - t * 5 + i * 2, 13 + t * 2 - i, i < 2 ? 0xffffff : mix(0xffffff, 0x2a3570, i / 9.0f));
  if (s.surprise == Surprise::Plane)
  {
    const int x = 22 + t * 3 / 4, y = 24 - t / 14;
    const Color body = daylight(s.skyHour) > 0.4f ? 0xffffff : 0xb9c2e6;
    for (int i = 2; i < 16; i += 2) px(x - i, y + 1 + i / 9, mix(body, 0x8a94c0, i / 16.0f));
    box(x, y, 9, 2, body);
    box(x, y - 2, 2, 2, body);
    box(x + 3, y + 2, 3, 1, mix(body, 0, 0.25f));
    if (f % 8 < 3) px(x + 4, y + 3, 0xff4a4a);
  }
  if (s.surprise == Surprise::Balloon)
  {
    const float x = 100 - t * 0.21f;
    const int y = 23 + roundI(sinf(t * 0.05f) * 2);
    for (int v = -7; v <= 6; v++)
    {
      const float half = v < 1 ? sqrtf(49.0f - v * v) : 7 - v * 0.9f;
      for (int u = -static_cast<int>(half); u <= half; u++) px(static_cast<int>(x) + u, y + v, (u + 9) / 3 % 2 ? 0xff5a4d : 0xffd23f);
    }
    box(static_cast<int>(x) - 1, y + 9, 3, 3, 0x8a5535);
    px(static_cast<int>(x) - 1, y + 8, 0xf3e6dc);
    px(static_cast<int>(x) + 1, y + 8, 0xf3e6dc);
  }
  if (s.surprise == Surprise::Ufo)
  {
    const int x = t < 40 ? 20 + t : t < 90 ? 60 + 0 : 60 + (t - 90) * 3, y = 20 + roundI(sinf(t * 0.25f) * 1.5f);
    if (t > 48 && t < 84)
      for (int v = 0; v < 18; v++)
        for (int u = -2 - v / 4; u <= 2 + v / 4; u++)
          if (bayer(u & 3, (v + t) & 3) < 0.45f) px(x + 12 + u, y + 3 + v, 0x9dffb8);
    oval(x + 12, y - 1, 4, 3, 0x9fe8ff);
    oval(x + 12, y + 1, 9, 2, 0xb8bfd6);
    for (int i = 0; i < 4; i++) px(x + 6 + i * 4, y + 1, (i + t / 3) % 3 ? 0x6b7299 : 0xffe27a);
  }
}

// A cat that is not yours sits on the windowsill for a while.
void drawSillCat(const Room::State &s, uint32_t f)
{
  const int t = s.surpriseTime, rise = std::max(0, 11 - t) + std::max(0, t - 439);
  if (rise > 11) return;
  clip = {60, 9, 94, 63};
  constexpr Color Fur = 0x2a2536, Light = 0x453d57;
  const int x = 82, y = 52 + rise;
  oval(x + 4, y + 8, 5, 5.4f, Fur);
  oval(x + 4, y + 1, 4.4f, 4, Fur);
  for (int side : {-1, 1})
  {
    box(x + 4 + side * 3, y - 4, 1, 1, Fur);
    box(x + 3 + side * 3, y - 3, 3, 2, Fur);
  }
  oval(x + 3, y + 9, 1.6f, 3, Light);
  const bool blink = t % 50 > 46;
  const int look = t / 60 % 2;
  for (int side : {0, 1}) box(x + 2 + side * 3 + look, y + 1, 1, blink ? 1 : 2, blink ? Light : 0xffe27a);
  px(x + 4 + look, y + 3, 0xff9db0);
  const int tail = roundI(sinf(f * 0.18f) * 2);
  line(x + 8, y + 11, x + 11, y + 9 + tail, Fur);
  clip = Everything;
}

// ---------- the still parts, redrawn when the song, weather or time changes ----------
void drawRoom(const Room::State &s)
{
  using Room::Music;
  const bool on = s.music != Music::None;
  accent = s.accent;
  warm = s.warm;
  day = daylight(s.skyHour) * (1 - grayness(s.sky) * 0.4f);
  const bool lampOn = day < 0.62f;
  ambient = mix(0x4a4a86, 0xfffaf2, day);
  buildLightMap(s, lampOn);

  const Color wall = mix(0xe8d9d2, accent, 0.42f), wall2 = mix(wall, accent, 0.22f), wood = 0xc98a55;
  buf = bg;
  clip = Everything;
  shade = Shade::Lit;

  // striped wall, panels and floor boards
  for (int y = 0; y < 88; y++)
    for (int x = 0; x < W; x++) px(x, y, x % 12 < 6 ? wall : wall2);
  box(0, 70, W, 18, mix(wall, 0xfff6ee, 0.45f));
  box(0, 69, W, 1, 0xfff6ee);
  box(0, 70, W, 1, mix(wall, 0, 0.25f));
  for (int x = 4; x < W; x += 24)
  {
    box(x, 74, 18, 1, mix(wall, 0, 0.12f));
    box(x, 74, 1, 10, mix(wall, 0, 0.12f));
    box(x, 84, 18, 1, 0xfff6ee);
    box(x + 17, 74, 1, 11, 0xfff6ee);
  }
  box(0, 87, W, 2, mix(wall, 0, 0.4f));
  for (int y = 89; y < H; y++)
  {
    const int row = (y - 89) / 6;
    for (int x = 0; x < W; x++)
    {
      const bool gap = (y - 89) % 6 == 5 || (x + row * 37) % 58 == 0;
      px(x, y, mix(wood, 0, gap ? 0.38f : noise((x + row * 37) / 58, row) * 0.16f));
    }
  }

  drawRug(s.rug);

  // window
  box(23, 6, 74, 57, 0xfff4e6);
  box(23, 6, 74, 1, 0xffffff);
  box(24, 61, 72, 1, mix(wall, 0, 0.3f));
  for (int y = Glass.y0; y < Glass.y1; y++)
    for (int x = Glass.x0; x < Glass.x1; x++) bg[y * W + x] = Clear;
  box(59, 9, 2, 51, 0xfff4e6);
  box(26, 8, 68, 1, 0xd6bfae);
  box(20, 63, 80, 3, 0xfff4e6);
  box(20, 66, 80, 1, mix(wall, 0, 0.35f));
  if (s.sky == Room::Sky::Snow)
    for (int x = 26; x < 94; x++)
    {
      const int n = 1 + roundI(fabsf(sinf(x * 0.35f)) * 1.6f);
      if (x < 59 || x > 60) box(x, 60 - n, 1, n, 0xffffff);
    }

  // curtains
  box(12, 3, 96, 2, 0x7a4a2c);
  box(10, 2, 3, 4, 0xa76b41);
  box(107, 2, 3, 4, 0xa76b41);
  for (int side = 0; side < 2; side++)
    for (int y = 5; y < 72; y++)
    {
      const int w = y < 44 ? 12 - roundI(sinf((y - 5) / 39.0f * 1.5f) * 4) : 8 + roundI((y - 44) / 28.0f * 3);
      for (int i = 0; i < w; i++)
        px(side ? 104 - i : 15 + i, y, y == 43 || y == 44 ? 0xffe9b8 : mix(warm, 0, (i + y / 20) % 4 == 3 ? 0.3f : i % 4 == 0 ? 0.0f : 0.12f));
    }

  // floor lamp
  shade = lampOn ? Shade::None : Shade::Lit;
  for (int y = 0; y < 15; y++)
  {
    const int w = 4 + floorI(y * 0.45f);
    box(8 - w, 34 + y, w * 2 + 1, 1, lampOn ? mix(0xfff0b8, 0xffb55a, dither(y / 15.0f, 4, 8, y)) : 0xf4dfb8);
  }
  shade = Shade::Lit;
  box(8, 49, 1, 58, 0x4d3a4a);
  oval(8, 108, 7, 2, 0x4d3a4a);

  drawPlant(s.plant);
  drawPoster(s.poster);

  // weather display
  box(104, 39, 43, 27, 0x2b2233);
  box(105, 40, 41, 25, 0x40344b);
  box(106, 41, 39, 23, 0x17111f);

  // album cover
  box(Room::CoverX + 2, Room::CoverY + 2, 40, 41, mix(wall, 0, 0.45f));
  shade = Shade::Dim;
  for (int y = 0; y < 40; y++)
    for (int x = 0; x < 40; x++)
      px(Room::CoverX + x, Room::CoverY + y, on && s.cover ? unpack(s.cover[y * 40 + x]) : (x + y) % 9 < 1 ? 0x6d6480 : 0x584f6b);
  box(Room::CoverX, Room::CoverY, 40, 1, 0xffffff);
  shade = Shade::Lit;

  // stereo and record player
  box(103, 110, 95, 2, mix(wood, 0, 0.6f));
  box(104, 84, 92, 27, 0x6b4027);
  box(104, 84, 92, 1, 0xa9714a);
  box(107, 87, 86, 21, 0x17111f);
  box(110, 111, 6, 3, 0x2b2233);
  box(184, 111, 6, 3, 0x2b2233);
  box(105, 77, 43, 7, 0x8a5535);
  box(105, 77, 43, 1, 0xc98a5c);
  for (int y = 0; y < 10; y++) box(107 + (9 - y) / 3, 67 + y, 39 - (9 - y) / 3 * 2, 1, 0xe6d5c6);
  box(140, 79, 3, 2, s.music == Music::Playing ? 0x7dff9a : 0xff7a5c);
  drawHoliday(s.holiday);
  if (stereoGlow && on)
  {
    // the display lights up its own frame
    shade = Shade::None;
    const Color rim = mix(warm, 0x3a2030, 0.45f);
    box(107, 86, 86, 1, rim);
    box(107, 108, 86, 1, rim);
    box(106, 87, 1, 21, rim);
    box(193, 87, 1, 21, rim);
  }
  shade = Shade::None;
  buf = out;
}

// ---------- the view through the window ----------
void drawWeather(const Room::State &s, uint32_t f)
{
  using Room::Sky;
  clip = Glass;
  Color a, b;
  skyColors(s.skyHour, s.sky, a, b);
  const float d = daylight(s.skyHour), h = s.skyHour;
  const bool open = s.sky == Sky::Sun || s.sky == Sky::Cloud;

  uint16_t bands[8];
  for (int i = 0; i < 8; i++) bands[i] = pack(mix(a, b, i / 6.0f));
  for (int y = Glass.y0; y < Glass.y1; y++)
    for (int x = Glass.x0; x < Glass.x1; x++) buf[y * W + x] = bands[floorI((y - 9) / 44.0f * 6 + bayer(x, y))];

  if (d < 0.3f && open)
    for (int i = 0; i < 22; i++)
      if (noise(i, f >> 3) > 0.12f) px(26 + noise(i) * 68, 9 + noise(i, 2) * 30, i % 4 ? 0xaab4e8 : 0xffffff);
  if (open)
  {
    if (h > 6 && h < 19.2f)
    {
      const float t = (h - 6) / 13.2f, x = 30 + t * 60, y = 33 - sinf(t * Pi) * 16;
      oval(x, y, 8.4f, 8.4f, mix(b, 0xfff2b0, 0.5f));
      oval(x, y, 6, 6, d < 0.8f ? 0xffb45c : 0xfff0a0);
    }
    else
    {
      const float t = fmodf(h + 5, 24) / 11, x = 32 + t * 56, y = 34 - sinf(t * Pi) * 14;
      oval(x, y, 5.4f, 5.4f, 0xfff4d6);
      oval(x + 2.6f, y - 1.6f, 4.4f, 4.4f, a);
    }
  }

  // clouds
  static constexpr int CloudCount[] = {1, 4, 5, 4, 3, 6};
  static constexpr int Puffs[4][3] = {{0, 0, 5}, {6, -2, 6}, {13, 0, 5}, {7, 2, 8}};
  const Color cloud = mix(b, 0xffffff, s.sky == Sky::Storm ? 0.05f : 0.2f + d * 0.55f);
  for (int i = 0; i < CloudCount[static_cast<int>(s.sky)]; i++)
  {
    const float x = 26 + fmodf(noise(i, 7) * 96 + f / (9 + i * 3), 96) - 14, y = 15 + noise(i, 5) * 15;
    for (const auto &p : Puffs) oval(x + p[0], y + p[1], p[2], p[2] * 0.5f, i % 2 ? cloud : mix(cloud, a, 0.2f));
  }

  drawSurprise(s, f);
  if (s.holiday == Room::Holiday::Halloween && d < 0.5f)
    for (int i = 0; i < 3; i++)
    {
      const int x = 26 + static_cast<int>(f * (2 + i) / 4 + i * 31) % 84 - 8, y = 18 + i * 6 + roundI(sinf(f * 0.2f + i * 2) * 3);
      const int flap = (f / 2 + i) % 2;
      box(x, y, 2, 2, 0x120c1e);
      for (int side : {-1, 1}) line(x + side * 2, y, x + side * 4, y - 1 + flap * 2, 0x120c1e);
    }

  // two rows of buildings, with lights on in the near ones
  const Color rows[2] = {mix(b, 0x3a3f78, 0.45f), mix(mix(b, 0x20254f, 0.78f), 0x6b7299, d * 0.45f)};
  for (int row = 0; row < 2; row++)
    for (int i = 0; i < 14; i++)
    {
      const int bw = 6 + row * 2, x = 24 + i * bw - row * 3;
      const int t = (row ? 48 : 40) - floorI(noise(i, row + 20) * 11) + row * 2;
      box(x, t, bw - (i % 3 == 0), 60 - t, rows[row]);
      if (row && d < 0.55f)
        for (int y = t + 2; y < 59; y += 3)
          for (int u = 1; u < bw - 2; u += 2)
            if (noise(x + u, y) > 0.45f + d * 0.5f) px(x + u, y, noise(u, y + x) > 0.3f ? 0xffd27a : 0xff9f5a);
    }

  if (s.sky == Sky::Fog)
  {
    const Color fog = mix(b, 0xffffff, 0.12f + d * 0.2f);
    for (int i = 0; i < 5; i++)
    {
      const int y = 26 + i * 7, o = static_cast<int>(f / (6 + i)) * (i % 2 ? 1 : -1);
      for (int x = 26; x < 94; x++)
      {
        const float v = (sinf((x + o) * 0.09f + i * 2) + 1.15f) * 0.5f;
        for (int j = 0; j < 4; j++)
          if (v > bayer(x, y + j)) px(x, y + j, fog);
      }
    }
  }
  if (s.sky == Sky::Rain || s.sky == Sky::Storm)
  {
    const Color c = mix(b, 0xdff0ff, 0.55f);
    for (int i = 0; i < (s.sky == Sky::Storm ? 40 : 26); i++)
    {
      const float y = 9 + fmodf(noise(i, 1) * 60 + static_cast<float>(f % 58 * (4 + i % 3)), 58), x = 26 + noise(i, 9) * 74 - (y - 9) * 0.22f;
      px(x, y, c);
      px(x, y - 1, c);
      px(x + 1, y - 2, c);
    }
  }
  if (s.sky == Sky::Snow)
    for (int i = 0; i < 34; i++)
    {
      const float y = 9 + fmodf(noise(i, 1) * 60 + (f % 208) * (0.5f + i % 3 * 0.25f), 52);
      const float x = 26 + fmodf(noise(i, 9) * 68 + sinf(f * 0.08f + i) * 3 + 68, 68);
      px(x, y, 0xffffff);
      if (i % 4 == 0) px(x + 1, y, 0xffffff);
    }
  if (s.sky == Sky::Storm)
  {
    const int k = f % 74;
    if (k < 2)
    {
      float x = 70, y = 14;
      for (int i = 0; i < 7; i++)
      {
        const float nx = x + (noise(i, static_cast<int>(f) - k) * 10 - 6), ny = y + 5;
        line(x, y, nx, ny, 0xfff6c0);
        x = nx;
        y = ny;
      }
    }
  }
  clip = Everything;
}

// ---------- clock, weather display, record player, stereo ----------
void digit(int n, int x, int y, Color c, Color core)
{
  // bits: a top, b top right, c bottom right, d bottom, e bottom left, f top left, g middle
  static constexpr uint8_t Tubes[10] = {0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F};
  static constexpr int8_t Parts[7][4] = {{2, 0, 10, 3}, {11, 1, 3, 11}, {11, 13, 3, 11}, {2, 22, 10, 3}, {0, 13, 3, 11}, {0, 1, 3, 11}, {2, 11, 10, 3}};
  static constexpr uint8_t Order[7] = {0, 6, 3, 5, 1, 4, 2};
  for (uint8_t i : Order)
  {
    if (!(Tubes[n] >> i & 1)) continue;
    const auto &p = Parts[i];
    box(x + p[0], y + p[1], p[2], p[3], c);
    if (p[2] > p[3]) box(x + p[0] + 1, y + p[1] + 1, p[2] - 2, 1, core);
    else box(x + p[0] + 1, y + p[1] + 1, 1, p[3] - 2, core);
  }
}

void drawClock(const Room::State &s, uint32_t f)
{
  const Color tube = day > 0.6f ? mix(accent, 0x1c1226, 0.74f) : mix(accent, 0xffffff, 0.3f);
  const Color core = day > 0.6f ? tube : mix(accent, 0xffffff, 0.88f);
  if (s.clockHour < 0)
  {
    for (int i = 0; i < 4; i++) box(117 + i * 17 + (i > 1 ? 6 : 0), 21, 10, 3, tube);
    return;
  }
  int digits[4], count = 0;
  const int hour = s.clock24 ? s.clockHour : (s.clockHour % 12 ? s.clockHour % 12 : 12);
  if (hour >= 10 || s.clock24) digits[count++] = hour / 10;
  digits[count++] = hour % 10;
  digits[count++] = s.clockMinute / 10;
  digits[count++] = s.clockMinute % 10;
  auto advance = [](int n) { return n == 1 ? 6 : 17; };
  int width = 4;
  for (int i = 0; i < count; i++) width += advance(digits[i]);
  int x = 149 - roundI(width / 2.0f) + 1;
  for (int i = 0; i < count; i++)
  {
    if (i == count - 2)
    {
      if (f % 10 < 6)
        for (int y : {17, 25})
        {
          box(x, y, 3, 3, tube);
          px(x + 1, y + 1, core);
        }
      x += 6;
    }
    digit(digits[i], digits[i] == 1 ? x - 11 : x, 10, tube, core);
    x += advance(digits[i]);
  }
}

void drawTemperature(const Room::State &s)
{
  const std::string degree(1, static_cast<char>(0xB0));
  std::string now = s.hasWeather ? std::to_string(s.temperature) + degree : "--";
  if (textWidth(now, 2) > 40) now.pop_back(); // three characters leave no room for the degree sign
  text(now, 126 - roundI((textWidth(now, 2) - 4) / 2.0f), 42, 0xfff1dc, 2);
  if (!s.hasWeather) return;
  std::string high = std::to_string(s.high) + degree, low = std::to_string(s.low) + degree;
  if (textWidth(high) + textWidth(low) > 36)
  {
    high.pop_back();
    low.pop_back();
  }
  text(high, 109, 57, 0xffab70);
  text(low, 144 - textWidth(low), 57, 0x84c5ff);
}

void drawRecord(const Room::State &s, uint32_t f)
{
  const bool playing = s.music == Room::Music::Playing;
  constexpr int cx = 123, cy = 72;
  shade = Shade::Lit;
  oval(cx, cy + 1, 14.5f, 5, 0x8d7b70);
  const bool empty = s.pose.carry == Room::Carry::Record;
  if (s.music != Room::Music::None && !empty)
  {
    oval(cx, cy, 14, 4.6f, 0x1b1522);
    const float a = playing ? fmodf(f * 0.55f, 2 * Pi) : 0.6f;
    for (int r = 7; r <= 13; r += 2)
      for (int k = 0; k < 2; k++)
        for (int j = 0; j < 3; j++)
        {
          const float t = a + k * Pi + j * 0.09f;
          px(roundI(cx + cosf(t) * r), roundI(cy + sinf(t) * r * 0.33f), 0x8f86a3);
        }
    oval(cx, cy, 4.6f, 1.7f, accent);
    px(cx + roundI(cosf(a) * 3), cy + roundI(sinf(a)), 0xffffff);
  }
  else
  {
    oval(cx, cy, 14, 4.6f, 0x4d4358);
    px(cx, cy, 0xffffff);
  }
  oval(142, 69, 2, 1.4f, 0x6d6070);
  if (playing && !empty) line(141, 68, 131, 73, 0xffffff);
  else line(142, 68, 143, 75, 0xffffff);
  shade = Shade::None;
}

void scrolling(const std::string &s, int y, int room, int gap, Color c, uint32_t f)
{
  const int width = textWidth(s);
  if (width <= room)
  {
    text(s, 109, y, c);
    return;
  }
  // Rest for two seconds, then move along until the text comes round again.
  const int offset = std::max(0, static_cast<int>(f % (width + gap + 20)) - 20);
  text(s, 109 - offset, y, c);
  text(s, 109 - offset + width + gap, y, c);
}

void drawStereo(const Room::State &s, uint32_t f)
{
  const Color bright = mix(warm, 0xffffff, 0.35f), soft = mix(warm, 0x17111f, 0.25f);
  clip = {109, 87, 191, 108};
  if (s.music == Room::Music::None)
  {
    scrolling(s.message, 89, 81, 28, soft, f);
    clip = Everything;
    return;
  }
  scrolling(s.title, 89, 81, 28, bright, f);
  clip.x1 = 161;
  scrolling(s.artist, 98, 52, 20, soft, f);
  clip.x1 = 191;
  if (s.music == Room::Music::Paused)
  {
    box(183, 98, 2, 7, bright);
    box(187, 98, 2, 7, bright);
  }
  else
    for (int i = 0; i < 9; i++)
    {
      const int v = 1 + floorI((sinf(f * 0.9f + i * 1.7f) + sinf(f * 0.53f + i * 2.9f) + 2) * 1.7f);
      box(164 + i * 3, 105 - v, 2, v, i > 6 ? 0xff7a5c : bright);
    }
  box(109, 107, 82, 1, mix(soft, 0x17111f, 0.6f));
  box(109, 107, roundI(82 * std::min(1.0f, std::max(0.0f, s.progress))), 1, bright);
  clip = Everything;
}

// ---------- the pets ----------
struct Palette { Color edge, low, mid, top, belly, tip, ink; };
struct Body { int a, b; float n; Palette colors; };
constexpr Body Bodies[Room::PetCount] = {
    {22, 19, 3.1f, {0x3d6b2c, 0x6cab43, 0x97d458, 0xbdee7b, 0xd6f7a2, 0xe8ff9e, 0x211a2b}},
    {22, 18, 2.7f, {0x7a3516, 0xd9742c, 0xf59a44, 0xffbd6b, 0xfff0d6, 0xff9db0, 0x211a2b}},
    {19, 21, 2.3f, {0x6f6bb8, 0xb9b8ee, 0xdcdcff, 0xffffff, 0xeeeeff, 0xffffff, 0x211a2b}},
    {23, 18, 7.0f, {0x3c4a63, 0x8193b3, 0xaebfd9, 0xdbe7f7, 0x17202f, 0xff6b5c, 0x7ff5e6}},
    {23, 17, 2.5f, {0x9c3b63, 0xf08fb0, 0xffb3cb, 0xffd3e1, 0xffeaf0, 0xe8447e, 0x211a2b}}};

enum class Mood : uint8_t { Dance, Chill, Sleep, Idle };

// A rounded shape. The widths are worked out per row, so the slow math runs a few
// dozen times instead of once per pixel.
template <typename Fill>
void blob(int cx, int cy, float a, float b, float n, Color edge, Fill fill, bool rim = true, int open = 99)
{
  a += 0.4f;
  b += 0.4f;
  const int top = static_cast<int>(ceilf(b));
  float half[64];
  const auto width = [&](int y) -> float {
    const float v = fabsf(y / b);
    if (v > 1) return -1;
    if (n == 2) return a * sqrtf(1 - v * v);
    return a * powf(1 - powf(v, n), 1 / n);
  };
  for (int y = -top - 1; y <= top + 1; y++) half[y + top + 1] = width(y);
  for (int y = -top; y <= top; y++)
  {
    const float here = half[y + top + 1], up = half[y + top], down = half[y + top + 2];
    if (here < 0) continue;
    const int w = static_cast<int>(here);
    for (int x = -w; x <= w; x++)
    {
      const int ax = abs(x);
      const bool isEdge = rim && y < open && (ax + 1 > here || ax > up || ax > down);
      px(cx + x, cy + y, isEdge ? edge : fill(x, y));
    }
  }
}

void drawPet(const Room::State &s, uint32_t f)
{
  using Room::Music;
  using Room::Pet;
  using Room::Sky;
  const Pet kind = s.pet;
  const Body &body = Bodies[static_cast<int>(kind)];
  const Palette &G = body.colors;
  using Room::Action;
  using Room::Carry;
  const Room::Pose &pose = s.pose;
  const int cx = pose.x, ground = pose.ground;
  const bool busy = pose.action != Action::Stand;
  const bool walking = pose.action == Action::Walk, back = pose.action == Action::Window, sitting = pose.action == Action::Sit;
  const bool reaching = pose.carry != Carry::Nothing || pose.action == Action::Record;
  constexpr Color White = 0xffffff;
  const Mood mood = busy ? Mood::Idle : s.music == Music::Playing ? Mood::Dance : s.music == Music::Paused ? Mood::Chill : s.bedtime ? Mood::Sleep : Mood::Idle;
  const bool dance = mood == Mood::Dance, sleep = mood == Mood::Sleep;
  const int k = static_cast<int>(f % 1000000), i = k % 8;

  static constexpr int8_t Bob[] = {0, -2, -3, -2, 0, -2, -3, -2};
  static constexpr int8_t Sway[] = {-3, -2, 0, 2, 3, 2, 0, -2};
  static constexpr int8_t Lag[] = {-2, -1, 1, 2, 2, 1, -1, -2};
  static constexpr int8_t ArmUp[] = {-10, -7, -2, 3, 6, 3, -2, -7};
  static constexpr int8_t Glance[] = {0, 0, 0, 2, 2, 2, 0, -2, -2, 0};
  const int bob = dance ? Bob[i] : walking ? -(k % 4 < 2) : 0, sway = dance ? Sway[i] : 0, lag = dance ? Lag[i] : 0, droop = sleep ? 3 : 0;
  const int breath = sleep ? roundI(sinf(k * 0.16f)) : dance ? (i % 4 == 0 ? 1 : 0) : roundI(sinf(k * 0.22f) * 0.6f);
  const int a = body.a + (breath > 0), b = body.b - (breath > 0);
  const int x = cx + sway;
  const int y = ground - 3 - b + bob + (sleep ? 2 : sitting ? 4 : 0) - (kind == Pet::Ghost && !sleep ? 4 + roundI(sinf(k * 0.18f) * 2) : 0);
  const int feetSway = roundI(sway / 3.0f), shadowSway = roundI(sway / 2.0f);

  // shadow
  for (int v = -2; v <= 2; v++)
    for (int u = -24; u <= 24; u++)
      if ((u * u) / (576.0f + bob * 30) + (v * v) / 6.0f <= 1)
      {
        uint16_t &p = buf[(ground + 3 + v) * W + cx + u + shadowSway];
        p = pack(mix(unpack(p), 0x1a1030, 0.42f));
      }

  shade = Shade::Pet;
  petLight = day < 0.6f ? 0.46f : 0.26f;
  const auto solid = [](Color c) { return [c](int, int) { return c; }; };
  const auto capsule = [&](int side) { return [&G, side](int u, int) { return u * side > 1 ? G.low : G.mid; }; };

  if (kind == Pet::Buddy)
    for (int side : {-1, 1})
    {
      const float ex = x + side * (11 + droop * 0.6f);
      const int ey = y - b - 4 + droop;
      blob(roundI(ex - lag * 0.4f), ey, 5, 10, 2.4f, G.edge, capsule(side));
      blob(roundI(ex - lag), ey - 10, 4, 4, 2, G.edge, [&](int u, int v) { return u < 0 && v < 0 ? White : G.tip; });
    }

  if (kind == Pet::Cat)
  {
    const float wag = sinf(k * (dance ? 0.8f : 0.16f)) * (sleep ? 0.5f : 3.0f);
    for (int layer = 0; layer < 2; layer++)
      for (int t = 0; t <= 20; t++)
      {
        const float q = t / 20.0f;
        const Color c = !layer ? G.edge : t > 16 ? G.belly : t % 6 < 2 ? G.low : G.mid;
        blob(roundI(x + a - 3 + sinf(q * 2.6f) * 13 + wag * q * q), roundI(ground - 5 - q * 28), 4 - layer, 4 - layer, 2, G.edge, solid(c), false);
      }
    for (int side : {-1, 1})
      for (int v = 0; v < 15; v++)
      {
        const int w = floorI(v * 0.8f), ex = x + side * (14 + (droop ? 2 : 0)) - roundI(lag * 0.4f), ey = y - b - 9 + v + droop;
        for (int u = -w; u <= w; u++)
          px(ex + u + side * roundI((14 - v) * 0.15f), ey, abs(u) >= w || v == 0 ? G.edge : abs(u) < w - 3 && v > 5 ? G.tip : G.mid);
      }
  }

  if (kind == Pet::Robot)
  {
    box(x - 1, y - b - 9, 3, 9, G.edge);
    box(x, y - b - 9, 1, 9, G.low);
    const bool blink = dance ? i % 4 < 2 : k % 16 < 8;
    blob(x - roundI(lag * 0.5f), y - b - 12, 4, 4, 2, G.edge, [&](int u, int v) { return blink ? (u < 0 && v < 0 ? White : G.tip) : mix(G.tip, 0, 0.45f); });
    for (int side : {-1, 1})
    {
      box(x + side * (a + 1) - (side < 0 ? 3 : 0), y - 9, 4, 12, G.edge);
      box(x + side * (a + 1) - (side < 0 ? 2 : -1), y - 8, 2, 10, G.low);
    }
  }

  if (kind == Pet::Axolotl)
  {
    for (int layer = 0; layer < 2; layer++)
      for (int t = 0; t <= 12; t++)
      {
        const float r = 6 - layer - t * 0.25f;
        blob(roundI(x + a - 4 + t * 1.5f), roundI(ground - 8 - t * 0.5f + sinf(k * 0.3f + t * 0.4f) * 1.5f), r, r, 2, G.edge, solid(layer ? G.low : G.edge), false);
      }
    for (int side : {-1, 1})
      for (int j = 0; j < 3; j++)
      {
        const float angle = -1.12f + j * 0.52f, wave = sinf(k * (dance ? 0.8f : 0.2f) + j) * 1.6f + droop * 0.6f;
        const float ca = cosf(angle) * 1.1f, sa = sinf(angle) * 1.1f;
        for (int layer = 0; layer < 2; layer++)
          for (int t = 0; t <= 12; t++)
            blob(roundI(x + side * (15 + j * 2 + ca * t)), roundI(y - 9 + j * 4 + sa * t + wave * t / 12), 3 - layer, 3 - layer, 2, G.edge,
                 solid(!layer ? G.edge : t % 3 == 0 ? mix(G.tip, White, 0.4f) : G.tip), false);
      }
  }

  // feet and resting arms
  if (kind == Pet::Robot)
    for (int side : {-1, 1})
    {
      const int fx = cx + side * (sitting ? 13 : 11) + feetSway;
      box(fx - 8, ground - 4, 17, 8, G.edge);
      box(fx - 7, ground - 3, 15, 3, G.low);
      for (int t = 0; t < 4; t++) box(fx - 6 + t * 4, ground + 1, 2, 2, G.top);
    }
  else if (kind != Pet::Ghost)
    for (int side : {-1, 1})
    {
      if (sitting) continue; // drawn in front of him later
      const int lift = (dance && (i < 4 ? side < 0 : side > 0) && bob < -1) || (walking && k / 2 % 2 == (side > 0)) ? -2 : 0;
      blob(cx + side * 10 + feetSway, ground + lift, 8, 4, 2.2f, G.edge, [&](int, int v) { return v < 0 ? G.mid : G.low; });
    }
  if (!dance)
    for (int side : {-1, 1})
      if (!reaching || side < 0) blob(x + side * (kind == Pet::Ghost ? a - 1 : a), y + (kind == Pet::Axolotl ? 9 : 6), 5, kind == Pet::Ghost || kind == Pet::Axolotl ? 6 : 9, 2.4f, G.edge, capsule(side));

  // body
  if (kind == Pet::Ghost)
    for (int u = -a; u <= a; u++)
    {
      const int end = y + b - 1 + roundI(sinf(u * 0.62f + k * 0.35f) * 2.2f);
      for (int v = y; v <= end; v++) px(x + u, v, abs(u) == a || v >= end ? G.edge : u > 9 + bayer(u & 3, v & 3) * 2 ? G.low : G.mid);
    }
  blob(x, y, a, b, body.n, G.edge, [&](int u, int v) -> Color {
        const float t = (u * 0.35f + v) / b + (bayer(u & 3, v & 3) - 0.5f) * 0.22f;
        if (kind == Pet::Robot && !back)
        {
          if (abs(u) <= 17 && v > -13 && v <= 9) return abs(u) == 17 || v == -12 || v == 9 ? G.edge : G.belly;
          return v > 12 && abs(u) < 9 && u % 3 == 0 ? G.edge : t < -0.5f ? G.top : t > 0.6f ? G.low : G.mid;
        }
        if (kind == Pet::Ghost) return u > 9 + std::max(0, 4 - v) * 0.55f + bayer(u & 3, v & 3) * 2 ? G.low : t < -0.4f ? G.top : G.mid;
        if (kind == Pet::Cat)
        {
          if (v < -b + 8 && (abs(u) < 2 || abs(abs(u) - 6) < 2)) return G.low;
          if (abs(u) > a - 7 && (v + 40) % 6 < 2 && v > -4) return G.low;
        }
        if (!back && v > 1 && (u * u) / 196.0f + ((v - 9) * (v - 9)) / 121.0f < 1) return G.belly;
        return t < -0.62f ? G.top : t > 0.52f ? G.low : G.mid; }, true, kind == Pet::Ghost ? 3 : 99);

  const auto raisedArm = [&](int side, int up) {
      for (int layer = 0; layer < 2; layer++)
        for (int t = 2; t <= 9; t++)
          blob(roundI(x + side * (a - 2 + t * 0.95f)), roundI(y + 3 + up * t / 8.0f), 4 - layer, 4 - layer, 2, G.edge, solid(layer ? G.mid : G.edge), false);
      blob(x + side * (a + 7), roundI(y + 2 + up * 9 / 8.0f), 2, 2, 2, G.edge, solid(G.top), false);
  };
  if (dance)
    for (int side : {-1, 1}) raisedArm(side, ArmUp[(i + (side < 0 ? 0 : 4)) % 8]);
  if (reaching)
  {
    const int up = pose.action == Action::Record ? -8 : pose.action == Action::Water ? -13 : -4;
    const int hx = x + a + 7, hy = y + 2 + up * 9 / 8;
    if (pose.carry != Carry::Record) raisedArm(1, up); // the hand goes in front of a record, but behind the can
    if (pose.carry == Carry::Record)
    {
      oval(hx + 1, hy - 7, 6.4f, 6.4f, 0x1b1522);
      oval(hx + 1, hy - 7, 4.3f, 4.3f, 0x3a3347);
      oval(hx + 1, hy - 7, 3.4f, 3.4f, 0x1b1522);
      oval(hx + 1, hy - 7, 2, 2, accent);
      px(hx + 1, hy - 7, White);
      raisedArm(1, up);
    }
    if (pose.carry == Carry::Can)
    {
      const bool pouring = pose.action == Action::Water;
      box(hx - 3, hy - 8, 8, 7, 0x5b8fd6);
      box(hx - 3, hy - 8, 8, 1, 0x8fb8f0);
      box(hx - 2, hy - 11, 6, 1, 0x3f6cb0);
      box(hx - 2, hy - 11, 1, 3, 0x3f6cb0);
      box(hx + 3, hy - 11, 1, 3, 0x3f6cb0);
      line(hx + 5, hy - 4, hx + 10, hy - 8, 0x5b8fd6);
      box(hx + 9, hy - 10, 2, 3, 0x8fb8f0);
      if (pouring && pose.time > 6)
        for (int j = 0; j < 5; j++) px(hx + 11 + j % 3, hy - 8 + (pose.time * 2 + j * 5) % 16, 0x9fd8ff);
    }
  }
  if (sitting && kind != Pet::Robot && kind != Pet::Ghost)
    for (int side : {-1, 1})
    {
      const int tap = k / 6 % 7 == (side > 0 ? 1 : 2);
      blob(cx + side * 12, ground - tap, 6, 5, 2.2f, G.edge, [&](int u, int v) { return u * u + v * v < 9 ? G.belly : G.mid; });
    }

  // face
  const int look = walking ? pose.facing * 3 : reaching ? 3 : mood == Mood::Idle ? Glance[k / 9 % 10] : 0, ey = y - 5;
  const bool blink = sleep || k % 43 > 40;
  if (!back)
  {
  for (int side : {-1, 1})
  {
    const int u = x + side * 9 + look - 2;
    if (dance && i > 3)
    {
      box(u, ey + 2, 1, 2, G.ink);
      box(u + 1, ey + 1, 3, 1, G.ink);
      box(u + 4, ey + 2, 1, 2, G.ink);
    }
    else if (blink)
    {
      box(u, ey + 3, 5, 1, G.ink);
      if (sleep)
      {
        px(u - 1, ey + 2, G.ink);
        px(u + 5, ey + 2, G.ink);
      }
    }
    else
    {
      box(u, ey + 1, 5, 5, G.ink);
      box(u + 1, ey, 3, 7, G.ink);
      if (kind != Pet::Robot)
      {
        box(u + 1, ey + 1, 2, 2, White);
        px(u + 3, ey + 5, 0x8a7da8);
      }
      if (mood == Mood::Chill) box(u, ey, 5, 2, kind == Pet::Robot ? G.belly : G.low);
    }
    box(x + side * 15 - 2, ey + 7, 4, 2, 0xff9db0);
  }
  if (dance)
  {
    box(x - 3, ey + 7, 7, 1, G.ink);
    box(x - 2, ey + 8, 5, 2, 0xa83252);
    box(x - 1, ey + 10, 3, 1, 0xff8fa8);
  }
  else if (sleep) box(x - 1, ey + 8, 2, 2, G.ink);
  else
  {
    px(x - 3 + look, ey + 7, G.ink);
    box(x - 2 + look, ey + 8, 2, 1, G.ink);
    px(x + look, ey + 7, G.ink);
    box(x + 1 + look, ey + 8, 2, 1, G.ink);
    px(x + 3 + look, ey + 7, G.ink);
  }
  if (kind == Pet::Cat)
  {
    box(x - 1 + look, ey + 5, 3, 2, 0xe8607a);
    for (int side : {-1, 1})
    {
      line(x + side * 18, ey + 6, x + side * 26, ey + 5, 0xfff0d6);
      line(x + side * 18, ey + 9, x + side * 26, ey + 10, 0xfff0d6);
    }
  }

  }

  // what he wears
  const int top = y - b;
  const auto dome = [&](int row) { const float q = (9 - row) / 10.0f; return roundI(sqrtf(1 - q * q) * 15); };
  if (sleep)
  {
    for (int v = 0; v < 13; v++)
    {
      const int q = 12 - floorI(v * 0.85f);
      box(x - q + floorI(v * v * 0.09f), top + 2 - v, q * 2, 1, v / 3 % 2 ? 0x8fa8ff : 0x5b74e0);
    }
    box(x - 13, top + 1, 27, 4, 0xf4f6ff);
    oval(x + 17, top - 8, 3, 3, White);
    for (int v = 0; v < 17; v++)
    {
      const int row = y + 7 + v, half = roundI(25 + v * 0.25f);
      if (row >= ground + 4) break;
      for (int u = -half; u <= half; u++)
      {
        const bool p = (u + 60) / 6 % 2, q = v / 4 % 2;
        px(cx + u, row, v < 2 ? 0xfff1e2 : mix(warm, accent, p && q ? 0.75f : p || q ? 0.4f : 0));
      }
    }
    shade = Shade::None;
    for (int j = 0; j < 3; j++)
    {
      const float t = fmodf(k * 0.5f + j * 13, 39);
      const int zx = roundI(x + 24 + t * 0.35f + sinf(t * 0.4f) * 2), zy = roundI(top + 2 - t * 0.55f), n = t < 13 ? 3 : 4;
      const Color c = mix(accent, White, 0.75f);
      box(zx, zy, n, 1, c);
      for (int q = 1; q < n - 1; q++) px(zx + n - 1 - q, zy + q, c);
      box(zx, zy + n - 1, n, 1, c);
    }
  }
  else if (s.holiday == Room::Holiday::Birthday)
  {
    for (int v = 0; v < 15; v++) box(x - v * 2 / 5, top - 12 + v, v * 4 / 5 + 1, 1, v / 3 % 2 ? 0xffd23f : 0xff6b95);
    oval(x, top - 13, 2, 2, White);
  }
  else if (s.sky == Sky::Rain || s.sky == Sky::Storm)
  {
    for (int v = 0; v < 10; v++) box(x - dome(v), top - 6 + v, dome(v) * 2 + 1, 1, v < 3 ? 0xffe98a : 0xffc93d);
    box(x - 19, top + 4, 39, 3, 0xffc93d);
    box(x - 19, top + 6, 39, 1, 0xc98a1a);
  }
  else if (s.sky == Sky::Snow)
  {
    for (int v = 0; v < 10; v++) box(x - dome(v), top - 6 + v, dome(v) * 2 + 1, 1, v % 4 < 2 ? 0xff6b6b : 0xfff4ee);
    box(x - 16, top + 4, 33, 3, 0xd94a55);
    oval(x, top - 8, 3, 3, White);
    box(x - 18, y + 7, 37, 4, 0xff6b6b);
    box(x + 7, y + 10, 6, 9, 0xff6b6b);
    box(x + 7, y + 17, 6, 2, 0xfff4ee);
  }
  else if (s.holiday == Room::Holiday::Winter)
  {
    for (int v = 0; v < 13; v++)
    {
      const int half = 12 - floorI(v * 0.85f);
      box(x - half + floorI(v * v * 0.09f), top + 2 - v, half * 2, 1, v % 5 == 4 ? 0xb8323f : 0xe5404d);
    }
    box(x - 14, top + 1, 29, 4, White);
    oval(x + 17, top - 8, 3, 3, White);
  }
  else if (s.sky == Sky::Sun && s.skyHour > 8 && s.skyHour < 18 && !back)
  {
    const Color frame = kind == Pet::Robot ? 0xff5a4d : 0x211a2b;
    for (int side : {-1, 1})
    {
      const int u = x + side * 9 + look;
      box(u - 5, ey, 11, 6, frame);
      box(u - 3, ey + 6, 7, 1, frame);
      box(u - 3, ey + 1, 3, 1, 0x8fb6ff);
      px(u - 4, ey + 2, 0x8fb6ff);
    }
    box(x - 4 + look, ey + 1, 9, 1, frame);
  }
  shade = Shade::None;

  // a heart when he is pleased with himself
  if ((pose.action == Action::Water && pose.time > 34) || (sitting && k % 140 < 14))
  {
    const int hx = x - 24, hy = top + 2 - (pose.action == Action::Water ? pose.time - 34 : k % 140) / 2;
    box(hx, hy, 2, 3, 0xff6b95);
    box(hx + 3, hy, 2, 3, 0xff6b95);
    box(hx + 1, hy + 1, 3, 3, 0xff6b95);
    px(hx + 2, hy + 4, 0xff6b95);
    px(hx, hy, 0xffd0de);
  }

  // music notes
  if (dance)
    for (int j = 0; j < 3; j++)
    {
      const int t = (k + j * 9) % 27;
      const float drift = sinf(t * 0.5f) * 2;
      const int nx = roundI(j % 2 ? x - 31 - t * 0.25f + drift : x + 29 + t * 0.15f + drift), ny = roundI(76 - t * 1.15f);
      const Color c = j % 2 ? warm : mix(accent, White, 0.6f);
      box(nx + 3, ny, 1, 7, c);
      box(nx + 4, ny, 2, 2, c);
      box(nx, ny + 5, 4, 3, c);
    }
}

// Everything the still parts depend on.
struct RoomKey
{
  uint32_t accent, warm, coverVersion;
  int bucket;
  Room::Music music;
  Room::Sky sky;
  Room::Rug rug;
  Room::Plant plant;
  Room::Poster poster;
  Room::Holiday holiday;
  bool operator==(const RoomKey &o) const
  {
    return accent == o.accent && warm == o.warm && coverVersion == o.coverVersion && bucket == o.bucket && music == o.music && sky == o.sky &&
           rug == o.rug && plant == o.plant && poster == o.poster && holiday == o.holiday;
  }
};
RoomKey lastKey{};
bool hasKey = false;
} // namespace

void Room::begin(uint16_t *pixelBuffer, uint16_t *backgroundBuffer, uint8_t *lightBuffer)
{
  out = pixelBuffer;
  bg = backgroundBuffer;
  lightMap = lightBuffer;
  buf = out;
  hasKey = false;
  memset(tileHash, 0, sizeof(tileHash));
}

bool Room::draw(const State &s, uint32_t f)
{
  const RoomKey key{s.accent, s.warm, s.coverVersion, static_cast<int>(s.skyHour * 12), s.music, s.sky, s.rug, s.plant, s.poster, s.holiday};
  const bool redraw = !hasKey || !(key == lastKey);
  if (redraw)
  {
    lastKey = key;
    hasKey = true;
    drawRoom(s);
  }

  buf = out;
  shade = Shade::None;
  clip = Everything;
  drawWeather(s, f);
  for (int i = 0; i < W * H; i++)
    if (bg[i] != Clear) out[i] = bg[i];
  if (s.surprise == Surprise::Cat) drawSillCat(s, f);
  drawHolidayLights(s.holiday, f);
  drawClock(s, f);
  drawTemperature(s);
  drawRecord(s, f);
  drawStereo(s, f);
  drawPet(s, f);

  for (int ty = 0; ty < TilesY; ty++)
    for (int tx = 0; tx < TilesX; tx++)
    {
      uint32_t h = 2166136261u;
      for (int y = 0; y < Tile; y++)
      {
        const uint16_t *row = out + (ty * Tile + y) * W + tx * Tile;
        for (int x = 0; x < Tile; x += 2) h = (h ^ (row[x] | static_cast<uint32_t>(row[x + 1]) << 16)) * 16777619u;
      }
      const int t = ty * TilesX + tx;
      tileChanged[t] = h != tileHash[t];
      tileHash[t] = h;
    }
  return redraw;
}

bool Room::changed(int tileX, int tileY) { return tileChanged[tileY * TilesX + tileX]; }
void Room::markAllChanged() { memset(tileHash, 0, sizeof(tileHash)); }
const uint16_t *Room::pixels() { return out; }

uint16_t Room::coverLight(uint16_t color, int x, int y)
{
  const Color c = unpack(color);
  return pack(mix(lit(c, x, y), c, 0.55f));
}

std::string Room::toFont(const std::string &s)
{
  // U+00C0 to U+017F without their accents. '*' marks letters that become two.
  static const char Latin[] =
      "AAAAAA*CEEEEIIIIDNOOOOOxOUUUUY**aaaaaa*ceeeeiiiidnooooo/ouuuuy*y"
      "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIi**JjKkkLlLlLlLlLl"
      "NnNnNnnNnOoOoOo**RrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs";
  std::string result;
  for (size_t i = 0; i < s.size();)
  {
    const uint8_t lead = s[i];
    uint32_t code = lead;
    int extra = 0;
    if (lead >= 0xF0) { code = lead & 7; extra = 3; }
    else if (lead >= 0xE0) { code = lead & 15; extra = 2; }
    else if (lead >= 0xC0) { code = lead & 31; extra = 1; }
    i++;
    while (extra-- > 0 && i < s.size() && (s[i] & 0xC0) == 0x80) code = code << 6 | (s[i++] & 63);

    if (code >= 32 && code < 127) result += static_cast<char>(code);
    else if (code == 0xC6) result += "AE";
    else if (code == 0xE6) result += "ae";
    else if (code == 0xDF) result += "ss";
    else if (code == 0xDE) result += "Th";
    else if (code == 0xFE) result += "th";
    else if (code == 0x132) result += "IJ";
    else if (code == 0x133) result += "ij";
    else if (code == 0x152) result += "OE";
    else if (code == 0x153) result += "oe";
    else if (code >= 0xC0 && code <= 0x17F) result += Latin[code - 0xC0];
    else if (code == 0xA0 || code == 0x3000) result += ' ';
    else if (code == 0xB0) result += static_cast<char>(0xB0);
    else if (code == 0x2018 || code == 0x2019 || code == 0xB4) result += '\'';
    else if (code == 0x201C || code == 0x201D) result += '"';
    else if (code >= 0x2010 && code <= 0x2015) result += '-';
    else if (code == 0x2026) result += "...";
    else if ((code >= 0x300 && code <= 0x36F) || (code >= 0x200B && code <= 0x200F) || (code >= 0xFE00 && code <= 0xFE0F)) {}
    else if (code >= 32 && (result.empty() || result.back() != '?')) result += '?';
  }
  return result;
}

float Room::daylight(float hour) { return ::daylight(hour); }

Room::Sky Room::skyFromCode(int code)
{
  if (code < 0) return Sky::Cloud;
  if (code <= 1) return Sky::Sun;
  if (code <= 3) return Sky::Cloud;
  if (code == 45 || code == 48) return Sky::Fog;
  if ((code >= 71 && code <= 77) || code == 85 || code == 86) return Sky::Snow;
  if (code >= 95) return Sky::Storm;
  return Sky::Rain;
}
