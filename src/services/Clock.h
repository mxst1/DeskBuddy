#pragma once

// Time from the internet, moved to the time zone of the weather location.
namespace Clock
{
struct Now
{
  int hour;
  int minute;
  int day; // days since 1970, local time
};

void begin();
void setUtcOffset(int seconds);
bool now(Now &result); // false until the time is known
} // namespace Clock
