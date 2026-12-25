#pragma once
#include "chemin.h"
#include "filtres.h"
#include "lieu.h"
#include "oreilles.h"

namespace gs {

struct Settings {
    float volume = 1;
    float shot = 1;
    float body = .15f;
    float punch = .5f;
    float bright = 0;
    float echo = 1;
    float reverb = 1;
    float tail = 1;
    float distant = 1;
    float distantTime = 8;
    float length = 1;
    float air = 1;
    float walls = 1;
    float suppressor = 0;
    float breath = 1;
    float hush = 1;
    float crack = 1;
    float heft = 1;
    float edge = 0;
    float whizz = 1;
    float underwater = 0;
    float ears = 0;
    float speed = 1;
    float muzzle = 1;
    float facade = 1;
    float flutter = 1;
    float floor = 1;
    float blend = 1;
    float wear = 2;
    float snap = 1;
};

struct Blast {
    float decay = .06f, pulse = .006f, level = 1, low = 1, tail = 1;
    float gas = .04f, gasLevel = 1, warm = 0,
          dull = 0;
    float snap = 0;
};

struct Shot {
    Blast blast;
    Vec3 pos;
    Path path;
    const std::vector<const Sample*>* takes = nullptr;
    const Sample* tail = nullptr;
    const std::vector<const Sample*>* tails = nullptr;
    int count = 1;
    float rpm = 600;
    uint32_t seed = 1;
    Vec3 aim;
    bool aimed = false;
};

}
