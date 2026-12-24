#include "PetBrain.h"

#include <cstdlib>
#include <string>

namespace
{
using Room::Action;
using Room::Carry;
using Room::Music;
using Room::Sky;
using Room::Surprise;

constexpr int HomeX = 62, HomeGround = 110;
constexpr int Second = 10; // frames

struct Spot { int x, ground; };
Spot spotFor(Action action)
{
  switch (action)
  {
  case Action::Window: return {60, 101};
  case Action::Water: return {59, 109};
  case Action::Record: return {84, 113};
  default: return {HomeX, HomeGround};
  }
}

Room::Pose pose;
Action goal = Action::Stand; // where he is walking to
int stay = 0;                // frames he will spend there
volatile Action asked = Action::Stand; // set from another task
Surprise askedSurprise = Surprise::None;
Surprise surprise = Surprise::None;
int surpriseTime = 0;
uint32_t nextIdea = 30 * Second;
uint32_t nextSurprise = 240 * Second;
uint32_t randomState = 0x2545F491;

std::string lastTitle;
Music lastMusic = Music::None;
bool wasWet = false;
bool started = false;

uint32_t random(uint32_t limit)
{
  randomState ^= randomState << 13;
  randomState ^= randomState >> 17;
  randomState ^= randomState << 5;
  return randomState % limit;
}

bool isWet(Sky sky) { return sky == Sky::Rain || sky == Sky::Snow || sky == Sky::Storm; }

void go(Action action, int seconds)
{
  goal = action;
  stay = seconds * Second;
  pose.action = Action::Walk;
  pose.time = 0;
  pose.carry = action == Action::Record ? Carry::Record : action == Action::Water ? Carry::Can : Carry::Nothing;
}

// Takes one step. Returns true when he has arrived.
bool step()
{
  const Spot spot = spotFor(goal);
  const int dx = spot.x - pose.x, dy = spot.ground - pose.ground;
  pose.facing = dx > 1 ? 1 : dx < -1 ? -1 : pose.facing;
  pose.x += abs(dx) <= 2 ? dx : dx > 0 ? 2 : -2;
  pose.ground += dy > 0 ? 1 : dy < 0 ? -1 : 0;
  return pose.x == spot.x && pose.ground == spot.ground;
}

int length(Surprise s)
{
  switch (s)
  {
  case Surprise::ShootingStar: return 14;
  case Surprise::Plane: return 120;
  case Surprise::Balloon: return 420;
  case Surprise::Ufo: return 112;
  case Surprise::Cat: return 450;
  default: return 0;
  }
}

void updateSurprise(const Room::State &s, uint32_t frame)
{
  if (surprise != Surprise::None && (++surpriseTime >= length(surprise) || (!PetBrain::possible(s, surprise) && askedSurprise == Surprise::None)))
    surprise = Surprise::None;

  Surprise next = askedSurprise;
  askedSurprise = Surprise::None;
  if (next == Surprise::None && surprise == Surprise::None && static_cast<int32_t>(frame - nextSurprise) >= 0)
  {
    // every 5 to 15 minutes, and the ufo only one time in eight
    nextSurprise = frame + (300 + random(600)) * Second;
    const Surprise options[] = {Surprise::ShootingStar, Surprise::Plane, Surprise::Balloon};
    const uint32_t first = random(3);
    for (uint32_t i = 0; i < 3 && next == Surprise::None; i++)
      if (PetBrain::possible(s, options[(first + i) % 3])) next = options[(first + i) % 3];
    if (random(6) == 0) next = Surprise::Cat;
    if (random(8) == 0 && PetBrain::possible(s, Surprise::Ufo)) next = Surprise::Ufo;
  }
  if (next != Surprise::None)
  {
    surprise = next;
    surpriseTime = 0;
  }
}
} // namespace

bool PetBrain::possible(const Room::State &s, Surprise which)
{
  const float day = Room::daylight(s.skyHour);
  const bool clear = s.sky == Sky::Sun || s.sky == Sky::Cloud;
  switch (which)
  {
  case Surprise::ShootingStar: return day < 0.3f && clear;
  case Surprise::Plane: return clear;
  case Surprise::Balloon: return day > 0.8f && clear;
  case Surprise::Ufo: return day < 0.2f && s.sky != Sky::Storm && s.sky != Sky::Fog;
  case Surprise::Cat: return true;
  default: return false;
  }
}

void PetBrain::seed(uint32_t number) { randomState = number | 1; }
void PetBrain::ask(Action action) { asked = action; }
void PetBrain::show(Surprise which) { askedSurprise = which; }

void PetBrain::update(Room::State &s, uint32_t frame)
{
  updateSurprise(s, frame);

  const bool newSong = started && s.music == Music::Playing && s.title != lastTitle;
  const bool startedRaining = started && isWet(s.sky) && !wasWet;
  const bool musicStarted = s.music == Music::Playing && lastMusic != Music::Playing;
  lastTitle = s.title;
  lastMusic = s.music;
  wasWet = isWet(s.sky);
  started = true;

  const bool sleepy = s.bedtime && s.music == Music::None;
  pose.time++;

  // Things that cannot wait, unless he already has his hands full.
  const bool handsFree = pose.carry == Carry::Nothing && pose.action != Action::Record;
  if (newSong && handsFree) go(Action::Record, 2);
  else if (asked != Action::Stand && handsFree)
  {
    if (asked != Action::Water || s.plant != Room::Plant::None) go(asked, asked == Action::Record ? 2 : asked == Action::Water ? 5 : 12);
    asked = Action::Stand;
  }
  else if (startedRaining && handsFree && !sleepy) go(Action::Window, 12);

  if (pose.action == Action::Walk)
  {
    if (step())
    {
      pose.action = goal;
      pose.time = 0;
      if (goal == Action::Stand)
      {
        pose.carry = Carry::Nothing;
        nextIdea = frame + (25 + random(45)) * Second;
      }
    }
  }
  else if (pose.action != Action::Stand)
  {
    if (pose.action == Action::Record && pose.time > 9) pose.carry = Carry::Nothing; // the record is on
    const bool wantsToDance = musicStarted && (pose.action == Action::Sit || pose.action == Action::Window);
    if (pose.time >= stay || sleepy || wantsToDance)
    {
      const Carry carry = pose.carry;
      go(Action::Stand, 0);
      pose.carry = carry; // he brings the watering can back
    }
  }
  else if (!sleepy && s.music != Music::Playing && static_cast<int32_t>(frame - nextIdea) >= 0)
  {
    const uint32_t mood = random(10);
    if (isWet(s.sky) && mood < 5) go(Action::Window, 20 + random(25));
    else if (mood < 7 || s.plant == Room::Plant::None) go(Action::Sit, 20 + random(40));
    else if (mood < 9) go(Action::Water, 5);
    else go(Action::Window, 10 + random(15));
  }

  s.pose = pose;
  s.surprise = surprise;
  s.surpriseTime = surpriseTime;
}
