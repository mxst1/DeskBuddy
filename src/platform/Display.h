#pragma once

#include <cstdint>

namespace Display
{
void begin();
void draw(int x, int y, int width, int height, uint16_t *colors);
} // namespace Display
