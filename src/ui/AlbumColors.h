#pragma once

#include <cstdint>

// Turns an album cover into the colors of the room. Plain C++, no hardware.
namespace AlbumColors
{
// Shrinks an RGB565 picture to size x size, cropping the longer side.
void shrink(const uint16_t *source, int width, int height, uint16_t *target, int size);

// accent colors the walls, rug and clock. warm colors the curtains and stereo.
void pick(const uint16_t *pixels, int count, uint32_t &accent, uint32_t &warm);
} // namespace AlbumColors
