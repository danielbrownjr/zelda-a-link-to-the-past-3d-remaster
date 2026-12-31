# Pocket Hyrule on the v1.5 engine

This integration combines the alpha.3 candidate with upstream v1.5 at
`f4be819d44519fbc9d2132a2f7e7e0bb223bcfbd`. The Android application still uses
the [standalone launcher and vanilla adventure](android-standalone.md) and
[opt-in diagnostics](../android/qualification/README.md). Install the private
alpha.4.1 debug build over the matching alpha.4 package. Keep the installed application
and its data if Android reports a conflict.

## Input ownership

- Launcher and graphics check controls are unchanged. Android Back or overlapping
  L3 and R3 on one controller opens the session menu. Use **Resume**, **Diagnostics**,
  **Game settings & saves** or **Return to launcher**. Save progress before leaving.
- A lone stick click reaches SDL on release. This prevents either half of the
  chord from running a quick command. Use taps for stick bindings. A held stick
  click cannot act as a continuous modifier. Single L3 opens the native menu
  when unassigned. A custom action takes priority. Keyboard Esc can open the
  same native menu. The session menu works even with a custom L3 action.
- In the native pages, use the D-pad to select and adjust, logical A to enter
  or confirm, and B or L3 to back out. L3 cancels button capture. Logical
  button labels can differ from the device legends. Confirm on a numeric
  setting can reset its value. Gameplay mappings and quick actions do not
  control menu navigation. The alpha.3 gameplay A/B and X/Y defaults and
  explicit mappings survive the update.
- The Android dialog posts a request. The SDL thread handles it once focused
  with a current surface. Wait for a bright game frame after a fade. Opening
  an existing settings page through the dialog preserves that page. The game
  loop pauses simulation and audio for native settings. Focus loss clears
  held inputs and pending confirmation. Android owns fullscreen and resizing.

Two single-player limitations remain. If a mapped **Pause** command is active,
a pending native settings request opens after you unpause (H04B-AR-02).
A different controller's stick click can discard a pending tap on the first
controller (H04B-AR-03). Use one controller for the session menu.

## View and seasonal gameplay

On live steps, the session's HD-2D switch gates winter ice, bare trees and
shortened crossing fades. Original 2D keeps shallow water, apple and bee
drops and normal fades. The seamless forest fallback is independent of the
view. Replays use recorded decisions, including any recorded by alpha.4.

The switch does not report what the last frame showed. Automatic setup
fallback clears it for subsequent live steps. Context replacement preserves
it. An unavailable renderer can still show 2D with the switch on, for example
after re-enabling HD-2D during a latched setup failure. Leave the switch off
if recovery fails. A snapshot restores the recorded state before the next
live step applies current preferences.

## Comparing the camera

Record your initial values. Missing preferences start at 55° pitch (40–55),
wall height 8 (1–16 represents 45–60°), wall angle offset 0 (−3 to +4 in 5%
steps) and straight camera 2 (0–4, lens factor 1 + 0.5 times the setting).
The preference file keeps absolute angles. Compare the same location at 41°
and 55° with all other controls held fixed. The host projection fixture also
checks a separate 41° / 45° / 1× combination. Restore the original values.
A different sight line can hide a defect.

## Save and load

The shared assets remain in `files/engine`. SRAM lives in
`files/adventures/vanilla/saves/sram.dat`. The ten preview positions map to
`save0.sav` through `save9.sav` in that same directory. Test in an unused
position. An occupied position requires a second confirmation to overwrite
from the menu. A load replaces current progress in memory. Save first.

An optional matching P6 image is captured after the snapshot commits. A
missing, rejected or interrupted picture does not invalidate a snapshot.
Snapshots have a 64 MiB read limit each. The ten pictures together are
bounded at 13,824,320 bytes plus filesystem overhead and temporary staging.
There is no automatic pruning of save slots. Older snapshots without pictures
and the existing replay format remain readable. Older replays keep the old
transition policy. New recordings carry the simulation choices for solid
neighbors, fast crossings and winter ice.

## Host checks

Use the prerequisites and commands in the [diagnostic verification guide](../android/qualification/README.md#offline-summary-and-verification).
The Linux session probe links the Android lifecycle code to fake SDL window
and context state in a temporary executable. It checks focus, deferred work,
reset adoption and recovery failure. The desktop synthetic runner covers
forest crossings, replay, slots, GL/GLES rooms, preview capture and context
reconstruction. Physical Lost Woods traversal, GLES reveal thresholds,
audio, surface loss and in-place upgrade still need operator observation.
