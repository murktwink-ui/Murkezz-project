# Frame cost on crowded outdoor scenes

Analysis of the render hot path in `engine/`, the optional phase timer and the optimizations that keep the picture unchanged.

## Measurement

The reported comparison is from one build (Direct3D 9 backend, 1920x1080 widescreen):

| Scene | Frame time | 1% worst | Actors |
|---|---|---|---|
| Dark interior | 15.7 ms (61 fps) | 34.4 ms | 4-5 |
| Open arena | 60.3 ms (16 fps) | 91.5 ms | 20+ spectators plus ivy, railings, street lights and shadows |

The delta is about 44.6 ms per frame. The actors are the dominant variable: each visible creature or object builds, poses, shades and submits its own Granny model, and most of that work is on the CPU before `IDirect3DDevice9::DrawPrimitiveUP` and `Present`.

## Hot path of one frame

1. `GameShell::draw_game` (`app/game_shell.cpp`) resets the per-frame caches (`ActorModels::begin_frame`, `TextureLookup::trim`), then `ActorScene::collect` (`engine/scene/actor_scene.cpp`) walks all creatures and objects, culls by screen margin, chooses a motion and builds a `SceneObject` with a `draw` closure holding a `Placement`.
2. `GameShell::draw_world` calls `WorldScene::render` (`engine/scene/world_scene.cpp`). It walks the diamond cells of the view, draws ground and statics into five draw lists, and inserts each `SceneObject` into list 3 of its cell. `WorldScene::draw_entry` case `0x40` then calls `o.draw(r_)`.
3. That closure poses the shared `SceneModel` (`ActorScene::make_object`): `set_motion`, `pose_blend` or `pose`, optional `hang_by_neck`, then health ring, `SceneModel::draw_shadow`, `SceneModel::draw`, rider and outfit pieces.
4. `SceneModel::pose` / `pose_blend` (`engine/scene/scene_model.cpp`) call `pose_world` / `blend_world` (`engine/model/anim.cpp`) and `skin_meshes` (`engine/model/render.cpp`) for every mesh position, including positions no pass uses.
5. `SceneModel::draw_shadow` and `SceneModel::draw` each iterate every pass triangle, rotate every corner, transform normals through the blended bone matrix, normalize, compute Gouraud light with `lround`, map UVs and append to `verts_`. `r.set_alpha_test`, `r.set_wrap`, `r.set_filter` can flush the D3D9 batch. `D3D9Renderer::flush` (`engine/gfx/d3d9_renderer.cpp`) changes render states and submits the accumulated `D3DVertex` array with `DrawPrimitiveUP`; `end_frame` calls `EndScene` and `Present`.
6. `WorldEffects::draw_after_light` (`app/world_effects.cpp`) adds particles, weather and the night grid (`engine/scene/lighting.cpp`, `engine/scene/particles.cpp`, `engine/scene/art_fx.cpp`). These are full-screen and mostly independent of actor count, with the exception of shadow/light accumulation over the populated area.

### What scales with the actor count

- `skin_meshes` computed `Mat34 blend_matrix` plus a point transform for every position of every mesh, even positions that no drawn pass references, on every pose call.
- `SceneModel::draw` repeated per triangle corner what is shared between corners: rotation of the skinned position, bone transform and normalization of the normal, and `lround` of the vertex light. With a typical humanoid model of roughly 4,800 triangles, 25 actors means about 120,000 triangles, or 360,000 corners, processed twice (shadow and body).
- `verts_` was filled with `push_back` after repeated `clear()` calls, and `draw_shadow` resized it to the sum of all pass corners every frame, zero-initializing the whole array before overwriting it.
- `WorldScene::render` scanned the complete `objects` vector for every walked cell. With thousands of cells and 25+ objects this is tens of thousands of comparisons per frame.

## Optional phase timer

`engine/core/frame_timer.h` and `engine/core/frame_timer.cpp` provide `FrameTimer` and the RAII `FramePhase` guard. Enable with `-frame-timer` on the command line or by pressing F12 in the game (both are developer switches, listed in `kNoControl` in `tests/test_launcher.cpp`). Every two seconds the game log gets one line with the average milliseconds per frame for the seven phases: `sammeln`, `boden`, `schatten`, `skin`, `figuren`, `effekte`, `ausgabe`. Nested phases account exclusively, so the child's time is subtracted from the parent and the sum is the frame time. When disabled, `FramePhase` is a single boolean test and no clock is read, no counter is touched and nothing is printed.

## Optimizations

- `skin_meshes` takes an optional list of used positions (`engine/model/render.h`, `engine/model/render.cpp`); `ModelInstance` passes its existing `used_` list and `SceneModel` passes the positions its passes actually draw. `ModelInstance` and `SceneModel` also skip a pose when motion, time and blend weight are identical to the last pose (covers static and paused actors between animation ticks).
- `SceneModel` builds a `PassCache` once per pass with unique positions, unique `(position, normal)` pairs, pre-resolved UVs and triangle indices into those arrays. `prepare_pose` rotates each unique position and computes each unique vertex light once, and `ensure_screen` caches screen positions for body and shadow together. `draw_shadow` and `draw` assemble `verts_` by index, reuse persistent buffers (`verts_`, `shadow_verts_`), and cull triangles whose three screen corners are all outside the viewport. Hit frames (`rasterizes() == false`) still update `last_x0` to `last_y1` and `last_triangles` from the same cached positions.
- `WorldScene::render` sorts the object indices by `(cx + cy, cx - cy)` once and merges them into the cell walk, replacing the per-cell linear scan while keeping the exact draw order.

## Validation

`tests/test_frame_timer.cpp` checks the timer switch and verifies pixel-identical output, identical hit frames, identical triangle counts and identical bone matrices between the cached and forced-recomputed paths for both `pose` and `pose_blend`.

A synthetic harness (25 skinned actors with 4,800 triangles each, 1920x1080, GCC -O2 on Linux, renderer stub that only counts vertices) measured the CPU work of the actor paths:

| Actors | Before: pose+skin / shadow / draw | After: pose+skin / shadow / draw |
|---|---|---|
| 25 | 1.57 / 3.22 / 10.51 ms (15.30 ms) | 1.84 / 3.82 / 1.51 ms (7.17 ms) |
| 5 | 0.30 / 0.59 / 1.98 ms (2.86 ms) | 0.32 / 0.58 / 0.25 ms (1.15 ms) |

The per-triangle draw assembly dropped by about 7 times; the remaining shadow cost is dominated by writing the shadow vertex buffer. This is a CPU-side stub measurement, not a Direct3D 9 hardware measurement. The GPU cost of alpha-blended shadow overdraw, `DrawPrimitiveUP` transfers and the night light grid still needs to be checked on Windows with the actual game data.

The Linux test run without game data passes the new cases and reports the same single pre-existing failure (`ui_loading_bar_fill`, font rendering in the headless Linux harness) as before these changes; 409 cases that need game data were skipped.
