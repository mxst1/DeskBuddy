#include "SettingsServer.h"

#include <Arduino.h>
#include <ESPmDNS.h>
#include <WebServer.h>
#include <WiFi.h>
#include <esp_heap_caps.h>

#include "config/Settings.h"
#include "services/DataWorker.h"
#include "ui/PetBrain.h"
#include "ui/Screen.h"

#define Serial Serial0

extern const char pageHtml[] asm("_binary_src_web_page_html_start");

namespace
{
constexpr uint32_t TryWeatherMs = 30000;
constexpr size_t PictureBytes = Room::Width * Room::Height * sizeof(uint16_t);

// The server handles one connection at a time. Browsers open a spare one and leave it
// silent, which would block everyone else for five seconds, so drop it if someone waits.
class PatientServer : public WebServer
{
public:
  using WebServer::WebServer;

  void dropSilentConnection()
  {
    constexpr uint32_t LongestSilenceMs = 80;
    if (_currentStatus == HC_WAIT_READ && !_currentClient.available() &&
        millis() - _statusChange > LongestSilenceMs && _server.hasClient())
    {
      _currentClient = WiFiClient();
      _currentStatus = HC_NONE;
    }
  }
};

PatientServer server(80);
uint16_t *picture = nullptr;
volatile int triedWeather = -1;
volatile uint32_t triedAt = 0;

// Other websites open in your browser could try to talk to the board behind your
// back. Only answer when the page was opened under the board's own address, and only
// change things when our own page asks (other sites cannot send this header).
bool allowed(bool changesSomething)
{
  String host = server.hostHeader();
  const int port = host.indexOf(':');
  if (port >= 0)
  {
    host = host.substring(0, port);
  }
  host.toLowerCase();
  const bool ownAddress = host == "deskbuddy.local" || host == "deskbuddy" || host == WiFi.localIP().toString();
  if (ownAddress && (!changesSomething || server.header("X-DeskBuddy") == "1"))
  {
    return true;
  }
  server.send(403, "text/plain", "Not allowed");
  return false;
}

void sendSettings()
{
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", SettingsJson::write(Settings::get(), false).c_str());
}

void saveSettings()
{
  if (!allowed(true))
  {
    return;
  }
  const SettingsData before = Settings::get();
  SettingsData after = before;
  if (!SettingsJson::read(server.arg("plain").c_str(), after))
  {
    server.send(400, "text/plain", "Those settings are not valid");
    return;
  }
  Settings::set(after);
  if (after.latitude != before.latitude || after.longitude != before.longitude)
  {
    DataWorker::requestWeatherRefresh();
  }
  sendSettings();
}

void sendPicture()
{
  if (!allowed(false))
  {
    return;
  }
  if (!picture || !Screen::copyPicture(picture))
  {
    server.send(503, "text/plain", "Busy");
    return;
  }
  server.sendHeader("Cache-Control", "no-store");
  server.setContentLength(PictureBytes);
  server.send(200, "application/octet-stream", "");
  server.sendContent(reinterpret_cast<const char *>(picture), PictureBytes);
}

void tryWeather()
{
  if (!allowed(true))
  {
    return;
  }
  const String number = server.arg("plain");
  if (number.length() != 1 || number[0] < '0' || number[0] > '5')
  {
    server.send(400, "text/plain", "Unknown weather");
    return;
  }
  triedAt = millis();
  triedWeather = number[0] - '0';
  server.send(204);
}

void askPet()
{
  if (!allowed(true))
  {
    return;
  }
  const String number = server.arg("plain");
  if (number.length() != 1 || number[0] < '2' || number[0] > '5')
  {
    server.send(400, "text/plain", "He does not know that one");
    return;
  }
  PetBrain::ask(static_cast<Room::Action>(number[0] - '0'));
  server.send(204);
}

void serverTask(void *)
{
  for (;;)
  {
    server.handleClient();
    server.dropSilentConnection();
    vTaskDelay(pdMS_TO_TICKS(10));
  }
}
} // namespace

void SettingsServer::begin()
{
  picture = static_cast<uint16_t *>(heap_caps_malloc(PictureBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));

  static const char *headers[] = {"X-DeskBuddy"};
  server.collectHeaders(headers, 1);
  server.on("/", HTTP_GET, []() {
    if (allowed(false))
    {
      server.send_P(200, "text/html; charset=utf-8", pageHtml);
    }
  });
  server.on("/api/settings", HTTP_GET, []() {
    if (allowed(false))
    {
      sendSettings();
    }
  });
  server.on("/api/settings", HTTP_POST, saveSettings);
  server.on("/api/screen", HTTP_GET, sendPicture);
  server.on("/api/weather", HTTP_POST, tryWeather);
  server.on("/api/ask", HTTP_POST, askPet);
  server.onNotFound([]() { server.send(404, "text/plain", "Not found"); });
  server.begin();

  if (MDNS.begin("deskbuddy"))
  {
    MDNS.addService("http", "tcp", 80);
  }
  xTaskCreatePinnedToCore(serverTask, "SettingsServer", 12288, nullptr, 1, nullptr, 0);

  Serial.print("[Settings] Open http://deskbuddy.local or http://");
  Serial.println(WiFi.localIP());
}

int SettingsServer::weatherOverride()
{
  return triedWeather >= 0 && millis() - triedAt < TryWeatherMs ? triedWeather : -1;
}
