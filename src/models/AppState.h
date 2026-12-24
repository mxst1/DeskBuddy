#pragma once

#include <string>

struct Song
{
    std::string name = "";
    std::string artist = "";

    int progress_ms = 0;
    int duration_ms = 0;

    bool is_playing = false;

    std::string id = "";
    std::string image_url = "";
};

struct Weather
{
    std::string description = "";

    float temperature = 0.0f;
    float high = 0.0f;
    float low = 0.0f;

    int weather_code = -1;

    int utc_offset = 0; // seconds, includes daylight saving time
    float sunrise = 6.5f; // hours after midnight
    float sunset = 18.5f;

    bool valid = false;
};
