# [NMRiH2: Unchained] Source Maps

A No More Room in Hell 2 mod that loads maps from NMRiH 1 and other Source games. Doors, triggers, trains, zombies and objectives work.


## Installing

1. Get [Unchained](https://github.com/dysphie/nmrih2_unchained) if you don't have it
2. Download `source-maps.zip` from the [latest release](https://github.com/dysphie/nmr2u_source-maps/releases/latest). Don't unpack it
3. In the game, go to **MODS > ADD MOD**, pick `source-maps.zip`, press **INSTALL**
4. Tick **Source Maps**
5. Press **ENABLE** when it asks. It's a C++ mod, so it can do anything to your PC. The code is right here if that bothers you

Updating is the same thing with a newer zip, and your settings stay. To get rid of it, select it in **MODS** and press **REMOVE**.


## Playing

Start any match, then in chat:

- `!bsp`: lists the maps. `!bsp <name>` loads one, `!bsp off` removes it
- `!objective`: what to do
- `!next`: skips an objective
- `!restart`: starts the map over
- `!spawn`: back to the start

Only the host and admins can load maps. Everyone on the server needs the mod.


## Adding maps

- If you have NMRiH 1 installed, its maps are already in the list. Same for anything in `sourcemods`
- Anything else goes in `game\Unchained\mods\source-maps\maps`: `name.bsp`, plus `name.nmo` and `name_english.txt` if it has objectives

Zombies, weapons and items are the ones from this game. Sounds come from the map.


## What doesn't work

- VScript. Maps that need it load, but whatever the script does won't happen
- Lights that switch on and off, particles, sprites, prop animations
- Most physics. Loose props can be carried and knocked over, that's it
- Several players on one NMRiH map is new and hasn't had a real test yet. Tell me what breaks


## Sharing a map as a mod

Make a folder with:

- `mod.ini`, with `Requires=source-maps` and `Side=both`
- `maps\<name>.bsp`
- `maps\<name>.nmo`, if it has NMRiH 1 objectives
- `maps\<name>_english.txt`, the text for those

Put it in `game\Unchained\mods` to try it. Zip the folder to share it. Players who join your server download it from you.

KZ maps need [one more file](https://github.com/dysphie/nmr2u_kz#adding-maps).


## Building

Only if you want to change the code. Needs Visual Studio C++.

1. Clone [nmrih2_unchained](https://github.com/dysphie/nmrih2_unchained) next to this folder
2. Run `build.bat`. You get a `mod.dll`


## License

Do whatever you want as long as you don't make money from it. Long version in [LICENSE](LICENSE).
