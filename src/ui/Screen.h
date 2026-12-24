#pragma once

#include <cstdint>

#include "Room.h"
#include "config/Settings.h"

// Puts the room on the display, ten frames a second.
namespace Screen
{
bool begin();
Room::State &state(); // change this, the next frame shows it
void setLargeCover(const uint16_t *cover); // 160x160, or null for the pixel cover
void setBrightness(int percent);
void service(); // call this often, it draws when a frame is due

// Copies the current picture for the settings page. Safe to call from another task.
bool copyPicture(uint16_t *target);
} // namespace Screen
