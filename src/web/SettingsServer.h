#pragma once

#include <cstdint>

// The settings page at http://deskbuddy.local
namespace SettingsServer
{
void begin();

// The weather picked with "Try a weather", or -1. It goes away after a while.
int weatherOverride();
} // namespace SettingsServer
