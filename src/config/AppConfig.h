#pragma once

#include <Arduino.h>

namespace AppConfig
{
constexpr int ScreenWidth = 800;
constexpr int ScreenHeight = 480;

constexpr uint32_t ProgressUpdateIntervalMs = 250;
constexpr uint32_t SpotifyFetchIntervalMs = 5000;
constexpr uint32_t SpotifyFailureRetryIntervalMs = 15000;
constexpr uint32_t WeatherFetchIntervalMs = 900000;
constexpr uint32_t WeatherFailureRetryIntervalMs = 30000;
} // namespace AppConfig
