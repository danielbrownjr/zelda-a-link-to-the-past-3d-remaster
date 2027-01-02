# Touch controls

Open **Settings → Touch controls** from the launcher, or **Menu → Touch controls**
during an Android session. System Back also opens the session menu. Choose
**Visible → Apply** to restore the saved mode without a controller. The Android
Menu button is independent of the artwork. A graphics check has no game controls.

Ordinary builds allow editing and saving. Gameplay touch remains off.
The app compiles the configuration interface, but leaves `POCKET_TOUCH_GAMEPLAY`
at zero. No saved setting, intent, controller event or preview can open that gate.
The original SDL listener handles game touches. Only the disposable host
[session test](../tests/README.md#android-touch-settings-and-recovery) exercises admission.

## Editing

Start with Visible, Royal Relic at 82%, a right-handed phone grip and D-pad.
Pick a theme in Style. Opacity can be adjusted globally and separately for
movement, Start/Select, face and shoulder controls. Each setting is 20–100%.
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

## Storage and failure handling

`TouchStore` runs on workers in both processes. Under a local mutex and an
exclusive lock on `filesDir/touch-controls.lock`, it rereads the last committed
revision. Conflicting drafts require reopening. Only Apply can publish
`filesDir/touch-controls-v1.bin`. No adventure, QA, save or replay paths are used.
The 353-byte big-endian v1 record contains the PTHC magic, schema, 64-bit
revision, mode, theme, overall opacity, preset, six packed flags, four group
opacities, four profiles of nine scale bytes and pairs of float anchors, and
CRC32. A pair of −1 values selects automatic placement. Other anchors are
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
The native router and final presenter use the same nine rectangles. Visible
needs a successful presentation. Invisible admits the same contacts without
drawing. Disabled stops admission, feedback and rendering. Resource failure
retires virtual ownership. Physical holds remain under the existing input and
lifecycle rules.

Optional hiding watches opened, nonvirtual SDL controllers by instance ID.
Attachment is silent. A new button edge or axis crossing 16,000 starts a
300 ms grace interval. Axes rearm below 12,000. Active touch owners defer
hiding. The next valid contact reveals and acts in one gesture. Losing the
last pad or suspending clears automatic hiding. It never overrides a saved
mode. Haptics default off. An accepted action sampled by the game can issue
one generation-bound tick. Android checks focus, hardware, system preference
and a 50 ms minimum interval. No vibration permission is added.

Touch item selection and gameplay menu navigation remain separate work.
Keep the existing physical wheel and its cancellation rules intact.
