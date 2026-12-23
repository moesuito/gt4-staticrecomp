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
3. **Drawing.** `Panel` draws the menu's `View` on the CPU when it changes; the CoreGS 2.0 HUD layer blends it over the picture.
   GSdx draws in another process: there the shortcut does nothing yet and the log says so once.
4. **Applying.** Each row changes the running game at once and is written to `game-changes.toml` (the feedback file of TASK-213),
   which the launcher merges when the game ends and at its next start. `game.ini` starts read it too.

## First rows

| Row | Values | Launcher id |
|---|---|---|
| Resume | action | |
| Right stick: 360 camera | off, on | `camera_360` |
| Camera zoom | 0.50x to 2.00x | for this session |
| Full trigger range | off, on | `trigger_full_range` |
| Force feedback strength (with a wheel) | 0 to 200% | `wheel.toml` |
| Performance display | off, FPS, full | `performance_hud` |
| Fullscreen | off, on | `fullscreen` |
| Quit game | action, asks first | |

## Files

| File | Role |
|---|---|
| `native/overlay_menu.{hpp,cpp}` | rows, keys, questions, the shortcut, key repeat. No window, no renderer |
| `native/overlay_menu_panel.{hpp,cpp}` | the picture of the menu |
| `native/overlay_menu_host.{hpp,cpp}` | opening, holding the game, input, applying, saving |
| `native/overlay_menu_fixture.cpp` | CTest `native_overlay_menu` |

## Acceptance

- Never opened: the frames and `state.bin` of the identity gates are those of the build without the menu.
- Opened and closed in a race: the race clock and the simulation go on as if it had not been opened.
- Both languages; 640x360 to 3840x2160 and 21:9.
- Owner test with a controller, the keyboard and a wheel, in both games.
