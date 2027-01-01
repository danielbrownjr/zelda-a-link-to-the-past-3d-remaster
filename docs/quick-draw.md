# Quick Draw • alpha.5.1

Update in place over the matching debug-signed alpha.5 APK. Keep the existing installation if Android rejects the update. Continue with the existing profile. [Storage and import](android-standalone.md), [game settings and saves](android-v15.md) and [diagnostics](../android/qualification/README.md) retain their existing roles.

## Controls

Open **L3 + R3 → Game settings & saves → Controls → Quick Draw**. Android Back also opens the session menu. On desktop use Esc to enter settings. Cycle with Left and Right.

- **RT** (SDL R2) is the initial choice. **LT**, **RB**, **LB** and **Off** are available. These are logical SDL controls. Device legends may differ.
- **Busy** means a binding takes priority. Choose a different free shoulder or deliberately reassign the existing control first. Both bumpers normally belong to the original L/R commands. Existing gameplay bindings, save/load/reset shortcuts and either part of a configured chord take priority.
- Tap and release in less than **250 ms** to alternate between your two most recent valid Y-slot choices. Equip two items normally to establish history. One item alone is insufficient.
- Hold for **250 ms** or more. The starting direction comes from both axes of that controller's right stick, even if already deflected. Aim at a label. If either axis is unavailable, move both axes, recenter, then aim again. Release the shoulder while the item is highlighted to equip it. Return the stick to center first to cancel. The normal item-use command is still required.
- Use **D-pad Left / Right** while the wheel is open to wrap through pages. Return the stick to center after paging before aiming again. There are eight clockwise positions from north per page, up to three pages. The center shows the page or release hint and identifies the bottle number for a highlighted bottle.
- The world keeps running. The left stick remains available. Right-stick movement outside the gesture has no effect on Quick Draw. During the wheel only, the owner's two horizontal D-pad buttons belong to paging, including their matching releases. Other button presses cancel the selection and retain their ordinary actions.

## Boundaries

Selection is available during ordinary on-foot player control in dungeons and overworlds. Busy item actions, held non-directional inputs, special games, blocked menus, bunny form, transitions and other modules reject it. It never opens automatically. Releasing on a gap or an item that is no longer available does nothing. Owning a bow is distinct from having arrows. Bombs follow the ordinary inventory count. Bottles are distinct even when their contents match.

Finish a gesture on the controller that started it. A competing press, substantial right-stick motion on another controller, device change, pause, session or native menu, focus or surface interruption, save, load or reset cancels selection. Release the shoulder fully after an interruption before starting a new gesture. A held trigger cannot retrigger a canceled action. The normal L3 + R3 chord still belongs to the Android session menu.

## Implementation and verification

The additive integer setting **quick_draw** in the existing settings file uses 0 through 4 in the order RT, LT, RB, LB, Off. History is local to live play and is cleared by file selection, replay, reset or snapshot load. The cursor in an open inventory does not update it. If the HUD switches away from depleted bombs, the last distinct, still-valid choice remains available for a tap. No history enters a save or snapshot.

SDL event times and the game loop's unsigned millisecond counter determine the live gesture. Trigger press begins at 16000 and releases below 12000. Stick magnitude engages at 16384 and clears below 10000. A sector extends six degrees past its usual 22.5-degree edge while selected. No draw is needed to release ownership. Four pending decisions fit in one logical step. Overflow cancels the batch. Eight simultaneous captured button presses are tracked, with no unbounded queue.

On a live step the HUD resolves the selection through the existing inventory model. It updates the Y slot, bottle index when needed, two icon rows and refresh flag. The existing byte-patch recorder stores the exact changes before simulation. Replay reads the recorded bytes without sampling a gesture, mapping, clock or display. No new recorder opcode, save format, GPU object or global pause is introduced.

From the repository root with the existing Linux SDL2 and Mesa test dependencies, run `make test-rom-free`, `make test-quick-routing` (JDK 17), `sh android/tests/run-gamepad.sh` and `sh android/tests/run-session-lifecycle.sh`. The new fixture in [quick-draw.inc](../tests/quick-draw.inc) uses synthetic world data, the production SDL input handler, HUD and recorder, and framebuffer readback under GL and GLES. The fixture substitutes the physical SDL pad queries with controlled per-device values. [The Android routing test](../android/tests/quick-routing.c) compiles the production event and pre-step paths on Linux and uses a frame stand-in to run QuickDraw_Step without game data. The runner creates temporary profiles. Hardware trigger behavior, real gameplay, legibility and physical lifecycle transitions require operator testing.
