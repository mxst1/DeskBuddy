#pragma once

#include <cstdint>
#include <string>

struct SettingsData
{
  static constexpr int DailyPet = 5;

  int pet = 0; // 0 to 4 as in Room::Pet, 5 means a different one every day
  bool albumColors = true;
  uint32_t accent = 0x8a4dff; // used when albumColors is off
  uint32_t warm = 0xff9f5a;
  bool fullCover = false;
  int rug = 1; // as in Room::Rug, Room::Plant and Room::Poster, 0 means none
  int plant = 1;
  int poster = 1;
  bool holidays = true;
  int birthMonth = 0; // 1 to 12, or 0 when not set
  int birthDay = 1;
  bool clock24 = false;
  bool fahrenheit = false;
  int bedStart = 22; // hours, the same number twice means no bedtime
  int bedEnd = 7;
  int brightness = 100; // percent
  int nightBrightness = 100;
  std::string message = "No music";
  std::string place = "Set in secrets.h";
  float latitude = 0;
  float longitude = 0;

  bool isBedtime(int hour) const;
};

// Reading and checking settings. Plain C++, no hardware.
namespace SettingsJson
{
std::string write(const SettingsData &settings, bool withLocation);

// Applies the fields it finds. Returns false and changes nothing if any is wrong.
bool read(const std::string &json, SettingsData &settings);
} // namespace SettingsJson

namespace Settings
{
void begin();
SettingsData get();
void set(const SettingsData &settings);
uint32_t version(); // goes up with every change

// The time zone from the last weather update, so the clock is right after a restart.
bool savedUtcOffset(int &seconds);
void saveUtcOffset(int seconds);
} // namespace Settings
