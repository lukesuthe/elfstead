# Elfstead

![Elfstead](elfstead_screenshot.png)

A block-building sandbox on the Kestrel engine. You play a small elf (the one from `D:\Games\Untitled.blend`)
exploring an endless world of meadows, Whisperwood forests, violet Shroom Glades, Amber Dunes, Frostpeaks,
lakes and caves, and building whatever you like.

## Run

Double-click `run.bat` (builds first if needed), or:

```
build.bat
build\elfstead.exe
```

`build.bat` uses the Visual Studio 2026 C++ tools and CMake (NMake). The Kestrel engine source is in
`kestrel\` and is built together with the game. GLFW is downloaded on the first build.

## Controls

| Input | Action |
| --- | --- |
| W A S D | Move |
| Mouse | Look |
| Space | Jump, swim up, fly up |
| Ctrl | Fly down |
| Shift | Sprint |
| Left mouse (hold) | Mine the block you aim at (harder blocks take longer) |
| Right mouse | Place the selected block (hold to keep placing) |
| Middle mouse | Copy the aimed block into the selected slot |
| 1-9, mouse wheel | Choose a hotbar slot |
| Q / E | Change which block the selected slot holds |
| V | First / third person |
| F | Toggle flying |
| L | Wake or rest your wisp (the light that follows you) |
| T | Skip ahead three hours |
| F5 | Save (the game also saves when you close it) |
| F1 / F3 | Controls / debug info |
| Esc | Free the mouse; press again to quit |

Lanterns you place light up the area at night. Crystals, glowcaps and lanterns glow on their own.
The world, your position and every block you changed are saved in `saves\world.elf`.
Delete that file to start a new world.

## Code

```
src/main.cpp    game loop, player movement, elf rig and animation, mining/placing, day/night, HUD
src/World.*     chunk streaming (16x128x16), terrain/biomes/caves/trees, meshing with ambient occlusion,
                voxel raycast, save files
src/Atlas.*     every block texture, painted procedurally at startup
src/Blocks.h    block types and properties
src/Noise.h     seeded Perlin noise
src/Font.h      tiny pixel font for the HUD
assets/         the elf, exported from Blender as body + arms + legs (OBJ with material colours)
```

To re-export the elf after editing it in Blender, export each part as OBJ with materials,
forward -Z and up Y, into `assets/` with the same file names (`elf_body`, `elf_arm_l/r`, `elf_leg_l/r`).

### Engine changes made for this game (in `kestrel\`)

- `Vertex` has a colour and a glow value; `loadOBJ` reads `.mtl` diffuse colours into vertex colours.
- `Texture` class; `Material::texture`, `alphaCutoff` (cut-out leaves and flowers, also in shadows) and `opacity` (see-through water, drawn sorted after opaque meshes).
- Frustum culling for the camera and the shadow map.
- `Renderer::drawOverlay()` for 2D HUD quads.
- `MeshRenderer::visible` (false + `castsShadow` = shadow only).

### Testing

`build\elfstead.exe --screenshot out.ppm [--frames N] [--third] [--time 0.5] [--yaw Y] [--pitch P] [--pos X Z] [--height H]`
loads the world, builds a small lantern-lit wall in front of the elf, renders N frames and saves one.
It never touches the save file.
