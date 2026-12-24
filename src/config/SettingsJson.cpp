#include "Settings.h"

#include "../../lib/json.hpp"

using json = nlohmann::json;

namespace
{
bool readInt(const json &data, const char *name, int low, int high, int &value)
{
  if (!data.contains(name)) return true;
  const json &item = data[name];
  if (!item.is_number_integer()) return false;
  const int64_t number = item.get<int64_t>();
  if (number < low || number > high) return false;
  value = static_cast<int>(number);
  return true;
}

bool readBool(const json &data, const char *name, bool &value)
{
  if (!data.contains(name)) return true;
  if (!data[name].is_boolean()) return false;
  value = data[name].get<bool>();
  return true;
}

bool readColor(const json &data, const char *name, uint32_t &value)
{
  int number = static_cast<int>(value);
  if (!readInt(data, name, 0, 0xFFFFFF, number)) return false;
  value = number;
  return true;
}

bool readText(const json &data, const char *name, size_t longest, std::string &value)
{
  if (!data.contains(name)) return true;
  if (!data[name].is_string()) return false;
  std::string text = data[name].get<std::string>();
  if (text.size() > longest) return false;
  value = text;
  return true;
}
} // namespace

bool SettingsData::isBedtime(int hour) const
{
  if (bedStart == bedEnd) return false;
  return bedStart < bedEnd ? hour >= bedStart && hour < bedEnd : hour >= bedStart || hour < bedEnd;
}

std::string SettingsJson::write(const SettingsData &s, bool withLocation)
{
  json data = {
      {"pet", s.pet},
      {"albumColors", s.albumColors},
      {"accent", s.accent},
      {"warm", s.warm},
      {"fullCover", s.fullCover},
      {"rug", s.rug},
      {"plant", s.plant},
      {"poster", s.poster},
      {"holidays", s.holidays},
      {"birthMonth", s.birthMonth},
      {"birthDay", s.birthDay},
      {"clock24", s.clock24},
      {"fahrenheit", s.fahrenheit},
      {"bedStart", s.bedStart},
      {"bedEnd", s.bedEnd},
      {"brightness", s.brightness},
      {"nightBrightness", s.nightBrightness},
      {"message", s.message},
      {"place", s.place}};
  if (withLocation)
  {
    data["latitude"] = s.latitude;
    data["longitude"] = s.longitude;
  }
  return data.dump(-1, ' ', false, json::error_handler_t::replace);
}

bool SettingsJson::read(const std::string &text, SettingsData &settings)
{
  const json data = json::parse(text, nullptr, false);
  if (!data.is_object()) return false;

  SettingsData s = settings;
  if (!readInt(data, "pet", 0, SettingsData::DailyPet, s.pet) ||
      !readBool(data, "albumColors", s.albumColors) ||
      !readColor(data, "accent", s.accent) ||
      !readColor(data, "warm", s.warm) ||
      !readBool(data, "fullCover", s.fullCover) ||
      !readInt(data, "rug", 0, 3, s.rug) ||
      !readInt(data, "plant", 0, 3, s.plant) ||
      !readInt(data, "poster", 0, 3, s.poster) ||
      !readBool(data, "holidays", s.holidays) ||
      !readInt(data, "birthMonth", 0, 12, s.birthMonth) ||
      !readInt(data, "birthDay", 1, 31, s.birthDay) ||
      !readBool(data, "clock24", s.clock24) ||
      !readBool(data, "fahrenheit", s.fahrenheit) ||
      !readInt(data, "bedStart", 0, 23, s.bedStart) ||
      !readInt(data, "bedEnd", 0, 23, s.bedEnd) ||
      !readInt(data, "brightness", 5, 100, s.brightness) ||
      !readInt(data, "nightBrightness", 5, 100, s.nightBrightness) ||
      !readText(data, "message", 160, s.message) ||
      !readText(data, "place", 160, s.place))
  {
    return false;
  }

  // The two halves of a location only make sense together.
  if (data.contains("latitude") || data.contains("longitude"))
  {
    if (!data.contains("latitude") || !data.contains("longitude") ||
        !data["latitude"].is_number() || !data["longitude"].is_number()) return false;
    s.latitude = data["latitude"].get<float>();
    s.longitude = data["longitude"].get<float>();
    if (!(s.latitude >= -90 && s.latitude <= 90 && s.longitude >= -180 && s.longitude <= 180)) return false;
  }
  settings = s;
  return true;
}
