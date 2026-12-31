# Whirlpool launcher artwork

[Editable master](whirlpool.svg) · [Preview and mask samples](preview.png)

Edit the path groups in the 108 × 108 SVG. The four currents use quarter-turns and half-turn references. Each group starts with its solid silhouette, followed by colored facets. The themed layer uses those silhouettes. The forest path sets the adaptive background. The sample sheet shows the 72 dp mask viewport, including a 48 pixel launcher sample. Actual masks and Android theme tints vary by launcher.

From the repository root use Python 3.13 in a dedicated environment with DejaVu Sans and DejaVu Serif available. The preview uses those fonts. The icon itself contains paths only.

```sh
python3.13 -m venv /path/to/art-tools
/path/to/art-tools/bin/python -m pip install resvg-py==0.2.6 Pillow==11.0.0
/path/to/art-tools/bin/python android/branding/generate.py
/path/to/art-tools/bin/python android/branding/generate.py --check
```

The generator writes the preview, Android vectors, background color, two adaptive entries for each of API 26 and API 33, and ten legacy PNGs from mdpi to xxxhdpi. Keep these generated outputs with the master. The check renders both foregrounds at four times their design size, rejects pixels outside the centered 66 dp safe circle and compares all generated files byte for byte. Changing system fonts can affect the preview. No supplied photograph or game data is needed to build the app.

See [Android adaptive icon guidance](https://developer.android.com/develop/ui/compose/system/icon_design_adaptive).
