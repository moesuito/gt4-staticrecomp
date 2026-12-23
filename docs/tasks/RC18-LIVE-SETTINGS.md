# TASK-222: every setting that can change while the game runs (rc18)

Owner, 2026-12-23: go through the settings and make everything that can be switched on the fly work without opening the game again, the
resolution and the graphics included. The menu of TASK-218 is where they are; its pages and rows are in
`native/overlay_menu_rows.cpp`.

## What changes at once

| Setting | Launcher id | How |
|---|---|---|
| Resolution (render scale) | `render_scale` | when the menu closes, see below |
| Frame rate in races, 60 or 30 | `frame_rate` | `frame_skip::Controller::set_mode`, from the next frame |
| VSync | `vsync` | the swapchain is made again with the other present mode |
| Anti-aliasing, sharpening | `fxaa`, `coregs_sharpening` | the picture behind the menu is composed again, so the change is seen at once |
| Small effects in full resolution | `effect_targets` | the targets up to 256 pixels wide move between 1x and the internal scale |
| Lights glare, road sheen | `effect_flares`, `effect_road_sheen` | from the next frame |
| Custom textures | `texture_load` | off keeps the packs loaded; on for the first time reads the folder |
| Performance display, fullscreen, menu language | `performance_hud`, `fullscreen`, `language` | TASK-218 |
| 360 camera, camera zoom | `camera_360`, `camera_zoom` | TASK-218, TASK-221 |
| Dead zones and response curves of the sticks and triggers | the Controls page's ids | `controls::set_analog` on both players' controllers |
| Full trigger range, wheel force | `trigger_full_range`, `wheel.toml` | TASK-218 |

## What still needs the game to start again

| Setting | Why |
|---|---|
| Renderer (CoreGS 2.0 or GSdx) | another program draws; the state of the graphics chip lives in it |
| Graphics card, one-queue presentation | the Vulkan device is made once |
| Monitor and the screen's aspect ratio | the game's own projection and HUD layout are patched at the start; the window itself can be moved |
| Which button does what, which controller is whose, the wheel's buttons | the launcher's drawing of the controller is the place to change them |
| GSdx's own options | GSdx draws in another process and has no such command; there the menu does not open yet |

## The resolution

CoreGS 2.0 keeps every target as one image at the internal scale. With the game held between two frames, nothing is being drawn, so:

1. **The menu closes and the game stays held.** `Backend::prepare_scale`, on a thread, compiles the shaders this card has not made for
   the new scale: the launcher's prepare (IN-507, TASK-206) inside the running game, with the same guard and files. A progress card is
   shown; Back leaves it, and then the draws of the missing shaders use the general one (the same pixels) until the next start. A scale
   that was prepared before takes no time.
2. **`core2::Renderer::ApplyGraphics`** waits for the graphics card, takes the new scale (`Gpu::ChangeScale`) and moves every target to
   it (`Gpu::RescaleImage`, a blit that takes the nearest old pixel). Textures are at 1x and stay. The next frame is drawn at the new
   scale.
3. **When it does not fit** (the card's memory), the targets go back to the old scale and the menu's row says so.

The choices are the launcher's Render scale steps with their multipliers on this display (`GT4_MENU_RENDER_SCALES`, `game.ini`
`menu_render_scales`), so what is chosen in the game goes back as the launcher's own percentage.

## Acceptance

- A race that starts at 1x and changes to 3x in the menu shows, after the first frames, the pictures of a race that started at 3x,
  bit for bit; the same for the way down and for each effect.
- With the menu never opened, frames and cycles are those of rc17.
- `native_overlay_menu`, `_scene`, `_host`, `native_standalone`, `controls_fixture`, `hw_shape_layer`, the launcher's tests.
