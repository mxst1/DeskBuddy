#include "Data.h"

#include <Arduino.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>

#include <string>

#include "../../lib/json.hpp"
#include "Spotify.h"
#include "platform/Trust.h"

#define Serial Serial0

using json = nlohmann::json;

namespace
{
std::string accessToken;
WiFiClientSecure spotifyApiClient;
bool spotifyApiClientConfigured = false;

SpotifyPlayback requestCurrentSong(int &statusCode)
{
  SpotifyPlayback result;

  if (!spotifyApiClientConfigured)
  {
    Trust::requireRealServer(spotifyApiClient);
    spotifyApiClient.setHandshakeTimeout(12);
    spotifyApiClient.setTimeout(5000);
    spotifyApiClientConfigured = true;
  }

  HTTPClient http;
  http.setConnectTimeout(3500);
  http.setTimeout(5000);
  http.setReuse(true);

  constexpr const char *url =
      "https://api.spotify.com/v1/me/player/currently-playing";
  if (!http.begin(spotifyApiClient, url))
  {
    Serial.println("[Spotify] HTTP initialization failed");
    statusCode = -1;
    return result;
  }

  const std::string authorization = "Bearer " + accessToken;
  http.addHeader("Authorization", authorization.c_str());

  statusCode = http.GET();
  Serial.print("[Spotify] HTTP ");
  Serial.println(statusCode);

  if (statusCode == 200)
  {
    const String response = http.getString();

    try
    {
      const json data = json::parse(response.c_str());
      if (!data.contains("item") || data["item"].is_null())
      {
        Serial.println("[Spotify] 200 response had no track item");
        result.result = SpotifyResult::NothingPlaying;
        http.end();
        return result;
      }

      Song song;
      song.name = data["item"].value("name", "");
      song.progress_ms = data.value("progress_ms", 0);
      song.duration_ms = data["item"].value("duration_ms", 0);
      song.is_playing = data.value("is_playing", false);
      song.id = data["item"].value("id", "");

      if (data["item"].contains("artists") &&
          data["item"]["artists"].is_array())
      {
        for (const auto &artistData : data["item"]["artists"])
        {
          const std::string artist = artistData.value("name", "");
          if (artist.empty())
          {
            continue;
          }

          if (!song.artist.empty())
          {
            song.artist += ", ";
          }
          song.artist += artist;
        }
      }

      if (data["item"].contains("album") &&
          data["item"]["album"].contains("images") &&
          data["item"]["album"]["images"].is_array() &&
          !data["item"]["album"]["images"].empty())
      {
        const auto &images = data["item"]["album"]["images"];
        // Spotify usually returns large, medium, then small artwork.
        const size_t imageIndex = images.size() > 1 ? 1 : 0;
        song.image_url = images[imageIndex].value("url", "");
      }

      result.result = SpotifyResult::Success;
      result.song = song;
      http.end();
      return result;
    }
    catch (const json::exception &error)
    {
      Serial.print("[Spotify] JSON error: ");
      Serial.println(error.what());
    }
  }
  else if (statusCode == 204)
  {
    Serial.println("[Spotify] Nothing currently playing");
    result.result = SpotifyResult::NothingPlaying;
    http.end();
    return result;
  }
  else
  {
    Serial.print("[Spotify] Request failed: ");
    Serial.println(statusCode);

    if (statusCode < 0)
    {
      spotifyApiClient.stop();
    }
  }

  http.end();
  return result;
}
} // namespace

SpotifyPlayback getCurrentSong()
{
  SpotifyPlayback result;

  if (WiFi.status() != WL_CONNECTED)
  {
    Serial.println("[Spotify] WiFi is not connected");
    return result;
  }

  if (accessToken.empty())
  {
    accessToken = refreshAccessToken();
    if (accessToken.empty())
    {
      Serial.println("[Spotify] Could not obtain access token");
      return result;
    }

    // Let the token endpoint's TLS connection close before opening the API.
    delay(250);
  }

  int statusCode = 0;
  result = requestCurrentSong(statusCode);

  if (statusCode == 401)
  {
    Serial.println("[Spotify] Token expired");
    Serial.println("[Spotify] Refreshing token...");
    accessToken = refreshAccessToken();

    if (accessToken.empty())
    {
      Serial.println("[Spotify] Token refresh failed");
      return result;
    }

    delay(250);
    Serial.println("[Spotify] Retrying request");
    result = requestCurrentSong(statusCode);
  }

  return result;
}
