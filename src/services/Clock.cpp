#include "Clock.h"

#include <Arduino.h>
#include <time.h>

#include "config/Settings.h"

namespace
{
int utcOffset = 0;
bool hasOffset = false;
} // namespace

void Clock::begin()
{
  hasOffset = Settings::savedUtcOffset(utcOffset);
  configTime(0, 0, "pool.ntp.org", "time.google.com");
}

void Clock::setUtcOffset(int seconds)
{
  if (hasOffset && seconds == utcOffset)
  {
    return;
  }
  utcOffset = seconds;
  hasOffset = true;
  Settings::saveUtcOffset(seconds);
}

bool Clock::now(Now &result)
{
  const time_t utc = time(nullptr);
  if (!hasOffset || utc < 1700000000)
  {
    return false;
  }
  const time_t local = utc + utcOffset;
  result.day = local / 86400;
  result.hour = local % 86400 / 3600;
  result.minute = local % 3600 / 60;

  struct tm date;
  gmtime_r(&local, &date);
  result.month = date.tm_mon + 1;
  result.dayOfMonth = date.tm_mday;
  return true;
}
