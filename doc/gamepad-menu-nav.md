# Gamepad Menu Navigation

Branch `gamepad-menu-nav` — gamepad control of every Luanti **menu**, plus
background pad input for local multi-client (hotseat) setups on one machine.
Aimed at upstream [luanti-org/luanti#4153](https://github.com/luanti-org/luanti/issues/4153).

## What this adds

Stock Luanti menus (main menu, pause menu, and formspecs — inventory, crafting,
chests) are keyboard/mouse only; the gamepad is supported only in-game (move,
jump, dig). This branch extends gamepad support to **menus** through a spatial
focus navigator, and adds a setting so a pad keeps working while its window is
**unfocused** — required for two-player hotseat on a single machine.

Design principle: **no synthetic key events.** Gamepad button/axis events are
matched against configurable bindings and routed to `FocusNavigator`, which
moves the GUI focus (`CGUIEnvironment::setFocus()`) and activates through the
focused element's **normal** GUI action path (a mouse-click equivalent). Menus
stay input-agnostic and the diff stays PR-shaped.

## Components

| File | Role |
|---|---|
| `src/gui/focusnavigator.h` / `.cpp` | `FocusNavigator` — routes gamepad events to focus navigation while a modal menu is open; spatial focus selection, activation, container actions, tab cycling. Fully inactive outside menus, so in-game pad controls are untouched. |
| `src/client/inputhandler.cpp` | Feeds gamepad events to the navigator while a menu is active; everything else passes through unchanged. |
| `src/client/keycode.cpp` | Translates `EET_GAMEPAD_BUTTON_EVENT` / `EET_GAMEPAD_AXIS_EVENT` into `KeyPress(GAMEPAD_*)`. |
| `src/client/game.cpp` | `gamepad_unfocused_input` — keeps gamepad input state alive while the window is unfocused. |
| `src/defaultsettings.cpp`, `builtin/settingtypes.txt` | Setting defaults and settings-menu registration. |
| `src/test/client/test_focusnavigator.cpp` | Unit tests: spatial selection, axis/digital steppers, move gate, tab cycling, real-layout fixtures. |

## How navigation works

- **Spatial focus selection** (`nextFocusSpatialIndex`) — two tiers.
  *Tier 1 (aligned):* candidates whose cross-axis rect band overlaps the current
  widget's band (same row for horizontal moves, same column for vertical) win;
  the nearest wins on primary distance. *Tier 2 (fallback, only when nothing is
  aligned):* half-plane nearest-neighbour with a double-weighted cross-axis
  penalty. **No wrap-around** at layout edges.
- **Analog stick** — `FocusAxisStepper`: one step per full stick excursion
  (hysteresis), so holding the stick does not auto-repeat.
- **D-pad / digital buttons** — `DigitalMoveGate`: release gating (one step per
  physical press) plus a 100 ms cooldown backstop against event jitter and
  contact bounce.
- **Activation** — South/A is a click on a widget, and a press-and-hold in an
  activation-point region: press picks up / starts a drag, movement while held
  sweeps cells (bulk inventory fill via a synthesized drag-move), release
  finalizes. A double-tap (2×A within 500 ms) activates — e.g. the main-menu
  world list plays the pointed world.
- **Tab / section cycling** — LB/RB cycles tabs and sections; left/right on a
  focused tab header cycles that header's tabs in place.
- **Containers** (inventory, crafting, chests) — activation is translated into
  synthesized mouse events at the pointed cell, following the engine's official
  touch-input precedent (the same C++ path as Android).

## Settings

All are read from `minetest.conf`. Keybindings use the standard key-name parser
and accept `GAMEPAD_BUTTON_N` and `GAMEPAD_AXIS_PLUS_N` / `GAMEPAD_AXIS_MINUS_N`
tokens.

| Setting | Default | Meaning |
|---|---|---|
| `gamepad_menu_nav_up` | `GAMEPAD_BUTTON_11\|GAMEPAD_AXIS_MINUS_1` | Focus up (D-pad up / left stick up) |
| `gamepad_menu_nav_down` | `GAMEPAD_BUTTON_12\|GAMEPAD_AXIS_PLUS_1` | Focus down |
| `gamepad_menu_nav_left` | `GAMEPAD_BUTTON_13\|GAMEPAD_AXIS_MINUS_0` | Focus left |
| `gamepad_menu_nav_right` | `GAMEPAD_BUTTON_14\|GAMEPAD_AXIS_PLUS_0` | Focus right |
| `gamepad_menu_activate` | `GAMEPAD_BUTTON_0` | Activate / click (South, A) |
| `gamepad_menu_back` | `GAMEPAD_BUTTON_1` | Back / close (East, B) |
| `gamepad_menu_right_click` | `GAMEPAD_BUTTON_2` | Right-click semantics (West, X) |
| `gamepad_menu_wheel_down` | `GAMEPAD_BUTTON_3` | Scroll list down (North, Y) |
| `gamepad_menu_shift_click` | `GAMEPAD_AXIS_PLUS_4` | Shift-click / quick-move (LT, analog) |
| `gamepad_menu_section_prev` | `GAMEPAD_BUTTON_9` | Cycle section/tab left (LB) |
| `gamepad_menu_section_next` | `GAMEPAD_BUTTON_10` | Cycle section/tab right (RB) |
| `gamepad_unfocused_input` | `false` | Keep gamepad input alive while the window is unfocused |
| `gamepad_menu_nav_debug` | `false` | Log navigation candidate geometry (validation aid) |

### `gamepad_unfocused_input` (hotseat)

When a window loses focus the client normally clears **all** input state every
frame, which kills gamepad input in the background. For local two-player
hotseat — two clients on one machine, but only one window can hold input focus —
enabling this setting keeps gamepad state alive while a window is unfocused.
Keyboard and mouse are unaffected (the OS only delivers them to the focused
window anyway). The companion **luanti-hotseat** orchestrator injects
`gamepad_unfocused_input = true` into each client via `--config`; see that
repo's README and the solution guide.

## Build

```sh
git checkout gamepad-menu-nav
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
# runnable binary: bin/luanti   (RUN_IN_PLACE layout — not build/bin)
```

Defaults used for validation: `BUILD_CLIENT=TRUE`, `BUILD_UNITTESTS=TRUE`,
`BUILD_SERVER=FALSE`. The unified `luanti` binary still runs `--server`.

## Test / verify

```sh
./bin/luanti --run-unittests                  # full unit suite (358 tests)
./bin/luanti --run-tests "[focusnavigator]"   # navigator fixtures (17 cases)
```

The navigator's matching, stepping, and gating logic is unit-tested against
real-layout fixtures transcribed from the stock main menu. The GUI-effectful
parts (moving focus, delivering activation) are validated in-game, optionally
driven by the **padpuppet** virtual-gamepad harness (a uinput controller that
SDL recognises as a standard pad).

## Upstream

The branch is kept PR-shaped for
[luanti-org/luanti#4153](https://github.com/luanti-org/luanti/issues/4153):
small additive commits, one reviewable seam (`FocusNavigator`), and no
per-menu hardcoding — custom menus work through generic widget geometry.