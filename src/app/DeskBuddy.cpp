#include "DeskBuddy.h"

#include <Arduino.h>
#include <WiFi.h>

#include "config/AppConfig.h"
#include "config/Settings.h"
#include "models/AppState.h"
#include "platform/Display.h"
#include "platform/Network.h"
#include "services/Clock.h"
#include "services/DataWorker.h"
#include "ui/AlbumArt.h"
#include "ui/Screen.h"
#include "web/SettingsServer.h"

#define Serial Serial0

namespace
{
Song currentSong;
Weather currentWeather;
SettingsData settings;
uint32_t settingsVersion = 0;
std::string welcome; // the page's address, shown for a while after starting
uint32_t welcomeUntil = 0;

bool hasSpotifySong = false;
bool spotifyDataStale = false;
bool endRefreshRequested = false;
uint32_t spotifySyncProgressMs = 0;
uint32_t spotifySyncTime = 0;
uint32_t lastProgressUiUpdate = 0;
uint32_t lastSpotifySequence = 0;
uint32_t lastWeatherSequence = 0;

uint32_t displayedSpotifyProgress()
{
  if (!hasSpotifySong)
  {
    return 0;
  }

  uint32_t progress = spotifySyncProgressMs;
  if (currentSong.is_playing && !spotifyDataStale)
  {
    progress += millis() - spotifySyncTime;
  }
  return min(progress, static_cast<uint32_t>(max(currentSong.duration_ms, 0)));
}

// Copies the song into the room.
void showSong()
{
  Room::State &room = Screen::state();
  if (!hasSpotifySong)
  {
    room.music = Room::Music::None;
    return;
  }
  room.music = currentSong.is_playing ? Room::Music::Playing : Room::Music::Paused;
  room.title = Room::toFont(currentSong.name);
  room.artist = spotifyDataStale ? "Reconnecting" : Room::toFont(currentSong.artist);
}

// Picks the cover and the colors of the room.
void showCover()
{
  static uint32_t version = 0;
  Room::State &room = Screen::state();
  const AlbumArt::Cover *cover = hasSpotifySong ? AlbumArt::coverFor(currentSong.image_url) : nullptr;

  room.cover = cover ? cover->small : nullptr;
  room.coverVersion = ++version;
  Screen::setLargeCover(cover && settings.fullCover ? cover->large : nullptr);

  const Room::State defaults;
  if (!settings.albumColors)
  {
    room.accent = settings.accent;
    room.warm = settings.warm;
  }
  else if (cover)
  {
    room.accent = cover->accent;
    room.warm = cover->warm;
  }
  else if (!hasSpotifySong)
  {
    room.accent = defaults.accent;
    room.warm = defaults.warm;
  }
  // While a new cover downloads, the room keeps the colors of the last song.
}

void applyWeatherUpdates()
{
  WeatherUpdate update;
  if (!DataWorker::latestWeather(update) ||
      update.sequence == lastWeatherSequence)
  {
    return;
  }

  lastWeatherSequence = update.sequence;
  if (!update.weather.valid)
  {
    Serial.println("[Weather] Fetch failed. Keeping previous state.");
    Network::noteFailure();
    return;
  }

  Network::noteSuccess();
  currentWeather = update.weather;
  Clock::setUtcOffset(currentWeather.utc_offset);
}

void applySpotifyUpdates()
{
  SpotifyUpdate update;
  if (!DataWorker::latestSpotify(update) ||
      update.sequence == lastSpotifySequence)
  {
    return;
  }

  lastSpotifySequence = update.sequence;
  const SpotifyPlayback &playback = update.playback;

  if (playback.result == SpotifyResult::Success)
  {
    const bool coverChanged =
        !hasSpotifySong || playback.song.image_url != currentSong.image_url;

    currentSong = playback.song;
    hasSpotifySong = true;
    spotifyDataStale = false;
    spotifySyncProgressMs = static_cast<uint32_t>(max(currentSong.progress_ms, 0));
    spotifySyncTime = millis();
    endRefreshRequested = false;
    Network::noteSuccess();

    AlbumArt::load(currentSong.image_url);
    showSong();
    if (coverChanged)
    {
      showCover();
    }
    return;
  }

  if (playback.result == SpotifyResult::NothingPlaying)
  {
    const bool hadSong = hasSpotifySong;
    hasSpotifySong = false;
    spotifyDataStale = false;
    currentSong = Song();
    endRefreshRequested = false;
    Network::noteSuccess();
    if (hadSong)
    {
      showSong();
      showCover();
    }
    return;
  }

  Serial.println("[Spotify/UI] Fetch failed. Keeping previous state.");
  if (hasSpotifySong && !spotifyDataStale)
  {
    spotifySyncProgressMs = displayedSpotifyProgress();
    spotifySyncTime = millis();
    spotifyDataStale = true;
    showSong();
  }
  Network::noteFailure();
}

void updateProgress()
{
  const uint32_t now = millis();
  if (!hasSpotifySong || currentSong.duration_ms <= 0 ||
      now - lastProgressUiUpdate < AppConfig::ProgressUpdateIntervalMs)
  {
    return;
  }

  lastProgressUiUpdate = now;
  const uint32_t progress = displayedSpotifyProgress();
  Screen::state().progress = static_cast<float>(progress) / currentSong.duration_ms;

  if (currentSong.is_playing &&
      progress >= static_cast<uint32_t>(currentSong.duration_ms) &&
      !endRefreshRequested)
  {
    endRefreshRequested = true;
    Serial.println("[Spotify/UI] Track ended, refreshing now");
    DataWorker::requestSpotifyRefresh();
  }
}

// The sky is drawn for a day where the sun rises at 6.3 and sets at 18.3.
// This stretches the real day to fit, so sunset looks like sunset all year.
float skyHour(float hour, float sunrise, float sunset)
{
  if (sunrise < 1 || sunset > 23 || sunset - sunrise < 1)
  {
    return hour; // places where the sun does not rise or set
  }
  if (hour < sunrise)
  {
    return hour / sunrise * 6.3f;
  }
  if (hour < sunset)
  {
    return 6.3f + (hour - sunrise) / (sunset - sunrise) * 12.0f;
  }
  return min(23.99f, 18.3f + (hour - sunset) / (24 - sunset) * 5.7f);
}

Room::Holiday holidayFor(const Clock::Now &now)
{
  if (settings.birthMonth == now.month && settings.birthDay == now.dayOfMonth)
  {
    return Room::Holiday::Birthday;
  }
  if (settings.holidays && now.month == 12)
  {
    return Room::Holiday::Winter;
  }
  if (settings.holidays && now.month == 10)
  {
    return Room::Holiday::Halloween;
  }
  return Room::Holiday::None;
}

int temperature(float celsius)
{
  return lroundf(settings.fahrenheit ? celsius * 1.8f + 32 : celsius);
}

void updateRoom()
{
  Room::State &room = Screen::state();
  if (settingsVersion != Settings::version())
  {
    settingsVersion = Settings::version();
    settings = Settings::get();
    showCover();
  }

  Clock::Now now;
  int day = 0;
  if (Clock::now(now))
  {
    room.clockHour = now.hour;
    room.clockMinute = now.minute;
    room.skyHour = skyHour(now.hour + now.minute / 60.0f, currentWeather.sunrise, currentWeather.sunset);
    room.bedtime = settings.isBedtime(now.hour);
    day = now.day;
    room.holiday = holidayFor(now);
  }
  room.clock24 = settings.clock24;
  room.rug = static_cast<Room::Rug>(settings.rug);
  room.plant = static_cast<Room::Plant>(settings.plant);
  room.poster = static_cast<Room::Poster>(settings.poster);
  room.pet = static_cast<Room::Pet>(settings.pet == SettingsData::DailyPet ? day % Room::PetCount : settings.pet);
  Screen::setBrightness(room.bedtime ? settings.nightBrightness : settings.brightness);

  room.hasWeather = currentWeather.valid;
  room.temperature = temperature(currentWeather.temperature);
  room.high = temperature(currentWeather.high);
  room.low = temperature(currentWeather.low);
  const int tried = SettingsServer::weatherOverride();
  room.sky = tried >= 0 ? static_cast<Room::Sky>(tried) : Room::skyFromCode(currentWeather.weather_code);

  if (welcomeUntil && static_cast<int32_t>(millis() - welcomeUntil) > 0)
  {
    welcomeUntil = 0;
  }
  room.message = welcomeUntil ? welcome : Room::toFont(settings.message);
}
} // namespace

void DeskBuddy::setup()
{
  Serial.begin(115200);
  delay(1000);

  Serial.println();
  Serial.println("========================");
  Serial.println("DeskBuddy");
  Serial.println("========================");

  Settings::begin();
  Display::begin();
  Screen::begin();
  updateRoom();
  Screen::state().message = "Connecting to WiFi";
  Network::connect(Screen::service);

  Clock::begin();
  AlbumArt::begin();
  DataWorker::start();
  SettingsServer::begin();
  welcome = std::string("Settings: deskbuddy.local or ") + WiFi.localIP().toString().c_str();
  welcomeUntil = millis() + 40000;

  Serial.println("DeskBuddy ready!");
}

void DeskBuddy::loop()
{
  applyWeatherUpdates();
  applySpotifyUpdates();
  if (AlbumArt::service())
  {
    showCover();
  }
  updateProgress();
  updateRoom();
  Screen::service();
  delay(5);
}
