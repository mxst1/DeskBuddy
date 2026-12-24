#pragma once

#include <cstdint>
#include <string>

// Draws the whole room into a 200x120 picture. Every pixel becomes a 4x4 block on
// the 800x480 screen. Nothing in here touches the hardware, so it also runs on a PC.
namespace Room
{
constexpr int Width = 200;
constexpr int Height = 120;
constexpr int Tile = 8;
constexpr int TilesX = Width / Tile;
constexpr int TilesY = Height / Tile;

// Where the album cover sits. The top row is a highlight, so it is never covered.
constexpr int CoverX = 150;
constexpr int CoverY = 43;
constexpr int CoverSize = 40;

enum class Pet : uint8_t { Buddy, Cat, Ghost, Robot, Axolotl };
constexpr int PetCount = 5;
enum class Music : uint8_t { None, Paused, Playing };
enum class Sky : uint8_t { Sun, Cloud, Rain, Snow, Fog, Storm };

// Decorations. None is always 0.
enum class Rug : uint8_t { None, Round, Striped, Checkered };
enum class Plant : uint8_t { None, Leafy, Cactus, Sunflower };
enum class Poster : uint8_t { None, Mountains, Planet, Heartbeat };
enum class Holiday : uint8_t { None, Winter, Halloween, Birthday };

// Things that show up now and then, mostly in the window.
enum class Surprise : uint8_t { None, ShootingStar, Plane, Balloon, Ufo, Cat };

// What the pet is up to. PetBrain decides, Room draws.
enum class Action : uint8_t { Stand, Walk, Window, Sit, Water, Record };
enum class Carry : uint8_t { Nothing, Can, Record };
struct Pose
{
  int x = 62;
  int ground = 110;
  int facing = 0; // -1 left, 1 right
  int time = 0;   // frames since the action started
  Action action = Action::Stand;
  Carry carry = Carry::Nothing;
};

struct State
{
  Pet pet = Pet::Buddy;
  Music music = Music::None;
  Sky sky = Sky::Cloud;

  float skyHour = 12.0f; // 0 to 24, moved so that 6.3 is sunrise and 18.3 is sunset
  int clockHour = -1;    // -1 while the time is unknown
  int clockMinute = 0;
  bool clock24 = false;
  bool bedtime = false;

  bool hasWeather = false;
  int temperature = 0;
  int high = 0;
  int low = 0;

  std::string title;
  std::string artist;
  std::string message = "No music"; // shown when nothing is playing
  float progress = 0.0f;            // 0 to 1

  uint32_t accent = 0x5d74c9;
  uint32_t warm = 0xffc27a;
  const uint16_t *cover = nullptr; // 40x40, RGB565, or null
  uint32_t coverVersion = 0;       // change it whenever the cover changes

  Rug rug = Rug::Round;
  Plant plant = Plant::Leafy;
  Poster poster = Poster::None;
  Holiday holiday = Holiday::None;

  Pose pose;
  Surprise surprise = Surprise::None;
  int surpriseTime = 0;
};

// The buffers: pixels is Width*Height and should be fast memory, background is
// Width*Height, light is Width*Height bytes.
void begin(uint16_t *pixels, uint16_t *background, uint8_t *light);

// Draws one frame and marks which tiles changed. Returns true if the still parts
// of the room were redrawn too.
bool draw(const State &state, uint32_t frame);
bool changed(int tileX, int tileY);
void markAllChanged();
const uint16_t *pixels();

// The room's light applied to one color of the cover, for the full detail cover.
uint16_t coverLight(uint16_t color, int x, int y);

// Turns UTF-8 text into characters the pixel font has. Accents are dropped.
std::string toFont(const std::string &utf8);

Sky skyFromCode(int weatherCode);
float daylight(float skyHour); // 0 at night, 1 at noon
} // namespace Room
