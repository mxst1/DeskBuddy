#include "AlbumColors.h"

#include <algorithm>
#include <cmath>

namespace
{
struct Hsv { float h, s, v; };

Hsv toHsv(float r, float g, float b)
{
  const float high = std::max({r, g, b}), low = std::min({r, g, b}), range = high - low;
  float h = 0;
  if (range > 0)
  {
    if (high == r) h = fmodf((g - b) / range + 6, 6);
    else if (high == g) h = (b - r) / range + 2;
    else h = (r - g) / range + 4;
  }
  return {h * 60, high > 0 ? range / high : 0, high};
}

uint32_t toRgb(float h, float s, float v)
{
  const auto part = [&](float n) {
    const float k = fmodf(n + h / 60, 6);
    return static_cast<uint32_t>((v - v * s * std::max(0.0f, std::min({k, 4 - k, 1.0f}))) * 255 + 0.5f);
  };
  return part(5) << 16 | part(3) << 8 | part(1);
}

float clamp(float v, float low, float high) { return std::min(high, std::max(low, v)); }
} // namespace

void AlbumColors::shrink(const uint16_t *source, int width, int height, uint16_t *target, int size)
{
  const int side = std::min(width, height), left = (width - side) / 2, top = (height - side) / 2;
  for (int y = 0; y < size; y++)
    for (int x = 0; x < size; x++)
    {
      const int x0 = left + x * side / size, x1 = std::max(x0 + 1, left + (x + 1) * side / size);
      const int y0 = top + y * side / size, y1 = std::max(y0 + 1, top + (y + 1) * side / size);
      uint32_t r = 0, g = 0, b = 0;
      for (int v = y0; v < y1; v++)
        for (int u = x0; u < x1; u++)
        {
          const uint16_t c = source[v * width + u];
          r += c >> 11;
          g += c >> 5 & 63;
          b += c & 31;
        }
      const uint32_t n = (x1 - x0) * (y1 - y0);
      target[y * size + x] = (r + n / 2) / n << 11 | (g + n / 2) / n << 5 | (b + n / 2) / n;
    }
}

void AlbumColors::pick(const uint16_t *pixels, int count, uint32_t &accent, uint32_t &warm)
{
  // Sort the colorful pixels into 24 hues and see which hue there is most of.
  constexpr int Bins = 24;
  float weight[Bins] = {}, saturation[Bins] = {}, value[Bins] = {}, sinSum[Bins] = {}, cosSum[Bins] = {};
  float total = 0;
  for (int i = 0; i < count; i++)
  {
    const uint16_t c = pixels[i];
    const Hsv p = toHsv((c >> 11) / 31.0f, (c >> 5 & 63) / 63.0f, (c & 31) / 31.0f);
    if (p.s < 0.18f || p.v < 0.12f) continue;
    const float w = p.s * p.s * p.v;
    const int bin = static_cast<int>(p.h / (360.0f / Bins)) % Bins;
    weight[bin] += w;
    saturation[bin] += p.s * w;
    value[bin] += p.v * w;
    sinSum[bin] += sinf(p.h * 0.0174533f) * w;
    cosSum[bin] += cosf(p.h * 0.0174533f) * w;
    total += w;
  }

  accent = 0x7d86a6;
  warm = 0xffc27a;
  if (total < count * 0.004f) return; // a gray cover

  const auto around = [&](const float *v, int i) { return v[(i + Bins - 1) % Bins] * 0.6f + v[i] + v[(i + 1) % Bins] * 0.6f; };
  const auto hue = [&](int i) {
    const float h = atan2f(around(sinSum, i), around(cosSum, i)) / 0.0174533f;
    return h < 0 ? h + 360 : h;
  };
  int best = 0;
  for (int i = 1; i < Bins; i++)
    if (around(weight, i) > around(weight, best)) best = i;
  const float mainWeight = around(weight, best), mainHue = hue(best);
  accent = toRgb(mainHue, clamp(around(saturation, best) / mainWeight, 0.35f, 0.85f), clamp(around(value, best) / mainWeight, 0.62f, 0.95f));

  // The second color is the next most common hue that looks clearly different.
  int second = -1;
  for (int i = 0; i < Bins; i++)
  {
    const int apart = std::min(abs(i - best), Bins - abs(i - best));
    if (apart >= 3 && (second < 0 || around(weight, i) > around(weight, second))) second = i;
  }
  if (second >= 0 && around(weight, second) > mainWeight * 0.06f)
    warm = toRgb(hue(second), clamp(around(saturation, second) / around(weight, second), 0.3f, 0.7f), 1.0f);
  else if (mainHue > 15 && mainHue < 60)
    warm = 0xffe6a8; // orange walls need lighter curtains
}
