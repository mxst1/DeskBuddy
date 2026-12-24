#include "Settings.h"

#include <Arduino.h>
#include <Preferences.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include "secrets.h"

#define Serial Serial0

namespace
{
Preferences storage;
SemaphoreHandle_t mutex = nullptr;
SettingsData current;
volatile uint32_t changes = 1;
} // namespace

void Settings::begin()
{
  mutex = xSemaphoreCreateMutex();
  current.latitude = WEATHER_LATITUDE;
  current.longitude = WEATHER_LONGITUDE;

  storage.begin("deskbuddy", false);
  const String saved = storage.getString("settings", "");
  if (saved.length() > 0 && !SettingsJson::read(saved.c_str(), current))
  {
    Serial.println("[Settings] Saved settings could not be read, using the defaults");
  }
}

SettingsData Settings::get()
{
  xSemaphoreTake(mutex, portMAX_DELAY);
  const SettingsData copy = current;
  xSemaphoreGive(mutex);
  return copy;
}

void Settings::set(const SettingsData &settings)
{
  xSemaphoreTake(mutex, portMAX_DELAY);
  current = settings;
  storage.putString("settings", SettingsJson::write(settings, true).c_str());
  changes = changes + 1;
  xSemaphoreGive(mutex);
}

uint32_t Settings::version()
{
  return changes;
}

bool Settings::savedUtcOffset(int &seconds)
{
  if (!storage.isKey("utcOffset"))
  {
    return false;
  }
  seconds = storage.getInt("utcOffset", 0);
  return true;
}

void Settings::saveUtcOffset(int seconds)
{
  storage.putInt("utcOffset", seconds);
}
