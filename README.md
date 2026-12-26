# BGS - Better Gun Sounds

A GTA VI mod (Xbox Series 1.0.2.1) that replaces the game's gunshots. Every shot is computed from the real walls around it, so a gun sounds different in a room, an alley or an open field.

- Echoes and reverb come from the actual walls, floors and terrain.
- Walls and distance muffle other people's shots.
- Fast bullets that pass close to you crack before the gunshot arrives.
- Impacts, ricochets and shell casings are still the game's own.
- Weapons without a replacement sound (rocket launcher, stun gun...) keep the game's sound.

## Install

Copy these from `build` into `plugins` (VISE) or `mods` (ViceHook):

- `BGS - Better Gun Sounds.asi`
- `BGS - Better Gun Sounds.ini`
- the folder `BGS - Better Gun Sounds`, which holds the sounds

To remove the mod, delete them.

## Use

- **End** key: switch between the mod's gunshots and the game's.
- With VISE (made with 0.9.10), the settings can be changed in game: **Pause Menu > VISE Plugins > BGS - Better Gun Sounds**. Changes are saved in the `.ini`, and your comments stay.
- You can also edit the `.ini` yourself. Saved changes apply in game within a second.
- To replace a sound, put your own 16-bit WAV file in the `sounds` folder under the same name, then restart the game. `levels.txt` holds the volume of each shot.
- To get a log, create an empty file named `BGS - Better Gun Sounds.log` next to the `.asi`.

On any other version of the game, the mod keeps the game's sounds.

## How it works

1. When someone shoots, the mod casts a few hundred of the game's rays and remembers the walls they hit.
2. Worker threads trace the sound from wall to wall, from the shooter to your ears.
3. The result is applied to a dry recording of the weapon, then mixed for two ears and sent to Windows.
4. The game's own gunshot is muted, only for the shots the mod really plays.

No game files are changed. One game function is hooked, the one that starts sounds.

## Build

Run `build.bat` (Visual Studio 2022). The ready-to-install mod ends up in `build`.

## Files

- `src/main.cpp`: plugin start-up, shot detection and main loop.
- `src/shot_jobs.h`: computes each shot on several threads.
- `src/audio_output.h`: mixes the shots and plays them.
- `src/mute.h`: mutes the game's gunshots.
- `src/settings.h`, `src/ini_file.h`, `src/mod.h`: the `.ini` and the log.
- `src/menu.h`: the settings page in the pause menu.
- `src/walls.h`: scans the walls around a shot.
- `src/game_rays.h`, `src/game_bullets.h`, `src/game_peds.h`: rays, bullets and people, read from the game.
- `src/vicehook.h`, `src/vise.h`: the two mod loaders. VISE interface from https://github.com/letilav0/VISE (MIT).
- `src/engine`: the audio engine, independent of the game. Start with `engine.h`.
- `sounds`: the weapon recordings.
- `BGS - Better Gun Sounds.ini`: the default settings.

## Game addresses (1.0.2.1)

| Address | Purpose |
|---|---|
| `0x4A7680` | starts a sound; hooked to mute gunshots |
| `0x4DD3550` | finds the sound sheet of a weapon |
| `0x95871D8` | list of the bullets in flight |
| `0xABB6918` | list of the people nearby |
| `0x1ABA2A0` | reads the result of a ray |

## License and credits

The code is under the MIT license (see `LICENSE`).

The recordings in `sounds` come from The Free Firearm Sound Library by Ben Jaszczak, Brian Nelson, Kevin Heras and Matthew Nanney (public domain, CC0).
