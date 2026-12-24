#include "DataWorker.h"

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include "config/AppConfig.h"
#include "platform/Network.h"
#include "Weather.h"

#define Serial Serial0

namespace
{
SemaphoreHandle_t snapshotMutex = nullptr;
TaskHandle_t workerTaskHandle = nullptr;
SpotifyUpdate spotifySnapshot;
WeatherUpdate weatherSnapshot;
bool hasSpotifySnapshot = false;
bool hasWeatherSnapshot = false;
volatile bool spotifyRefreshRequested = false;
volatile bool weatherRefreshRequested = false;

bool isDue(uint32_t now, uint32_t deadline)
{
  return static_cast<int32_t>(now - deadline) >= 0;
}

void storeSpotify(const SpotifyPlayback &playback)
{
  if (xSemaphoreTake(snapshotMutex, portMAX_DELAY) == pdTRUE)
  {
    spotifySnapshot.playback = playback;
    spotifySnapshot.sequence++;
    hasSpotifySnapshot = true;
    xSemaphoreGive(snapshotMutex);
  }
}

void storeWeather(const Weather &weather)
{
  if (xSemaphoreTake(snapshotMutex, portMAX_DELAY) == pdTRUE)
  {
    weatherSnapshot.weather = weather;
    weatherSnapshot.sequence++;
    hasWeatherSnapshot = true;
    xSemaphoreGive(snapshotMutex);
  }
}

void workerTask(void *)
{
  Serial.println("[DataWorker] Started");

  uint32_t nextSpotifyFetch = 0;
  uint32_t nextWeatherFetch = 0;

  for (;;)
  {
    uint32_t now = millis();

    if (weatherRefreshRequested || isDue(now, nextWeatherFetch))
    {
      weatherRefreshRequested = false;
      Network::beginRequest();
      const Weather weather = getCurrentWeather();
      Network::endRequest();
      storeWeather(weather);
      nextWeatherFetch = millis() +
          (weather.valid
               ? AppConfig::WeatherFetchIntervalMs
               : AppConfig::WeatherFailureRetryIntervalMs);
    }

    now = millis();
    if (spotifyRefreshRequested || isDue(now, nextSpotifyFetch))
    {
      spotifyRefreshRequested = false;
      Network::beginRequest();
      const SpotifyPlayback playback = getCurrentSong();
      Network::endRequest();
      storeSpotify(playback);
      nextSpotifyFetch = millis() +
          (playback.result == SpotifyResult::RequestFailed
               ? AppConfig::SpotifyFailureRetryIntervalMs
               : AppConfig::SpotifyFetchIntervalMs);
    }

    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(100));
  }
}
} // namespace

void DataWorker::start()
{
  if (workerTaskHandle)
  {
    return;
  }

  snapshotMutex = xSemaphoreCreateMutex();
  if (!snapshotMutex)
  {
    Serial.println("[DataWorker] Failed to create snapshot mutex");
    return;
  }

  const BaseType_t result = xTaskCreatePinnedToCore(
      workerTask,
      "DataWorker",
      24576,
      nullptr,
      1,
      &workerTaskHandle,
      0);

  if (result != pdPASS)
  {
    Serial.println("[DataWorker] Failed to create task");
    workerTaskHandle = nullptr;
  }
}

bool DataWorker::latestSpotify(SpotifyUpdate &update)
{
  if (!snapshotMutex || !hasSpotifySnapshot)
  {
    return false;
  }

  bool success = false;
  if (xSemaphoreTake(snapshotMutex, pdMS_TO_TICKS(2)) == pdTRUE)
  {
    update = spotifySnapshot;
    success = true;
    xSemaphoreGive(snapshotMutex);
  }
  return success;
}

bool DataWorker::latestWeather(WeatherUpdate &update)
{
  if (!snapshotMutex || !hasWeatherSnapshot)
  {
    return false;
  }

  bool success = false;
  if (xSemaphoreTake(snapshotMutex, pdMS_TO_TICKS(2)) == pdTRUE)
  {
    update = weatherSnapshot;
    success = true;
    xSemaphoreGive(snapshotMutex);
  }
  return success;
}

void DataWorker::requestSpotifyRefresh()
{
  spotifyRefreshRequested = true;
  if (workerTaskHandle)
  {
    xTaskNotifyGive(workerTaskHandle);
  }
}

void DataWorker::requestWeatherRefresh()
{
  weatherRefreshRequested = true;
  if (workerTaskHandle)
  {
    xTaskNotifyGive(workerTaskHandle);
  }
}
