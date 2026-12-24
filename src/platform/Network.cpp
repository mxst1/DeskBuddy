#include "Network.h"

#include <Arduino.h>
#include <WiFi.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <lwip/dns.h>

#include "secrets.h"

#define Serial Serial0

namespace
{
uint8_t consecutiveFailures = 0;
SemaphoreHandle_t requestMutex = nullptr;
void (*whileWaiting)() = nullptr;

// Keeps the room moving while WiFi is busy.
void waitFor(uint32_t milliseconds)
{
  const uint32_t startedAt = millis();
  while (millis() - startedAt < milliseconds)
  {
    if (whileWaiting)
    {
      whileWaiting();
    }
    delay(5);
  }
}

void configureDnsServers()
{
  ip_addr_t primaryDns;
  primaryDns.type = IPADDR_TYPE_V4;
  primaryDns.u_addr.ip4.addr = static_cast<uint32_t>(IPAddress(1, 1, 1, 1));
  dns_setserver(0, &primaryDns);

  ip_addr_t secondaryDns;
  secondaryDns.type = IPADDR_TYPE_V4;
  secondaryDns.u_addr.ip4.addr = static_cast<uint32_t>(IPAddress(8, 8, 8, 8));
  dns_setserver(1, &secondaryDns);
}

void configureStation()
{
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(true);
  WiFi.persistent(false);
}
} // namespace

void Network::connect(void (*onWait)())
{
  whileWaiting = onWait;
  if (!requestMutex)
  {
    requestMutex = xSemaphoreCreateMutex();
  }

  Serial.print("Connecting to WiFi");
  configureStation();
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  while (WiFi.status() != WL_CONNECTED)
  {
    waitFor(500);
    Serial.print(".");
  }

  Serial.println();
  Serial.println("WiFi connected!");
  Serial.print("IP: ");
  Serial.println(WiFi.localIP());

  // Keep the DHCP address while using stable public resolvers.
  configureDnsServers();

  Serial.print("RSSI: ");
  Serial.print(WiFi.RSSI());
  Serial.println(" dBm");
  Serial.print("DNS: ");
  Serial.println(WiFi.dnsIP());

  waitFor(750);
}

void Network::beginRequest()
{
  if (requestMutex)
  {
    xSemaphoreTake(requestMutex, portMAX_DELAY);
  }
}

void Network::endRequest()
{
  if (requestMutex)
  {
    xSemaphoreGive(requestMutex);
  }
}

void Network::noteSuccess()
{
  consecutiveFailures = 0;
}

void Network::noteFailure()
{
  if (consecutiveFailures < 255)
  {
    consecutiveFailures++;
  }

  if (consecutiveFailures < 3)
  {
    return;
  }

  consecutiveFailures = 0;
  Serial.println("[WiFi] Link is associated but unusable. Reconnecting...");
  Serial.print("[WiFi] Free internal heap: ");
  Serial.println(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));

  WiFi.disconnect(true, false);
  waitFor(500);
  configureStation();
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  const uint32_t reconnectStartedAt = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - reconnectStartedAt < 10000)
  {
    waitFor(50);
  }

  if (WiFi.status() == WL_CONNECTED)
  {
    configureDnsServers();
    Serial.print("[WiFi] Reconnected. IP: ");
    Serial.println(WiFi.localIP());
    waitFor(500);
  }
  else
  {
    Serial.println("[WiFi] Reconnect timed out");
  }
}
