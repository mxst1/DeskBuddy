#pragma once

#include <cstdint>
#include <string>

namespace AlbumArt
{
constexpr int SmallSize = 40;
constexpr int LargeSize = 160;

struct Cover
{
  uint16_t small[SmallSize * SmallSize];
  uint16_t large[LargeSize * LargeSize];
  uint32_t accent;
  uint32_t warm;
};

void begin();
void load(const std::string &url);
bool service(); // true when a new cover has arrived
const Cover *coverFor(const std::string &url);
} // namespace AlbumArt
