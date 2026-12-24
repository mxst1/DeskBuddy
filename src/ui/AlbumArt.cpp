#include "AlbumArt.h"

#include <Arduino.h>
#include <HTTPClient.h>
#include <TJpg_Decoder.h>
#include <WiFiClientSecure.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include "AlbumColors.h"
#include "platform/Network.h"
#include "platform/Trust.h"

#define Serial Serial0

namespace
{
constexpr uint32_t DownloadTimeoutMs = 15000;
constexpr uint32_t IdleTimeoutMs = 3000;
constexpr size_t MaximumUrlLength = 512;

struct ArtRequest
{
  char url[MaximumUrlLength];
};

struct ArtResult
{
  char url[MaximumUrlLength];
  AlbumArt::Cover *cover = nullptr;
  bool ready = false;
};

AlbumArt::Cover *currentCover = nullptr;
std::string currentUrl;
std::string desiredUrl;

uint16_t *decodeTarget = nullptr;
uint16_t decodeWidth = 0;
uint16_t decodeHeight = 0;

QueueHandle_t requestQueue = nullptr;
SemaphoreHandle_t resultMutex = nullptr;
TaskHandle_t workerHandle = nullptr;
ArtResult pendingResult;

bool download(const char *url, uint8_t *&outData, size_t &outLength)
{
  outData = nullptr;
  outLength = 0;

  WiFiClientSecure client;
  Trust::requireRealServer(client);
  client.setHandshakeTimeout(12);
  client.setTimeout(8000);

  HTTPClient http;
  http.setConnectTimeout(4000);
  http.setTimeout(8000);

  if (!http.begin(client, url))
  {
    Serial.println("[AlbumArt] http.begin failed");
    return false;
  }

  const int statusCode = http.GET();
  if (statusCode != 200)
  {
    Serial.print("[AlbumArt] HTTP ");
    Serial.println(statusCode);
    http.end();
    return false;
  }

  const int contentLength = http.getSize();
  if (contentLength <= 0)
  {
    Serial.println("[AlbumArt] Unknown content length");
    http.end();
    return false;
  }

  outData = reinterpret_cast<uint8_t *>(
      heap_caps_malloc(contentLength, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!outData)
  {
    Serial.println("[AlbumArt] JPEG allocation failed");
    http.end();
    return false;
  }

  WiFiClient *stream = http.getStreamPtr();
  size_t totalRead = 0;
  const uint32_t downloadStartedAt = millis();
  uint32_t lastDataAt = downloadStartedAt;
  uint8_t temporaryBuffer[1024];

  while (http.connected() && totalRead < static_cast<size_t>(contentLength))
  {
    const uint32_t now = millis();
    if (now - downloadStartedAt >= DownloadTimeoutMs ||
        now - lastDataAt >= IdleTimeoutMs)
    {
      Serial.println("[AlbumArt] Download timed out");
      break;
    }

    size_t availableBytes = stream->available();
    if (availableBytes > 0)
    {
      size_t toRead = min(availableBytes, sizeof(temporaryBuffer));
      const size_t remaining = static_cast<size_t>(contentLength) - totalRead;
      toRead = min(toRead, remaining);

      const int actuallyRead = stream->readBytes(temporaryBuffer, toRead);
      if (actuallyRead > 0)
      {
        memcpy(outData + totalRead, temporaryBuffer, actuallyRead);
        totalRead += actuallyRead;
        lastDataAt = millis();
      }
    }
    else
    {
      vTaskDelay(pdMS_TO_TICKS(2));
    }
  }

  http.end();
  if (totalRead != static_cast<size_t>(contentLength))
  {
    Serial.println("[AlbumArt] Incomplete download");
    heap_caps_free(outData);
    outData = nullptr;
    return false;
  }

  outLength = totalRead;
  return true;
}

bool copyJpegBlock(
    int16_t x,
    int16_t y,
    uint16_t width,
    uint16_t height,
    uint16_t *bitmap)
{
  if (!decodeTarget)
  {
    return false;
  }
  if (x >= decodeWidth || y >= decodeHeight)
  {
    return true;
  }

  const uint16_t copyWidth = min<uint16_t>(width, decodeWidth - x);
  const uint16_t copyHeight = min<uint16_t>(height, decodeHeight - y);
  for (uint16_t row = 0; row < copyHeight; row++)
  {
    memcpy(
        decodeTarget + ((y + row) * decodeWidth) + x,
        bitmap + (row * width),
        copyWidth * sizeof(uint16_t));
  }
  return true;
}

bool fetchAndDecode(
    const char *url,
    uint16_t *&pixels,
    uint16_t &width,
    uint16_t &height)
{
  uint8_t *jpegData = nullptr;
  size_t jpegLength = 0;
  if (!download(url, jpegData, jpegLength))
  {
    return false;
  }

  const JRESULT sizeResult =
      TJpgDec.getJpgSize(&width, &height, jpegData, jpegLength);
  if (sizeResult != JDR_OK)
  {
    Serial.print("[AlbumArt] JPEG size error: ");
    Serial.println(static_cast<int>(sizeResult));
    heap_caps_free(jpegData);
    return false;
  }

  const size_t pixelBytes =
      static_cast<size_t>(width) * height * sizeof(uint16_t);
  pixels = reinterpret_cast<uint16_t *>(
      heap_caps_malloc(pixelBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!pixels)
  {
    Serial.println("[AlbumArt] RGB565 allocation failed");
    heap_caps_free(jpegData);
    return false;
  }

  memset(pixels, 0, pixelBytes);
  decodeTarget = pixels;
  decodeWidth = width;
  decodeHeight = height;
  TJpgDec.setJpgScale(1);
  TJpgDec.setSwapBytes(false);
  TJpgDec.setCallback(copyJpegBlock);
  const JRESULT decodeResult = TJpgDec.drawJpg(0, 0, jpegData, jpegLength);
  decodeTarget = nullptr;
  decodeWidth = 0;
  decodeHeight = 0;
  heap_caps_free(jpegData);

  if (decodeResult != JDR_OK)
  {
    Serial.print("[AlbumArt] Decode error: ");
    Serial.println(static_cast<int>(decodeResult));
    heap_caps_free(pixels);
    pixels = nullptr;
    return false;
  }
  return true;
}

AlbumArt::Cover *fetchCover(const char *url)
{
  uint16_t *pixels = nullptr;
  uint16_t width = 0;
  uint16_t height = 0;
  if (!fetchAndDecode(url, pixels, width, height))
  {
    return nullptr;
  }

  auto *cover = reinterpret_cast<AlbumArt::Cover *>(
      heap_caps_malloc(sizeof(AlbumArt::Cover), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (cover)
  {
    AlbumColors::shrink(pixels, width, height, cover->small, AlbumArt::SmallSize);
    AlbumColors::shrink(pixels, width, height, cover->large, AlbumArt::LargeSize);
    AlbumColors::pick(cover->small, AlbumArt::SmallSize * AlbumArt::SmallSize, cover->accent, cover->warm);
  }
  heap_caps_free(pixels);
  return cover;
}

void artworkTask(void *)
{
  ArtRequest request;
  for (;;)
  {
    if (xQueueReceive(requestQueue, &request, portMAX_DELAY) != pdTRUE)
    {
      continue;
    }

    Serial.println("[AlbumArt] Downloading in background...");
    ArtResult result;
    strlcpy(result.url, request.url, sizeof(result.url));

    Network::beginRequest();
    result.cover = fetchCover(request.url);
    Network::endRequest();
    result.ready = true;

    xSemaphoreTake(resultMutex, portMAX_DELAY);
    if (pendingResult.cover)
    {
      heap_caps_free(pendingResult.cover);
    }
    pendingResult = result;
    xSemaphoreGive(resultMutex);
  }
}
} // namespace

void AlbumArt::begin()
{
  requestQueue = xQueueCreate(1, sizeof(ArtRequest));
  resultMutex = xSemaphoreCreateMutex();
  if (!requestQueue || !resultMutex)
  {
    Serial.println("[AlbumArt] Failed to create worker resources");
    return;
  }

  if (xTaskCreatePinnedToCore(
          artworkTask,
          "AlbumArtWorker",
          16384,
          nullptr,
          1,
          &workerHandle,
          0) != pdPASS)
  {
    Serial.println("[AlbumArt] Failed to create worker task");
    workerHandle = nullptr;
  }
}

void AlbumArt::load(const std::string &url)
{
  if (url.empty() || !requestQueue || !workerHandle || url == desiredUrl)
  {
    return;
  }

  desiredUrl = url;
  if (url == currentUrl)
  {
    return;
  }

  ArtRequest request{};
  strlcpy(request.url, url.c_str(), sizeof(request.url));
  xQueueOverwrite(requestQueue, &request);
}

bool AlbumArt::service()
{
  if (!resultMutex || xSemaphoreTake(resultMutex, 0) != pdTRUE)
  {
    return false;
  }
  ArtResult result = pendingResult;
  pendingResult = ArtResult();
  xSemaphoreGive(resultMutex);

  if (!result.ready)
  {
    return false;
  }
  if (desiredUrl != result.url)
  {
    heap_caps_free(result.cover);
    return false;
  }
  if (!result.cover)
  {
    // Forget it, so the next Spotify update asks for it again.
    desiredUrl.clear();
    return false;
  }

  heap_caps_free(currentCover);
  currentCover = result.cover;
  currentUrl = result.url;
  Serial.println("[AlbumArt] Loaded");
  return true;
}

const AlbumArt::Cover *AlbumArt::coverFor(const std::string &url)
{
  return currentCover && !url.empty() && url == currentUrl ? currentCover : nullptr;
}
