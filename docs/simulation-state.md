# Desktop simulation ownership and snapshots

Seamless overworld is a gameplay setting. Its requested value comes from the
settings menu or saved preferences. Logical stepping applies changes and records
the feature bits before it runs the engine. Selecting original 2D, HD-2D,
changing viewport or angle, and drawing fewer frames leave that choice alone.
The stock actor rules apply when seamless is disabled. The optional legacy
`[Features] ExtendedActorRange` explicitly selects the old extended actor range
with either presentation. `ExtendedAspectRatio` controls display dimensions.
Its historical `unchanged_sprites` suffix remains accepted. To retain the old
widescreen gameplay extension, enable `ExtendedActorRange` explicitly.

In the seamless overworld, the player-centered activation rectangle is ±160 by
±144 pixels around the feet, with a ±192 by ±176 retention rectangle. Ordinary
engine proximity remains in place and spare slots remain reserved. A compatible
neighbor can wake before crossing. Enemies can migrate with the player, retain
their original area and home identity, and return along the recorded path. An
evicted follower returns home. A defeated follower remains absent while its
area is retained. A resident's recorded variables are restored when it wakes.
Map and actor retention are bounded to touching areas in the same world.

Area ownership follows the player's feet. The existing three-pixel crossing
hysteresis holds the loaded area near a seam. Neighbor collision may be queried
before crossing. Tile writes, lifts, bomb impacts and entrances use the loaded
owner. The map outside the world is solid. Scripted entrances and transition
submodules keep their existing authority. This preserves the deliberate
restriction on changing tiles in an area before it is loaded.

Rendered visibility is used for preview and culling. The software PPU renders
from a private copy, and each logical frame consumes its one-shot scanline
interrupt whether a picture is drawn or skipped. Some HD-2D previews still run
inherited sprite routines. Those previews restore core RAM, SRAM, PPU and DMA,
and disable gameplay actor and save mutations. Map prefetch uses a view-only
override and cannot replace a retained gameplay area. Animation policy travels
with each captured scene instead of mutating shared look data read by the
terrain worker. The scratch copies and temporary sprite updates still cost CPU
time. Broad capture and graphics lifecycle simplification is deferred.

## Snapshot compatibility

SRAM is unchanged. Snapshot v2 keeps the 32-byte header, input log, optional
base snapshot and current native snapshot in the existing order. The header's
version word becomes 2 and its snapshot-size field still describes the native
image. Two little-endian 32-bit lengths follow the images, then the optional
base gameplay record and the required current gameplay record.

Each gameplay record stores the requested seamless mode, retained area flags,
tile rows and loaded/defeated masks, active follower identities and trails,
and the current and retained actor lists. Integers in the record have explicit
widths and little-endian encoding. Runtime pointers, native padding, visual
state and derived map caches are omitted. Both records are validated before
live state is replaced. Clearing the recorder log takes a new base image and
gameplay record. The recorder emits input and automatic patches for the same
logical step.

The loader accepts version 1 files and initializes their absent gameplay
record to empty retention and pursuit state. Active actors already present in
the legacy native image are retained by the native loader. A legacy replay
cannot recover its original viewport or omitted chase state. Version 1 readers
cannot read version 2 files. A replay loaded from v2 restores its base record
when available. A normal load or mid-replay continuation uses the current
record. Both versions retain the existing file bounds and atomic replacement.
