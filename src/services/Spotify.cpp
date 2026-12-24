#include <Arduino.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <WiFi.h>

#include <string>

#include "../../lib/json.hpp"

#include "Spotify.h"
#include "secrets.h"

// Route diagnostics through the board's CH343 UART (COM10).
#define Serial Serial0

using json = nlohmann::json;


/*
 * application/x-www-form-urlencoded encoder.
 *
 * Spotify's refresh token is sent as form data, so characters
 * that are not URL-safe should be percent encoded.
 */
static String urlEncode(const char *value)
{
    String encoded = "";

    char hex[] = "0123456789ABCDEF";

    while (*value)
    {
        unsigned char c = static_cast<unsigned char>(*value);

        if (
            (c >= 'A' && c <= 'Z') ||
            (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') ||
            c == '-' ||
            c == '_' ||
            c == '.' ||
            c == '~'
        )
        {
            encoded += static_cast<char>(c);
        }
        else
        {
            encoded += '%';
            encoded += hex[(c >> 4) & 0x0F];
            encoded += hex[c & 0x0F];
        }

        value++;
    }

    return encoded;
}


std::string refreshAccessToken()
{
    if (WiFi.status() != WL_CONNECTED)
    {
        Serial.println(
            "[Spotify/Auth] WiFi is not connected"
        );

        return "";
    }

    Serial.println("[Spotify/Auth] Refreshing access token...");

    WiFiClientSecure client;

    /*
     * Development setup.
     *
     * This skips certificate verification.
     * Later we can replace this with Spotify's CA certificate.
     */
    client.setInsecure();
    client.setHandshakeTimeout(12);
    client.setTimeout(5000);

    HTTPClient http;

    const char *url =
        "https://accounts.spotify.com/api/token";

    if (!http.begin(client, url))
    {
        Serial.println(
            "Failed to initialize Spotify token request."
        );

        return "";
    }

    http.addHeader(
        "Content-Type",
        "application/x-www-form-urlencoded"
    );

    String body =
        "grant_type=refresh_token"
        "&refresh_token=" +
        urlEncode(SPOTIFY_REFRESH_TOKEN) +
        "&client_id=" +
        urlEncode(SPOTIFY_CLIENT_ID);

    int statusCode = http.POST(body);

    if (statusCode == 200)
    {
        String response = http.getString();

        try
        {
            json data =
                json::parse(response.c_str());

            if (!data.contains("access_token"))
            {
                Serial.println(
                    "Spotify response did not contain access_token."
                );

                http.end();

                return "";
            }

            std::string token =
                data["access_token"].get<std::string>();

            if (data.contains("scope"))
            {
                std::string scope =
                    data.value("scope", "");

                Serial.print(
                    "[Spotify/Auth] Scope: "
                );

                Serial.println(scope.c_str());
            }

            Serial.println(
                "[Spotify/Auth] Access token refreshed"
            );

            http.end();

            return token;
        }
        catch (const json::exception &e)
        {
            Serial.print(
                "Spotify token JSON error: "
            );

            Serial.println(e.what());
        }
    }
    else
    {
        Serial.print(
            "Failed to refresh Spotify token. HTTP "
        );

        Serial.println(statusCode);

        String response = http.getString();

        if (response.length() > 0)
        {
            Serial.println(response);
        }
    }

    http.end();

    return "";
}
