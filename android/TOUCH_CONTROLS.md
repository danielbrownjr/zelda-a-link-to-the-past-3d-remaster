# Touch controls

Open **Settings → Touch controls** from the launcher, or **Menu → Touch controls**
during an Android session. System Back also opens the session menu. Choose
**Visible → Apply** to restore the saved mode without a controller. The Android
Menu button is independent of the artwork. A graphics check has no game controls.

Ordinary builds allow editing and saving. Gameplay touch remains off.
The app compiles the configuration interface, but leaves `POCKET_TOUCH_GAMEPLAY`
at zero. No saved setting, intent, controller event or preview can open that gate.
The original SDL listener handles game touches. The disposable host
[session test](../tests/README.md#android-touch-settings-and-recovery) exercises admission.

## Editing

Start with Visible, Royal Relic at 82%, a right-handed phone grip and D-pad.
Pick a theme in Style. Opacity can be adjusted globally and separately for
movement, Start/Select, face buttons including QD, and shoulders. Each setting is 20–100%.
The product has a 20% floor. The letter regions on opaque keys retain at least
90% opacity. High contrast temporarily uses fully opaque Clear Ink with
immediate state changes. Reduced motion skips interpolation in other themes too.

In Layout choose phone or tablet, handedness and movement style. The preview
shows the production artwork in every mode. Outlines show the actual target
rectangles. Drag or use the named controls to select, nudge and resize an
individual key or group. Each of the four grips remembers its own sizes and
positions. Undo tracks up to 32 changes. Reset changes the draft. Cancel
discards it. Apply validates the draft and commits once. Invisible requires a
separate review of active targets and the recovery path. Editing never sends
game actions. To recover from missing art choose another theme or Disabled.

## Quick Draw

Choose **Mode → Quick Draw** to set the interaction style. In **Layout**, use
**Choose Quick Draw** or tap the QD key in the preview. Drag it or use the
1 dp arrows and Size slider. QD shares the face-button opacity and group edits.
Gesture is the default. Apply saves the style and all four layout profiles.

When gameplay touch is enabled for integration tests, use the following controls.

- **Gesture** — Tap QD to swap recent items. Hold for 250 ms to open the
  wheel. Slide the same finger toward an item and release to equip it. Return
  to the starting point before lifting to cancel. To change pages, release
  on a page arrow, then tap an item.
- **Tap selection** — Tap QD once to open the wheel, then tap an item to
  equip it. Tap the center to cancel, the arrows to change pages or Swap
  to switch to the previous item.

The movement thumb remains independent. Invisible mode hides the ordinary
controls. Its item wheel appears only while open. Disabled ignores virtual QD.

## Storage and failure handling

`TouchStore` runs on workers in both processes. Under a local mutex and an
exclusive lock on `filesDir/touch-controls.lock`, it rereads the last committed
revision. Conflicting drafts require reopening. Only Apply can publish
`filesDir/touch-controls-v1.bin`. No adventure, QA, save or replay paths are used.
The 389-byte big-endian v2 record contains the PTHC magic, schema, 64-bit
revision, mode, theme, overall opacity, preset, seven packed flags, four group
opacities, four profiles of ten scale bytes and pairs of float anchors, and
CRC32. The new flag (0x40) enables Tap selection. Each profile ends with QD.
Reading a 353-byte v1 record supplies Gesture and automatic QD placement
at the profile's default scale. It preserves all nine existing entries in
each profile and makes no writes to the record. The first successful Apply
increments the revision and writes v2 under the original filename. It keeps
the exact v1 bytes in the previous record until the next normal update.

A pair of −1 values selects automatic placement. Other anchors are
fractions of usable travel after insets and target extent. Owners, feedback,
devices and automatic hiding never persist.

Preserve the last valid record in a sibling `.previous` file. Force and
validate each staged file before replacing it with a same-directory atomic
move. Unsupported replacement fails the save. Bad or newer data disables
admission and offers explicit restoration. Restore and Apply preserve the
original in a unique sibling archive before publishing a fresh revision.
Cancel leaves the saved data intact. This protocol does not claim durability
through power failure on every filesystem.

## Session contract

The Java solver measures the surface, system gestures, cutouts, overlays and
reserved HUD regions. It validates every changed profile, a 48 dp minimum on
both axes, and at least 2 dp separation. On a later display change an invalid
custom fit can use a validated preset of the same hand without changing the
stored anchors. If that fails, gameplay touch stays off. The Android Menu
and launcher remain available.

A new surface or settings snapshot fences the old generation. The game
thread consumes a bounded value copy before enabling a fresh contact stream.
The native router and final presenter share ten rectangles and the modal
wheel placement. Visible needs a successful presentation. Invisible admits
the same contacts without drawing ordinary buttons. Disabled stops admission,
feedback and rendering. Resource failure retires virtual ownership.
Physical holds remain under the existing input and
lifecycle rules.

Optional hiding watches opened, nonvirtual SDL controllers by instance ID.
Attachment is silent. A new button edge or axis crossing 16,000 starts a
300 ms grace interval. Axes rearm below 12,000. Active touch owners defer
hiding. The next valid contact reveals and acts in one gesture. Losing the
last pad or suspending clears automatic hiding. It never overrides a saved
mode. Haptics default off. An accepted action sampled by the game can issue
one generation-bound tick. Android checks focus, hardware, system preference
and a 50 ms minimum interval. No vibration permission is added.

## Wheel geometry

The solver places QD on the action side by default. Every valid QD target
leaves 25 dp to the safe edges for a one-finger slide. The solver fits a
three-by-three grid and an inward fourth column for page and swap controls.
It considers 48, 54 and 60 dp cells according to the display and preset.
It prefers the nearest center, breaking ties in favor of larger cells. The
center must be within 64 dp of QD, with at least 2 dp between the entire QD
target and the page column. The wheel can temporarily cover ordinary actions
and the central play field. It clears movement, Menu, HUD, notice and other
measured exclusions.

The configuration handoff appends the tap-selection flag and four wheel
values to the target data. Center X, center Y and cell pitch are surface
pixels. The fourth value is the direction of the page column from the center,
−1 for a right-hand layout and +1 for left. Its center is two pitches away.
The editor rejects impossible fits. The same validated fallback applies
after surface or inset changes.

## Integrated sessions

The QD key resolves the active adventure's Quick Draw setting. Off, a
conflicting physical binding, replay or an ineligible player state leaves
it unavailable. It cannot activate an action mapped to that binding.
An ordinary physical action interrupts a touch choice. A physical QD
press wins either event order. No second wheel opens. An existing movement
contact continues to work. The physical direction takes priority when held.

A 24 dp slide acquires a sector. Selection stays through six degrees beyond
its edge. Return within about 14.65 dp of the starting thumb or displayed
center to cancel. When safe areas displace the wheel, direct hits near
a label center override a displaced bearing. Watch the highlight before
lifting. An empty tile, canceled contact or retired input generation cannot
commit a choice. The only equipment write is the existing recorded step.
Use Y separately to activate an equipped item.

Start opens inventory. Use directions to choose an item and Start to close.
X and contextual Select follow the existing map and pause rules. Use A to
confirm and the displayed choices to continue or go back. In native
Settings, use the side buttons to move, Confirm or go Back. A binding
prompt offers Cancel and cannot manufacture a physical key. The session
Menu and system Back remain available during navigation.

On a Linux development host with the project's desktop dependencies,
a JDK and Mesa offscreen support, run the integrated ROM-free probes from
the root with the following command.

    make test-touch-quick test-touch-wheel test-settings-navigation test-touch-menus

These targets build temporary executables and use synthetic profiles. To
save wheel readbacks, set TOUCH_WHEEL_OUTPUT to an existing empty absolute
directory. TOUCH_NAV_CAPTURES selects a directory for menu fixtures.
