#include "Screen.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include "PetBrain.h"
#include "platform/Display.h"

#define Serial Serial0

namespace
{
constexpr uint32_t FrameMs = 100;
constexpr int Block = 4; // one room pixel is 4x4 screen pixels
constexpr int TileSize = Room::Tile * Block;
constexpr int TilesPerPush = 4;
constexpr int LargeSize = Room::CoverSize * Block;

Room::State room;
uint16_t *pixels = nullptr;
uint16_t *litCover = nullptr;
const uint16_t *largeCover = nullptr;
bool largeCoverChanged = false;
bool redrawAll = true;
SemaphoreHandle_t pictureMutex = nullptr;

// Small and in internal memory on purpose: a big buffer in PSRAM can starve the display.
uint16_t tileBuffer[TilesPerPush * TileSize * TileSize];

int brightness = 100;
uint16_t redTable[32];
uint16_t greenTable[64];
uint16_t blueTable[32];

uint32_t frame = 0;
uint32_t nextFrameAt = 0;
uint32_t slowest = 0;
uint32_t timeSum = 0;
uint32_t timeCount = 0;

inline uint16_t dimmed(uint16_t c)
{
  return redTable[c >> 11] | greenTable[c >> 5 & 63] | blueTable[c & 31];
}

// The room's light falls on the detailed cover too.
void lightLargeCover()
{
  for (int y = 0; y < LargeSize; y++)
  {
    for (int x = 0; x < LargeSize; x++)
    {
      litCover[y * LargeSize + x] = Room::coverLight(
          largeCover[y * LargeSize + x],
          Room::CoverX + x / Block,
          Room::CoverY + y / Block);
    }
  }
}

void pushTiles(int tileX, int tileY, int count)
{
  const int width = count * TileSize;
  for (int y = 0; y < TileSize; y++)
  {
    const int roomY = tileY * Room::Tile + y / Block;
    const uint16_t *source = pixels + roomY * Room::Width + tileX * Room::Tile;
    uint16_t *target = tileBuffer + y * width;

    if (y % Block && !largeCover)
    {
      memcpy(target, target - width, width * sizeof(uint16_t));
      continue;
    }

    for (int x = 0; x < width / Block; x++)
    {
      const int roomX = tileX * Room::Tile + x;
      const int coverX = roomX - Room::CoverX;
      const int coverY = roomY - Room::CoverY;
      if (largeCover && coverX >= 0 && coverX < Room::CoverSize && coverY > 0 && coverY < Room::CoverSize)
      {
        const uint16_t *detail = litCover + (coverY * Block + y % Block) * LargeSize + coverX * Block;
        for (int i = 0; i < Block; i++)
        {
          target[x * Block + i] = dimmed(detail[i]);
        }
        continue;
      }
      const uint16_t color = dimmed(source[x]);
      for (int i = 0; i < Block; i++)
      {
        target[x * Block + i] = color;
      }
    }
  }
  Display::draw(tileX * TileSize, tileY * TileSize, width, TileSize, tileBuffer);
}

void pushChanges()
{
  for (int y = 0; y < Room::TilesY; y++)
  {
    for (int x = 0; x < Room::TilesX;)
    {
      int count = 0;
      while (count < TilesPerPush && x + count < Room::TilesX && Room::changed(x + count, y))
      {
        count++;
      }
      if (count > 0)
      {
        pushTiles(x, y, count);
      }
      x += max(count, 1);
    }
  }
}
} // namespace

bool Screen::begin()
{
  constexpr size_t Count = Room::Width * Room::Height;
  constexpr uint32_t Fast = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
  constexpr uint32_t Large = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
  pixels = static_cast<uint16_t *>(heap_caps_calloc(Count, 2, Fast));
  auto *light = static_cast<uint8_t *>(heap_caps_calloc(Count, 1, Fast));
  auto *background = static_cast<uint16_t *>(heap_caps_calloc(Count, 2, Large));
  litCover = static_cast<uint16_t *>(heap_caps_calloc(LargeSize * LargeSize, 2, Large));
  pictureMutex = xSemaphoreCreateMutex();
  if (!pixels || !light || !background || !litCover || !pictureMutex)
  {
    Serial.println("[Screen] Not enough memory");
    return false;
  }
  Room::begin(pixels, background, light);
  PetBrain::seed(esp_random());
  setBrightness(100);
  nextFrameAt = millis();
  return true;
}

Room::State &Screen::state()
{
  return room;
}

void Screen::setLargeCover(const uint16_t *cover)
{
  largeCover = cover;
  largeCoverChanged = true;
  redrawAll = true;
}

void Screen::setBrightness(int percent)
{
  if (percent == brightness && redTable[31])
  {
    return;
  }
  brightness = percent;
  for (int i = 0; i < 64; i++)
  {
    greenTable[i] = (i * percent + 50) / 100 << 5;
    if (i < 32)
    {
      blueTable[i] = (i * percent + 50) / 100;
      redTable[i] = blueTable[i] << 11;
    }
  }
  redrawAll = true;
}

void Screen::service()
{
  const uint32_t startedAt = millis();
  if (!pixels || static_cast<int32_t>(startedAt - nextFrameAt) < 0)
  {
    return;
  }
  nextFrameAt = startedAt + FrameMs;

  if (redrawAll)
  {
    redrawAll = false;
    Room::markAllChanged();
  }
  xSemaphoreTake(pictureMutex, portMAX_DELAY);
  PetBrain::update(room, frame);
  const bool roomRedrawn = Room::draw(room, frame++);
  xSemaphoreGive(pictureMutex);
  if (largeCover && (roomRedrawn || largeCoverChanged))
  {
    lightLargeCover();
  }
  largeCoverChanged = false;
  pushChanges();

  const uint32_t took = millis() - startedAt;
  slowest = max(slowest, took);
  timeSum += took;
  if (++timeCount == 300)
  {
    Serial.printf(
        "[Screen] Frame time: %lu ms on average, %lu ms at most. Free memory: %u\n",
        static_cast<unsigned long>(timeSum / timeCount),
        static_cast<unsigned long>(slowest),
        static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)));
    slowest = timeSum = timeCount = 0;
  }
}

bool Screen::copyPicture(uint16_t *target)
{
  if (!pictureMutex || xSemaphoreTake(pictureMutex, pdMS_TO_TICKS(300)) != pdTRUE)
  {
    return false;
  }
  memcpy(target, pixels, Room::Width * Room::Height * sizeof(uint16_t));
  xSemaphoreGive(pictureMutex);
  return true;
}
