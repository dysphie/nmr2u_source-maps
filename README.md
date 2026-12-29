# [NMRiH2: Unchained] Source Maps

A No More Room in Hell 2 mod that loads maps from NMRiH 1 and other Source games. Doors, triggers, trains, zombies and objectives work.


## Installing

1. Get [Unchained](https://github.com/dysphie/nmrih2_unchained) if you don't have it
2. Download `source-maps.zip` from the [latest release](https://github.com/dysphie/nmr2u_source-maps/releases/latest) and leave it zipped
3. In the game, go to **MODS > ADD MOD**, pick `source-maps.zip`, press **INSTALL**
4. Tick **Source Maps**
5. Press **ENABLE** when it asks. It asks because C++ mods can do anything to your PC, so look through the code first if you want

To update, do the same with the newer zip. Your settings stay. To remove it, select it in **MODS** and press **REMOVE**.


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
- Most physics. All you can do with loose props is carry them and knock them over
- Playing an NMRiH map with several people is new and hasn't been tested properly yet, so tell me what breaks


## Sharing a map as a mod

Make a folder with:

- `mod.ini`, with `Requires=source-maps` and `Side=both`
- `maps\<name>.bsp`
- `maps\<name>.nmo`, if it has NMRiH 1 objectives
- `maps\<name>_english.txt`, the text for those

To try it, put the folder in `game\Unchained\mods`. To share it, zip the folder. Players who join your server download it from you.

KZ maps need [one more file](https://github.com/dysphie/nmr2u_kz#adding-maps).


## Building

This is only for changing the code. You need Visual Studio C++.

1. Clone [nmrih2_unchained](https://github.com/dysphie/nmrih2_unchained) next to this folder
2. Run `build.bat`, which makes the `mod.dll`


## License

Do whatever you want with it as long as you don't make money from it. The long version is in [LICENSE](LICENSE).
