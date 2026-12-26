// The audio engine. It does not depend on Windows or on the game: the surroundings come in as rays, the sound goes out as 48 kHz float
// stereo.
//
//   base.h           vectors, materials, rays
//   path.h           line of sight, detour, matter, air
//   place.h          flat walls and size of the surroundings
//   filters.h        filters, recordings
//   ears.h           direction of a sound
//   muzzle.h         the shot in front of the barrel and behind it
//   bounces.h        the sound from wall to wall
//   room_response.h  the response of the surroundings
//   convolution.h    applies that response to the gunshot
//   gunshot.h        the gunshot itself
//   bullet.h         crack and passage of a bullet; bullet_sound.h: their sound
//   terrain.h        distant echoes
//   render.h         puts everything together
//   weapons.h        recordings and data of each weapon
//   game_tables.h    the game's materials and weapons
//   wall_map.h, wall_scan.h, sieve.h   the copy of the game's walls, and how it is learned
#pragma once
#include "path.h"
#include "filters.h"
#include "place.h"
#include "ears.h"

namespace gs {

// ---------------------------------------------------------------- settings
struct Settings {  // values chosen by ear
    float volume = 1;
    float shot = 1;         // recorded gunshot
    float body = .15f;      // added low thump
    float punch = .5f;      // soft saturation
    float bright = 0;       // treble, dB
    float echo = 1;         // wall reflections
    float reverb = 1;       // bounces
    float tail = 1;         // distance, outdoors: recorded tail and simulated part
    float distant = 1;      // distance: terrain echoes, outdoors
    float distantTime = 8;  // their length, s
    float length = 1;       // multiplies the computed length
    float air = 1;          // muffling by distance (0 = none, 1 = realistic)
    float walls = 1;        // muffling by walls
    float suppressor = 0;   // suppressor: 0 = full blast, 1 = none
    float breath = 1;       // suppressor: hiss of the escaping gas
    float hush = 1;         // suppressor: body added to small guns, whose recordings are too dry
    float crack = 1;        // the bullet: crack
    float heft = 1;         // its body: the low whip that follows the snap (0 = snap only)
    float edge = 0;         // its treble, in dB, above about 4 kHz
    float whizz = 1;        // air moved by the bullet
    float underwater = 0;
    float ears = 0;   // ringing ears
    float speed = 1;  // slow motion
    // Realism (0 = off)
    float muzzle = 1;   // the shot is louder and brighter in front of the barrel than behind
    float facade = 1;   // a small wall reflects less bass than a large one
    float flutter = 1;  // the player's own shots, bouncing between two facing walls
    float floor = 1;    // the sharp reflection of the floor, indoors
    float blend = 1;    // far away in a building: sparse bounces blend together, reflections blur
    float wear = 2;     // muffling of the bounces by distance travelled and number of walls hit
    float snap = 1;     // pistols: sharp snap, trail, more reverb (0 = off)
};

// ---------------------------------------------------------------- one shot
// The recordings are cut at 90 ms and have almost no bass. The blast gives them body. decay: length of the blast, pulse: pressure wave,
// low: weight of the bass, tail: strength of the tail outdoors.
struct Blast {
    float decay = .06f, pulse = .006f, level = 1, low = 1, tail = 1;
    float gas = .04f, gasLevel = 1, warm = 0,
          dull = 0;  // with a suppressor: length and strength of the gas, dB added around 280 Hz, dB removed around 2300 Hz
    float snap = 0;  // how much of Settings::snap this weapon uses
};

struct Shot {
    Blast blast;
    Vec3 pos;
    Path path;
    const std::vector<const Sample*>* takes = nullptr;
    const Sample* tail = nullptr;                       // recorded tail, for outdoors
    const std::vector<const Sample*>* tails = nullptr;  // those of all weapons, for the distant echoes
    int count = 1;
    float rpm = 600;
    uint32_t seed = 1;
    Vec3 aim;  // direction of the shot, if known
    bool aimed = false;
};

}  // namespace gs
