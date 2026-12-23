# TASK-218: our own menu over the game (rc18)

Owner, 2026-12-22: a menu of our own, drawn over the game, instead of changing GT4's menus. Decisions the same day: hold Select +
Start for one second on the controller, F1 on the keyboard; the race pauses while it is open.

## How it works

1. **Opening.** `OpenGesture` (controller, wheel) or F1. F1 is left to the game when the player bound it.
2. **The game is held still, not paused.** The hold is right after the guest's VBlank has been handed to the renderer
   (`gs_stream::on_vsync`), with the VU1 worker's output drained: nothing of the frame is pending. The emulation thread then
   stays in the menu's loop: it pumps the window's messages, reads the input, and asks the renderer for the same picture again.
   No guest instruction runs, so the race clock, the physics and the sound stay where they were, on every screen of both games.
   GT4's own pause is not used: it exists only in races and would change the game's state.
3. **Drawing.** `Scene` turns the menu's `View` and the time into a list of shapes (`native/overlay_shapes.hpp`): rounded boxes,
   rings, letters and glass. CoreGS 2.0 draws the list as instanced quads (`hud/hw_shape_layer.*`, `menu_shapes.vert/.frag`) over the
   picture, whose small blurred copy shows through the glass. So the menu moves at 60 a second at any resolution, and nothing is
   made on the graphics card before it first opens. GSdx draws in another process: there the shortcut does nothing yet and the log
   says so once.
4. **Applying.** Each row changes the running game at once and is written to `game-changes.toml` (the feedback file of TASK-213),
   which the launcher merges when the game ends and at its next start. `game.ini` starts read it too.

## How it looks (owner, 2026-12-22: "a prettier menu, with animations")

- The launcher's colours and faces (Michroma, Roboto), a glass panel that slides in, rows that arrive one after the other.
- The selection glides from row to row on a spring; switches, sliders and words follow their values.
- A card beside the panel explains the selected setting with a small moving picture that follows the value: the camera going round
  the car with the stick, or the stick as throttle and brake. Without room for the card, the help goes under the rows.
- The footer names the buttons of the device used last: Xbox, PlayStation or keyboard. The mouse works too.
- English and Portuguese, from the launcher or Windows, and changed in the menu itself.

## Rows

In three pages, Game, Picture and Controls, changed with L1 and R1, Q and E, or a click (TASK-222, `RC18-LIVE-SETTINGS.md`, which also
lists the graphics rows). The first ones:

| Row | Values | Launcher id |
|---|---|---|
| Resume | action | |
| Right stick: 360 camera | off, on | `camera_360` |
| Camera zoom | 0.50x to 2.00x | `camera_zoom` (TASK-221) |
| Steering response | the 7 curves of `controls.toml` | `controls.toml`, as `lstick_curve` (TASK-220) |
| Full trigger range | off, on | `trigger_full_range` |
| Force feedback strength (with a wheel) | 0 to 200% | `wheel.toml` |
| Performance display | off, FPS, full | `performance_hud` |
| Fullscreen | off, on | `fullscreen` |
| Menu language | English, Português | `language` |
| Quit game | action, asks first | |

## Files

| File | Role |
|---|---|
| `native/overlay_menu.{hpp,cpp}` | rows, keys, questions, the shortcut, key repeat. No window, no renderer |
| `native/overlay_menu_scene.{hpp,cpp}`, `overlay_menu_pictures.cpp` | how it looks and moves; the small pictures |
| `native/overlay_text.{hpp,cpp}`, `overlay_menu_fonts.rc` | the letters, drawn once by GDI into an atlas |
| `native/overlay_menu_rows.{hpp,cpp}` | the rows of the running game |
| `native/menu_changes.hpp` | `game-changes.toml` |
| `native/hw_gs/hud/hw_shape_layer.{hpp,cpp}` | the shapes on the screen (Vulkan) |
| `native/overlay_menu_host.{hpp,cpp}` | opening, holding the game, input, applying, saving |
| `native/overlay_menu_fixture.cpp`, `_scene_fixture.cpp`, `_host_fixture.cpp` | CTest `native_overlay_menu`, `_scene`, `_host`; `overlay_menu_scene_fixture --pictures <folder>` writes the menu as pictures |

`GT4_MENU_TEST=<vblank>:<keys>` opens the menu in a bench and presses keys (`u d l r a b`, `p` and `n` for the pages, a dot waits).

## Acceptance

- Never opened: the frames and `state.bin` of the identity gates are those of the build without the menu.
- Opened and closed in a race: the race clock and the simulation go on as if it had not been opened.
- Both languages; 640x360 to 3840x2160 and 21:9.
- Owner test with a controller, the keyboard and a wheel, in both games.
