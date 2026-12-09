# Elfstead

![Elfstead](elfstead_survival.png)

A block-building survival sandbox on the Kestrel engine. You play a small elf (the one from `D:\Games\Untitled.blend`)
exploring an endless world of meadows, Whisperwood forests, violet Shroom Glades, Amber Dunes, Frostpeaks,
lakes and caves. Gather, craft, keep fed and warm, or switch to creative and just build.

Everything is original: the block art and item icons are painted by code, the music and sounds come
from the engine's own synthesiser and composer (see *Sound and music* below), and the elf and the animals (Mossboar, Puffhen, Woolhorn) are modelled in Blender.

## Run

Double-click `run.bat` (builds first if needed), or:

```
build.bat
build\elfstead.exe
```

`build.bat` uses the Visual Studio 2026 C++ tools and CMake (NMake). The Kestrel engine source is in
`kestrel\` and is built together with the game. GLFW is downloaded on the first build.

The title screen offers **Continue**, **New Survival World**, **New Creative World** and **Settings**.
Worlds are saved in `saves\` (`world.elf`, `world2.elf`, ...); the game saves when you leave or press F5.
Worlds from before survival mode open in creative mode (you can switch in Settings).

## Controls

| Input | Action |
| --- | --- |
| W A S D | Move |
| Mouse | Look |
| Space | Jump, swim up (and climb out onto a bank), fly up |
| Ctrl | Fly down |
| Shift | Sprint |
| Left mouse (hold) | Mine the block you aim at, or hit an animal |
| Right mouse | Place the held block, open/close a door, eat, put on a cloak; on a Tinker's Table or Hearth: open crafting |
| E or Tab | Inventory and crafting |
| Q | Drop one of the held item (Ctrl+Q: the whole stack) |
| 1-9, mouse wheel | Choose a hotbar slot |
| Middle mouse | Creative: copy the aimed block into the selected slot |
| F | Creative: toggle flying |
| V | First / third person |
| L | Wake or rest your wisp (the light that follows you) |
| T | Skip ahead three hours |
| F5 | Save |
| F1 / F3 | Controls / debug info |
| Esc | Pause menu (settings, save and quit) |

In the inventory: click to pick up or put down a stack, right-click to split it or place one,
Shift-click to move between the hotbar and the pack, click outside the panel to drop what you hold.

## Survival

- **Health** (red, left) heals slowly while you are well fed. Falls of more than three blocks, starving,
  freezing, overheating and running out of air hurt. When it runs out you faint and wake up at home;
  everything you carried is left where you fell.
- **Food** (amber, right) drains slowly, faster when you sprint, mine or are cold. Eat with right click:
  Gleamberries (from canopy leaves and ferns), Wildmeat, Roast Wildmeat, Glowcap Skewers (these also warm you).
- **Warmth** (top left) follows your surroundings: Frostpeaks, high ground, night and water are cold,
  the Amber Dunes are hot at midday. A Hearth nearby warms you a lot, a lantern a little,
  and a Fleece Cloak (worn in the WORN slot or with right click) keeps out the cold.
- **Breath** (blue, under water) lasts ten seconds.

Blocks drop items you collect by walking over them: Slate gives Rubble, Glimmer gives Amber, leaves sometimes
give Twigs or Gleamberries. Picks mine stone faster, axes wood; better tools last longer.

### Recipes

| Make | From | Where |
| --- | --- | --- |
| 4 Boards | 1 Barkwood (or 2 from 1 Stalk) | by hand |
| 4 Twigs | 2 Boards | by hand |
| Tinker's Table | 4 Boards | by hand |
| Twig / Slate / Amber Pick | 2 Twigs + 3 Boards / Rubble / Amber | Tinker's Table |
| Twig / Slate / Amber Axe | 2 Twigs + 2 Boards + 1 Canopy / 2 Rubble + 1 Boards / 2 Amber + 1 Boards | Tinker's Table |
| Hearth | 8 Rubble | Tinker's Table |
| Door | 6 Boards | Tinker's Table |
| 2 Lanterns | 4 Twigs + 1 Amber (or 1 from 2 Twigs + 2 Glowcaps) | Tinker's Table |
| 4 Elfbrick | 4 Slate | Tinker's Table |
| Fleece Cloak | 6 Fleece + 2 Feathers | Tinker's Table |
| Slate | 1 Rubble | Hearth |
| Pane | 1 Dune Sand | Hearth |
| Clay | 2 Loam | Hearth |
| Roast Wildmeat | 1 Wildmeat | Hearth |
| Glowcap Skewer | 1 Twig + 2 Glowcaps | Hearth |

A station counts if it is within four blocks of you.

### Animals

| Animal | Lives in | Drops |
| --- | --- | --- |
| Mossboar | Whisperwood, Shroom Glades, Meadows | Wildmeat |
| Puffhen | Meadows, Whisperwood | Feathers, Wildmeat |
| Woolhorn | Frostpeaks, sometimes Meadows | Fleece, Wildmeat |

They wander, call to each other, avoid ledges and water, and run when hit.

### Water

Water flows: dig next to a lake and it pours into the hole, spreading up to six blocks over flat ground
and falling down drops. Flowing water dries up when its source is blocked off.

## Sound and music

All audio is made live by the Kestrel sound engine; there are no audio files.

- **Music** is composed while it plays, one bar ahead, in a mood picked from where you are: Meadow,
  Whisperwood, Shroom Glade, Amber Dunes, Frostpeaks, Night, Caves, plus a fixed title theme.
  Each piece has a song form (intro, A, B, sometimes a breakdown, A again, outro), a melody built from
  a motif that is repeated, answered and varied, voice-led chords, bass, arpeggios, a counter-melody,
  percussion with fills and little chimes. Moods change gracefully: the current piece wraps up in two
  bars before the next mood starts. Getting hurt, fighting and low health make the music busier.
  Between pieces there are quiet stretches of half a minute to a minute or so.
- **Ambience**: wind (stronger up high and in the Frostpeaks), birdsong by day (most at dawn), crickets
  at night, rustling leaves in forests, lapping water and bubbles near water, and drips in caves.
- **Effects** (digging, steps, doors, animals, eating...) are built from layered synth patches at start-up.

The engine costs about 3-5% of one CPU core for the music and almost no memory.
`elfstead.exe --dumpaudio DIR` writes every effect, a piece of each mood and three ambiences as .wav files.

## Settings

Music volume, sound volume, mouse sensitivity, view distance (5 to 16 chunks), field of view, FPS counter,
and the game mode of the current world. Saved in `saves\settings.cfg`.

## Code

```
src/main.cpp     game loop, screens (title, pause, settings, inventory, fainted), player, mining and placing,
                 items lying in the world, crafting, survival stats, day/night, HUD
src/World.*      chunk streaming (16x128x16), terrain/biomes/caves/trees, meshing with ambient occlusion,
                 doors, flowing water, voxel raycast, save files
src/Physics.h    box-against-voxels movement for the elf and the animals (doors are thin boxes)
src/Animals.*    animal models, wandering/fleeing, spawning by biome, hits and drops
src/Items.*      items, stacks, the inventory, block drops, recipes, creative palette
src/Sound.*      synthesised sound effects and the three generated music pieces
src/Atlas.*      every block texture and item icon, painted procedurally at startup
src/Blocks.h     block types and properties
src/Noise.h      seeded Perlin noise
src/Font.h       tiny pixel font for the HUD
tools/make_animals.py   builds the animal models in Blender and exports them (see below)
assets/          the elf and the animals as OBJ parts with material colours; animals.blend
```

To re-export the elf after editing it in Blender, export each part as OBJ with materials,
forward -Z and up Y, into `assets/` with the same file names (`elf_body`, `elf_arm_l/r`, `elf_leg_l/r`).
To rebuild the animals: `blender -b --factory-startup --python tools/make_animals.py`
(or open `assets/animals.blend`, edit, and export the parts the same way).

### Engine changes made for this game (in `kestrel\`)

- `Audio`: a small software mixer on miniaudio (vendored): mono buffers, volume, pitch, pan, looping, fades, groups,
  and live `AudioStream`s (rendered outside the mixer lock) with gliding group volumes.
- `Synth` (`kestrel/Synth.h`): the synthesiser. `Patch` describes an instrument: two band-limited oscillators
  (sine, triangle, saw, square, noise) with unison and sub, FM, a plucked-string model, pitch envelope, glide
  and vibrato, a resonant state-variable filter with its own envelope, drive, tremolo and ADSR. `SynthRack`
  is a 12-track, 40-voice studio with sample-timed notes, voice stealing, reverb and ping-pong delay sends
  and a bus compressor; it plays live or renders offline. `renderSound()` layers patches into an effect.
- `Music` (`kestrel/Music.h`): `MusicPlayer`, the generative composer driven by `MusicStyle`s (key, mode,
  tempo, progressions, instruments per part, energy, drums), steered with `setMood()` and `setIntensity()`;
  and `Ambience`, layered nature sounds with `setLevel()`.
- `Window::cursorPos()` and more key codes, for the menus.
- `Vertex` has a colour and a glow value; `loadOBJ` reads `.mtl` diffuse colours into vertex colours.
- `Texture` class; `Material::texture`, `alphaCutoff` (cut-out leaves and flowers, also in shadows) and `opacity` (see-through water, drawn sorted after opaque meshes).
- Frustum culling for the camera and the shadow map.
- `Renderer::drawOverlay()` for 2D HUD quads.
- `MeshRenderer::visible` (false + `castsShadow` = shadow only).

### Testing

- `build\elfstead.exe --selftest` checks flowing water, doors, drops, crafting, hunger, cold, eating and animal drops.
- `build\elfstead.exe --swimtest` checks that the elf can climb out of water onto a bank.
- `build\elfstead.exe --screenshot out.ppm [--survival] [--inventory] [--menu] [--frames N] [--third] [--time 0.5] [--yaw Y] [--pitch P] [--pos X Z] [--height H]`
  builds a small scene (wall, door, lantern, hearth, table, animals) in front of the elf, renders N frames and saves one.
- `build\elfstead.exe --dumpaudio DIR` writes every sound effect and music piece as .wav files.

None of the test modes touch your saves.
