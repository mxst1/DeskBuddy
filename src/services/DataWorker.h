#pragma once

#include <Arduino.h>

#include "Data.h"
#include "models/AppState.h"

struct SpotifyUpdate
{
  SpotifyPlayback playback;
  uint32_t sequence = 0;
};

struct WeatherUpdate
{
  Weather weather;
  uint32_t sequence = 0;
};

namespace DataWorker
{
void start();
bool latestSpotify(SpotifyUpdate &update);
bool latestWeather(WeatherUpdate &update);
void requestSpotifyRefresh();
void requestWeatherRefresh();
} // namespace DataWorker
