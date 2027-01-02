# Standard controller atlas

The four [master sets](masters) share one fixed tile map. All lettering is vector geometry. The game consumes only the four [PNG pages](../app/src/main/assets/touch) and [C lookup table](atlas.h). It selects one page at a time. Royal Relic is the provisional first choice. No user setting is enabled here.

| Index | Page | Distinguishing details |
|---|---|---|
| 0 | royal | Brass shields, enamel key colors, crown tips and compass points |
| 1 | woodland | Asymmetric leaves, grain lines, carved rails and seed cap |
| 2 | moonlit | Silver star edges, indigo fields, amethyst facets and crescent cap |
| 3 | clear | Flat dark surfaces, white rims, high-contrast letters and a triangular direction mark |

## Rebuild

Run from the repository root. The release inputs are the files under [masters/](masters) and the geometry table in [prepare.py](prepare.py). Use Python 3.13 with Pillow 11.0.0 and resvg-py 0.2.6, matching the launcher artwork tools. The read-only CI check requires only Python and Pillow.

```sh
python3 android/touch-art/prepare.py --verify
python3 android/touch-art/prepare.py --check
python3 android/touch-art/prepare.py --check --export /path/to/new/touch-png
```

- `--verify` verifies actual packed PNGs against the C header, per-tile hashes, master inventory, dimensions, opacity range, transparent outer rows, gutters and nonoverlap. Negative controls include truncation, a blank tile and deliberately stained padding.
- `--check` also rasterizes all 88 editable files without system fonts and compares decoded RGBA bytes. `--export` additionally creates a fresh directory with 88 straight-alpha transparent PNGs for inspection. Its parent must exist.
- To apply an intentional source revision, run `python3 android/touch-art/prepare.py --write`. It replaces the four pages, `atlas.h` and [atlas.csv](atlas.csv). Run `--check` again and inspect the diff. Review the entire generated set together because PNG compression can vary by library version.

## Runtime contract

Coordinates in the CSV and header use top-left texels. Every tile retains its complete box. The source viewBox is centered without stretching. The CSV includes the half-texel sampling limits, centered pivot, original dimensions, master SHA-256 and raw region SHA-256. Transparent outer rows are required. Exact two-texel edge extrusion therefore consists entirely of transparent black. No input or hit-testing data is stored in the artwork.

Each 1024 × 1024 page takes 4,194,304 RGBA8 bytes without mipmaps. PNG transports *premultiplied display-space* RGB and linear coverage bytes. Decode the channels unchanged. Avoid automatic decoder premultiplication and game-specific channel swizzles. For ordinary RGBA8 output, upload the bytes directly and blend in display space. For an sRGB-converting output, the renderer explicitly unassociates RGB, linearizes, multiplies by coverage, and encodes once for automatic sRGB texture decode. In both cases clamp and filter bilinearly, multiply RGB and alpha by opacity together and use `ONE, ONE_MINUS_SRC_ALPHA`. The normal PNG viewer can show dark fringes on the packed file. Use straight-alpha exports to inspect edges in an image editor.

| State | Layer recipe |
|---|---|
| Idle | One base plate per control. Stick cap is independent of its base. |
| Pressed | Inset the face and place Press at the upper edge. Position Accent in the active direction or translate the stick cap. Keep lettering upright. |
| Selected | Reflect Corner horizontally and vertically around the focus rectangle. |
| Unavailable | Dim the base and place Mark, the minus badge. Disabled mode itself has no artwork. |

LT, RT, QD, Wheel, Slot, Prev and Next are presentation resources. They have no binding authority and carry no item identity. Overlay changes require separate game-thread resource and input handling.

## Provenance

These original path-based designs derive from the Pocket Hyrule HYRULE-TOUCH-01-PLAN editable library. Its reviewed editable archive SHA-256 is `6a127c2d848d9cdad40883e6338315a3965d76767bd91e7c6f906a30631242c6`. Eighteen base plates per theme were normalized into readable SVG, the Woodland stick-base viewBox was expanded to avoid clipping, and the Clear Ink movement rims were flattened for contrast. Four independent accent glyphs per theme replace duplicate copies of large state textures. The original state studies are retained separately in the planning archive.

No extracted game imagery, proprietary controller art, external font, third-party skin or remotely loaded resource is used. Project integration was authorized for this feature. Artwork licensing and any public distribution decision remain with the project owner.
