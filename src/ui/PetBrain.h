#pragma once

#include "Room.h"

// Decides what the pet does next and when something rare shows up.
// Plain C++, no hardware. Call it once before every frame.
namespace PetBrain
{
void update(Room::State &state, uint32_t frame);

void seed(uint32_t number); // so every restart is different

// For the settings page and the preview.
void ask(Room::Action action);
void show(Room::Surprise surprise);
bool possible(const Room::State &state, Room::Surprise surprise);
} // namespace PetBrain
