# Native presentation fixtures

These are test-only inputs and host readbacks for HYRULE-TOUCH-01B. No emulator or device was used. Run `python3 tests/touch-presentation.py <host-probe> --output <new-directory>` from the repository root once the presentation probe is built. The runner uses offscreen SDL, software Mesa GL and GLES 3.0, Python 3 with the standard library and an isolated scratch directory for each run. It leaves the source and user saves untouched. Without an output directory it runs the same assertions at 480 × 225 and discards the images.

## Original scene inputs

Alder Ford (`field.png`) and Ember Vault (`vault.png`) are the unadorned 480 × 270 RGB backgrounds drawn for this project's HYRULE-TOUCH-01-PLAN using the original seeded procedural drawing source `scenes/worlds.py` (SHA-256 `3d7a68e9752fefbab40140dacbd190c47b7db3bcc524ffef08adf26a67641da3`). No game data, third-party sprites, overlay artwork or UI is present in either input. The test includes the two PNGs directly to avoid a runtime art or Python package dependency. The project owner's distribution decision remains separate.

| Input | SHA-256 |
|---|---|
| field.png | 858fdb62ae3c04c53646b8b2638a9759894f1b8939bdb50392b33efca8d892ab |
| vault.png | 6a576ef49194b8302d467f7dd6cbdb652f95fb60edc1ef13ea7b0af4cf86eb84 |

## Reading the evidence

The 40 output PNGs are lossless 1440 × 675 RGB readbacks of the GLES drawable immediately before SDL swap. Each one passes through the production OpenGL presenter. The host uses the opt-in test configuration and the real native contact router. The test does not composite controls onto an image after presentation. The original Classic scene is cropped to the 800 × 375 layout aspect. The HD-2D fixture encodes the vault as indexed 4 bpp tiles and uses the actual indoor terrain, camera and lights at a fixed visual tick. These are synthetic host scenes. They establish no device, in-game ergonomics or sustained performance result.

- `classic-field` and `hd-vault` label the two presentation paths. `royal`, `woodland`, `moonlit` and `clear` select the four libraries.
- `idle` is the neutral D-pad. `pressed` and `stick` each use two real routed contacts holding up-right and B. Normal opacity is 88%. `reduced` uses 34%.
- `wheel` demonstrates the future wheel art with a synthetic selection. No item is chosen or used. The probe checks all eight slots on the existing physical wheel and a stock text notice in both presenters. It compares every changed pixel against the unobstructed frame. The synthetic layout separates Select and Start to leave the lower centre clear.
- `disabled` and `invisible` are the same scene with all virtual input off and with held virtual contacts hidden respectively. Compare the two file digests in `SHA256SUMS`. The probe also compares both rendered buffers and verifies the saved preview bytes across pressed and idle frames.
- From the capture directory run `sha256sum -c SHA256SUMS` to verify all 40 images.
