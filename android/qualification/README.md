# Pocket Hyrule gameplay diagnostics

[Quick Draw](../../docs/quick-draw.md) keeps the [standalone installation and save layout](../../docs/android-standalone.md).
Update the matching debug-signed alpha.6 (code 14) in place with alpha.7 (code 15).
[Touch controls](../TOUCH_CONTROLS.md) start Visible with automatic hiding enabled on fresh profiles.
The [character sprite importer](../../docs/android-character-sprites.md) uses a shared library and a per-save selection.
Stop on a signature mismatch and keep the existing app and data. Continue uses the existing vanilla profile.
The alpha.3 Android gameplay defaults remain in effect. They exchange A with B and X with Y relative to alpha.2.
Explicit gamepad maps, keyboard controls, desktop defaults, launcher confirm and back,
and the separate graphics check retain their existing mappings.

## On the handheld

1. Open **Continue** and use your current file. Press **L3 + R3** together or use Android Back.
2. Choose **Diagnostics**. Use the D-pad and the launcher's logical confirm and back buttons.
   **Overlay** cycles Hidden → Full → Timestamp only → Hidden. **Full detail** switches
   between Compact and Expanded. **Start recording** and **Stop recording** are independent.
   Each gameplay session starts hidden with compact detail selected and recording off.
3. Choose **Back**, then **Resume**. The bottom-right overlay accepts no input.
   The expanded strip shows up to 32 recent intervals from the current window, newest on the right.
   The line marks 16.67 ms. Gold means at least two nominal frame budgets. Bars saturate at
   50 ms. The numeric maximum retains the full value. Full updates about once per second.
4. Play normally. Note the scene, time and symptom if anything looks or sounds wrong.
   Save in the game before choosing **Return to launcher**. Leaving recording on through
   a normal return captures shutdown. To finish early choose **Stop recording**.
5. Open **Settings → Export latest recording** and choose a local destination.
   Android's system picker can also offer cloud providers. Only choose one if you intend
   to send the file there. Export the run before starting another recording.

## Identifying an export

The picker proposes a name such as
`PocketHyrule-alpha.6-20270101T182214Z-a02bcbe87f1418cb-diagnostics.jsonl`.
It uses the recording's version, UTC start time to the second and a random tag generated once
per file. This distinguishes starts within one second. The writer samples the device wall clock
when it starts. Clock errors affect that label. Later clock, time zone or language changes
leave the proposed name unchanged. For older files without that time, `exported-` marks
the UTC time of the export request. A missing tag uses the first 16 hex digits of the
SHA-256 of the complete exported rows. Historical bytes stay unchanged.

The launcher holds one bounded copy of those rows while the picker is open. Each export
uses a fresh [Create document](https://developer.android.com/training/data-storage/shared/documents-files#create-file)
request. Android can append a number before the extension for duplicate names. Cancel to
leave the private recording untouched. If the app process ends, start a new export.

## Matching a screenshot to an export

**Timestamp only** displays one small recording clock at the bottom right. Without an
active recording it stays blank. Starting a file uses the exact integer in its
`recording_start.t_ms` row. Stopping, reaching the limit or reporting a failure hides
the clock. The next file gets its own origin. Hidden removes the entire overlay.
Changing presentation while recording leaves the worker timer, queues and file alone.

The Android view samples the native session clock on each UI draw over either
renderer. Both it and the export use elapsed CLOCK_MONOTONIC nanoseconds since
native game entry, floored to milliseconds **before** subtracting the exported
recording start. Hours grow past 99. Add the displayed milliseconds to the
recording start to recover the session timestamp. For example, 01:02:03.004 plus
12,345 ms gives 3,735,349 ms. This falls in a window ending at 3,735,359 ms
with duration 20 ms. Allow for integer timestamp rounding at window edges.

Menus, ordinary pauses, awake background time and stalls count. Deep sleep does
not. A paused Activity stops drawing. Resume and graphics context changes retain
the file origin. On a stalled UI the last visible value remains until the next draw.
The clock samples CPU-side UI draw time. Game frames, swap, compositing and scanout
can differ. Gaps between gameplay windows can legitimately contain no frame samples.
Java lifecycle markers retain their existing uptime conversion. Use the native
timeline and the same file's recording start for correlation.

## What is timed

- The SDL loop increments one logical step for each measured ZeldaRunFrame iteration.
  The normal limiter uses 17, 17, 16 ms delays per three steps and can omit draws if late.
  Turbo and replay fast-forward can also omit draws. Leave these off for qualification.
  The engine requests swap interval 1 when VSync is selected or the manual delay is disabled.
  The default enables VSync and manual delay. No refresh or simulation policy is changed.
- The reference budget is one sixtieth of a second. A faster panel does not imply a faster
  simulation. Display mode and app-reported refresh come from [Display.Mode](https://developer.android.com/reference/android/view/Display.Mode)
  and [Display](https://developer.android.com/reference/android/view/Display). These values and SDL's
  cached EGL swap interval do not measure scanout. Unavailable swap policy is -1.
- CLOCK_MONOTONIC timestamps measure elapsed time on the calling thread, including scheduling,
  driver waits and other blocking. Simulation starts after taking the audio lock and includes the
  logical update, drama, sound and rumble work through unlock. CPU submission runs from the
  draw call through software PPU and GL submission up to SDL_GL_SwapWindow. Swap measures
  that call only. The separate asynchronous GPU samples cover selected submissions.
  They cannot assign a GPU duration to an arbitrary presentation gap.
- A presentation is an observed return from SDL_GL_SwapWindow. SDL2 exposes no visibility
  confirmation through this void call. A measured step without such a return counts as skipped.
  A requested draw that never reaches swap also emits draw_without_swap. Intervals run between
  consecutive returns. The first swap in a continuous segment only seeds the interval clock.
- Active windows close at the first step reaching five seconds or 1,024 intervals. The previous
  swap carries across normal rollover. A boundary seals a partial window and invalidates
  any in-flight step and its swap baseline. Live snapshots overlap and are never recorded.
  Rates use counts divided by observed duration. A segment starts with its first measured step
  and ends at its last measured completion. Very short windows give noisy rates.
- The conservative gameplay filter accepts modules 7, 9 and 11 with submodule zero before
  and after the update. It excludes other submodules and file, load, interface and special
  states. Some ordinary play during effects can therefore be excluded. This classification
  cannot identify every internal synchronous load. Snapshot commands, pauses, settings,
  focus loss, suspension and context recovery delimit windows. Activity and surface boundaries
  also seal from the Java worker, including when SDL event handling is blocked.
- Percentiles use nearest rank. Over-budget intervals exceed 1/60 s. Long intervals are
  at least 2/60 s. Counts compare integer nanoseconds before rounding. A 17 ms interval
  can count as over budget under normal pacing. Inspect long intervals and the distribution
  before inferring a defect.

## Private recording format

UTF-8 JSON Lines v1. Each row has `v`, `kind` and `t_ms` in monotonic milliseconds from
native game entry. Deep sleep is excluded. Java events use Android uptime relative to that
origin. Rows from the worker and the game can arrive out of timestamp order.

| Kind | Fields and interpretation |
|---|---|
| recording_start | model, android, sdk, version_name, version_code, build, optional display. t_ms is the overlay origin. Optional start_utc_ms (Unix epoch milliseconds) and recording_id (16 hex digits) label the file only. |
| display | display with width, height, mode_hz, refresh_hz. These describe the display and can differ from the render surface. |
| gpu | gpu with vendor, renderer, gles, float, indexed, targets, buffers, texture, swap_interval, manual_limit and audio state. Changes emit new rows. |
| event | name from a fixed allowlist. session_start at zero records only the time origin. play, loading, transition, interface, paused, settings and suspended indicate phases. Other codes mark surface, focus, activity, input release, audio, menu, renderer path, errors, recovery and shutdown. |
| event · presentation_gap | start_ms, t_ms, duration_ms, complete, phase, optional start_phase, render_ms and swap_ms. A pending observation and its completion describe one gap. |
| event · gpu_timing | supported, samples, discarded, optional pending, first_ms, last_ms, mean_ms and max_ms. With no valid samples, treat durations as unavailable. |
| event · room decision | floor_reuse, pot_reuse or floor_refused_NN, with t_ms and no duration. See the codes below. |
| window | duration_ms, steps, presented, skipped, intervals, over_budget, long_frames, steps_per_sec, presented_per_sec, mean_ms, p50_ms, p95_ms, p99_ms, max_ms, sim_ms, render_ms and swap_ms. Timing fields are rounded to 0.001 ms. No intervals means no interval statistics. CPU submission and swap means use presentations. Simulation means use steps. |
| dropped | count of events and windows omitted since the previous poll. Native storage holds eight queued windows plus the live window and 64 events. |
| recording_end | reason stopped, interrupted or limit. A missing end marker indicates an incomplete capture. |

Ordinary suspension does not mean context loss. context_adopted identifies a different current
SDL handle, context_readopted the same handle, context_created a new renderer context and
context_recovery_failed unsuccessful recovery. Handle reuse alone cannot prove driver behavior.
flat_path may be intentional. Use errors and observed behavior to interpret it.

The worker writes completed rows in `files/diagnostics/recording-0.jsonl`, rotating older
captures to slots 1 and 2. Each file stops at 4 MiB including its last row, for 12 MiB
of retained data. Sync occurs at start, at intervals of about ten seconds of new recorded
data, on activity pause and on finish. Shutdown waits at most 400 ms for the diagnostics worker.
Abrupt process death can lose the last window or tail. Export omits an incomplete trailing line.
No raw input, game file, save, device identifier, user path or per-frame history is written.
The app has no network permission. Export failure can leave an incomplete destination copy.
A private recording remains available for retry.

## Offline summary and verification

With Python 3.10+ run `python3 android/qualification/summarize.py FILE.jsonl`.
It reads one local file up to 4 MiB, prints totals and coverage warnings, and writes nothing.
It weights rates by measured duration, interval means by interval count, simulation means by
steps, and submission and swap means by presentations. The worst per-window P95 and P99
are not whole-session percentiles. Individual intervals are deliberately omitted from storage.

Run these from the repository root on Linux with the [desktop dependencies](../../tests/README.md),
GNU ld, a C17 compiler with UBSan, JDK 17, Python 3.10+ and the existing
[Android build environment](../../docs/android-bootstrap.md) with Python 3.13 and SDL prepared.
The probes use temporary synthetic data and build products. Measure overhead on a quiet host.
For a local continuity check use the existing private Android user home and the archived
alpha.6 APK (code 14) as the final argument. The verifier checks its exact SHA-256
and requires both signatures to match the pinned update certificate. The candidate must identify
as alpha.7 (code 15). Confirm the actual upgrade and save continuity separately on the device.

```sh
sh android/tests/run-qualification.sh
sh android/tests/run-diagnostic-bridge.sh
sh android/tests/run-character-sprites.sh
sh android/tests/run-gamepad.sh
sh android/tests/run-session-lifecycle.sh
python3 android/tests/test-summary.py -v
make -j2 test-terrain test-rom-free test-quick-routing test-room-updates test-room-wall test-classic-bg2
python3 android/tests/run-lab-persistence.py
test -z "$(git status --porcelain)"
export QUALIFICATION_COMMIT="$(git rev-parse HEAD)"
cd android
./gradlew --no-daemon --max-workers=2 -PqualificationBuild="$QUALIFICATION_COMMIT" :app:testDebugUnitTest :app:assembleDebug
./verify-apk.sh --touch on app/build/outputs/apk/debug/app-debug.apk /path/to/reference-alpha.6.apk
```

For gate verification, rebuild locally with `-PpocketTouchGameplay=0` and
check that APK with `--touch off`. Check both builds against the opposite
flag and expect a touch gate rejection. The package verifier checks the
editor resource and both native SettingsNavigation entry points. Keep
verification builds out of distribution. A fallback update would need
separate authorization, the original signer and a higher version code.
Preserve the saved profiles even when gameplay touch is gated off.

The Robolectric timestamp test writes a synthetic PNG and JSONL export to
`android/app/build/timestamp-fixture/`. It uses a controlled session clock and
an Android Canvas over a solid field. The Linux clock test separately verifies
the shared native origin and millisecond conversion.

A local build without the project property reports `local`. The verifier checks the embedded
revision when QUALIFICATION_COMMIT is set. A host test cannot establish handheld performance.

## Interpreting an alpha.5.4 capture

A presentation gap starts at the preceding swap return. Gaps at least 100 ms
are reported on completion. A poll can also observe an ongoing gap after one
second. Match that provisional row by start_ms and count the completion once.
The additional v1 start_phase is frozen at the preceding swap. The existing
phase still describes the latest intervening boundary or play. A gap that
starts in play and ends on a transition contributes to both the play-origin
count and the boundary breakdown. Those totals overlap. A missing start_phase
in an older export means unknown. The recording origin and timestamp overlay
are unchanged.

At most six queries are outstanding. Sampling once every four draws can miss
an activation entirely. Reconstruction can reset the cadence before any
sample completes. The pending field counts queued queries at the poll,
including unavailable results. A missing result, even with no pending queries
or discards, says nothing about GPU cost. Do not align an aggregate maximum
with an individual frame.

Use Timestamp only with recording enabled and note the displayed times just
before and after several distinct flying tiles rise in the same room. Compare
that span to the native room decisions, work events and gaps. Avoid entering
a menu mid-activation. A floor_reuse event means the map texture path kept
the mesh and vertex buffer. A pot_reuse event means partial vertex patches.
Neither is a measured reconstruction. Refusal means the edit did not qualify
and leaves the existing rebuild path in charge. A room entry can itself refuse
an update. Look for the activation interval, and check for dropped events.
Absence of a decision is inconclusive.

| Refusal suffix | Meaning |
| --- | --- |
| 01 | Layout, origin or scene type changed, including initial setup |
| 21 | Room or build metadata changed |
| 22 | More than 64 changed cells or a nonzero new attribute |
| 23–27 | Existing pot checks, including incomplete removal, no change, mixed edits and unsupported geometry |
| 28 | A local geometry decision read the edited cell |
| 29 | Blank, sky or reserved pattern word on either side |
| 30 | Painted pit view |
| 31 | Nonzero previous attribute outside the pot path |
| 32 | Missing dependency record or incompatible sampled artwork |

The summary script accepts older v1 recordings. Its room and gap counts refer
only to recorded observations. Inspect the raw JSONL around the operator's
timestamp before attributing a stall.

## Android resume and room uploads in alpha.5.6

The first usable frame after a suspension, focus interruption or context
recovery starts with a fresh draw deadline. The first swap requests the
configured interval again, even if SDL retained its GL context. A recorded
`resume_policy_ok` or `resume_policy_failed` describes SDL's return status.
Neither the cached interval nor a successful request measures scanout.
Check for context events separately. Keep the original recording clock when
comparing windows on either side of the interruption.

This includes loss of focus or backgrounding before the first active frame, even if
both events arrive together. The deadline waits for a usable drawable and a valid
current context. This addresses initial skip debt. Sustained slowdown after returning
with the default policy still needs handheld measurements.

A `room_patch` event follows a full CPU rebuild when only a bounded span of
the resident vertex buffer needed replacement. Count the mesh cost. A
`floor_refused_22` can therefore precede a patch. This differs from
`floor_reuse` and `pot_reuse`, which avoid construction. A pot removal
still invalidates the previous floor dependency record. A later edit can
require a full rebuild. These optional v1 events use the existing queue.

The earlier bridge upload reduction applied to the doorway-free fixture. A patch
requires a single eligible room with no open doorway, a fully resident previous mesh
of at most 32 MiB, matching rebuilt size and a nonempty changed span no larger than
half the mesh. Ineligible bridge edits take the full reconstruction and upload path.
A `floor_refused_22` without a recorded `room_patch` provides no evidence of a partial
upload. Check the event window and any dropped records before drawing conclusions.
