#include "Display.h"

#include <Arduino.h>
#include <Arduino_GFX_Library.h>
#include <Wire.h>

#include "config/AppConfig.h"

#define Serial Serial0

namespace
{
constexpr int I2cSda = 8;
constexpr int I2cScl = 9;

// Known-working Waveshare ESP32-S3-LCD-4.3 RGB pin/timing configuration.
Arduino_ESP32RGBPanel *rgbPanel = new Arduino_ESP32RGBPanel(
    5, 3, 46, 7,
    1, 2, 42, 41, 40,
    39, 0, 45, 48, 47, 21,
    14, 38, 18, 17, 10,
    0, 8, 4, 8,
    0, 8, 4, 8,
    1,
    16000000);

Arduino_RGB_Display *gfx = new Arduino_RGB_Display(
    AppConfig::ScreenWidth,
    AppConfig::ScreenHeight,
    rgbPanel,
    0,
    true);

void initIoExpander()
{
  Wire.begin(I2cSda, I2cScl);

  Wire.beginTransmission(0x24);
  Wire.write(0x01);
  Wire.endTransmission();

  Wire.beginTransmission(0x38);
  Wire.write(0x1E);
  Wire.endTransmission();
}

[[noreturn]] void halt(const char *message)
{
  Serial.println(message);
  while (true)
  {
    delay(1000);
  }
}
} // namespace

void Display::begin()
{
  initIoExpander();

  if (!gfx->begin())
  {
    halt("gfx->begin() failed");
  }

  gfx->fillScreen(BLACK);
}

void Display::draw(int x, int y, int width, int height, uint16_t *colors)
{
  gfx->draw16bitRGBBitmap(x, y, colors, width, height);
}
