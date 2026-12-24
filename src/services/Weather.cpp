#include <Arduino.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>

#include "../../lib/json.hpp"

#include "Weather.h"
#include "config/Settings.h"
#include "platform/Trust.h"

// Route diagnostics through the board's CH343 UART (COM10).
#define Serial Serial0

using json = nlohmann::json;

// ============================================================
// Convert WMO weather code to readable text
// ============================================================

static std::string weatherCodeToText(int code)
{
    switch (code)
    {
    case 0:
        return "Clear";

    case 1:
        return "Mostly clear";

    case 2:
        return "Partly cloudy";

    case 3:
        return "Cloudy";

    case 45:
    case 48:
        return "Foggy";

    case 51:
    case 53:
    case 55:
        return "Drizzle";

    case 56:
    case 57:
        return "Freezing drizzle";

    case 61:
    case 63:
    case 65:
        return "Rain";

    case 66:
    case 67:
        return "Freezing rain";

    case 71:
    case 73:
    case 75:
        return "Snow";

    case 77:
        return "Snow grains";

    case 80:
    case 81:
    case 82:
        return "Rain showers";

    case 85:
    case 86:
        return "Snow showers";

    case 95:
        return "Thunderstorm";

    case 96:
    case 99:
        return "Thunderstorm";

    default:
        return "Unknown";
    }
}

// "2026-12-23T07:21" becomes 7.35
static float hoursFromTime(const std::string &time, float fallback)
{
    int hour = 0;
    int minute = 0;

    if (
        time.size() < 16 ||
        sscanf(time.c_str() + 11, "%d:%d", &hour, &minute) != 2)
    {
        return fallback;
    }

    return hour + minute / 60.0f;
}

// ============================================================
// Fetch weather
// ============================================================

Weather getCurrentWeather()
{
    Weather weather;
    const SettingsData settings = Settings::get();

    WiFiClientSecure client;
    Trust::requireRealServer(client);
    client.setHandshakeTimeout(12);
    client.setTimeout(5000);

    HTTPClient http;

    http.setConnectTimeout(4000);
    http.setTimeout(5000);

    String url =
        "https://api.open-meteo.com/v1/forecast"
        "?latitude=" +
        String(settings.latitude, 4) +
        "&longitude=" +
        String(settings.longitude, 4) +
        "&current=temperature_2m,weather_code"
        "&daily=temperature_2m_max,temperature_2m_min,sunrise,sunset"
        "&temperature_unit=celsius"
        "&forecast_days=1"
        "&timezone=auto";

    Serial.println(
        "[Weather] Fetching...");

    if (!http.begin(client, url))
    {
        Serial.println(
            "[Weather] HTTP initialization failed");

        return weather;
    }

    int statusCode =
        http.GET();

    Serial.print(
        "[Weather] HTTP ");

    Serial.println(
        statusCode);

    if (statusCode != 200)
    {
        http.end();

        return weather;
    }

    String response =
        http.getString();

    try
    {
        json data =
            json::parse(
                response.c_str());

        if (
            !data.contains("current") ||
            !data.contains("daily"))
        {
            Serial.println(
                "[Weather] Missing current/daily data");

            http.end();

            return weather;
        }

        weather.temperature =
            data["current"].value(
                "temperature_2m",
                0.0f);

        weather.weather_code =
            data["current"].value(
                "weather_code",
                -1);

        weather.description =
            weatherCodeToText(
                weather.weather_code);

        if (
            data["daily"].contains(
                "temperature_2m_max") &&
            !data["daily"]["temperature_2m_max"].empty())
        {
            weather.high =
                data["daily"]["temperature_2m_max"][0]
                    .get<float>();
        }

        if (
            data["daily"].contains(
                "temperature_2m_min") &&
            !data["daily"]["temperature_2m_min"].empty())
        {
            weather.low =
                data["daily"]["temperature_2m_min"][0]
                    .get<float>();
        }

        weather.utc_offset =
            data.value("utc_offset_seconds", 0);

        if (
            data["daily"].contains("sunrise") &&
            !data["daily"]["sunrise"].empty() &&
            data["daily"].contains("sunset") &&
            !data["daily"]["sunset"].empty())
        {
            weather.sunrise = hoursFromTime(
                data["daily"]["sunrise"][0].get<std::string>(), 6.5f);
            weather.sunset = hoursFromTime(
                data["daily"]["sunset"][0].get<std::string>(), 18.5f);
        }

        weather.valid =
            true;

        Serial.print(
            "[Weather] ");

        Serial.print(
            weather.temperature);

        Serial.print(
            " C, ");

        Serial.print(
            weather.description.c_str());

        Serial.print(
            ", H ");

        Serial.print(
            weather.high);

        Serial.print(
            ", L ");

        Serial.println(
            weather.low);
    }

    catch (
        const json::exception &e)
    {
        Serial.print(
            "[Weather] JSON error: ");

        Serial.println(
            e.what());
    }

    http.end();

    return weather;
}
